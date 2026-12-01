#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-4589d6e: an ordered arrow whose shooter is gone by its arrival still lands with the record it carries,
// as one whose shooter is present (553f40 with no attacker; combat.gd melee(null)): the aimed part, the worn armour on
// that part and its wear. Before: natural armour and a torso hit, so a helmed head shot ignored the helm.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIMissile.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOrphanShotTest, "CursedLands.Campaign.Combat.OrphanShotArmour",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOrphanShotTest::RunTest(const FString& Parameters)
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
	if (!TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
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
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("mode, map and Grid"), Mode && Map && Grid)) return false;
	Mode->Map = Map;
	Mode->CurrentZone = TEXT("gz1g");
	Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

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
	if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	if (!TestTrue(TEXT("campaign Grid built"), Grid->EnsureReady())) return false;

	const FEIUnitStats Look = Data->UnitStats(TEXT("Human Hero"), true);
	if (!TestTrue(TEXT("stock unit appearance"), Look.bFound && !Look.Figure.IsEmpty())) return false;
	const auto Spec = [&](const TCHAR* Name, FVector Position, int32 Side)
	{
		FEIUnitSpawn S;
		S.Name = Name;
		S.Prototype = TEXT("Human Hero");
		S.Template = Look.Figure;
		S.Complexion = Look.Complexion;
		S.Location = Position;
		S.Side = Side;
		return S;
	};
	const FString Helm = TEXT("uniquegipathadagan helm.iron");
	ei::direct::Shot Record;
	Record.raw = 20.0f;
	Record.types[1] = 1.0f;
	Record.aim = 0;  // the head, under the helm

	struct FLanding
	{
		float Lost = 0.0f, HeadLost = 0.0f, Wear = 0.0f;
	};
	// One aimed arrow at a helmed hero, its shooter present or gone before the arrival.
	const auto Fire = [&](bool bShooterGone, float Y) -> TOptional<FLanding>
	{
		AEIUnit* Shooter = Mode->SpawnUnit(Spec(TEXT("archer"), FVector(1200, Y, 0), 5), false);
		AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2400, Y, 0), 0), true);
		if (!TestTrue(TEXT("shooter and hero"), Shooter && Hero && Cast<AEIUnitAI>(Shooter->GetController()))) return {};
		Hero->Armors = {Helm};
		Hero->ArmorWear = {0.0f};
		Hero->Stats.MaxHP = Hero->HP = 200.0f;
		if (!TestTrue(TEXT("the hero has an intact head"), !Hero->Body.empty && Hero->Body.parts[0].state >= 2)) return {};
		const float HP = Hero->HP, Head = Hero->Body.parts[0].cur;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* Shot = World->SpawnActor<AEIMissile>(Shooter->GetActorLocation() + FVector(0, 0, 100), FRotator::ZeroRotator, Params);
		if (!TestNotNull(TEXT("flying arrow"), Shot)) return {};
		Shot->Launch(Shooter, Hero, true, Record);
		if (bShooterGone)
		{
			if (AController* AI = Shooter->GetController()) AI->Destroy();
			Shooter->Destroy();
		}
		for (int32 I = 0; I < 200 && IsValid(Shot) && !Shot->IsActorBeingDestroyed(); ++I)
			Shot->Tick(ei::play::LogicTick);
		if (!TestTrue(TEXT("the arrow arrives"), !IsValid(Shot) || Shot->IsActorBeingDestroyed())) return {};
		return FLanding{HP - Hero->HP, Head - Hero->Body.parts[0].cur, Hero->ArmorWear.IsValidIndex(0) ? Hero->ArmorWear[0] : 0.0f};
	};
	const TOptional<FLanding> Present = Fire(false, -1500);
	const TOptional<FLanding> Gone = Fire(true, -2500);
	if (!Present || !Gone) return false;
	AddInfo(FString::Printf(TEXT("present lost %g head %g wear %g; gone lost %g head %g wear %g"),
		Present->Lost, Present->HeadLost, Present->Wear, Gone->Lost, Gone->HeadLost, Gone->Wear));
	TestTrue(TEXT("the shot with its shooter strikes the helmed head and wears the helm"), Present->HeadLost > 0.0f && Present->Wear > 0.0f);
	TestTrue(TEXT("a shooter gone still strikes the aimed head"), Gone->HeadLost > 0.0f);
	TestEqual(TEXT("and the helm stops the same share"), Gone->Lost, Present->Lost, 1e-3f);
	TestEqual(TEXT("and wears as much"), Gone->Wear, Present->Wear, 1e-4f);
	return true;
}
#endif
