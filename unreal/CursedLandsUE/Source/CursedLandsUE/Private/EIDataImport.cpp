#include "EIDataImport.h"

#include "EIFormats_gameimport.h"
#include "EIMods.h"
#include "EINativePath.h"
#include "EIText.h"
#include "Async/Async.h"
#include "HAL/FileManager.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include <filesystem>

namespace
{
namespace gi = ei::gameimport;
FString ImportProblemText(const gi::Problem& Problem)
{
	FString Out = EIText::T(*EIMods::ToF(Problem.key));
	if (Problem.arg.empty()) return Out;
	return Out.Replace(TEXT("%s"), *EIMods::ToF(Problem.arg)).Replace(TEXT("%d"), *EIMods::ToF(Problem.arg));
}
FString ImportPendingFile() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EIImportDiscard.cfg")); }
}

struct FEIDataImport::FJob
{
	gi::Progress Progress;
	TFuture<void> Future;
	std::atomic<bool> bDone{false};
	bool bDiscs = false, bStarted = false;
	std::atomic<int32> Stage{0};  // 0 reading the source, 1 unpacking, 2 checking
	gi::Problem Problem;
	std::string Campaign;
	std::filesystem::path Folder;
};

FEIDataImport::~FEIDataImport()
{
	if (!Job) return;
	Job->Progress.cancel = true;
	Job->Future.Wait();
	gi::discard(Job->Folder, std::filesystem::path(*Base()));
}

FString FEIDataImport::Base()
{
	return EINativePath(FPaths::ProjectSavedDir());
}

void FEIDataImport::Start(const TArray<FString>& Paths, bool bDiscs, const FString& ExpectedCampaign)
{
	if (bBusy) return;
	Error.Reset();
	Folder.Reset();
	Campaign.Reset();
	Job = MakeShared<FJob>();
	Job->bDiscs = bDiscs;
	bBusy = true;
	bFinished = false;
	std::vector<std::filesystem::path> Sources;
	for (const FString& Path : Paths) Sources.emplace_back(*Path);
	const std::filesystem::path Root(*Base());
	const std::string Expected = EIMods::ToUtf8(ExpectedCampaign);
	const uint64 Seed = uint64(FDateTime::UtcNow().GetTicks());
	TSharedPtr<FJob> Work = Job;
	Work->Future = Async(EAsyncExecution::Thread, [Work, Sources, Root, Expected, bDiscs, Seed]
	{
		gi::Progress& Progress = Work->Progress;
		const auto Run = [&]() -> gi::Problem
		{
			const std::filesystem::path Destination = gi::newImportFolder(Root, Seed);
			std::error_code Ec;
			const auto Create = [&]() { return std::filesystem::create_directories(Destination, Ec) && !Ec; };
			gi::Problem Problem;
			if (bDiscs)
			{
				const gi::DiscSet Set = gi::discOpen(Sources);
				if (!Set.error.empty()) return Set.error;
				if (!Create()) return {"Could not create the private import folder.", {}};
				Work->Folder = Destination;
				Work->Stage = 1;
				Problem = gi::discExtract(Set, Destination, Progress);
			}
			else if (Sources.size() != 1) return {"Cannot open the installer.", {}};
			else if (gi::isDataPack(Sources[0]))
			{
				if (!Create()) return {"Could not create the private import folder.", {}};
				Work->Folder = Destination;
				Work->Stage = 1;
				Problem = gi::packExtract(Sources[0], Destination, Progress);
			}
			else
			{
				const gi::InnoSetup Setup = gi::innoOpen(Sources[0]);
				if (!Setup.error.empty()) return Setup.error;
				if (!Create()) return {"Could not create the private import folder.", {}};
				Work->Folder = Destination;
				Work->Stage = 1;
				Problem = gi::innoExtract(Setup, Destination, Progress,
					gi::extractThreads(unsigned(FPlatformMisc::NumberOfCoresIncludingHyperthreads()), PLATFORM_ANDROID || PLATFORM_IOS));
			}
			if (!Problem.empty()) return Problem;
			if (Progress.cancel.load()) return {"Import cancelled.", {}};
			Work->Stage = 2;
			Problem = gi::verifyFolder(Destination);
			if (!Problem.empty()) return Problem;
			Work->Campaign = gi::folderCampaign(Destination);
			if (bDiscs && Work->Campaign != "lost_in_astral") return {"These images are not the supported Lost in Astral discs.", {}};
			if (!Expected.empty() && Work->Campaign != Expected) return {"These files belong to the other game. Select its tab to import them.", {}};
			return {};
		};
		Work->Problem = Run();
		if (!Work->Problem.empty() && !Work->Folder.empty())
		{
			gi::discard(Work->Folder, Root);
			Work->Folder.clear();
		}
		Work->bDone = true;
	});
}

