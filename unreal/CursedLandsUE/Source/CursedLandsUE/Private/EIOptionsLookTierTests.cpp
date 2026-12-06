#if WITH_DEV_AUTOMATION_TESTS
// AUD-c6d0338: Original look's help says that switching it off brings the effects back as the graphics test chose
// them if its settings were in force before, but the row always set a new installation's gfx_* values. As Godot's
// options_panel.gd (_toggle_original_look, _apply), it now comes back to the detected tier it went on over, and the
// check mark notes that tier in the detection record for a later visit.
#include "EIFormats_graphics_options.h"
#include "EIGfxDetect.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOptionsLookTierTest, "CursedLands.Options.OriginalLookRestoresDetectedTier",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)  // null RHI blocks every graphics row

bool FEIOptionsLookTierTest::RunTest(const FString& Parameters)
{
	using namespace ei::gfx_presets;
	if (!FSlateApplication::IsInitialized())
	{
		AddWarning(TEXT("no Slate here: the options screen is not built"));
		return true;
	}
	UGameViewportClient* Viewport = GEngine ? GEngine->GameViewport : nullptr;
	UWorld* World = Viewport ? Viewport->GetWorld() : nullptr;
	if (!TestNotNull(TEXT("the game's viewport world"), World)) return false;
	const ei::options::Values Before = EIOptions::Values();
	const FString RecordFile = EIOptions::Path() + TEXT(".detect");
	FString RecordText;
	const bool bHadRecord = FFileHelper::LoadFileToString(RecordText, *RecordFile);
	ON_SCOPE_EXIT
	{
		EIOptions::Commit(Before);
		if (bHadRecord) FFileHelper::SaveStringToFile(RecordText, *RecordFile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*RecordFile);
	};

	// The graphics test chose tier 2 (Medium) and its settings are in force.
	const ei::options::Values Base = EIOptions::Defaults();
	Record TestRecord;
	TestRecord.empty = false;
	TestRecord.version = RecordVersion;
	TestRecord.fingerprint = EIGfxDetect::DetectFingerprint();
	TestRecord.tier = 2;
	TestRecord.values = tierValues(2, subset(Base));
	std::string Key;
	for (const auto& [K, V] : TestRecord.values)
		if (K.rfind("gfx_", 0) == 0 && Base.count(K) && Base.at(K) != V) { Key = K; break; }
	if (!TestFalse(TEXT("the tier sets a gfx_* value apart from a new installation's"), Key.empty())) return false;
	ei::options::Values Now = EIOptions::Values();
	for (const auto& [K, V] : TestRecord.values) Now[K] = V;
	if (!TestTrue(TEXT("the detected settings are saved"), EIOptions::Commit(Now))) return false;
	if (!TestTrue(TEXT("the detection record is saved"), EIGfxDetect::SaveDetectRecord(TestRecord))) return false;

	const auto Visit = [&](const TFunctionRef<void(SEIOptions&, int32)>& Body)
	{
		TSharedRef<SEIMessageBox> Box = SNew(SEIMessageBox);
		TSharedRef<SEIOptions> Panel = SNew(SEIOptions);
		Viewport->AddViewportWidgetContent(Panel, 1005);
		ON_SCOPE_EXIT {Panel->Close(); Viewport->RemoveViewportWidgetContent(Panel);};
		Panel->Setup(World, nullptr, nullptr, Box);
		Panel->Open(nullptr, false);
		Panel->ShowGroup(ei::options::WorldGroup);
		int32 Look = INDEX_NONE;
		for (const auto& [Index, Row] : Panel->Rows)
			if (Row.Name == TEXT("original_look")) Look = Index;
		if (TestTrue(TEXT("the Original look row"), Look != INDEX_NONE)) Body(*Panel, Look);
	};
	const FString Name = UTF8_TO_TCHAR(Key.c_str());
	// One visit: on, then off again, before the check mark.
	Visit([&](SEIOptions& Panel, int32 Look)
	{
		Panel.Toggle(Look);
		TestTrue(TEXT("on: every remake effect off"), Panel.OriginalLookOn());
		Panel.Toggle(Look);
		TestEqual(FString::Printf(TEXT("off again: %s as the test chose it (before: a new installation's)"), *Name),
			Panel.Values[Key], TestRecord.values.at(Key));
		Panel.Cancel();
	});
	// On, accepted: the record keeps the tier; a later visit switches it off to that tier.
	Visit([&](SEIOptions& Panel, int32 Look)
	{
		Panel.Toggle(Look);
		TestTrue(TEXT("accepted"), Panel.ApplyBeforeLeaving());
		TestEqual(TEXT("the record keeps the tier it went on over"), EIGfxDetect::LoadDetectRecord().originalLookFrom, 2);
	});
	Visit([&](SEIOptions& Panel, int32 Look)
	{
		TestTrue(TEXT("a later visit: Original look is on"), Panel.OriginalLookOn());
		Panel.Toggle(Look);
		TestEqual(FString::Printf(TEXT("a later visit, off: %s as the test chose it"), *Name), Panel.Values[Key], TestRecord.values.at(Key));
		TestTrue(TEXT("accepted"), Panel.ApplyBeforeLeaving());
		TestEqual(TEXT("off clears the kept tier"), EIGfxDetect::LoadDetectRecord().originalLookFrom, -1);
		TestEqual(TEXT("and saves the detected value"), EIOptions::Values().at(Key), TestRecord.values.at(Key));
	});
	return !HasAnyErrors();
}
#endif
