#if WITH_DEV_AUTOMATION_TESTS
// PAR-c087c61: game.exe uses a gate or door only from its Levers.ldb use spot (FindUseSpot: the unit paths to the
// spot, the order fails when no path ends within 0.2 m of one, and the use plans only within 0.2 m of it). The port
// used any lever from any side within its radius. The use order now walks to the spot and acts only there.
#include "EIFormats_arena_terrain.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILeverUseSpotTest, "CursedLands.Campaign.Interaction.LeverUseSpot",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILeverUseSpotTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World());
				Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands"))
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("open base campaign"), Game && Data)) return false;
	// The stock table: one-sided gates and doors have spots, a chest none.
	const ei::Database* Db = Data->Game().db.get();
	const ei::play::LeverRow Gate = ei::play::leverRow(Db, "stga2");
	AddInfo(FString::Printf(TEXT("stga2: %d spot(s), far scale %.2f"), Gate.spotCount, Gate.farScale));
	TestTrue(TEXT("a stock gate has a use spot"), Gate.spotCount >= 1 && Gate.spots.size() >= 2);
	const auto ChestSource = ei::Mob::load(Data->Game().readFile("maps/zone7chest.mob"));
	const auto Chest = std::find_if(ChestSource.objects.begin(), ChestSource.objects.end(),
		[](const ei::MobObject& Object) { return Object.kind == "LEVER" && Object.nid == 1000252; });
	if (!TestTrue(TEXT("a stock lever record for the figure"), Chest != ChestSource.objects.end())) return false;
	TestTrue(TEXT("the stock chest has no spot"), ei::play::leverRow(Db, Chest->templ).spotCount == 0);
	auto Spec = *Chest;
	Spec.rotation = {};
	Spec.position = {28, 28, 0};
	Spec.complexion.z = 0.0f;
	Spec.leverState = 0;
	Spec.leverStates = 2;
	Spec.leverCycled = true;
	Spec.leverScience = {1, 0, 0};
	ei::Mob Fixture;
	Fixture.objects = {Spec};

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
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("mode, map and grid"), Mode && Map && Grid && Grid->Applies())) return false;
	Mode->Map = Map;
	Mode->CurrentZone = TEXT("gz7g");
	Mode->CurrentMap = Mode->CurrentMob = TEXT("zone7");
	Map->SceneryFactory = [Fixture] { return Fixture; };
	Map->bCollision = true;
	Map->bWind = false;
	Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
	{
		auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
		if (Terrain)
		{
			Terrain->texturesCount = 0;
			Terrain->textureSize = Terrain->tileSize = 1;
			std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
			std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
		}
		return Terrain;
	};
	FString Error;
	if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone7"), TEXT("zone7"), false, false, Error))
	{
		AddError(Error);
		return false;
	}
	AEILever* Lever = Map->FindLever(1000252);
	if (!TestTrue(TEXT("the lever, usable, the grid ready"), Lever && Lever->IsUsable() && Grid->EnsureReady())) return false;
	// A one-sided mechanism: its one spot 1 m along the lever's -y (south in map space).
	Lever->Row.spots = {0.0f, -1.0f, 0.0f, 0.0f};
	Lever->Row.spotCount = 1;
	Lever->Row.farScale = 1.0f;

	const auto Hero = Data->UnitStats(TEXT("Human Hero"), true);
	if (!TestTrue(TEXT("the stock hero"), Hero.bFound && !Hero.Figure.IsEmpty())) return false;
	AEIUnit* Unit = nullptr;
	AEIUnitAI* AI = nullptr;
	const auto SpawnHero = [&](const FVector& Ground)
	{
		if (Unit) Mode->RemoveUnit(Unit);
		FEIUnitSpawn S;
		S.Name = TEXT("Zak");
		S.Prototype = TEXT("Human Hero");
		S.Template = Hero.Figure;
		S.Complexion = Hero.Complexion;
		S.Location = Ground;
		Unit = Mode->SpawnUnit(S, true);
		if (Unit)
		{
			Mode->Party.Add(Unit);
			Unit->bAggressive = false;
			Unit->HoldActionAtMost(0.0f);
			Unit->TurnRate = 720.0f;
		}
		AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
		return AI != nullptr;
	};
	const auto Advance = [&](float Dt)
	{
		static_cast<AActor*>(AI)->Tick(Dt);
		if (Unit->Figure) Unit->Figure->TickComponent(Dt, LEVELTICK_All, nullptr);
		Unit->HoldActionAtMost(FMath::Max(0.0f, Unit->ActionSeconds() - Dt));
	};
	const auto Arrive = [&](const FVector& At)
	{
		auto* Path = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
		if (!TestTrue(TEXT("a grid walk under way"), Path && Path->GetStatus() == EPathFollowingStatus::Moving)) return false;
		Unit->SetActorLocation(FVector(At.X, At.Y, Unit->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
		Path->FinishGridMove(true);
		return true;
	};
	const FVector LeverAt = EILogicAt(Lever);
	const TArray<FVector> Spots = Lever->UseSpots(1.0f);
	if (!TestEqual(TEXT("one spot"), Spots.Num(), 1)) return false;
	// Map -y is Unreal +y; at 1 m plus the user's radius.
	TestTrue(TEXT("the spot lies on the lever's own side"),
		FMath::IsNearlyEqual(Spots[0].X, LeverAt.X, 1.0) && Spots[0].Y > LeverAt.Y + 150.0);

	// From the far side: the hero walks round to the spot instead of using the lever from where it stops.
	if (!TestTrue(TEXT("a hero on the far side"), SpawnHero(FVector(LeverAt.X, LeverAt.Y - 600.0, 0.0)))) return false;
	AI->OrderUseLever(Lever, false);
	if (!TestTrue(TEXT("the order picks the spot"), AI->bUseSpot && AI->UseTarget.Get() == Lever)) return false;
	const FVector Spot = AI->UseSpot;
	TestTrue(TEXT("the spot it walks to is the lever's"), FVector::Dist2D(Spot, Lever->UseSpots(Unit->UseRadius())[0]) < 1.0);
	// Arriving beside the lever on the far side, within its old reach but off the spot: no use (before: used).
	if (!Arrive(FVector(LeverAt.X, LeverAt.Y - 80.0, 0.0))) return false;
	TestEqual(TEXT("a walk that ends off the spot uses nothing"), AI->LeverUses, 0);
	TestTrue(TEXT("and the order is over"), !AI->UseTarget.IsValid());
	TestTrue(TEXT("and the hero says no path (CL-684)"), AI->OrderFailed() && AI->NoPathRefusals == 1);

	// Arriving on the spot: the use.
	AI->OrderUseLever(Lever, false);
	if (!Arrive(AI->UseSpot)) return false;
	for (int32 Steps = 0; AI->LeverUses == 0 && Steps < 300; ++Steps) Advance(ei::play::LogicTick);
	TestEqual(TEXT("the lever is used from its spot"), AI->LeverUses, 1);
	TestTrue(TEXT("by a hero standing on it"), FVector::Dist2D(EILogicAt(Unit), Spot) <= ei::play::UseSpotReach * 100.0f);

	// CL-683: the hero standing on the spot is ordered again and uses it at once. The path search from the spot to
	// itself found no route, so the order failed ("no path"): the gz5g witch chest could not be opened from its spot.
	Lever->Restore(0, 0.0f, true);
	const int32 FailsBefore = AI->UseSpotFails, UsesBeforeSpot = AI->LeverUses;
	AI->OrderUseLever(Lever, false);
	TestEqual(TEXT("an order from the spot fails nothing"), AI->UseSpotFails, FailsBefore);
	TestTrue(TEXT("and keeps the spot"), AI->bUseSpot && AI->UseTarget.Get() == Lever);
	for (int32 Steps = 0; AI->LeverUses == UsesBeforeSpot && Steps < 300; ++Steps) Advance(ei::play::LogicTick);
	TestEqual(TEXT("the lever is used from where the hero stands"), AI->LeverUses, UsesBeforeSpot + 1);

	// Every spot on ground the grid closes (here off the map): the lever keeps the reach rule (the port's grid closes a
	// few stock spots game.exe leaves open), so it is used from beside it.
	Lever->Row.spots = {0.0f, -500.0f, 0.0f, 0.0f};
	Lever->Restore(0, 0.0f, true);
	if (!TestTrue(TEXT("a hero next to the lever"), SpawnHero(FVector(LeverAt.X - 60.0, LeverAt.Y, 0.0)))) return false;
	AI->OrderUseLever(Lever, false);
	TestTrue(TEXT("a closed spot falls back to the reach rule"), AI->UseSpotFallbacks == 1 && !AI->bUseSpot);
	TestEqual(TEXT("and fails nothing"), AI->UseSpotFails, 0);
	for (int32 Steps = 0; AI->LeverUses == 0 && Steps < 300; ++Steps) Advance(ei::play::LogicTick);
	TestEqual(TEXT("and the lever is used"), AI->LeverUses, 1);

	// No spots: any side within reach, as before.
	Lever->Row = ei::play::LeverRow();
	Lever->Restore(0, 0.0f, true);
	const int32 UsesBefore = AI->LeverUses;
	AI->OrderUseLever(Lever, false);
	TestFalse(TEXT("a lever without spots has none"), AI->bUseSpot);
	for (int32 Steps = 0; AI->LeverUses == UsesBefore && Steps < 300; ++Steps) Advance(ei::play::LogicTick);
	TestEqual(TEXT("and is used from beside it"), AI->LeverUses, UsesBefore + 1);

	// AUD-3fec396: a use clip that marks no hit frame switches the lever when it ends (before: halfway through it), and
	// a mark past its end switches it there too (before: that much later).
	for (const int32 HitFrame : {-1, 100000})
	{
		const FString Label = FString::Printf(TEXT("hit frame %d"), HitFrame);
		auto* Records = const_cast<TArray<ei::anim::AdbClip>*>(Data->AdbClips(Hero.Figure));
		TArray<int32> Was;
		for (ei::anim::AdbClip& Record : *Records)
		{
			Was.Add(Record.hitFrame);
			Record.hitFrame = HitFrame;
		}
		ON_SCOPE_EXIT { for (int32 I = 0; I < Was.Num(); ++I) (*Records)[I].hitFrame = Was[I]; };
		Lever->Restore(0, 0.0f, true);
		if (!TestTrue(Label + TEXT(": a hero beside the lever"), SpawnHero(FVector(LeverAt.X - 60.0, LeverAt.Y, 0.0)))) return false;
		AI->OrderUseLever(Lever, false);
		for (int32 Steps = 0; AI->State == AEIUnitAI::EState::Looting && AI->LootPhase != 2 && Steps < 300; ++Steps) Advance(ei::play::LogicTick);
		const float Clip = Unit->Figure->ClipLength();
		if (!TestTrue(Label + TEXT(": the use clip has begun"), AI->LootPhase == 2 && Clip > 0.0f
			&& Data->AdbHitFrame(Unit->Figure->Template(), Unit->Figure->CurrentClip()) == HitFrame)) return false;
		TestEqual(Label + TEXT(": the lever switches at the clip's end"), AI->ImpactIn, Clip, 0.001f);
	}
	return !HasAnyErrors();
}
#endif
