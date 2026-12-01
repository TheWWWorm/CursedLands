#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-6f3fc64: a companion a script detached from the party stays in the zone as a detached NPC, and its
// record is that body's only persistence (campaign_state.gd store_zone "detached" keeps dead ones too). Before: the
// writer skipped dead detached NPCs, so the body and its loot disappeared on reload.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDetachedBodyTest, "CursedLands.Campaign.Travel.DetachedBody",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDetachedBodyTest::RunTest(const FString& Parameters)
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
	FEIUnitSpawn S;
	S.Name = TEXT("merc3");
	S.Prototype = TEXT("Human Hero");
	S.Template = Look.Figure;
	S.Complexion = Look.Complexion;
	S.Location = FVector(2400, -2500, 0);
	S.Side = 0;
	AEIUnit* Companion = Mode->SpawnUnit(S, false);
	if (!TestNotNull(TEXT("companion"), Companion)) return false;
	Mode->Units.AddUnique(Companion);
	Companion->bDetachedNpc = true;
	Companion->MobName = TEXT("merc3");
	Companion->Kill();
	Companion->Loot = {TEXT("sword.iron")};  // what lies on the body, unlooted
	if (!TestTrue(TEXT("a dead detached companion with loot on its body"), !Companion->IsAlive() && Companion->bDetachedNpc)) return false;
	const FVector Fell = Companion->GetActorLocation();

	UEISaveGame* Written = Mode->MakeSaveGame(false);
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("save written"), Written && UGameplayStatics::SaveGameToMemory(Written, Bytes))) return false;
	auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestNotNull(TEXT("save read"), Save)) return false;
	if (!TestEqual(TEXT("the body is kept as a detached record"), Save->DetachedUnits.Num(), 1)) return false;
	TestTrue(TEXT("dead, with its loot"), Save->DetachedUnits[0].bDead && Save->DetachedUnits[0].Loot == TArray<FString>{TEXT("sword.iron")});

	Mode->RemoveUnit(Companion);
	Mode->RestoreDetached(*Save);
	AEIUnit* Back = nullptr;
	for (AEIUnit* U : Mode->Units)
		if (U && U->bDetachedNpc && U != Companion) Back = U;
	if (!TestNotNull(TEXT("the body comes back"), Back)) return false;
	TestFalse(TEXT("dead"), Back->IsAlive());
	TestTrue(TEXT("with its loot"), Back->Loot == TArray<FString>{TEXT("sword.iron")});
	TestTrue(TEXT("where it fell"), FVector::Dist2D(Back->GetActorLocation(), Fell) < 50.0);
	return true;
}
#endif
