#if WITH_DEV_AUTOMATION_TESTS
// AUD-69bc865: the hint card always printed the mouse prompt ("Click the ground to move", "Drag with the right mouse
// button") and the keyboard help key, and the healing hint never named the spell the context found. Godot's
// TutorialGuide.prompt resolves the device in use, the direct-control keys, the pad's buttons and the spell when the
// card is drawn. EITutorial::Lay now takes that device (DeviceFor, read each frame); this lays the card for each
// device in EN, RU and DE.
#include "EIOptions.h"
#include "EITutorial.h"
#include "EIText.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITutorialDeviceTest, "CursedLands.Tutorial.CardFollowsTheDevice",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEITutorialDeviceTest::RunTest(const FString& Parameters)
{
	const FString Language = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Language); };
	EITutorial::FLayout L;
	L.X = 20.0f;
	L.Bottom = 580.0f;
	L.Width = 320.0f;
	const auto Card = [&](const char* Id, const ei::tutorial::Device& D)
	{
		ei::tutorial::Hints H;
		H.visible = true;
		H.expanded = true;
		H.current = Id;
		return EITutorial::Lay(H, L, D);
	};
	const auto Text = [](const EITutorial::FCard& C) { return FString::Join(C.Body, TEXT(" ")); };
	ei::tutorial::Device Mouse, Pad, Touch, Direct, Heal;
	Pad.pad = true;
	Pad.stickLeft = "L";
	Pad.actions = "LB";
	Pad.interact = "A";
	Pad.system = "Menu";
	Touch.touch = true;
	Direct.direct = true;
	Direct.directKeys = "I / J / K / L";
	Heal.spell = "Mending";
	EIText::SetLanguage(TEXT("en"));
	TestEqual(TEXT("the mouse"), Text(Card("zt1", Mouse)), FString(TEXT("Click the ground to move; double-click to run.")));
	// Before: every device read the mouse line and the keyboard help key.
	TestEqual(TEXT("the pad's stick"), Text(Card("zt1", Pad)), FString(TEXT("Move with L.")));
	TestEqual(TEXT("touch"), Text(Card("zt1", Touch)), FString(TEXT("Tap the ground to move your selected hero.")));
	TestEqual(TEXT("direct control's keys"), Text(Card("zt1", Direct)), FString(TEXT("Move with I / J / K / L.")));
	TestEqual(TEXT("the usable spell named"), Text(Card("zt7", Heal)), FString(TEXT("Choose Mending, then your wounded hero.")));
	TestTrue(TEXT("the pad's healing tip"), Card("zt7", Pad).Tips.Num() > 0 && FString::Join(Card("zt7", Pad).Tips, TEXT(" ")).Contains(TEXT("confirm with A")));
	TestEqual(TEXT("help on the game wheel"), Card("zt1", Pad).HelpLabel, FString(TEXT("Menu → Help")));
	EIText::SetLanguage(TEXT("ru"));
	const FString Ru = Text(Card("zt1", Pad));
	TestTrue(TEXT("Russian, with the stick"), Ru.EndsWith(TEXT("L.")) && !Ru.StartsWith(TEXT("Move")));
	TestTrue(TEXT("Russian help"), Card("zt1", Pad).HelpLabel.EndsWith(EIText::T(TEXT("Help"))) && EIText::T(TEXT("Help")) != TEXT("Help"));
	EIText::SetLanguage(TEXT("de"));
	const FString De = Text(Card("zt7", Heal));
	TestTrue(TEXT("German, with the spell"), De.Contains(TEXT("Mending")) && De != TEXT("Choose Mending, then your wounded hero."));
	return !HasAnyErrors();
}

// AUD-a5f21b5: the progress was taken as saved before its file was written, so a failed write was never tried again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITutorialFailedWriteTest, "CursedLands.Tutorial.FailedWriteIsRetried",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITutorialFailedWriteTest::RunTest(const FString& Parameters)
{
	const FString Options = EIOptions::Path();
	const FString Path = FPaths::Combine(FPaths::GetPath(Options), FPaths::GetBaseFilename(Options) + TEXT("-tutorial.cfg"));
	IFileManager& Files = IFileManager::Get();
	const ei::tutorial::Progress Before = EITutorial::Progress();
	FString Kept;
	const bool bHad = FFileHelper::LoadFileToString(Kept, *Path);
	ON_SCOPE_EXIT
	{
		if (Files.DirectoryExists(*Path)) Files.DeleteDirectory(*Path, false, false);
		EITutorial::Progress() = Before;
		EITutorial::Save();
		if (bHad) FFileHelper::SaveStringToFile(Kept, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else Files.Delete(*Path, false, true, true);
	};
	EITutorial::Progress() = ei::tutorial::Progress();
	EITutorial::Save();
	// A directory in the file's place refuses the write.
	Files.Delete(*Path, false, true, true);
	if (!TestTrue(TEXT("the file's place is taken"), Files.MakeDirectory(*Path, true) && !Files.FileExists(*Path))) return false;
	ei::tutorial::record(EITutorial::Progress(), "camp_repair", "read");
	EITutorial::Save();
	if (!TestTrue(TEXT("and free again"), Files.DeleteDirectory(*Path, false, false) && !Files.DirectoryExists(*Path))) return false;
	EITutorial::Save();
	FString Text;
	if (!TestTrue(TEXT("the next save writes it (before: taken as saved already)"), FFileHelper::LoadFileToString(Text, *Path))) return false;
	TestTrue(TEXT("with the topic read"), ei::tutorial::has(ei::tutorial::parseProgress(TCHAR_TO_UTF8(*Text)), "camp_repair", "read"));
	return !HasAnyErrors();
}
#endif
