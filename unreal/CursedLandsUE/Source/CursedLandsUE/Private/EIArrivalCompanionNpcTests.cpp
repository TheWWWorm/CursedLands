#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-4f0cc02: a companion hired away from home (Rowdy, merc1, hired from his archive in gz2g) arrives in
// bz1g for the first time. The zone spawns its authored NPC merc1 beside the travelling companion, and with no
// stored zone record nothing removed it: two actors, and a script naming merc1 found the village one. The arrival
// now retires the zone's unhired merc<N> NPC when companion N arrives, on a first visit as on a revisit.
#include "EICampaignSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArrivalCompanionNpcTest, "CursedLands.Campaign.Travel.ArrivingCompanionReplacesItsNpc",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArrivalCompanionNpcTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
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
	if (!TestTrue(TEXT("actual campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Campaign = UEICampaignSubsystem::Get(World);
	auto* Script = UEIScriptSubsystem::Get(World);
	if (!TestTrue(TEXT("campaign mode, island state and script subsystem"), Mode && Campaign && Script)) return false;
	Mode->Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("terrain for the party and island return"), Mode->Map.Get())) return false;
	Mode->CurrentZone = TEXT("bz1g");
	Mode->CurrentMap = TEXT("basegipat");
	Mode->CurrentMob = TEXT("basecam");
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (I * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript(Sleep(200))";
	Mode->Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});

	const auto Zone = ei::daylight::zoneById(
		"#zone bz1g gipat brief\n#res\nbasegipat basecam\n"
		"#exit 1\nnone 0\n#deploy\n56 52 62.5 56.5\n#view\n135.2\n"
		"#exit 2\nnone 0\n#deploy\n10 10 14 14\n#view\n15\n#deployangle\n95\n", "bz1g");
	if (!TestTrue(TEXT("production parser reads view heading and explicit body override"), Zone.found && Zone.exits.size() == 2 &&
		!Zone.exits[0].hasDeployAngle && Zone.exits[1].hasDeployAngle && Zone.exits[1].viewDegrees == 15.0f)) return false;
	const auto SetEntrance = [&](int32 Number)
	{
		Mode->ArrivalEntrance = Number;
		const FVector2D Size = Mode->Map->SizeEI();
		const ei::Vec2 Start = ei::daylight::deployCentre(Zone, Number, float(Size.X), float(Size.Y));
		Mode->DeployYaw = -ei::daylight::deployFacingDegrees(Zone, Number, Start, float(Size.X), float(Size.Y));
	};
	SetEntrance(1);
	const FEIUnitStats Human = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"), true);
	if (!TestTrue(TEXT("stock hero appearance"), Human.bFound && !Human.Figure.IsEmpty())) return false;
	const auto Spawn = [&](const TCHAR* Name, int32 MercNumber, const FVector& Spot)
	{
		FEIUnitSpawn Spec;
		Spec.Name = Name;
		Spec.Prototype = TEXT("Human Hero");
		Spec.Template = Human.Figure;
		Spec.Complexion = Human.Complexion;
		Spec.Location = Spot;
		Spec.Yaw = Mode->DeployYaw;
		AEIUnit* Unit = Mode->SpawnUnit(Spec, true);
		if (Unit)
		{
			Unit->MercNumber = MercNumber;
			Unit->SetNameSource(Name, {ei::unitview::NameKind::Literal, TCHAR_TO_UTF8(Name)});
			Mode->Party.Add(Unit);
			Mode->DeployAt.Add(Unit->GetActorLocation());
		}
		return Unit;
	};
	AEIUnit* Hero = Spawn(TEXT("Zak"), -1, FVector(5700, -5425, 0));
	AEIUnit* Merc = Spawn(TEXT("merc1"), 1, FVector(5850, -5425, 0));
	if (!TestTrue(TEXT("hero and travelling companion"), Hero && Merc)) return false;
	// The zone's own authored units: Rowdy's village NPC and another villager.
	const auto Resident = [&](const TCHAR* Name, int32 Index, const FVector& Spot)
	{
		FEIUnitSpawn Spec;
		Spec.Name = Name;
		Spec.Prototype = TEXT("Human Hero");
		Spec.Template = Human.Figure;
		Spec.Complexion = Human.Complexion;
		Spec.Location = Spot;
		AEIUnit* Unit = Mode->SpawnUnit(Spec, false);
		if (Unit)
		{
			Unit->SpawnIndex = Index;  // SpawnUnit listed it in Units
		}
		return Unit;
	};
	AEIUnit* VillageMerc = Resident(TEXT("Merc1"), 0, FVector(3000, -3000, 0));
	AEIUnit* Elder = Resident(TEXT("Elder"), 1, FVector(3200, -3000, 0));
	if (!TestTrue(TEXT("authored residents"), VillageMerc && Elder)) return false;
	UEISaveGame* Save = Mode->MakeSaveGame(false);
	if (!TestTrue(TEXT("the trip carries companion 1"), Save && Save->Party.ContainsByPredicate([](const FEISavedUnit& P) { return P.Merc == 1; }))) return false;
	Save->Units.Reset();  // a first visit: no stored zone record
	Mode->LoadedSave = Save;
	TGuardValue<bool> Resume(Campaign->bArrivalResume, false);
	TGuardValue<FEIIslandReturn> Poses(Campaign->ArrivalResume, FEIIslandReturn());
	TestTrue(TEXT("the rule names the village NPC"), EIMercLeftWithParty(*VillageMerc, *Save, Mode->CurrentZone));
	TestFalse(TEXT("not another villager"), EIMercLeftWithParty(*Elder, *Save, Mode->CurrentZone));
	TestFalse(TEXT("not the companion itself"), EIMercLeftWithParty(*Merc, *Save, Mode->CurrentZone));
	// A reload in place keeps the zone as it is.
	Mode->bArrival = false;
	Mode->RestoreSnapshot(*Save, {});
	TestTrue(TEXT("a reload keeps the residents"), Mode->Units.Contains(VillageMerc) && Mode->Units.Contains(Elder));
	// A companion waiting after its farewell in this zone does not arrive, so its NPC stays.
	for (FEISavedUnit& P : Save->Party) if (P.Merc == 1) { P.bTravelWaiting = true; P.TravelWaitingZone = Mode->CurrentZone; }
	TestFalse(TEXT("a companion waiting here does not replace its NPC"), EIMercLeftWithParty(*VillageMerc, *Save, Mode->CurrentZone));
	for (FEISavedUnit& P : Save->Party) if (P.Merc == 1) { P.bTravelWaiting = false; P.TravelWaitingZone.Empty(); }
	// AUD-bcb4ed9: a companion who fell stays behind. His record is no arrival, so his village NPC is not retired for
	// him and a redeploy from the record refuses it (before: both took the 0 HP record in).
	for (FEISavedUnit& P : Save->Party) if (P.Merc == 1) P.bDead = true;
	TestFalse(TEXT("a fallen companion does not replace his village NPC"), EIMercLeftWithParty(*VillageMerc, *Save, Mode->CurrentZone));
	for (const FEISavedUnit& P : Save->Party)
		if (P.Merc == 1)
			for (const bool bCoop : {false, true})
			{
				FEISavedUnit Record = P;
				TestFalse(bCoop ? TEXT("co-op: a fallen companion's record is not redeployed") : TEXT("a fallen companion's record is not redeployed"),
					AEIPlayGameMode::ReturningPartyRecord(Record, bCoop));
			}
	for (FEISavedUnit& P : Save->Party) if (P.Merc == 1) P.bDead = false;
	const int32 LeftBefore = Mode->MercsLeftZone;
	Mode->bArrival = true;
	Mode->RestoreSnapshot(*Save, {});
	TestFalse(TEXT("the arrival retires the village NPC"), Mode->Units.Contains(VillageMerc));
	TestEqual(TEXT("counted as the zone's unit that left with the party"), Mode->MercsLeftZone, LeftBefore + 1);
	TestTrue(TEXT("the other villager stays"), Mode->Units.Contains(Elder));
	TestTrue(TEXT("the travelling companion stays in the party"), Mode->Party.Contains(Merc) && IsValid(Merc));
	int32 Named = 0;
	for (const AEIUnit* U : Mode->Units) Named += U && U->MobName.Equals(TEXT("merc1"), ESearchCase::IgnoreCase) ? 1 : 0;
	for (const AEIUnit* U : Mode->Party) Named += U && U->MobName.Equals(TEXT("merc1"), ESearchCase::IgnoreCase) && !Mode->Units.Contains(U) ? 1 : 0;
	TestEqual(TEXT("one merc1 actor"), Named, 1);
	return !HasAnyErrors();
}
#endif
