#pragma once
#include "CoreMinimal.h"
#include "EIPauseClaim.h"
#include "Widgets/SCompoundWidget.h"
#include "EIPadPanel.h"
#include "EIFormats_wiki.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikiplan.h"
#include "EIFormats_wikilibrary.h"
#include "EIFormats_wikipreview.h"
#include "EIFormats_wikipage.h"
#include "EIWikiReference.h"
#include "EITipPaint.h"
#include "UObject/StrongObjectPtr.h"
#include "EIWikiScene.h"

class SEditableTextBox;
class UEIGameDataSubsystem;
class SEIWikiConstructor;
class SEIWikiPlanner;
class SEIWikiLibraryView;
template<typename OptionType> class SComboBox;

// Local encyclopedia. Original prose is read from the selected installation.
class SEIWiki : public SCompoundWidget, public IEIPadPanel
{
 friend class FEIWikiPadPanelTest;
 friend class FEIWikiSearchSubtitlesTest;
 friend class FEIWikiAddToPlanStaysTest;
 friend class FEIWikiMapMarkFollowsTheVisitTest;
 friend class FEIWikiConstructorCopyLinkTest;
 friend class FEIWikiReloadAppearanceTest;
 friend class FEIWikiHomeScrollTest;
 friend class FEIWikiViewLocationTest;
 friend class FEIWikiOtherCampaignViewsTest;
 friend class FEIWikiCampaignTabTest;  // CursedLands.Wiki.Campaign.UninstalledTabAnswers (PAR-bc72622)
public:
 SLATE_BEGIN_ARGS(SEIWiki) {} SLATE_END_ARGS()
 void Construct(const FArguments&);
 // Called by the world/viewport owner while this widget still has a shared
 // instance. Slate focus/layout methods are invalid in its final destructor.
 void ReleaseControls();
 void Setup(UWorld* W) { World = W; }
 void Open(const FString& Key = FString());
 void Close();
 bool IsUp() const { return bUp; }
 // PAR-46fa775: wiki_panel.gd is a pad panel (add_to_group("pad_panel")): B / menu close (Escape), the shoulder
 // actions step the history, mod / system scroll the article; the D-pad snaps to the search box, every shown button
 // and result row (pad_targets). Opened over the Esc signpost it covers it while up.
 virtual bool PadActive() const override { return bUp; }
 virtual void PadTargets(TArray<FBox2D>& Out) const override;
 virtual bool PadPress(const FString& Action, bool bDown) override;
 // WikiPreview: the figure on the page turns by hand and comes nearer; the buttons do the same.
 bool PreviewTurns() const;
 // CL-536: a figure, texture or item name read from the campaign the wiki browses (wiki/ while it is another).
 FString PreviewAsset(const FString& Name) const;
 // The catalog's first page whose key starts with Prefix (smokes pick a page of the browsed campaign).
 FString FirstPage(const FString& Prefix) const { for(const auto& P:Pages)if(FString Key=UTF8_TO_TCHAR(P.first.c_str());Key.StartsWith(Prefix))return Key; return FString(); }
 void TurnPreview(float Radians);
 void ZoomPreview(float Factor);
 void ResetPreview();
 float PreviewTurn = 0, PreviewZoom = 1;
 FBox2f PreviewRoomNow() const { return Layout(LastSize).PreviewRoom; }
 const ei::wiki::preview::Descriptor& PreviewNow() const { return Preview; }
 void Navigate(const FString& Key, bool bRemember = true, const FString& Variant = FString());
 // CL-653: the location scene of the page's "View location" (WikiPreview.load_scene). False: none, or it did not load.
 bool OpenScene();
 void OpenContext(const FString& Specification);
 void Home();
 // WikiPanel._select_campaign: another installed campaign's pages, the game untouched; false when absent.
 bool SelectCampaign(const FString& Campaign);
 // The planner's build link of another campaign (AUD-ad6c51e).
 void ImportOtherCampaign(const FString& Campaign,const FString& Text);
 int32 PlanCampaignSwitches=0;
 SEIWikiPlanner* PlannerNow()const{return Planner.Get();}
 void Reload();
 // The drivers' and tests' routes to what a real press does on the page.
 void SetMapKind(int32 Kind, bool bOn);
 void SetMapQuery(const FString& Text);
 void ZoomMapBy(float Factor) { ZoomPreview(Factor); }
 void SetArticleScroll(float Value);
 void SetGuideShown(bool bShown);
 void ChooseVersion(const FString& Id);
 void CopyPageLink() { CopyLink(); }
 void PressPinAt(int32 Group);
 int32 PinGroupCount() const;
 FVector2f PinGroupCenter(int32 Group) const;
 int32 PopupRowCount() const { return PopupRows.Num(); }
 FVector2f PopupRowCenter(int32 Row) const;
 FVector2f ActionCenter(const FString& Id) const;
 FVector2f LinkCenter(const FString& Contains) const;
 FVector2f MapCheckCenter(int32 Kind) const;
 FBox2f MapPlaceNow() const { return MapPlace(Layout(LastSize)); }
 FVector2f MapPanNow() const { return MapPan; }
 const ei::wiki::page::Page& PageShown() const { return PageNow; }
 int32 CatalogPages() const { return int32(PageModel.ordered().size()); }
 FString CreationStatusNow() const { return CreationStatus; }
 bool MapKindOn(int32 Kind) const { return MapKinds[Kind]; }
 FString MapQueryNow() const { return MapQuery; }
 FString MapHighlightNow() const { return MapHighlight; }
 float ArticleScrollMax() const;
 void Filter(const FString& Text);
 void CategoryAt(int32 Index);
 void SubcategoryAt(int32 Index);
 void HistoryStep(int32 Delta);
 bool CanBack() const { return Visits.back(); }
 bool CanForward() const { return Visits.forward(); }
 float ScrollPosition() const { return ArticleScroll; }
 FString SelectedVariant() const { return Variant; }
 FString SubcategoryId() const;
 bool EditingQuery() const;
 bool CanWorkbench() const;
 void OpenWorkbench();
 void CloseWorkbench();
 void Escape();
 bool CanAddPlan()const;
 void OpenPlanner();
 void ClosePlanner();
 void OpenLibrary();
 void SaveCurrentCreation();
 std::optional<ei::wiki::library::Record> CreationSnapshot()const;
 void AddCurrentToPlan();
 void AddPlanSpecification(const FString&);
 FText PlanActionText()const;
 FString ResultsCaption() const;
 void ClickAt(const FVector2f& P);
 TArray<FString> Results, ArticleLines;
 FString Current, Query;
 int32 Opens = 0, Selections = 0;
 // AUD-d31534e: the catalogue builds (LoadPages' whole work); an open with nothing it reads changed reuses the last.
 int32 CatalogBuilds = 0;
 virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }
 virtual int32 OnPaint(const FPaintArgs&, const FGeometry&, const FSlateRect&, FSlateWindowElementList&, int32, const FWidgetStyle&, bool) const override;
 virtual FReply OnMouseButtonDown(const FGeometry&, const FPointerEvent&) override;
 virtual FReply OnMouseWheel(const FGeometry&, const FPointerEvent&) override;
 virtual FReply OnMouseMove(const FGeometry&, const FPointerEvent&) override;
 virtual FReply OnMouseButtonUp(const FGeometry&, const FPointerEvent&) override;
 virtual void OnMouseCaptureLost(const FCaptureLostEvent&) override;
 virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent&) override;
 virtual FReply OnPreviewKeyDown(const FGeometry&, const FKeyEvent&) override;
 virtual FCursorReply OnCursorQuery(const FGeometry&, const FPointerEvent&) const override;
 virtual bool SupportsKeyboardFocus() const override { return true; }
