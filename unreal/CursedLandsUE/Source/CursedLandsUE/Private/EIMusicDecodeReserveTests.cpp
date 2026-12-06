#if WITH_DEV_AUTOMATION_TESTS
// AUD-306f823: DecodeMp3 reserved 12 samples for every byte of the file before decoding, about 2.2 times what a
// stock track decodes to, and kept that memory for as long as the track played. It now reserves from the first frame's
// size and the bytes left, so the decoded track holds little more than its samples.
#include "EIGameData.h"
#include "EIMusicSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMusicDecodeReserveTest, "CursedLands.Campaign.Music.DecodeReservesTheTrack",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMusicDecodeReserveTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Data = Open;
				break;
			}
	if (!TestNotNull(TEXT("the original data"), Data)) return false;
	const FString File = UTF8_TO_TCHAR(Data->Game().findFile("stream/attack.mp3").c_str());
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("a shipped track"), FFileHelper::LoadFileToArray(Bytes, *File) && Bytes.Num() > 0)) return false;
	TArray<int16> Pcm;
	int32 Channels = 0, Rate = 0;
	if (!TestTrue(TEXT("it decodes"), UEIMusicSubsystem::DecodeMp3(Bytes, Pcm, Channels, Rate))) return false;
	TestTrue(TEXT("a sound format"), Channels >= 1 && Channels <= 2 && Rate >= 8000);
	TestTrue(TEXT("a track's worth of samples"), Pcm.Num() > Rate * Channels);
	// Before: Max = 12 x the file's bytes, about 2.2 x the samples.
	TestTrue(*FString::Printf(TEXT("the reserve fits the track (%d reserved for %d samples)"), Pcm.Max(), Pcm.Num()),
		int64(Pcm.Max()) <= int64(Pcm.Num()) * 11 / 10);
	return !HasAnyErrors();
}
#endif
