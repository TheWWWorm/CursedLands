#if WITH_DEV_AUTOMATION_TESTS
// AUD-e598540 and AUD-f10bffb: the Arena views through a stage camera with no pawn, and the shared shake fell back to the camera
// eye's position, so the same blast on the watched board shook the view or not as the camera orbited or tilted.
// Godot's shake_at shakes only a camera whose parent is a CameraRig; the Arena camera hangs on its stage and takes
// none. RigOf names the seat's rig: the host's possessed camera pawn, a guest's viewed one (which the eye fallback
// also missed), none for a stage camera. This checks the three seats and that a rig-less view starts no shake.
#include "EICameraPawn.h"
#include "EICameraShake.h"
#include "Camera/CameraActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIShakeRigTest, "CursedLands.Coop.Architecture.ShakeNeedsTheSeatsRig",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIShakeRigTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	APlayerController* PC = World->SpawnActor<APlayerController>(Params);
	if (PC && !PC->PlayerCameraManager) PC->SpawnPlayerCameraManager();  // an isolated world spawns none itself
	if (!TestTrue(TEXT("a controller with its camera manager"), PC && PC->PlayerCameraManager)) return false;

	// The Arena: no pawn, a stage camera far from the board (before: its eye decided).
	ACameraActor* Stage = World->SpawnActor<ACameraActor>(FVector(0.0, 0.0, 500.0), FRotator(-60.0, 0.0, 0.0), Params);
	PC->SetViewTarget(Stage);
	TestNull(TEXT("arena: the stage camera is no rig"), UEICameraShakeModifier::RigOf(PC));
	// A blast right under the eye: before, it was admitted (0 m from the eye); now no shake.
	TestFalse(TEXT("arena: a blast under the eye starts no shake"), UEICameraShakeModifier::ShakeFor(PC, 0.0f, 0.0f, 1.0f, 0.5f, 0.1f));

	// A guest: it views its HUD camera without possessing it.
	AEICameraPawn* Rig = World->SpawnActor<AEICameraPawn>(FVector(1000.0, -2000.0, 0.0), FRotator::ZeroRotator, Params);
	if (!TestNotNull(TEXT("a camera rig"), Rig)) return false;
	PC->SetViewTarget(Rig);
	TestEqual(TEXT("guest: the viewed rig"), UEICameraShakeModifier::RigOf(PC), static_cast<const AEICameraPawn*>(Rig));
	TestTrue(TEXT("guest: a blast at the rig's point shakes"), UEICameraShakeModifier::ShakeFor(PC, 10.0f, 20.0f, 1.0f, 0.5f, 0.1f));
	TestFalse(TEXT("guest: one 30 m away does not"), UEICameraShakeModifier::ShakeFor(PC, 40.0f, 20.0f, 1.0f, 0.5f, 0.1f));

	// The host: its possessed rig.
	PC->Possess(Rig);
	PC->SetViewTarget(Rig);
	TestEqual(TEXT("host: the possessed rig"), UEICameraShakeModifier::RigOf(PC), static_cast<const AEICameraPawn*>(Rig));
	TestFalse(TEXT("host: its own view is not held"), UEICameraShakeModifier::HeldView(PC));
	TestTrue(TEXT("host: a blast at the rig's point shakes"), UEICameraShakeModifier::ShakeFor(PC, 10.0f, 20.0f, 1.0f, 0.5f, 0.1f));

	// AUD-f10bffb: a held shot (a dialogue camera) while shakes are pending: no lift, no ageing, the held eye admits.
	auto* Shake = Cast<UEICameraShakeModifier>(PC->PlayerCameraManager->FindCameraModifierByClass(UEICameraShakeModifier::StaticClass()));
	if (!TestNotNull(TEXT("the shake modifier"), Shake)) return false;
	PC->SetViewTarget(Stage);
	PC->PlayerCameraManager->UpdateCamera(0.0f);
	TestTrue(TEXT("held: the dialogue shot is a held view"), UEICameraShakeModifier::HeldView(PC));
	const int32 Pending = Shake->Pending();
	for (int32 I = 0; I < 20; ++I)
	{
		FMinimalViewInfo Pov;
		Pov.Location = FVector(0.0, 0.0, 500.0);
		Shake->ModifyCamera(0.055f, Pov);
		TestEqual(TEXT("held: the shot does not move (before: lifted)"), Pov.Location.Z, 500.0);
	}
	TestEqual(TEXT("held: the pending shakes keep their age (before: aged out)"), Shake->Pending(), Pending);
	// The held eye (above the origin) admits a blast under it, not one at the rig 22 m away.
	TestTrue(TEXT("held: a blast under the held eye shakes"), UEICameraShakeModifier::ShakeFor(PC, 0.0f, 0.0f, 1.0f, 0.5f, 0.1f));
	TestFalse(TEXT("held: one at the rig's point, 22 m from the eye, does not"), UEICameraShakeModifier::ShakeFor(PC, 10.0f, 20.0f, 1.0f, 0.5f, 0.1f));
	// Released: the queue lifts again.
	PC->SetViewTarget(Rig);
	FMinimalViewInfo After;
	Shake->ModifyCamera(0.055f, After);
	TestTrue(TEXT("released: the shakes lift the view again"), After.Location.Z != 0.0);
	TestNull(TEXT("no controller: no rig"), UEICameraShakeModifier::RigOf(nullptr));
	return !HasAnyErrors();
}
#endif
