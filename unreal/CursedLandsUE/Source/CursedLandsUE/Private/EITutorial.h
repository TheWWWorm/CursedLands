#pragma once

#include "CoreMinimal.h"
#include "EIFormats_tutorial.h"

class AEIMapActor;
class AEIUnit;
class FSlateWindowElementList;
class UEIHostilitySubsystem;
struct FEICoopTutorialRow;
namespace ei { class Database; }
namespace ei::unitview { struct Record; }
struct FGeometry;

// The tutorial hint card shared by the HUD and the screens (ui/tutorial_panel.gd
// TutorialPanel): the learning history, the card's layout and its Slate paint.
namespace EITutorial
{
// TutorialProgress: <options file>-tutorial.cfg beside the player's options.
ei::tutorial::Progress& Progress();
void Save();
// TutorialGuide.available for the edition (a topic, or "tutorial <id>" pages).
bool Available(const UObject* Context, const std::string& Id);
bool Enabled();  // option show_tutorial
bool Opponents(const AEIUnit& Unit, const AEIUnit& Target, const AEIMapActor* Map, const UEIHostilitySubsystem* Net);
FString ReadyHeal(const AEIUnit& Unit, const ei::Database* Db);
// tutorial_context.gd sample() on every seat (ONE-tutorial-sample). The player's own living units are its rows
// (game.my_units(): heroes, companions and hired mercenaries alike carry the hero record); Fights calls Opponent for
// each unit fighting one of them, or that one of them fights, as the sides see it (world.is_enemy). The host samples
// its own rows and sends each guest the rows of the units that guest controls.
ei::tutorial::HeroSample HeroRow(const AEIUnit& Unit, const ei::Database* Db, bool bFirstSelected);
void Fights(UWorld& World, const TSet<const AEIUnit*>& Mine, const AEIMapActor* Map, const UEIHostilitySubsystem* Net,
	TFunctionRef<void(const AEIUnit& Opponent)> Opponent);
// CL-370: one sample on every seat. The authority decides a player's facts (AuthorityFacts: a row for each unit in
// Mine with the attacks it began and a healing spell it could cast now, and the enemies fighting them; the host's HUD
// for its own rows, PublishGuest for each guest's); FillSample builds tutorial_context.gd's sample from them on either
// seat, which only resolves an id to the body it shows (BodyOf: the host's unit, a guest's view of it; no body is a
// unit gone from this seat's world). HeroAt is the place in metres with Y flipped, the health, gait and mode.
struct FBody
{
	bool bKnown = false, bAlive = false;
	FVector FeetCm = FVector::ZeroVector;
	float HP = 0.0f, MaxHP = 0.0f;
	int32 Gait = 0;
	bool bAggressive = true;
};
FBody BodyOf(const AEIUnit* Unit);
FBody BodyOf(const ei::unitview::Record* View);
ei::tutorial::HeroSample HeroAt(int64 Uid, const FBody& Body);
void AuthorityFacts(UWorld& World, const TSet<const AEIUnit*>& Mine, const AEIMapActor* Map, const UEIHostilitySubsystem* Net,
	const ei::Database* Db, TFunctionRef<int64(const AEIUnit&)> IdOf, TArray<FEICoopTutorialRow>& Rows, TArray<int64>& Opponents);
void FillSample(ei::tutorial::Sample& S, const TArray<FEICoopTutorialRow>& Rows, const TArray<int64>& Opponents,
	const std::vector<int64_t>& Tracked, int64 FirstSelected, TFunctionRef<FBody(int64)> Body);
// The interface font's width of a line and Label.AUTOWRAP_WORD_SMART's lines (pixels).
float TextWidth(const FString& S, int32 Px);
TArray<FString> WrapText(const FString& S, float Width, int32 Px);
// The HUD's book (TutorialPanel._book, icons/wiki/book.svg: an open book's
// two strokes, 8a6935, 2.5 of 60) in a square of window pixels.
void PaintBook(FSlateWindowElementList& Out, const FGeometry& G, int32 Layer, const FBox2f& Square, bool bHover, bool bPlate = true);

// TutorialPanel._layout: in window pixels, the card's left edge and bottom,
// its width in HUD units and their scale.
struct FLayout
{
	float X = 0.0f, Bottom = 0.0f, Width = 320.0f, K = 1.0f;
};
// The laid-out card (window pixels): its boxes and lines, for the paint and the clicks.
struct FCard
{
	bool bShown = false;
	FBox2f Card = FBox2f(ForceInit), Help = FBox2f(ForceInit), Close = FBox2f(ForceInit);
	// The expanded card's Guide button (TutorialPanel._guide).
	FBox2f Guide = FBox2f(ForceInit);
	FString GuideLabel;
	float Alpha = 1.0f, LineH = 0.0f;
	int32 Px = 16, ButtonPx = 14;
	FString HelpLabel;
	TArray<FString> Head, Body, Tips;
};
// TutorialGuide.prompt's device for the seat that shows the card or guide (its first player controller): the input in
// use, the pad's labels, the direct-movement keys, and HealSpell's title (the context's usable healing spell).
ei::tutorial::Device DeviceFor(const UObject* Context, const FString& HealSpell = FString());
// A line in the player's language, its values in its %s (a key value translated too).
FString Say(const std::string& Key, const std::vector<std::pair<std::string, bool>>& Args);
// The help button's label: Help on the game wheel with the pad, else the help key (help_binding).
FString HelpLabel(const ei::tutorial::Device& D);
FCard Lay(const ei::tutorial::Hints& H, const FLayout& L, const ei::tutorial::Device& D = ei::tutorial::Device());
// Its plate, frame, buttons and text (Interface800's font) over the widget's geometry.
int32 Paint(FSlateWindowElementList& Out, const FGeometry& G, int32 Layer, const FCard& C);
}

// A screen's own hint (TutorialPanel in CampView / ZoneObjectives): show_screen
// on a first visit (the topic once), the tutorial key forcing it expanded, real
// time while the screen shows; the card painted by its owner.
struct FEIScreenHint
{
	ei::tutorial::Hints Hints;
	std::string ScreenId;
	double Last = 0.0;
	int32 Cues = 0;
	mutable EITutorial::FCard Card;
	// TutorialPanel.show_screen.
	void Show(const UObject* Context, const FString& Id, bool bForced);
	// _process: the card's time, its cue sound when one appears.
	void Update(const UObject* Context, bool bUsable);
	// The card's "?", "x" and the expanded card's Guide (window pixels): true when one was pressed. Guide opens the
	// card's topic in the guide of Context's HUD (TutorialPanel.open_guide; AUD-ace5f5e: it fell through to the screen).
	bool Click(const UObject* Context, const FVector2f& P);
	void Close();
};
