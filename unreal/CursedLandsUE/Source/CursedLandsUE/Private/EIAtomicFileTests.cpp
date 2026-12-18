#if WITH_DEV_AUTOMATION_TESTS
#include "EIAtomicFile.h"
#include "EINativePath.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "UnrealClient.h"

// GH-331: OpenWrite puts a logical Saved path in Android's app files. The native rename must
// address that same temporary file and destination, for both the artwork and its receipt.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArtCacheNativePathTest, "CursedLands.Art.PreparationUsesAppStorage",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIArtCacheNativePathTest::RunTest(const FString& Parameters)
{
	const FString Root = FPaths::ProjectSavedDir() / TEXT("Automation/ArtCache") / FGuid::NewGuid().ToString();
	const FString Logical = Root / TEXT("SharperArt/v1");
#if PLATFORM_ANDROID
	// Exercise the real platform mapping on device.
	const FString Disk = Logical;
#else
	// Stand in for the file layer's redirect on desktop. Nothing is written under Logical.
	const FString Disk = Root / TEXT("app-files/SharperArt/v1");
	EINativePathTestMapping() = [Logical, Disk](const FString& Path)
	{
		return FPaths::ConvertRelativePathToFull(Path.StartsWith(Logical + TEXT("/")) ? Disk + Path.RightChop(Logical.Len()) : Path);
	};
	ON_SCOPE_EXIT { EINativePathTestMapping() = nullptr; };
#endif
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Root, false, true); };
	if (!TestTrue(TEXT("isolated cache directory"), IFileManager::Get().MakeDirectory(*Disk, true))) return false;
	for (const TCHAR* Leaf : {TEXT("texture.z"), TEXT("prepared-collection.txt")})
	{
		const FString Physical = Disk / Leaf;
		const FString Target = Logical / Leaf;
		const FString Temp = Physical + TEXT(".tmp");
		const TArray<uint8> Fresh = {1, 0, 3, 255};
		TestTrue(TEXT("previous version"), FFileHelper::SaveStringToFile(TEXT("old"), *Physical));
		TestTrue(TEXT("file staged by the engine"), FFileHelper::SaveArrayToFile(Fresh, *Temp));
		TestTrue(FString::Printf(TEXT("commit %s in app storage"), Leaf), EIAtomicFile::Replace(Target, Target + TEXT(".tmp")));
		TArray<uint8> Actual;
		TestTrue(TEXT("replacement has the staged bytes"), FFileHelper::LoadFileToArray(Actual, *Physical) && Actual == Fresh);
		TestFalse(TEXT("temporary sibling was consumed"), IFileManager::Get().FileExists(*Temp));
	}
	return !HasAnyErrors();
}

