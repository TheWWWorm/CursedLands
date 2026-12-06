#if WITH_DEV_AUTOMATION_TESTS
// AUD-257de75: the AMD and NVIDIA frame generation rows are stored apart, and FSR's gate took its own option alone, so
// a profile asking for both (an older or imported options file) admitted FSR beside DLSS's gate. The Options row shows
// DLSS for such a profile (ei::options::merged::frames); FSR's request now yields to it.
#include "EIFsr.h"
#include "EIOptions.h"
#include "EIFormats_options.h"
#include "EICampaignViewController.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFrameGenOneProviderTest, "CursedLands.Development.Rendering.FrameGenerationOneProvider",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFrameGenOneProviderTest::RunTest(const FString& Parameters)
{
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIOptions::Preview(Before);};
	const auto Rows = [](int32 Dlss, int32 Fsr) { EIOptions::Preview({{"rtx_frame_generation", Dlss}, {"fsr_frame_generation", Fsr}}); };

	// Both asked for: the row shows DLSS, and FSR's gate does not take the request (before: it did).
	Rows(1, 2);
	TestEqual(TEXT("the row shows DLSS"), ei::options::merged::frames(EIOptions::Values(), {1, 2}), int(ei::options::merged::DlssFrames));
	TestFalse(TEXT("FSR yields to DLSS"), EIFsr::ViewGate().option);

	// Control: FSR alone is FSR's request.
	Rows(0, 2);
	TestTrue(TEXT("FSR alone asks"), EIFsr::ViewGate().option);
	Rows(0, 0);
	TestFalse(TEXT("neither"), EIFsr::ViewGate().option);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFrameGenViewBlockTest, "CursedLands.Development.Rendering.FrameGenerationViewBlocked",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFrameGenViewBlockTest::RunTest(const FString& Parameters)
{
	// AUD-ad440b4: the shared FSR / DLSS view gate read a few HUD flags; a seat whose camera is blocked (the loading
	// cover, a conversation, the aim wheel, a local panel: AEICampaignViewController::FieldCameraBlocked) kept the
	// generator requested. The gate now counts that seat's camera block, as fsr_graphics.gd's campaign gate does.
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	auto* Seat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
	if (!Seat || !EIFsr::ViewGate().campaignView)
	{
		AddWarning(TEXT("no campaign view in this run: the gate's view checks are not reached"));
		return true;
	}
	const bool bWas = Seat->bAimWheelOpen;
	ON_SCOPE_EXIT {Seat->bAimWheelOpen = bWas;};
	Seat->bAimWheelOpen = false;
	const bool bBlockedBefore = Seat->FieldCameraBlocked();
	if (!bBlockedBefore) TestFalse(TEXT("an open field is not blocked"), EIFsr::ViewGate().hudPanel);
	Seat->bAimWheelOpen = true;
	TestTrue(TEXT("the seat's camera is blocked"), Seat->FieldCameraBlocked());
	TestTrue(TEXT("the gate holds the generator (before: requested)"), EIFsr::ViewGate().hudPanel);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFrameGenPanelTest, "CursedLands.Development.Rendering.FrameGenerationThroughPanels",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFrameGenPanelTest::RunTest(const FString& Parameters)
{
	// CL-565: an open panel (Tab objectives, the journal, the aim wheel) turned frame generation off and on again,
	// and each switch made the UI blink. The view gate still sees the panel, but it no longer blocks generation.
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	auto* Seat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
	if (!Seat || !EIFsr::ViewGate().campaignView)
	{
		AddWarning(TEXT("no campaign view in this run: the gate's view checks are not reached"));
		return true;
	}
	const bool bWas = Seat->bAimWheelOpen;
	ON_SCOPE_EXIT {Seat->bAimWheelOpen = bWas;};
	const auto Blocks = [](const char* Name)
	{
		for (const std::string& B : ei::fsr::blockers(EIFsr::ViewGate())) if (B == Name) return true;
		return false;
	};
	Seat->bAimWheelOpen = true;
	const ei::fsr::Gate Open = EIFsr::ViewGate();
	TestTrue(TEXT("the gate sees the panel"), Open.hudPanel);
	TestFalse(TEXT("an open panel does not stop generation (before: hud_panel)"), Blocks("hud_panel"));
	ei::fsr::Gate Live = Open;
	Live.option = Live.supported = Live.swapchain = Live.focused = true;
	Live.loading = Live.movie = Live.conversation = false;
	TestTrue(TEXT("with the option on, a panel keeps generating"), ei::fsr::generates(Live));
	return !HasAnyErrors();
}
#endif
