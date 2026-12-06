#if WITH_DEV_AUTOMATION_TESTS
// AUD-a4f379d: the Options pad-binding page named the buttons with ei::pad::family(choice, 0, "", false), no
// hardware: on Auto a DualSense showed Xbox names there while the game showed PlayStation ones. The page now asks the
// pad subsystem (UEIGamepadSubsystem::FamilyFor), with the draft pad_glyphs value, as the game does.
#include "EIFormats_gamepad.h"
#include "EIGamepadGlyph.h"
#include "EIGamepadSubsystem.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsPadGlyphTest, "CursedLands.Options.PadPageGlyphsFollowThePad",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIOptionsPadGlyphTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
	UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
	UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(World);
	if (!TestTrue(TEXT("the game's viewport world and its pad"), World && Pad)) return false;
	const ei::options::Values Before = EIOptions::Values();
	ON_SCOPE_EXIT {EIOptions::Commit(Before); Pad->HardwareForTest.Reset();};

	TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
	TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
	Viewport->AddViewportWidgetContent(Panel, 1005);
	ON_SCOPE_EXIT {Viewport->RemoveViewportWidgetContent(Panel);};
	Panel->Setup(World, nullptr, nullptr, Box);
	Panel->Open(nullptr, false);
	ON_SCOPE_EXIT {Panel->Close();};
	Panel->ShowGroup(ei::options::PadButtonsGroup);
	Panel->Values["pad_glyphs"] = 0;  // Auto

	// A row whose main button is named differently on a PlayStation and an Xbox pad (Cross / A).
	FString Action;
	std::string Primary;
	for (const auto& [R, Row] : Panel->Rows)
	{
		const auto Shown = ei::pad::bindingPresentation(Panel->PadKeys, TCHAR_TO_UTF8(*Row.Name), "ps");
		if (!Shown.primary.empty() && EIGamepadGlyph::ButtonName(Shown.primary, "ps") != EIGamepadGlyph::ButtonName(Shown.primary, "xbox"))
		{
			Action = Row.Name;
			Primary = Shown.primary;
			break;
		}
	}
	if (!TestFalse(TEXT("a pad action whose button names differ by family"), Action.IsEmpty())) return false;
	// The help's "Main button: NAME" (case-sensitive: "A" is in every sentence otherwise).
	const FString PsName = TEXT(": ") + EIGamepadGlyph::ButtonName(Primary, "ps"), XboxName = TEXT(": ") + EIGamepadGlyph::ButtonName(Primary, "xbox");

	Pad->HardwareForTest = TEXT("GameInput::DualSense");
	TestEqual(TEXT("the pad subsystem reads a DualSense on Auto as PlayStation"), FString(UTF8_TO_TCHAR(Pad->FamilyFor(0).c_str())), FString(TEXT("ps")));
	const FString OnDualSense = Panel->PadBindingsHelp(Action);
	TestTrue(FString::Printf(TEXT("the page names the DualSense's %s (%s)"), *PsName, *OnDualSense), OnDualSense.Contains(PsName, ESearchCase::CaseSensitive));
	TestFalse(TEXT("not the Xbox name (before: always Xbox on Auto)"), OnDualSense.Contains(XboxName, ESearchCase::CaseSensitive));

	Pad->HardwareForTest = TEXT("XInputController");
	TestTrue(TEXT("an Xbox pad on Auto: the Xbox name"), Panel->PadBindingsHelp(Action).Contains(XboxName, ESearchCase::CaseSensitive));
	// An explicit choice wins over the hardware (the draft value, before Apply).
	Panel->Values["pad_glyphs"] = 2;
	TestTrue(TEXT("the PlayStation choice on an Xbox pad: the PlayStation name"), Panel->PadBindingsHelp(Action).Contains(PsName, ESearchCase::CaseSensitive));
	return !HasAnyErrors();
}
#endif
