// GH-307: a guest refused for its mods fetches the host's gameplay packages the download catalog does not offer.
// The guest connects again and, instead of its hello, asks for those packages; the host checks it with the hello's
// own gates (UEICoopSessionSubsystem::Gate) and sends each one as a stored package archive (ei::modstore::
// packInstalled), in parts the guest asks for a few at a time. The guest installs them through the package jobs,
// each checked against the host's content digest, takes the host's setup and restarts (UEICoopFrontend).
#include "EICoopSessionPlayerController.h"
#include "EICoopFrontend.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionSubsystem.h"
#include "EIMods.h"
#include "EIText.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
constexpr int32 FetchPartBytes = 32 * 1024;
constexpr int32 FetchWindow = 4;  // parts asked for and not yet here
int32 FetchParts(int64 Size) { return int32((Size + FetchPartBytes - 1) / FetchPartBytes); }
}

// The guest: once its controller has its manifest and name, it asks for the packages instead of saying hello.
void AEICoopSessionPlayerController::TickSessionFetch()
{
	if (bFetchSent) return;
	const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this);
	if (!Frontend || Frontend->HostFetchKeys().IsEmpty()) return;
	bFetchSent = true;
	ServerSessionFetch(LocalManifest, LocalName, Frontend->HostFetchKeys());
}

void AEICoopSessionPlayerController::ServerSessionFetch_Implementation(const FEICoopManifest& Manifest, const FString& Name, const TArray<FString>& Keys)
{
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	FetchPackages.Reset();
	FetchSizes.Reset();
	const EEICoopSessionReply Reply = Session ? Session->Fetch(this, Manifest, Name, Keys, FetchPackages) : EEICoopSessionReply::NotReady;
	UE_LOG(LogTemp, Display, TEXT("Native session fetch: %d packages asked, reply %u"), Keys.Num(), unsigned(Reply));
	if (Reply != EEICoopSessionReply::Accepted)
	{
		FetchPackages.Reset();
		ClientSessionFetchInfo(uint8(Reply), {});
		if (UNetConnection* Connection = GetNetConnection()) Connection->Close();
		return;
	}
	for (const TArray<uint8>& Package : FetchPackages) FetchSizes.Add(Package.Num());
	ClientSessionFetchInfo(uint8(Reply), FetchSizes);
}

void AEICoopSessionPlayerController::ServerSessionFetchPart_Implementation(int32 Package, int32 Part)
{
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	// The guest has them all, or stops: the connection ends here, as it does for anything out of order.
	if (Package < 0 || !Session || !Session->FetchContinues(this) || !FetchPackages.IsValidIndex(Package) || Part < 0 ||
		Part >= FetchParts(FetchPackages[Package].Num()))
	{
		FetchPackages.Reset();
		if (UNetConnection* Connection = GetNetConnection()) Connection->Close();
		return;
	}
	const int64 At = int64(Part) * FetchPartBytes;
	const int32 Count = int32(FMath::Min<int64>(FetchPartBytes, FetchPackages[Package].Num() - At));
	ClientSessionFetchPart(Package, Part, TArray<uint8>(FetchPackages[Package].GetData() + At, Count));
}

bool AEICoopSessionPlayerController::AskNextFetchPart()
{
	while (FetchAskPackage < FetchSizes.Num() && FetchAskPart >= FetchParts(FetchSizes[FetchAskPackage]))
	{
		++FetchAskPackage;
		FetchAskPart = 0;
	}
	if (FetchAskPackage >= FetchSizes.Num()) return false;
	ServerSessionFetchPart(FetchAskPackage, FetchAskPart++);
	return true;
}

