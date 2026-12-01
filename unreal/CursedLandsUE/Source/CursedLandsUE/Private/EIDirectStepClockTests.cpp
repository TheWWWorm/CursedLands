#if WITH_DEV_AUTOMATION_TESTS
// CL-530 (split from AUD-0f2e908): during a strafing strike the upper body plays an attack while the direct pose walks
// the feet. The steps read the attack's frames and record (its own step frames, or none) and ignored a reverse walk.
// ground_marks.gd _step_frames follows the direct pose's lower clip at its phase, its direction included.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIFormats_marks.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectStepClockTest, "CursedLands.Campaign.GroundMarks.MovingAttackSteps",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectStepClockTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	const auto Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("a prototype for the stats"), Stats.bFound)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	auto* Unit = World->SpawnActor<AEIUnit>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("a unit"), Unit)) return false;
	Unit->SetActorTickEnabled(false);
	Unit->Prototype = TEXT("Human Hero");
	Unit->ApplyStats(Stats);
	FEIUnitSpawn Look;
	Look.Prototype = Unit->Prototype;
	Look.Template = TEXT("unhuma");
	if (!TestTrue(TEXT("the figure loads"), Unit->SetupGear(Look) && Unit->Figure)) return false;
	UEIFigureComponent* Figure = Unit->Figure;
	Figure->SetComponentTickEnabled(false);
	const FString Template = Figure->Template();
	const FString Attack = Data->PickClip(Template, TEXT("attack"), int32(ei::anim::ST_ATTACK));
	if (!TestFalse(TEXT("an attack clip"), Attack.IsEmpty())) return false;
	TestTrue(TEXT("the attack plays"), Figure->Play(Attack, 1.0f, 0.0f, true));

	FString Clip;
	float Frame = 0.0f;
	bool bReverse = false;
	TestFalse(TEXT("no direct pose: the authored clip's clock"), Figure->DirectStepClock(Clip, Frame, bReverse));

	// Strafing forward at a walk while the attack plays.
	const auto Run = [&](float Angle, int32& Steps, bool& bAnyReverse, FString& Lower)
	{
		Steps = 0;
		bAnyReverse = false;
		Figure->SetDirectMotion(true, true, false, Angle, 1.5f, 0);
		float Prev = -1.0f;
		for (int32 I = 0; I < 120; ++I)
		{
			Figure->TickComponent(0.05f, LEVELTICK_All, nullptr);
			FString C = Figure->CurrentClip();
			float F = Figure->ClipFrame();
			bool bRev = false;
			if (!Figure->DirectStepClock(C, F, bRev)) continue;
			Lower = C;
			bAnyReverse |= bRev;
			const ei::anim::AdbClip* Rec = Data->AdbRecord(Template, C);
			if (Prev >= 0.0f && Rec && ei::marks::stepCrossed(Rec->steps, Prev, F, bRev) >= 0) ++Steps;
			Prev = F;
		}
	};
	int32 Steps = 0;
	bool bAnyReverse = false;
	FString Lower;
	Run(0.0f, Steps, bAnyReverse, Lower);
	TestTrue(FString::Printf(TEXT("the feet walk their own clip (%s), not the attack"), *Lower), !Lower.IsEmpty() && Lower != Attack);
	TestTrue(FString::Printf(TEXT("the moving attack leaves steps (%d; before: none)"), Steps), Steps >= 2);
	TestFalse(TEXT("walking forward is not reversed"), bAnyReverse);
	TestEqual(TEXT("the upper body still plays the attack"), Figure->CurrentClip(), Attack);
	return !HasAnyErrors();
}
#endif
