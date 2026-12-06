#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-9554195: a zone whose lights file is missing (bLightsFound false) was lit by the parser's empty table,
// a white sun, ambient and sky. Godot's game.gd _process returns before the authored colour update when
// EILights.load_for gave null, so the level's own lights stay. The daylight subsystem now leaves them (Apply).
#include "EIDaylightSubsystem.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDaylightMissingLightsTest, "CursedLands.Rendering.Daylight.MissingLightsKeepsLevel",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIDaylightMissingLightsTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	ADirectionalLight* SunActor = World->SpawnActor<ADirectionalLight>();
	UDirectionalLightComponent* Light = SunActor ? Cast<UDirectionalLightComponent>(SunActor->GetLightComponent()) : nullptr;
	if (!TestTrue(TEXT("daylight and sun"), Day && Light)) return false;
	Day->Sun = SunActor;
	Day->Zone.allod = "gipat";
	// The level's own warm sun, and no lights file for the zone: the parser's empty table.
	const FLinearColor Level(1.0f, 0.6f, 0.3f);
	Light->SetLightColor(Level);
	const FRotator LevelTurn(-35.0f, 70.0f, 0.0f);
	SunActor->SetActorRotation(LevelTurn);
	Day->Lights = ei::daylight::parseLights(std::string());
	Day->bLightsFound = false;
	const int32 Applies = Day->Applies;
	Day->Apply(12.0f);
	TestEqual(TEXT("the hour is shown"), Day->ShownHour, 12.0f);
	TestEqual(TEXT("the hour left the level's lights alone"), Day->SkippedApplies, 1);
	TestEqual(TEXT("no colour update ran"), Day->Applies, Applies);
	TestTrue(TEXT("the level's sun colour stays (before: the empty table's white)"), Light->GetLightColor().Equals(Level, 0.01f));
	TestTrue(TEXT("the level's sun direction stays"), SunActor->GetActorRotation().Equals(LevelTurn, 0.01f));
	TestTrue(TEXT("the empty table is white: what the zone had been lit by"),
		Day->Lights.sample("sunlight", 12.0f).r == 1.0f && Day->Lights.sample("sunlight", 12.0f).g == 1.0f);
	return !HasAnyErrors();
}
#endif
