#if WITH_DEV_AUTOMATION_TESTS
// AUD-343a34e: Godot's revival (revive.gd order, session.gd _double_stand, unit.gd _do_use) stands a low helper for
// a distant double-click before the run, and crosses a helper that is not kneeling into the kneeling pose before the
// held clip's timer starts, and back once the body rises. The port started the science clip and its hold at once
// and never stood a prone helper for the run.
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIPlayerController.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReviveKneelTest, "CursedLands.Campaign.Revive.KneelsBeforeTheHold",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReviveKneelTest::RunTest(const FString& Parameters)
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
	if (!TestTrue(TEXT("open campaign data"), Game && Data)) return false;
	TGuardValue<int32> ReviveOption(GetMutableDefault<UEIGameplaySettings>()->Revive, 1);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	World->InitializeActorsForPlay(FURL());
	auto* Host = World->SpawnActor<AEIPlayerController>();
	if (!TestNotNull(TEXT("party controller for revival"), Host)) return false;
	World->AddController(Host);
	FEIUnitSpawn Spawn;
	Spawn.Prototype = TEXT("Human Hero");
	Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
	Spawn.Texture = TEXT("default0");
	double Row = 0.0;
	// A fallen hero and a helper Gap cm west of it, facing it.
	const auto Pair = [&](double Gap, AEIUnit*& Body, AEIUnit*& Helper) -> AEIUnitAI*
	{
		Row += 2000.0;
		Spawn.Location = FVector(0.0, Row, 0.0);
		Body = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
		Spawn.Location = FVector(-Gap, Row, 0.0);
		Helper = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
		if (!Body || !Helper) return nullptr;
		Host->SetParty({Helper, Body});
		Helper->SetActorRotation(FRotator::ZeroRotator);
		Helper->TurnRate = 720.0f;
		Body->Kill();
		return Cast<AEIUnitAI>(Helper->GetController());
	};
	const auto Cross = [&](const AEIUnit* U, uint32 From, uint32 To)
	{
		return Data->PickClipCode(U->Figure->Template(), ei::anim::crossCode(From, To, ei::gear::weaponBit(TCHAR_TO_UTF8(*U->Figure->WeaponType()))));
	};

	// A standing helper in reach: the kneel crossing first, the hold after it.
	AEIUnit* Body = nullptr;
	AEIUnit* Helper = nullptr;
	AEIUnitAI* AI = Pair(40.0, Body, Helper);
	if (!TestTrue(TEXT("a body and a helper that may help it up"), AI && Helper->CanHelpUp(Body))) return false;
	const FString Science = Helper->PickActionClip(TEXT("science"));
	const uint32 Standing = ei::play::stanceState(ei::play::StanceStand, Helper->StandState);
	const FString KneelIn = Cross(Helper, Standing, ei::anim::ST_WARRY), KneelOut = Cross(Helper, ei::anim::ST_WARRY, Standing);
	if (!TestTrue(TEXT("the hero has the held clip and both crossings"), !Science.IsEmpty() && !KneelIn.IsEmpty() && !KneelOut.IsEmpty()))
		return false;
	AI->OrderRevive(Body, false);
	if (!TestEqual(TEXT("in reach: the work begins"), AI->RevivePhase(), 1)) return false;
	AI->ReviveTick(0.05f);
	TestEqual(TEXT("the helper crosses into the kneeling pose (before: the hold began at once)"), AI->RevivePhase(), 4);
	TestEqual(TEXT("with the model's crossing clip"), Helper->Figure->CurrentClip(), KneelIn);
	TestTrue(TEXT("no progress during the crossing"), AI->ReviveProgress() < 0.0f && Helper->InAction());
	AI->ReviveTick(0.05f);
	TestEqual(TEXT("the hold waits for the crossing"), AI->RevivePhase(), 4);
	Helper->ActionLeft = 0.0f;
	AI->ReviveTick(0.05f);
	TestEqual(TEXT("after the crossing the held clip starts"), AI->RevivePhase(), 3);
	TestEqual(TEXT("the science clip"), Helper->Figure->CurrentClip(), Science);
	TestTrue(TEXT("its timer starts from zero"), AI->ReviveHeld == 0.0f && AI->ReviveProgress() == 0.0f);
	AI->ReviveHeld = AI->ReviveSeconds;
	AI->ReviveTick(0.05f);
	TestTrue(TEXT("the body rises"), Body->IsAlive() && AI->RevivePhase() == -1);
	TestEqual(TEXT("and the helper crosses back to its standing pose"), Helper->Figure->CurrentClip(), KneelOut);

	// A kneeling helper needs no crossing.
	AI = Pair(40.0, Body, Helper);
	if (!TestTrue(TEXT("a second pair"), AI && Helper->SetStance(ei::play::StanceKneel, false, false))) return false;
	AI->OrderRevive(Body, false);
	AI->ReviveTick(0.05f);
	TestEqual(TEXT("a kneeling helper starts the hold at once"), AI->RevivePhase(), 3);
	TestEqual(TEXT("in the science clip"), Helper->Figure->CurrentClip(), Science);

	// A distant double-click stands a low helper first; a single click does not.
	AI = Pair(1500.0, Body, Helper);
	if (!TestTrue(TEXT("a distant pair"), AI && Helper->SetStance(ei::play::StanceCrawl, false, false))) return false;
	AI->OrderRevive(Body, false);
	TestEqual(TEXT("a single click keeps the crawl"), Helper->Stance, int32(ei::play::StanceCrawl));
	AI->OrderRevive(Body, true);
	TestEqual(TEXT("a double-click stands the helper for the run (before: it stayed prone)"), Helper->Stance, int32(ei::play::StanceStand));

	// AUD-53805f7: experience earned while down counts once the body is helped up, as for a living twin.
	AI = Pair(40.0, Body, Helper);
	Spawn.Location = FVector(0.0, Row + 1000.0, 0.0);
	AEIUnit* Twin = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
	if (!TestTrue(TEXT("a fallen hero, its helper and a living twin"), AI && Twin)) return false;
	Body->RefreshExperiencePools();
	Twin->RefreshExperiencePools();
	const float ManaBefore = Body->Stats.MaxMana;
	Body->GainExperience(250000.0f);
	Twin->GainExperience(250000.0f);
	if (!TestTrue(TEXT("the share grows the twin's pool"), Twin->Stats.MaxMana > ManaBefore + 0.5f)) return false;
	TestEqual(TEXT("a fallen hero's pool waits"), Body->Stats.MaxMana, ManaBefore);
	AI->OrderRevive(Body, false);
	AI->ReviveTick(0.05f);
	Helper->ActionLeft = 0.0f;
	AI->ReviveTick(0.05f);
	AI->ReviveHeld = AI->ReviveSeconds;
	AI->ReviveTick(0.05f);
	if (!TestTrue(TEXT("the experienced body rises"), Body->IsAlive())) return false;
	TestEqual(TEXT("its maximum stamina is the twin's (before: the old one)"), Body->Stats.MaxMana, Twin->Stats.MaxMana, 0.01f);
	TestEqual(TEXT("its maximum health is the twin's"), Body->Stats.MaxHP, Twin->Stats.MaxHP, 0.01f);
	return !HasAnyErrors();
}
#endif