private:
 // A button of the page's row (WikiPanel._actions), the map's filter buttons.
 struct FWikiAction { FString Id, Label; FBox2f Box = FBox2f(ForceInit); bool bOn = false; };
 // WikiPanel at UiScale.reading: K is that scale, U the home page's pixels at 1080 lines.
 struct FWikiFrame { FBox2f CampaignTab[2]; FBox2f Preview, PreviewRoom, PreviewControl[5]; float K, U, Row, RowHeight; int32 Px, HeadPx, SectionPx, ButtonPx, TitlePx; FBox2f Panel, Paper, Category, Status, List, Article, Search, Back, Forward, Home, Reload, Subtype, Close, WorkbenchOpen, WorkbenchSurface, AddPlanOpen, PlannerOpen,LibraryOpen,SaveCreationOpen;
  TArray<FWikiAction> Actions, MapChecks; TArray<FString> TitleLines; float TitleY = 0, SubtitleY = 0, ButtonH = 0; FBox2f ActionStatus = FBox2f(ForceInit), VersionTitle = FBox2f(ForceInit), Version = FBox2f(ForceInit), ModelTitle = FBox2f(ForceInit), MapSearch = FBox2f(ForceInit), ViewLocation = FBox2f(ForceInit), UnavailableNote = FBox2f(ForceInit), RepresentativeNote = FBox2f(ForceInit); };
 // One visual line of an article (WikiHtml.to_bbcode in a RichTextLabel): its pieces of one font, a link's
 // part underlined; each table cell's lines are lines of their own over the row's band.
 struct FWikiPiece { FString Text, Link; float X = 0, W = 0; uint8 Style = 0; };
 struct FWikiGlyph { TCHAR C = 0; float X = 0; uint8 Style = 0; };
 struct FWikiFlowLine { float Y = 0, H = 0; TArray<FWikiPiece> Pieces; TArray<FWikiGlyph> Glyphs; bool bGlyphs = false; };
 struct FWikiBand { float X = 0, Y = 0, W = 0, H = 0; bool bOdd = false; };
 // wiki_home.gd's buttons in the reading surface.
 struct FHomeButton { FBox2f Box; FString Target, Label, Note; bool bRoute = false, bQuest = false, bRow = false; };
 TArray<FHomeButton> HomeButtons(const FWikiFrame& F) const;
 float HomeScrollMax(const FWikiFrame& F) const;  // how far the home page scrolls (PAR-59d7bc6)
 void PaintHomeViews(const FWikiFrame& F, const FGeometry& G, FSlateWindowElementList& Out, int32 Layer) const;
 ei::wiki::preview::Descriptor HomeViews[3];
 mutable TStrongObjectPtr<UTexture2D> HomeImage;
 mutable FSlateBrush HomeImageBrush, HomeItemBrush[2];
 mutable FString HomeImageFor;
 mutable EITip::FState RowTip;
 TMap<FString, FString> Subtitles;
 // The page's preview (ui/wiki_preview.gd), in F.Preview: a map's picture or a figure.
 ei::wiki::cut::Data CutData;
 FString CutFor;
 // What the built catalogue was made from (CatalogIdentity); Reload and a campaign switch build it again.
 FString CatalogFor;
 FString CatalogIdentity(UEIGameDataSubsystem& Data) const;
 ei::wiki::preview::Descriptor Preview;
 mutable TStrongObjectPtr<UTexture2D> PreviewImage;
 mutable FSlateBrush PreviewBrush;
 mutable FString PreviewImageFor;
 int32 PreviewsShown = 0;
 bool bPreviewDrag = false;
 TArray<TPair<FString,FString>> PreviewAllod;   // WikiScenePreview: an island's figures and their pictures
 mutable int32 PreviewFitFrames = 3;
 mutable FVector2f PreviewFitPoints = FVector2f::ZeroVector;
 void PaintPreview(const FWikiFrame& F, const FGeometry& G, FSlateWindowElementList& Out, int32 Layer) const;
 void ReleasePreview() const;
 FWikiFrame Layout(const FVector2f&) const;
 void Rebuild();
 void LoadPages();
 void FocusQuery();
 void BuildLines(const FWikiFrame&) const;
 FString Title(const FString& Key) const;
 TWeakObjectPtr<UWorld> World;
 TWeakPtr<SWidget> PreviousFocus;
 ei::wiki::Catalog Pages;
 ei::wiki::search::Index SearchIndex;
 ei::wiki::browse::Aliases SearchAliases;
 ei::wiki::browse::History Visits;
 TArray<FString> Categories;
 TArray<TSharedPtr<FString>> SubtypeChoices, CategoryChoices;
 TSharedPtr<SEditableTextBox> QueryBox;
 TSharedPtr<SEIWikiConstructor> Workbench;
 TSharedPtr<SEIWikiPlanner> Planner;
 TSharedPtr<SEIWikiLibraryView> Library;
 TWeakPtr<SWidget> LibraryPreviousFocus;
 FString CreationStatus;
 void LibraryClosed();
 void LoadCreation(ei::wiki::library::Record,bool Add);
 void CreationSaved();
 bool LibraryUp()const;
 std::map<std::string,ei::wiki::plan::Plan> Plans;
 TSet<FString> ConstructablePages;
 TSharedPtr<SComboBox<TSharedPtr<FString>>> SubtypeBox, CategoryBox;
 int32 Category = 0, Subtype = 0;
 bool bUp = false;
 TWeakPtr<class SEIEscMenu> CoveredEsc;  // the seat's Esc signpost this wiki covers while up
 FEIPauseClaim Pause;  // AUD-0153238: only a pause this panel took is released
 FString Variant,PlanCraftSlot,PlanCraftKey;
 TMap<FString,FString> SelectedVariants;
 float ListScroll = 0, ArticleScroll = 0;
 mutable FVector2f LastSize;
 mutable TArray<FWikiFlowLine> Lines;
 mutable TArray<FWikiBand> Bands;
 mutable float FlowHeight = 0;
 mutable bool bFlowScrolls = false;
 mutable FString LinesFor;
 mutable float LinesWidth = 0;
 mutable int32 LinesPx = 0;
 // WikiCatalog: every page's words, the catalog's own order; the view's source lives as long as it does.
 ei::wiki::page::Model PageModel;
 EIWikiReference::FContext PageReference;
 ei::wiki::page::Page PageNow;
 std::vector<ei::wiki::page::Block> PageBlocks;
 bool bGuideShown = true;
 bool ModelLinkAt(const FWikiFrame& F, const FVector2f& P, FString* Link) const;
 void RefreshPage();
 void DoAction(const FString& Id);
 void CopyLink();
 void FollowLink(const FString& Url);
 void LayoutFlow(const std::vector<ei::wiki::page::Block>& Blocks, float Width, const FWikiFrame& F) const;
 FString PageT(const char* English) const;
 FString BlockText(const std::vector<ei::wiki::page::Run>& Runs) const;
 // WikiPreview's map pane: the picture panned and zoomed, its markers in groups, their list.
 struct FWikiPinGroup { FVector2f Center = FVector2f::ZeroVector; int32 Count = 1; bool bExit = false, bHighlight = false; float Angle = 0; FLinearColor Tint; FString Names; std::vector<ei::wiki::page::Pin> Pins; };
 TArray<FWikiPinGroup> PinGroups(const FWikiFrame& F) const;
 FBox2f MapPlace(const FWikiFrame& F) const;
 void PaintPins(const FWikiFrame& F, const FGeometry& G, FSlateWindowElementList& Out, int32 Layer) const;
 void OpenPinPopup(const std::vector<ei::wiki::page::Pin>& Pins);
 FBox2f PopupBox(const FWikiFrame& F) const;
 struct FPopupRow { FString Key, Label; };
 TArray<FPopupRow> PopupRows;
 FVector2f PopupPoint = FVector2f::ZeroVector;
 float PopupScroll = 0;
 FVector2f MapPan = FVector2f::ZeroVector;
 bool MapKinds[3] = {true, true, false};  // exit, quest, inhabitant
 FString MapQuery, MapHighlight;
 TMap<FString, FString> MapQueryFor;
 FString LastCopiedLink;  // the address CopyLink last put on the clipboard
 // GameHUD.open_wiki: the Esc menu's frozen, dim frame behind the panel, over the field and its HUD.
 TSharedPtr<struct FEIFrozenFrame> FieldFrame;
 mutable FSlateBrush FieldBrush;
 bool bPageRemembers = false;   // the page was opened anew, not by Back or Forward