// Audit 2026-11-10 P1 "An interrupted overwrite can destroy the previous save" and
// "A failed Windows Arena save can remove the previous checkpoint": a replacement
// that cannot complete must leave the previous file readable.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAtomicFileKeepsPrevious, "CursedLands.Development.Saves.AtomicReplaceKeepsPrevious",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIAtomicFileKeepsPrevious::RunTest(const FString& Parameters)
{
	const FString Dir = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames/Tests"), FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*Dir, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };
	auto Text = [](const FString& Path) { FString S; return FFileHelper::LoadFileToString(S, *Path) ? S : FString(TEXT("<missing>")); };
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();

	// A plain write replaces the contents and leaves no temporary file behind.
	const FString Save = FPaths::Combine(Dir, TEXT("autosave.sav"));
	TestTrue(TEXT("first write"), EIAtomicFile::WriteString(Save, TEXT("old")));
	TestTrue(TEXT("second write"), EIAtomicFile::WriteString(Save, TEXT("new")));
	TestEqual(TEXT("replaced contents"), Text(Save), FString(TEXT("new")));
	TArray<FString> Left;
	IFileManager::Get().FindFiles(Left, *FPaths::Combine(Dir, TEXT("*.tmp")), true, false);
	TestEqual(TEXT("no temporary file left"), Left.Num(), 0);

#if PLATFORM_WINDOWS
	// CL-278: in a nested profile, the save can fit the legacy Win32 limit
	// while the temporary sibling used for atomic replacement exceeds it.
	FString Deep = FPaths::ConvertRelativePathToFull(Dir);
	for (int32 Length : {256, 300})
	{
		const FString Leaf = TEXT("arena-expedition.json");
		while (Deep.Len() + 1 + Leaf.Len() < Length)
		{
			const int32 Segment = FMath::Clamp(Length - Deep.Len() - Leaf.Len() - 2, 1, 40);
			Deep /= FString::ChrN(Segment, TEXT('d'));
		}
		const FString Target = Deep / Leaf;
		TestTrue(TEXT("first expedition save in a long profile"), EIAtomicFile::WriteString(Target, TEXT("first")));
		TestTrue(TEXT("replacement expedition save in a long profile"), EIAtomicFile::WriteString(Target, TEXT("continued")));
		TestEqual(TEXT("latest expedition can be read back"), Text(Target), FString(TEXT("continued")));
	}
	// A move that fails after the new file exists: the source is held open
	// without delete sharing, as the audit's MoveFileW error 32 probe did.
	auto FailedMove = [&](const FString& Name, TFunctionRef<bool(const FString&, const FString&)> Move)
	{
		const FString Target = FPaths::Combine(Dir, Name), Source = Target + TEXT(".next");
		FFileHelper::SaveStringToFile(TEXT("previous"), *Target);
		FFileHelper::SaveStringToFile(TEXT("partial"), *Source);
		IFileHandle* Hold = Files.OpenRead(*Source);
		const bool bMoved = Move(Target, Source);
		delete Hold;
		return TPair<bool, FString>(bMoved, Text(Target));
	};
	const auto Atomic = FailedMove(TEXT("quick.sav"), [](const FString& T, const FString& S) { return EIAtomicFile::Replace(T, S); });
	TestFalse(TEXT("atomic replace reports the failure"), Atomic.Key);
	TestEqual(TEXT("atomic replace keeps the previous save"), Atomic.Value, FString(TEXT("previous")));
	// The replaced path: IFileManager::Move deletes the destination first.
	const auto Engine = FailedMove(TEXT("arena.sav"), [](const FString& T, const FString& S) { return IFileManager::Get().Move(*T, *S, true, true, false, true); });
	TestFalse(TEXT("engine move fails too"), Engine.Key);
	TestEqual(TEXT("engine move loses the previous save (the audited failure)"), Engine.Value, FString(TEXT("<missing>")));
#endif
	return true;
}

