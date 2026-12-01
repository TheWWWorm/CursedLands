#include "EIRulesProfilesPanel.h"
#include "Engine/Engine.h"
#include "EIMods.h"
#include "EIOptionsScreen.h"
#include "EIText.h"
#include "EIStoneButton.h"
#include "EIUIFont.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Layout/SWrapBox.h"
FString SEIRulesProfilesPanel::Title(const FString& Id)const {
 auto i=EIRulesProfiles::Document().profiles.find(TCHAR_TO_UTF8(*Id));
 return i==EIRulesProfiles::Document().profiles.end()?EIText::T(TEXT("Current defaults")):FString(UTF8_TO_TCHAR(i->second.name.c_str()));
}
void SEIRulesProfilesPanel::Refresh(){Pending=EIRulesProfiles::SelectedId();if(Name)Name->SetText(FText::FromString(Pending==TEXT("default")?FString():Title(Pending)));}
void SEIRulesProfilesPanel::Construct(const FArguments& Args,const EIRulesProfiles::Rules& Initial,float Scale,int32 Section) {
 Draft=Initial;Pending=EIRulesProfiles::SelectedId();Profiles.Add(MakeShared<FString>(TEXT("default")));
 for(const auto& [Id,P]:EIRulesProfiles::Document().profiles)Profiles.Add(MakeShared<FString>(UTF8_TO_TCHAR(Id.c_str())));
 // SettingsDialog: a 22-unit serif at the dialog's scale; 0 both sections, 1 the profiles, 2 the rules.
 const int32 FontSize=FMath::Max(12,FMath::RoundToInt(22*Scale));const auto Font=EIUIFont::Info(FontSize);
 // 3: the sandbox page (mod_panel.gd _rules_page(true)): its two rules and actions.
 const bool bProfiles=Section!=2&&Section!=3,bRules=Section!=1&&Section!=3,bSandboxPage=Section==3;
 SandboxDraft=EIRulesProfiles::ActiveSandbox();SandboxDraft.on=true;
 SandboxChoices={MakeShared<FString>(EIText::T(TEXT("Off"))),MakeShared<FString>(EIText::T(TEXT("On")))};
 auto Rows=SNew(SVerticalBox);
 if(bProfiles){
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Font(EIUIFont::Info(FontSize+6)).Text(FText::FromString(EIText::T(TEXT("Named rules profiles"))))];
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Font(Font).AutoWrapText(true).Text(FText::FromString(EIText::T(TEXT("Rules profiles do not install mods. Game rules are your settings and apply to every game."))))];
 Rows->AddSlot().AutoHeight().Padding(6)[SAssignNew(ProfilePicker,SComboBox<TSharedPtr<FString>>).OptionsSource(&Profiles)
  .OnGenerateWidget_Lambda([this,Font](TSharedPtr<FString> P){return SNew(STextBlock).Font(Font).Text(FText::FromString(Title(*P)));})
  .OnSelectionChanged_Lambda([this](TSharedPtr<FString> P,ESelectInfo::Type){if(P){Pending=*P;if(Name)Name->SetText(FText::FromString(Pending==TEXT("default")?FString():Title(Pending)));}})
  [SNew(STextBlock).Font(Font).Text_Lambda([this]{return FText::FromString(Title(Pending));})]];
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Font(Font).AutoWrapText(true).Text_Lambda([]{return FText::FromString(EIText::T(TEXT("Active profile: %s")).Replace(TEXT("%s"),*EIRulesProfiles::SelectedName(),ESearchCase::CaseSensitive));})];
 Rows->AddSlot().AutoHeight().Padding(6)[SAssignNew(Name,SEditableTextBox).Font(Font).HintText(FText::FromString(EIText::T(TEXT("Profile name"))))];Refresh();
 const TCHAR* Labels[]={TEXT("Create profile"),TEXT("Use profile"),TEXT("Rename profile"),TEXT("Delete profile"),TEXT("Load profile rules")};
 auto ButtonRow=SNew(SWrapBox).UseAllottedSize(true);
 for(int32 I=0;I<5;++I)ButtonRow->AddSlot().Padding(3*Scale)[EIStone::Button(EIText::T(Labels[I]),NAME_None,Scale,FSimpleDelegate::CreateLambda([this,I]{Action(I);}),
  TAttribute<bool>::CreateLambda([this,I]{return EIRulesProfiles::Ready()&&(I==0||I==1||Pending!=TEXT("default"));}))];
 Rows->AddSlot().AutoHeight()[ButtonRow];
 Rows->AddSlot().AutoHeight().Padding(3*Scale)[EIStone::Button(EIText::T(TEXT("Create sandbox profile")),NAME_None,Scale,FSimpleDelegate::CreateLambda([this]{Action(6);}),
  TAttribute<bool>::CreateLambda([]{return EIRulesProfiles::Ready();}))];
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Tag(TEXT("rules.note.sandbox")).Font(Font).AutoWrapText(true).Text(FText::FromString(EIText::T(TEXT("Sandbox profiles allow cheats and keep their saves separate."))))];
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Tag(TEXT("rules.note.delete")).Font(Font).AutoWrapText(true).Text(FText::FromString(EIText::T(TEXT("Deleting a profile keeps its saved games in its folder."))))];
 }
 for(int32 I=0;I<8;++I) {
  const std::string Key=ei::ruleprofiles::keys()[I];FString Label,Help;TArray<FString> Values;
  EIOptionsRuleTexts(UTF8_TO_TCHAR(Key.c_str()),Label,Help,Values);
  for(const auto& Value:Values)Choices[I].Add(MakeShared<FString>(Value));
  const FString Locked=Args._LockReason?Args._LockReason(Key):FString();
  if(bRules)Rows->AddSlot().AutoHeight().Padding(6)[SNew(SHorizontalBox)
   +SHorizontalBox::Slot().FillWidth(2)[SNew(SVerticalBox)
    +SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font).AutoWrapText(true).Text(FText::FromString(Label)).ToolTipText(FText::FromString(Help))]
    +SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Tag(FName(*(FString(TEXT("rules.lock."))+UTF8_TO_TCHAR(Key.c_str())))).Visibility(Locked.IsEmpty()?EVisibility::Collapsed:EVisibility::SelfHitTestInvisible).Font(EIUIFont::Info(FMath::Max(11,FontSize-4))).ColorAndOpacity(FLinearColor(0.7f,0.7f,0.7f)).AutoWrapText(true).Text(FText::FromString(Locked))]]
   +SHorizontalBox::Slot().FillWidth(1)[SNew(SComboBox<TSharedPtr<FString>>).Tag(FName(*(FString(TEXT("rules."))+UTF8_TO_TCHAR(Key.c_str())))).IsEnabled(Locked.IsEmpty()).OptionsSource(&Choices[I])
    .OnGenerateWidget_Lambda([Font](TSharedPtr<FString> V){return SNew(STextBlock).Font(Font).Text(FText::FromString(*V));})
    .OnSelectionChanged_Lambda([this,I,Key](TSharedPtr<FString> V,ESelectInfo::Type){int32 Index=Choices[I].IndexOfByKey(V);if(Index>=0)Draft[Key]=Index;})
    [SNew(STextBlock).Font(Font).Text_Lambda([this,I,Key]{return FText::FromString(*Choices[I][Draft.at(Key)]);})]]];
 }
 if(bSandboxPage){
  Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Font(Font).AutoWrapText(true).Text(FText::FromString(EIText::T(TEXT("Sandbox saves stay separate. Turning a cheat off does not undo rewards already earned."))))];
  for(int32 I=0;I<2;++I){
   const FString Label=EIText::T(I==0?TEXT("Invulnerable party"):TEXT("Unlimited party mana"));
   Rows->AddSlot().AutoHeight().Padding(6)[SNew(SHorizontalBox)
    +SHorizontalBox::Slot().FillWidth(2)[SNew(SVerticalBox)
     +SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(Font).AutoWrapText(true).Text(FText::FromString(Label))]
     +SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Font(EIUIFont::Info(FMath::Max(11,FontSize-4))).ColorAndOpacity(FLinearColor(0.7f,0.7f,0.7f)).Text(FText::FromString(EIText::T(TEXT("Any time"))))]]
    +SHorizontalBox::Slot().FillWidth(1)[SNew(SComboBox<TSharedPtr<FString>>).OptionsSource(&SandboxChoices)
     .OnGenerateWidget_Lambda([Font](TSharedPtr<FString> V){return SNew(STextBlock).Font(Font).Text(FText::FromString(*V));})
     .OnSelectionChanged_Lambda([this,I](TSharedPtr<FString> V,ESelectInfo::Type){const int32 Index=SandboxChoices.IndexOfByKey(V);if(Index>=0)(I==0?SandboxDraft.invulnerable:SandboxDraft.mana)=Index;})
     [SNew(STextBlock).Font(Font).Text_Lambda([this,I]{return FText::FromString(*SandboxChoices[FMath::Clamp(I==0?SandboxDraft.invulnerable:SandboxDraft.mana,0,1)]);})]]];
  }
  auto Actions=SNew(SWrapBox).UseAllottedSize(true);
  for(int32 I=0;I<3;++I)Actions->AddSlot().Padding(3*Scale)[EIStone::Button(EIText::T(I==0?TEXT("Apply rules"):I==1?TEXT("Heal living party"):TEXT("Give 1,000 gold")),NAME_None,Scale,FSimpleDelegate::CreateLambda([this,I]{Action(7+I);}))];
  Rows->AddSlot().AutoHeight()[Actions];
 }
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(STextBlock).Font(Font).AutoWrapText(true).Text_Lambda([this]{return FText::FromString(Error);})];
 Rows->AddSlot().AutoHeight().Padding(6)[SNew(SHorizontalBox)
  +SHorizontalBox::Slot().AutoWidth().Padding(4)[bRules?EIStone::Button(EIText::T(TEXT("Apply rules")),TEXT("rules.apply"),Scale,FSimpleDelegate::CreateLambda([this]{Action(5);})):StaticCastSharedRef<SWidget>(SNullWidget::NullWidget)]
  +SHorizontalBox::Slot().AutoWidth().Padding(4)[Section==0?EIStone::Button(EIText::T(TEXT("Back")),NAME_None,Scale,FSimpleDelegate::CreateLambda([this]{if(OnClose)OnClose();})):StaticCastSharedRef<SWidget>(SNullWidget::NullWidget)]];
 // Alone (Game setup's button) it is its own dialog; inside Mods and rules, a page.
 if(Section==0)ChildSlot[SNew(SOverlay)+SOverlay::Slot()[SNew(SEICarvedPanel).Scale(Scale)]+SOverlay::Slot().Padding(24*Scale)[SNew(SScrollBox)+SScrollBox::Slot()[Rows]]];
 else ChildSlot[Rows];
}
FReply SEIRulesProfilesPanel::Action(int32 Which){bool Ok=false;Error.Reset();
 if(Which==0)Ok=EIRulesProfiles::Create(Name->GetText().ToString(),Draft,Error);
 else if(Which==6)Ok=EIRulesProfiles::Create(Name->GetText().ToString(),Draft,Error,true);
 else if(Which==7){if(EIRulesProfiles::StoreSandbox(SandboxDraft,Error))Error=EIText::T(TEXT("Settings applied."));return FReply::Handled();}
 else if(Which==8||Which==9){
  UWorld* W=nullptr;for(const FWorldContext& C:GEngine->GetWorldContexts())if(C.WorldType==EWorldType::Game||C.WorldType==EWorldType::PIE){W=C.World();break;}
  const FString Problem=EIRulesProfiles::SandboxAction(W,Which==8?TEXT("heal"):TEXT("gold"));Error=Problem.IsEmpty()?EIText::T(TEXT("Sandbox action completed.")):Problem;return FReply::Handled();}
 else if(Which==1){Ok=EIRulesProfiles::Select(Pending,Error);if(Ok)Draft=EIRulesProfiles::PreferenceRules();}
 else if(Which==2)Ok=EIRulesProfiles::Rename(Pending,Name->GetText().ToString(),Error);
 else if(Which==3)Ok=EIRulesProfiles::Delete(Pending,Error);
 else if(Which==4){auto i=EIRulesProfiles::Document().profiles.find(TCHAR_TO_UTF8(*Pending));if(i!=EIRulesProfiles::Document().profiles.end()&&ei::ruleprofiles::supported(i->second)){Draft=i->second.rules;Ok=true;}else Error=EIRulesProfiles::ErrorText();}
 else if(Which==5){if(Pending!=EIRulesProfiles::SelectedId()){Error=EIText::T(TEXT("Select this profile before applying its rules."));return FReply::Handled();}if(!ei::ruleprofiles::rulesValid(Draft)){Error=EIRulesProfiles::ErrorText();return FReply::Handled();}if(OnApply)OnApply(Draft);return FReply::Handled();}
 if(Ok&&EIMods::NeedsRestart()){EIMods::Restart();return FReply::Handled();}  // Switching profiles restarts the game: its mods differ.
 if(Ok)EIMods::FollowProfile();  // the same packages: the mount takes the profile's option values (AUD-13d9da4)
 if(Ok){Refresh();Profiles.Reset();Profiles.Add(MakeShared<FString>(TEXT("default")));for(const auto& [Id,P]:EIRulesProfiles::Document().profiles)Profiles.Add(MakeShared<FString>(UTF8_TO_TCHAR(Id.c_str())));if(ProfilePicker)ProfilePicker->RefreshOptions();}
 return FReply::Handled();
}
FReply SEIRulesProfilesPanel::OnKeyDown(const FGeometry&,const FKeyEvent& E){if(E.GetKey()==EKeys::Escape){if(OnClose)OnClose();return FReply::Handled();}return FReply::Unhandled();}

void SEIRulesProfilesPanel::FocusFirst(){if(ProfilePicker&&FSlateApplication::IsInitialized())FSlateApplication::Get().SetKeyboardFocus(ProfilePicker);}