public:
 // The live smoke's targets, from the same layout the pointer is tested against.
 FBox2f ArticleRoomNow() const;
 FVector2f MapSearchCenterNow() const;
 FString ResultTitle(const FString& Key) const;
private:
 int32 PendingPin = INDEX_NONE;
 bool bMapPressMoved = false;
 bool bBarDrag = false;
 mutable bool bPreviewFailed = false;
 // CL-653 (WikiPreview.load_scene): the location scene "View location" loaded; released with the preview.
 mutable TUniquePtr<FEIWikiScene> Scene;
 mutable TSharedPtr<FString> VersionShown;
 TArray<TSharedPtr<FString>> VersionChoices;
 TArray<FString> VersionIds;
 TSharedPtr<SEditableTextBox> MapSearchBox;
 TSharedPtr<SComboBox<TSharedPtr<FString>>> VersionBox;
 mutable FVector2f LastPointer = FVector2f(-1, -1);
 FString TipUnder(const FWikiFrame& F, const FVector2f& P) const;
};

namespace EIWiki
{
void Tick(UWorld* World);
void SmokeStart(UWorld* World);
void Open(UWorld* World, const FString& Key = FString());
bool Up(UWorld* World);
SEIWiki* Panel(UWorld* World);
// GameHUD._unhandled_key_input's "preserve an existing direct-control binding on the same physical key": in a direct
// view the wiki key gives way to a key the current direct layout binds (EIKeymap.direct_event) or a camera key.
// AUD-b379c93: a fixed list of default keys was checked instead, so a rebound direct action lost its key to the wiki.
bool DirectViewKeepsKey(const FKey& Key);
}
