#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_shops.h"
#include "Kismet/GameplayStatics.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignArrivalFacingTest, "CursedLands.Campaign.Travel.ArrivalFacing",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignArrivalFacingTest::RunTest(const FString& Parameters)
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
	const double EntranceYaw = 140.768;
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
	if (!TestTrue(TEXT("actual entry spawns and VM identities"), Hero && Merc && Script->Start(Mode->Map, {}, {Hero, Merc}))) return false;
	const auto Facing = [](const AEIUnit* Unit, double Yaw)
	{
		return FMath::Abs(FMath::FindDeltaAngleDegrees(Unit->GetActorRotation().Yaw, Yaw)) < 0.01;
	};
	// ACC-53f4846: entrance 1 has no #deployangle, so the party faces the 64 m map's centre (game.exe
	// 0x5908d5): deploy centre (59.25, 54.25), atan2(22.25, 27.25) - 90 deg, less a quarter turn = -140.768; UE yaw
	// 140.768 (before: the camera's #view, 135.2).
	TestTrue(TEXT("fresh spawn faces the map centre with the UE sign"), Facing(Hero, EntranceYaw) && Facing(Merc, EntranceYaw));
	UEISaveGame* Save = Mode->MakeSaveGame(false);
	if (!TestTrue(TEXT("real party records and compatible campaign archive"), Save && Save->Party.Num() == 2 &&
		Save->Party[0].Merc < 0 && Save->Party[1].Merc == 1 && EIRulesProfiles::Compatible(*Save))) return false;
	Save->Party[0].Yaw = 42.0f;
	Save->Party[1].Yaw = -71.0f;
	Save->Party[0].Location = FVector(300, -400, 90);
	Save->Party[1].Location = FVector(450, -400, 90);
	Mode->LoadedSave = Save;
	TGuardValue<bool> Resume(Campaign->bArrivalResume, false);
	TGuardValue<FEIIslandReturn> Poses(Campaign->ArrivalResume, FEIIslandReturn());

	Mode->bArrival = true;
	Mode->RestoreSnapshot(*Save, {});
	TestTrue(TEXT("ordinary arrival restores party at the exact entrance slots"),
		Hero->GetActorLocation() == Mode->DeployAt[0] && Merc->GetActorLocation() == Mode->DeployAt[1]);
	TestTrue(TEXT("ordinary arrival replaces both departure headings with entrance heading"), Facing(Hero, EntranceYaw) && Facing(Merc, EntranceYaw));
	SetEntrance(2);
	Mode->RestoreSnapshot(*Save, {});
	TestTrue(TEXT("explicit body angle is independent of the entrance camera view"), Facing(Hero, -5.0) && Facing(Merc, -5.0));

	Save->Party[0].Yaw = Save->Party[1].Yaw = -5.0f;
	Mode->RestoreSnapshot(*Save, {});
	TestTrue(TEXT("already matching departure and entrance headings stay the same"), Facing(Hero, -5.0) && Facing(Merc, -5.0));
	Save->Party[0].Yaw = 73.0f;
	Save->Party[1].Yaw = -37.0f;
	Mode->bArrival = false;
	Mode->RestoreSnapshot(*Save, {});
	TestTrue(TEXT("explicit save reload keeps recorded positions and yaw"), Facing(Hero, 73.0) && Facing(Merc, -37.0) &&
		Hero->GetActorLocation() == Save->Party[0].Location && Merc->GetActorLocation() == Save->Party[1].Location);

	Mode->bArrival = true;
	Campaign->bArrivalResume = true;
	Campaign->ArrivalResume.Poses.Add({Hero->DisplayName, FVector2D(12.25, 12.25), 28.0f});
	Mode->RestoreSnapshot(*Save, {});
	TestTrue(TEXT("island return restores exact named pose yaw and XY"), Facing(Hero, 28.0) &&
		FVector2D(Hero->GetActorLocation()).Equals(FVector2D(1225, -1225), 0.01));
	TestTrue(TEXT("unmatched island return member retains its existing facing fallback"), Facing(Merc, -37.0));
	TestFalse(TEXT("all restore paths admit the actual script identities"), Mode->bScriptIdentityRestoreFailed);
	// AUD-48d85b7: the preflight estimate is the complete save, so a zone stored for a later visit counts in it.
	{
		const int64 Plain = Mode->SaveBytesNeeded();
		if (TestTrue(TEXT("the estimate serializes a save"), Plain > 0))
		{
			UEISaveGame* Other = NewObject<UEISaveGame>();
			Other->CampaignId = Campaign->CampaignId();
			for (int32 I = 0; I < 3000; ++I) Other->ScriptVars.Add(FString::Printf(TEXT("estimate_pad_%04d"), I), float(I));
			Campaign->StoreZone(TEXT("gz1d2"), Other);
			const TArray<uint8>* Stored = Campaign->ZoneBytes(TEXT("gz1d2"));
			if (TestTrue(TEXT("another zone is stored as it was left"), Stored && Stored->Num() > 50000))
			{
				const int64 With = Mode->SaveBytesNeeded();
				TestTrue(FString::Printf(TEXT("the estimate grows by the stored zone (%lld -> %lld for %d bytes; before: unchanged)"),
					Plain, With, Stored->Num()), With - Plain >= int64(Stored->Num()));
			}
		}
	}
	// AUD-39f73d0: an arrival fills the belt (the wand's spent charge comes back), a save load keeps the saved charge.
	{
		const ei::Database& Db = *Game->GetSubsystem<UEIGameDataSubsystem>()->Game().db;
		const FString Wand = TEXT("wand 1.malachite|healing");
		const std::string WandId = TCHAR_TO_UTF8(*Wand);
		if (!TestTrue(TEXT("a stock wand with a charge to lose"), ei::shops::isWand(Db, WandId) && ei::shops::energy(Db, WandId) > 0.0f)) return false;
		const FString Spent = UTF8_TO_TCHAR(ei::shops::withCharge(Db, WandId, 0.0f).c_str());
		if (!TestTrue(TEXT("the spent form carries a spent mark"), Spent.Contains(TEXT("~")) &&
			ei::shops::charge(Db, TCHAR_TO_UTF8(*Spent)) < ei::shops::energy(Db, WandId))) return false;
		Save->Party[0].bItems = true;
		Save->Party[0].QuickItems = {Spent, Wand};
		Campaign->bArrivalResume = false;  // an ordinary arrival: the poses are the entrance's
		Mode->bArrival = false;
		Mode->RestoreSnapshot(*Save, {});
		TestTrue(TEXT("a save load keeps the wand as it was saved"), Hero->QuickItems.Num() == 2 && Hero->QuickItems[0] == Spent);
		Mode->bArrival = true;
		Mode->RestoreSnapshot(*Save, {});
		if (TestEqual(TEXT("the belt is restored"), Hero->QuickItems.Num(), 2))
		{
			TestFalse(TEXT("the arrival fills the spent wand (before: it kept its spent mark)"), Hero->QuickItems[0].Contains(TEXT("~")));
			TestEqual(TEXT("to its full energy"), ei::shops::charge(Db, TCHAR_TO_UTF8(*Hero->QuickItems[0])), ei::shops::energy(Db, WandId));
			TestEqual(TEXT("an unspent wand stays as it is"), Hero->QuickItems[1], Wand);
		}
	}
	return !HasAnyErrors();
}
#endif