// Audit 2026-11-10 P1 "Loading an unreadable save can restart the campaign": the slot is
// decoded before a load leaves the current level, and a truncated slot is refused.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveReadableBeforeLoad, "CursedLands.Development.Saves.UnreadableSlotRefused",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveReadableBeforeLoad::RunTest(const FString& Parameters)
{
	const FString Slot = TEXT("test-readable-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	TestFalse(TEXT("a missing slot is not readable"), EISaves::Readable(Slot));
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = EISaves::CampaignId();
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	TestTrue(TEXT("written through the atomic writer"), EISaves::WriteSave(Slot, Save));
	TestTrue(TEXT("a whole save is readable"), EISaves::Readable(Slot));
	// Port audit AUD-9e1bda1: the script identity check StartPlay runs, before the live world is left.
	for (int32 I = 0; I < 2; ++I)
	{
		FEISavedUnit& Row = Save->Units.AddDefaulted_GetRef();
		Row.bPresent = true;
		Row.bHasScriptIdentity = true;
		Row.ScriptIdentity = 5000 + I;
		Row.ScriptIdentitySpawnIndex = I;
	}
	TestTrue(TEXT("unique script identities"), EISaves::WriteSave(Slot, Save) && EISaves::Readable(Slot));
	Save->Units[1].ScriptIdentity = Save->Units[0].ScriptIdentity;
	FString Refusal;
	TestTrue(TEXT("two active rows with one script identity"), EISaves::WriteSave(Slot, Save));
	TestFalse(TEXT("a save with conflicting identities cannot start a load"), EISaves::Readable(Slot, &Refusal));
	TestEqual(TEXT("it says why"), Refusal, EIText::T(TEXT("This save contains inconsistent character data and could not be loaded.")));
	Save->Units.Reset();
	Save->CampaignId = Save->CampaignId == TEXT("lost_in_astral") ? TEXT("cursed_lands") : TEXT("lost_in_astral");
	TestTrue(TEXT("a foreign save was copied into the active campaign directory"), EISaves::WriteSave(Slot, Save));
	TestFalse(TEXT("a foreign save cannot start a load"), EISaves::Readable(Slot));
	TArray<uint8> Bytes;
	FFileHelper::LoadFileToArray(Bytes, *EISaves::SlotPath(Slot));
	Bytes.SetNum(Bytes.Num() / 3);
	FFileHelper::SaveArrayToFile(Bytes, *EISaves::SlotPath(Slot));
	TestFalse(TEXT("a truncated save is refused"), EISaves::Readable(Slot));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISavePanelKeepsFailedAttempt, "CursedLands.Development.Saves.PanelRetriesFailedWrite",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEISavePanelKeepsFailedAttempt::RunTest(const FString& Parameters)
{
	const TSharedRef<SEISaveLoad> Panel = SNew(SEISaveLoad);
	FEISaveEntry Fresh;
	Fresh.Slot = TEXT("save-new");
	Fresh.bFresh = true;
	Panel->Open(true, nullptr, false, &Fresh);
	Panel->TypeChar(TEXT('A'));
	int32 Attempts = 0;
	int32 Closed = 0;
	Panel->OnClosed = [&Closed](bool) { ++Closed; };
	Panel->OnSave = [this, &Attempts, &Panel](const FString& Slot, const FString& Name, const FEIFrozenFrame*)
	{
		TestTrue(TEXT("save requested while the panel is open"), Panel->IsUp());
		TestEqual(TEXT("edited name submitted"), Name, FString(TEXT("A")));
		return ++Attempts == 2;
	};
	Panel->Accept();
	TestTrue(TEXT("a failed world write keeps the panel open"), Panel->IsUp());
	TestEqual(TEXT("a failed world write is not counted"), Panel->SavesMade, 0);
	TestEqual(TEXT("a failed world write does not close the panel"), Closed, 0);
	Panel->Accept();
	TestFalse(TEXT("a successful retry closes the panel"), Panel->IsUp());
	TestEqual(TEXT("a successful world write is counted"), Panel->SavesMade, 1);
	TestEqual(TEXT("the panel closes once"), Closed, 1);
	return true;
}

// LDP-260985c: the free space check sized the save by building and serialising the whole save (MakeSaveGame,
// SaveGameToMemory), and the write built it again, so every Save click built the save twice. With room far beyond any
// save the check is decided without the estimate; near a full drive the estimate still decides.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISavePanelSizesOnlyNearFull, "CursedLands.Development.Saves.SizeOnlyNearAFullDrive",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEISavePanelSizesOnlyNearFull::RunTest(const FString& Parameters)
{
	uint64 Total = 0, Free = 0;
	IFileManager::Get().MakeDirectory(*EISaves::Directory(), true);
	if (!TestTrue(TEXT("the save drive reports its space"), FPlatformMisc::GetDiskTotalAndFreeSpace(EISaves::Directory(), Total, Free) && Free > 0))
		return false;
	AddInfo(FString::Printf(TEXT("free %.1f GB"), double(Free) / 1e9));
	// Near a full drive the estimate decides, as before (DiskRoom with the free space given).
	int32 Asked = 0;
	const auto Need = [&Asked](int64 Bytes) { return [&Asked, Bytes]() -> int64 { ++Asked; return Bytes; }; };
	TestTrue(TEXT("a roomy drive asks nothing"), EISaves::DiskRoom(1000000ull + EISaves::RoomyBytes, Need(400000000)) && Asked == 0);
	TestTrue(TEXT("near full, a save that fits"), EISaves::DiskRoom(6000000ull, Need(4000000)) && Asked == 1);
	TestFalse(TEXT("near full, a save that does not"), EISaves::DiskRoom(6000000ull, Need(5500000)));
	TestEqual(TEXT("each near-full check measured"), Asked, 2);
	// The screen's own check on this machine's drive: only where the drive is roomy (no estimate expected).
	if (Free <= 1000000ull + EISaves::RoomyBytes)
	{
		AddWarning(TEXT("the save drive is nearly full: the screen's no-estimate case is not run here"));
		return true;
	}
	const TSharedRef<SEISaveLoad> Panel = SNew(SEISaveLoad);
	FEISaveEntry Fresh;
	Fresh.Slot = TEXT("save-new");
	Fresh.bFresh = true;
	Panel->Open(true, nullptr, false, &Fresh);
	int32 Estimates = 0, Saves = 0;
	Panel->BytesNeeded = [&Estimates]() -> int64 { ++Estimates; return 4000000; };
	Panel->OnSave = [&Saves](const FString&, const FString&, const FEIFrozenFrame*) { ++Saves; return true; };
	Panel->Accept();
	TestEqual(TEXT("the save is written"), Saves, 1);
	// Before: 1 (a whole save built and serialised only to measure it, then built again by the write).
	TestEqual(TEXT("with room to spare the save is not built to measure it"), Estimates, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISavePanelDispatchesBeforeClose, "CursedLands.Development.Saves.PanelDispatchesBeforeClose",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEISavePanelDispatchesBeforeClose::RunTest(const FString& Parameters)
{
	const TSharedRef<SEISaveLoad> Panel = SNew(SEISaveLoad);
	const FString Slot = TEXT("test-defeat-load-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = EISaves::CampaignId();
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	if (!TestTrue(TEXT("write recovery save"), EISaves::WriteSave(Slot, Save))) return false;
	Panel->Open(false, nullptr, false);
	const int32 Index = Panel->Saves.IndexOfByPredicate([&Slot](const FEISaveEntry& Entry) { return Entry.Slot == Slot; });
	if (!TestTrue(TEXT("recovery save listed"), Index != INDEX_NONE)) return false;
	Panel->Select(Index);
	int32 Attempts = 0, Closes = 0;
	Panel->OnLoad = [this, &Panel, &Attempts, &Slot](const FString& Selected)
	{
		TestTrue(TEXT("travel is requested before closing"), Panel->IsUp());
		TestEqual(TEXT("selected save is dispatched"), Selected, Slot);
		return ++Attempts == 2;
	};
	Panel->OnClosed = [this, &Attempts, &Closes](bool bLoading)
	{
		TestTrue(TEXT("accepted travel is not interpreted as cancellation"), bLoading);
		TestEqual(TEXT("close follows accepted travel"), Attempts, 2);
		++Closes;
	};
	Panel->Accept();
	TestTrue(TEXT("failed travel keeps recovery open"), Panel->IsUp());
	TestEqual(TEXT("failed travel has not closed the panel"), Closes, 0);
	Panel->Accept();
	TestFalse(TEXT("accepted travel closes the panel"), Panel->IsUp());
	TestEqual(TEXT("accepted travel closes once"), Closes, 1);
	return true;
}

namespace
{
struct FCaptureTestResult
{
	TSharedPtr<FEIFrozenFrame> Scene = MakeShared<FEIFrozenFrame>();
	TSharedPtr<FEIFrozenFrame> Window = MakeShared<FEIFrozenFrame>();
	int32 SceneCompletions = 0;
	int32 WindowCompletions = 0;
};

class FVerifyCaptureAndFile final : public IAutomationLatentCommand
{
public:
	FVerifyCaptureAndFile(FAutomationTestBase& InTest, TSharedRef<FCaptureTestResult> InResult, FString InFile,
		IConsoleVariable* InScreenshotDelegate, int32 InOriginalSetting)
		: Test(InTest), Result(MoveTemp(InResult)), File(MoveTemp(InFile)),
		  ScreenshotDelegate(InScreenshotDelegate), OriginalSetting(InOriginalSetting)
	{
	}

	bool Update() override
	{
		const bool bFileWritten = IFileManager::Get().FileSize(*File) > 0;
		if ((!Result->SceneCompletions || !Result->WindowCompletions || !bFileWritten) && FPlatformTime::Seconds() < Deadline)
		{
			return false;
		}
		Test.TestEqual(TEXT("scene capture completed once"), Result->SceneCompletions, 1);
		Test.TestEqual(TEXT("window capture completed once"), Result->WindowCompletions, 1);
		Test.TestTrue(TEXT("scene pixels are valid with screenshot delegates disabled"), Result->Scene->IsValid());
		Test.TestTrue(TEXT("window pixels are valid with screenshot delegates disabled"), Result->Window->IsValid());
		Test.TestTrue(TEXT("the concurrent diagnostic screenshot reached its own file"), bFileWritten);
		ScreenshotDelegate->Set(OriginalSetting, ECVF_SetByConsole);
		IFileManager::Get().Delete(*File);
		return true;
	}

private:
	FAutomationTestBase& Test;
	TSharedRef<FCaptureTestResult> Result;
	FString File;
	IConsoleVariable* ScreenshotDelegate;
	int32 OriginalSetting;
	double Deadline = FPlatformTime::Seconds() + 5.0;
};
}

// CL-184 / CL-141: the backdrop under Multiplayer, Autochess, Load and Options is read without waiting on the GPU on the
// game thread (ReadSurfaceData + FlushRenderingCommands hitched the menu at 2560 x 1440). The frame still arrives,
// with its grey and shot, a few frames later.
struct FFrozenNoStallResult
{
	TSharedPtr<FEIFrozenFrame> Scene = MakeShared<FEIFrozenFrame>();
	int32 Completions = 0;
	int32 BlockingBefore = 0;
};

class FVerifyFrozenNoStall : public IAutomationLatentCommand
{
public:
	FVerifyFrozenNoStall(FAutomationTestBase& InTest, TSharedRef<FFrozenNoStallResult> InResult) : Test(InTest), Result(InResult) {}

	virtual bool Update() override
	{
		if (Result->Completions == 0 && FPlatformTime::Seconds() < Deadline) return false;
		Test.TestEqual(TEXT("the capture completed once"), Result->Completions, 1);
		Test.TestTrue(TEXT("the scene pixels arrived"), Result->Scene->IsValid());
		Test.TestTrue(TEXT("with the grey backdrop"), Result->Scene->Grey.IsValid());
		Test.TestTrue(TEXT("and the save shot"), Result->Scene->Shot.IsValid());
		Test.TestEqual(TEXT("no read waited on the GPU on the game thread"), FEIFrozenFrame::BlockingReads(), Result->BlockingBefore);
		return true;
	}

private:
	FAutomationTestBase& Test;
	TSharedRef<FFrozenNoStallResult> Result;
	double Deadline = FPlatformTime::Seconds() + 5.0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFrozenCaptureNoStall, "CursedLands.Development.Saves.FrozenCaptureNoStall",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEIFrozenCaptureNoStall::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("running with a game viewport"), GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport && !GUsingNullRHI))
	{
		return false;
	}
	const TSharedRef<FFrozenNoStallResult> Result = MakeShared<FFrozenNoStallResult>();
	Result->BlockingBefore = FEIFrozenFrame::BlockingReads();
	FEIFrozenFrame::Request(Result->Scene, [Result] { ++Result->Completions; });
	ADD_LATENT_AUTOMATION_COMMAND(FVerifyFrozenNoStall(*this, Result));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFrozenCaptureIndependent, "CursedLands.Development.Saves.FrozenCaptureIndependent",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEIFrozenCaptureIndependent::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("running with a game viewport"), GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport))
	{
		return false;
	}
	IConsoleVariable* ScreenshotDelegate = IConsoleManager::Get().FindConsoleVariable(TEXT("r.ScreenshotDelegate"));
	if (!TestNotNull(TEXT("screenshot delegate console variable"), ScreenshotDelegate))
	{
		return false;
	}
	const int32 OriginalSetting = ScreenshotDelegate->GetInt();
	ScreenshotDelegate->Set(0, ECVF_SetByConsole);
	const TSharedRef<FCaptureTestResult> Result = MakeShared<FCaptureTestResult>();
	const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()
		/ (TEXT("test-frozen-") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".png")));
	FEIFrozenFrame::Request(Result->Window, [Result] { ++Result->WindowCompletions; }, true);
	FEIFrozenFrame::Request(Result->Scene, [Result] { ++Result->SceneCompletions; });
	FScreenshotRequest::RequestScreenshot(File, false, false);
	ADD_LATENT_AUTOMATION_COMMAND(FVerifyCaptureAndFile(*this, Result, File, ScreenshotDelegate, OriginalSetting));
	return true;
}

