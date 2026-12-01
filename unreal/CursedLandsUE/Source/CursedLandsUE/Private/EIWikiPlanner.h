#pragma once
#include "EITipPaint.h"
#include "Styling/SlateTypes.h"
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Fonts/SlateFontInfo.h"
#include "EIWikiReference.h"
#include "EIFormats_wikiplan.h"

class UWorld;
class SEditableTextBox;
class SVerticalBox;
template<class OptionType>class SComboBox;
DECLARE_DELEGATE_OneParam(FWikiPlanArticle,const FString&);
DECLARE_DELEGATE_ThreeParams(FWikiPlanCraft,const FString&,const FString&,const FString&);

class SEIWikiPlanner : public SCompoundWidget {
public:
 SLATE_BEGIN_ARGS(SEIWikiPlanner){}
  SLATE_EVENT(FSimpleDelegate,OnBack)
  SLATE_EVENT(FWikiPlanArticle,OnArticle)
  SLATE_EVENT(FWikiPlanCraft,OnCraft)
  SLATE_EVENT(FSimpleDelegate,OnSave)
  SLATE_EVENT(FSimpleDelegate,OnLibrary)
 SLATE_END_ARGS()
 void Construct(const FArguments&);
 bool Setup(UWorld*,const ei::wiki::Catalog&,ei::wiki::plan::Plan&);
 void ReleaseControls();
 bool IsUp()const{return bUp;}
 bool EditingText()const;
 void FocusQuery();
 void Notify(const char* Key);
 void NotifyLocalized(FString Text){Status=std::move(Text);}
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
 struct FChoice{FString Id,Title,Type,SearchAlias;};
 using Choice=TSharedPtr<FChoice>;
 struct FRow {TArray<Choice> Options;TSharedPtr<SComboBox<Choice>> Box;};
 TWeakObjectPtr<UWorld> World;
 EIWikiReference::FContext Reference;
 ei::wiki::Catalog Pages;
 ei::wiki::plan::Plan* Model=nullptr;
 ei::wiki::plan::Totals Snapshot;
 FSimpleDelegate Back,Saved,Library;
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
 FString Summary()const;
 FString SlotTitle(const std::string&)const;
 FString SkillTitle(size_t)const;
};
