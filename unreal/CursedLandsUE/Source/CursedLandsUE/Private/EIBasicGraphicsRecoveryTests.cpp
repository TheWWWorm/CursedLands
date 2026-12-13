#if WITH_DEV_AUTOMATION_TESTS
// AUD-c3c9731: CrashReportBox's "Use basic graphics" is gfx_detect.gd original_recovery_values: the Low preset without
// automatic detection or antialiasing, the first frame cap, render scale at most 2, and the box closes when it saved.
#include "EIDiagnostics.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Layout/Children.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

namespace
{
bool HoldsLabel(const TSharedRef<SWidget>& W, const FString& Label)
{
	if (W->GetType() == FName(TEXT("STextBlock")) && StaticCastSharedRef<STextBlock>(W)->GetText().ToString() == Label) return true;
	if (FChildren* Kids = W->GetChildren())
		for (int32 I = 0; I < Kids->Num(); ++I)
			if (HoldsLabel(Kids->GetChildAt(I), Label)) return true;
	return false;
}
TSharedPtr<SButton> FindButton(const TSharedRef<SWidget>& W, const FString& Label)
{
	if (W->GetType() == FName(TEXT("SButton")) && HoldsLabel(W, Label)) return StaticCastSharedRef<SButton>(W);
	if (FChildren* Kids = W->GetChildren())
		for (int32 I = 0; I < Kids->Num(); ++I)
			if (TSharedPtr<SButton> Found = FindButton(Kids->GetChildAt(I), Label)) return Found;
	return nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBasicGraphicsRecoveryTest, "CursedLands.Options.UseBasicGraphicsRecoversFully",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBasicGraphicsRecoveryTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	UEIDiagnostics* Diagnostics = GI ? GI->GetSubsystem<UEIDiagnostics>() : nullptr;
	if (!TestNotNull(TEXT("the diagnostics subsystem"), Diagnostics)) return false;
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT { EIOptions::Commit(Before); };
	ei::options::Values Start = Before;
	Start["auto_graphics"] = 1;
	Start["q_aa"] = 1;
	Start["fps_limit"] = 0;
	Start["render_scale"] = 4;
	if (!TestTrue(TEXT("the starting options are accepted"), EIOptions::Commit(Start))) return false;
	if (!TestTrue(TEXT("automatic detection is on and the frame cap off"), EIOptions::Get("auto_graphics") == 1 && EIOptions::Get("fps_limit") == 0)) return false;

	bool bClosed = false;
	const TSharedRef<SWidget> Box = Diagnostics->MakeBox(GI->GetWorld(), false, [&bClosed] { bClosed = true; });
	const TSharedPtr<SButton> Basic = FindButton(Box, EIText::T(TEXT("Use basic graphics")));
	if (!TestTrue(TEXT("the recovery button is in the box"), Basic.IsValid())) return false;
	Basic->SimulateClick();  // the press of the button (a non-shipping build's hook)
	TestTrue(TEXT("the box closes once the options are saved (before: it stayed up)"), bClosed);
	TestEqual(TEXT("automatic graphics detection is off (before: on)"), EIOptions::Get("auto_graphics"), 0);
	TestEqual(TEXT("antialiasing is off"), EIOptions::Get("q_aa"), 0);
	TestEqual(TEXT("the first frame cap"), EIOptions::Get("fps_limit"), 1);
	TestTrue(TEXT("render scale is at most 2"), EIOptions::Get("render_scale") <= 2);
	const auto Low = EIGraphicsSettings::PresetValues(2);
	if (const auto Mode = Low.find("lighting_mode"); Mode != Low.end())
		TestEqual(TEXT("the lighting mode is the Low preset's"), EIOptions::Get("lighting_mode"), Mode->second);
	return !HasAnyErrors();
}
#endif
