#if WITH_DEV_AUTOMATION_TESTS
// GitHub #320 (items 1 and 2): a load put every standing unit in its relaxed state and rolled a new idle. A unit saved
// in its combat stance right after a blow crossed into that stance a second time before its next blow (a longer gap),
// and an NPC saved mid-idle showed the combat stance while the game stayed paused and then started a new idle. The
// record keeps the standing state and the idle clip with its time, and a load stands and goes on as it was.
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStandStateReloadTest, "CursedLands.Campaign.Save.StandingPoseSurvivesLoad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStandStateReloadTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("the original data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!TestNotNull(TEXT("campaign mode"), Mode)) return false;
	Mode->CurrentZone = TEXT("gz1g");

	// An original character whose figure has relaxed clips and more than one idle (a villager of the first zone).
	const auto Spawn = [&](const FString& Proto, double Y)
	{
		const auto Stats = Data->UnitStats(Proto, true);
		FEIUnitSpawn S;
		S.Name = TEXT("villager");
		S.Prototype = Proto;
		S.Template = Stats.Figure;
		S.Complexion = Stats.Complexion;
		S.Location = FVector(0.0, Y, 0.0);
		return Stats.bFound && !Stats.Figure.IsEmpty() ? AEIPlayGameMode::SpawnUnitIn(World, S, false) : nullptr;
	};
	FString Proto;
	AEIUnit* Live = nullptr;
	for (const ei::DbRow& Npc : Data->Game().db->table("npcs"))
	{
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Npc, "name").c_str());
		AEIUnit* Try = Spawn(Name, 0.0);
		if (Try && Try->Figure && Try->bHasNeutral && !Try->IdleClip.IsEmpty())
		{
			Proto = Name;
			Live = Try;
			break;
		}
		if (Try) Try->Destroy();
	}
	if (!TestNotNull(TEXT("an original character with relaxed clips"), Live)) return false;
	AEIUnit* Loaded = Spawn(Proto, 3000.0);
	if (!TestTrue(TEXT("a second one to load into"), Loaded && Loaded->Figure)) return false;
	AddInfo(TEXT("prototype: ") + Proto);

	// Item 2: relaxed, mid-idle (0.6 s into the clip).
	Live->StandState = ei::anim::ST_NEUTRAL;
	Live->RefreshStandingClips();
	const FString Idle = Live->IdleClip;
	Live->Figure->Resume(Idle, 1.0f, 0.6f);
	FEISavedUnit Still;
	Live->SaveState(Still);
	TestEqual(TEXT("the record keeps the idle"), Still.StandClip, Idle);
	TestTrue(TEXT("and where it was"), FMath::IsNearlyEqual(Still.StandClipTime, 0.6f, 0.001f));
	Loaded->RestoreState(Still);
	// Before: the figure kept its first clip (the combat idle) and the next tick rolled a new idle from frame 0.
	TestEqual(TEXT("the load shows the same idle"), Loaded->Figure->CurrentClip(), Idle);
	TestTrue(FString::Printf(TEXT("from the saved time (%.3f s)"), Loaded->Figure->ClipTime()),
		FMath::IsNearlyEqual(Loaded->Figure->ClipTime(), 0.6f, 0.001f));
	TestEqual(TEXT("and goes on with it"), Loaded->IdleClip, Idle);
	TestEqual(TEXT("relaxed as it was"), Loaded->StandState, ei::anim::ST_NEUTRAL);

	// Item 1: in its combat stance (after a blow): a load keeps the stance, so no second cross into it.
	Live->StandState = ei::anim::ST_ATTACK;
	Live->RefreshStandingClips();
	FEISavedUnit Fighting;
	Live->SaveState(Fighting);
	TestEqual(TEXT("the record keeps the combat stance"), Fighting.StandState, int32(ei::anim::ST_ATTACK));
	Loaded->RestoreState(Fighting);
	// Before: ST_NEUTRAL, and the fight crossed into ST_ATTACK again before the next blow.
	TestEqual(TEXT("the load stands in the combat stance"), Loaded->StandState, ei::anim::ST_ATTACK);

	// An older record (no standing state) keeps the old rule: relaxed.
	FEISavedUnit Older = Fighting;
	Older.StandState = -1;
	Older.StandClip.Empty();
	Loaded->RestoreState(Older);
	TestEqual(TEXT("an older record stands relaxed"), Loaded->StandState, ei::anim::ST_NEUTRAL);
	return !HasAnyErrors();
}
#endif
