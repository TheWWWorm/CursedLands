// AUD-15a7ba2: the fog's body rays take a unit's measured figure radius and its figure eye (unit_fog.gd
// _unoccluded: observer.figure_radius, u.figure_radius, eye_z). Before, they took the collision capsule, whose
// radius is capped at 0.45 m, and the capsule's half height, so a large creature partly exposed beside a wall was
// hidden where Godot shows it, and a target on a floor or in the air was aimed at from the capsule's settled foot.
#include "EIFigureComponent.h"
#include "EIFormats_fog.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnitFogBodyTest, "CursedLands.Campaign.Fog.FigureBodyRays",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIUnitFogBodyTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	const FTransform At(FVector(1600.0, 0.0, 200.0));
	AEIUnit* Big = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("a unit"), Big)) return false;
	Big->AutoPossessAI = EAutoPossessAI::Disabled;
	Big->FinishSpawning(At);
	if (!TestTrue(TEXT("a unit with a figure and a capsule"), Big->Figure && Big->GetCapsuleComponent())) return false;
	// A large creature: its measured body is twice the capsule's capped radius.
	Big->Figure->FigureRadius = 0.9f;
	FVector Feet;
	float EyeZ = 0.0f, RadiusM = 0.0f;
	UEIUnitFogSubsystem::FogBody(Big, true, Feet, EyeZ, RadiusM);
	TestTrue(TEXT("the capsule's radius is capped below the figure's"), Big->GetCapsuleComponent()->GetScaledCapsuleRadius() <= 45.0f + 0.01f);
	TestEqual(TEXT("the rays take the measured figure radius, not the capsule's"), RadiusM, 0.9f);
	TestTrue(TEXT("a target's eye is the unit's posture eye"), FMath::IsNearlyEqual(EyeZ, float(Big->EyeZ(true) / 100.0), 1e-3f));
	float Standing = 0.0f;
	UEIUnitFogSubsystem::FogBody(Big, false, Feet, Standing, RadiusM);
	TestTrue(TEXT("an observer's eye is the unit's standing eye"), FMath::IsNearlyEqual(Standing, float(Big->EyeZ(false) / 100.0), 1e-3f));
	Big->Stance = ei::play::StanceCrawl;
	UEIUnitFogSubsystem::FogBody(Big, true, Feet, EyeZ, RadiusM);
	TestTrue(TEXT("a crawling target is aimed at lower than a standing one"), EyeZ < Standing - 0.1f);

	// The side rays of a 0.9 m body pass an edge that hides a 0.45 m one: a wall across the line of sight at
	// x = 8 m from 0 to 0.55 m off it, seen from an observer at the origin.
	const auto SideClears = [](float TargetRadius)
	{
		for (const ei::fog::Ray& R : ei::fog::bodyRays(0.0f, 0.0f, 1.6f, 0.5f, 16.0f, 0.0f, 1.6f, TargetRadius))
		{
			if (FMath::Abs(R.b.x - R.a.x) < 1e-4f) continue;
			const float T = (8.0f - R.a.x) / (R.b.x - R.a.x);
			const float Y = R.a.y + (R.b.y - R.a.y) * T;
			if (Y > 0.55f) return true;  // past the wall's edge
		}
		return false;
	};
	TestFalse(TEXT("the capsule's 0.45 m body is hidden by the wall"), SideClears(0.45f));
	TestTrue(TEXT("the figure's 0.9 m body shows past it"), SideClears(RadiusM));
	return !HasAnyErrors();
}

#endif
