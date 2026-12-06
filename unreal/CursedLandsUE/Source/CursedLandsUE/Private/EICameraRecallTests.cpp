#if WITH_DEV_AUTOMATION_TESTS
// AUD-d9e950d: a camera shortcut's recall (camera_rig.gd view_slot) stops every motion of both styles, and the Original
// style keeps its own distance limits (3..70 m, a village's 30 m) instead of the Modern ceiling; North stops the
// Original's turn as well. Before, a stored 80 m Original view came back at the Modern 45 or 72 m and the pan, turn
// and zoom carried on after the jump.
#include "EICameraPawn.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

class FEICameraRecallTest : public FAutomationTestBase
{
public:
	FEICameraRecallTest(const FString& InName) : FAutomationTestBase(InName, false) {}
	virtual EAutomationTestFlags GetTestFlags() const override { return EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter; }
	virtual bool IsStressTest() const { return false; }
	virtual uint32 GetRequiredDeviceNum() const override { return 1; }
	virtual FString GetTestSourceFileName() const override { return __FILE__; }
	virtual int32 GetTestSourceFileLine() const override { return __LINE__; }
protected:
	virtual void GetTests(TArray<FString>& OutBeautifiedNames, TArray<FString>& OutTestCommands) const override
	{
		OutBeautifiedNames.Add(TEXT("CursedLands.Campaign.Camera.ShortcutRecallStopsAndKeepsLimits"));
		OutTestCommands.Add(FString());
	}
	virtual FString GetBeautifiedTestName() const override { return TEXT("CursedLands.Campaign.Camera.ShortcutRecallStopsAndKeepsLimits"); }

	static void Move(AEICameraPawn* P)
	{
		P->PanVelocity = FVector2D(300.0f, 120.0f);
		P->TurnVelocity = 40.0f;
		P->OrigPanV = FVector2D(5.0f, 2.0f);
		P->OrigYawV = 1.5f;
		P->OrigPitchV = 0.7f;
		P->OrigZoomV = 3.0f;
		P->OrigYawT = 2.0f;
		P->OrigPitchT = 1.0f;
		P->Original.Drag = FVector2D(8.0f, 4.0f);
	}
	bool Stopped(const TCHAR* What, const AEICameraPawn* P)
	{
		const bool bStill = !P->HasMotion() && P->OrigYawT == 0.0f && P->OrigPitchT == 0.0f && P->Original.Drag.IsNearlyZero();
		TestTrue(What, bStill);
		return bStill;
	}

	virtual bool RunTest(const FString& Parameters) override
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
			.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEICameraPawn* P = World->SpawnActor<AEICameraPawn>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!TestNotNull(TEXT("a camera rig"), P)) return false;

		const ei::camera::DistanceLimits& Field = ei::camera::distanceLimits(false);
		// The Original style on the field: a stored 80 m view keeps the field's 70 m limit, not the Modern ceiling.
		Move(P);
		P->SetStyleView(8000.0f, 50.0f, false);
		TestEqual(TEXT("original: the field's own 70 m limit (before: the Modern ceiling)"), P->Distance, Field.maxLimit * 100.0f);
		Stopped(TEXT("original recall: every motion stops (before: the pan and zoom carried on)"), P);
		// Below its near limit too.
		P->SetStyleView(100.0f, 50.0f, false);
		TestEqual(TEXT("original: the field's near limit"), P->Distance, Field.minLimit * 100.0f);
		// The Modern style keeps its own range.
		Move(P);
		P->SetStyleView(100000.0f, 0.0f, true);
		TestEqual(TEXT("modern: its own ceiling"), P->Distance, P->MaxDistance);
		Stopped(TEXT("modern recall: every motion stops"), P);
		// A village (a look circle): the Original's 30 m.
		const ei::camera::DistanceLimits& Village = ei::camera::distanceLimits(true);
		P->SetLookLimit(ei::controls::Circle{0.0f, 0.0f, 50.0f});
		P->SetStyleView(8000.0f, 50.0f, false);
		TestEqual(TEXT("original in a village: its 30 m limit"), P->Distance, Village.maxLimit * 100.0f);
		// North stops either style's turn (before: the Original's kept turning).
		Move(P);
		P->TurnNorth();
		TestEqual(TEXT("north: the modern turn stops"), P->TurnVelocity, 0.0f);
		TestEqual(TEXT("north: the original turn stops"), P->OrigYawV, 0.0f);
		TestEqual(TEXT("north: the original turn target clears"), P->OrigYawT, 0.0f);
		return !HasAnyErrors();
	}
};
namespace { FEICameraRecallTest FEICameraRecallTestInstance(TEXT("FEICameraRecallTest")); }
#endif
