#pragma once
// ui/mod_panel.gd: installed packages, the reviewed downloads, the profiles and game rules
// (the existing panel), and mod options. Package changes restart the game.
#include "CoreMinimal.h"
#include "EIMods.h"
#include "Widgets/SCompoundWidget.h"
#include "EIPadPanel.h"

class SVerticalBox;
class SScrollBox;
class SEIRulesProfilesPanel;

class SEIModPanel : public SCompoundWidget, public IEIPadPanel
{
public:
	SLATE_BEGIN_ARGS(SEIModPanel) {}
	SLATE_END_ARGS()
	// bInGame (ModStore.session() != null): packages and profiles wait for the main menu;
	// game rules apply to the running game where it allows them, mod options too.
	void Construct(const FArguments&, float Scale, bool bInGameIn = false);
	bool InGame() const { return bInGame; }
	TFunction<void()> OnClose;
	void ShowPage(const FString& Page);
	FString CurrentPage() const { return Page; }
	FString StatusLine() const { return Status; }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& Event) override;
	virtual void Tick(const FGeometry& Geometry, const double Time, const float Delta) override;
	// The pad (ModPanel.pad_press): its controls as snap targets, B / Start close, Y applies.
	virtual bool PadActive() const override { return GetVisibility().IsVisible(); }
	virtual void PadTargets(TArray<FBox2D>& Out) const override { FocusableTargets(ConstCastSharedRef<SWidget>(AsShared()), Out); }
	virtual bool PadPress(const FString& Action, bool bDown) override;
private:
	void Close();
	void BuildMods(TSharedRef<SVerticalBox> Body);
	void BuildOptions(TSharedRef<SVerticalBox> Body);
	void BuildProfiles(TSharedRef<SVerticalBox> Body);
	void Apply();
	void ImportPackage();
	void StartDownload(const FString& Id);
	TSharedRef<SWidget> Button(const FString& Label, FName ButtonTag, TFunction<void()> Action, TAttribute<bool> Enabled = true);
	TSharedRef<SWidget> Line(const FString& Text, bool bMuted = false);
	float K = 1.0f;
	int32 FontSize = 18;
	bool bInGame = false;
	FString Page = TEXT("mods");
	FString Status;
	TArray<FString> Draft;
	std::map<std::string, double> DraftValues;
	TSharedPtr<SVerticalBox> BodyHost;
	TSharedPtr<SScrollBox> Scroll;
	TSharedPtr<SScrollBox> StatusScroll;
	// ModPanel._apply's visible / disabled: the button and the pad's Y read one rule (PAR-53ffd64: Y never applied).
	bool ApplyShown() const;
	bool ApplyEnabled() const;
	friend class FEIModPanelPadApplyTest;
	EIMods::FPackageJobs& Packages = EIMods::PackageJobs();
	TArray<TSharedPtr<FString>> Slots;
	TSharedPtr<FString> SelectedSlot;
};
