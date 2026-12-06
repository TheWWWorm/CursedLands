#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// AUD-d6dbc1f: a map's levers and gates are actors of their own (owner = the map), and the engine does not destroy
// owned actors with their owner. A map destroyed in a living world (the co-op baseline rollback) left its gates
// standing, colliding and pickable; Godot's mechanism nodes go with the map that holds them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapMechanismLifetimeTest, "CursedLands.Campaign.Lever.MechanismsLeaveWithTheirMap",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMapMechanismLifetimeTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (Context.World() && Context.World()->GetGameInstance())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	World->BeginPlay();

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	ei::MobObject Gate;
	Gate.kind = "LEVER";
	Gate.templ = "test_gate";
	Gate.nid = 61;
	Gate.position = {32, 38, 0};
	Gate.leverStates = 2;
	ei::Mob Mob;
	Mob.objects = {Gate};
	const auto Count = [World]
	{
		int32 N = 0;
		for (TActorIterator<AEILever> It(World); It; ++It) if (IsValid(*It)) ++N;
		return N;
	};
	// Each map spawns its mechanism the way SpawnLevers does: owned by the map, kept in its table.
	const auto Build = [&](AEIMapActor*& Map, AEILever*& Lever)
	{
		Map = World->SpawnActor<AEIMapActor>();
		if (!Map) return false;
		Map->InitializeQueryFixture(ei::arena::courtyardHeader(Header, false), Mob, {});
		FActorSpawnParameters Params;
		Params.Owner = Map;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		Lever = World->SpawnActor<AEILever>(AEILever::StaticClass(), FTransform::Identity, Params);
		if (!Lever) return false;
		Lever->Setup(Gate, FVector(Gate.position.x, Gate.position.y, Gate.position.z), {}, {}, 10);
		Map->Levers.Add(Gate.nid, Lever);
		return true;
	};
	// Counted from what the world already holds (the play mode may place its own).
	const int32 Before = Count();
	// A mechanism some other actor owns is not the map's to remove.
	FActorSpawnParameters Foreign;
	auto* Unowned = World->SpawnActor<AEILever>(AEILever::StaticClass(), FTransform::Identity, Foreign);
	AEIMapActor* First = nullptr;
	AEILever* FirstGate = nullptr;
	if (!TestTrue(TEXT("a map with its gate and an unowned mechanism"), Unowned && Build(First, FirstGate))) return false;
	TestEqual(TEXT("two mechanisms before the rollback"), Count(), Before + 2);

	First->Destroy();
	TestFalse(TEXT("the discarded map's gate is gone with it"), IsValid(FirstGate));
	TestTrue(TEXT("the unowned mechanism stays"), IsValid(Unowned));
	TestEqual(TEXT("only the unowned mechanism remains"), Count(), Before + 1);

	AEIMapActor* Second = nullptr;
	AEILever* SecondGate = nullptr;
	if (!TestTrue(TEXT("a replacement map in the same world"), Build(Second, SecondGate))) return false;
	TestEqual(TEXT("the replacement's gate is the only one at that place"), Count(), Before + 2);
	TestTrue(TEXT("the replacement lists its own gate"), Second->AllLevers().FindRef(Gate.nid) == SecondGate);
	Unowned->Destroy();
	return !HasAnyErrors();
}
#endif
