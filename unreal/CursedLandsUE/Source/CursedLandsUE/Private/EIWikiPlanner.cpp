#include "EIWikiPlanner.h"
#include "EIUiState.h"
#include "EIWikiCampArt.h"
#include "EIWikiCampaign.h"
#include "EIWikiLibraryText.h"
#include "EIWikiPlannerText.h"
#include "EIWikiBrowseText.h"
#include "EIWikiPlanJson.h"
#include "EIFormats_wikiconstructor.h"
#include "EIFormats_wikipage.h"
#include "EIFormats_shops.h"
#include "Engine/GameViewportClient.h"
#include "EIFormats_wikivariants.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikisearch.h"
#include "EIGameData.h"
#include "EIPortraits.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIFormats_wikipreview.h"
#include "EIFigureComponent.h"
#include "EIUnrealConvert.h"
#include "EIWikiLibraryJson.h"
#include "HAL/FileManager.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/SLeafWidget.h"
#include "Engine/World.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SEditableText.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Text/STextBlock.h"

namespace {
// The planner's own table, then the page's: both come from RemakeText.
FString WikiPlannerT(const char* Key){const FString Own=EIWikiPlannerText::T(UTF8_TO_TCHAR(Key));if(Own!=UTF8_TO_TCHAR(Key))return Own;return UTF8_TO_TCHAR(ei::wiki::page::text(Key,TCHAR_TO_UTF8(*EIText::Language())).c_str());}
FString WikiPlannerNumber(double Number){FString Text=FString::Printf(TEXT("%.3f"),Number);while(Text.EndsWith(TEXT("0")))Text.LeftChopInline(1);if(Text.EndsWith(TEXT(".")))Text.LeftChopInline(1);return Text==TEXT("-0")?TEXT("0"):Text;}
// WikiWorkbench.workshop_theme and WikiCampArt.theme.
const FLinearColor WikiPlannerInk(FColor(0xe8,0xe1,0xc8)),WikiPlannerGold(FColor(223,197,118));
// SSpinBox's value is plain white text; Godot's field takes the planner's ink.
void WikiPlannerSpinInk(const TSharedRef<SWidget>& Widget,bool bInside)
{
 const FString Type=Widget->GetType().ToString();
 const bool bSpin=bInside || Type.StartsWith(TEXT("SSpinBox"));
 if(bSpin && Type==TEXT("STextBlock"))StaticCastSharedRef<STextBlock>(Widget)->SetColorAndOpacity(FSlateColor(WikiPlannerInk));
 if(bSpin && Type==TEXT("SEditableText"))StaticCastSharedRef<SEditableText>(Widget)->SetColorAndOpacity(FSlateColor(WikiPlannerInk));
 if(FChildren* Children=Widget->GetChildren())for(int32 I=0;I<Children->Num();++I)WikiPlannerSpinInk(Children->GetChildAt(I),bSpin);
}
const FSlateBrush* WikiPlannerDark(){static const FSlateRoundedBoxBrush B(FLinearColor(FColor(0x09,0x0d,0x09)),6.f);return &B;}
const float WikiPlannerRowH=29.3f,WikiPlannerRowGap=8.f,WikiPlannerSpinX=100.f,WikiPlannerSpinW=70.f;
const char* const WikiPlannerBody[7]={"helm","plate","leggins","shirt","gloves","pants","boots"};
const FVector2f WikiPlannerBodyAt[7]={FVector2f(0,0),FVector2f(0,150),FVector2f(0,300),FVector2f(300,0),FVector2f(300,100),FVector2f(300,200),FVector2f(300,300)};
FVector2f WikiPlannerSlotAt(const std::string& Slot)
{
 for(int32 I=0;I<7;++I)if(Slot==WikiPlannerBody[I])return FVector2f(200,100)+WikiPlannerBodyAt[I];
 if(Slot.rfind("spell",0)==0)return FVector2f((std::atoi(Slot.c_str()+5)-1)*100.f,500);
 int32 At=0;for(const auto* Name:ei::wiki::plan::Slots){if(Slot==Name)break;++At;}
 return FVector2f(At*100.f,0);
}
// The workshop's pictures, under the slots' buttons: scrolled and clipped with the rest.
class SEIWikiPlanArt:public SLeafWidget
{
public:
 SLATE_BEGIN_ARGS(SEIWikiPlanArt){} SLATE_END_ARGS()
 void Construct(const FArguments&,const SEIWikiPlanner* InOwner){Owner=InOwner;}
 virtual FVector2D ComputeDesiredSize(float)const override{return FVector2D::ZeroVector;}
 virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool)const override{Owner->PaintArt(G,Out,Layer);return Layer+3;}
private:
 const SEIWikiPlanner* Owner=nullptr;
};
}
void SEIWikiPlanner::Construct(const FArguments& Args){Back=Args._OnBack;Article=Args._OnArticle;Craft=Args._OnCraft;Saved=Args._OnSave;Library=Args._OnLibrary;OtherCampaign=Args._OnOtherCampaign;SetVisibility(EVisibility::Collapsed);}
float SEIWikiPlanner::ScaleNow()const{return KNow();}
float SEIWikiPlanner::WindowH()const{const auto& G=GetCachedGeometry();return FMath::Max(1.f,float(G.GetLocalSize().Y*G.Scale)+122.f);}
float SEIWikiPlanner::KNow()const{return FMath::Clamp((WindowH()-28)/900.f,.85f,3.f);}
// WikiEquipment._layout: the 800-unit canvas by the column's width and the window's height.
float SEIWikiPlanner::Unit()const{const auto& G=GetCachedGeometry();const float Column=float(G.GetLocalSize().X*G.Scale)-24-8-340;return FMath::Max(.5f,FMath::Min(Column/800.f,FMath::Max(1.f,(WindowH()-200)/600.f)));}
FVector2f SEIWikiPlanner::CanvasAt()const{const auto& G=GetCachedGeometry();const float Column=float(G.GetLocalSize().X*G.Scale)-24-8-340;return FVector2f((Column-800*Unit())*.5f,Px(9));}
float SEIWikiPlanner::Px(float Value)const{return Value*WindowH()/1080.f;}
int32 SEIWikiPlanner::FontPx(float Value)const{return FMath::Max(8,FMath::RoundToInt(Value));}
FSlateFontInfo SEIWikiPlanner::Font(int32 Size)const{return EIUIFont::Info(FMath::Max(10,FMath::RoundToInt(Size*WindowH()/1080.f/FMath::Max(.01f,GetCachedGeometry().Scale))));}
TSharedRef<SWidget> SEIWikiPlanner::Label(const FString& Text,int32 Px,bool Wrap)const{return SNew(STextBlock).Text(FText::FromString(Text)).AutoWrapText(Wrap).Font_Lambda([this,Px]{return Font(Px);}).ColorAndOpacity(WikiPlannerInk);}
TSharedRef<SWidget> SEIWikiPlanner::ChoiceWidget(Choice Value)const{return Label(Value.IsValid()?Value->Title:FString());}
bool SEIWikiPlanner::Setup(UWorld* W,const ei::wiki::Catalog& Source,ei::wiki::plan::Plan& Plan) {
 ReleaseControls();auto* Data=UEIGameDataSubsystem::Get(W);if(!Data || !Data->IsOpen() || Plan.campaign!=EIWikiReference::Campaign(EIWikiCampaign::Source(*Data)))return false;
 World=W;Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));Reference.View->language=TCHAR_TO_UTF8(*EIText::Language());
 Reference.View->remakeText=[](const std::string& Key){const FString Input=UTF8_TO_TCHAR(Key.c_str());FString Text=EIWikiPlannerText::T(Input);if(Text==Input)Text=EIWikiBrowseText::T(*Input);return std::string(TCHAR_TO_UTF8(*Text));};
 Pages=Source;Model=&Plan;Status.Reset();Filter.Reset();PickerSlot=TEXT("auto");Imports=Refusals=Exports=Adds=Removes=0;bUp=true;bRefreshing=true;
 bPickerOpen=false;bLinkOpen=false;
 FillItems();FillVersions();Build();bRefreshing=false;Refresh(true);SetVisibility(EVisibility::Visible);return true;
}
FString SEIWikiPlanner::SlotTitle(const std::string& Slot)const {
 if(Slot.empty() || Slot=="inventory")return WikiPlannerT("Inventory");if(Slot=="auto")return WikiPlannerT("Auto");
 const auto Type=ei::wiki::plan::slotType(Slot);const std::map<std::string,const char*> Names={{"weapon","Weapons"},{"quick","Belt"},{"helm","Helmets"},{"plate","Chest armour"},{"leggins","Leggings"},{"shirt","Shirts"},{"pants","Trousers"},{"gloves","Gloves"},{"boots","Boots"},{"spell","Spells"}};
 const auto Found=Names.find(Type);FString Text=WikiPlannerT(Found==Names.end()?"Equipment":Found->second);if(Type!=Slot)Text+=TEXT(" ")+FString(UTF8_TO_TCHAR(Slot.substr(Type.size()).c_str()));return Text;
}
FString SEIWikiPlanner::SkillTitle(size_t Index)const {
 auto Text=Reference.View?Reference.View->text(std::string("perk ")+ei::wiki::plan::Skills[Index]):std::string();Text=Text.substr(0,Text.find('\n'));
 const FString Name=FString(UTF8_TO_TCHAR(Text.c_str())).TrimStartAndEnd();if(!Name.IsEmpty())return Name;const char* Names[]={"Melee","Archery","Use/Steal","Elemental magic","Sense magic","Astral magic"};return WikiPlannerT(Names[Index]);
}
FString SEIWikiPlanner::FreeSlotTag(const FString& Kind)const{
 if(!Model)return {};
 for(const auto* Slot:ei::wiki::plan::Slots){
  if(UTF8_TO_TCHAR(ei::wiki::plan::slotType(Slot).c_str())!=Kind)continue;
  bool Taken=false;for(const auto& Row:Model->entries)Taken|=Row.slot.value_or("")==Slot;
  if(!Taken)return TEXT("WikiPlanEquip:")+FString(UTF8_TO_TCHAR(Slot));
 }
 return TEXT("WikiPlanEquip:")+Kind+TEXT("1");
}
void SEIWikiPlanner::RevealControl(const TSharedPtr<SWidget>& Widget){if(Scroll.IsValid() && Widget.IsValid())Scroll->ScrollDescendantIntoView(Widget,false,EDescendantScrollDestination::IntoView);}
void SEIWikiPlanner::ChooseSlot(const FString& Slot){
 // WikiPlanner._choose_slot.
 PickerSlot=Slot;Filter.Reset();bPickerLibrary=false;if(Query.IsValid())Query->SetText(FText::GetEmpty());
 bPickerOpen=true;FillItems();if(Query.IsValid())FSlateApplication::Get().SetKeyboardFocus(Query,EFocusCause::SetDirectly);
}
void SEIWikiPlanner::ClosePicker(){bPickerOpen=false;PickerSlot=TEXT("auto");bPickerLibrary=false;}
const ei::wiki::library::State& SEIWikiPlanner::PickerRecipes(){
 const FString File=EIWikiLibrary::Path();
 const int64 Size=IFileManager::Get().FileSize(*File);
 const FDateTime Stamp=Size>=0?IFileManager::Get().GetTimeStamp(*File):FDateTime::MinValue();
 if(!bPickerLibrary || Size!=PickerLibrarySize || Stamp!=PickerLibraryStamp){
  PickerLibrary=EIWikiLibrary::Read();PickerLibrarySize=Size;PickerLibraryStamp=Stamp;
  bPickerLibrary=PickerLibrary.error==ei::wiki::library::Error::None;  // a busy or damaged read is tried again
 }
 return PickerLibrary;
}
void SEIWikiPlanner::AddSlotButton(SConstraintCanvas& Canvas,const char* Slot){
 const std::string Name=Slot;const FVector2f At=WikiPlannerSlotAt(Name);
 Canvas.AddSlot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this,At]{const float F=Unit(),S=FMath::Max(.01f,GetCachedGeometry().Scale);const FVector2f C=CanvasAt();return FMargin((C.X+At.X*F)/S,(C.Y+At.Y*F)/S,100*F/S,100*F/S);})
 [SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).Tag(*(TEXT("WikiPlanEquip:")+FString(UTF8_TO_TCHAR(Slot)))).ContentPadding(0)
  .OnClicked_Lambda([this,Name]{ChooseSlot(UTF8_TO_TCHAR(Name.c_str()));return FReply::Handled();})[SNew(SSpacer)]];
}
void SEIWikiPlanner::AddNumber(SConstraintCanvas& Canvas,float X,float& Y,const FString& Name,const FString& WidgetTag,int* Value,int Minimum,int Maximum){
 const float RowY=Y;
 // WikiPlanner._number: the name wraps beside the field; the field fills the row.
 const auto Box=[this,X,RowY](float Dx,float Dy,float W,float H){return TAttribute<FMargin>::CreateLambda([this,X,RowY,Dx,Dy,W,H]{const float F=Unit(),S=FMath::Max(.01f,GetCachedGeometry().Scale);const FVector2f C=CanvasAt();return FMargin((C.X+(X+Dx)*F)/S,(C.Y+(RowY+Dy)*F)/S,W*F/S,H*F/S);});};
 const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
 // The label wraps at the 14 px it is laid out at, in that size's own advances.
 const float NameW=float(Measure->Measure(Name,EIUIFont::Info(14)).X);
 const float RowH=NameW>76?36.8f:WikiPlannerRowH;
 Canvas.AddSlot().Alignment(FVector2D::ZeroVector).Offset(Box(0,0,76,RowH))
 [SNew(SBox).VAlign(VAlign_Center)[SNew(STextBlock).Text(FText::FromString(Name)).AutoWrapText(true).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this]{return EIUIFont::Info(FMath::Max(10,FMath::RoundToInt(14*Unit()/FMath::Max(.01f,GetCachedGeometry().Scale))));})]];
 Canvas.AddSlot().Alignment(FVector2D::ZeroVector).Offset(Box(WikiPlannerSpinX,0,WikiPlannerSpinW,RowH))
 [SNew(SSpinBox<int32>).Tag(*WidgetTag).Style(&SpinStyle).MinValue(Minimum).MaxValue(Maximum).MinSliderValue(Minimum).MaxSliderValue(Maximum).Delta(1).Font_Lambda([this]{return EIUIFont::Info(FMath::Max(10,FMath::RoundToInt(14*Unit()/FMath::Max(.01f,GetCachedGeometry().Scale))));}).ToolTipText(FText::FromString(WikiPlannerT("Base values exclude equipment bonuses, perks and temporary effects. Training cost starts from zero skills; crafting totals exclude fixed items and spell purchases.")))
  .Value_Lambda([this,Value]{return Model?*Value:0;}).OnValueChanged_Lambda([this,Value,Minimum,Maximum](int32 Next){if(!bRefreshing && Model){*Value=FMath::Clamp(Next,Minimum,Maximum);Refresh();}})];
 const auto Step=[this,Value,Minimum,Maximum](int32 Delta){return FOnClicked::CreateLambda([this,Value,Minimum,Maximum,Delta]{if(Model){*Value=FMath::Clamp(*Value+Delta,Minimum,Maximum);Refresh();}return FReply::Handled();});};
 Canvas.AddSlot().Alignment(FVector2D::ZeroVector).Offset(Box(WikiPlannerSpinX+WikiPlannerSpinW+2,0,14,RowH*.5f))[SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(0).OnClicked(Step(1))[SNew(SSpacer)]];
 Canvas.AddSlot().Alignment(FVector2D::ZeroVector).Offset(Box(WikiPlannerSpinX+WikiPlannerSpinW+2,RowH*.5f,14,RowH*.5f))[SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(0).OnClicked(Step(-1))[SNew(SSpacer)]];
 Y+=RowH+WikiPlannerRowGap;
}
void SEIWikiPlanner::Build() {
 if(!bSpinStyled){
  // WikiCampArt.theme: the field is the camp's button sprite, without Slate's slider.
  bSpinStyled=true;SpinStyle=FCoreStyle::Get().GetWidgetStyle<FSpinBoxStyle>("SpinBox");
  const FSlateBrush& Field=EIWikiCampArt::Button(World.Get()).Normal;const FSlateNoResource None;
  SpinStyle.SetBackgroundBrush(Field).SetHoveredBackgroundBrush(Field).SetActiveFillBrush(None).SetHoveredFillBrush(None).SetInactiveFillBrush(None).SetArrowsImage(None).SetForegroundColor(FSlateColor(WikiPlannerInk)).SetTextPadding(FMargin(5,2));
 }
 TSharedRef<SConstraintCanvas> Canvas=SNew(SConstraintCanvas);
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const float S=FMath::Max(.01f,G.Scale);return FMargin(0,0,float(G.GetLocalSize().X)-Px(32)/S,(CanvasAt().Y+600*Unit())/S);})[SNew(SEIWikiPlanArt,this)];
 // WikiEquipment: the ready slots, the panels' fields, the board's slots, the spell row.
 for(const auto* Slot:ei::wiki::plan::Slots)AddSlotButton(*Canvas,Slot);
 const auto Heading=[&](float X,float Y,const FString& Text){
  Canvas->AddSlot().Alignment(FVector2D::ZeroVector).AutoSize(true).Offset_Lambda([this,X,Y]{const float F=Unit(),S=FMath::Max(.01f,GetCachedGeometry().Scale);const FVector2f C=CanvasAt();return FMargin((C.X+X*F)/S,(C.Y+Y*F)/S,0,0);})
  [SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this]{return EIUIFont::Info(FMath::Max(10,FMath::RoundToInt(20*Unit()/FMath::Max(.01f,GetCachedGeometry().Scale))));})];
 };
 Heading(16,116,WikiPlannerT("Character"));
 float Y=150;
 const char* Fields[]={"Strength","Dexterity","Intelligence","Earned experience"};int* AttributeValues[]={&Model->strength,&Model->dexterity,&Model->intelligence,&Model->experience};
 const TCHAR* Tags[]={TEXT("WikiPlanStrength"),TEXT("WikiPlanDexterity"),TEXT("WikiPlanIntelligence"),TEXT("WikiPlanExperience")};
 for(int32 Index=0;Index<4;++Index)AddNumber(*Canvas,16,Y,WikiPlannerT(Fields[Index]),Tags[Index],AttributeValues[Index],Index==3?0:1,Index==3?1000000000:100);
 const float PoolsY=Y+4;
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).AutoSize(true).Offset_Lambda([this,PoolsY]{const float F=Unit(),S=FMath::Max(.01f,GetCachedGeometry().Scale);const FVector2f C=CanvasAt();return FMargin((C.X+16*F)/S,(C.Y+PoolsY*F)/S,0,0);})
 [SNew(STextBlock).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this]{return EIUIFont::Info(FMath::Max(10,FMath::RoundToInt(15*Unit()/FMath::Max(.01f,GetCachedGeometry().Scale))));})
  .Text_Lambda([this]{return FText::FromString(WikiPlannerT("Health")+TEXT(": ")+WikiPlannerNumber(Snapshot.health)+TEXT("\n")+WikiPlannerT("Stamina")+TEXT(": ")+WikiPlannerNumber(Snapshot.stamina)+TEXT("\n")+WikiPlannerT("Weight")+TEXT(": ")+WikiPlannerNumber(Snapshot.weight)+TEXT(" / ")+WikiPlannerNumber(double(Snapshot.capacity)));})];
 Heading(616,116,WikiPlannerT("Skills"));
 Y=150;
 for(size_t Index=0;Index<ei::wiki::plan::Skills.size();++Index)AddNumber(*Canvas,616,Y,SkillTitle(Index),TEXT("WikiPlanSkill:")+FString(UTF8_TO_TCHAR(ei::wiki::plan::Skills[Index])),&Model->skills[Index],0,100);
 const float CostY=Y+4;
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).AutoSize(true).Offset_Lambda([this,CostY]{const float F=Unit(),S=FMath::Max(.01f,GetCachedGeometry().Scale);const FVector2f C=CanvasAt();return FMargin((C.X+616*F)/S,(C.Y+CostY*F)/S,0,0);})
 [SNew(STextBlock).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this]{return EIUIFont::Info(FMath::Max(10,FMath::RoundToInt(15*Unit()/FMath::Max(.01f,GetCachedGeometry().Scale))));})
  .Text_Lambda([this]{return FText::FromString(WikiPlannerT("Training cost")+TEXT(": ")+WikiPlannerNumber(double(Snapshot.training)));})];
 // WikiPlanner._selector_frame: the hint, or the picker of the chosen slot.
 auto Picker=SNew(SVerticalBox).Visibility_Lambda([this]{return bPickerOpen?EVisibility::Visible:EVisibility::Collapsed;});
 Picker->AddSlot().AutoHeight().Padding(0,0,0,8)[SNew(STextBlock).ColorAndOpacity(WikiPlannerInk).AutoWrapText(true).Font_Lambda([this]{return Font(16);}).Text_Lambda([this]{return FText::FromString(WikiPlannerT("Choose equipment")+TEXT(" · ")+SlotTitle(TCHAR_TO_UTF8(*PickerSlot)));})];
 Picker->AddSlot().AutoHeight().Padding(0,0,0,8)[SAssignNew(Query,SEditableTextBox).Tag(TEXT("WikiPlanSearch")).HintText(FText::FromString(WikiPlannerT("Search the wiki…"))).ToolTipText(FText::FromString(WikiPlannerT("Search item and spell names. Small spelling mistakes are tolerated."))).Font_Lambda([this]{return Font(16);})
  .OnTextChanged_Lambda([this](const FText& Text){Filter=Text.ToString();FillItems();})];
 Picker->AddSlot().AutoHeight().Padding(0,0,0,8)[SAssignNew(ItemBox,SComboBox<Choice>).Tag(TEXT("WikiPlanItem")).OptionsSource(&ItemChoices).Method(EPopupMethod::UseCurrentWindow)
  .OnGenerateWidget_Lambda([this](Choice Value){return ChoiceWidget(Value);})
  .OnSelectionChanged_Lambda([this](Choice Value,ESelectInfo::Type){if(!bRefreshing && Value.IsValid()){PickerKey=Value->Id;FillVersions();}})
  [SNew(STextBlock).Text_Lambda([this]{const auto Value=ItemBox->GetSelectedItem();return FText::FromString(Value.IsValid()?Value->Title:WikiPlannerT("No matching pages"));}).AutoWrapText(true).Font_Lambda([this]{return Font(16);})]];
 Picker->AddSlot().AutoHeight().Padding(0,0,0,8)[SAssignNew(VersionBox,SComboBox<Choice>).Tag(TEXT("WikiPlanVersion")).OptionsSource(&VersionChoices).Method(EPopupMethod::UseCurrentWindow)
  .Visibility_Lambda([this]{return VersionChoices.Num()>1?EVisibility::Visible:EVisibility::Collapsed;})
  .OnGenerateWidget_Lambda([this](Choice Value){return ChoiceWidget(Value);})
  [SNew(STextBlock).Text_Lambda([this]{const auto Value=VersionBox->GetSelectedItem();return FText::FromString(Value.IsValid()?Value->Title:FString());}).AutoWrapText(true).Font_Lambda([this]{return Font(16);})]];
 const auto CampButton=[this](const FString& Text,const TCHAR* WidgetTag,TFunction<void()> Do,TAttribute<bool> Enabled=true,int32 Size=16)
 {
  return SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).ContentPadding(FMargin(-1.f,0.f)).Tag(WidgetTag).IsEnabled(Enabled).HAlign(HAlign_Center).VAlign(VAlign_Center)
   .OnClicked_Lambda([Do]{Do();return FReply::Handled();})[SNew(STextBlock).Text(FText::FromString(Text)).AutoWrapText(false).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this,Size]{return Font(Size);})];
 };
 Picker->AddSlot().AutoHeight().Padding(0,0,0,6)[SNew(SWrapBox).UseAllottedSize(true)
  +SWrapBox::Slot().Padding(0,0,6,6)[CampButton(WikiPlannerT("Equip"),TEXT("WikiPlanAddPicked"),[this]{AddPicked();},TAttribute<bool>::CreateLambda([this]{const auto Item=ItemBox.IsValid()?ItemBox->GetSelectedItem():Choice();if(!Item.IsValid() || !Model)return false;return Item->Id.StartsWith(TEXT("row:")) || (Model->entries.size()<ei::wiki::plan::Limit && (Item->Id.StartsWith(TEXT("saved:")) || !VersionChoices.IsEmpty()));}))]
  +SWrapBox::Slot().Padding(0,0,6,6)[SNew(SBox).Visibility_Lambda([this]{return Reference.View && (PickerKey.StartsWith(TEXT("spell/")) || ei::wiki::constructor::craftable(*Reference.View,TCHAR_TO_UTF8(*PickerKey)))?EVisibility::Visible:EVisibility::Collapsed;})
   [CampButton(WikiPlannerT("Craft / enchant"),TEXT("WikiPlanCraft"),[this]{const auto Version=VersionBox->GetSelectedItem();const FString SelectedKey=PickerKey,SelectedVersion=Version.IsValid()?Version->Id:FString(),SelectedSlot=PickerSlot;Craft.ExecuteIfBound(SelectedKey,SelectedVersion,SelectedSlot);})]]];
 Picker->AddSlot().AutoHeight()[SNew(SWrapBox).UseAllottedSize(true)
  +SWrapBox::Slot().Padding(0,0,6,6)[CampButton(WikiPlannerT("Move to inventory"),TEXT("WikiPlanToInventory"),[this]{if(Model){for(auto& Row:Model->entries)if(Row.slot.value_or("")==TCHAR_TO_UTF8(*PickerSlot))Row.slot.reset();ClosePicker();Refresh(true);}})]
  +SWrapBox::Slot().Padding(0,0,6,6)[CampButton(WikiPlannerT("Close"),TEXT("WikiPlanPickerClose"),[this]{ClosePicker();})]];
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const float S=FMath::Max(.01f,G.Scale),W=float(G.GetLocalSize().X)*S-24-8;return FMargin((W-320+16)/S,(CanvasAt().Y+16)/S,(320-32)/S,(600*Unit()-32)/S);})
 [SNew(SVerticalBox)
  +SVerticalBox::Slot().AutoHeight()[SNew(STextBlock).Text(FText::FromString(WikiPlannerT("Choose an equipment slot to see items, spells and saved recipes here."))).AutoWrapText(true).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this]{return Font(16);}).Visibility_Lambda([this]{return bPickerOpen?EVisibility::Collapsed:EVisibility::Visible;})]
  +SVerticalBox::Slot().AutoHeight()[Picker]];
 ChildSlot[SNew(SBorder).BorderImage(WikiPlannerDark()).Padding_Lambda([this]{const float P=12/FMath::Max(.01f,GetCachedGeometry().Scale);return FMargin(P);})
 [SNew(SVerticalBox)
  // WikiPanel._actions: Copy link, Save locally, Saved creations, Import build.
  +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,12)[SNew(SBox).HeightOverride_Lambda([this]{return FMath::RoundToFloat(34*KNow())/FMath::Max(.01f,GetCachedGeometry().Scale);})[SNew(SHorizontalBox)
   +SHorizontalBox::Slot().AutoWidth().Padding(0,0,12,0)[CampButton(WikiPlannerT("Copy link"),TEXT("WikiPlanCopy"),[this]{CopyLink();},true,19)]
   +SHorizontalBox::Slot().AutoWidth().Padding(0,0,12,0)[CampButton(EIWikiLibraryText::T(TEXT("Save locally")),TEXT("WikiPlanSave"),[this]{Saved.ExecuteIfBound();},true,19)]
   +SHorizontalBox::Slot().AutoWidth().Padding(0,0,12,0)[CampButton(EIWikiLibraryText::T(TEXT("Saved creations")),TEXT("WikiLibraryOpen"),[this]{Library.ExecuteIfBound();},true,19)]
   +SHorizontalBox::Slot().AutoWidth()[CampButton(WikiPlannerT("Import build"),TEXT("WikiPlanImport"),[this]{if(!bLinkOpen){bLinkOpen=true;if(Link.IsValid())FSlateApplication::Get().SetKeyboardFocus(Link,EFocusCause::SetDirectly);}else Import();},true,19)]]]
  +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,6)[SNew(STextBlock).Tag(TEXT("WikiPlanStatus")).Visibility_Lambda([this]{return Status.IsEmpty()?EVisibility::Collapsed:EVisibility::Visible;}).Text_Lambda([this]{return FText::FromString(Status);}).AutoWrapText(true).Font_Lambda([this]{return Font(15);}).ColorAndOpacity(WikiPlannerGold)]
  +SVerticalBox::Slot().AutoHeight().Padding(0,0,0,6)[SAssignNew(Link,SEditableTextBox).Tag(TEXT("WikiPlanLink")).Visibility_Lambda([this]{return bLinkOpen?EVisibility::Visible:EVisibility::Collapsed;}).Font_Lambda([this]{return Font(16);}).HintText(FText::FromString(WikiPlannerT("Paste a build link and press Enter"))).ToolTipText(FText::FromString(WikiPlannerT("Paste a build link from this campaign. Invalid links leave your current plan unchanged.")))
   .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type Commit){if(Commit==ETextCommit::OnEnter)Import();})]
  +SVerticalBox::Slot().FillHeight(1)[SAssignNew(Scroll,SScrollBox).Tag(TEXT("WikiPlanScroll"))
   +SScrollBox::Slot().Padding(0,0,0,6)[SNew(STextBlock).Text(FText::FromString(WikiPlannerT("Choose an equipment slot to build your loadout. Adjust attributes and skills beside it."))).AutoWrapText(true).ColorAndOpacity(WikiPlannerInk).Font_Lambda([this]{return Font(14);})]
   +SScrollBox::Slot()[SNew(SBox).HeightOverride_Lambda([this]{return (Px(9)+600*Unit())/FMath::Max(.01f,GetCachedGeometry().Scale);}).Clipping(EWidgetClipping::ClipToBounds)[Canvas]]
   +SScrollBox::Slot().Padding(0,14,0,0)[Label(WikiPlannerT("Base values exclude equipment bonuses, perks and temporary effects. Training cost starts from zero skills; crafting totals exclude fixed items and spell purchases."),16)]
   +SScrollBox::Slot().Padding(0,14,0,0)[SNew(STextBlock).Text_Lambda([this]{return FText::FromString(Summary());}).AutoWrapText(true).Font_Lambda([this]{return Font(18);}).ColorAndOpacity(WikiPlannerInk)]
   +SScrollBox::Slot().Padding(0,12,0,0)[SAssignNew(Rows,SVerticalBox)]]]];
 WikiPlannerSpinInk(Canvas,false);
}
void SEIWikiPlanner::PaintArt(const FGeometry& G,FSlateWindowElementList& Out,int32 Layer)const {
 const float Scale=FMath::Max(.01f,G.Scale),F=Unit();const FVector2f C=CanvasAt();
 UWorld* W=World.Get();
 auto* Self=const_cast<SEIWikiPlanner*>(this);(void)Self;
 const auto Draw=[&](const FBox2f& R,const FSlateBrush* Brush,int32 L,ESlateDrawEffect Effect=ESlateDrawEffect::None,const FLinearColor& Tint=FLinearColor::White){if(Brush)FSlateDrawElement::MakeBox(Out,Layer+L,G.ToPaintGeometry(R.GetSize(),FSlateLayoutTransform(1/Scale,R.Min/Scale)),Brush,Effect,Tint);};
 const auto Unit800=[&](float X,float Y,float Wd,float Ht){return FBox2f(C+FVector2f(X,Y)*F,C+FVector2f(X+Wd,Y+Ht)*F);};
 Draw(Unit800(0,100,200,400),EIWikiCampArt::Panel(W),0);
 Draw(Unit800(600,100,200,400),EIWikiCampArt::Panel(W),0);
 Draw(Unit800(200,100,400,400),EIWikiCampArt::Sprite(W,"board"),0);
 if(EIUiState::Recording()){const FBox2f DollBoard=Unit800(200,100,400,400);const FVector2f Corner=FVector2f(G.GetAbsolutePosition());EIUiState::WidgetPicture(TEXT("?400x400"),Corner.X+DollBoard.Min.X,Corner.Y+DollBoard.Min.Y,DollBoard.GetSize().X,DollBoard.GetSize().Y,Layer);}
 {
  const float Width=float(G.GetLocalSize().X)*Scale;
  const FBox2f Frame(FVector2f(Width-320,C.Y),FVector2f(Width,C.Y+600*F));
  Draw(Frame,EIWikiCampArt::Panel(W),0);
 }
 // The row sprites, then what each holds.
 HoverTip.Reset();
 FVector2f Pointer(-1,-1);if(FSlateApplication::IsInitialized())Pointer=FVector2f(G.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()))*Scale;
 auto* Data=W?UEIGameDataSubsystem::Get(W):nullptr;
 AEIPortraits* Stage=W?AEIPortraits::Get(W):nullptr;
 const ei::talk::Frame Fit=ei::talk::fitFrame(LastGeomW,LastGeomH);
 TSet<int32> Cells;TArray<FString> Armors,Weapons;
 if(Model)for(const auto& Row:Model->entries){if(!Row.slot.has_value() || Row.key.rfind("item/",0)!=0 || Row.variant.empty())continue;const std::string Kind=Reference.View && Reference.View->db?ei::shops::kind(*Reference.View->db,Row.variant):std::string();if(Kind=="armor")Armors.Add(UTF8_TO_TCHAR(Row.variant.c_str()));else if(Kind=="weapon" && Weapons.IsEmpty())Weapons.Add(UTF8_TO_TCHAR(Row.variant.c_str()));}
 int32 Index=0;
 for(const auto* SlotName:ei::wiki::plan::Slots)
 {
  const std::string Slot=SlotName;const std::string Type=ei::wiki::plan::slotType(Slot);const FVector2f At=WikiPlannerSlotAt(Slot);
  const FBox2f Cell=Unit800(At.X,At.Y,100,100);
  if(Type=="weapon" || Type=="quick" || Type=="spell")Draw(Cell,EIWikiCampArt::Sprite(W,Type.c_str()),0);
  FString SlotTip=WikiPlannerT("Choose equipment")+TEXT(": ")+SlotTitle(Slot);
  if(Model)for(const auto& Row:Model->entries)
  {
   if(Row.slot.value_or("")!=Slot)continue;
   const bool bSpell=Row.key.rfind("spell/",0)==0;
   const std::string Id=bSpell?"spell:"+ei::wiki::plan::spell(Row):Row.variant;
   for(size_t At2=0;At2<Snapshot.rows.size() && At2<Model->entries.size();++At2)if(&Model->entries[At2]==&Row)SlotTip=SlotTitle(Slot)+TEXT(": ")+FString(UTF8_TO_TCHAR(Snapshot.rows[At2].title.c_str()));
   // PAR-4d7ddce: the slots show the browsed campaign's items (wiki_panel.gd sets the planner up in its _source scope).
   const ei::GameData* Browsed=Data && Data->IsOpen()?&EIWikiCampaign::Source(*Data):nullptr;
   if(Stage && Browsed && Browsed->db)
   {
    const FBox2f Inner(Cell.Min+FVector2f(10,10)*F,Cell.Max-FVector2f(10,10)*F);
    const int32 CellId=910+Index;Cells.Add(CellId);
    const FVector2f Point=(Inner.Min-FVector2f(Fit.ox,Fit.oy))/Fit.k,Points=Inner.GetSize()/Fit.k;
    ei::hud::ItemPlace Place=ei::camp::slotPlace(ei::hud::Rect{Point.X,Point.Y,Points.X,Points.Y},false,Fit,true,ei::camp::bagKind(*Browsed->db,Id));
    Place.orthographic=true;Place.view=ei::hud::Rect{Point.X,Point.Y,Points.X,Points.Y};Place.pixels={Inner.Min.X,Inner.Min.Y,Inner.GetSize().X,Inner.GetSize().Y};
    if(UMaterialInstanceDynamic* Material=Stage->ItemView(CellId,EIWikiCampaign::Asset(*Data,UTF8_TO_TCHAR(Id.c_str())),Place,Fit.k))
    {
     SlotBrushes.FindOrAdd(CellId)=FSlateBrush();FSlateBrush& Brush=SlotBrushes[CellId];Brush.SetResourceObject(Material);Brush.ImageSize=FVector2D(Inner.GetSize());
     Draw(Inner,&Brush,1,AEIPortraits::SlateEffect);
    }
   }
   break;
  }
  if(Cell.IsInside(Pointer))HoverTip=SlotTip;
  ++Index;
 }
 if(Stage)Stage->RetainItems(910,950,Cells);
 // The figure: WikiEquipment._doll, the prototype every plan dresses.
 if(Stage && Data && Data->IsOpen())
 {
  const FBox2f Room=Unit800(300,120,200,360);
  const FVector At3(400.f,300.f,6.f);
  const auto Look=ei::wiki::preview::describe(EIWikiCampaign::Source(*Data),ei::wiki::cut::Data{},"creature/human hero");
  if(UMaterialInstanceDynamic* Material=Stage->Board(TEXT("wiki-plan-doll"),EIWikiCampaign::Asset(*Data,UTF8_TO_TCHAR(Look.value.c_str())),EIWikiCampaign::Asset(*Data,UTF8_TO_TCHAR(Look.texture.c_str())),FString(),{},HALF_PI,At3,Fit.k,TEXT("human hero"),0.f,true,&Armors,&Weapons))
  {
   // WikiEquipment._doll: a plain Paperdoll, its height in the view at 30 degrees.
   Stage->FrameBoard(TEXT("wiki-plan-doll"),FIntPoint(FMath::RoundToInt(Room.GetSize().X),FMath::RoundToInt(Room.GetSize().Y)),1.f,true,false);
   DollBrush=FSlateBrush();DollBrush.SetResourceObject(Material);DollBrush.ImageSize=FVector2D(Room.GetSize());
   Draw(Room,&DollBrush,1,AEIPortraits::SlateEffect);
  }
 }
 // SpinBox's arrows beside each field.
 const auto Chevron=[&](const FVector2f& Mid,float Dir){TArray<FVector2f> Points={(Mid+FVector2f(-5,2*Dir))/Scale,(Mid+FVector2f(0,-3*Dir))/Scale,(Mid+FVector2f(5,2*Dir))/Scale};FSlateDrawElement::MakeLines(Out,Layer+1,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,WikiPlannerInk,true,1.5f/Scale);};
 for(const float X:{16.f,616.f})
 {
  float Y=150;
  for(int32 Row=0;Row<(X<100?4:int32(ei::wiki::plan::Skills.size()));++Row)
  {
   const FString Name=X<100?WikiPlannerT(std::array<const char*,4>{"Strength","Dexterity","Intelligence","Earned experience"}[Row]):SkillTitle(size_t(Row));
   const float NameW=float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Name,EIUIFont::Info(14)).X);
   const float RowH=NameW>76?36.8f:WikiPlannerRowH;
   const FVector2f Mid=C+FVector2f(X+WikiPlannerSpinX+WikiPlannerSpinW+9,Y)*F;
   Chevron(Mid+FVector2f(0,RowH*F*.25f),1);Chevron(Mid+FVector2f(0,RowH*F*.75f),-1);
   Y+=RowH+WikiPlannerRowGap;
  }
 }
}
int32 SEIWikiPlanner::OnPaint(const FPaintArgs& Args,const FGeometry& G,const FSlateRect& Cull,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle& Style,bool bParentEnabled)const {
 if(UGameViewportClient* Viewport=World.IsValid()?World->GetGameViewport():nullptr){FVector2D Size(1920,1080);Viewport->GetViewportSize(Size);LastGeomW=float(Size.X);LastGeomH=float(Size.Y);}
 const int32 Top=SCompoundWidget::OnPaint(Args,G,Cull,Out,Layer,Style,bParentEnabled);
 const float Scale=FMath::Max(.01f,G.Scale);const FVector2f Size=FVector2f(G.GetLocalSize())*Scale;
 FVector2f Pointer(-1,-1);if(FSlateApplication::IsInitialized())Pointer=FVector2f(G.AbsoluteToLocal(FSlateApplication::Get().GetCursorPos()))*Scale;
 EITip::Update(Tip,Pointer,HoverTip);
 const auto TipPx=[&](float X,float Y,float W,float H){return G.ToPaintGeometry(FVector2f(W,H),FSlateLayoutTransform(1/Scale,FVector2f(X,Y)/Scale));};
 return EITip::Paint(Out,Top+1,TipPx,Size,Tip);
}
void SEIWikiPlanner::FillItems() {
 if(!Reference.View)return;const bool Before=bRefreshing;bRefreshing=true;const FString Previous=PickerKey;ItemChoices.Empty();
 if(CatalogChoices.IsEmpty())for(const auto& [Key,Page]:Pages){if(!Page.listed || (Key.rfind("item/",0)!=0 && Key.rfind("spell/",0)!=0))continue;
  ei::wiki::plan::Entry Row;Row.key=Key;if(Key.rfind("item/",0)==0)Row.variant=ei::wiki::variants::defaultItem(*Reference.View,ei::wiki::browse::uriDecode(Key.substr(5)));
  FString Name=UTF8_TO_TCHAR(Page.title.c_str());if(Key.rfind("item/",0)==0)Name=UTF8_TO_TCHAR(ei::wiki::variants::caption(Pages,*Reference.View,Key,Row.variant,Reference.View->language).c_str());
  CatalogChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Key.c_str()),Name,UTF8_TO_TCHAR(ei::wiki::plan::entryType(*Reference.View,Pages,Row).c_str()),UTF8_TO_TCHAR(Page.title.c_str())}));
 }
 if(CatalogIndex.size()!=size_t(CatalogChoices.Num()))
 {
  // Row I is CatalogChoices[I]: no kind or listing filter applies to these documents (Index::rebuild).
  std::vector<ei::wiki::search::Document> Documents;Documents.reserve(CatalogChoices.Num());
  for(int32 I=0;I<CatalogChoices.Num();++I)Documents.push_back({std::to_string(I),TCHAR_TO_UTF8(*CatalogChoices[I]->Title),TCHAR_TO_UTF8(*CatalogChoices[I]->SearchAlias),"","","",{},true});
  CatalogIndex.rebuild(std::move(Documents));
 }
 const std::vector<int> Ranks=CatalogIndex.ranks(TCHAR_TO_UTF8(*Filter));
 for(int32 I=0;I<CatalogChoices.Num();++I){const auto& Value=CatalogChoices[I];if(size_t(I)>=Ranks.size() || Ranks[size_t(I)]<0)continue;
  if(PickerSlot!=TEXT("auto") && PickerSlot!=TEXT("inventory") && TCHAR_TO_UTF8(*Value->Type)!=ei::wiki::plan::slotType(TCHAR_TO_UTF8(*PickerSlot)))continue;ItemChoices.Add(Value);}
 ItemChoices.StableSort([](const Choice& A,const Choice& B){return ei::wiki::search::naturalCompare(TCHAR_TO_UTF8(*A->Title),TCHAR_TO_UTF8(*B->Title))<0;});
 // WikiPlanner._filter_picker: what this build holds and the saved recipes come first.
 if(Model && PickerSlot!=TEXT("auto"))
 {
  const std::string Wanted=ei::wiki::plan::slotType(TCHAR_TO_UTF8(*PickerSlot));
  TArray<Choice> First;
  for(size_t At=0;At<Snapshot.rows.size() && At<Model->entries.size();++At)
  {
   if(!Snapshot.rows[At].valid || ei::wiki::plan::entryType(*Reference.View,Pages,Model->entries[At])!=Wanted)continue;
   if(ei::wiki::search::score(TCHAR_TO_UTF8(*Filter),Snapshot.rows[At].title,"")<0)continue;
   First.Add(MakeShared<FChoice>(FChoice{FString::Printf(TEXT("row:%d"),int32(At)),WikiPlannerT("From this build")+TEXT(" · ")+FString(UTF8_TO_TCHAR(Snapshot.rows[At].title.c_str()))}));
  }
  const auto& Library_=PickerRecipes();
  for(const auto& Record:Library_.records)
  {
   if(Record.type=="character" || Record.plan.campaign!=Model->campaign || Record.plan.entries.empty())continue;
   if(ei::wiki::plan::entryType(*Reference.View,Pages,Record.plan.entries[0])!=Wanted || ei::wiki::search::score(TCHAR_TO_UTF8(*Filter),Record.name,"")<0)continue;
   if(!ei::wiki::plan::totals(*Reference.View,Pages,Record.plan).rows[0].valid)continue;
   First.Add(MakeShared<FChoice>(FChoice{TEXT("saved:")+FString(UTF8_TO_TCHAR(Record.id.c_str())),WikiPlannerT("Saved creations")+TEXT(" · ")+FString(UTF8_TO_TCHAR(Record.name.c_str())),{},{},MakeShared<const ei::wiki::plan::Entry>(Record.plan.entries[0])}));
  }
  ItemChoices.Insert(First,0);
 }
 Choice Selected;for(const auto& Value:ItemChoices)if(Value->Id==Previous){Selected=Value;break;}if(!Selected.IsValid()&&!ItemChoices.IsEmpty())Selected=ItemChoices[0];PickerKey=Selected.IsValid()?Selected->Id:FString();
 if(ItemBox.IsValid()){ItemBox->RefreshOptions();ItemBox->SetSelectedItem(Selected);}FillVersions();bRefreshing=Before;
}
void SEIWikiPlanner::FillVersions() {
 if(!Reference.View)return;const bool Before=bRefreshing;bRefreshing=true;VersionChoices.Empty();
 const std::string Key=TCHAR_TO_UTF8(*PickerKey);
 if(Key.rfind("row:",0)==0 || Key.rfind("saved:",0)==0){if(VersionBox.IsValid()){VersionBox->RefreshOptions();VersionBox->ClearSelection();}bRefreshing=Before;return;}
 if(Key.rfind("spell/",0)==0){const auto Code=ei::wiki::browse::uriDecode(Key.substr(6));VersionChoices.Add(MakeShared<FChoice>(FChoice{TEXT("spell:")+FString(UTF8_TO_TCHAR(Code.c_str())),UTF8_TO_TCHAR(Pages.at(Key).title.c_str())}));}
 else if(Key.rfind("item/",0)==0){
  const auto Draft=ei::wiki::constructor::open(*Reference.View,Key);
  if(Draft.mode==ei::wiki::constructor::Mode::Item)for(const auto& Value:ei::wiki::constructor::materials(Pages,*Reference.View,Draft))VersionChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Value.id.c_str()),UTF8_TO_TCHAR(ei::wiki::variants::caption(Pages,*Reference.View,Key,Value.id,Reference.View->language).c_str())}));
  else {const auto Value=ei::wiki::variants::defaultItem(*Reference.View,ei::wiki::browse::uriDecode(Key.substr(5)));VersionChoices.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Value.c_str()),UTF8_TO_TCHAR(ei::wiki::variants::caption(Pages,*Reference.View,Key,Value,Reference.View->language).c_str())}));}
 }
 if(VersionBox.IsValid()){VersionBox->RefreshOptions();VersionBox->SetSelectedItem(VersionChoices.IsEmpty()?Choice():VersionChoices[0]);}bRefreshing=Before;
}
void SEIWikiPlanner::Refresh(bool RebuildRows) {
 if(!Model || !Reference.View)return;bRefreshing=true;Snapshot=ei::wiki::plan::totals(*Reference.View,Pages,*Model);VisibleValues.Empty();
 for(const auto& Value:std::vector<std::pair<const char*,double>>{{"Health",Snapshot.health},{"Stamina",Snapshot.stamina},{"Maximum equipment load",double(Snapshot.capacity)},{"Weight",Snapshot.weight},{"Training cost",double(Snapshot.training)},{"Base value",double(Snapshot.value)},{"Construction cost",double(Snapshot.construction)}})
  VisibleValues.Add(WikiPlannerT(Value.first)+TEXT(": ")+WikiPlannerNumber(Value.second));
 if(RebuildRows)BuildRows();
 for(int32 Index=0;Index<RowControls.Num() && size_t(Index)<Model->entries.size();++Index){const auto& Control=RowControls[Index];const FString Slot=UTF8_TO_TCHAR(Model->entries[size_t(Index)].slot.value_or("").c_str());for(const auto& Value:Control->Options)if(Value->Id==Slot){if(Control->Box->GetSelectedItem()!=Value)Control->Box->SetSelectedItem(Value);break;}}
 if(ItemBox.IsValid())for(const auto& Value:ItemChoices)if(Value->Id==PickerKey){if(ItemBox->GetSelectedItem()!=Value)ItemBox->SetSelectedItem(Value);break;}
 if(VersionBox.IsValid()&&!VersionBox->GetSelectedItem().IsValid()&&!VersionChoices.IsEmpty())VersionBox->SetSelectedItem(VersionChoices[0]);bRefreshing=false;
}
FString SEIWikiPlanner::Summary()const {
 FString Text=WikiPlannerT("Character and costs");for(const auto& Row:VisibleValues)Text+=TEXT("\n")+Row;
 if(Snapshot.weight>Snapshot.capacity)Text+=TEXT("\n\n")+WikiPlannerT("The planned load exceeds this character's capacity.");
 Text+=TEXT("\n\n")+WikiPlannerT("Crafting materials");for(const auto& Material:Snapshot.materials)Text+=TEXT("\n")+FString(UTF8_TO_TCHAR(Material.title.c_str()))+TEXT(" × ")+FString::FromInt(Material.count);return Text;
}
void SEIWikiPlanner::ClearRows(){for(const auto& Row:RowControls)if(Row->Box.IsValid()){Row->Box->SetIsOpen(false);Row->Box->ClearItemsSource();}if(Rows.IsValid())Rows->ClearChildren();RowControls.Empty();}
void SEIWikiPlanner::BuildRows() {
 ClearRows();if(!Rows.IsValid()||!Model||!Reference.View)return;
 if(Model->entries.empty()){Rows->AddSlot().AutoHeight().Padding(4)[Label(WikiPlannerT("Your plan is empty. Open an item or spell and choose Add to plan."),18)];return;}
 for(size_t Index=0;Index<Model->entries.size();++Index){auto Control=MakeShared<FRow>();Control->Options.Add(MakeShared<FChoice>(FChoice{TEXT(""),WikiPlannerT("Inventory")}));
  const auto Type=ei::wiki::plan::entryType(*Reference.View,Pages,Model->entries[Index]);for(const auto* Slot:ei::wiki::plan::Slots)if(ei::wiki::plan::slotType(Slot)==Type)Control->Options.Add(MakeShared<FChoice>(FChoice{UTF8_TO_TCHAR(Slot),SlotTitle(Slot)}));RowControls.Add(Control);
  Rows->AddSlot().AutoHeight().Padding(4,8)[SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush")).BorderBackgroundColor(FLinearColor(FColor(53,46,27))).Padding(6)
   [SNew(SVerticalBox)
    +SVerticalBox::Slot().AutoHeight()[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(*FString::Printf(TEXT("WikiPlanArticle%u"),unsigned(Index))).IsEnabled_Lambda([this,Index]{return Model && Index<Model->entries.size()&&!ei::wiki::plan::articleKey(Pages,Model->entries[Index].key).empty();})
     .OnClicked_Lambda([this,Index]{if(!Model||Index>=Model->entries.size())return FReply::Handled();const auto& Row=Model->entries[Index];FString Specification;
      if(Index>=Snapshot.rows.size()||!Snapshot.rows[Index].valid)Specification=TEXT("wiki:")+FString(UTF8_TO_TCHAR(ei::wiki::plan::articleKey(Pages,Row.key).c_str()));
      else if(Row.key.rfind("spell/",0)==0)Specification=TEXT("spell:")+FString(UTF8_TO_TCHAR(ei::wiki::plan::spell(Row).c_str()));
      else {Specification=UTF8_TO_TCHAR(Row.variant.c_str());const auto Magic=ei::wiki::plan::spell(Row);if(!Magic.empty())Specification+=TEXT("|")+FString(UTF8_TO_TCHAR(Magic.c_str()));}Article.ExecuteIfBound(Specification);return FReply::Handled();})
     [SNew(STextBlock).Text_Lambda([this,Index]{return FText::FromString(Index<Snapshot.rows.size()?FString(UTF8_TO_TCHAR(Snapshot.rows[Index].title.c_str())):FString());}).AutoWrapText(true).Font_Lambda([this]{return Font(18);})]]
    +SVerticalBox::Slot().AutoHeight().Padding(0,4)[SNew(STextBlock).Text_Lambda([this,Index]{return FText::FromString(WikiPlannerT(Index>=Snapshot.rows.size()||!Snapshot.rows[Index].valid?"Unavailable in this campaign or incompatible combination.":Snapshot.rows[Index].ready?"Requirements met":"Needs more knowledge or stamina"));}).AutoWrapText(true).Font_Lambda([this]{return Font(16);}).ColorAndOpacity(WikiPlannerInk)]
    +SVerticalBox::Slot().AutoHeight()[SAssignNew(Control->Box,SComboBox<Choice>).Tag(*FString::Printf(TEXT("WikiPlanSlot%u"),unsigned(Index))).OptionsSource(&Control->Options).Method(EPopupMethod::UseCurrentWindow)
     .OnGenerateWidget_Lambda([this](Choice Value){return ChoiceWidget(Value);})
     .ToolTipText(FText::FromString(WikiPlannerT("Auto chooses the first free compatible slot. Inventory keeps the entry unequipped. Choosing an occupied slot moves its previous entry to inventory.")))
     .OnSelectionChanged_Lambda([this,Index](Choice Value,ESelectInfo::Type){if(!bRefreshing&&Value.IsValid()&&Model&&Reference.View){ei::wiki::plan::assignSlot(*Reference.View,Pages,*Model,int(Index),TCHAR_TO_UTF8(*Value->Id));Refresh();}})
     [SNew(STextBlock).Text_Lambda([this,Index]{return FText::FromString(Model&&Index<Model->entries.size()?SlotTitle(Model->entries[Index].slot.value_or("")):FString());}).AutoWrapText(true).Font_Lambda([this]{return Font(16);})]]
    +SVerticalBox::Slot().AutoHeight().Padding(0,4)[SNew(SHorizontalBox)
     +SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)[Label(WikiPlannerT("Count"),16)]
     +SHorizontalBox::Slot().FillWidth(1).Padding(6,0)[SNew(SSpinBox<int32>).Tag(*FString::Printf(TEXT("WikiPlanCount%u"),unsigned(Index))).MinValue(1).MaxValue(99).MinSliderValue(1).MaxSliderValue(99).Delta(1).Font_Lambda([this]{return Font(16);}).ToolTipText(FText::FromString(WikiPlannerT("Count multiplies weight, value and crafting materials. Valid range: 1–99.")))
      .Value_Lambda([this,Index]{return Model&&Index<Model->entries.size()?Model->entries[Index].count:1;}).OnValueChanged_Lambda([this,Index](int32 Value){if(!bRefreshing&&Model&&Index<Model->entries.size()){Model->entries[Index].count=FMath::Clamp(Value,1,99);Refresh();}})]
     +SHorizontalBox::Slot().AutoWidth()[SNew(SButton).ButtonStyle(&EIWikiCampArt::Button(World.Get())).Tag(*FString::Printf(TEXT("WikiPlanRemove%u"),unsigned(Index))).OnClicked_Lambda([this,Index]{if(Model&&Index<Model->entries.size()){Model->entries.erase(Model->entries.begin()+Index);++Removes;Refresh(true);}return FReply::Handled().SetUserFocus(AsShared());})[Label(WikiPlannerT("Remove"),16)]]]]];
 }
}
void SEIWikiPlanner::AddPicked() {
 if(!Model || !Reference.View || !VersionBox.IsValid() || !ItemBox.IsValid())return;
 // WikiPlanner._equip_selected.
 const auto Item=ItemBox->GetSelectedItem();
 if(Item.IsValid() && Item->Id.StartsWith(TEXT("row:"))){ei::wiki::plan::assignSlot(*Reference.View,Pages,*Model,FCString::Atoi(*Item->Id.Mid(4)),TCHAR_TO_UTF8(*PickerSlot));ClosePicker();Refresh(true);return;}
 if(Item.IsValid() && Item->Id.StartsWith(TEXT("saved:")))
 {
  if(Model->entries.size()>=ei::wiki::plan::Limit)return;
  // _equip_selected: the recipe as listed, not a second library read; a busy or changed library (Unavailable,
  // the record deleted since) closed the picker with nothing equipped and no word (AUD-e573608).
  if(!Item->Saved.IsValid())return;
  Model->entries.push_back(*Item->Saved);ei::wiki::plan::assignSlot(*Reference.View,Pages,*Model,int(Model->entries.size())-1,TCHAR_TO_UTF8(*PickerSlot));
  ClosePicker();Refresh(true);return;
 }
 const auto Selected=VersionBox->GetSelectedItem();if(!Selected.IsValid())return;
 const auto Result=EIWikiPlanJson::Append(*Reference.View,Pages,*Model,Selected->Id,PickerSlot);
 Status=WikiPlannerT(Result==EIWikiPlanJson::AddResult::Added?"Added to your build plan.":Result==EIWikiPlanJson::AddResult::Full?"A plan can contain up to 32 entries.":"This item or spell is unavailable in the current campaign.");if(Result==EIWikiPlanJson::AddResult::Added){++Adds;ClosePicker();Refresh(true);}else ++Refusals;
}
void SEIWikiPlanner::Import() {
 if(Link.IsValid())ImportText(Link->GetText().ToString());
}
void SEIWikiPlanner::ImportText(const FString& Text) {
 if(!Model)return;const auto Parsed=EIWikiPlanJson::Decode(Text);
 if(!Parsed){++Refusals;Status=WikiPlannerT("This build link is invalid or uses an unsupported version.");return;}
 // _import_plan: another campaign's link switches the wiki to it first (AUD-ad6c51e; before: refused). The wiki
 // refuses a campaign that is not installed before any plan changes.
 if(Parsed->campaign!=Model->campaign){
  if(OtherCampaign.IsBound()){OtherCampaign.Execute(UTF8_TO_TCHAR(Parsed->campaign.c_str()),Text);return;}
  ++Refusals;Status=WikiPlannerT("Open this campaign's wiki before importing its build.");return;
 }
 *Model=*Parsed;++Imports;Status=WikiPlannerT("Build plan imported.");bLinkOpen=false;if(Link.IsValid())Link->SetText(FText::GetEmpty());Refresh(true);
}
// AUD-6bd9588: a plan too large for a link gets no link and says so, instead of copying an empty build.
void SEIWikiPlanner::CopyLink()
{
    CopyLink([](const FString& Url) { FPlatformApplicationMisc::ClipboardCopy(*Url); });
}