void FEIDataImport::Cancel()
{
	if (Job) Job->Progress.cancel = true;
}

void FEIDataImport::Tick()
{
	if (!bBusy || !Job || !Job->bDone) return;
	Job->Future.Wait();
	if (Job->Problem.empty() && Job->Progress.cancel.load())
	{
		// Cancelled after the worker's last check: nothing is published (AUD-82991ea).
		if (!Job->Folder.empty()) gi::discard(Job->Folder, std::filesystem::path(*Base()));
		Job->Folder.clear();
		Job->Problem = {"Import cancelled.", {}};
	}
	if (!Job->Problem.empty()) Error = ImportProblemText(Job->Problem);
	else
	{
#if PLATFORM_WINDOWS
		Folder = FString(Job->Folder.generic_wstring().c_str());
#else
		Folder = UTF8_TO_TCHAR(Job->Folder.generic_string().c_str());
#endif
		Campaign = EIMods::ToF(Job->Campaign);
	}
	Job.Reset();
	bBusy = false;
	bFinished = true;
}

bool FEIDataImport::JustFinished()
{
	const bool bOut = bFinished;
	bFinished = false;
	return bOut;
}

float FEIDataImport::Fraction() const
{
	return Job ? Job->Progress.fraction() : 0.0f;
}

FString FEIDataImport::StatusText() const
{
	if (!Job) return FString();
	if (Job->Progress.cancel.load()) return EIText::T(TEXT("Cancelling…"));
	if (Job->Stage.load() == 0) return EIText::T(TEXT("Reading the selected files…"));
	if (Job->Stage.load() == 2) return EIText::T(TEXT("Checking the imported files…"));
	const FString Percent = FString::FromInt(FMath::RoundToInt(Fraction() * 100.0f));
	return EIText::T(Job->bDiscs ? TEXT("Importing discs: %d%%") : TEXT("Unpacking installer: %d%%")).Replace(TEXT("%d%%"), *(Percent + TEXT("%")));
}

void FEIDataImport::DiscardLater(const FString& Path, const FString& Campaign)
{
	FString Text;
	FFileHelper::LoadFileToString(Text, *ImportPendingFile());
	Text += (Campaign.IsEmpty() ? Path : Campaign + TEXT("\t") + Path) + TEXT("\n");
	FFileHelper::SaveStringToFile(Text, *ImportPendingFile(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void FEIDataImport::DiscardPending()
{
	TArray<FString> Rows;
	if (!FFileHelper::LoadFileToStringArray(Rows, *ImportPendingFile())) return;
	const std::filesystem::path Root(*Base());
	for (const FString& Row : Rows)
	{
		FString Campaign, Path = Row;
		Row.Split(TEXT("\t"), &Campaign, &Path);
		if (!Path.IsEmpty()) gi::discard(std::filesystem::path(*Path), Root);
	}
	IFileManager::Get().Delete(*ImportPendingFile());
}

FString FEIDataImport::RestorePending(FString& OutCampaign)
{
	TArray<FString> Rows;
	OutCampaign.Reset();
	if (!FFileHelper::LoadFileToStringArray(Rows, *ImportPendingFile())) return FString();
	IFileManager::Get().Delete(*ImportPendingFile());
	for (int32 I = Rows.Num() - 1; I >= 0; --I)
	{
		FString Campaign, Path = Rows[I];
		Rows[I].Split(TEXT("\t"), &Campaign, &Path);
		if (!Path.IsEmpty() && IFileManager::Get().DirectoryExists(*Path))
		{
			OutCampaign = Campaign;
			return Path;
		}
	}
	return FString();
}
