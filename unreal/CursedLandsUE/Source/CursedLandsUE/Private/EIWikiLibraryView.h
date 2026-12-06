#pragma once
#include "CoreMinimal.h"
#include "Widgets/SCompoundWidget.h"
#include "EIFormats_wikilibrary.h"
class SEditableTextBox;
class SVerticalBox;
template<typename OptionType>class SComboBox;
DECLARE_DELEGATE_OneParam(FWikiCreationAction,ei::wiki::library::Record);
class SEIWikiLibraryView:public SCompoundWidget {
public:
 SLATE_BEGIN_ARGS(SEIWikiLibraryView){} SLATE_EVENT(FSimpleDelegate,OnClosed) SLATE_EVENT(FWikiCreationAction,OnOpen) SLATE_EVENT(FWikiCreationAction,OnAdd) SLATE_EVENT(FWikiCreationAction,OnSaved) SLATE_END_ARGS()
 void Construct(const FArguments&);
 void Open();
 // Opens the list over these records instead of the profile file's (layout tests).
 void ShowRecords(ei::wiki::library::State Records);
 void SaveCreation(ei::wiki::plan::Plan Plan,FString Type,FString DefaultName);
 void Close();
 void ReleaseControls();
 void Escape();
 void FocusInput();
 bool IsUp()const;
 bool EditingText()const;
 void Refuse(const FString& Key);
 const ei::wiki::library::State& Records()const{return State;}
 int32 DiskReads()const{return Reads;}
 virtual FReply OnPreviewKeyDown(const FGeometry&,const FKeyEvent&)override;
 virtual FReply OnMouseButtonDown(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
 virtual FReply OnMouseWheel(const FGeometry&,const FPointerEvent&)override{return FReply::Handled();}
 virtual bool SupportsKeyboardFocus()const override{return true;}
private:
 enum class Mode {Closed,List,Save,Confirm};Mode Current=Mode::Closed;
 FSimpleDelegate Closed;FWikiCreationAction OpenAction,AddAction,Saved;
 ei::wiki::library::State State;ei::wiki::plan::Plan Snapshot;
 FString Query,Name,Type,Status,ConfirmId;int32 TypeFilter=0,Reads=0;bool UpdatingName=false;
 TSharedPtr<SWidget> ConfirmationAction;
 TSharedPtr<SEditableTextBox> NameInput,QueryInput;TSharedPtr<SVerticalBox> Rows;
 TArray<TSharedPtr<FString>> Types;TSharedPtr<SComboBox<TSharedPtr<FString>>> TypeBox;
 FSlateFontInfo Font(int32 Px=18)const;
 float ScaleNow()const;
 TSharedRef<SWidget> Label(const FString&,int32 Px=18,bool Wrap=true)const;
 TSharedRef<SWidget> Button(const FString& Key,const FString& Tag,FSimpleDelegate Action)const;
 void Load();void Build();void FillRows();void Submit();void RemoveConfirmed();
};
