#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-1310cf7: the minimap's picture, marks and click conversion centred on the tactical camera pawn, so in
// shoulder or first-person view with the tactical camera detached the viewed unit could walk out of the inset.
// minimap.gd _center takes the direct view's subject; both seats' minimaps now read AEIHUD::MinimapCentre.
#include "EIAmbientLife.h"
#include "EICameraPawn.h"
#include "EIHUD.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMinimapDirectCentreTest, "CursedLands.Campaign.Hud.MinimapDirectCentre",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIMinimapDirectCentreTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEICameraPawn* Cam = World->SpawnActor<AEICameraPawn>(AEICameraPawn::StaticClass(), FTransform(FVector(1000.0, 1000.0, 0.0)), Spawn);
    AEIUnit* Hero = World->SpawnActor<AEIUnit>(AEIUnit::StaticClass(), FTransform(FVector(9000.0, -4000.0, 100.0)), Spawn);
    if (!TestTrue(TEXT("camera and hero"), Cam && Hero)) return false;
    Cam->SetActorLocation(FVector(1000.0, 1000.0, 0.0));
    TestTrue(TEXT("the tactical view centres on the camera's look-at point"), AEIHUD::MinimapCentre(Cam).Equals(Cam->GetActorLocation()));
    Cam->SetDirectTarget(Hero, 2, 0.0f, -7.0f);  // shoulder view of a hero 90 m away from the detached camera
    TestTrue(TEXT("a direct view centres on its subject (before: the tactical pawn)"), AEIHUD::MinimapCentre(Cam).Equals(Hero->GetActorLocation()));
    Cam->SetDirectTarget(Hero, 1, 0.0f, -7.0f);  // back to tactical
    TestTrue(TEXT("the tactical view again centres on the camera"), AEIHUD::MinimapCentre(Cam).Equals(Cam->GetActorLocation()));
    TestTrue(TEXT("no camera: the origin"), AEIHUD::MinimapCentre(nullptr).IsZero());
    // PAR-4f2e997: the ambient particles, wildlife and fish centre on the same point (ambient_life.gd: game.rig).
    TestTrue(TEXT("ambient: tactical view at the camera"), AEIAmbientLife::ViewCentre(Cam).Equals(Cam->GetActorLocation()));
    Cam->SetDirectTarget(Hero, 3, 0.0f, 0.0f);  // first person, 90 m from the detached camera
    TestTrue(TEXT("ambient: a direct view centres on its subject (before: the tactical pawn)"), AEIAmbientLife::ViewCentre(Cam).Equals(Hero->GetActorLocation()));
    Cam->SetDirectTarget(Hero, 1, 0.0f, -7.0f);
    TestTrue(TEXT("ambient: another actor centres on itself"), AEIAmbientLife::ViewCentre(Hero).Equals(Hero->GetActorLocation()));
    return !HasAnyErrors();
}
#endif