void AEICoopSessionPlayerController::ClientSessionFetchInfo_Implementation(uint8 Reply, const TArray<int64>& Sizes)
{
	if (GetNetMode() != NM_Client || !IsLocalController() || Failed) return;
	UEICoopFrontend* Frontend = UEICoopFrontend::Get(this);
	if (!Frontend) return;
	const int32 Count = Frontend->HostFetchKeys().Num();
	bool bSizes = Sizes.Num() == Count;
	for (const int64 Size : Sizes) bSizes = bSizes && Size > 0 && Size <= int64(ei::modstore::MaxPackage) + 16 * 1024 * 1024;
	if (Reply != uint8(EEICoopSessionReply::Accepted) || !bSizes)
	{
		Failed = true;
		Frontend->HostModsFetchFailed(Reply != uint8(EEICoopSessionReply::Accepted) ? EICoopSessionIdentity::RefusalText(Reply) :
			EIText::T(TEXT("The host could not send its mods.")));
		return;
	}
	FetchSizes = Sizes;
	FetchPackages.SetNum(Count);
	for (int32 Index = 0; Index < Count; ++Index) FetchPackages[Index].Reserve(Sizes[Index]);
	FetchAskPackage = FetchAskPart = FetchGotPackage = FetchGotPart = 0;
	for (int32 Asked = 0; Asked < FetchWindow && AskNextFetchPart(); ++Asked) {}
}

void AEICoopSessionPlayerController::ClientSessionFetchPart_Implementation(int32 Package, int32 Part, const TArray<uint8>& Bytes)
{
	if (GetNetMode() != NM_Client || !IsLocalController() || Failed) return;
	UEICoopFrontend* Frontend = UEICoopFrontend::Get(this);
	if (Frontend && Frontend->HostFetchStopped())
	{
		Failed = true;
		ServerSessionFetchPart(-1, -1);
		Frontend->HostModsFetchFailed(EIText::T(TEXT("Download cancelled.")));
		return;
	}
	// Reliable and in order: each part is the next one expected, its size what the archive's length leaves.
	const bool bExpected = Frontend && FetchSizes.IsValidIndex(Package) && Package == FetchGotPackage && Part == FetchGotPart &&
		Bytes.Num() == int32(FMath::Min<int64>(FetchPartBytes, FetchSizes[Package] - int64(Part) * FetchPartBytes));
	if (!bExpected)
	{
		Failed = true;
		ServerSessionFetchPart(-1, -1);
		if (Frontend) Frontend->HostModsFetchFailed(EIText::T(TEXT("The host could not send its mods.")));
		return;
	}
	FetchPackages[Package].Append(Bytes);
	if (++FetchGotPart >= FetchParts(FetchSizes[Package]))
	{
		++FetchGotPackage;
		FetchGotPart = 0;
	}
	int64 Got = 0, Total = 0;
	for (int32 Index = 0; Index < FetchSizes.Num(); ++Index)
	{
		Total += FetchSizes[Index];
		Got += FetchPackages[Index].Num();
	}
	Frontend->HostModsFetchProgress(FMath::Min(FetchGotPackage, FetchSizes.Num() - 1), FetchSizes.Num(), float(double(Got) / double(FMath::Max<int64>(Total, 1))));
	if (FetchGotPackage < FetchSizes.Num())
	{
		AskNextFetchPart();
		return;
	}
	// All here: the archives in a folder of their own under the mods root, for the install that checks each.
	const FString Folder = FPaths::Combine(EIMods::RootFolder(), TEXT(".fetch-") + FGuid::NewGuid().ToString(EGuidFormats::Digits));
	TArray<FString> Files;
	for (int32 Index = 0; Index < FetchPackages.Num(); ++Index)
	{
		const FString File = FPaths::Combine(Folder, FString::Printf(TEXT("%d.eimod"), Index));
		if (!FFileHelper::SaveArrayToFile(FetchPackages[Index], *File))
		{
			Files.Reset();
			break;
		}
		Files.Add(File);
	}
	FetchPackages.Reset();
	Failed = true;  // this connection only fetched: no hello follows
	ServerSessionFetchPart(-1, -1);
	if (Files.IsEmpty())
	{
		IFileManager::Get().DeleteDirectory(*Folder, false, true);
		Frontend->HostModsFetchFailed(EIText::T(TEXT("Could not create the mod storage folder.")));
		return;
	}
	Frontend->HostModsFetched(Files, Folder);
}
