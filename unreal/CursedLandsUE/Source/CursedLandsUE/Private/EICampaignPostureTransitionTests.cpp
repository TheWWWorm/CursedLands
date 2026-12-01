#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignPostureTransitionTest, "CursedLands.Campaign.Posture.DeferredCross",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignPostureTransitionTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with original posture animations"), Game)) return false;
	const FEIUnitStats Human = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("stock human figure"), Human.bFound && !Human.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated authored figure world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
	Mode->CurrentZone = TEXT("gz1g");
	FEIUnitSpawn Look;
	Look.Prototype = TEXT("Human Hero");
	Look.Template = Human.Figure;
	Look.Complexion = Human.Complexion;
	const auto SpawnUnit = [&]() -> AEIUnit*
	{
		const FTransform At(FRotator::ZeroRotator, FVector(0, 0, 150));
		AEIUnit* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->FinishSpawning(At);
		Unit->ApplyStats(Human);
		if (Unit->SetupGear(Look)) return Unit;
		Unit->Destroy();
		return nullptr;
	};

	const auto Step = [](AEIUnit& Unit)
	{
		Unit.Tick(ei::play::LogicTick);
		Unit.Figure->TickComponent(ei::play::LogicTick, LEVELTICK_All, &Unit.Figure->PrimaryComponentTick);
	};
	const auto Check = [&](int32 From, int32 To, const TCHAR* Action, int32 Offset, bool bCancel)
	{
		const FString Label = FString::Printf(TEXT("%d to %d, %s, offset %d%s"), From, To, Action, Offset,
			bCancel ? TEXT(", return to displayed stance") : TEXT(""));
		AEIUnit* Unit = SpawnUnit();
		AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>();
		if (!TestTrue(Label + TEXT(" creates an authored figure and visual replica"), Unit && Replica)) return;
		ON_SCOPE_EXIT { Replica->Destroy(); Unit->Destroy(); };
		Unit->SetStance(From, false);
		Unit->ForgetClipForCheck();
		int32 Frames = 0, Hit = 0;
		const float Lock = FCString::Strcmp(Action, TEXT("cast")) == 0 ? Unit->PlayCast(Frames, Hit) : Unit->PlayAction(Action);
		if (From == ei::play::StanceCrawl && FCString::Strcmp(Action, TEXT("hit")) == 0)
		{
			// CL-223: 0x550a80 adds no hit row for a lying human (posture 0), so a crawling hero has no hit one-shot.
			TestEqual(Label + TEXT(" plays no hit while crawling"), Lock, 0.0f);
			return;
		}
		if (!TestTrue(Label + TEXT(" starts an authored one-shot"), Lock > 0.0f)) return;
		const FString OneShot = Unit->Figure->CurrentClip();
		FEICoopSpawn Spawn;
		Spawn.Motion = EICoopViewWire::CaptureMotion(*Unit, 50, 1);
		Spawn.Owner = 1;
		Spawn.Template = Look.Template;
		Spawn.Prototype = Look.Prototype;
		Spawn.Complexion = Look.Complexion;
		if (!TestTrue(Label + TEXT(" initializes real replica playback"), Replica->Initialize(Spawn))) return;
		for (int32 I = 0; I < Offset && Unit->ActionSeconds() > 2.0f * ei::play::LogicTick; ++I) Step(*Unit);
		if (!TestTrue(Label + TEXT(" request reaches active shot"), Unit->InAction())) return;
		const int32 PriorCrosses = Unit->StanceCrosses;
		TestTrue(Label + TEXT(" accepts logical posture"), Unit->SetStance(To, false) && Unit->Stance == To);
		if (bCancel) Unit->SetStance(From, false);
		Replica->Apply(EICoopViewWire::CaptureMotion(*Unit, 50, 1));
		TestEqual(Label + TEXT(" authority keeps the one-shot while locked"), Unit->Figure->CurrentClip(), OneShot);
		TestEqual(Label + TEXT(" replica keeps the one-shot while locked"), Replica->Figure->CurrentClip(), OneShot);
		TestEqual(Label + TEXT(" no cross starts inside the one-shot"), Unit->StanceCrosses, PriorCrosses);
		bool bReplicaCrossed = false;
		for (int32 I = 0; I < 160; ++I)
		{
			Step(*Unit);
			Replica->Apply(EICoopViewWire::CaptureMotion(*Unit, 50, 1));
			if (Unit->StanceCrosses > PriorCrosses && Unit->InAction())
			{
				bReplicaCrossed |= Unit->LastCross != OneShot && Replica->Figure->CurrentClip() == Unit->LastCross;
				TestFalse(Label + TEXT(" cross is not reported as a continuing cast"), Unit->ShownCasting());
			}
			if (!Unit->InAction() && I > 5) break;
		}
		TestEqual(Label + TEXT(" completes the expected number of authored crosses"), Unit->StanceCrosses, PriorCrosses + (bCancel ? 0 : 1));
		TestEqual(Label + TEXT(" authority clip reaches the replica"), bReplicaCrossed, !bCancel);
		TestFalse(Label + TEXT(" releases the crossed or cancelled action"), Unit->InAction());
		TestEqual(Label + TEXT(" retains the final logical stance"), Unit->Stance, bCancel ? From : To);
	};
	for (int32 From = 0; From < 3; ++From)
		for (int32 To = 0; To < 3; ++To)
			if (From != To)
			{
				for (const TCHAR* Action : {TEXT("cast"), TEXT("attack"), TEXT("hit")})
					for (const int32 Offset : {0, 3})
						Check(From, To, Action, Offset, false);
			}
	Check(ei::play::StanceStand, ei::play::StanceKneel, TEXT("cast"), 0, true);

	// GitHub #256: a stance ordered and taken back before the world moves on (in a pause) is never shown. This world's
	// clock stands still as a paused one: the cross to crawling has shown no frame and the order to stand replaces it.
	for (const bool bTimePasses : {false, true})
	{
		const FString Label = bTimePasses ? TEXT("taken back after a tick") : TEXT("taken back in a pause");
		AEIUnit* Unit = SpawnUnit();
		if (!TestNotNull(Label + TEXT(" unit"), Unit)) return false;
		ON_SCOPE_EXIT { Unit->Destroy(); };
		Unit->ForgetClipForCheck();
		const int32 Before = Unit->StanceCrosses;
		TestTrue(Label + TEXT(": the crawl order is accepted"), Unit->SetStance(ei::play::StanceCrawl, false));
		TestTrue(Label + TEXT(": its cross starts"), Unit->InAction() && Unit->StanceCrosses == Before + 1);
		const double Clock = World->TimeSeconds;
		if (bTimePasses)
		{
			World->TimeSeconds += ei::play::LogicTick;
			Step(*Unit);
		}
		TestTrue(Label + TEXT(": the stand order is accepted"), Unit->SetStance(ei::play::StanceStand, false));
		TestEqual(Label + TEXT(": replaced crosses"), Unit->CrossesReplaced, bTimePasses ? 0 : 1);
		TestEqual(Label + TEXT(": still crossing"), Unit->InAction(), bTimePasses);
		for (int32 I = 0; I < 200 && (Unit->InAction() || Unit->HasPendingCross()); ++I)
		{
			if (bTimePasses) World->TimeSeconds += ei::play::LogicTick;
			Step(*Unit);
		}
		// Before: the crawl played out on unpausing, then the stand cross (two crosses, the unit down and up again).
		TestEqual(Label + TEXT(": crosses played"), Unit->StanceCrosses, Before + (bTimePasses ? 2 : 1));
		TestEqual(Label + TEXT(": the stance kept"), Unit->Stance, int32(ei::play::StanceStand));
		TestFalse(Label + TEXT(": no cross left"), Unit->InAction() || Unit->HasPendingCross());
		World->TimeSeconds = Clock;
	}
	// GitHub #257: a lying unit is given the run and an attack order in a pause (either order). The original starts
	// the queued attack before the wanted posture and builds no transition under an attack: it gets up at once.
	// After a tick the cross has shown, and an attack order then leaves it playing.
	for (const int32 Case : {0, 1, 2})
	{
		const FString Label = Case == 0 ? TEXT("stance then attack in a pause")
			: Case == 1 ? TEXT("attack then stance in a pause") : TEXT("attack a tick after the stance");
		AEIUnit* Unit = SpawnUnit();
		AEIUnit* Foe = SpawnUnit();
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!TestTrue(Label + TEXT(": unit, target and controller"), Unit && Foe && AI)) return false;
		ON_SCOPE_EXIT { AI->Destroy(); Unit->Destroy(); Foe->Destroy(); };
		AI->Possess(Unit);
		Foe->SetActorLocation(FVector(800, 0, 150));
		Unit->SetStance(ei::play::StanceCrawl, false, false);
		Unit->ForgetClipForCheck();
		const int32 Before = Unit->StanceCrosses;
		const double Clock = World->TimeSeconds;
		if (Case == 1)
		{
			AI->OrderAttack(Foe, -1, true);
			TestTrue(Label + TEXT(": the attack order is taken"), AI->CurrentTarget() == Foe);
		}
		TestTrue(Label + TEXT(": the stand order is accepted"), Unit->SetStance(ei::play::StanceStand, false));
		if (Case == 2)
		{
			TestTrue(Label + TEXT(": its cross starts"), Unit->InAction() && Unit->StanceCrosses == Before + 1);
			World->TimeSeconds += ei::play::LogicTick;
			Step(*Unit);
		}
		if (Case != 1)
		{
			AI->OrderAttack(Foe, -1, true);
			TestTrue(Label + TEXT(": the attack order is taken"), AI->CurrentTarget() == Foe);
		}
		// Before: the getting-up cross played on unpausing and the attack waited for it.
		TestEqual(Label + TEXT(": crosses dropped"), Unit->CrossesDropped, Case == 0 ? 1 : 0);
		TestEqual(Label + TEXT(": crossing"), Unit->InAction(), Case == 2);
		TestEqual(Label + TEXT(": crosses begun"), Unit->StanceCrosses, Before + (Case == 1 ? 0 : 1));
		TestEqual(Label + TEXT(": the stance kept"), Unit->Stance, int32(ei::play::StanceStand));
		TestFalse(Label + TEXT(": no cross pending"), Unit->HasPendingCross());
		World->TimeSeconds = Clock;
	}
	AEIUnit* Saved = SpawnUnit();
	AEIUnitAI* SavedAI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("save control has an actual unit and controller"), Saved && SavedAI)) return false;
	SavedAI->Possess(Saved);
	Saved->ForgetClipForCheck();
	int32 Frames = 0, Hit = 0;
	if (!TestTrue(TEXT("save control starts its stock cast"), Saved->PlayCast(Frames, Hit) > 0.0f)) return false;
	const FString SavedCast = Saved->Figure->CurrentClip();
	UEISaveGame* Save = NewObject<UEISaveGame>();
	FEISavedUnit BeforeRequest;
	Saved->SaveState(BeforeRequest);
	Saved->SetStance(ei::play::StanceKneel, false);
	Saved->SaveState(Save->Party.AddDefaulted_GetRef());
	BeforeRequest.Gait = Save->Party[0].Gait;
	Save->Party.Add(BeforeRequest);
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("native save archive writes"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
	const UEISaveGame* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestTrue(TEXT("native save archive reloads"), Loaded && Loaded->Party.Num() == 2)) return false;
	for (int32 I = 0; I < Loaded->Party.Num(); ++I)
	{
		AEIUnit* Restored = SpawnUnit();
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!TestTrue(TEXT("restored control has a real unit and controller"), Restored && AI)) return false;
		AI->Possess(Restored);
		Restored->RestoreState(Loaded->Party[I]);
		AI->ResumeSavedAction(Loaded->Party[I], nullptr, nullptr);
		TestTrue(TEXT("same-zone save resumes the original one-shot"), Restored->InAction() && Restored->Figure->CurrentClip() == SavedCast);
		const int32 PriorCrosses = Restored->StanceCrosses;
		for (int32 Tick = 0; Tick < 160 && Restored->InAction(); ++Tick) Step(*Restored);
		TestEqual(TEXT("only a saved pending request crosses after reload"), Restored->StanceCrosses, PriorCrosses + (I == 0 ? 1 : 0));
		TestEqual(TEXT("reload retains accepted stance"), Restored->Stance, int32(ei::play::StanceKneel));
	}
	return true;
}
#endif
