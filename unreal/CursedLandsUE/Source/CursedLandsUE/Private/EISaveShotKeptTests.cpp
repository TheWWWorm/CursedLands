#if WITH_DEV_AUTOMATION_TESTS
// LDP-a1258e2: the Load/Save screen keeps the last six pictures while their file is unchanged; before, every move of
// the selection decoded the PNG again into a new texture.
#include "EISaveScreens.h"
#include "Engine/Texture2D.h"
#include "HAL/FileManager.h"
#include "ImageUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveShotKeptTest, "CursedLands.Development.Saves.PicturesKeptWhileUnchanged",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISaveShotKeptTest::RunTest(const FString& Parameters)
{
	const FString Tag = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	TArray<FString> Slots;
	for (int32 I = 0; I < 7; ++I) Slots.Add(FString::Printf(TEXT("ldp-shot-%s-%d"), *Tag, I));
	ON_SCOPE_EXIT { for (const FString& S : Slots) EISaves::DropSidecar(S, TEXT("shot.png")); };
	const auto Write = [&](const FString& Slot, int32 Edge)
	{
		TArray<FColor> Pixels;
		Pixels.Init(FColor::Red, Edge * Edge);
		TArray64<uint8> Png;
		FImageUtils::PNGCompressImageArray(Edge, Edge, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
		return FFileHelper::SaveArrayToFile(Png, *EISaves::SlotPath(Slot, TEXT("shot.png")));
	};
	for (int32 I = 0; I < 7; ++I)
		if (!TestTrue(TEXT("a picture written"), Write(Slots[I], 2))) return false;

	UTexture2D* A = EISaves::LoadShot(Slots[0]);
	if (!TestNotNull(TEXT("the picture decodes"), A)) return false;
	TestEqual(TEXT("returning to a row shows the same texture (before: a new decode each time)"), EISaves::LoadShot(Slots[0]), A);

	// A rewritten picture (another size) is decoded again and replaces the old one.
	if (!TestTrue(TEXT("rewritten"), Write(Slots[0], 3))) return false;
	// A later save's picture: its file time moves on (file times may be whole seconds; the two writes share one).
	IFileManager::Get().SetTimeStamp(*EISaves::SlotPath(Slots[0], TEXT("shot.png")), FDateTime::UtcNow() + FTimespan::FromMinutes(1));
	UTexture2D* B = EISaves::LoadShot(Slots[0]);
	if (!TestNotNull(TEXT("the new picture"), B)) return false;
	TestEqual(TEXT("the new picture is 3 px wide"), B->GetSizeX(), 3);
	TestEqual(TEXT("and is then kept"), EISaves::LoadShot(Slots[0]), B);

	// Six more distinct pictures push the oldest out; the newest stay.
	UTexture2D* Last = nullptr;
	for (int32 I = 1; I < 7; ++I) Last = EISaves::LoadShot(Slots[I]);
	TestEqual(TEXT("the newest is kept"), EISaves::LoadShot(Slots[6]), Last);
	TestNotEqual(TEXT("the oldest was let go (six are kept)"), EISaves::LoadShot(Slots[0]), B);
	return !HasAnyErrors();
}
#endif
