#include "EIWikiLibraryView.h"
#include "EIWikiLibraryJson.h"
#include "EIWikiPlanJson.h"
#include "EIText.h"
#include "HAL/PlatformApplicationMisc.h"
#include "EIWikiLibraryText.h"
#include "EIFormats_wikisearch.h"
#include "EIUIFont.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "InputCoreTypes.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"
#include <algorithm>
namespace {
FString WikiLibraryViewT(const char* Key){return EIWikiLibraryText::T(UTF8_TO_TCHAR(Key));}
FString WikiLibraryViewLimitedName(const FString& Input){
 int32 At=0,Count=0;while(At<Input.Len()&&Count<120){const uint32 Unit=uint32(Input[At++]);if(Unit>=0xd800&&Unit<=0xdbff&&At<Input.Len()){const uint32 Next=uint32(Input[At]);if(Next>=0xdc00&&Next<=0xdfff)++At;}++Count;}return Input.Left(At);
}
bool WikiLibraryViewBlankName(const FString& Input){for(TCHAR Unit:Input)if(uint32(Unit)>32)return false;return true;}
// WikiPanel._dialog_theme.
const FLinearColor WikiLibraryViewInk(FColor(0x2d,0x39,0x2b)),WikiLibraryViewTitle(FColor(0xee,0xe5,0xc9));
const FSlateBrush* WikiLibraryViewPaper(){static const FSlateRoundedBoxBrush B(FLinearColor(FColor(0xf1,0xeb,0xdc)),0.f);return &B;}
const FSlateBrush* WikiLibraryViewBar(){static const FSlateRoundedBoxBrush B(FLinearColor(FColor(0x24,0x38,0x2b)),0.f,FLinearColor(FColor(0x82,0x85,0x68)),1.f);return &B;}
const FButtonStyle* WikiLibraryViewButton()
{
 static const FButtonStyle Style=[]
 {
  static const FSlateRoundedBoxBrush Off(FLinearColor(FColor(0xf6,0xf1,0xe6)),4.f,FLinearColor(FColor(0xba,0xc2,0xa8)),1.f),On(FLinearColor(FColor(0xd6,0xdf,0xc4)),4.f,FLinearColor(FColor(0x7b,0x88,0x6a)),1.f);
  FButtonStyle S;S.SetNormal(Off).SetHovered(On).SetPressed(On).SetDisabled(Off).SetNormalPadding(FMargin(8,4)).SetPressedPadding(FMargin(8,4));
  S.SetNormalForeground(WikiLibraryViewInk).SetHoveredForeground(WikiLibraryViewInk).SetPressedForeground(WikiLibraryViewInk).SetDisabledForeground(FLinearColor(FColor(0x75,0x80,0x6a)));
  return S;
 }();
 return &Style;
}
const FEditableTextBoxStyle* WikiLibraryViewEdit()
{
 static const FEditableTextBoxStyle Style=[]
 {
  static const FSlateRoundedBoxBrush Off(FLinearColor(FColor(0xf6,0xf1,0xe6)),4.f,FLinearColor(FColor(0xba,0xc2,0xa8)),1.f),On(FLinearColor(FColor(0xf6,0xf1,0xe6)),4.f,FLinearColor(FColor(0x7b,0x88,0x6a)),1.f);
  FEditableTextBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
  S.SetBackgroundImageNormal(Off).SetBackgroundImageHovered(Off).SetBackgroundImageFocused(On).SetBackgroundImageReadOnly(Off);
  S.SetBackgroundColor(FLinearColor::White).SetForegroundColor(WikiLibraryViewInk).SetFocusedForegroundColor(WikiLibraryViewInk).SetReadOnlyForegroundColor(WikiLibraryViewInk);
  S.SetPadding(FMargin(8,6));
  return S;
 }();
 return &Style;
}
const FComboBoxStyle* WikiLibraryViewCombo()
{
 static const FComboBoxStyle Style=[]
 {
  FComboBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FComboBoxStyle>("ComboBox");
  FComboButtonStyle Button=S.ComboButtonStyle;Button.SetButtonStyle(*WikiLibraryViewButton());
  S.SetComboButtonStyle(Button);
  return S;
 }();
 return &Style;
}
}
void SEIWikiLibraryView::Construct(const FArguments& Args){Closed=Args._OnClosed;OpenAction=Args._OnOpen;AddAction=Args._OnAdd;Saved=Args._OnSaved;SetVisibility(EVisibility::Collapsed);}
bool SEIWikiLibraryView::IsUp()const{return Current!=Mode::Closed;}
// Godot's dialog keeps its 1080p pixels; here it grows with the window, as the wiki's home page does, to stay readable.
float SEIWikiLibraryView::ScaleNow()const{const auto G=GetCachedGeometry();return FMath::Max(.6f,float(G.GetLocalSize().Y*G.Scale)/1080.f);}
FSlateFontInfo SEIWikiLibraryView::Font(int32 Px)const{return EIUIFont::WikiSans(FMath::Max(10,FMath::RoundToInt(Px*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale))));}
TSharedRef<SWidget> SEIWikiLibraryView::Label(const FString& Text,int32 Px,bool Wrap)const{return SNew(STextBlock).Text(FText::FromString(Text)).Font_Lambda([this,Px]{return Font(Px);}).ColorAndOpacity(WikiLibraryViewInk).AutoWrapText(Wrap).WrappingPolicy(ETextWrappingPolicy::AllowPerCharacterWrapping);}
TSharedRef<SWidget> SEIWikiLibraryView::Button(const FString& Key,const FString& WidgetTag,FSimpleDelegate Action)const{return SNew(SButton).ButtonStyle(WikiLibraryViewButton()).Tag(*WidgetTag).HAlign(HAlign_Center).VAlign(VAlign_Center).ContentPadding(FMargin(4,3)).OnClicked_Lambda([Action]{Action.ExecuteIfBound();return FReply::Handled();})[Label(EIWikiLibraryText::T(Key),16,false)];}
void SEIWikiLibraryView::ReleaseControls(){Current=Mode::Closed;if(TypeBox.IsValid()){TypeBox->SetIsOpen(false);TypeBox->ClearItemsSource();}TypeBox.Reset();NameInput.Reset();QueryInput.Reset();ConfirmationAction.Reset();Rows.Reset();Types.Reset();ChildSlot[SNullWidget::NullWidget];SetVisibility(EVisibility::Collapsed);}
bool SEIWikiLibraryView::EditingText()const{return (NameInput.IsValid()&&(NameInput->HasKeyboardFocus()||NameInput->HasFocusedDescendants()))||(QueryInput.IsValid()&&(QueryInput->HasKeyboardFocus()||QueryInput->HasFocusedDescendants()));}
void SEIWikiLibraryView::Close(){ReleaseControls();Closed.ExecuteIfBound();}
void SEIWikiLibraryView::Escape(){if(Current==Mode::Confirm){Current=Mode::List;ConfirmId.Reset();Build();FocusInput();}else if(IsUp())Close();}
void SEIWikiLibraryView::FocusInput(){if(NameInput.IsValid()){FSlateApplication::Get().SetKeyboardFocus(NameInput,EFocusCause::SetDirectly);NameInput->SelectAllText();}else if(QueryInput.IsValid())FSlateApplication::Get().SetKeyboardFocus(QueryInput,EFocusCause::SetDirectly);else if(ConfirmationAction.IsValid())FSlateApplication::Get().SetKeyboardFocus(ConfirmationAction,EFocusCause::SetDirectly);else FSlateApplication::Get().SetKeyboardFocus(AsShared(),EFocusCause::SetDirectly);}
void SEIWikiLibraryView::Refuse(const FString& Key){Status=EIWikiLibraryText::T(Key);}
void SEIWikiLibraryView::Load(){++Reads;State=EIWikiLibrary::Read();if(State.error!=ei::wiki::library::Error::None)Refuse(UTF8_TO_TCHAR(ei::wiki::library::message(State.error)));}
void SEIWikiLibraryView::Open(){ReleaseControls();Current=Mode::List;Query.Reset();TypeFilter=0;Status.Reset();Load();Build();SetVisibility(EVisibility::Visible);}
void SEIWikiLibraryView::ShowRecords(ei::wiki::library::State Records){ReleaseControls();Current=Mode::List;Query.Reset();TypeFilter=0;Status.Reset();State=std::move(Records);Build();SetVisibility(EVisibility::Visible);}
void SEIWikiLibraryView::SaveCreation(ei::wiki::plan::Plan Plan,FString Kind,FString DefaultName){ReleaseControls();Snapshot=std::move(Plan);Type=std::move(Kind);Name=WikiLibraryViewLimitedName(DefaultName);Status.Reset();Current=Mode::Save;Build();SetVisibility(EVisibility::Visible);}
void SEIWikiLibraryView::Submit(){
 if(Current!=Mode::Save)return;if(WikiLibraryViewBlankName(Name)){Refuse(TEXT("Enter a name for this creation."));return;}
 const auto Result=EIWikiLibrary::Save(Name,Type,Snapshot);if(Result.error!=ei::wiki::library::Error::None){Refuse(UTF8_TO_TCHAR(ei::wiki::library::message(Result.error)));return;}
 if(Result.record){auto Copy=*Result.record;Close();Saved.ExecuteIfBound(std::move(Copy));}
}
void SEIWikiLibraryView::RemoveConfirmed(){
 if(Current!=Mode::Confirm)return;const auto Id=ConfirmId;const auto Error=EIWikiLibrary::Remove(Id);Current=Mode::List;ConfirmId.Reset();Status.Reset();Load();Build();FocusInput();const char* Message=Error==ei::wiki::library::Error::None?"Saved creation removed.":ei::wiki::library::message(Error);Refuse(UTF8_TO_TCHAR(Message));
}
void SEIWikiLibraryView::Build(){
 if(TypeBox.IsValid()){TypeBox->SetIsOpen(false);TypeBox->ClearItemsSource();}TypeBox.Reset();Rows.Reset();NameInput.Reset();QueryInput.Reset();ConfirmationAction.Reset();Types.Reset();const bool Saving=Current==Mode::Save,Confirming=Current==Mode::Confirm;
 auto Body=SNew(SVerticalBox);
 if(Saving){
  Body->AddSlot().AutoHeight().Padding(0,0,0,12)[Label(WikiLibraryViewT("Name"),16)];
  Body->AddSlot().AutoHeight().Padding(0,0,0,12)[SAssignNew(NameInput,SEditableTextBox).Style(WikiLibraryViewEdit()).Tag(TEXT("WikiLibraryName")).Text(FText::FromString(Name)).Font_Lambda([this]{return Font();})
   .OnTextChanged_Lambda([this](const FText& Text){if(UpdatingName)return;Name=WikiLibraryViewLimitedName(Text.ToString());if(NameInput.IsValid()&&Name!=Text.ToString()){UpdatingName=true;NameInput->SetText(FText::FromString(Name));UpdatingName=false;}})
   .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type Commit){if(Commit==ETextCommit::OnEnter)Submit();})];
  Body->AddSlot().AutoHeight().Padding(0,0,0,12)[Label(WikiLibraryViewT("Saved on this device, separately from your game saves. Copy a link to keep a backup."),16)];
  Body->AddSlot().AutoHeight().Padding(0,0,0,12)[Button(TEXT("Copy link"),TEXT("WikiLibraryCopyLink"),FSimpleDelegate::CreateLambda([this]{const FString Link=EIWikiPlanJson::Url(Snapshot,EIText::Language());if(Link.IsEmpty()){Refuse(TEXT("This build is too large to share as a link."));return;}FPlatformApplicationMisc::ClipboardCopy(*Link);Refuse(TEXT("Build link copied."));}))];
 }else if(Confirming){
  Body->AddSlot().AutoHeight().Padding(0,0,0,14)[Label(WikiLibraryViewT("Remove this saved creation?"),16)];
  const auto Record=std::find_if(State.records.begin(),State.records.end(),[this](const auto& Row){return Row.id==TCHAR_TO_UTF8(*ConfirmId);});if(Record!=State.records.end())Body->AddSlot().AutoHeight().Padding(0,0,0,14)[Label(UTF8_TO_TCHAR(Record->name.c_str()),16)];
 }else{
  Body->AddSlot().AutoHeight().Padding(0,0,0,19)[Label(WikiLibraryViewT("Items, spells and characters saved on this device. Open a creation to edit it, or add a recipe to your current build."),16)];
  Body->AddSlot().AutoHeight().Padding(0,0,0,14)[SNew(SBox).HeightOverride_Lambda([this]{return 35*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale);})[SAssignNew(QueryInput,SEditableTextBox).Style(WikiLibraryViewEdit()).Tag(TEXT("WikiLibrarySearch")).Text(FText::FromString(Query)).HintText(FText::FromString(WikiLibraryViewT("Search saved creations"))).Font_Lambda([this]{return Font();})
   .OnTextChanged_Lambda([this](const FText& Text){Query=Text.ToString();Status.Reset();FillRows();})]];
  for(const TCHAR* Key:{TEXT("All creations"),TEXT("Items"),TEXT("Spells"),TEXT("Characters")})Types.Add(MakeShared<FString>(Key));
  Body->AddSlot().AutoHeight().Padding(0,0,0,14)[SNew(SBox).HeightOverride_Lambda([this]{return 35*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale);})[SAssignNew(TypeBox,SComboBox<TSharedPtr<FString>>).ComboBoxStyle(WikiLibraryViewCombo()).ForegroundColor(FSlateColor(WikiLibraryViewInk)).Tag(TEXT("WikiLibraryFilter")).OptionsSource(&Types).Method(EPopupMethod::UseCurrentWindow).ToolTipText(FText::FromString(WikiLibraryViewT("Filter saved items, spells or characters.")))
   .OnGenerateWidget_Lambda([this](TSharedPtr<FString> Choice){return Label(Choice.IsValid()?EIWikiLibraryText::T(*Choice):FString(),16,false);})
   .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Choice,ESelectInfo::Type){if(Current==Mode::List&&Choice.IsValid()){TypeFilter=Types.IndexOfByKey(Choice);Status.Reset();FillRows();}})
   [SNew(STextBlock).ColorAndOpacity(WikiLibraryViewInk).Text_Lambda([this]{return FText::FromString(Types.IsValidIndex(TypeFilter)?EIWikiLibraryText::T(*Types[TypeFilter]):FString());}).Font_Lambda([this]{return Font(16);})]]];
  // WikiLibraryView: the status line stands over the list.
  Body->AddSlot().AutoHeight().Padding(0,0,0,14)[SNew(STextBlock).Tag(TEXT("WikiLibraryStatus")).Text_Lambda([this]{return FText::FromString(Status);}).AutoWrapText(true).Font_Lambda([this]{return Font(16);}).ColorAndOpacity(WikiLibraryViewInk).Visibility_Lambda([this]{return Status.IsEmpty()?EVisibility::Collapsed:EVisibility::Visible;})];
  Body->AddSlot().FillHeight(1)[SNew(SScrollBox).Tag(TEXT("WikiLibraryScroll"))+SScrollBox::Slot()[SAssignNew(Rows,SVerticalBox)]];
 }
 if(Saving||Confirming)Body->AddSlot().AutoHeight().Padding(0,0,0,12)[SNew(STextBlock).Tag(TEXT("WikiLibraryStatus")).Text_Lambda([this]{return FText::FromString(Status);}).AutoWrapText(true).Font_Lambda([this]{return Font(16);}).ColorAndOpacity(WikiLibraryViewInk)];
 if(Saving||Confirming){
  const auto Cancel=Button(TEXT("Cancel"),TEXT("WikiLibraryCancel"),FSimpleDelegate::CreateLambda([this]{Escape();}));
  const auto SubmitAction=Button(Saving?TEXT("Save locally"):TEXT("Remove"),Saving?TEXT("WikiLibrarySave"):TEXT("WikiLibraryConfirmRemove"),FSimpleDelegate::CreateLambda([this]{if(Current==Mode::Save)Submit();else RemoveConfirmed();}));
  if(Confirming)ConfirmationAction=SubmitAction;
  Body->AddSlot().AutoHeight().Padding(5)[SNew(SHorizontalBox)+SHorizontalBox::Slot().FillWidth(1).Padding(0,0,6,0)[Cancel]+SHorizontalBox::Slot().FillWidth(1).Padding(6,0,0,0)[SubmitAction]];
 }
 // WikiPanel._open_library: the dialog's title bar and its close mark, the paper under them; centred on the window.
 ChildSlot[SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Top).Padding_Lambda([this]{return FMargin(0,8*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale),0,0);})
  [SNew(SBox).WidthOverride_Lambda([this]{return (Current==Mode::List?760.f:480.f)*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale);}).HeightOverride_Lambda([this]{const auto G=GetCachedGeometry();return Current==Mode::List?float(G.GetLocalSize().Y)-8*ScaleNow()/FMath::Max(.01f,G.Scale):320.f*ScaleNow()/FMath::Max(.01f,G.Scale);})
   [SNew(SVerticalBox)
    +SVerticalBox::Slot().AutoHeight()[SNew(SBorder).BorderImage(WikiLibraryViewBar()).Padding(FMargin(0))
     [SNew(SBox).HeightOverride_Lambda([this]{return 28*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale);})
      [SNew(SOverlay)
       +SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(WikiLibraryViewT(Saving?"Save locally":"Saved creations"))).Font_Lambda([this]{return Font(16);}).ColorAndOpacity(WikiLibraryViewTitle)]
       +SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Center).Padding(0,0,2,0)[SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).Tag(TEXT("WikiLibraryClose")).ContentPadding(FMargin(4,0)).OnClicked_Lambda([this]{if(Current==Mode::Confirm)Escape();else Close();return FReply::Handled();})
        [SNew(STextBlock).Text(FText::FromString(TEXT("×"))).Font_Lambda([this]{return Font(22);}).ColorAndOpacity(WikiLibraryViewTitle)]]]]]
    +SVerticalBox::Slot().FillHeight(1)[SNew(SBorder).BorderImage(WikiLibraryViewPaper()).Padding_Lambda([this]{const float P=18*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale);return FMargin(P);}).Clipping(EWidgetClipping::ClipToBounds)[Body]]]]];
 if(Current==Mode::List){if(TypeBox.IsValid()&&Types.IsValidIndex(TypeFilter))TypeBox->SetSelectedItem(Types[TypeFilter]);FillRows();}
}
void SEIWikiLibraryView::FillRows(){
 if(Current!=Mode::List||!Rows.IsValid())return;Rows->ClearChildren();if(State.error!=ei::wiki::library::Error::None){Refuse(UTF8_TO_TCHAR(ei::wiki::library::message(State.error)));return;}int32 Count=0;
 const char* Kinds[]={"","item","spell","character"};
 for(const auto& Record:State.records){
  if(TypeFilter>0&&TypeFilter<4&&Record.type!=Kinds[TypeFilter])continue;if(ei::wiki::search::score(TCHAR_TO_UTF8(*Query),Record.name)<0)continue;++Count;const auto Copy=Record;auto Row=SNew(SVerticalBox);
  Row->AddSlot().AutoHeight()[Label(UTF8_TO_TCHAR(Record.name.c_str()),20)];const char* Kind=Record.type=="item"?"Item":Record.type=="spell"?"Spell":"Character build";const auto Caption=WikiLibraryViewT(Kind)+TEXT(" · ")+WikiLibraryViewT(Record.plan.campaign=="cursed_lands"?"Base game":"Lost in Astral");Row->AddSlot().AutoHeight().Padding(0,8)[Label(Caption,16)];auto Actions=SNew(SHorizontalBox);
  Actions->AddSlot().AutoWidth().Padding(0,0,8,0)[Button(TEXT("Open"),TEXT("WikiLibraryOpen:")+FString(UTF8_TO_TCHAR(Record.id.c_str())),FSimpleDelegate::CreateLambda([this,Copy]{OpenAction.ExecuteIfBound(Copy);}))];
  if(Record.type!="character")Actions->AddSlot().AutoWidth().Padding(0,0,8,0)[Button(TEXT("Add to plan"),TEXT("WikiLibraryAdd:")+FString(UTF8_TO_TCHAR(Record.id.c_str())),FSimpleDelegate::CreateLambda([this,Copy]{AddAction.ExecuteIfBound(Copy);}))];
  Actions->AddSlot().AutoWidth()[Button(TEXT("Remove"),TEXT("WikiLibraryRemove:")+FString(UTF8_TO_TCHAR(Record.id.c_str())),FSimpleDelegate::CreateLambda([this,Copy]{ConfirmId=UTF8_TO_TCHAR(Copy.id.c_str());Current=Mode::Confirm;Build();FocusInput();}))];Row->AddSlot().AutoHeight().Padding(0,5)[Actions];Rows->AddSlot().AutoHeight().Padding(0,0,0,16)[Row];
 }
 if(Count==0)Refuse(WikiLibraryViewT(State.records.empty()?"Nothing saved yet. Choose Save locally in an item, spell or character planner.":"No saved creations match this search."));
}
FReply SEIWikiLibraryView::OnPreviewKeyDown(const FGeometry&,const FKeyEvent& Event){if(Event.GetKey()==EKeys::Escape&&!FSlateApplication::Get().AnyMenusVisible()){Escape();return FReply::Handled();}return FReply::Unhandled();}
