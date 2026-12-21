#if WITH_DEV_AUTOMATION_TESTS
// AUD-72b58c1: a revival's approach shared the steal's arrival test: up to 20 cm beyond the body's reach, and even
// after a failed walk, so a blocked helper began the work out of reach. Godot's _check_interactions drops a failed
// approach and begins the revival (Revive.begin) only inside the interaction reach.
#include "EIFormats_arena_terrain.h"
#include "EIFigureComponent.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIGameplaySettings.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReviveApproachTest, "CursedLands.Campaign.Revive.ApproachNeedsReach",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReviveApproachTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	TGuardValue<int32> ReviveOption(GetMutableDefault<UEIGameplaySettings>()->Revive, 1);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	// The campaign on a flat grid map, as WalkReplacement's grid backend: a real walk to the body.
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("campaign with a map and Grid"), Mode && Map && Grid && Grid->Applies())) return false;
	Mode->CurrentZone = TEXT("gz1g");
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat grid terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	Mode->Map = Map;
	if (!TestTrue(TEXT("Grid ready for move requests"), Grid->EnsureReady())) return false;

	const auto SpawnHero = [&](const FVector& At)
	{
		const FTransform Transform(FRotator::ZeroRotator, At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = true;
		U->bAggressive = false;
		U->FinishSpawning(Transform);
		U->Stats.MaxHP = U->HP = 100.0f;
		U->TurnRate = 720.0f;
		U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		if (U->Figure) U->Figure->FigureRadius = 0.4f;
		return U;
	};
	const FVector At(1600.0, -1000.0, 150.0);
	AEIUnit* Body = SpawnHero(At);
	AEIUnit* Helper = SpawnHero(At - FVector(600.0, 0.0, 0.0));
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("a fallen hero and a helper"), Body && Helper && AI)) return false;
	auto* Host = World->SpawnActor<AEIPlayerController>();
	if (!TestNotNull(TEXT("party controller for the approach"), Host)) return false;
	World->AddController(Host);
	Host->SetParty({Helper, Body});
	AI->Possess(Helper);
	Body->Kill();
	if (!TestTrue(TEXT("the helper can help the body up"), !Body->IsAlive() && Helper->CanHelpUp(Body))) return false;
	const float Reach = AI->ReviveReach(Body);
	if (!TestTrue(TEXT("a body reach"), Reach > 0.0f)) return false;

	// The approach ends at Offset cm from the body with Code; the revival begins (phase 1) or the order ends (-1).
	AAIController* Base = AI;
	const auto Arrive = [&](float Offset, EPathFollowingResult::Type Code)
	{
		Helper->SetActorLocation(At - FVector(600.0, 0.0, 0.0));
		AI->OrderRevive(Body, false);
		if (!TestEqual(TEXT("the order walks to the body"), AI->RevivePhase(), 0)) return -2;
		Helper->SetActorLocation(At - FVector(Offset, 0.0, 0.0));
		Base->OnMoveCompleted(FAIRequestID::CurrentRequest, FPathFollowingResult(Code, FPathFollowingResultFlags::None));
		return AI->RevivePhase();
	};
	TestEqual(TEXT("a blocked walk 10 cm beyond the reach ends the order (before: began)"),
		Arrive(Reach + 10.0f, EPathFollowingResult::Blocked), -1);
	TestNotEqual(TEXT("and leaves no use order behind"), FString(AI->OrderKind()), FString(TEXT("use")));
	TestEqual(TEXT("a partial walk ending 10 cm beyond the reach ends it too"),
		Arrive(Reach + 10.0f, EPathFollowingResult::Success), -1);
	TestEqual(TEXT("a blocked walk inside the reach is dropped as Godot drops it"),
		Arrive(Reach - 15.0f, EPathFollowingResult::Blocked), -1);
	TestEqual(TEXT("a walk that arrived inside the reach begins the revival"),
		Arrive(Reach - 15.0f, EPathFollowingResult::Success), 1);
	return !HasAnyErrors();
}

