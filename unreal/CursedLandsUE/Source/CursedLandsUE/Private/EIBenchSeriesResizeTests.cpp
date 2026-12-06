#if WITH_DEV_AUTOMATION_TESTS
// AUD-cebb491: the benchmark's frame series (EI_FRAME_SERIES) writes its frame size once, in the header, and the reader
// takes every frame at that stride. A capture after a viewport resize was written at its own size, so it ran into the
// next frames and the rest of the series was read shifted. A frame of another size is now left out and counted.
#include "EIBenchmark.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBenchSeriesResizeTest, "CursedLands.Bench.FrameSeriesSkipsResizedFrames",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBenchSeriesResizeTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("the engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("a world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const FString Path = FPaths::CreateTempFilename(*FPaths::ProjectSavedDir(), TEXT("EIBenchSeries"), TEXT(".bin"));
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
		IFileManager::Get().Delete(*Path);
	};
	AEIBenchmark* Bench = World->SpawnActor<AEIBenchmark>();
	if (!TestNotNull(TEXT("a benchmark actor"), Bench)) return false;
	// The series' writer alone (OpenFrameSeries would also fix the time step and hook the screenshots).
	Bench->FrameSeries.Reset(IFileManager::Get().CreateFileWriter(*Path));
	if (!TestTrue(TEXT("the series file opens"), Bench->FrameSeries.IsValid())) return false;
	Bench->FrameStep = 1.0 / 30.0;
	auto Frame = [](int32 W, int32 H, uint8 V)
	{
		TArray<FColor> Pixels;
		Pixels.Init(FColor(V, V, V, 255), W * H);
		return Pixels;
	};
	Bench->WriteSeriesFrame(1920, 1080, Frame(1920, 1080, 10));
	Bench->WriteSeriesFrame(1600, 900, Frame(1600, 900, 20));   // a resize: 1600 / 2 = 800x450, not the header's 640x360
	Bench->WriteSeriesFrame(1920, 1080, Frame(1920, 1080, 30));
	TestEqual(TEXT("the resized capture is counted"), Bench->SeriesResized, 1);
	TestEqual(TEXT("the series keeps its two frames of the header's size"), Bench->SeriesFrames, 2);
	Bench->FrameSeries->Close();
	Bench->FrameSeries.Reset();
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("the series file reads back"), FFileHelper::LoadFileToArray(Bytes, *Path))) return false;
	const int32 Stride = 640 * 360;
	if (!TestEqual(TEXT("header and two frames at the header's stride (before: a third of 800x450)"), Bytes.Num(), 16 + 2 * Stride))
		return false;
	TestTrue(TEXT("the magic"), FMemory::Memcmp(Bytes.GetData(), "EIFS", 4) == 0);
	uint32 Head[3];
	FMemory::Memcpy(Head, Bytes.GetData() + 4, sizeof(Head));
	TestEqual(TEXT("header width"), int32(Head[0]), 640);
	TestEqual(TEXT("header height"), int32(Head[1]), 360);
	TestEqual(TEXT("the first frame"), int32(Bytes[16]), 10);
	TestEqual(TEXT("the second frame is the third capture, at its place"), int32(Bytes[16 + Stride]), 30);
	TestEqual(TEXT("the second frame's last pixel"), int32(Bytes[16 + 2 * Stride - 1]), 30);
	return !HasAnyErrors();
}
#endif
