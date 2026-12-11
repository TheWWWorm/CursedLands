#if WITH_DEV_AUTOMATION_TESTS
// PAR-8b08698: arriving in a zone, game.exe's camera takes the entrance's #view heading (Redeploy 0x590700 sends it to
// every player) after the distance and pitch the player had when last leaving a battle zone (LeaveZone 0x57a780
// SaveView 7, RestoreView 0x4108d0). The port's camera kept its fixed start yaw and reset the view on every zone.
// The seat rule FieldZoneView (both seats; a guest gets the entrance in its baseline) now applies both.
#include "EICameraPawn.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_camera.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArrivalViewTest, "CursedLands.Campaign.Camera.ArrivalTakesTheEntranceView",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArrivalViewTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance with the game's data"), Game)) return false;
	UEICampaignSubsystem* Campaign = Game->GetSubsystem<UEICampaignSubsystem>();
	UEIGameDataSubsystem* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign and data"), Campaign && Data)) return false;
	const FEIZoneView KeptBefore = Campaign->LeftBattleView;
	const int32 Style = EIOptions::Get("camera_style");
	ON_SCOPE_EXIT
	{
		Campaign->LeftBattleView = KeptBefore;
		EIOptions::Set("camera_style", Style);
	};
	EIOptions::Set("camera_style", 0);  // the Original style, game.exe's camera

	// A battle zone with an entrance's #view, and a village.
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(Data->Game().text("map.txt"));
	const ei::daylight::Zone* Battle = nullptr;
	int32 Entrance = 0;
	for (const ei::daylight::Zone& Z : C.zones)
	{
		if (Z.type != "game" || Z.id == "gz20g") continue;
		for (int32 I = 0; I < int32(Z.exits.size()) && !Battle; ++I)
			if (Z.exits[size_t(I)].viewDegrees != 0.0f)
			{
				Battle = &Z;
				Entrance = I + 1;
			}
		if (Battle) break;
	}
	const ei::daylight::Zone* Village = nullptr;
	for (const ei::daylight::Zone& Z : C.zones)
		if (Z.type == "brief" && !Z.exits.empty()) { Village = &Z; break; }
	if (!TestTrue(TEXT("a battle zone whose entrance has a #view, and a village"), Battle && Village)) return false;
	const float View = Battle->exits[size_t(Entrance - 1)].viewDegrees;
	const FString BattleId = UTF8_TO_TCHAR(Battle->id.c_str()), VillageId = UTF8_TO_TCHAR(Village->id.c_str());
	AddInfo(FString::Printf(TEXT("%s entrance %d #view %.0f; village %s"), *BattleId, Entrance, View, *VillageId));

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* PC = World->SpawnActor<AEIPlayerController>();
	auto* Camera = World->SpawnActor<AEICameraPawn>();
	if (!TestTrue(TEXT("a seat and its camera"), PC && Camera)) return false;
	PC->Possess(Camera);
	if (!TestTrue(TEXT("the seat's camera"), PC->SeatCamera() == Camera)) return false;

	// A village arrival keeps its own start view; the seat only notes it is not in a battle zone.
	const float YawBefore = Camera->ViewYaw();
	PC->FieldZoneView(VillageId, 1);
	TestFalse(TEXT("a village is no battle zone"), Camera->bInBattleZone);
	TestEqual(TEXT("a village arrival leaves the view"), Camera->ArrivalViews, 0);
	TestEqual(TEXT("and its yaw"), Camera->ViewYaw(), YawBefore);

	// The first battle arrival: the #view heading, at the style's start view (nothing kept yet).
	Campaign->LeftBattleView = FEIZoneView();
	PC->FieldZoneView(BattleId, Entrance);
	TestTrue(TEXT("a battle zone"), Camera->bInBattleZone);
	// Before: the fixed start yaw whatever the entrance.
	TestEqual(TEXT("the camera faces the entrance's #view"), Camera->ViewYaw(), ei::camera::arrivalYaw(View));
	FVector At;
	float Yaw = 0.0f, Distance = 0.0f, Tilt = 0.0f;
	Camera->GetPose(At, Yaw, Distance, Tilt);
	TestEqual(TEXT("the style's start distance"), Distance, ei::camera::DefaultDistance * 100.0f);
	TestEqual(TEXT("and pitch"), Tilt, 45.0f);
	TestTrue(TEXT("the first tick keeps it"), Camera->StyleStarted());

	// The view kept as the seat left a battle zone comes back with the heading.
	Campaign->LeftBattleView = {true, false, 4200.0f, 55.0f};
	PC->FieldZoneView(BattleId, Entrance);
	Camera->GetPose(At, Yaw, Distance, Tilt);
	// Before: 30 m and 45 degrees on every zone.
	TestEqual(TEXT("the kept distance"), Distance, 4200.0f);
	TestEqual(TEXT("the kept pitch"), Tilt, 55.0f);
	TestEqual(TEXT("still the #view heading"), Yaw, ei::camera::arrivalYaw(View));
	// A load (no entrance) only notes the zone.
	const int32 Views = Camera->ArrivalViews;
	PC->FieldZoneView(BattleId, 0);
	TestEqual(TEXT("a load is no arrival"), Camera->ArrivalViews, Views);

	// Leaving the battle zone keeps the seat's view for the next arrival (SaveView 7).
	Camera->SetStyleView(3500.0f, 50.0f, false);
	Campaign->LeftBattleView = FEIZoneView();
	// The level change ends the camera (an isolated world never began play, so Destroy would not route it).
	Camera->EndPlay(EEndPlayReason::LevelTransition);
	const FEIZoneView& Kept = Campaign->LeftBattleView;
	TestTrue(TEXT("the battle view is kept as the world ends"), Kept.bSet && !Kept.bModern);
	TestEqual(TEXT("its distance"), Kept.Distance, 3500.0f);
	TestEqual(TEXT("its pitch"), Kept.Angle, 50.0f);
	return !HasAnyErrors();
}
#endif
