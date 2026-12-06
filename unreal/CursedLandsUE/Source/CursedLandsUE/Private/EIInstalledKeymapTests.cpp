#if WITH_DEV_AUTOMATION_TESTS
// AUD-3e488cb: on a fresh profile the port used compiled Classic keys, while Godot's keymap.gd seeds the Classic map
// from the installed game's config/keyboard.ini and derives the WASD map from it, so a customized installation
// started with other controls in the two remakes. DefaultOptionKeysIn now takes the installation's file. This checks
// that the stock installation gives the compiled keys for every action in both layouts (the derivation and the key
// names), then that the installation's file with the minimap moved to Y moves it in both layouts and in the keys
// both seats read (OptionKeysNow).
#include "EIPlayerController.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIFormats_options.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIInstalledKeymapTest, "CursedLands.Options.InstalledKeyboardMap",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIInstalledKeymapTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
	{
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
		{
			if (Context.OwningGameInstance && (Data = Context.OwningGameInstance->GetSubsystem<UEIGameDataSubsystem>()) && Data->IsOpen()) break;
			else Data = nullptr;
		}
	}
	if (!TestNotNull(TEXT("game data open"), Data)) return false;
	const ei::Bytes Bytes = Data->Game().readFile("config/keyboard.ini");
	if (!TestTrue(TEXT("the installation has config/keyboard.ini"), !Bytes.empty())) return false;
	ON_SCOPE_EXIT { AEIPlayerController::InstalledKeyboardForTests().Reset(); };

	int32 Checked = 0;
	for (const ei::options::Action& A : ei::options::actions())
		for (const bool bClassic : {true, false})
		{
			const FString Name = UTF8_TO_TCHAR(A.name);
			const TArray<FKey> Compiled = AEIPlayerController::CompiledOptionKeysIn(Name, bClassic);
			if (Compiled.IsEmpty()) continue;
			const TArray<FKey> Installed = AEIPlayerController::DefaultOptionKeysIn(Name, bClassic);
			TestTrue(FString::Printf(TEXT("stock %s (%s): the installation's keys are the compiled ones"), *Name, bClassic ? TEXT("Classic") : TEXT("WASD")),
				Installed.Num() == Compiled.Num() && !Installed.ContainsByPredicate([&](const FKey& K) { return !Compiled.Contains(K); }));
			++Checked;
		}
	TestTrue(TEXT("the key actions were compared"), Checked > 60);

	// The installation's own file, its minimap key moved from M to Y.
	FString Text = UTF8_TO_TCHAR(std::string(Bytes.begin(), Bytes.end()).c_str());
	TArray<FString> Lines;
	Text.ParseIntoArrayLines(Lines);
	int32 Moved = 0;
	for (FString& Line : Lines)
		if (Line.TrimStartAndEnd().Equals(TEXT("M w_minimap"), ESearchCase::IgnoreCase)) { Line = TEXT("Y w_minimap"); ++Moved; }
	if (!TestEqual(TEXT("the stock file binds the minimap to M"), Moved, 1)) return false;
	AEIPlayerController::InstalledKeyboardForTests() = FString::Join(Lines, TEXT("\r\n"));
	for (const bool bClassic : {true, false})
	{
		const TCHAR* Layout = bClassic ? TEXT("Classic") : TEXT("WASD");
		// Before: M, whatever the installation held.
		TestEqual(FString::Printf(TEXT("%s: the minimap's default is the installation's Y"), Layout),
			AEIPlayerController::DefaultOptionKeysIn(TEXT("w_minimap"), bClassic), TArray<FKey>{EKeys::Y});
		if (EIOptions::Keys().count(ei::options::layoutAction("w_minimap", bClassic)) == 0)
			TestEqual(FString::Printf(TEXT("%s: and the key both seats bind"), Layout), AEIPlayerController::OptionKeysIn(TEXT("w_minimap"), bClassic), TArray<FKey>{EKeys::Y});
		TestEqual(FString::Printf(TEXT("%s: other keys are unchanged"), Layout),
			AEIPlayerController::DefaultOptionKeysIn(TEXT("pause"), bClassic), AEIPlayerController::CompiledOptionKeysIn(TEXT("pause"), bClassic));
	}
	// A file without a binding (an empty or unreadable one) keeps the compiled keys.
	AEIPlayerController::InstalledKeyboardForTests() = FString(TEXT("# nothing\r\n"));
	TestEqual(TEXT("no bindings: the compiled minimap key"), AEIPlayerController::DefaultOptionKeysIn(TEXT("w_minimap"), true), TArray<FKey>{EKeys::M});
	return !HasAnyErrors();
}
#endif
