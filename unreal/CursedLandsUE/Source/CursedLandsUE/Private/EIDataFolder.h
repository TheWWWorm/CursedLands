#pragma once

#include "CoreMinimal.h"
#include "EIDataImport.h"
#include "Widgets/SCompoundWidget.h"

class SEditableTextBox;
class STextBlock;
class SProgressBar;

using FRootMap = TMap<FString, FString>;

// The first-run screen can draw before any artwork or text archives are open.
// ui/setup_screen.gd: a folder, an installer, a data pack or the expansion's discs.
class SEIDataFolder : public SCompoundWidget
{
public:
	DECLARE_DELEGATE_OneParam(FOnUse, const FString&);
	DECLARE_DELEGATE_TwoParams(FOnImported, const FString&, const FString&);
	SLATE_BEGIN_ARGS(SEIDataFolder) : _Locked(false) {}
		SLATE_ARGUMENT(FString, InitialFolder)
		SLATE_ARGUMENT(bool, Locked)
		SLATE_ARGUMENT(FString, Campaign)         // the selected game, its folder if known
		SLATE_ARGUMENT(FString, CurrentFiles)     // Game files: what is in use now
		SLATE_ARGUMENT(FRootMap, Roots)
		SLATE_EVENT(FOnUse, OnUse)
		SLATE_EVENT(FOnImported, OnImported)
		SLATE_EVENT(FSimpleDelegate, OnQuit)
		SLATE_EVENT(FSimpleDelegate, OnBack)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual ~SEIDataFolder();
	virtual void Tick(const FGeometry& Geometry, const double Time, const float Delta) override;
	void FocusPath();
	void SetError(const FString& Message);
	void SubmitPath(const FString& Path);
	// The game whose tab the player chose; empty until one was.
	FString ChosenCampaign() const { return Chosen; }
	void ChooseCampaign(const FString& Id) { Choose(Id); }
	bool ImportBusy() const { return Import.Busy(); }
	FString ErrorText() const;

private:
	FReply Submit();
	void Choose(const FString& Id);
	// Campaign: the one the picker's request was made for (empty: the chosen tab now).
	void StartInstaller(const FString& Path, const FString& Campaign = FString());
	void StartDiscs(const TArray<FString>& Paths, const FString& Campaign = FString());
	// EIDocumentPicker's copies under import, removed when it finishes, or when the screen closes (Back) while the
	// import still runs: declared before Import, so the import's destructor has stopped its worker first
	// (AUD-eadfbb8: Back mid-import left the copies in import-picked).
	struct FPickedCopies
	{
		TArray<FString> Paths;
		~FPickedCopies();
	} PickedCopies;
	friend class FEIDataFolderBackTest;
	int32 PickRequest = 0;  // this screen's outstanding picker request
public:
	int32 PickedImports = 0;
private:
	FOnUse OnUse;
	FOnImported OnImported;
	FEIDataImport Import;
	TMap<FString, FString> Roots;
	FString Selected, Chosen;
	TSharedPtr<SEditableTextBox> PathBox;
	TSharedPtr<SEditableTextBox> InstallerBox;
	TSharedPtr<STextBlock> ErrorLabel;
};
