#if WITH_DEV_AUTOMATION_TESTS
// AUD-ad8cea1: a camera shake lifted the eye in a direct view too, so a first-person or shoulder eye could rise
// through a ceiling or wall and the aim moved. camera_rig.gd _process hands a direct view to direct_control.gd
// before _shake_tick: no lift, and pending shakes keep their age until the view is released. The same rule for the
// host's unit and a guest's replica (SetDirectActor).
#include "EICameraPawn.h"
#include "EICameraShake.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectShakeTest, "CursedLands.Coop.Architecture.DirectViewTakesNoShake",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIDirectShakeTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Camera = World->SpawnActor<AEICameraPawn>(Params);
	auto* Subject = World->SpawnActor<AActor>(Params);
	if (!TestTrue(TEXT("camera and subject"), Camera && Subject)) return false;
	auto* Shake = NewObject<UEICameraShakeModifier>();
	constexpr float Dt = 0.055f;
	auto Start = [&] { return Shake->AddShake(1.0f, 1.0f, 0.5f, 0.1f); };

	// The tactical view shakes.
	if (!TestTrue(TEXT("a shake starts"), Start())) return false;
	TestTrue(TEXT("tactical: the shake lifts the eye"), FMath::Abs(Shake->Advance(Camera, Dt)) > 0.01f);
	TestTrue(TEXT("tactical view shakes"), UEICameraShakeModifier::ShakesView(Camera));

	// A direct view (the guest's replica path; SetDirectTarget is the host's unit and reads the same mode).
	for (const int32 Mode : {2, 3})
	{
		Camera->SetDirectActor(Subject, nullptr, Mode, 0.0f, 0.0f);
		const int32 Pending = Shake->Pending();
		TestFalse(FString::Printf(TEXT("mode %d: a direct view takes no shake"), Mode), UEICameraShakeModifier::ShakesView(Camera));
		for (int32 I = 0; I < 40; ++I)
			TestEqual(FString::Printf(TEXT("mode %d: no lift (before: the eye rose)"), Mode), Shake->Advance(Camera, Dt), 0.0f);
		TestEqual(FString::Printf(TEXT("mode %d: the pending shake keeps its age"), Mode), Shake->Pending(), Pending);
	}
	// Released: the held shake resumes.
	Camera->SetDirectActor(nullptr, nullptr, 0, 0.0f, 0.0f);
	TestTrue(TEXT("released: shakes again"), UEICameraShakeModifier::ShakesView(Camera));
	TestTrue(TEXT("released: the held shake lifts again"), FMath::Abs(Shake->Advance(Camera, Dt)) > 0.0f);
	TestTrue(TEXT("no pawn (a menu): shakes"), UEICameraShakeModifier::ShakesView(nullptr));
	return !HasAnyErrors();
}
#endif
