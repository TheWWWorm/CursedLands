#pragma once
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "Fonts/SlateFontInfo.h"
#include "EIWikiReference.h"
#include "EIFormats_wikisavedspells.h"

class SEditableTextBox;
class UWorld;
class SVerticalBox;
class SUniformGridPanel;
template<class OptionType> class SComboBox;
struct FWikiConstructorIcon;
DECLARE_DELEGATE_OneParam(FWikiConstructorApplied,const FString&);

// Separate read-only reference editor; all mutations belong to its draft.
class SEIWikiConstructor : public SCompoundWidget
{
public:
 SLATE_BEGIN_ARGS(SEIWikiConstructor){}
  SLATE_EVENT(FSimpleDelegate,OnCancel)
  SLATE_EVENT(FSimpleDelegate,OnCopyLink)  // the draft's link, with craft=1 (PAR-56b7772)
  SLATE_EVENT(FWikiConstructorApplied,OnApplied)
  SLATE_EVENT(FWikiConstructorApplied,OnPlan)
  SLATE_EVENT(FWikiConstructorApplied,OnSave)
  SLATE_ATTRIBUTE(FText,PlanLabel)
  SLATE_EVENT(FWikiConstructorApplied,OnContextChanged)
 SLATE_END_ARGS()
 void Construct(const FArguments&);
 bool Setup(UWorld*,const ei::wiki::Catalog&,const FString& Key,const FString& Variant);
 void ReleaseControls();
 bool IsUp()const{return bUp;}
 bool EditingQuery()const;
 void FocusQuery();
 void NotifyLocalized(FString Text){Status=std::move(Text);}
 const ei::wiki::constructor::Draft& DraftState()const{return Draft;}
 const ei::wiki::constructor::Inspection& Values()const{return Snapshot;}
 TArray<FString> VisibleValues;
 int32 Edits=0,Refusals=0;
 int32 ChoiceIndex(const FName& Control,const FString& Id)const;
 virtual bool SupportsKeyboardFocus()const override{return true;}
 virtual FVector2D ComputeDesiredSize(float)const override{return FVector2D::ZeroVector;}
 virtual FReply OnMouseButtonDown(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
 virtual FReply OnMouseWheel(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
 virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent&)override;
private:
#if WITH_DEV_AUTOMATION_TESTS
 friend class FEIWikiConstructorSavedSpellsTest;
 friend class FEIWikiConstructorCopyLinkTest;
#endif
 struct FChoice{FString Id,Title;bool Enabled=true;};
 TWeakObjectPtr<UWorld> World;
 EIWikiReference::FContext Reference;
 ei::wiki::Catalog Pages;
 ei::wiki::constructor::Draft Draft;
 ei::wiki::constructor::Inspection Snapshot,Original;
 FSimpleDelegate Cancelled,LinkCopied;
 FWikiConstructorApplied Applied,Planned,ContextChanged,Saved;
 TAttribute<FText> PlanLabel;
 TArray<TSharedPtr<FChoice>> MaterialChoices,SpellChoices,RuneChoices,RuneOptions;
 std::vector<ei::wiki::constructor::Choice> SavedSpells;  // the campaign's saved recipes, read once per opening (AUD-7999664)
 TSharedPtr<SComboBox<TSharedPtr<FChoice>>> MaterialBox,SpellBox,RuneBox;
 TSharedPtr<SEditableTextBox> SpellQuery;
 TSharedPtr<SVerticalBox> Comparison;
 TSharedPtr<SUniformGridPanel> Installed;
 TMap<FString,TSharedPtr<FWikiConstructorIcon>> Icons;
 bool bUp=false,bRefreshing=false;
 FString Query,CachedTitle,Status;
 void BuildControls();
 void FillSpells();
 void Refresh();
 void Edit(ei::wiki::constructor::Result);
 float ScaleNow()const;
 FSlateFontInfo Font(int32 Px=20)const;
 FString Title()const;
 TSharedRef<SWidget> ChoiceWidget(TSharedPtr<FChoice>);
 TSharedRef<SWidget> RuneIcon(const FString& Specification);
 void AddComparison(const char* Label,const FString& Base,const FString& Current);
};