void SEIWikiPlanner::CopyLink(TFunctionRef<void(const FString&)> Write)
{
    if (!Model || !Link.IsValid()) return;
    const FString Url = EIWikiPlanJson::Url(*Model, EIText::Language());
    if (Url.IsEmpty())
    {
        Status = WikiPlannerT("This build is too large to share as a link.");
        return;
    }
    Write(Url);
    ++Exports;
    Status = WikiPlannerT("Build link copied.");
}
bool SEIWikiPlanner::EditingText()const{return (Query.IsValid()&&(Query->HasKeyboardFocus()||Query->HasFocusedDescendants()))||(Link.IsValid()&&(Link->HasKeyboardFocus()||Link->HasFocusedDescendants()));}
void SEIWikiPlanner::FocusQuery(){if(Query.IsValid())FSlateApplication::Get().SetKeyboardFocus(Query,EFocusCause::SetDirectly);}
void SEIWikiPlanner::Notify(const char* Key){Status=WikiPlannerT(Key);}
FReply SEIWikiPlanner::OnKeyDown(const FGeometry&,const FKeyEvent& Event){if(!bUp)return FReply::Unhandled();if(Event.GetKey()==EKeys::Tab)return FReply::Unhandled();if(Event.GetKey()==EKeys::Escape&&!FSlateApplication::Get().AnyMenusVisible()){Back.ExecuteIfBound();return FReply::Handled();}return FReply::Handled();}
int32 SEIWikiPlanner::ChoiceIndex(const FName& WidgetTag,const FString& Id)const {
 const TArray<Choice>* Options=WidgetTag==TEXT("WikiPlanItem")?&ItemChoices:WidgetTag==TEXT("WikiPlanVersion")?&VersionChoices:nullptr;
 if(!Options){const FString Name=WidgetTag.ToString();if(Name.StartsWith(TEXT("WikiPlanSlot")) && Name.Mid(12).IsNumeric()){const int32 Index=FCString::Atoi(*Name.Mid(12));if(RowControls.IsValidIndex(Index))Options=&RowControls[Index]->Options;}}
 if(!Options)return INDEX_NONE;for(int32 Index=0;Index<Options->Num();++Index)if((*Options)[Index]->Id==Id || (WidgetTag==TEXT("WikiPlanItem") && ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*(*Options)[Index]->Id))==ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Id))))return Index;return INDEX_NONE;
}
void SEIWikiPlanner::ReleaseControls() {
 bUp=false;bRefreshing=true;SetVisibility(EVisibility::Collapsed);if(FSlateApplication::IsInitialized()&&(HasKeyboardFocus()||HasFocusedDescendants()))FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
 ClearRows();for(const auto& Box:{ItemBox,VersionBox})if(Box.IsValid()){Box->SetIsOpen(false);Box->ClearItemsSource();}
 if(AEIPortraits* Stage=World.IsValid()?AEIPortraits::Find(World.Get()):nullptr){Stage->RetainItems(910,950,{});Stage->ReleaseBoard(TEXT("wiki-plan-doll"));}
 SlotBrushes.Empty();Scroll.Reset();bPickerOpen=false;bLinkOpen=false;HoverTip.Reset();
 ChildSlot[SNullWidget::NullWidget];ItemBox.Reset();VersionBox.Reset();Query.Reset();Link.Reset();Rows.Reset();SlotChoices.Empty();ItemChoices.Empty();VersionChoices.Empty();CatalogChoices.Empty();CatalogIndex.rebuild({});
 Model=nullptr;Snapshot={};Reference.View.reset();Reference.Data.Reset();Pages.clear();VisibleValues.Empty();World.Reset();Filter.Reset();PickerKey.Reset();Status.Reset();bRefreshing=false;
}
