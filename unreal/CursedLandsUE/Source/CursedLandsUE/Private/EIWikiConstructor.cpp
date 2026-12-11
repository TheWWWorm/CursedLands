#include "EIWikiConstructor.h"
#include "EIWikiCampArt.h"
#include "EIWikiCampaign.h"
#include "EIWikiLibraryText.h"
#include "EIWikiConstructorText.h"
#include "EIWikiPlannerText.h"
#include "EIWikiBrowseText.h"
#include "EIWikiLibraryJson.h"
#include "EIGameData.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "EIUnrealConvert.h"
#include "EIFormats_hud.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_spells.h"
#include <cmath>
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace {
const FLinearColor WikiConstructorInk(FColor(255,249,187)),WikiConstructorGold(FColor(223,197,118));
FString WikiConstructorNumber(double Value) {
 FString Out=FString::Printf(TEXT("%.3f"),Value);while(Out.EndsWith(TEXT("0")))Out.LeftChopInline(1);
 if(Out.EndsWith(TEXT(".")))Out.LeftChopInline(1);return Out==TEXT("-0")?TEXT("0"):Out;
}
FString WikiConstructorT(const char* Key){return EIWikiConstructorText::T(UTF8_TO_TCHAR(Key));}
FString WikiConstructorFormat(const char* Key,const TArray<FString>& Values) {
 FString Out=WikiConstructorT(Key);for(const auto& Value:Values){const int32 At=Out.Find(TEXT("%s"));if(At==INDEX_NONE)break;Out=Out.Left(At)+Value+Out.Mid(At+2);}return Out;
}
}
struct FWikiConstructorIcon {
 TStrongObjectPtr<UTexture2D> Texture;
 FSlateBrush Brush;
 explicit FWikiConstructorIcon(UTexture2D* In):Texture(In){Brush.SetResourceObject(In);Brush.ImageSize=FVector2D(EIUnreal::AuthoredTextureSize(In));}
};
void SEIWikiConstructor::Construct(const FArguments& Args) {
 Cancelled=Args._OnCancel;LinkCopied=Args._OnCopyLink;Applied=Args._OnApplied;Planned=Args._OnPlan;PlanLabel=Args._PlanLabel;ContextChanged=Args._OnContextChanged;Saved=Args._OnSave;SetVisibility(EVisibility::Collapsed);
}
float SEIWikiConstructor::ScaleNow()const {
 const auto& G=GetCachedGeometry();const auto Size=G.GetLocalSize()*G.Scale;
 return FMath::Max(.6f,FMath::Min(float(Size.X/1240),float(Size.Y/760)));
}
FSlateFontInfo SEIWikiConstructor::Font(int32 Px)const{return EIUIFont::Info(FMath::Max(12,FMath::RoundToInt(Px*ScaleNow()/FMath::Max(.01f,GetCachedGeometry().Scale))));}
FString SEIWikiConstructor::Title()const {
 return CachedTitle.IsEmpty()?WikiConstructorT(Draft.mode==ei::wiki::constructor::Mode::Item?"Item constructor":"Spell constructor"):CachedTitle;
}
bool SEIWikiConstructor::Setup(UWorld* W,const ei::wiki::Catalog& Source,const FString& Key,const FString& Variant) {
 ReleaseControls();auto* Data=UEIGameDataSubsystem::Get(W);if(!Data || !Data->IsOpen())return false;
 World=W;Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));Reference.View->language=TCHAR_TO_UTF8(*EIText::Language());
 Reference.View->remakeText=[](const std::string& Key){return std::string(TCHAR_TO_UTF8(*EIWikiBrowseText::T(UTF8_TO_TCHAR(Key.c_str()))));};
 Draft=ei::wiki::constructor::open(*Reference.View,TCHAR_TO_UTF8(*Key),TCHAR_TO_UTF8(*Variant));
 if(Draft.mode==ei::wiki::constructor::Mode::None){Reference.View.reset();return false;}
 Pages=Source;Original=ei::wiki::constructor::inspect(*Reference.View,Draft);Status.Reset();Query.Reset();Edits=Refusals=0;bUp=true;bRefreshing=true;
 for(const auto& Choice:ei::wiki::constructor::materials(Pages,*Reference.View,Draft))MaterialChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Choice.id.c_str()),UTF8_TO_TCHAR(Choice.title.c_str()),true}));
 for(const auto& Choice:ei::wiki::constructor::runes(Pages,*Reference.View,Draft))RuneChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Choice.id.c_str()),UTF8_TO_TCHAR(Choice.title.c_str()),Choice.enabled}));
 // AUD-7999664: the campaign's saved spell recipes, as Godot's wiki_camp_constructor.gd lists them.
 SavedSpells=ei::wiki::constructor::savedSpells(*Reference.View,Pages,EIWikiLibrary::Read().records,EIWikiReference::Campaign(EIWikiCampaign::Source(*Data)));
 FillSpells();BuildControls();bRefreshing=false;Refresh();SetVisibility(EVisibility::Visible);return true;
}
TSharedRef<SWidget> SEIWikiConstructor::ChoiceWidget(TSharedPtr<FChoice> Choice) {
 return SNew(STextBlock).Tag(Choice.IsValid()?FName(*(TEXT("WikiConstructorChoice:")+Choice->Id)):NAME_None).Text(FText::FromString(Choice.IsValid()?Choice->Title:FString())).AutoWrapText(true)
  .IsEnabled_Lambda([Choice]{return Choice.IsValid() && Choice->Enabled;}).Font_Lambda([this]{return Font();});
}
void SEIWikiConstructor::BuildControls() {
 auto Label=[this](const char* Key){return SNew(STextBlock).Text(FText::FromString(WikiConstructorT(Key))).AutoWrapText(true).Font_Lambda([this]{return Font();}).ColorAndOpacity(WikiConstructorGold);};
 auto Button=[this](const char* Key,const TCHAR* WidgetTag,TFunction<FReply()> Action){return SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(WidgetTag).HAlign(HAlign_Center).VAlign(VAlign_Center).OnClicked_Lambda(MoveTemp(Action))
  [SNew(STextBlock).Text(FText::FromString(WikiConstructorT(Key))).AutoWrapText(false).Font_Lambda([this]{return Font();})];};
 ChildSlot[SNew(SBorder).BorderImage_Lambda([this]{return EIWikiCampArt::Panel(World.Get());}).BorderBackgroundColor(FLinearColor::White).Padding(16)
 [SNew(SVerticalBox)
  +SVerticalBox::Slot().AutoHeight().Padding(4)
  [SNew(SHorizontalBox)
   +SHorizontalBox::Slot().FillWidth(1)[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(Title());}).AutoWrapText(true).Font_Lambda([this]{return Font(25);}).ColorAndOpacity(WikiConstructorGold)]
   +SHorizontalBox::Slot().AutoWidth().Padding(6,0)[Button("Back to article",TEXT("WikiConstructorBack"),[this]{Cancelled.ExecuteIfBound();return FReply::Handled();})]
   // wiki_panel.gd _copy_link stays available with the workbench open and shares the draft (PAR-56b7772).
   +SHorizontalBox::Slot().AutoWidth().Padding(0,0,6,0)[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(TEXT("WikiConstructorCopyLink")).HAlign(HAlign_Center).VAlign(VAlign_Center)
    .OnClicked_Lambda([this]{LinkCopied.ExecuteIfBound();return FReply::Handled();})
    [SNew(STextBlock).Text(FText::FromString(EIWikiPlannerText::T(TEXT("Copy link")))).AutoWrapText(false).Font_Lambda([this]{return Font();})]]
   +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(TEXT("WikiConstructorApply")).HAlign(HAlign_Center).VAlign(VAlign_Center).IsEnabled_Lambda([this]{return Snapshot.valid && Snapshot.applicable;})
    .OnClicked_Lambda([this]{if(Snapshot.valid && Snapshot.applicable)Applied.ExecuteIfBound((Draft.mode==ei::wiki::constructor::Mode::Spell?TEXT("spell:"):TEXT(""))+FString(UTF8_TO_TCHAR(Snapshot.result.c_str())));return FReply::Handled();})
    [SNew(STextBlock).Text(FText::FromString(WikiConstructorT("Apply to article"))).Font_Lambda([this]{return Font();})]]
   +SHorizontalBox::Slot().AutoWidth().Padding(6,0)[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(TEXT("WikiConstructorAddPlan")).HAlign(HAlign_Center).VAlign(VAlign_Center).IsEnabled_Lambda([this]{return Snapshot.valid && Snapshot.applicable;})
    .OnClicked_Lambda([this]{if(Snapshot.valid && Snapshot.applicable)Planned.ExecuteIfBound((Draft.mode==ei::wiki::constructor::Mode::Spell?TEXT("spell:"):TEXT(""))+FString(UTF8_TO_TCHAR(Snapshot.result.c_str())));return FReply::Handled();})
    [SNew(STextBlock).Text_Lambda([this]{const FText Text=PlanLabel.Get();return Text.IsEmpty()?FText::FromString(EIWikiPlannerText::T(TEXT("Add to plan"))):Text;}).Font_Lambda([this]{return Font();})]]]
  +SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(SHorizontalBox)
   +SHorizontalBox::Slot().FillWidth(1)[Label("Constructor previews do not change your items or spells.")]
   +SHorizontalBox::Slot().AutoWidth().Padding(8,0)[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(TEXT("WikiConstructorSave")).HAlign(HAlign_Center).VAlign(VAlign_Center).IsEnabled_Lambda([this]{return Snapshot.valid && Snapshot.applicable;})
    .OnClicked_Lambda([this]{if(Snapshot.valid && Snapshot.applicable){const FString Result=(Draft.mode==ei::wiki::constructor::Mode::Spell?TEXT("spell:"):TEXT(""))+FString(UTF8_TO_TCHAR(Snapshot.result.c_str()));Saved.ExecuteIfBound(Result);}return FReply::Handled();})
    [SNew(STextBlock).Text(FText::FromString(EIWikiLibraryText::T(TEXT("Save locally")))).AutoWrapText(false).Font_Lambda([this]{return Font(18);})]]]
  +SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(STextBlock).Tag(TEXT("WikiConstructorSaveStatus")).Visibility_Lambda([this]{return Status.IsEmpty()?EVisibility::Collapsed:EVisibility::Visible;}).Text_Lambda([this]{return FText::FromString(Status);}).AutoWrapText(true).Font_Lambda([this]{return Font(16);})]
  +SVerticalBox::Slot().FillHeight(1).Padding(4)
  [SNew(SHorizontalBox)
   +SHorizontalBox::Slot().FillWidth(.48f).Padding(0,0,12,0)
   [SNew(SScrollBox)+SScrollBox::Slot()
    [SNew(SVerticalBox)
     +SVerticalBox::Slot().AutoHeight().Padding(4)
     [SNew(SBox).Visibility(Draft.mode==ei::wiki::constructor::Mode::Item?EVisibility::Visible:EVisibility::Collapsed)
      [SNew(SVerticalBox)+SVerticalBox::Slot().AutoHeight()[Label("Material / version")]
       +SVerticalBox::Slot().AutoHeight()[SAssignNew(MaterialBox,SComboBox<TSharedPtr<FChoice>>).Tag(TEXT("WikiConstructorMaterial")).OptionsSource(&MaterialChoices).Method(EPopupMethod::UseCurrentWindow)
        .OnGenerateWidget_Lambda([this](TSharedPtr<FChoice> Choice){return ChoiceWidget(Choice);})
        .OnSelectionChanged_Lambda([this](TSharedPtr<FChoice> Choice,ESelectInfo::Type){if(!bRefreshing && Choice.IsValid() && Reference.View)Edit(ei::wiki::constructor::selectMaterial(*Reference.View,Draft,TCHAR_TO_UTF8(*Choice->Id)));})
        [SNew(STextBlock).Text_Lambda([this]{const auto Choice=MaterialBox->GetSelectedItem();return FText::FromString(Choice.IsValid()?Choice->Title:FString());}).AutoWrapText(true).Font_Lambda([this]{return Font();})]]]]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[Label("Spells")]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SAssignNew(SpellQuery,SEditableTextBox).Tag(TEXT("WikiConstructorSearch")).HintText(FText::FromString(WikiConstructorT("Search spells"))).Font_Lambda([this]{return Font();})
      .OnTextChanged_Lambda([this](const FText& Text){Query=Text.ToString();FillSpells();if(SpellBox.IsValid())SpellBox->RefreshOptions();})]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SAssignNew(SpellBox,SComboBox<TSharedPtr<FChoice>>).Tag(TEXT("WikiConstructorSpell")).OptionsSource(&SpellChoices).Method(EPopupMethod::UseCurrentWindow)
      .OnGenerateWidget_Lambda([this](TSharedPtr<FChoice> Choice){return ChoiceWidget(Choice);})
      .OnSelectionChanged_Lambda([this](TSharedPtr<FChoice> Choice,ESelectInfo::Type){if(!bRefreshing && Choice.IsValid() && Reference.View)Edit(ei::wiki::constructor::selectSpell(*Reference.View,Draft,TCHAR_TO_UTF8(*Choice->Id)));})
      [SNew(STextBlock).Text_Lambda([this]{const auto Choice=SpellBox->GetSelectedItem();return FText::FromString(Choice.IsValid()?Choice->Title:WikiConstructorT("No enchantment"));}).AutoWrapText(true).Font_Lambda([this]{return Font();})]]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[Label("Runes")]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SAssignNew(RuneBox,SComboBox<TSharedPtr<FChoice>>).Tag(TEXT("WikiConstructorRune")).OptionsSource(&RuneOptions).IsEnabled_Lambda([this]{return !RuneOptions.IsEmpty();}).Method(EPopupMethod::UseCurrentWindow)
      .OnGenerateWidget_Lambda([this](TSharedPtr<FChoice> Choice){return ChoiceWidget(Choice);})
      [SNew(STextBlock).Text_Lambda([this]{const auto Choice=RuneBox->GetSelectedItem();return FText::FromString(Choice.IsValid()?Choice->Title:WikiConstructorT("No compatible runes"));}).AutoWrapText(true).Font_Lambda([this]{return Font();})]]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(STextBlock).Text_Lambda([this]{
      const auto Choice=RuneBox->GetSelectedItem();if(!Reference.View || !Choice.IsValid())return FText::GetEmpty();
      const auto* Row=ei::spells::modRow(*Reference.View->db,TCHAR_TO_UTF8(*Choice->Id));if(!Row)return FText::GetEmpty();
      return FText::FromString(WikiConstructorT("Stamina cost")+TEXT(": ")+WikiConstructorNumber(ei::Database::number(*Row,"mana"))+TEXT("\n")+WikiConstructorT("Complexity")+TEXT(": ")+WikiConstructorNumber(ei::Database::number(*Row,"complex")));
     }).AutoWrapText(true).Font_Lambda([this]{return Font(16);}).ColorAndOpacity(WikiConstructorInk)]
     +SVerticalBox::Slot().AutoHeight().Padding(4)
     [SNew(SHorizontalBox)
      +SHorizontalBox::Slot().FillWidth(1)[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(TEXT("WikiConstructorAddRune")).IsEnabled_Lambda([this]{const auto Choice=RuneBox->GetSelectedItem();return Choice.IsValid() && Choice->Enabled;})
       .OnClicked_Lambda([this]{const auto Choice=RuneBox->GetSelectedItem();if(Choice.IsValid() && Reference.View)Edit(ei::wiki::constructor::addRune(*Reference.View,Draft,TCHAR_TO_UTF8(*Choice->Id)));return FReply::Handled();})[Label("Add rune")]]
      +SHorizontalBox::Slot().FillWidth(1).Padding(6,0)[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(TEXT("WikiConstructorReset")).IsEnabled_Lambda([this]{return !Snapshot.draftSpell.runes.empty();})
       .OnClicked_Lambda([this]{if(Reference.View)Edit(ei::wiki::constructor::resetRunes(*Reference.View,Draft));return FReply::Handled();})[Label("Reset spell")]]]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(WikiConstructorFormat("Runes: %s / 8",{FString::FromInt(int32(Snapshot.draftSpell.runes.size()))}));}).Font_Lambda([this]{return Font();}).ColorAndOpacity(WikiConstructorGold)]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SAssignNew(Installed,SUniformGridPanel).SlotPadding(FMargin(4))]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(WikiConstructorFormat("Complexity %s / %s · Energy %s / %s",{WikiConstructorNumber(Snapshot.draftSpell.complexity),WikiConstructorNumber(Snapshot.item.slots),WikiConstructorNumber(Snapshot.draftSpell.stamina),WikiConstructorNumber(Snapshot.item.energy)}));})
      .Visibility_Lambda([this]{return Draft.mode==ei::wiki::constructor::Mode::Item && Snapshot.draftSpell.valid?EVisibility::Visible:EVisibility::Collapsed;}).AutoWrapText(true).Font_Lambda([this]{return Font();}).ColorAndOpacity(WikiConstructorInk)]
     +SVerticalBox::Slot().AutoHeight().Padding(4)[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(Snapshot.applicable?WikiConstructorT("This combination fits the item."):WikiConstructorT("The spell must fit the item's complexity and energy limits. Weapons and armour also need a triggered or continuous item rune."));})
      .Visibility_Lambda([this]{return Draft.mode==ei::wiki::constructor::Mode::Item?EVisibility::Visible:EVisibility::Collapsed;}).AutoWrapText(true).Font_Lambda([this]{return Font();}).ColorAndOpacity(WikiConstructorInk)]]]
   +SHorizontalBox::Slot().FillWidth(.52f)[SNew(SScrollBox)+SScrollBox::Slot()[SAssignNew(Comparison,SVerticalBox)]]]]];
}
void SEIWikiConstructor::FillSpells() {
 const FString Previous=SpellBox.IsValid() && SpellBox->GetSelectedItem().IsValid()?SpellBox->GetSelectedItem()->Id:FString();
 SpellChoices.Empty();if(!Reference.View)return;
 if(Draft.mode==ei::wiki::constructor::Mode::Item)SpellChoices.Add(MakeShared<FChoice>(FChoice{{},WikiConstructorT("No enchantment"),true}));
 for(const auto& Choice:SavedSpells) {  // a saved recipe brings its whole rune list (AUD-7999664)
  const FString Title=EIWikiLibraryText::T(TEXT("Saved creations"))  /* PAR-8f3f23f: the library's EN/RU/DE row */+TEXT(" \u00B7 ")+UTF8_TO_TCHAR(Choice.title.c_str());
  if(ei::wiki::search::score(TCHAR_TO_UTF8(*Query),TCHAR_TO_UTF8(*Title))>=0)SpellChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Choice.id.c_str()),Title,true}));
 }
 for(const auto& Choice:ei::wiki::constructor::spells(Pages,*Reference.View))if(ei::wiki::search::score(TCHAR_TO_UTF8(*Query),Choice.title)>=0)
  SpellChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Choice.id.c_str()),UTF8_TO_TCHAR(Choice.title.c_str()),true}));
 if(SpellBox.IsValid()) {
  const bool Prior=bRefreshing;bRefreshing=true;SpellBox->RefreshOptions();
  for(const auto& Choice:SpellChoices)if(Choice->Id==Previous){SpellBox->SetSelectedItem(Choice);break;}bRefreshing=Prior;
 }
}
void SEIWikiConstructor::Edit(ei::wiki::constructor::Result Result) {
 if(Result==ei::wiki::constructor::Result::Applied)++Edits;else ++Refusals;
 Refresh();
}
void SEIWikiConstructor::AddComparison(const char* Label,const FString& Base,const FString& Current) {
 VisibleValues.Add(WikiConstructorT(Label)+TEXT(": ")+Base+TEXT(" | ")+Current);
 auto Cell=[this](const FString& Text){return SNew(STextBlock).Text(FText::FromString(Text)).AutoWrapText(true).Font_Lambda([this]{return Font();}).ColorAndOpacity(WikiConstructorInk);};
 Comparison->AddSlot().AutoHeight().Padding(4)[SNew(SHorizontalBox)
  +SHorizontalBox::Slot().FillWidth(.5f)[Cell(WikiConstructorT(Label))]
  +SHorizontalBox::Slot().FillWidth(.25f).Padding(6,0)[Cell(Base)]
  +SHorizontalBox::Slot().FillWidth(.25f).Padding(6,0)[Cell(Current)]];
}
TSharedRef<SWidget> SEIWikiConstructor::RuneIcon(const FString& Specification) {
 auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data || !EIWikiCampaign::Source(*Data).db)return SNullWidget::NullWidget;
 const auto Key=Data->CampaignRoot()+TEXT("|")+Specification;
 TSharedPtr<FWikiConstructorIcon> Icon=Icons.FindRef(Key);
 if(!Icon.IsValid()) {
  const ei::GameData& WikiGame=EIWikiCampaign::Source(*Data);const auto Look=ei::hud::itemLook(*WikiGame.db,WikiGame.redress.get(),WikiGame.textures.get(),TCHAR_TO_UTF8(*Specification));
  if(Look.texture.empty())return SNullWidget::NullWidget;
  auto Image=WikiGame.loadImage(Look.texture);if(!Image.valid())return SNullWidget::NullWidget;
  // WikiWorkbench.piece_icon flips the original lower-left sprite convention.
  int Width=Image.width,Height=Image.height;
  for(auto& Mip:Image.mips){if(Mip.size()>=size_t(Width)*Height*4)for(int Y=0;Y<Height/2;++Y)for(int X=0;X<Width*4;++X)std::swap(Mip[size_t(Y)*Width*4+X],Mip[size_t(Height-1-Y)*Width*4+X]);Width=FMath::Max(1,Width/2);Height=FMath::Max(1,Height/2);}
  auto* Texture=EIUnreal::MakeTexture(Image,true,true);if(!Texture)return SNullWidget::NullWidget;
  Icon=MakeShared<FWikiConstructorIcon>(Texture);Icons.Add(Key,Icon);
 }
 return SNew(SBox).HAlign(HAlign_Center).VAlign(VAlign_Center)
  .WidthOverride_Lambda([this,Icon]{return FMath::Min(float(Icon->Brush.ImageSize.X),48*ScaleNow())/FMath::Max(.01f,GetCachedGeometry().Scale);})
  .HeightOverride_Lambda([this,Icon]{return FMath::Min(float(Icon->Brush.ImageSize.Y),48*ScaleNow())/FMath::Max(.01f,GetCachedGeometry().Scale);})
  [SNew(SImage).Image_Lambda([Icon]{return &Icon->Brush;})];
}
void SEIWikiConstructor::Refresh() {
 if(!Reference.View || !Comparison.IsValid() || !Installed.IsValid())return;
 bRefreshing=true;Snapshot=ei::wiki::constructor::inspect(*Reference.View,Draft);
 const std::string Key=Draft.mode==ei::wiki::constructor::Mode::Spell?"spell/"+Draft.spell.substr(0,Draft.spell.find('{')):"item/"+ei::gear::itemId(Draft.item).first;ContextChanged.ExecuteIfBound(UTF8_TO_TCHAR(Key.c_str()));
 CachedTitle.Reset();
 if(Draft.mode==ei::wiki::constructor::Mode::Item)CachedTitle=UTF8_TO_TCHAR(ei::wiki::variants::caption(Pages,*Reference.View,Draft.page,Draft.item,TCHAR_TO_UTF8(*EIText::Language())).c_str());
 else {
  const auto Context=ei::wiki::browse::itemContext(*Reference.View->db,"spell:"+Draft.spell);
  const auto Base=Pages.find("spell/"+Draft.spell.substr(0,Draft.spell.find('{')));
  if(Base!=Pages.end()){ei::wiki::Catalog One;One.emplace(Base->first,Base->second);if(ei::wiki::browse::addContext(One,*Reference.View,Context))CachedTitle=UTF8_TO_TCHAR(One.at(Context.key).title.c_str());}
 }
 for(const auto& Choice:MaterialChoices)if(Choice->Id==UTF8_TO_TCHAR(Draft.item.c_str()))MaterialBox->SetSelectedItem(Choice);
 // The exact recipe first (a saved one carries its runes), else the base spell.
 const auto Code=Draft.spell.substr(0,Draft.spell.find('{'));bool Exact=false;
 for(const auto& Choice:SpellChoices)if(Choice->Id==UTF8_TO_TCHAR(Draft.spell.c_str())){SpellBox->SetSelectedItem(Choice);Exact=true;break;}
 if(!Exact)for(const auto& Choice:SpellChoices)if(Choice->Id==UTF8_TO_TCHAR(Code.c_str()))SpellBox->SetSelectedItem(Choice);
 const auto Choices=ei::wiki::constructor::runes(Pages,*Reference.View,Draft);
 for(const auto& Choice:RuneChoices)for(const auto& Current:Choices)if(Choice->Id==UTF8_TO_TCHAR(Current.id.c_str()))Choice->Enabled=Current.enabled;
 const auto Selected=RuneBox->GetSelectedItem();RuneOptions.Reset();for(const auto& Choice:RuneChoices)if(Choice->Enabled)RuneOptions.Add(Choice);RuneBox->RefreshOptions();
 if(Selected.IsValid() && Selected->Enabled)RuneBox->SetSelectedItem(Selected);else {RuneBox->ClearSelection();if(!RuneOptions.IsEmpty())RuneBox->SetSelectedItem(RuneOptions[0]);}
 Installed->ClearChildren();const auto Runes=ei::spells::modsOf(Draft.spell);
 for(int32 Index=0;Index<8;++Index) {
  const bool Present=size_t(Index)<Runes.size();FString Name=WikiConstructorT("Empty rune slot");
  if(Present)Name=UTF8_TO_TCHAR(ei::wiki::browse::runeTitle(*Reference.View,Runes[size_t(Index)]).c_str());
  Installed->AddSlot(Index%4,Index/4)
  [SNew(SBox).WidthOverride_Lambda([this]{return FMath::Max(64.f,float(GetCachedGeometry().GetLocalSize().X)*.48f/4-16);})
   [SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(*FString::Printf(TEXT("WikiConstructorRemove%d"),Index)).IsEnabled(Present)
   .ToolTipText(FText::FromString(Present?WikiConstructorT("Remove")+TEXT(": ")+Name:Name))
   .OnClicked_Lambda([this,Index]{if(Reference.View)Edit(ei::wiki::constructor::removeRune(*Reference.View,Draft,Index));return FReply::Handled();})
   [SNew(SVerticalBox)+SVerticalBox::Slot().AutoHeight()[Present?RuneIcon(TEXT("rune:")+FString(UTF8_TO_TCHAR(Runes[size_t(Index)].c_str()))):SNullWidget::NullWidget]
    +SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(Name)).AutoWrapText(true).Justification(ETextJustify::Center).Font_Lambda([this]{return Font(16);})]]]];
 }
 Comparison->ClearChildren();VisibleValues.Reset();AddComparison("Property",WikiConstructorT("Base"),WikiConstructorT("Draft"));
 auto Row=[this](const char* Label,double Base,double Current){AddComparison(Label,WikiConstructorNumber(Base),WikiConstructorNumber(Current));};
 if(Draft.mode==ei::wiki::constructor::Mode::Item) {
  if(Snapshot.item.weapon)AddComparison("Damage",WikiConstructorNumber(Original.item.minimum)+TEXT("–")+WikiConstructorNumber(Original.item.maximum),WikiConstructorNumber(Snapshot.item.minimum)+TEXT("–")+WikiConstructorNumber(Snapshot.item.maximum));
  if(Snapshot.item.armor) {
   const char* Types[]={"Piercing","Slashing","Crushing","Fire","Acid","Lightning","General"};
   AddComparison("Armor: primary coverage",{},{});for(size_t Type=0;Type<7;++Type)if(std::fabs(Original.item.primary[Type])>.00001 || std::fabs(Snapshot.item.primary[Type])>.00001)Row(Types[Type],Original.item.primary[Type],Snapshot.item.primary[Type]);
   AddComparison("Armor: secondary coverage",{},{});for(size_t Type=0;Type<7;++Type)if(std::fabs(Original.item.secondary[Type])>.00001 || std::fabs(Snapshot.item.secondary[Type])>.00001)Row(Types[Type],Original.item.secondary[Type],Snapshot.item.secondary[Type]);
  }
  Row("Weight",Original.item.weight,Snapshot.item.weight);Row("Durability",Original.item.durability,Snapshot.item.durability);
  Row("Rune slots",Original.item.slots,Snapshot.item.slots);Row("Charge capacity",Original.item.energy,Snapshot.item.energy);Row("Components",Original.components,Snapshot.components);
 }
 if(Original.draftSpell.valid || Snapshot.draftSpell.valid) {
  const auto& Base=Original.draftSpell;const auto& Current=Snapshot.draftSpell;
  const auto SpellRow=[&](const char* Label,double Old,double Value){AddComparison(Label,Base.valid?WikiConstructorNumber(Old):TEXT("—"),Current.valid?WikiConstructorNumber(Value):TEXT("—"));};
  SpellRow("Power",Base.power,Current.power);SpellRow("Stamina cost",Base.stamina,Current.stamina);SpellRow("Complexity",Base.complexity,Current.complexity);
  SpellRow("Range",Base.range,Current.range);SpellRow("Area",Base.area,Current.area);SpellRow("Radius",Base.radius,Current.radius);SpellRow("Duration (ticks)",Base.duration,Current.duration);SpellRow("Targets",Base.targets,Current.targets);
 }
 AddComparison("Base value",WikiConstructorNumber(Original.applicable?Original.value:Original.baseValue),Snapshot.applicable?WikiConstructorNumber(Snapshot.value):TEXT("—"));
 if(Draft.mode==ei::wiki::constructor::Mode::Item)AddComparison("Construction cost",WikiConstructorNumber(Original.applicable?Original.construction:Original.baseConstruction),Snapshot.applicable?WikiConstructorNumber(Snapshot.construction):TEXT("—"));
 bRefreshing=false;
}
bool SEIWikiConstructor::EditingQuery()const{return SpellQuery.IsValid() && (SpellQuery->HasKeyboardFocus() || SpellQuery->HasFocusedDescendants());}
void SEIWikiConstructor::FocusQuery(){if(SpellQuery.IsValid())FSlateApplication::Get().SetKeyboardFocus(SpellQuery,EFocusCause::SetDirectly);}
FReply SEIWikiConstructor::OnKeyDown(const FGeometry&,const FKeyEvent& Event) {
 if(!bUp)return FReply::Unhandled();
 if(Event.GetKey()==EKeys::Tab)return FReply::Unhandled();
 if(Event.GetKey()==EKeys::Escape && !FSlateApplication::Get().AnyMenusVisible()){Cancelled.ExecuteIfBound();return FReply::Handled();}
 return FReply::Handled();
}
void SEIWikiConstructor::ReleaseControls() {
 bUp=false;SetVisibility(EVisibility::Collapsed);
 if(FSlateApplication::IsInitialized() && (HasKeyboardFocus() || HasFocusedDescendants()))FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
 for(const auto& Box:{MaterialBox,SpellBox,RuneBox})if(Box.IsValid()){Box->SetIsOpen(false);Box->ClearItemsSource();}
 ChildSlot[SNullWidget::NullWidget];MaterialBox.Reset();SpellBox.Reset();RuneBox.Reset();SpellQuery.Reset();Comparison.Reset();Installed.Reset();
 MaterialChoices.Empty();SpellChoices.Empty();SavedSpells.clear();RuneChoices.Empty();RuneOptions.Empty();Icons.Empty();Reference.View.reset();Reference.Data.Reset();Pages.clear();CachedTitle.Reset();Snapshot={};Original={};Draft={};VisibleValues.Reset();World.Reset();
}

int32 SEIWikiConstructor::ChoiceIndex(const FName& Control,const FString& Id)const {
 const auto* Choices=Control==TEXT("WikiConstructorMaterial")?&MaterialChoices:Control==TEXT("WikiConstructorSpell")?&SpellChoices:Control==TEXT("WikiConstructorRune")?&RuneOptions:nullptr;
 if(!Choices)return INDEX_NONE;
 for(int32 Index=0;Index<Choices->Num();++Index)if((*Choices)[Index]->Id==Id)return Index;return INDEX_NONE;
}
