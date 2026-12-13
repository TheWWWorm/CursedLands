#if WITH_DEV_AUTOMATION_TESTS
// AUD-5f07c76: the path-tracing frame target wrote the four dynamic resolution values without reading them back and
// reported the target as applied; with OperationMode held by a higher priority it said 60 FPS while dynamic resolution
// stayed off, changed the other three anyway, and restored them as game settings. Now all four are written and read
// back, or none, and the earlier values come back with their own priority.
#include "EIPTFrameTarget.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <array>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPTFrameTargetHeldTest, "CursedLands.Development.Rendering.FrameTargetHeldSetting",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIPTFrameTargetHeldTest::RunTest(const FString& Parameters)
{
	const std::array<const TCHAR*, 4> Names{TEXT("r.DynamicRes.OperationMode"), TEXT("r.DynamicRes.MinScreenPercentage"),
		TEXT("r.DynamicRes.MaxScreenPercentage"), TEXT("r.DynamicRes.FrameTimeBudget")};
	std::array<IConsoleVariable*, 4> Vars{};
	for (size_t I = 0; I < Names.size(); ++I)
	{
		Vars[I] = IConsoleManager::Get().FindConsoleVariable(Names[I]);
		if (!TestNotNull(Names[I], Vars[I])) return false;
	}
	struct FState { float Value; uint32 Priority; };
	const auto Read = [&](size_t I) { return FState{Vars[I]->GetFloat(), uint32(Vars[I]->GetFlags()) & uint32(ECVF_SetByMask)}; };
	const auto Put = [&](size_t I, float Value, EConsoleVariableFlags Priority)
	{
		Vars[I]->ClearFlags(ECVF_SetByMask);
		Vars[I]->Set(Value, Priority);
	};
	std::array<FState, 4> Start{};
	for (size_t I = 0; I < 4; ++I) Start[I] = Read(I);
	EIPTFrameTarget::ApplyTarget(0);
	ON_SCOPE_EXIT
	{
		EIPTFrameTarget::ApplyTarget(0);
		for (size_t I = 0; I < 4; ++I) Put(I, Start[I].Value, EConsoleVariableFlags(Start[I].Priority));
	};

	// The minimum set by the scalability level, the mode held off from the console (above a game setting).
	Put(1, 50.0f, ECVF_SetByScalability);
	Put(0, 0.0f, ECVF_SetByConsole);
	const FState Budget = Read(3);
	TestEqual(TEXT("a held mode refuses the target (before: 60 reported)"), EIPTFrameTarget::ApplyTarget(60), 0);
	TestEqual(TEXT("and reports none"), EIPTFrameTarget::Applied(), 0);
	TestEqual(TEXT("the mode stays off"), Vars[0]->GetFloat(), 0.0f);
	TestEqual(TEXT("the minimum is untouched (before: 65)"), Vars[1]->GetFloat(), 50.0f);
	TestEqual(TEXT("the budget is untouched"), Vars[3]->GetFloat(), Budget.Value);

	// The hold gone: the next frame's target takes all four.
	Put(0, 0.0f, ECVF_SetByScalability);
	TestEqual(TEXT("free again, the target applies"), EIPTFrameTarget::ApplyTarget(60), 60);
	TestEqual(TEXT("dynamic resolution on"), Vars[0]->GetFloat(), 2.0f);
	TestTrue(TEXT("a 60 FPS budget"), FMath::IsNearlyEqual(Vars[3]->GetFloat(), 1000.0f / 60.0f, 0.01f));

	// Off: the earlier values with their own priority (before: kept as game settings).
	TestEqual(TEXT("off"), EIPTFrameTarget::ApplyTarget(0), 0);
	TestEqual(TEXT("the mode back"), Vars[0]->GetFloat(), 0.0f);
	TestEqual(TEXT("the minimum back"), Vars[1]->GetFloat(), 50.0f);
	TestEqual(TEXT("still the scalability level's"), Read(1).Priority, uint32(ECVF_SetByScalability));
	TestEqual(TEXT("the mode's priority back"), Read(0).Priority, uint32(ECVF_SetByScalability));

	for (size_t I : {size_t(1), size_t(2), size_t(3)})
	{
		const auto Was = Read(I);
		TestEqual(TEXT("target before override"), EIPTFrameTarget::ApplyTarget(60), 60);
		Put(I, 33.33f, ECVF_SetByConsole);
		TestEqual(TEXT("CL-696: target no longer owned"), EIPTFrameTarget::ApplyTarget(60), 0);
		TestEqual(TEXT("console value retained"), Read(I).Value, 33.33f);
		TestEqual(TEXT("mode restored"), Read(0).Value, 0.f);
		Put(I, Was.Value, EConsoleVariableFlags(Was.Priority));
	}
	// A target taken back by a higher priority while in force: no longer reported.
	TestEqual(TEXT("in force again"), EIPTFrameTarget::ApplyTarget(30), 30);
	Put(0, 0.0f, ECVF_SetByConsole);
	TestEqual(TEXT("taken back: none reported"), EIPTFrameTarget::ApplyTarget(30), 0);
	TestEqual(TEXT("the minimum is the scalability level's again"), Vars[1]->GetFloat(), 50.0f);
	return !HasAnyErrors();
}
#endif
