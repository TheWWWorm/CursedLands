#pragma once
#include "CoreMinimal.h"
#include "EIRulesProfiles.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/Input/SComboBox.h"
class SEditableTextBox;class STextBlock;
class SEIRulesProfilesPanel:public SCompoundWidget {
public:
 // LockReason: in a running game (mod_panel.gd _rules_page, ModStore.editable) why a rule
 // cannot change now; "" when it can. Locked rules show the reason and keep their value.
 SLATE_BEGIN_ARGS(SEIRulesProfilesPanel){}SLATE_ARGUMENT(TFunction<FString(const std::string&)>,LockReason)SLATE_END_ARGS()
 void Construct(const FArguments&,const EIRulesProfiles::Rules& Initial,float Scale,int32 Section=0);
 TFunction<void(const EIRulesProfiles::Rules&)> OnApply;
 TFunction<void()> OnClose;
 void FocusFirst();
 virtual bool SupportsKeyboardFocus()const override{return true;}
 virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent&)override;
private:
 EIRulesProfiles::Rules Draft;
 TArray<TSharedPtr<FString>> Profiles,Choices[8];
 TSharedPtr<SEditableTextBox> Name;
 TSharedPtr<SComboBox<TSharedPtr<FString>>> ProfilePicker;
 FString Pending,Error;
 void Refresh();FString Title(const FString& Id)const;
 FReply Action(int32 Which);
 ei::ruleprofiles::Sandbox SandboxDraft;
 TArray<TSharedPtr<FString>> SandboxChoices;
};
