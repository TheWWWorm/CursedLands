// AUD-72cfb23 / CL-170: the listener follows the view the local player sees. A held view (a dialogue shot camera, a
// replica's camera) hears from its eye (game_sound.gd _update_listener, rig.held); before, the listener stayed where
// the camera pawn had been, and Play3D judged every impact near the shown view out of hearing.
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"
#include "Camera/CameraActor.h"
#include "Engine/StaticMeshActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAudioListenerViewTest, "CursedLands.Audio.ListenerFollowsTheShownView",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEIAudioListenerViewTest::RunTest(const FString& Parameters)
{
	// The running game's own world and local player: the listener is the local player's (GetFirstLocalPlayerController).
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && W->IsGameWorld()) { World = W; break; }
	if (!TestNotNull(TEXT("the running game world"), World)) return false;
	APlayerController* PC = GEngine->GetFirstLocalPlayerController(World);
	UEIAudioSubsystem* Audio = World->GetSubsystem<UEIAudioSubsystem>();
	if (!TestTrue(TEXT("its local controller and audio"), PC && Audio)) return false;
	AActor* Before = PC->GetViewTarget();
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEICameraPawn* Cam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
	ACameraActor* Shot = World->SpawnActor<ACameraActor>(FVector(7000, -2000, 900), FRotator(-10, 180, 0), Spawn);
	ON_SCOPE_EXIT
	{
		PC->SetViewTarget(Before);
		if (Shot) Shot->Destroy();
		if (Cam) Cam->Destroy();
	};
	if (!TestTrue(TEXT("a camera pawn and a shot camera"), Cam && Cam->Camera && Shot)) return false;

	// The ordinary view: the camera pawn's look-at point.
	PC->SetViewTarget(Cam);
	Audio->Tick(0.02f);
	TestTrue(TEXT("the listener is the camera pawn's point"), Audio->bListenerSet && FVector::Dist2D(Audio->ListenerAt, FVector(1000, -2000, 0)) < 1.0);

	// A dialogue shot: a camera 60 m away, facing back. The listener hears from its eye and looks along it.
	PC->SetViewTarget(Shot);
	if (!TestTrue(TEXT("the shot is the view target"), PC->GetViewTarget() == Shot)) return false;
	Audio->Tick(0.02f);
	const FVector Eye = Shot->GetCameraComponent()->GetComponentLocation();
	TestTrue(TEXT("the listener follows the held view's eye"), FVector::Dist(Audio->ListenerAt, Eye) < 1.0);
	FVector At, Front, Right;
	PC->GetAudioListenerPosition(At, Front, Right);
	TestTrue(TEXT("the engine's listener is the eye, facing along the view"), FVector::Dist(At, Eye) < 1.0 && FVector::DotProduct(Front.GetSafeNormal2D(), FVector(-1, 0, 0)) > 0.99);

	// Back to the camera pawn: its point again.
	PC->SetViewTarget(Cam);
	Audio->Tick(0.02f);
	TestTrue(TEXT("the listener returns to the camera pawn"), FVector::Dist2D(Audio->ListenerAt, FVector(1000, -2000, 0)) < 1.0);

	// CL-415: a direct view (first person) of a body 60 m from where the tactical camera stands. The listener hears from
	// the body and faces the view (direct_control.gd's rig on the subject); before, it stayed at the camera pawn's point,
	// so the hero's own strikes 60 m on were out of hearing.
	AStaticMeshActor* Body = World->SpawnActor<AStaticMeshActor>(FVector(7000, -2000, 100), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("a body to look through"), Body)) return false;
	Body->GetStaticMeshComponent()->SetMobility(EComponentMobility::Movable);  // it walks on below
	ON_SCOPE_EXIT { Cam->SetDirectActor(nullptr, nullptr, 1, 0.0f, -7.0f); Body->Destroy(); };
	Cam->SetDirectActor(Body, nullptr, 3, 90.0f, -7.0f);
	TestTrue(TEXT("the body is the direct subject"), Cam->DirectSubject() == Body);
	Audio->Tick(0.02f);
	TestTrue(TEXT("the listener hears from the direct subject"), FVector::Dist2D(Audio->ListenerAt, Body->GetActorLocation()) < 1.0);
	PC->GetAudioListenerPosition(At, Front, Right);
	TestTrue(TEXT("and faces the direct view"), FVector::DotProduct(Front.GetSafeNormal2D(), FVector(0, 1, 0)) > 0.99);
	Body->SetActorLocation(FVector(9000, -2000, 100));
	Audio->Tick(0.02f);
	TestTrue(TEXT("it walks on with the subject"), FVector::Dist2D(Audio->ListenerAt, FVector(9000, -2000, 0)) < 1.0);
	// The tactical view again: the camera pawn's point.
	Cam->SetDirectActor(nullptr, nullptr, 1, 0.0f, -7.0f);
	Audio->Tick(0.02f);
	TestTrue(TEXT("out of the direct view the camera pawn's point again"), FVector::Dist2D(Audio->ListenerAt, FVector(1000, -2000, 0)) < 1.0);
	return true;
}

#endif
