#if WITH_DEV_AUTOMATION_TESTS
// AUD-d318e9e: each new field message rewrapped the whole retained history (up to 512 messages, a font measure per
// word), and every draw copied all wrapped lines to the painter. The HUD now keeps the lines by appending
// (EIFieldLogWrap::Update): a new message wraps only itself, the cap drops the oldest message's lines, and a reset or
// a new style rewraps everything. The lines always equal a full rewrap of the retained messages.
#include "EIFieldLogWrap.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFieldLogWrapTest, "CursedLands.Campaign.Hud.FieldLogWrapsOnlyNewMessages",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFieldLogWrapTest::RunTest(const FString& Parameters)
{
	// A stand-in for the HUD's word wrap: one line per space-separated word, so messages wrap to different counts.
	int32 Wrapped = 0;
	auto Wrap = [&Wrapped](TArray<FString>& Out, const FEIMessage& M)
	{
		++Wrapped;
		TArray<FString> Words;
		M.Text.ParseIntoArray(Words, TEXT(" "), true);
		Out.Append(Words.IsEmpty() ? TArray<FString>{FString()} : Words);
	};
	TArray<FEIMessage> Messages;
	int32 Added = 0;
	auto Add = [&](const FString& Text)  // AEIPlayGameState::AddFieldMessage's append and cap
	{
		Messages.Add({Text, 0.0, FLinearColor::White});
		++Added;
		if (Messages.Num() > AEIPlayGameState::MaxMessages)
		{
			Messages.RemoveAt(0, Messages.Num() - AEIPlayGameState::MaxMessages);
		}
	};
	auto Full = [&]()
	{
		TArray<FString> Out;
		for (const FEIMessage& M : Messages) Wrap(Out, M);
		return Out;
	};
	TArray<FString> Lines;
	TArray<int32> PerMessage;
	int32 WrappedAdded = 0;
	auto Update = [&](bool bFull) { return EIFieldLogWrap::Update(Lines, PerMessage, WrappedAdded, Messages, Added, bFull, Wrap); };

	// A full history, then one message per draw past the cap.
	for (int32 I = 0; I < AEIPlayGameState::MaxMessages; ++I) Add(FString::Printf(TEXT("m%d%s"), I, I % 3 ? TEXT(" two") : TEXT("")));
	TestEqual(TEXT("the first draw wraps the history"), Update(false), int32(AEIPlayGameState::MaxMessages));
	TestTrue(TEXT("same lines as a full rewrap"), Lines == Full());
	for (int32 I = 0; I < 40; ++I)
	{
		Add(FString::Printf(TEXT("new %d %s"), I, I % 2 ? TEXT("odd") : TEXT("")));
		Wrapped = 0;
		const int32 N = Update(false);
		if (!TestEqual(TEXT("a new message wraps only itself (before: the whole history)"), N, 1)) break;
		TestEqual(TEXT("one wrap call"), Wrapped, 1);
		if (!TestTrue(TEXT("lines equal a full rewrap after the cap drops the oldest"), Lines == Full())) break;
	}
	TestEqual(TEXT("a draw with nothing new wraps nothing"), Update(false), 0);
	// Several messages between draws.
	Add(TEXT("a b c"));
	Add(TEXT("d"));
	Add(TEXT("e f"));
	TestEqual(TEXT("three new messages wrap three"), Update(false), 3);
	TestTrue(TEXT("lines after a burst"), Lines == Full());
	// A new style rewraps everything.
	TestEqual(TEXT("a new font or width rewraps all"), Update(true), int32(AEIPlayGameState::MaxMessages));
	TestTrue(TEXT("lines after a restyle"), Lines == Full());
	// AEIPlayGameState::RestoreLog: a reset and a shorter log.
	Messages.Reset();
	for (int32 I = 0; I < 5; ++I) Add(FString::Printf(TEXT("restored %d"), I));
	Update(false);
	TestTrue(TEXT("lines after a restored log"), Lines == Full());
	TestEqual(TEXT("one count per retained message"), PerMessage.Num(), Messages.Num());
	// A guest's new zone: the log is emptied and MessagesAdded bumped with no message.
	Messages.Reset();
	++Added;
	Update(false);
	TestTrue(TEXT("an emptied log shows no lines"), Lines.IsEmpty() && PerMessage.IsEmpty());
	Add(TEXT("after"));
	TestEqual(TEXT("then appends again"), Update(false), 1);
	TestTrue(TEXT("lines after the guest reset"), Lines == Full());
	// A reset with more than the cap before the next draw.
	Messages.Reset();
	for (int32 I = 0; I < AEIPlayGameState::MaxMessages + 7; ++I) Add(TEXT("x y"));
	Update(false);
	TestTrue(TEXT("lines after an over-cap restore"), Lines == Full());
	return !HasAnyErrors();
}
#endif
