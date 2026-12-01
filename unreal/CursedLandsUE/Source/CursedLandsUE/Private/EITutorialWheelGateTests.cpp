#if WITH_DEV_AUTOMATION_TESTS
// AUD-f35284f: tutorial_panel.gd _usable is false while a pad wheel is open (PadInput.field.wheel_kind()), but the
// seat rule checked only the aim wheel, so a queued hint ran its display time behind the actions wheel. Both seats'
// FieldTutorialUsable now ask FieldWheelShown: the aim wheel or the pad's game wheel.
#include "EIGamepadSubsystem.h"
#include "EIGamepadWheel.h"
#include "EIPlayerController.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITutorialWheelGateTest, "CursedLands.Campaign.Tutorial.PadWheelHoldsHint",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEITutorialWheelGateTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* PC = World->SpawnActor<AEIPlayerController>();
	auto* Pad = World->GetSubsystem<UEIGamepadSubsystem>();
	if (!TestTrue(TEXT("seat and pad"), PC && Pad)) return false;
	TestFalse(TEXT("no wheel: none shown"), PC->FieldWheelShown());
	Pad->Wheel = SNew(SEIGamepadWheel);
	ON_SCOPE_EXIT { Pad->Wheel.Reset(); };
	TestFalse(TEXT("a closed pad wheel holds nothing"), PC->FieldWheelShown());
	Pad->Wheel->bOpen = true;
	TestTrue(TEXT("the open actions wheel holds the hint (before: only the aim wheel did)"), PC->FieldWheelShown());
	TestFalse(TEXT("so the seat's tutorial is not usable"), PC->FieldTutorialUsable());
	return !HasAnyErrors();
}
#endif
