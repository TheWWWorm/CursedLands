#if WITH_DEV_AUTOMATION_TESTS
// AUD-05f104b: the Android picker kept one global purpose, every pick overwrote it, and the Game files screen read the
// campaign tab when the copy came back. A late answer to an installer pick after a disc pick was taken as discs, and
// a tab switched meanwhile chose the campaign. Now one request is out at a time (the screen is busy meanwhile, as
// Godot's setup screen), the request keeps its purpose and campaign, and only its asker takes the answer.
#include "EIDocumentPicker.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDocumentPickerRequestTest, "CursedLands.Menu.DataFolder.PickerAnswerKeepsItsRequest",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIDocumentPickerRequestTest::RunTest(const FString& Parameters)
{
	using namespace EIDocumentPicker;
	// Leave nothing outstanding for the game: take or abandon whatever this test asked.
	FAnswer Drain;
	const auto Settle = [&Drain](int32 Request) { if (!Take(Request, Drain)) Abandon(Request); };

	// An installer pick for the base game; the desktop stand-in answers at once, so it stays out until taken.
	const int32 Installer = Pick(TEXT("installer"), TEXT("cursed_lands"), {}, false);
	ON_SCOPE_EXIT { Settle(Installer); };
	if (!TestTrue(TEXT("the installer request"), Installer != 0)) return false;
	TestTrue(TEXT("outstanding: the screen is busy"), Pending());
	// A disc pick (another tab) meanwhile. Before: it took over the purpose, and the installer's copy went to the
	// disc importer for Lost in Astral.
	const int32 Discs = Pick(TEXT("discs"), TEXT("lost_in_astral"), {}, true);
	TestEqual(TEXT("refused while the first is out"), Discs, 0);
	FAnswer Answer;
	TestFalse(TEXT("another request takes nothing"), Take(Installer + 1, Answer));
	TestTrue(TEXT("the installer's answer"), Take(Installer, Answer));
	TestEqual(TEXT("its purpose"), Answer.Purpose, FString(TEXT("installer")));
	TestEqual(TEXT("its campaign, whatever the tab is now"), Answer.Campaign, FString(TEXT("cursed_lands")));
	TestFalse(TEXT("taken once"), Take(Installer, Answer));
	TestFalse(TEXT("nothing outstanding"), Pending());

	// A screen closed while its chooser is out: the late answer goes nowhere.
	const int32 Closed = Pick(TEXT("discs"), TEXT("lost_in_astral"), {}, true);
	ON_SCOPE_EXIT { Settle(Closed); };
	if (!TestTrue(TEXT("the second request"), Closed != 0 && Closed != Installer)) return false;
	Abandon(Closed);
	TestFalse(TEXT("abandoned: nothing outstanding"), Pending());
	TestFalse(TEXT("abandoned: no answer"), Take(Closed, Answer));
	// A platform answer with nobody waiting is dropped too.
	Deliver({}, TEXT("late"));
	TestFalse(TEXT("an answer nobody asked for"), Pending());
	return !HasAnyErrors();
}

// AUD-08035d4: two images chosen, the second unreadable during the copy. The answer carried the first copy and the
// error, the screen reported the error only when no copy was left, and the disc import asked for both images. A
// failed copy now answers with its error alone and the copies made are removed (the worker does the same on Android).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDocumentPickerPartialTest, "CursedLands.Menu.DataFolder.PickerPartialCopyIsAnError",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIDocumentPickerPartialTest::RunTest(const FString& Parameters)
{
	using namespace EIDocumentPicker;
	const FString Dir = FPaths::ProjectSavedDir() / TEXT("Automation/PickerPartial/import-picked");
	const FString First = Dir / TEXT("play.iso"), Second = Dir / TEXT("install.iso");
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Dir), false, true); };
	if (!TestTrue(TEXT("a copy in the picker's folder"), FFileHelper::SaveStringToFile(TEXT("disc"), *First))) return false;
	const int32 Request = Pick(TEXT("discs"), TEXT("lost_in_astral"), {}, true);
	FAnswer Answer;
	ON_SCOPE_EXIT { if (!Take(Request, Answer)) Abandon(Request); };
	if (!TestTrue(TEXT("a disc request"), Request != 0)) return false;
	// The platform's answer (the desktop stand-in has answered empty already): the first copied, the second failed.
	Deliver({First, Second}, TEXT("java.io.FileNotFoundException: install.iso"));
	if (!TestTrue(TEXT("answered"), Take(Request, Answer))) return false;
	// Before: the first copy reached the disc importer.
	TestEqual(TEXT("no copy reaches the importer"), Answer.Paths.Num(), 0);
	TestEqual(TEXT("the error is the answer"), Answer.Error, FString(TEXT("java.io.FileNotFoundException: install.iso")));
	TestFalse(TEXT("the copy made is removed"), FPaths::FileExists(First));
	TestFalse(TEXT("nothing outstanding"), Pending());
	return !HasAnyErrors();
}
// AUD-c2d2afd: the worker copied every document into one folder under its display name, so two disc images both named
// disc.iso from different folders became one file and one path twice, which the importer refused as the same disc.
// Each document of a pick now has its own folder (import-picked/<pick>-<n>/<name>), and Discard removes it with its copy.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDocumentPickerSlotsTest, "CursedLands.Menu.DataFolder.PickerCopiesKeepTheirOwnFolders",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIDocumentPickerSlotsTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/PickerSlots/import-picked"));
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Root), false, true); };
	// The worker's layout for one pick of two discs with the same name.
	const FString A = Root / TEXT("1700000000000-0/disc.iso"), B = Root / TEXT("1700000000000-1/disc.iso");
	if (!TestTrue(TEXT("two copies"), FFileHelper::SaveStringToFile(TEXT("play"), *A) && FFileHelper::SaveStringToFile(TEXT("install"), *B))) return false;
	TestNotEqual(TEXT("two paths for the importer"), A, B);
	FString Text;
	TestTrue(TEXT("each kept its own bytes"), FFileHelper::LoadFileToString(Text, *A) && Text == TEXT("play"));
	EIDocumentPicker::Discard({A, B});
	TestFalse(TEXT("the copies go"), FPaths::FileExists(A) || FPaths::FileExists(B));
	TestFalse(TEXT("their folders go"), IFileManager::Get().DirectoryExists(*FPaths::GetPath(A)) || IFileManager::Get().DirectoryExists(*FPaths::GetPath(B)));
	TestTrue(TEXT("the picker's folder stays"), IFileManager::Get().DirectoryExists(*Root));
	return !HasAnyErrors();
}
#endif