// CL-214 (2.0.0-experimental.11 co-op host crash, an access violation inside the Slate renderer's
// OnBackBufferReadyToPresent broadcast): the Escape menu's and the objectives' backdrop captures each bound and
// unbound the present delegate on the game thread while the render thread broadcast it. One hook is bound at engine
// start; here 24 modal captures are asked for while frames present, a new one every frame and every other one
// replacing a pending one, and each must finish through that one binding.
struct FModalHookResult
{
	int32 Requested = 0, Completed = 0, WithPixels = 0;
	FDelegateHandle Hook;
	TArray<TSharedPtr<FEIFrozenFrame>> Frames;
};

class FDriveModalCaptures : public IAutomationLatentCommand
{
public:
	FDriveModalCaptures(FAutomationTestBase& InTest, TSharedRef<FModalHookResult> InResult) : Test(InTest), Result(InResult) {}

	virtual bool Update() override
	{
		if (Result->Requested < 24)
		{
			const TSharedPtr<FEIFrozenFrame> Frame = MakeShared<FEIFrozenFrame>();
			Result->Frames.Add(Frame);
			const TSharedRef<FModalHookResult> Shared = Result;
			FEIFrozenFrame::RequestModal(Frame, [Shared, Frame] { ++Shared->Completed; if (Frame->Grey.IsValid()) ++Shared->WithPixels; });
			++Result->Requested;
			Test.TestTrue(TEXT("the one present hook stays bound"), FEIFrozenFrame::PresentHookHandle == Result->Hook);
			return false;
		}
		if (Result->Completed < Result->Requested && FPlatformTime::Seconds() < Deadline) return false;
		Test.TestEqual(TEXT("every modal capture finished"), Result->Completed, Result->Requested);
		Test.TestTrue(TEXT("captures that were not replaced brought the grey backdrop"), Result->WithPixels >= 1);
		Test.TestTrue(TEXT("the hook bound at engine start is still the one"), FEIFrozenFrame::PresentHookHandle == Result->Hook);
		return true;
	}

private:
	FAutomationTestBase& Test;
	TSharedRef<FModalHookResult> Result;
	double Deadline = FPlatformTime::Seconds() + 20.0;
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIModalCaptureSharedHook, "CursedLands.Development.Saves.ModalCaptureSharedHook",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEIModalCaptureSharedHook::RunTest(const FString& Parameters)
{
	if (!TestTrue(TEXT("running with a game viewport"), GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport && !GUsingNullRHI))
	{
		return false;
	}
	if (!TestTrue(TEXT("the present hook was bound at engine start"), FEIFrozenFrame::PresentHookHandle.IsValid()))
	{
		return false;
	}
	const TSharedRef<FModalHookResult> Result = MakeShared<FModalHookResult>();
	Result->Hook = FEIFrozenFrame::PresentHookHandle;
	ADD_LATENT_AUTOMATION_COMMAND(FDriveModalCaptures(*this, Result));
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "EIDataImport.h"
// Audit 2026-11-10 P1 "Replacing imported game data can delete the working copy before accepting the
// replacement": a replaced copy queued by an import is taken back, not removed, when the start that
// should open its replacement fails (data_switch.gd opens the new folder before discarding the old).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIImportKeepsReplacedCopy, "CursedLands.Development.Saves.ImportKeepsReplacedCopy",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIImportKeepsReplacedCopy::RunTest(const FString& Parameters)
{
	const FString Pending = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIImportDiscard.cfg"));
	FString Before;
	const bool bHadPending = FFileHelper::LoadFileToString(Before, *Pending);
	const FString Old = FPaths::Combine(FEIDataImport::Base(), TEXT("game-test-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	IFileManager::Get().MakeDirectory(*FPaths::Combine(Old, TEXT("maps")), true);
	FFileHelper::SaveStringToFile(TEXT("zone"), *FPaths::Combine(Old, TEXT("maps/zone1.mpr")));
	ON_SCOPE_EXIT
	{
		IFileManager::Get().DeleteDirectory(*Old, false, true);
		if (bHadPending) FFileHelper::SaveStringToFile(Before, *Pending); else IFileManager::Get().Delete(*Pending);
	};
	IFileManager::Get().Delete(*Pending);
	FEIDataImport::DiscardLater(Old, TEXT("lost_in_astral"));
	FString Campaign;
	const FString Back = FEIDataImport::RestorePending(Campaign);
	TestEqual(TEXT("the replaced copy comes back"), Back, Old);
	TestEqual(TEXT("with its campaign"), Campaign, FString(TEXT("lost_in_astral")));
	TestTrue(TEXT("its files are still there"), IFileManager::Get().FileExists(*FPaths::Combine(Old, TEXT("maps/zone1.mpr"))));
	FEIDataImport::DiscardPending();
	TestTrue(TEXT("nothing is left queued to remove it"), IFileManager::Get().FileExists(*FPaths::Combine(Old, TEXT("maps/zone1.mpr"))));
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
// Audit 2026-11-10 P2 "A successful world save can leave an older name, timestamp or preview": a new
// world whose sidecars cannot be written must not show the previous save's name, time or picture.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveDropsStaleSidecars, "CursedLands.Development.Saves.NoStaleSidecars",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveDropsStaleSidecars::RunTest(const FString& Parameters)
{
	const FString Slot = TEXT("test-sidecars-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	TestTrue(TEXT("the old world"), EISaves::WriteSave(Slot, Save));
	TestTrue(TEXT("the old name"), EISaves::WriteInfo(Slot, 5.0f, TEXT("gipat"), TEXT("gz1g"), TEXT("Old generation")));
	const FString Shot = EISaves::SlotPath(Slot, TEXT("shot.png"));
	FFileHelper::SaveStringToFile(TEXT("old picture"), *Shot);
	TestEqual(TEXT("the list shows the old name"), EISaves::Read(Slot).Name, FString(TEXT("Old generation")));
	// The new world is written; its sidecars could not be: they are dropped, not kept from before.
	TestTrue(TEXT("the new world"), EISaves::WriteSave(Slot, Save));
	TestTrue(TEXT("the old info goes"), EISaves::DropSidecar(Slot, TEXT("info.sav")));
	TestTrue(TEXT("the old picture goes"), EISaves::DropSidecar(Slot, TEXT("shot.png")));
	const FEISaveEntry Entry = EISaves::Read(Slot);
	TestTrue(TEXT("no name from the previous save"), Entry.Name.IsEmpty());
	TestFalse(TEXT("the world is still listed as a save"), Entry.bError);
	TestFalse(TEXT("no picture from the previous save"), IFileManager::Get().FileExists(*Shot));
	TestTrue(TEXT("dropping a missing sidecar is fine"), EISaves::DropSidecar(Slot, TEXT("shot.png")));
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "ImageUtils.h"
#include "Engine/Texture2D.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
// Port audit AUD-b16627c: an old info or picture that is held open (readable, not removable) when a new world is
// saved over the slot is neither shown with the new save nor renamed; a later successful write takes over.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveLockedSidecars, "CursedLands.Development.Saves.LockedSidecars",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveLockedSidecars::RunTest(const FString& Parameters)
{
	const FString Slot = TEXT("test-locked-") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	ON_SCOPE_EXIT { EISaves::Delete(Slot); };
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Map = TEXT("zone1");
	Save->Mob = TEXT("zone1");
	TestTrue(TEXT("the old world"), EISaves::WriteSave(Slot, Save));
	TestTrue(TEXT("the old name"), EISaves::WriteInfo(Slot, 5.0f, TEXT("gipat"), TEXT("gz1g"), TEXT("Old generation")));
	const FString Info = EISaves::SlotPath(Slot, TEXT("info.sav")), Shot = EISaves::SlotPath(Slot, TEXT("shot.png"));
	TArray<FColor> Pixels;
	Pixels.Init(FColor::Red, 4);
	TArray64<uint8> Png;
	FImageUtils::PNGCompressImageArray(2, 2, TArrayView64<const FColor>(Pixels.GetData(), Pixels.Num()), Png);
	TestTrue(TEXT("the old picture"), FFileHelper::SaveArrayToFile(Png, *Shot));
	TestNotNull(TEXT("the old picture is shown"), EISaves::LoadShot(Slot));

	// Held open by something else: readable, not writable or removable (no FILE_SHARE_WRITE / DELETE).
	auto Hold = [](const FString& Path)
	{
		return CreateFileW(*FPaths::ConvertRelativePathToFull(Path), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
	};
	HANDLE HeldInfo = Hold(Info), HeldShot = Hold(Shot);
	if (!TestTrue(TEXT("both sidecars held"), HeldInfo != INVALID_HANDLE_VALUE && HeldShot != INVALID_HANDLE_VALUE)) return false;
	bool bReleased = false;
	auto Release = [&] { if (!bReleased) { CloseHandle(HeldInfo); CloseHandle(HeldShot); bReleased = true; } };
	ON_SCOPE_EXIT { Release(); };

	// The game mode's save: the world, then the info (fails: held), its removal, the picture's removal.
	TestTrue(TEXT("the new world"), EISaves::WriteSave(Slot, Save));
	TestFalse(TEXT("the held info cannot be replaced"), EISaves::WriteInfo(Slot, 9.0f, TEXT("gipat"), TEXT("gz1g"), TEXT("New generation")));
	TestFalse(TEXT("the held info cannot be removed"), EISaves::DropSidecar(Slot, TEXT("info.sav")));
	TestFalse(TEXT("the held picture cannot be removed"), EISaves::DropSidecar(Slot, TEXT("shot.png")));
	const FEISaveEntry Entry = EISaves::Read(Slot);
	TestTrue(TEXT("no name from the previous save"), Entry.Name.IsEmpty());
	TestFalse(TEXT("the world is still listed as a save"), Entry.bError);
	TestNull(TEXT("no picture from the previous save"), EISaves::LoadShot(Slot));
	TestFalse(TEXT("the previous save's info is not renamed"), EISaves::Rename(Slot, TEXT("Renamed")));
	int32 Listed = 0;
	for (const FEISaveEntry& E : EISaves::List()) Listed += E.Slot == Slot ? 1 : 0;
	TestEqual(TEXT("the slot is listed once"), Listed, 1);

	// Released: the next save's sidecars are written and shown again.
	Release();
	TestTrue(TEXT("the info is written"), EISaves::WriteInfo(Slot, 9.0f, TEXT("gipat"), TEXT("gz1g"), TEXT("New generation")));
	TestEqual(TEXT("the new name is shown"), EISaves::Read(Slot).Name, FString(TEXT("New generation")));
	TestFalse(TEXT("the info's mark is gone"), IFileManager::Get().FileExists(*(Info + TEXT(".stale"))));
	TestTrue(TEXT("the old picture goes now"), EISaves::DropSidecar(Slot, TEXT("shot.png")));
	return true;
}
// LDP-783ef41: a manual save's picture resized the whole frame again on the game thread, although Prepare had already
// made the same-size picture on a worker. ShotPng now encodes that prepared picture: blacking the full frame out after
// it was filled leaves the picture as it was (the old ShotPng resized the black frame).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveShotUsesPreparedPicture, "CursedLands.Development.Saves.ShotUsesPreparedPicture",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveShotUsesPreparedPicture::RunTest(const FString& Parameters)
{
	constexpr int32 W = 2048, H = 1536;
	TArray<FColor> Colors;
	Colors.SetNumUninitialized(W * H);
	for (int32 Y = 0; Y < H; ++Y)
		for (int32 X = 0; X < W; ++X) Colors[Y * W + X] = FColor(uint8(X / 8), uint8(Y / 6), uint8((X + Y) / 14), 255);
	FEIFrozenFrame Frame;
	Frame.Fill(W, H, Colors);
	TestEqual(TEXT("the prepared picture is the save's size"), FIntPoint(Frame.ShotW, Frame.ShotH), FIntPoint(1024, 768));
	TestEqual(TEXT("the prepared picture keeps its pixels"), Frame.ShotPixels.Num(), 1024 * 768);
	TArray64<uint8> Png;
	if (!TestTrue(TEXT("the picture encodes"), Frame.ShotPng(Png))) return false;
	for (FColor& C : Frame.Pixels) C = FColor::Black;
	TArray64<uint8> Again;
	if (!TestTrue(TEXT("the picture encodes again"), Frame.ShotPng(Again))) return false;
	TestTrue(TEXT("the picture is the prepared one, not a new resize of the frame"), Again == Png);
	return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIErrorSaveNameTest, "CursedLands.Saves.ErrorSaveTranslated",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-661bec6: an unreadable save without a stored name was listed as "Error Save" in every language.
bool FEIErrorSaveNameTest::RunTest(const FString& Parameters)
{
	const FString Was = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(Was); };
	FEISaveEntry E;
	E.Slot = TEXT("save7");
	E.bError = true;
	const TPair<const TCHAR*, const TCHAR*> Expected[] = {{TEXT("en"), TEXT("Error Save")},
		{TEXT("ru"), TEXT("Ошибка сохранения")}, {TEXT("de"), TEXT("Fehlerhafter Spielstand")}};
	for (const auto& Row : Expected)
	{
		EIText::SetLanguage(Row.Key);
		TestEqual(FString::Printf(TEXT("the error save's name in %s (before: English)"), Row.Key),
			EISaves::DisplayName(nullptr, E), FString(Row.Value));
	}
	return !HasAnyErrors();
}
#endif
