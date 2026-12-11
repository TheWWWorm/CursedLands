#pragma once

#include "CoreMinimal.h"
#include "EIFormats_rule_profiles.h"
#include "EIFormats_hud.h"
#include "Styling/SlateBrush.h"
#include "Widgets/SLeafWidget.h"

class UTexture2D;

// The main menu's "Game setup" before a new campaign (ui/difficulty_panel.gd
// DifficultyPanel over SettingsDialog): the carved saveload frame over the
// dark panel, the heading, the campaign and profile, the Difficulty card with
// the Normal and Easy toggles (stone plates: the saveload rim, the campinfo
// face) and their help, Back and Start game. Sized by UiScale.dialog
// (ei::menu::setup*); text in the interface serif at the displayed size. Esc
// is Back, Enter Start game. Named no-package profiles edit the supported rules; package mods are separate.
class SEIGameSetup : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIGameSetup) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void SetTextures(UTexture2D* Saveload, UTexture2D* Campinfo);
	// open(true): a new campaign starts from the shipped defaults (Normal). open(false), the Multiplayer
	// page's Game setup: the current level, and Done instead of Start game.
	void Open(bool bInNewGame = true, int32 CurrentLevel = 0);
	TFunction<void(int32)> OnDone;
	bool bNewGame = true;
	bool bModsAvailable = true;  // in a running game mods and rules wait for the main menu
	bool IsUp() const { return bUp; }
	// 0 Normal, 1 Easy, 2 Back, 3 Start game.
	void Press(int32 Control);
	// The control under a point of this widget's pixels (-1 none).
	int32 HitAt(const FVector2f& Px) const;
	// A control's centre in this widget's pixels (smoke runs click it there).
	FVector2f ControlCentre(int32 Control) const;

	TFunction<void(int32)> OnAccept;  // the chosen level
	TFunction<void()> OnCancel;
 TFunction<void()> OnProfiles;
 ei::ruleprofiles::Rules Draft=ei::ruleprofiles::defaults();
 bool bProfilesOpen=false;
 FString RulesError;
 void RefreshProfile(){LayoutScale=0;}
 // The rules its "Mods and rules" applied (PAR-69a2583). A new game keeps them for that game (Start game's BeginRun
 // takes the draft); the settings setup (Options, the Network screen) stores them at once, as mod_panel.gd
 // apply_settings does, or keeps the old draft and shows why it could not.
 void RulesApplied(const ei::ruleprofiles::Rules& Rules);
 // EIRulesProfiles::StoreRules unless set (a test outside the main menu stands in for it).
 TFunction<bool(const ei::ruleprofiles::Rules&, FString&)> StoreRules;
	FString CampaignTitleKey = TEXT("Main game — Evil Islands");
	int32 Level = 0;
 int32 FocusControl=3;
	int32 Opens = 0, Hover = -1;
	// The last painted dialog scale and surface (pixels); 0 / empty before.
	float PaintedScale() const { return LayoutScale; }
	ei::hud::Rect PaintedSurface() const { return LayoutScale > 0.0f ? ei::menu::setupSurface(ViewPx.X, ViewPx.Y, LayoutScale) : ei::hud::Rect(); }
	// The controls' rects in dialog units (smoke logs, against the remake's).
	FString LayoutText() const;

	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Culling, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle& Style, bool bParentEnabled) const override;
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(800.0, 600.0); }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnMouseMove(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override;
	virtual FReply OnKeyDown(const FGeometry& G, const FKeyEvent& E) override;

private:
	bool bUp = false;
	bool bSaveload = false, bCampinfo = false;
	FSlateBrush SaveloadBrush, CampinfoBrush;
	// The layout for the last painted size (dialog units) and its scale.
	mutable ei::menu::SetupLayout Layout;
	mutable TArray<FString> SummaryLines, StatusLines, HelpLines[2];
	mutable float LayoutScale = 0.0f;
	mutable FVector2f ViewPx = FVector2f::ZeroVector;
	void Relayout(const FVector2f& View) const;
	void Close();
};
