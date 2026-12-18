#pragma once
#include "EIFormats_wikilibrary.h"
#include "EITipPaint.h"
#include "Styling/SlateTypes.h"
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Fonts/SlateFontInfo.h"
#include "EIWikiReference.h"
#include "EIFormats_wikiplan.h"
#include "EIFormats_wikisearch.h"

class UWorld;
class SEditableTextBox;
class SVerticalBox;
template<class OptionType>class SComboBox;
DECLARE_DELEGATE_OneParam(FWikiPlanArticle,const FString&);
DECLARE_DELEGATE_ThreeParams(FWikiPlanCraft,const FString&,const FString&,const FString&);
// A build link of another campaign (wiki_panel.gd _import_plan, AUD-ad6c51e): the campaign and the link's text.
DECLARE_DELEGATE_TwoParams(FWikiPlanCampaign,const FString&,const FString&);

class SEIWikiPlanner : public SCompoundWidget {
public:
 SLATE_BEGIN_ARGS(SEIWikiPlanner){}
  SLATE_EVENT(FSimpleDelegate,OnBack)
  SLATE_EVENT(FWikiPlanArticle,OnArticle)
  SLATE_EVENT(FWikiPlanCraft,OnCraft)
  SLATE_EVENT(FSimpleDelegate,OnSave)
  SLATE_EVENT(FSimpleDelegate,OnLibrary)
  SLATE_EVENT(FWikiPlanCampaign,OnOtherCampaign)
 SLATE_END_ARGS()
 void Construct(const FArguments&);
 bool Setup(UWorld*,const ei::wiki::Catalog&,ei::wiki::plan::Plan&);
 void ReleaseControls();
 bool IsUp()const{return bUp;}
 bool EditingText()const;
 void FocusQuery();
 void Notify(const char* Key);
 void NotifyLocalized(FString Text){Status=std::move(Text);}
 // A refused link (the wiki could not open its campaign): the plan stays, the status says why.
 void RefuseLocalized(FString Text){++Refusals;Status=std::move(Text);}
 // Imports a build link's text into this campaign's plan, or hands another campaign's link to the wiki.
 void ImportText(const FString& Text);
 const ei::wiki::plan::Plan* CurrentPlan()const{return Model;}
 const ei::wiki::plan::Totals& Values()const{return Snapshot;}
 const TArray<FString>& DisplayRows()const{return VisibleValues;}
 int32 ChoiceIndex(const FName&,const FString&)const;
 int32 Imports=0,Refusals=0,Exports=0,Adds=0,Removes=0;
 virtual bool SupportsKeyboardFocus()const override{return true;}
 virtual FVector2D ComputeDesiredSize(float)const override{return FVector2D::ZeroVector;}
 virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent&)override;
 virtual FReply OnMouseButtonDown(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
 virtual FReply OnMouseWheel(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
 virtual int32 OnPaint(const FPaintArgs&,const FGeometry&,const FSlateRect&,FSlateWindowElementList&,int32,const FWidgetStyle&,bool)const override;
 // What the smoke presses to reach a control: the picker opens from a slot, the link from Import build.
 bool PickerOpen()const{return bPickerOpen;}
 bool LinkOpen()const{return bLinkOpen;}
 FString FreeSlotTag(const FString& Kind)const;
 void RevealControl(const TSharedPtr<SWidget>& Widget);
 void ChooseSlot(const FString& Slot);
 void PaintArt(const FGeometry&,FSlateWindowElementList&,int32)const;
private:
 friend class FEIWikiPlannerSavedRecipeTest;
 friend class FEIWikiLibraryReadCacheTest;
 friend class FEIWikiPlannerSearchIndexTest;
 friend class FEIWikiPlannerCopyLinkTest;  // CursedLands.Wiki.Planner.OversizedBuildHasNoLink (AUD-6bd9588)
 // AUD-933d55b: CatalogChoices' titles and base names prepared once, in their order; each key typed ranks them all
 // (ei::wiki::search::Index::ranks) instead of a one-row index per row (search::score).
 ei::wiki::search::Index CatalogIndex;
 // AUD-933d55b: the saved creations the open picker lists. Each key typed filters them again; the file is read again
 // only when the picker opens or the file changed (its size or time stamp).
 ei::wiki::library::State PickerLibrary;
 int64 PickerLibrarySize=-2;
 FDateTime PickerLibraryStamp;
 bool bPickerLibrary=false;
 const ei::wiki::library::State& PickerRecipes();
 // Saved: a saved recipe's entry as the picker listed it (wiki_planner.gd _picker_record, AUD-e573608).
 struct FChoice{FString Id,Title,Type,SearchAlias;TSharedPtr<const ei::wiki::plan::Entry> Saved;};
 using Choice=TSharedPtr<FChoice>;
 struct FRow {TArray<Choice> Options;TSharedPtr<SComboBox<Choice>> Box;};
 TWeakObjectPtr<UWorld> World;
 EIWikiReference::FContext Reference;
 ei::wiki::Catalog Pages;
 ei::wiki::plan::Plan* Model=nullptr;
 ei::wiki::plan::Totals Snapshot;
 FSimpleDelegate Back,Saved,Library;
 FWikiPlanCampaign OtherCampaign;
 FWikiPlanArticle Article;
 FWikiPlanCraft Craft;
 TArray<Choice> SlotChoices,ItemChoices,VersionChoices,CatalogChoices;
 TArray<TSharedPtr<FRow>> RowControls;
 TSharedPtr<SComboBox<Choice>> ItemBox,VersionBox;
 TSharedPtr<class SScrollBox> Scroll;
 bool bPickerOpen=false,bLinkOpen=false;
 mutable FString HoverTip;
 mutable FBox2f LastCanvas=FBox2f(ForceInit);
 mutable EITip::FState Tip;
 mutable float DollFill=2.2f,LastGeomW=1920,LastGeomH=1080;
 mutable TMap<int32,FSlateBrush> SlotBrushes;
 mutable FSlateBrush DollBrush;
 FSpinBoxStyle SpinStyle;
 bool bSpinStyled=false;
 float WindowH()const;
 float KNow()const;
 float Unit()const;
 FVector2f CanvasAt()const;
 float Px(float Value)const;
 int32 FontPx(float Value)const;
 FString EntryOfSlot(const std::string& Slot,bool& bSpell)const;
 void ClosePicker();
 void AddSlotButton(class SConstraintCanvas& Canvas,const char* Slot);
 void AddNumber(class SConstraintCanvas& Canvas,float X,float& Y,const FString& Name,const FString& WidgetTag,int* Value,int Minimum,int Maximum);
 TSharedPtr<SEditableTextBox> Query;
 TSharedPtr<SEditableTextBox> Link;
 TSharedPtr<SVerticalBox> Rows;
 FString Filter,PickerKey,PickerSlot=TEXT("auto"),Status;
 TArray<FString> VisibleValues;
 bool bUp=false,bRefreshing=false;
 float ScaleNow()const;
 FSlateFontInfo Font(int32 Px=20)const;
 TSharedRef<SWidget> Label(const FString&,int32 Px=20,bool Wrap=true)const;
 TSharedRef<SWidget> ChoiceWidget(Choice)const;
 void Build();
 void FillItems();
 void FillVersions();
 void Refresh(bool RebuildRows=false);
 void BuildRows();
 void ClearRows();
 void AddPicked();
 void Import();
 void CopyLink();
 void CopyLink(TFunctionRef<void(const FString&)> Write);
 FString Summary()const;
 FString SlotTitle(const std::string&)const;
 FString SkillTitle(size_t)const;
};
