#pragma once
// platform/data_import.gd and ui/setup_screen.gd's import: an installer, a private data pack or
// Lost in Astral's two disc images unpacked into a new folder under Saved, on a worker. Nothing is
// run and the sources are only read. A failed or cancelled import is removed again.
#include "CoreMinimal.h"
#include "Async/Future.h"

class FEIDataImport
{
public:
	~FEIDataImport();
	// Installer or .eipack: one path. Discs: the two images, in any order.
	void Start(const TArray<FString>& Paths, bool bDiscs, const FString& ExpectedCampaign);
	void Cancel();
	void Tick();
	bool Busy() const { return bBusy; }
	float Fraction() const;
	FString StatusText() const;
	bool JustFinished();
	FString Error, Folder, Campaign;  // of the finished job

	// The folder imports go under, and the old copies a finished import leaves to the next start:
	// a process has its archives open, so they are removed before anything opens them again.
	static FString Base();
	// data_switch.gd: the replaced copy goes only once its replacement has opened. A start whose
	// new folder fails takes the replaced copy back (RestorePending) and removes nothing.
	static void DiscardLater(const FString& Path, const FString& Campaign = FString());
	static void DiscardPending();
	static FString RestorePending(FString& OutCampaign);
private:
	struct FJob;
	TSharedPtr<FJob> Job;
	bool bBusy = false, bFinished = false;
};
