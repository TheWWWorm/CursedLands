#if WITH_DEV_AUTOMATION_TESTS
// AUD-49e999b: the chat line only appended and took Backspace at its end, and cut a line at 120 characters. The
// original's editor (0x5e3230) moves a caret with Left, Right, Home and End, deletes with Delete, inserts at the
// caret and admits characters up to 200 and within the 780-pixel field; Godot's ChatLine likewise.
#include "EINetworkPanel.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopChatEditTest, "CursedLands.Coop.ChatLineEditing",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopChatEditTest::RunTest(const FString& Parameters)
{
	const TSharedRef<SEICoopOverlay> Overlay = SNew(SEICoopOverlay);
	Overlay->OpenChat();
	Overlay->TypeText(TEXT("hello world"));
	TestEqual(TEXT("typed at the end"), Overlay->TypedLine(), FString(TEXT("hello world")));
	TestEqual(TEXT("the caret after it"), Overlay->CaretAt(), 11);
	Overlay->EditKey(EKeys::Home);
	Overlay->TypeText(TEXT(">"));
	TestEqual(TEXT("Home, then typing inserts at the start (before: appended)"), Overlay->TypedLine(), FString(TEXT(">hello world")));
	for (int32 I = 0; I < 5; ++I) Overlay->EditKey(EKeys::Right);
	Overlay->TypeText(TEXT(","));
	TestEqual(TEXT("Right moves the caret; typing goes in there"), Overlay->TypedLine(), FString(TEXT(">hello, world")));
	Overlay->EditKey(EKeys::Left);
	Overlay->EditKey(EKeys::Left);  // before the "o"
	Overlay->EditKey(EKeys::Delete);
	TestEqual(TEXT("Left then Delete removes the character after the caret"), Overlay->TypedLine(), FString(TEXT(">hell, world")));
	Overlay->EditKey(EKeys::BackSpace);
	TestEqual(TEXT("Backspace removes the one before it"), Overlay->TypedLine(), FString(TEXT(">hel, world")));
	Overlay->EditKey(EKeys::End);
	TestEqual(TEXT("End puts the caret at the end"), Overlay->CaretAt(), Overlay->TypedLine().Len());

	// 150 narrow characters fit (before: cut at 120); the line never passes 200 characters or the 780-unit field.
	Overlay->CloseChat();
	Overlay->OpenChat();
	Overlay->TypeText(FString::ChrN(150, TEXT('.')));
	const float Narrow = SEICoopOverlay::MeasureRow(Overlay->TypedLine());
	TestTrue(FString::Printf(TEXT("a narrow 150-character line is kept whole (%d, %.0f units)"), Overlay->TypedLine().Len(), Narrow),
		Overlay->TypedLine().Len() == 150 || Narrow > 770.0f);
	Overlay->TypeText(FString::ChrN(300, TEXT('W')));
	TestTrue(TEXT("at most 200 characters"), Overlay->TypedLine().Len() <= 200);
	TestTrue(FString::Printf(TEXT("and within the field (%.0f units)"), SEICoopOverlay::MeasureRow(Overlay->TypedLine())),
		SEICoopOverlay::MeasureRow(Overlay->TypedLine()) <= 780.0f);
	Overlay->CloseChat();
	TestEqual(TEXT("a closed line starts empty, the caret at 0"), Overlay->CaretAt(), 0);
	return !HasAnyErrors();
}
#endif
