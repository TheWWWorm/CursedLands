#if WITH_DEV_AUTOMATION_TESTS
// LDP-23d4b0b: the HUD's per-frame text lines come from a kept table, one archive read per distinct line.
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Misc/AutomationTest.h"
#include "Internationalization/Internationalization.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITextLinesKeptTest, "CursedLands.Campaign.Load.TextLinesAreKept",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITextLinesKeptTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->Game().texts) { Data = D; break; }
	if (!TestNotNull(TEXT("the game's data"), Data)) return false;
	TArray<FString> Keys;  // two lines with text, picked at run time
	for (const std::string& Name : Data->Game().texts->namesWithSuffix(""))
	{
		const FString Key = UTF8_TO_TCHAR(Name.c_str());
		if (Key.EndsWith(TEXT(".txt")) || Key.Contains(TEXT("\n"))) continue;
		if (!Data->TextLine(Key).IsEmpty()) Keys.Add(Key);
		if (Keys.Num() == 2) break;
	}
	if (!TestEqual(TEXT("two text lines found"), Keys.Num(), 2)) return false;
	const FString First = Data->TextLine(Keys[0]);  // may already be kept: only the repeats are counted
	const int32 Reads = Data->TextLineReads;
	for (int32 Frame = 0; Frame < 300; ++Frame)  // a HUD's 300 frames
		TestEqual(TEXT("the same line every frame"), Data->TextLine(Keys[0]), First);
	TestEqual(TEXT("300 frames of one line read the archive no more (before: 300 reads)"), Data->TextLineReads, Reads);
	const FString Other = Data->TextLine(Keys[1]);
	TestTrue(TEXT("another line is a line"), !Other.IsEmpty());
	const int32 AfterOther = Data->TextLineReads;
	Data->TextLine(Keys[1]);
	Data->TextLine(Keys[0]);
	TestEqual(TEXT("both are now kept"), Data->TextLineReads, AfterOther);
	return !HasAnyErrors();
}
#endif