// PAR-ac90f82: a revived party member stands where it got up with no order (Godot GameUnit.rise: orders.clear(),
// order = {}). Before, a follower kept its leader (PartyLeader) and its next idle tick walked it, at 1 HP, straight
// back after the leader and into the leader's fight.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIReviveDropsFollowTest, "CursedLands.Campaign.Revive.RisenDropsFollow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIReviveDropsFollowTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	TGuardValue<int32> ReviveOption(GetMutableDefault<UEIGameplaySettings>()->Revive, 1);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	// The campaign on a flat grid map, as WalkReplacement's grid backend: a real walk to the body.
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("campaign with a map and Grid"), Mode && Map && Grid && Grid->Applies())) return false;
	Mode->CurrentZone = TEXT("gz1g");
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat grid terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	Mode->Map = Map;
	if (!TestTrue(TEXT("Grid ready for move requests"), Grid->EnsureReady())) return false;

	const auto SpawnHero = [&](const FVector& At)
	{
		const FTransform Transform(FRotator::ZeroRotator, At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = true;
		U->bAggressive = false;
		U->FinishSpawning(Transform);
		U->Stats.MaxHP = U->HP = 100.0f;
		U->TurnRate = 720.0f;
		U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		if (U->Figure) U->Figure->FigureRadius = 0.4f;
		return U;
	};
	const FVector At(1600.0, -1000.0, 150.0);
	AEIUnit* Leader = SpawnHero(At);
	AEIUnit* Follower = SpawnHero(At - FVector(600.0, 0.0, 0.0));
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("a leader and a follower"), Leader && Follower && AI)) return false;
	AI->Possess(Follower);
	AI->OrderFollow(Leader);
	if (!TestTrue(TEXT("the follower follows (F on the leader)"), AI->FollowsPartyLeader() && AI->PartyLeaderUnit() == Leader)) return false;
	Follower->Kill();
	if (!TestFalse(TEXT("it falls"), Follower->IsAlive())) return false;
	Follower->Rise(1.0f);
	TestTrue(TEXT("it gets up"), Follower->IsAlive());
	TestFalse(TEXT("with no leader left to follow (before: still the old leader)"), AI->FollowsPartyLeader());
	TestNotEqual(TEXT("and no follow walk"), FString(AI->OrderKind()), FString(TEXT("follow")));
	// Its next idle tick stays put rather than walking back after the leader.
	static_cast<AActor*>(AI)->Tick(0.055f);  // AActor::Tick is public; the AI's own Tick runs
	TestNotEqual(TEXT("an idle tick starts no follow walk"), FString(AI->OrderKind()), FString(TEXT("follow")));
	return !HasAnyErrors();
}

// PAR-f32faf8: Follow clicked on a selected unit. game.exe sends Follow to every selected member, the clicked one too
// (ei-rebuild ui_battle PendingAction::Follow), and CommandFollow 0x5d3de0 releases a unit's own leader when it is told
// to follow itself. Hero A follows B; A and B selected, Follow on A: B follows A and A is free. Before, A was skipped
// and kept following B, so the two followed each other.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowSelfReleaseTest, "CursedLands.Campaign.Party.FollowClickReleasesClicked",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFollowSelfReleaseTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	TGuardValue<int32> ReviveOption(GetMutableDefault<UEIGameplaySettings>()->Revive, 1);
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	// The campaign on a flat grid map, as WalkReplacement's grid backend: a real walk to the body.
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("campaign with a map and Grid"), Mode && Map && Grid && Grid->Applies())) return false;
	Mode->CurrentZone = TEXT("gz1g");
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat grid terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	Mode->Map = Map;
	if (!TestTrue(TEXT("Grid ready for move requests"), Grid->EnsureReady())) return false;

	const auto SpawnHero = [&](const FVector& At)
	{
		const FTransform Transform(FRotator::ZeroRotator, At);
		auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!U) return U;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->bPlayerUnit = true;
		U->bAggressive = false;
		U->FinishSpawning(Transform);
		U->Stats.MaxHP = U->HP = 100.0f;
		U->TurnRate = 720.0f;
		U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
		if (U->Figure) U->Figure->FigureRadius = 0.4f;
		return U;
	};
	const FVector At(1600.0, -1000.0, 150.0);
	AEIUnit* A = SpawnHero(At);
	AEIUnit* B = SpawnHero(At - FVector(600.0, 0.0, 0.0));
	AEIUnitAI* AiA = World->SpawnActor<AEIUnitAI>();
	AEIUnitAI* AiB = World->SpawnActor<AEIUnitAI>();
	auto* PC = World->SpawnActor<AEIPlayerController>();
	if (!TestTrue(TEXT("two heroes and a controller"), A && B && AiA && AiB && PC)) return false;
	AiA->Possess(A);
	AiB->Possess(B);
	AiA->OrderFollow(B);
	if (!TestTrue(TEXT("A follows B"), AiA->PartyLeaderUnit() == B)) return false;
	PC->SetParty({A, B});
	PC->Selected = {A, B};
	PC->SeatFollowClick({uint64(A->GetUniqueID()), A});
	TestTrue(TEXT("B follows A"), AiB->PartyLeaderUnit() == A);
	TestFalse(TEXT("and A, clicked, stops following B (before: kept it, the two following each other)"), AiA->FollowsPartyLeader());
	// The follow-leader key is a formation follow: the leader keeps its own order.
	AiA->OrderFollow(B);
	PC->SeatFollowLeader(uint64(A->GetUniqueID()));
	TestTrue(TEXT("the leader key leaves the leader's own follow alone"), AiA->PartyLeaderUnit() == B);
	return !HasAnyErrors();
}
#endif
