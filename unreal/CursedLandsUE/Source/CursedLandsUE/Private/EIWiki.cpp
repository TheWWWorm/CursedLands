#include "EIWiki.h"
#include "EIPlayGameMode.h"
#include "EISaveScreens.h"
#include "EIGamepadRing.h"
#include "EIWikiCampArt.h"
#include "EIPortraits.h"
#include "Engine/TextureRenderTarget2D.h"
#include "EIFigureComponent.h"
#include "EIFormats_camp.h"
#include "EIFormats_talk.h"
#include "EIUnrealConvert.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Texture2D.h"
#include "EIWikiCampaign.h"
#include "EIFormats_wikicut.h"
#include "EIWikiLibraryText.h"
#include "EIWikiLibraryView.h"
#include "EIWikiBrowseText.h"
#include "EIFormats_wikipage.h"
#include "EIOptions.h"
#include "EIUiState.h"
#include "Fonts/FontCache.h"
#include "HAL/PlatformApplicationMisc.h"
#include "EIWikiConstructor.h"
#include "EIWikiConstructorText.h"
#include "EIWikiPlanner.h"
#include "EIWikiPlannerText.h"
#include "EIWikiPlanJson.h"
#include "EIFormats_wikivariants.h"
#include "EIWikiLore.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIMods.h"
#include "EIFormats_tutorial.h"
#include "EIFormats_wikimechanics.h"
#include "EIGameplaySettings.h"
#include "EIPlayerController.h"
#include "EISideQuests.h"
#include "EIText.h"
#include "EITutorial.h"
#include "EIUIFont.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Input/SComboBox.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SConstraintCanvas.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/SNullWidget.h"
#include "Widgets/Layout/SSpacer.h"
#include "Dom/JsonObject.h"
#include "Brushes/SlateRoundedBoxBrush.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/SlateTypes.h"

namespace
{
#include "EIWikiIcons.inl"
// wiki_panel.gd's and wiki_results.gd's colours.
const FLinearColor WikiText(FColor(0xee,0xe8,0xd8)), WikiMuted(FColor(0xb7,0xc4,0xad)), WikiInk(FColor(0x2d,0x39,0x2b)), WikiIntro(FColor(0x5c,0x68,0x52)), WikiOff(FColor(223,223,223,128)), WikiPressedText(FColor::White), WikiIcon(FColor(0x8a,0x69,0x35)), WikiLink(FColor(0x8a,0x4f,0x12));
const FSlateBrush* WikiPanelBrush(){static const FSlateRoundedBoxBrush B(FLinearColor(FColor(0x1d,0x2b,0x23)),8.f,FLinearColor(FColor(0x7a,0x79,0x58)),1.f);return &B;}
const FSlateBrush* WikiPaperBrush(){static const FSlateRoundedBoxBrush B(FLinearColor(FColor(0xf1,0xeb,0xdc)),6.f);return &B;}
const FSlateBrush* WikiRowBrush(bool bOn){static const FSlateRoundedBoxBrush Off(FLinearColor(FColor(0x22,0x30,0x27)),4.f),On(FLinearColor(FColor(0x34,0x45,0x36)),4.f);return bOn?&On:&Off;}
const FSlateBrush* WikiDarkBrush(bool bOn){static const FSlateRoundedBoxBrush Off(FLinearColor(FColor(0x26,0x37,0x2d)),4.f,FLinearColor(FColor(0x52,0x61,0x4b)),1.f),On(FLinearColor(FColor(0x41,0x51,0x3b)),4.f,FLinearColor(FColor(0x52,0x61,0x4b)),1.f);return bOn?&On:&Off;}
const FSlateBrush* WikiPaperButton(bool bOn){static const FSlateRoundedBoxBrush Off(FLinearColor(FColor(0xf6,0xf1,0xe6)),4.f,FLinearColor(FColor(0xba,0xc2,0xa8)),1.f),On(FLinearColor(FColor(0xd6,0xdf,0xc4)),4.f,FLinearColor(FColor(0x7b,0x88,0x6a)),1.f);return bOn?&On:&Off;}
const FButtonStyle* WikiButton(bool bPaper)
{
 auto Make=[](const FSlateBrush* Off,const FSlateBrush* On,const FLinearColor& Text)
 {
  FButtonStyle S;S.SetNormal(*Off).SetHovered(*On).SetPressed(*On).SetDisabled(*Off).SetNormalPadding(FMargin(0)).SetPressedPadding(FMargin(0));
  S.SetNormalForeground(Text).SetHoveredForeground(Text).SetPressedForeground(Text).SetDisabledForeground(WikiOff);
  return S;
 };
 static const FButtonStyle Dark=Make(WikiDarkBrush(false),WikiDarkBrush(true),WikiText),Paper=Make(WikiPaperButton(false),WikiPaperButton(true),WikiInk);
 return bPaper?&Paper:&Dark;
}
const FEditableTextBoxStyle* WikiQueryStyle()
{
 static const FEditableTextBoxStyle Style=[]
 {
  static const FSlateRoundedBoxBrush Box(FLinearColor(FColor(0x26,0x37,0x2d)),4.f,FLinearColor(FColor(0x8d,0x98,0x6e)),1.f);
  FEditableTextBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
  S.SetBackgroundImageNormal(Box).SetBackgroundImageHovered(Box).SetBackgroundImageFocused(Box).SetBackgroundImageReadOnly(Box);
  S.SetBackgroundColor(FLinearColor::White).SetForegroundColor(WikiText).SetFocusedForegroundColor(WikiText).SetReadOnlyForegroundColor(WikiText);
  S.SetPadding(FMargin(6,6));
  return S;
 }();
 return &Style;
}
const FComboBoxStyle* WikiComboStyle()
{
 static const FComboBoxStyle Style=[]
 {
  FComboBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FComboBoxStyle>("ComboBox");
  // The choice keeps Godot's margin inside its box; the page's buttons centre without one.
  static FButtonStyle Inset=*WikiButton(false);Inset.SetNormalPadding(FMargin(8,0)).SetPressedPadding(FMargin(8,0));
  FComboButtonStyle Button=S.ComboButtonStyle;Button.SetButtonStyle(Inset);
  S.SetComboButtonStyle(Button);
  return S;
 }();
 return &Style;
}
// The font's true advance, as Godot lays text out: Slate rounds each glyph's to a pixel, some 3 % wider at reading sizes.
float WikiWidth(const FString& Text,int32 Px){return FSlateApplication::IsInitialized()?float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text,EIUIFont::WikiSans(Px*8)).X)/8.f:Text.Len()*Px*.5f;}
float WikiPitch(int32 Px){return float(FMath::RoundToInt(Px*1.2f));}
// A font's line in Godot: its ascent and descent, each rounded up.
float WikiSansH(int32 Px){return FMath::CeilToFloat(Px*.905273f)+FMath::CeilToFloat(Px*.211914f);}
float WikiSerifH(int32 Px){return FMath::CeilToFloat(Px*.891113f)+FMath::CeilToFloat(Px*.216309f);}
FSlateFontInfo WikiStyleFont(uint8 Style,int32 Px){return Style==1?EIUIFont::WikiBold(Px):Style==2?EIUIFont::WikiSerif(Px):EIUIFont::WikiSans(Px);}
float WikiStyleWidth(const FString& Text,uint8 Style,int32 Px){return FSlateApplication::IsInitialized()?float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text,WikiStyleFont(Style,Px*8)).X)/8.f:Text.Len()*Px*.5f;}
const FSlateBrush* WikiBarBrush(bool bGrabber){static const FSlateRoundedBoxBrush Track(FLinearColor(FColor(111,109,103)),4.f),Grab(FLinearColor(FColor(169,167,164)),4.f);return bGrabber?&Grab:&Track;}
const FSlateBrush* WikiCheckBrush(bool bOn){static const FSlateRoundedBoxBrush Off(FLinearColor(FColor(0xf6,0xf1,0xe6)),4.f,FLinearColor(FColor(0xba,0xc2,0xa8)),1.f),On(FLinearColor(FColor(0xd6,0xdf,0xc4)),4.f,FLinearColor(FColor(0x7b,0x88,0x6a)),1.f);return bOn?&On:&Off;}
const FSlateBrush* WikiToggleBrush(bool bOn,bool bKnob){static const FSlateRoundedBoxBrush PillOn(FLinearColor(FColor(240,240,240)),8.f),PillOff(FLinearColor(FColor(128,126,120)),8.f),KnobOn(FLinearColor(FColor(30,30,30)),6.f),KnobOff(FLinearColor(FColor(190,190,186)),6.f);return bKnob?(bOn?&KnobOn:&KnobOff):(bOn?&PillOn:&PillOff);}
const FSlateBrush* WikiPopupBrush(){static const FSlateRoundedBoxBrush B(FLinearColor(FColor(0xf6,0xf1,0xe6)),10.f);return &B;}
const FSlateBrush* WikiPopupShade(){static const FSlateRoundedBoxBrush B(FLinearColor(0,0,0,.14f),14.f);return &B;}
const FSlateBrush* WikiDisc(){static const FSlateRoundedBoxBrush B(FLinearColor::White,18.f);return &B;}
const FEditableTextBoxStyle* WikiPaperQueryStyle()
{
 static const FEditableTextBoxStyle Style=[]
 {
  FEditableTextBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FEditableTextBoxStyle>("NormalEditableTextBox");
  const FSlateBrush& Box=*WikiPaperButton(false);
  S.SetBackgroundImageNormal(Box).SetBackgroundImageHovered(Box).SetBackgroundImageFocused(*WikiPaperButton(true)).SetBackgroundImageReadOnly(Box);
  S.SetBackgroundColor(FLinearColor::White).SetForegroundColor(WikiInk).SetFocusedForegroundColor(WikiInk).SetReadOnlyForegroundColor(WikiInk);
  S.SetPadding(FMargin(6,6));
  return S;
 }();
 return &Style;
}
const FComboBoxStyle* WikiPaperComboStyle()
{
 static const FComboBoxStyle Style=[]
 {
  FComboBoxStyle S=FCoreStyle::Get().GetWidgetStyle<FComboBoxStyle>("ComboBox");
  static FButtonStyle Inset=*WikiButton(true);Inset.SetNormalPadding(FMargin(8,0)).SetPressedPadding(FMargin(8,0));
  FComboButtonStyle Button=S.ComboButtonStyle;Button.SetButtonStyle(Inset);
  S.SetComboButtonStyle(Button);
  return S;
 }();
 return &Style;
}
// The reading font's lines (Godot's autowrap), for the article and the home page's notes.
TArray<FString> WikiWrap(const FString& Text,float Width,int32 Px)
{
 TArray<FString> Out,Words;Text.ParseIntoArray(Words,TEXT(" "),false);
 FString Line;
 for(const FString& Word:Words)
 {
  const FString Next=Line.IsEmpty()?Word:Line+TEXT(" ")+Word;
  if(!Line.IsEmpty() && WikiWidth(Next,Px)>Width){Out.Add(Line);Line=Word;}
  else Line=Next;
 }
 Out.Add(Line);
 return Out;
}
struct FHomeRoute { const TCHAR* Target; const TCHAR* Label; const TCHAR* Note; };
const FHomeRoute HomeRows[]={
 {TEXT("category/Getting started"),TEXT("Getting started"),TEXT("Short lessons, controls and the full tutorial reference.")},
 {TEXT("guide/recent"),TEXT("Recent hints"),TEXT("Revisit hints encountered in this campaign.")},
 {TEXT("category/Characters"),TEXT("Meet the characters"),TEXT("Read biographies and follow the events that connect the cast.")},
 {TEXT("category/Allods"),TEXT("Discover the allods"),TEXT("Explore the islands, their settlements and their place in the story.")},
 {TEXT("mechanics/planning"),TEXT("Build planner"),TEXT("Plan equipment, training and materials. Keep the entire build in a shareable link.")},
 {TEXT("category/Quests"),TEXT("Follow a quest"),TEXT("Read objectives, hints, locations and authored rewards.")},
 {TEXT("mechanics/armor"),TEXT("Understand combat"),TEXT("Practical answers about damage, protection and accuracy.")},
 {TEXT("cut/overview"),TEXT("Cut content"),TEXT("Models, colours, creatures and equipment that exist in the data but not in the campaign.")}};
}

void SEIWiki::Construct(const FArguments&)
{
 for(const auto& Type:ei::wiki::browse::itemTypes())SubtypeChoices.Add(MakeShared<FString>(UTF8_TO_TCHAR(Type.label)));
 const TWeakPtr<SEIWiki> Weak=StaticCastSharedRef<SEIWiki>(AsShared());
 auto Region=[this](bool bSubtype)
 {
  const auto G=GetCachedGeometry();const float Scale=FMath::Max(.01f,G.Scale);
  const auto F=Layout(FVector2f(G.GetLocalSize())*Scale);const auto& R=bSubtype?F.Subtype:F.Search;
  return FMargin(R.Min.X/Scale,R.Min.Y/Scale,R.GetSize().X/Scale,R.GetSize().Y/Scale);
 };
 TSharedPtr<SConstraintCanvas> Canvas;
 ChildSlot
 [SAssignNew(Canvas,SConstraintCanvas)
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([Region]{return Region(false);})
  [SAssignNew(QueryBox,SEditableTextBox).Style(WikiQueryStyle())
   .Visibility_Lambda([this]{return (Workbench.IsValid() && Workbench->IsUp()) || (Planner.IsValid() && Planner->IsUp())?EVisibility::Collapsed:EVisibility::Visible;})
   .ToolTipText_Lambda([]{return FText::FromString(EIWikiBrowseText::T(TEXT("Search names, materials and locations. Small spelling mistakes are tolerated.")));})
   .Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale))));})
   .OnTextChanged_Lambda([this](const FText& Text){Filter(Text.ToString());})
   .OnTextCommitted_Lambda([this](const FText&,ETextCommit::Type Commit)
   {if(Commit==ETextCommit::OnEnter && !Results.IsEmpty()){Navigate(Results[0]);FSlateApplication::Get().SetKeyboardFocus(AsShared());}})]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const float Scale=FMath::Max(.01f,G.Scale);const auto R=Layout(FVector2f(G.GetLocalSize())*Scale).Category;return FMargin(R.Min.X/Scale,R.Min.Y/Scale,R.GetSize().X/Scale,R.GetSize().Y/Scale);})
  [SAssignNew(CategoryBox,SComboBox<TSharedPtr<FString>>).ComboBoxStyle(WikiComboStyle()).ForegroundColor(FSlateColor(WikiText)).ContentPadding(FMargin(0)).OptionsSource(&CategoryChoices).Method(EPopupMethod::UseCurrentWindow)
   .Visibility_Lambda([this]{return !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp())?EVisibility::Visible:EVisibility::Collapsed;})
   .ToolTipText_Lambda([]{return FText::FromString(EIWikiBrowseText::T(TEXT("Choose which kind of pages to search.")));})
   .OnGenerateWidget_Lambda([this](TSharedPtr<FString> Choice){const auto G=GetCachedGeometry();const int32 Px=FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale)));return SNew(STextBlock).Text(FText::FromString(EIWikiBrowseText::T(**Choice))).Font(EIUIFont::WikiSans(Px));})
   .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Choice,ESelectInfo::Type How){if(How!=ESelectInfo::Direct)CategoryAt(CategoryChoices.IndexOfByKey(Choice));})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiText)).Text_Lambda([this]{return FText::FromString(Categories.IsValidIndex(Category)?EIWikiBrowseText::T(*Categories[Category]):FString());})
    .Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale))));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([Region]{return Region(true);})
  [SAssignNew(SubtypeBox,SComboBox<TSharedPtr<FString>>).ComboBoxStyle(WikiComboStyle()).ForegroundColor(FSlateColor(WikiText)).ContentPadding(FMargin(0)).OptionsSource(&SubtypeChoices).Method(EPopupMethod::UseCurrentWindow)
   .Visibility_Lambda([this]{return Category==6 && !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp())?EVisibility::Visible:EVisibility::Collapsed;})
   .ToolTipText_Lambda([]{return FText::FromString(EIWikiBrowseText::T(TEXT("Filter by armour slot, weapon type or item purpose.")));})
   .OnGenerateWidget_Lambda([this](TSharedPtr<FString> Choice)
   {const auto G=GetCachedGeometry();const int32 Px=FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale)));return SNew(STextBlock).Text(FText::FromString(EIWikiBrowseText::T(**Choice))).Font(EIUIFont::WikiSans(Px));})
   .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Choice,ESelectInfo::Type){SubcategoryAt(SubtypeChoices.IndexOfByKey(Choice));})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiText)).Text_Lambda([this]{return FText::FromString(SubtypeChoices.IsValidIndex(Subtype)?EIWikiBrowseText::T(**SubtypeChoices[Subtype]):FString());})
    .Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale))));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const float Scale=FMath::Max(.01f,G.Scale);const auto R=Layout(FVector2f(G.GetLocalSize())*Scale).Home;return FMargin(R.Min.X/Scale,R.Min.Y/Scale,R.GetSize().X/Scale,R.GetSize().Y/Scale);})
  [SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(0).ToolTipText_Lambda([]{return FText::FromString(EIWikiBrowseText::T(TEXT("Contents")));})
   .OnClicked_Lambda([this]{Home();return FReply::Handled();})
   [SNew(SSpacer)]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const float Scale=FMath::Max(.01f,G.Scale);const auto R=Layout(FVector2f(G.GetLocalSize())*Scale).Reload;return FMargin(R.Min.X/Scale,R.Min.Y/Scale,R.GetSize().X/Scale,R.GetSize().Y/Scale);})
  [SNew(SButton).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(0).ToolTipText_Lambda([]{return FText::FromString(EIWikiBrowseText::T(TEXT("Reload article")));})
   .OnClicked_Lambda([this]{Reload();return FReply::Handled();})
   [SNew(SSpacer)]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const auto F=Layout(FVector2f(G.GetLocalSize())*G.Scale);const auto R=F.WorkbenchOpen;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SNew(SButton).ButtonStyle(WikiButton(true)).ContentPadding(FMargin(0)).HAlign(HAlign_Center).VAlign(VAlign_Center).Tag(TEXT("WikiWorkbenchOpen")).Visibility_Lambda([this]{return CanWorkbench() && !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp())?EVisibility::Visible:EVisibility::Collapsed;})
   .OnClicked_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->OpenWorkbench();return FReply::Handled();})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiInk)).Text_Lambda([this]{return FText::FromString(PageT("Open constructor"));})
    .AutoWrapText(false).Justification(ETextJustify::Center).Font_Lambda([this]{const auto& G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale)));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const auto R=Layout(FVector2f(G.GetLocalSize())*G.Scale).WorkbenchSurface;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SAssignNew(Workbench,SEIWikiConstructor).Tag(TEXT("WikiConstructorSurface"))
   .IsEnabled_Lambda([Weak]{const auto Self=Weak.Pin();return !Self.IsValid() || !Self->LibraryUp();})
   .OnSave_Lambda([Weak](const FString&){if(const auto Self=Weak.Pin())Self->SaveCurrentCreation();})
   .OnCancel_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->CloseWorkbench();})
   .OnCopyLink_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->CopyLink();})
   .OnApplied_Lambda([Weak](const FString& Specification){if(const auto Self=Weak.Pin()){Self->CloseWorkbench();Self->OpenContext(Specification);}})
   .OnContextChanged_Lambda([Weak](const FString& Key){if(const auto Self=Weak.Pin();Self.IsValid() && Key!=Self->PlanCraftKey){Self->PlanCraftSlot.Reset();Self->PlanCraftKey.Reset();}})
   .PlanLabel_Lambda([Weak]{const auto Self=Weak.Pin();return Self.IsValid()?Self->PlanActionText():FText::GetEmpty();})
   .OnPlan_Lambda([Weak](const FString& Specification){if(const auto Self=Weak.Pin())Self->AddPlanSpecification(Specification);})]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const auto R=Layout(FVector2f(G.GetLocalSize())*G.Scale).AddPlanOpen;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SNew(SButton).ButtonStyle(WikiButton(true)).ContentPadding(FMargin(0)).Tag(TEXT("WikiAddToPlan")).HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility_Lambda([this]{return CanAddPlan() && !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp())?EVisibility::Visible:EVisibility::Collapsed;})
   .OnClicked_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->AddCurrentToPlan();return FReply::Handled();})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiInk)).Text_Lambda([this]{return PlanActionText();}).AutoWrapText(false).Justification(ETextJustify::Center).Font_Lambda([this]{const auto& G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale)));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const auto R=Layout(FVector2f(G.GetLocalSize())*G.Scale).PlannerOpen;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SNew(SButton).ButtonStyle(WikiButton(false)).ContentPadding(FMargin(0)).HAlign(HAlign_Center).VAlign(VAlign_Center).Tag(TEXT("WikiPlannerOpen")).Visibility_Lambda([this]{return !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp())?EVisibility::Visible:EVisibility::Collapsed;})
   .OnClicked_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->OpenPlanner();return FReply::Handled();})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiText)).Text_Lambda([]{return FText::FromString(EIWikiPlannerText::T(TEXT("Build planner")));}).AutoWrapText(false).Justification(ETextJustify::Center).Font_Lambda([this]{const auto& G=GetCachedGeometry();const auto F=Layout(FVector2f(G.GetLocalSize())*G.Scale);return EIUIFont::WikiSans(FMath::RoundToInt(16*F.K/FMath::Max(.01f,G.Scale)));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto& G=GetCachedGeometry();const auto F=Layout(FVector2f(G.GetLocalSize())*G.Scale);const FBox2f R(FVector2f(F.Panel.Min.X+18,F.Close.Max.Y+18),F.Panel.Max-FVector2f(18,18));return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SAssignNew(Planner,SEIWikiPlanner).Tag(TEXT("WikiPlannerSurface"))
   .IsEnabled_Lambda([Weak]{const auto Self=Weak.Pin();return !Self.IsValid() || !Self->LibraryUp();})
   .OnSave_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->SaveCurrentCreation();})
   .OnLibrary_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->OpenLibrary();})
   .OnOtherCampaign_Lambda([Weak](const FString& Campaign,const FString& Text){if(const auto Self=Weak.Pin())Self->ImportOtherCampaign(Campaign,Text);})
   .OnBack_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->ClosePlanner();})
   .OnArticle_Lambda([Weak](const FString& Specification){if(const auto Self=Weak.Pin()){Self->ClosePlanner();if(Specification.StartsWith(TEXT("wiki:")))Self->Navigate(Specification.Mid(5));else Self->OpenContext(Specification);}})
   .OnCraft_Lambda([Weak](const FString& Key,const FString& Variant,const FString& Slot){if(const auto Self=Weak.Pin()){Self->ClosePlanner();Self->Navigate(Key,true,Variant);Self->OpenWorkbench();if(Self->Workbench.IsValid() && Self->Workbench->IsUp()){Self->PlanCraftSlot=Slot;Self->PlanCraftKey=FString(UTF8_TO_TCHAR(ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Key)).c_str()));}}})]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const auto R=Layout(FVector2f(G.GetLocalSize())*G.Scale).LibraryOpen;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SNew(SButton).ButtonStyle(WikiButton(false)).ContentPadding(FMargin(0)).Tag(TEXT("WikiLibraryOpen")).Visibility_Lambda([this]{return Planner.IsValid() && Planner->IsUp()?EVisibility::Collapsed:EVisibility::Visible;}).HAlign(HAlign_Center).VAlign(VAlign_Center).OnClicked_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->OpenLibrary();return FReply::Handled();})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiText)).Text(FText::FromString(EIWikiLibraryText::T(TEXT("Saved creations")))).AutoWrapText(false).Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::RoundToInt(16*Layout(FVector2f(G.GetLocalSize())*G.Scale).K/FMath::Max(.01f,G.Scale)));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const auto R=Layout(FVector2f(G.GetLocalSize())*G.Scale).SaveCreationOpen;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SNew(SButton).ButtonStyle(WikiButton(true)).ContentPadding(FMargin(0)).Tag(TEXT("WikiSaveCreation")).HAlign(HAlign_Center).VAlign(VAlign_Center).Visibility_Lambda([this]{return CanAddPlan() && !(Workbench.IsValid()&&Workbench->IsUp()) && !(Planner.IsValid()&&Planner->IsUp()) && !LibraryUp()?EVisibility::Visible:EVisibility::Collapsed;}).OnClicked_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->SaveCurrentCreation();return FReply::Handled();})
   [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiInk)).Text(FText::FromString(EIWikiLibraryText::T(TEXT("Save locally")))).AutoWrapText(false).Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::RoundToInt(16*Layout(FVector2f(G.GetLocalSize())*G.Scale).K/FMath::Max(.01f,G.Scale)));})]]
  +SConstraintCanvas::Slot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const auto F=Layout(FVector2f(G.GetLocalSize())*G.Scale);const auto R=F.ActionStatus;return FMargin(R.Min.X/G.Scale,R.Min.Y/G.Scale,R.GetSize().X/G.Scale,R.GetSize().Y/G.Scale);})
  [SNew(STextBlock).Tag(TEXT("WikiCreationStatus")).Visibility_Lambda([this]{return !CreationStatus.IsEmpty() && !(Workbench.IsValid()&&Workbench->IsUp()) && !(Planner.IsValid()&&Planner->IsUp()) && !LibraryUp()?EVisibility::Visible:EVisibility::Collapsed;}).ColorAndOpacity(FSlateColor(WikiInk)).Text_Lambda([this]{return FText::FromString(CreationStatus);}).AutoWrapText(true).Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::RoundToInt(13*Layout(FVector2f(G.GetLocalSize())*G.Scale).K/FMath::Max(.01f,G.Scale)));})]
  // AcceptDialog: over everything the page holds, the version choice and the map's controls too.
  +SConstraintCanvas::Slot().ZOrder(1000).Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();return FMargin(0,0,G.GetLocalSize().X,G.GetLocalSize().Y);})
  [SAssignNew(Library,SEIWikiLibraryView).Tag(TEXT("WikiLibrarySurface")).OnClosed_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->LibraryClosed();}).OnSaved_Lambda([Weak](ei::wiki::library::Record){if(const auto Self=Weak.Pin())Self->CreationSaved();}).OnOpen_Lambda([Weak](ei::wiki::library::Record Record){if(const auto Self=Weak.Pin())Self->LoadCreation(std::move(Record),false);}).OnAdd_Lambda([Weak](ei::wiki::library::Record Record){if(const auto Self=Weak.Pin())Self->LoadCreation(std::move(Record),true);})]];
 // WikiPanel's preview controls, for touch and a controller too; the frame paints them.
 const auto PreviewShown=[this]{return !PageNow.preview.kind.empty() && Current!=TEXT("home") && !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp()) && !LibraryUp();};
 const auto PreviewBox=[this](int32 Index){return TAttribute<FMargin>::CreateLambda([this,Index]{const auto G=GetCachedGeometry();const float Scale=FMath::Max(.01f,G.Scale);const auto F=Layout(FVector2f(G.GetLocalSize())*Scale);const auto& R=Index<0?F.PreviewRoom:F.PreviewControl[Index];return FMargin(R.Min.X/Scale,R.Min.Y/Scale,R.GetSize().X/Scale,R.GetSize().Y/Scale);});};
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset(PreviewBox(-1))
 [SNew(SSpacer).Tag(TEXT("WikiPreviewRoom")).Visibility_Lambda([PreviewShown]{return PreviewShown()?EVisibility::Visible:EVisibility::Collapsed;})
  ];
 struct FPreviewControl {const TCHAR* Tag;const TCHAR* Tip;TFunction<void(SEIWiki&)> Do;};
 const FPreviewControl Controls[]={
  {TEXT("WikiPreviewLeft"),TEXT("Rotate left"),[](SEIWiki& W){W.TurnPreview(-ei::wiki::preview::ButtonTurn);}},
  {TEXT("WikiPreviewRight"),TEXT("Rotate right"),[](SEIWiki& W){W.TurnPreview(ei::wiki::preview::ButtonTurn);}},
  {TEXT("WikiPreviewIn"),TEXT("Zoom in"),[](SEIWiki& W){W.ZoomPreview(ei::wiki::preview::ZoomIn);}},
  {TEXT("WikiPreviewOut"),TEXT("Zoom out"),[](SEIWiki& W){W.ZoomPreview(ei::wiki::preview::ZoomOut);}},
  {TEXT("WikiPreviewReset"),TEXT("Reset view"),[](SEIWiki& W){W.ResetPreview();}}};
 for(int32 Index=0;Index<5;++Index)
 {
  const FString Tip=Controls[Index].Tip;const TFunction<void(SEIWiki&)> Do=Controls[Index].Do;
  Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset(PreviewBox(Index))
  [SNew(SButton).Tag(Controls[Index].Tag).ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("NoBorder")).ContentPadding(0)
   .Visibility_Lambda([this,PreviewShown,Index]{return PreviewShown() && (Index>=2 || PreviewTurns())?EVisibility::Visible:EVisibility::Collapsed;})
   .ToolTipText_Lambda([Tip]{return FText::FromString(EIWikiBrowseText::T(*Tip));})
   .OnClicked_Lambda([Weak,Do]{if(const auto Self=Weak.Pin())Do(*Self);return FReply::Handled();})
   [SNew(SSpacer)]];
 }
 // WikiPanel's Back while the planning page is up: it leaves the page.
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset_Lambda([this]{const auto G=GetCachedGeometry();const float S=FMath::Max(.01f,G.Scale);const auto R=Layout(FVector2f(G.GetLocalSize())*S).Back;return FMargin(R.Min.X/S,R.Min.Y/S,R.GetSize().X/S,R.GetSize().Y/S);})
 [SNew(SButton).Tag(TEXT("WikiPlanBack")).ButtonStyle(WikiButton(false)).ContentPadding(FMargin(0)).HAlign(HAlign_Center).VAlign(VAlign_Center)
  .Visibility_Lambda([this]{return Planner.IsValid() && Planner->IsUp() && !LibraryUp()?EVisibility::Visible:EVisibility::Collapsed;})
  .OnClicked_Lambda([Weak]{if(const auto Self=Weak.Pin())Self->ClosePlanner();return FReply::Handled();})
  [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiText)).Text_Lambda([]{return FText::FromString(EIWikiBrowseText::T(TEXT("Back")));}).AutoWrapText(false).Font_Lambda([this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale))));})]];
 // WikiPanel._versions and _map_search.
 const auto PageBox=[this](bool bVersion){return TAttribute<FMargin>::CreateLambda([this,bVersion]{const auto G=GetCachedGeometry();const float Scale=FMath::Max(.01f,G.Scale);const auto F=Layout(FVector2f(G.GetLocalSize())*Scale);const FBox2f& R=bVersion?F.Version:F.MapSearch;return FMargin(R.Min.X/Scale,R.Min.Y/Scale,R.GetSize().X/Scale,R.GetSize().Y/Scale);});};
 const auto PaperFont=[this]{const auto G=GetCachedGeometry();return EIUIFont::WikiSans(FMath::Max(12,FMath::RoundToInt(Layout(FVector2f(G.GetLocalSize())*G.Scale).ButtonPx/FMath::Max(.01f,G.Scale))));};
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset(PageBox(true))
 [SAssignNew(VersionBox,SComboBox<TSharedPtr<FString>>).Tag(TEXT("WikiVersion")).ComboBoxStyle(WikiPaperComboStyle()).ForegroundColor(FSlateColor(WikiInk)).ContentPadding(FMargin(0)).OptionsSource(&VersionChoices).Method(EPopupMethod::UseCurrentWindow)
  .Visibility_Lambda([this]{return VersionChoices.Num()>1 && Current!=TEXT("home") && !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp())?EVisibility::Visible:EVisibility::Collapsed;})
  .OnGenerateWidget_Lambda([PaperFont](TSharedPtr<FString> Choice){return SNew(STextBlock).Text(FText::FromString(Choice.IsValid()?*Choice:FString())).Font(PaperFont());})
  .OnSelectionChanged_Lambda([this](TSharedPtr<FString> Choice,ESelectInfo::Type How){if(How!=ESelectInfo::Direct && VersionChoices.Contains(Choice))ChooseVersion(VersionIds[VersionChoices.IndexOfByKey(Choice)]);})
  [SNew(STextBlock).ColorAndOpacity(FSlateColor(WikiInk)).Text_Lambda([this]{const auto Shown=VersionBox.IsValid()?VersionBox->GetSelectedItem():TSharedPtr<FString>();return FText::FromString(Shown.IsValid()?*Shown:FString());}).Font_Lambda(PaperFont)]];
 Canvas->AddSlot().Alignment(FVector2D::ZeroVector).Offset(PageBox(false))
 [SAssignNew(MapSearchBox,SEditableTextBox).Tag(TEXT("WikiMapSearch")).Style(WikiPaperQueryStyle())
  .Visibility_Lambda([this]{return PageNow.preview.kind=="map" && Current!=TEXT("home") && !(Workbench.IsValid() && Workbench->IsUp()) && !(Planner.IsValid() && Planner->IsUp()) && !LibraryUp()?EVisibility::Visible:EVisibility::Collapsed;})
  .ToolTipText_Lambda([this]{return FText::FromString(PageT("Filter creature markers by their translated names. Exits and quest markers stay visible."));})
  .Font_Lambda(PaperFont)
  .OnTextChanged_Lambda([this](const FText& Text){SetMapQuery(Text.ToString());})];
 SubtypeBox->SetSelectedItem(SubtypeChoices[0]);
 SetVisibility(EVisibility::Collapsed);
}

void SEIWiki::ReleaseControls()
{
 CatalogFor.Reset();  // AUD-d31534e: the kept catalogue lives no longer than the widget's controls
 if(Library.IsValid())Library->ReleaseControls();
 if(Planner.IsValid())Planner->ReleaseControls();
 if(Workbench.IsValid())Workbench->ReleaseControls();
 if(FSlateApplication::IsInitialized())
 {
  if(HasKeyboardFocus() || HasFocusedDescendants())FSlateApplication::Get().ClearKeyboardFocus(EFocusCause::Cleared);
  if(SubtypeBox.IsValid())SubtypeBox->SetIsOpen(false);
  if(CategoryBox.IsValid())CategoryBox->SetIsOpen(false);
 }
 // The combo/list can outlive its owner through a Slate popup/focus path.
 // Detach its borrowed array before derived members are destroyed.
 if(SubtypeBox.IsValid())SubtypeBox->ClearItemsSource();
 if(CategoryBox.IsValid())CategoryBox->ClearItemsSource();
 ChildSlot[SNullWidget::NullWidget];
 if(VersionBox.IsValid()){VersionBox->SetIsOpen(false);VersionBox->ClearItemsSource();}
 QueryBox.Reset();MapSearchBox.Reset();VersionBox.Reset();SubtypeBox.Reset();CategoryBox.Reset();Workbench.Reset();Planner.Reset();Library.Reset();LibraryPreviousFocus.Reset();CreationStatus.Reset();Plans.clear();PlanCraftSlot.Reset();PlanCraftKey.Reset();ConstructablePages.Reset();
 bUp=false;
}

FString SEIWiki::CatalogIdentity(UEIGameDataSubsystem& Data) const
{
 // WikiPanel.open's _catalog_identity (AUD-d31534e): everything LoadPages reads. The game's data (its generation
 // changes when the folder reopens; the mod mount revision when packages are mounted or applied over a database in
 // place, ModStore.data_revision; the mod settings for their option values), the campaign browsed and the one played
 // (its side quests or the installed ones), the language, the rules and options the pages print, the help key, and
 // the tutorial topics met (the guide pages and the recent hints).
 const std::string ModSettings=ei::modstore::encodeSettings(EIMods::Settings().data());
 FString Id=FString::Printf(TEXT("%p|%llu|%llu|%08x|%s|%s|%s|%s|%d|%d|%s"),World.Get(),(unsigned long long)Data.DataGeneration(),
  (unsigned long long)EIMods::MountRevision(),FCrc::MemCrc32(ModSettings.data(),int32(ModSettings.size())),
  UTF8_TO_TCHAR(EIWikiCampaign::Source(Data).root.c_str()),*EIWikiCampaign::Selected(Data),*Data.CampaignId(),*EIText::Language(),
  UEIGameplaySettings::ArmorFormulaNow(),EIOptions::Get("skill_reset_button"),*AEIPlayerController::OptionKeys(TEXT("tutorial_script")));
 // PAR-4125143: the input device and its bindings, which the guide pages teach.
 {
  const ei::tutorial::Device Device=EITutorial::DeviceFor(World.Get());
  Id+=FString::Printf(TEXT("|dev%d%d%d|%s|%s|%s"),Device.pad,Device.touch,Device.direct,UTF8_TO_TCHAR(Device.stickLeft.c_str()),UTF8_TO_TCHAR(Device.system.c_str()),UTF8_TO_TCHAR(Device.directKeys.c_str()));
 }
 for(const auto& [Topic,Flags]:EITutorial::Progress())
 {
  Id+=TEXT("|");Id+=UTF8_TO_TCHAR(Topic.c_str());
  for(const std::string& Flag:Flags){Id+=TEXT(",");Id+=UTF8_TO_TCHAR(Flag.c_str());}
 }
 return Id;
}

void SEIWiki::LoadPages()
{
 UEIGameDataSubsystem* Data=UEIGameDataSubsystem::Get(World.Get());
 if(!Data || !Data->IsOpen())return;
 // AUD-d31534e: an unchanged catalogue is kept between opens (about 0.3 s of game thread for 1145 pages).
 if(const FString Identity=CatalogIdentity(*Data);Identity!=CatalogFor || Pages.empty())CatalogFor=Identity;
 else{Rebuild();return;}
 ++CatalogBuilds;
 const auto Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));
 Reference.View->remakeText=[](const std::string& Key){return std::string(TCHAR_TO_UTF8(*EIWikiBrowseText::T(UTF8_TO_TCHAR(Key.c_str()))));};
 Pages=ei::wiki::build(*Reference.View,EIWikiCampaign::Selected(*Data)==Data->CampaignId()?EISideQuests::All(World.Get()):EISideQuests::ReadAll(EIWikiCampaign::Source(*Data)));
 EIWikiLore::Append(Pages,EIWikiCampaign::Source(*Data),Reference.Data,[&Reference](const std::string& Key){return Reference.View->text(Key);});
 ei::wiki::appendMechanics(Pages,*Reference.View,{UEIGameplaySettings::ArmorFormulaNow(),TCHAR_TO_UTF8(*EIText::Language())});
 ei::wiki::variants::replaceComputed(Pages,*Reference.View,TCHAR_TO_UTF8(*EIText::Language()));
 // Reading every map's records is the slow part: once per installed campaign, as WikiPanel's catalogs.
 if(const FString CutSource=UTF8_TO_TCHAR(EIWikiCampaign::Source(*Data).root.c_str());CutFor!=CutSource){CutFor=CutSource;CutData=ei::wiki::cut::find(EIWikiCampaign::Source(*Data),Pages);}
 ei::wiki::cut::append(Pages,*Reference.View,CutData);
 ConstructablePages.Reset();for(const auto& [Key,Page]:Pages)if(ei::wiki::constructor::craftable(*Reference.View,Key))ConstructablePages.Add(UTF8_TO_TCHAR(Key.c_str()));
 Categories.Reset();for(const auto& Name:ei::wiki::browse::categories())Categories.Add(UTF8_TO_TCHAR(Name.c_str()));
 {
  // The dropdown keeps its choices across a campaign switch: the same list, new labels at paint.
  if(CategoryChoices.Num()!=Categories.Num()){CategoryChoices.Reset();for(const FString& Name:Categories)CategoryChoices.Add(MakeShared<FString>(Name));if(CategoryBox.IsValid())CategoryBox->RefreshOptions();}
 }
 SearchAliases.clear();
 if(Reference.Data.IsValid())
 {
  const FString Campaign=UTF8_TO_TCHAR(EIWikiReference::Campaign(EIWikiCampaign::Source(*Data)).c_str());
  const auto Records=Reference.Data->GetObjectField(TEXT("campaigns"))->GetObjectField(Campaign);
  for(const auto& [Key,Value]:Records->Values)
  {
   const auto Row=Value->AsObject();
   for(const TCHAR* Field:{TEXT("names"),TEXT("alias_names")})
   {
    const TSharedPtr<FJsonObject>* Names=nullptr;if(!Row->TryGetObjectField(Field,Names))continue;
    for(const auto& [Language,Name]:(*Names)->Values)SearchAliases[TCHAR_TO_UTF8(*Key)].push_back(TCHAR_TO_UTF8(*Name->AsString()));
   }
  }
 }
 for(const std::string& Id:ei::tutorial::guideEntries(EITutorial::Progress(),[this](const std::string& I){return EITutorial::Available(World.Get(),I);}))
 {
  const ei::tutorial::Topic* Topic=ei::tutorial::topic(Id);if(!Topic)continue;
  std::vector<ei::tutorial::ResolvedPage> Resolved;std::string TitleKey;
  for(const auto& P:ei::tutorial::pages(Reference.View->text("tutorial "+Id),TitleKey))Resolved.push_back({Reference.View->text("tutor "+P.headKey),Reference.View->text("tutor "+P.textKey)});
  FString Body;
  for(const auto& B:ei::tutorial::article(Id,Resolved,EITutorial::DeviceFor(World.Get())))
  {
   FString Text=UTF8_TO_TCHAR(B.text.c_str());
   if(B.kind==ei::tutorial::Block::Text)Text=EITutorial::Say(B.text,B.args);
   else if(B.kind!=ei::tutorial::Block::PageHeading && B.kind!=ei::tutorial::Block::PageText)Text=EIWikiBrowseText::T(*Text);
   Body+=Text.Replace(TEXT("%s"),*AEIPlayerController::OptionKeys(TEXT("tutorial_script")))+TEXT("\n\n");
  }
  Pages["guide/"+Id]={"guide/"+Id,"Getting started",TCHAR_TO_UTF8(*EIWikiBrowseText::T(UTF8_TO_TCHAR(Topic->title))),TCHAR_TO_UTF8(*Body),{}};
 }
 ei::wiki::Article HomePage{"home","Game mechanics",TCHAR_TO_UTF8(*EIWikiBrowseText::T(TEXT("Game wiki"))),
  TCHAR_TO_UTF8(*EIWikiBrowseText::T(TEXT("Find the right equipment, understand the rules and prepare for what lies ahead."))),{}};
 for(const auto& Name:ei::wiki::browse::categories())if(Name!="All pages")HomePage.related.push_back("category/"+ei::wiki::browse::uriEncode(Name));
 Pages["home"]=std::move(HomePage);
 // WikiCatalog: Godot's pages, titles and order; what the port built above keeps feeding the search's words.
 {
  static const std::shared_ptr<ei::modjson::Value> LoreData=[]{auto Out=std::make_shared<ei::modjson::Value>();std::string Json;Json=EIWikiLore::JsonText();if(!ei::modjson::parse(Json,*Out))Out->type=ei::modjson::Value::Type::Null;return Out;}();
  const ei::GameData& PageSource=EIWikiCampaign::Source(*Data);
  PageReference=EIWikiReference::Create(PageSource);
  const std::string PageLanguage=TCHAR_TO_UTF8(*EIText::Language());
  PageReference.View->language=PageLanguage;
  PageReference.View->remakeText=[PageLanguage](const std::string& Key){const std::string Own=ei::wiki::page::text(Key,PageLanguage);return Own!=Key?Own:std::string(TCHAR_TO_UTF8(*EIWikiBrowseText::T(UTF8_TO_TCHAR(Key.c_str()))));};
  ei::wiki::page::Options PageOptions;
  PageOptions.language=PageLanguage;
  PageOptions.armorFormula=UEIGameplaySettings::ArmorFormulaNow();
  PageOptions.lore=LoreData->isObject()?LoreData.get():nullptr;
  PageOptions.campaign=EIWikiReference::Campaign(PageSource);
  PageOptions.source=&PageSource;
  PageOptions.sideQuests=EIWikiCampaign::Selected(*Data)==Data->CampaignId()?EISideQuests::All(World.Get()):EISideQuests::ReadAll(PageSource);
  PageOptions.recentHints=ei::tutorial::recent(EITutorial::Progress());
  for(const auto& [HintId,Flags]:EITutorial::Progress())if(ei::tutorial::has(EITutorial::Progress(),HintId))PageOptions.metHints.insert(HintId);
  PageOptions.helpKey=TCHAR_TO_UTF8(*AEIPlayerController::OptionKeys(TEXT("tutorial_script")));
  PageOptions.device=EITutorial::DeviceFor(World.Get());  // the guide pages teach the device in use (PAR-4125143)
  PageOptions.skillResetButton=EIOptions::Get("skill_reset_button")!=0;
  PageModel.rebuild(*PageReference.View,CutData,PageOptions);
  std::set<std::string> Listed(PageModel.ordered().begin(),PageModel.ordered().end());
  for(auto At=Pages.begin();At!=Pages.end();)
  {
   if(!PageModel.has(ei::wiki::page::godotKey(At->first)) && At->first!="home")At=Pages.erase(At);
   else ++At;
  }
  for(const auto& [ModelKey,Entry]:PageModel.entries())
  {
   const std::string PortKey=ei::wiki::page::portKey(ModelKey);
   auto& Row=Pages[PortKey];
   Row.key=PortKey;Row.title=Entry.title;Row.category=Entry.category;Row.listed=Listed.count(ModelKey)!=0;
  }
  Pages["home"].listed=Listed.count("home")!=0;
 }
 // PAR-1e19291: the rows' subtitles (island, map, kind) are searched too, as WikiCatalog's words.
 std::map<std::string,std::string> PortSubtitles;
 for(const auto& [ModelKey,Line]:PageModel.subtitles())PortSubtitles[ei::wiki::page::portKey(ModelKey)]=Line;
 SearchIndex.rebuild(ei::wiki::browse::documents(Pages,*Reference.View,SearchAliases,PortSubtitles),ei::wiki::search::Profile::Web);
 Subtitles.Reset();
 for(const auto& [Key,Line]:PortSubtitles)Subtitles.Add(UTF8_TO_TCHAR(Key.c_str()),UTF8_TO_TCHAR(Line.c_str()));
 // WikiHome.setup: the first craftable sword, the first spell, the first map.
 for(ei::wiki::preview::Descriptor& View:HomeViews)View=ei::wiki::preview::Descriptor();
 for(const auto& Hit:SearchIndex.query("","Items","weapon_sword"))if(ConstructablePages.Contains(UTF8_TO_TCHAR(Hit.key.c_str()))){HomeViews[0]=ei::wiki::preview::describe(EIWikiCampaign::Source(*Data),CutData,Hit.key);break;}
 if(HomeViews[0].kind==ei::wiki::preview::Kind::Item)if(const std::string First=ei::wiki::variants::defaultItem(EIWikiCampaign::Source(*Data),HomeViews[0].value);!First.empty())HomeViews[0].value=First;
 if(const auto Spells=SearchIndex.query("","Spells");!Spells.empty())HomeViews[1]=ei::wiki::preview::describe(EIWikiCampaign::Source(*Data),CutData,Spells[0].key);
 {
  std::string MapKey="map/gz1g";
  if(!Pages.count(MapKey))if(const auto Maps=SearchIndex.query("","Maps");!Maps.empty())MapKey=Maps[0].key;
  HomeViews[2]=ei::wiki::preview::describe(EIWikiCampaign::Source(*Data),CutData,MapKey);
 }
 Rebuild();
}

void SEIWiki::Open(const FString& Key)
{
 if(!FieldFrame.IsValid() && Cast<AEIPlayGameMode>(World.IsValid()?World->GetAuthGameMode():nullptr)){FieldFrame=MakeShared<FEIFrozenFrame>();FEIFrozenFrame::Request(FieldFrame);}
 if (!bUp)
 {
  Visits.clear();SelectedVariants.Reset();Current.Reset();Variant.Reset();Category=0;Subtype=0;Query.Reset();
  if(QueryBox.IsValid())QueryBox->SetText(FText::GetEmpty());
  if(SubtypeBox.IsValid())SubtypeBox->SetSelectedItem(SubtypeChoices[0]);
  // WikiPanel.open: the running game's campaign first.
  if(auto* OwnData=UEIGameDataSubsystem::Get(World.Get());OwnData && OwnData->IsOpen())EIWikiCampaign::Select(*OwnData,OwnData->CampaignId());
  LoadPages();
  if(Pages.empty())return;
  PreviousFocus = FSlateApplication::Get().GetKeyboardFocusedWidget();
  Pause.Acquire(World.Get());
  bUp = true;
  Register();  // shown last: on top for the pad
  if(const auto Esc=EIGamepadRing::SeatEscMenu(World.Get());Esc && Esc->IsUp() && !Esc->IsCovered()){Esc->SetCovered(true);CoveredEsc=Esc;}
  ++Opens;
  Rebuild();
 }
 SetVisibility(EVisibility::Visible);
 // WikiPanel.open starts at the home page; a link then steps from it, so Back returns there.
 if (Current.IsEmpty()) Home();
 if (!Key.IsEmpty() && Pages.count(TCHAR_TO_UTF8(*Key))) Navigate(Key);
 FSlateApplication::Get().SetKeyboardFocus(AsShared(), EFocusCause::SetDirectly);
}

void SEIWiki::Close()
{
 PlanCraftSlot.Reset();PlanCraftKey.Reset();
 if (!bUp) return;
 ReleasePreview();
 if(Library.IsValid())Library->ReleaseControls();
 if(Planner.IsValid())Planner->ReleaseControls();
 if(Workbench.IsValid())Workbench->ReleaseControls();
 if(SubtypeBox.IsValid())SubtypeBox->SetIsOpen(false);
 if(CategoryBox.IsValid())CategoryBox->SetIsOpen(false);
 bUp = false;FieldFrame.Reset();

 SetVisibility(EVisibility::Collapsed);
 Pause.Release(World.Get());
 if (const auto Previous = PreviousFocus.Pin()) FSlateApplication::Get().SetKeyboardFocus(Previous);
 else FSlateApplication::Get().SetAllUserFocusToGameViewport();
 if(const auto Esc=CoveredEsc.Pin()){CoveredEsc.Reset();Esc->SetCovered(false);}
}

void SEIWiki::PadTargets(TArray<FBox2D>& Out) const
{
 // WikiPanel.pad_targets: the controls (the search box, the pickers, Home, Reload, an open overlay's), then the
 // painted buttons and the shown result rows. An overlay or a popup up: its controls alone.
 IEIPadPanel::FocusableTargets(ConstCastSharedRef<SWidget>(AsShared()), Out);
 if(!bUp || LibraryUp() || (Planner.IsValid() && Planner->IsUp()) || (Workbench.IsValid() && Workbench->IsUp()) || !PopupRows.IsEmpty())return;
 const FGeometry& G=GetCachedGeometry();
 const float Scale=G.Scale>0?G.Scale:1.f;
 const FWikiFrame F=Layout(LastSize);
 const auto Add=[&](const FBox2f& B){if(B.GetSize().X<=0 || B.GetSize().Y<=0)return;Out.Add(FBox2D(G.LocalToAbsolute(FVector2D(B.Min/Scale)),G.LocalToAbsolute(FVector2D(B.Max/Scale))));};
 Add(F.Close);
 if(CanBack())Add(F.Back);
 if(CanForward())Add(F.Forward);
 for(int32 I=FMath::Max(0,FMath::FloorToInt(ListScroll/F.Row));I<Results.Num();++I)
 {
  const float Y=F.List.Min.Y+I*F.Row-ListScroll;
  if(Y>F.List.Max.Y)break;
  Add(FBox2f(FVector2f(F.List.Min.X,FMath::Max(Y,F.List.Min.Y)),FVector2f(F.List.Max.X,FMath::Min(Y+F.RowHeight,F.List.Max.Y))));
 }
 if(Current==TEXT("home"))
  for(const FHomeButton& B:HomeButtons(F))
   if(B.Box.Min.Y>=F.Article.Min.Y && B.Box.Max.Y<=F.Article.Max.Y)Add(B.Box);
}

bool SEIWiki::PadPress(const FString& Action, bool bDown)
{
 // WikiPanel.pad_press (phase "down"): cancel closes; actions / items are the history; mod / system scroll.
 if(!bUp)return false;
 const bool bClose=Action==TEXT("cancel") || Action==TEXT("menu");
 const bool bHistory=Action==TEXT("actions") || Action==TEXT("items");
 const bool bScroll=Action==TEXT("mod") || Action==TEXT("system");
 if(!bClose && !bHistory && !bScroll)return false;
 if(!bDown)return true;
 if(bClose)Escape();
 else if(Action==TEXT("actions")){if(CanBack())HistoryStep(-1);}
 else if(Action==TEXT("items")){if(CanForward())HistoryStep(1);}
 else{const float Step=120.f*Layout(LastSize).K;SetArticleScroll(ArticleScroll+(Action==TEXT("system")?Step:-Step));}
 return true;
}

FString SEIWiki::Title(const FString& Key) const
{
 if(Key.StartsWith(TEXT("category/")))
 {
  const std::string Name=ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Key.Mid(9)));
  return EIWikiBrowseText::T(UTF8_TO_TCHAR(Name.c_str()))+TEXT("  (")+FString::FromInt(int32(SearchIndex.query("",Name).size()))+TEXT(")");
 }
 const auto It = Pages.find(TCHAR_TO_UTF8(*Key));
 return It == Pages.end() ? EIWikiBrowseText::T(TEXT("Page unavailable")) : FString(UTF8_TO_TCHAR(It->second.title.c_str()));
}

void SEIWiki::Navigate(const FString& Destination, bool bRemember, const FString& InVariant)
{
 FString Key=Destination,Selected=InVariant;
 // WikiPanel._navigate: the planning page is the planner.
 if(Key==TEXT("mechanics/planning") || Key==TEXT("wiki://mechanics/planning")){OpenPlanner();return;}
 if(Key.StartsWith(TEXT("wiki://")) || Key.Contains(TEXT("?version=")))
 {
  const auto Route=ei::wiki::browse::route(TCHAR_TO_UTF8(*Key));
  Key=UTF8_TO_TCHAR(Route.key.c_str());Selected=UTF8_TO_TCHAR(Route.variant.c_str());
 }
 if(Key.StartsWith(TEXT("category/")))
 {
  const FString Name=UTF8_TO_TCHAR(ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Key.Mid(9))).c_str());
  const int32 Index=Categories.IndexOfByKey(Name);if(Index!=INDEX_NONE){Filter(TEXT(""));CategoryAt(Index);}return;
 }
 if(!Pages.count(TCHAR_TO_UTF8(*Key)))Key=UTF8_TO_TCHAR(ei::wiki::page::portKey(TCHAR_TO_UTF8(*Key)).c_str());
 // WikiCatalog._spell_link: a page a link names may be a constructed spell's.
 if(!Pages.count(TCHAR_TO_UTF8(*Key)) && Key.StartsWith(TEXT("spell/")))
  if(auto* SpellData=UEIGameDataSubsystem::Get(World.Get());SpellData && SpellData->IsOpen() && PageReference.View)
  {
   const std::string Decoded=ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Key.Mid(6)));
   const auto Context=ei::wiki::browse::itemContext(*PageReference.View->db,"spell:"+Decoded);
   if(ei::wiki::browse::addContext(Pages,*PageReference.View,Context)){Key=UTF8_TO_TCHAR(Context.key.c_str());if(Selected.IsEmpty())Selected=TEXT("spell:")+FString(UTF8_TO_TCHAR(Decoded.c_str()));}
  }
 if (!Pages.count(TCHAR_TO_UTF8(*Key))) return;
 // WikiPanel._navigate: a creature's link to a map marks it there. The mark belongs to that history visit (PAR-6515777:
 // before, to the map, so a later visit of the same map from another page cleared it for Back too).
 const bool bMap=Key.StartsWith(TEXT("map/"));
 const std::string Mark=bMap && bRemember && Current.StartsWith(TEXT("creature/")) ? ei::wiki::page::godotKey(TCHAR_TO_UTF8(*Current)) : std::string();
 PopupRows.Reset();PendingPin=INDEX_NONE;
 if(Selected.IsEmpty())if(const auto* Prior=SelectedVariants.Find(Key))Selected=*Prior;
 SelectedVariants.Add(Key,Selected);
 if(auto* PreviewData=UEIGameDataSubsystem::Get(World.Get());PreviewData && PreviewData->IsOpen()){ReleasePreview();PreviewTurn=0;PreviewZoom=1;MapPan=FVector2f::ZeroVector;PreviewFitFrames=3;bPreviewDrag=false;bPreviewFailed=false;}
 const auto* Visit=bRemember?Visits.navigate(TCHAR_TO_UTF8(*Key),TCHAR_TO_UTF8(*Selected),ArticleScroll):Visits.current();
 if(bRemember && Current!=Key)Visits.mark(Mark);  // a variant change of the same page keeps its mark
 MapHighlight=bMap && Visit?FString(UTF8_TO_TCHAR(Visit->highlight.c_str())):FString();
 if(!MapHighlight.IsEmpty())MapKinds[2]=true;  // a marked map shows its creatures, also on Back (wiki_panel.gd:395-397)
 FString RouteKey=UTF8_TO_TCHAR(ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Key)).c_str());int32 RuneAt;if(RouteKey.FindChar(TEXT('{'),RuneAt))RouteKey.LeftInline(RuneAt);if(RouteKey!=PlanCraftKey){PlanCraftSlot.Reset();PlanCraftKey.Reset();}
 CreationStatus.Reset();
 Current = Key;
 Variant=Selected;
 ArticleScroll=Visit?float(Visit->scroll):0;
 LinesFor.Reset();
 ++Selections;
 bPageRemembers=bRemember;
 RefreshPage();
 if (Key.StartsWith(TEXT("guide/")))
 {
  // WikiPanel._navigate: the recent list itself is not a hint that was read.
  if(Key!=TEXT("guide/recent"))ei::tutorial::record(EITutorial::Progress(), TCHAR_TO_UTF8(*Key.Mid(6)), "read");
  EITutorial::Save();
 }
}

// WikiCatalog.page, then what WikiPanel._navigate does with it.
void SEIWiki::RefreshPage()
{
 bGuideShown=true;
 const std::string ModelKey=ei::wiki::page::godotKey(TCHAR_TO_UTF8(*Current));
 std::string Chosen=TCHAR_TO_UTF8(*Variant);
 if(Chosen.rfind("spell:",0)==0)Chosen.clear();
 Chosen=Chosen.substr(0,Chosen.find('@'));
 if(ModelKey.rfind("spell/",0)==0 && ModelKey.find('%')!=std::string::npos)PageModel.addVariant(ei::wiki::browse::uriDecode(ModelKey.substr(6)));
 PageNow=PageModel.page(ModelKey,Chosen);
 std::string Html=PageNow.html;
 const auto H1=Html.find("</h1>");if(H1!=std::string::npos)Html.erase(0,H1+5);
 PageBlocks=ei::wiki::page::parseHtml(Html);
 const auto* Mapped=PageModel.pins(ModelKey);
 PageNow.pins=Mapped?*Mapped:std::vector<ei::wiki::page::Pin>();
 // WikiPanel._navigate: a page opened anew starts with an empty filter; Back and Forward bring its own back.
 if(const FString* Kept=bPageRemembers?nullptr:MapQueryFor.Find(Current))MapQuery=*Kept;else MapQuery.Reset();
 if(bPageRemembers)MapQueryFor.Remove(Current);
 if(MapSearchBox.IsValid() && MapSearchBox->GetText().ToString()!=MapQuery)MapSearchBox->SetText(FText::FromString(MapQuery));
 // The page's preview: what WikiPreview.show_model is given.
 Preview=ei::wiki::preview::Descriptor();
 if(auto* PreviewData=UEIGameDataSubsystem::Get(World.Get());PreviewData && PreviewData->IsOpen())
 {
  const auto& P=PageNow.preview;
  const ei::GameData& PreviewSource=EIWikiCampaign::Source(*PreviewData);
  if(P.kind=="map"){Preview.kind=ei::wiki::preview::Kind::Map;Preview.value=P.value;Preview.width=P.width;Preview.height=P.height;}
  else if(P.kind=="item")
  {
   Preview.kind=ei::wiki::preview::Kind::Item;Preview.value=P.value;
   if(!P.lookModel.empty())Preview.value="look:"+P.lookModel+"|"+P.lookTexture+"||";
   else if(!P.mask.empty())Preview.value="look:|"+P.lookTexture+"|"+P.layer+"|"+P.mask;
  }
  else if(P.kind=="creature")
  {
   if(!P.value.empty())Preview=ei::wiki::preview::describe(PreviewSource,CutData,"creature/"+P.value);
   else{Preview.kind=ei::wiki::preview::Kind::Figure;Preview.value=P.figure;}
   if(!P.figure.empty())Preview.value=P.figure;
   if(!P.texture.empty())Preview.texture=P.texture;
   if(P.skin>=0)Preview.prototype=P.value;
  }
  // WikiScenePreview: the island's "down" figure with its picture, then each game zone's piece on the map's.
  PreviewAllod.Reset();
  if(P.kind=="allod")
  {
   const std::string Id=P.value;
   if(PreviewSource.texts)
   {
    const ei::daylight::Campaign Map=ei::daylight::parseCampaign(ei::text::toUtf8(PreviewSource.texts->read("map.txt"),PreviewSource.codePage));
    if(const auto Row=Map.allods.find(Id);Row!=Map.allods.end() && Row->second.size()>=4)
    {
     PreviewAllod.Add({FString(UTF8_TO_TCHAR(Row->second[3].c_str())),FString(UTF8_TO_TCHAR((Id+"mapg").c_str()))});
     for(const auto& Zone:Map.zones)if(Zone.allod==Id && Zone.type=="game" && !Zone.figure.empty())PreviewAllod.Add({FString(UTF8_TO_TCHAR(Zone.figure.c_str())).ToLower(),FString(UTF8_TO_TCHAR((Id+"map").c_str()))});
     ++PreviewsShown;
    }
   }
  }
  if(Preview.kind!=ei::wiki::preview::Kind::None)++PreviewsShown;
 }
 // WikiPanel._fill_versions.
 VersionChoices.Reset();VersionIds.Reset();
 const auto Choices=PageModel.variantsFor(ModelKey);
 if(Choices.size()>1)
 {
  TSharedPtr<FString> Selected;
  for(const std::string& Id:Choices)
  {
   auto Row=MakeShared<FString>(UTF8_TO_TCHAR(PageModel.versionLabel(ModelKey,Id).c_str()));
   VersionChoices.Add(Row);VersionIds.Add(UTF8_TO_TCHAR(Id.c_str()));
   if(Id==ei::shops::plain(PageNow.variant))Selected=Row;
  }
  if(VersionBox.IsValid()){VersionBox->RefreshOptions();VersionBox->SetSelectedItem(Selected.IsValid()?Selected:VersionChoices[0]);}
 }
 else if(VersionBox.IsValid()){VersionBox->RefreshOptions();VersionBox->ClearSelection();}
 LinesFor.Reset();
}
FString SEIWiki::PageT(const char* English) const
{
 const std::string Lang=TCHAR_TO_UTF8(*EIText::Language());
 return UTF8_TO_TCHAR(ei::wiki::page::text(English,Lang).c_str());
}
FString SEIWiki::BlockText(const std::vector<ei::wiki::page::Run>& Runs) const
{
 FString Out;for(const auto& Run:Runs)Out+=UTF8_TO_TCHAR(Run.text.c_str());return Out;
}
void SEIWiki::ChooseVersion(const FString& Id){if(!Id.IsEmpty())Navigate(Current,true,Id);}
void SEIWiki::SetMapKind(int32 Kind,bool bOn){if(Kind>=0 && Kind<3)MapKinds[Kind]=bOn;}
void SEIWiki::SetMapQuery(const FString& Text)
{
 // WikiPanel: a name to look for turns the creatures on.
 if(MapQuery==Text)return;
 MapQuery=Text;
 if(!Text.TrimStartAndEnd().IsEmpty())MapKinds[2]=true;
 if(!Current.IsEmpty())MapQueryFor.Add(Current,Text);
 if(MapSearchBox.IsValid() && MapSearchBox->GetText().ToString()!=Text)MapSearchBox->SetText(FText::FromString(Text));
}
float SEIWiki::ArticleScrollMax() const
{
 const auto F=Layout(LastSize);
 if(Current==TEXT("home"))return HomeScrollMax(F);  // WikiHome is a ScrollContainer (PAR-59d7bc6)
 return FMath::Max(0.f,FlowHeight-F.Article.GetSize().Y);
}
void SEIWiki::SetArticleScroll(float Value){if(LastSize.X>0)BuildLines(Layout(LastSize));ArticleScroll=FMath::Clamp(Value,0.f,ArticleScrollMax());}
void SEIWiki::SetGuideShown(bool bShown){if(bGuideShown!=bShown){bGuideShown=bShown;LinesFor.Reset();}}
void SEIWiki::FollowLink(const FString& Url){Navigate(Url);}
void SEIWiki::CopyLink()
{
 // WikiPanel._copy_link: the same address the public wiki reads.
 const std::string ModelKey=ei::wiki::page::godotKey(TCHAR_TO_UTF8(*Current));
 const auto Entry=PageModel.entries().find(ModelKey);if(Entry==PageModel.entries().end())return;
 const std::string Lang=TCHAR_TO_UTF8(*EIText::Language());
 auto* Data=UEIGameDataSubsystem::Get(World.Get());
 const std::string Campaign=Data && Data->IsOpen()?EIWikiReference::Campaign(EIWikiCampaign::Source(*Data)):"cursed_lands";
 const bool bSpell=Entry->second.kind=="spell";
 const std::string Key=bSpell?"spell/"+ei::wiki::browse::uriEncode(Entry->second.value.substr(0,Entry->second.value.find('{'))):ModelKey;
 std::string Url="https://cursedlands.wwworm.com/wiki/?lang="+Lang+"&campaign="+Campaign+"&page="+ei::wiki::browse::uriEncode(Key);
 const std::string Chosen=PageNow.variant;
 if(!Chosen.empty())Url+="&version="+ei::wiki::browse::uriEncode(ei::shops::plain(Chosen));
 // With the constructor open the link shares the draft: an item's draft spell and craft=1 (PAR-56b7772: before, no
 // Copy link there, and the article's link after Apply had neither).
 const bool bCrafting=Workbench.IsValid() && Workbench->IsUp();
 const std::string Magic=bSpell?Entry->second.value:(bCrafting?Workbench->DraftState().spell:ei::shops::spellOf(Chosen));
 if(!Magic.empty())
 {
  std::string Runes;for(const std::string& Rune:ei::spells::modsOf(Magic))Runes+=(Runes.empty()?"":";")+Rune;
  Url+="&spell="+ei::wiki::browse::uriEncode(Magic.substr(0,Magic.find('{')))+"&runes="+ei::wiki::browse::uriEncode(Runes);
 }
 if(bCrafting)Url+="&craft=1";
 FPlatformApplicationMisc::ClipboardCopy(UTF8_TO_TCHAR(Url.c_str()));
 LastCopiedLink=UTF8_TO_TCHAR(Url.c_str());
 const FString Copied=PageT("Link copied. Website values use the published game data.");
 if(bCrafting)Workbench->NotifyLocalized(Copied);else CreationStatus=Copied;
}
void SEIWiki::DoAction(const FString& Id)
{
 if(Id==TEXT("link"))CopyLink();
 else if(Id==TEXT("hints"))SetGuideShown(!bGuideShown);
 else if(Id==TEXT("library"))OpenLibrary();
}
void SEIWiki::HistoryStep(int32 Delta)
{
 if(const auto* Visit=Visits.step(Delta,ArticleScroll))Navigate(UTF8_TO_TCHAR(Visit->key.c_str()),false,UTF8_TO_TCHAR(Visit->variant.c_str()));
}

bool SEIWiki::SelectCampaign(const FString& Campaign)
{
 auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data || !Data->IsOpen())return false;
 FString Why;if(!EIWikiCampaign::Select(*Data,Campaign,&Why)){CreationStatus=Why;return false;}
 // _select_campaign: a new catalog, a fresh history, the campaign's home page.
 EIWikiCampArt::Release();CreationStatus.Reset();Visits.clear();Current.Reset();Variant.Reset();Query.Reset();if(QueryBox.IsValid())QueryBox->SetText(FText::GetEmpty());
 Pages.clear();LinesFor.Reset();LoadPages();Rebuild();Home();return true;
}

namespace {
constexpr int32 WikiPreviewCell=900; // AEIPortraits item cell, above the camp's and the HUD's
const TCHAR* const WikiPreviewBoard=TEXT("wiki-preview");
}
bool SEIWiki::OpenScene()
{
 // WikiPreview.load_scene -> WikiScenePreview.show_descriptor: the zone's record in the browsed campaign's map.txt,
 // its .mpr and .mob under that campaign's root.
 auto* Data=UEIGameDataSubsystem::Get(World.Get());
 UGameInstance* Game=World.IsValid()?World->GetGameInstance():nullptr;
 if(!Data || !Data->IsOpen() || !Game)return false;
 const ei::GameData& Source=EIWikiCampaign::Source(*Data);
 if(!Source.texts)return false;
 const ei::daylight::Campaign Map=ei::daylight::parseCampaign(ei::text::toUtf8(Source.texts->read("map.txt"),Source.codePage));
 const ei::daylight::Zone* Zone=Map.zone(PageNow.preview.value);
 if(!Zone)return false;
 if(!Scene)Scene=MakeUnique<FEIWikiScene>();
 FString Error;
 if(Scene->Open(*Game,UTF8_TO_TCHAR(Source.root.c_str()),*Zone,Error))return true;
 UE_LOG(LogTemp,Warning,TEXT("EI wiki: the location scene of %s did not load: %s"),UTF8_TO_TCHAR(Zone->id.c_str()),*Error);
 Scene.Reset();
 return false;
}
void SEIWiki::ReleasePreview() const
{
 PreviewImage.Reset();PreviewImageFor.Reset();HomeImage.Reset();HomeImageFor.Reset();
 Scene.Reset();
 if(AEIPortraits* Stage=AEIPortraits::Find(World.Get())){Stage->RetainItems(WikiPreviewCell,WikiPreviewCell+3,{});Stage->ReleaseBoard(WikiPreviewBoard);}
}
bool SEIWiki::PreviewTurns() const
{
 // CL-536: another campaign's figures turn too, read from its own archives (PreviewAsset), as Godot's
 // wiki_panel.gd _preview.show_model builds them inside the browsed WikiSource's data scope.
 auto* Data=UEIGameDataSubsystem::Get(World.Get());
 return (Preview.kind==ei::wiki::preview::Kind::Figure || Preview.kind==ei::wiki::preview::Kind::Item || !PreviewAllod.IsEmpty()) && Data && Data->IsOpen();
}
FString SEIWiki::PreviewAsset(const FString& Name) const
{
 auto* Data=UEIGameDataSubsystem::Get(World.Get());
 return Data?EIWikiCampaign::Asset(*Data,Name):Name;
}
void SEIWiki::TurnPreview(float Radians){PreviewTurn+=Radians;PreviewFitFrames=3;}
void SEIWiki::ZoomPreview(float Factor){PreviewZoom=Preview.kind==ei::wiki::preview::Kind::Map?FMath::Clamp(PreviewZoom*Factor,.2f,1.f):ei::wiki::preview::zoomed(PreviewZoom,Factor);}
void SEIWiki::ResetPreview(){PreviewTurn=0;PreviewZoom=1;MapPan=FVector2f::ZeroVector;PreviewFitFrames=3;}
void SEIWiki::PaintPreview(const FWikiFrame& F,const FGeometry& G,FSlateWindowElementList& Out,int32 Layer) const
{
 const float Scale=G.Scale;auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data || !Data->IsOpen())return;
 const FBox2f& Room=F.PreviewRoom;
 const auto Paint=[&](const FBox2f& R,const FSlateBrush* Brush,ESlateDrawEffect Effect){FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(R.GetSize(),FSlateLayoutTransform(1/Scale,R.Min/Scale)),Brush,Effect);};
 const FString Value=UTF8_TO_TCHAR(Preview.value.c_str());
 if(Scene && Scene->IsOpen())
 {
  // WikiScenePreview: the location on its own background, at the box's pixels, nearer or farther by the zoom.
  if(UTextureRenderTarget2D* Picture=Scene->Draw(FIntPoint(FMath::RoundToInt(Room.GetSize().X),FMath::RoundToInt(Room.GetSize().Y)),PreviewZoom))
  {
   // The scene's capture writes no coverage in its alpha: drawn opaque, as Godot's opaque viewport is.
   PreviewBrush=FSlateBrush();PreviewBrush.SetResourceObject(Picture);PreviewBrush.ImageSize=FVector2D(Room.GetSize());
   Paint(Room,&PreviewBrush,AEIPortraits::SlateEffect|ESlateDrawEffect::IgnoreTextureAlpha);
  }
  return;
 }
 if(!PreviewAllod.IsEmpty())
 {
  if(!PreviewTurns())return;
  TArray<TPair<FString,FString>> Figures;for(const TPair<FString,FString>& Row:PreviewAllod)Figures.Add({PreviewAsset(Row.Key),PreviewAsset(Row.Value)});
  if(AEIPortraits* Stage=AEIPortraits::Get(World.Get()))
   if(UMaterialInstanceDynamic* Material=Stage->AllodFigure(WikiPreviewBoard,Figures,FIntPoint(FMath::RoundToInt(Room.GetSize().X),FMath::RoundToInt(Room.GetSize().Y)),PreviewTurn,PreviewZoom))
   {
    PreviewBrush=FSlateBrush();PreviewBrush.SetResourceObject(Material);PreviewBrush.ImageSize=FVector2D(Room.GetSize());
    Paint(Room,&PreviewBrush,AEIPortraits::SlateEffect);
   }
  return;
 }
 if(Preview.kind==ei::wiki::preview::Kind::Map)
 {
  // WikiPreview.map_image: the part the zone covers, its aspect kept.
  if(PreviewImageFor!=Value){PreviewImageFor=Value;PreviewImage.Reset();ei::Image Image=EIWikiCampaign::Source(*Data).loadImage(Preview.value);if(Image.valid()){Image.mips.resize(1);auto& Row=Image.mips[0];const size_t Pitch=size_t(Image.width)*4;if(Row.size()>=Pitch*Image.height)for(int Y=0;Y<Image.height/2;++Y)std::swap_ranges(Row.begin()+Y*Pitch,Row.begin()+(Y+1)*Pitch,Row.begin()+(Image.height-1-Y)*Pitch);PreviewImage.Reset(EIUnreal::MakeTexture(Image,true,true));}
   if(PreviewImage.IsValid()){PreviewBrush=FSlateBrush();PreviewBrush.SetResourceObject(PreviewImage.Get());const auto Crop=ei::wiki::preview::mapCrop(Image.width,Image.height,Preview.width,Preview.height);PreviewBrush.ImageSize=FVector2D(Crop.width,Crop.height);PreviewBrush.SetUVRegion(FBox2f(FVector2f(0,1-float(Crop.height)/Image.height),FVector2f(float(Crop.width)/Image.width,1)));}}
  if(!PreviewImage.IsValid())return;
  Out.PushClip(FSlateClippingZone(G.ToPaintGeometry(Room.GetSize(),FSlateLayoutTransform(1/Scale,Room.Min/Scale))));
  Paint(MapPlace(F),&PreviewBrush,ESlateDrawEffect::None);
  PaintPins(F,G,Out,Layer+1);
  Out.PopClip();
  return;
 }
 AEIPortraits* Stage=AEIPortraits::Get(World.Get());if(!Stage)return;
 const ei::talk::Frame Frame=ei::talk::fitFrame(LastSize.X,LastSize.Y);
 const FVector2f Origin(Frame.ox,Frame.oy);const FVector2f Point=(Room.Min-Origin)/Frame.k,Points=Room.GetSize()/Frame.k;
 if(Preview.kind==ei::wiki::preview::Kind::Item)
 {
  // WikiPreview._fit_item: an orthographic view filled by the figure, turned and nearer by hand.
  ei::hud::ItemPlace Place=ei::camp::slotPlace(ei::hud::Rect{Point.X,Point.Y,Points.X,Points.Y},false,Frame,true,ei::camp::bagKind(*EIWikiCampaign::Source(*Data).db,Preview.value));
  Place.orthographic=true;Place.view=ei::hud::Rect{Point.X,Point.Y,Points.X,Points.Y};Place.pixels={Room.Min.X,Room.Min.Y,Room.GetSize().X,Room.GetSize().Y};
  Place.angle=FMath::Fmod(PreviewTurn,2*PI);if(Place.spin.x==0 && Place.spin.y==0 && Place.spin.z==0)Place.spin={0,1,0};
  Place.zoom=PreviewZoom;
  if(UMaterialInstanceDynamic* Material=Stage->ItemView(WikiPreviewCell,PreviewAsset(Value),Place,Frame.k))
  {
   PreviewBrush=FSlateBrush();PreviewBrush.SetResourceObject(Material);PreviewBrush.ImageSize=FVector2D(Room.GetSize());
   Paint(Room,&PreviewBrush,AEIPortraits::SlateEffect);
  }
  else bPreviewFailed=true;
  return;
 }
 // InterfaceBoard's capture covers the 800x600 frame, and on a wide screen the preview's box
 // lies outside it: the figure stands in the frame's middle and that part is drawn in the box.
 // Upright, facing the camera, its feet low and at a depth that fits the figure's own size.
 // WikiPreview._fit_creature fits the shown pose once and again after a turn: the idle does not breathe the zoom.
 if(PreviewFitPoints!=Points){PreviewFitPoints=Points;PreviewFitFrames=3;}
 bool bFit=false;
 if(PreviewFitFrames>0){--PreviewFitFrames;bFit=true;}
 const FVector At(400.f,300.f,6.f);
 if(UMaterialInstanceDynamic* Material=Stage->Board(WikiPreviewBoard,PreviewAsset(Value),PreviewAsset(UTF8_TO_TCHAR(Preview.texture.c_str())),FString(),{},HALF_PI,At,Frame.k,UTF8_TO_TCHAR(Preview.prototype.c_str()),PreviewTurn,true))
 {
  // WikiPreview._fit_creature: the pose it shows, 30 degrees, at the box's own pixels.
  Stage->FrameBoard(WikiPreviewBoard,FIntPoint(FMath::RoundToInt(Room.GetSize().X),FMath::RoundToInt(Room.GetSize().Y)),PreviewZoom,false,bFit);
  PreviewBrush=FSlateBrush();PreviewBrush.SetResourceObject(Material);PreviewBrush.ImageSize=FVector2D(Room.GetSize());
  Paint(Room,&PreviewBrush,AEIPortraits::SlateEffect);
 }
}

void SEIWiki::Home(){Navigate(TEXT("home"));}
void SEIWiki::Reload()
{
 const FString Key=Current,OldVariant=Variant;const float Scroll=ArticleScroll;
 CatalogFor.Reset();  // the reload button builds the catalogue again
 LoadPages();
 // PAR-c7aed27: a page still in the catalogue shows again with its version (a creature's appearance, an item's
 // material); only a constructed spell's page, not in it, is built again from its specification.
 if(Pages.count(TCHAR_TO_UTF8(*Key)))Navigate(Key,false,OldVariant);
 else{if(!OldVariant.IsEmpty())OpenContext(OldVariant);if(!Pages.count(TCHAR_TO_UTF8(*Current)))Home();}
 ArticleScroll=Scroll;LinesFor.Reset();
}
void SEIWiki::OpenContext(const FString& Specification)
{
 auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data || !Data->IsOpen() || !EIWikiCampaign::Source(*Data).db)return;
 const auto Context=ei::wiki::browse::itemContext(*EIWikiCampaign::Source(*Data).db,TCHAR_TO_UTF8(*Specification));
 const auto Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));
 Reference.View->remakeText=[](const std::string& Key){return std::string(TCHAR_TO_UTF8(*EIWikiBrowseText::T(UTF8_TO_TCHAR(Key.c_str()))));};
 if(ei::wiki::browse::addContext(Pages,*Reference.View,Context))Navigate(UTF8_TO_TCHAR(Context.key.c_str()),true,
  Context.spell.empty()?FString(UTF8_TO_TCHAR(Context.variant.c_str())):Specification);
}
bool SEIWiki::CanWorkbench() const{return bUp && !Variant.StartsWith(TEXT("bp:")) && (ConstructablePages.Contains(Current) || (Current.StartsWith(TEXT("spell/")) && Pages.count(TCHAR_TO_UTF8(*Current))));}
void SEIWiki::OpenWorkbench() {
 if(LibraryUp() || !CanWorkbench() || !Workbench.IsValid())return;
 if(Planner.IsValid() && Planner->IsUp())ClosePlanner();
 if(SubtypeBox.IsValid())SubtypeBox->SetIsOpen(false);
 if(Workbench->Setup(World.Get(),Pages,Current,Variant))FSlateApplication::Get().SetKeyboardFocus(Workbench,EFocusCause::SetDirectly);
}
void SEIWiki::CloseWorkbench(){if(Workbench.IsValid())Workbench->ReleaseControls();if(bUp)FSlateApplication::Get().SetKeyboardFocus(AsShared(),EFocusCause::SetDirectly);}
void SEIWiki::Escape(){if(!bUp)return;if(LibraryUp()){Library->Escape();return;}if(Planner.IsValid() && Planner->IsUp())ClosePlanner();else if(Workbench.IsValid() && Workbench->IsUp())CloseWorkbench();else Close();}
bool SEIWiki::EditingQuery() const{return (LibraryUp() && Library->EditingText()) || (Planner.IsValid() && Planner->IsUp() && Planner->EditingText()) || (Workbench.IsValid() && Workbench->IsUp() && Workbench->EditingQuery()) || (QueryBox.IsValid() && (QueryBox->HasKeyboardFocus() || QueryBox->HasFocusedDescendants()));}
void SEIWiki::FocusQuery(){FSlateApplication::Get().SetKeyboardFocus(QueryBox);QueryBox->SelectAllText();}
FString SEIWiki::SubcategoryId() const
{
 const auto& Types=ei::wiki::browse::itemTypes();return Category==6 && size_t(Subtype)<Types.size()?UTF8_TO_TCHAR(Types[size_t(Subtype)].id):FString();
}

void SEIWiki::Rebuild()
{
 Results.Reset();
 const FString Cat=Categories.IsValidIndex(Category)?Categories[Category]:TEXT("All pages");
 // WikiCatalog.search: with nothing typed the listed pages in the catalog's own order, an equal title where Godot's sort puts it.
 if(Query.TrimStartAndEnd().IsEmpty() && !PageModel.ordered().empty())
 {
  for(const std::string& Key:PageModel.listed(TCHAR_TO_UTF8(*Cat),TCHAR_TO_UTF8(*SubcategoryId())))Results.Add(UTF8_TO_TCHAR(ei::wiki::page::portKey(Key).c_str()));
 }
 else for(const auto& Hit:SearchIndex.query(TCHAR_TO_UTF8(*Query),TCHAR_TO_UTF8(*Cat),TCHAR_TO_UTF8(*SubcategoryId())))Results.Add(UTF8_TO_TCHAR(Hit.key.c_str()));
 ListScroll = 0;
}

void SEIWiki::Filter(const FString& Text) { Query = Text; if(QueryBox.IsValid() && QueryBox->GetText().ToString()!=Text)QueryBox->SetText(FText::FromString(Text));Rebuild(); }
void SEIWiki::CategoryAt(int32 Index) { if (Categories.IsValidIndex(Index)) { Category = Index;Subtype=0;if(CategoryBox.IsValid() && CategoryChoices.IsValidIndex(Index) && CategoryBox->GetSelectedItem()!=CategoryChoices[Index])CategoryBox->SetSelectedItem(CategoryChoices[Index]);if(SubtypeBox.IsValid())SubtypeBox->SetSelectedItem(SubtypeChoices[0]);Rebuild(); } }
void SEIWiki::SubcategoryAt(int32 Index)
{
 if(!SubtypeChoices.IsValidIndex(Index))return;Subtype=Index;
 if(SubtypeBox.IsValid() && SubtypeBox->GetSelectedItem()!=SubtypeChoices[Index])SubtypeBox->SetSelectedItem(SubtypeChoices[Index]);
 Rebuild();
}
bool SEIWiki::CanAddPlan()const{return bUp && (Current.StartsWith(TEXT("item/")) || Current.StartsWith(TEXT("spell/"))) && Pages.count(TCHAR_TO_UTF8(*Current)) && !Variant.StartsWith(TEXT("bp:"));}
void SEIWiki::ImportOtherCampaign(const FString& Campaign,const FString& Text){
 // wiki_panel.gd _import_plan: a campaign not installed keeps the page and the plan as they are; else the wiki
 // switches to it (SelectCampaign, as a saved creation does), opens its planner and imports the link there.
 ++PlanCampaignSwitches;
 if(!SelectCampaign(Campaign)){if(Planner.IsValid())Planner->RefuseLocalized(CreationStatus);CreationStatus.Reset();return;}
 OpenPlanner();
 // The switched planner holds the link's campaign, so its import does not come back here.
 if(Planner.IsValid() && Planner->IsUp() && Planner->CurrentPlan() && Planner->CurrentPlan()->campaign==std::string(TCHAR_TO_UTF8(*Campaign)))Planner->ImportText(Text);
}
void SEIWiki::OpenPlanner(){
 if(LibraryUp())return;
 auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!bUp || !Planner.IsValid() || !Data || !Data->IsOpen())return;
 PlanCraftSlot.Reset();PlanCraftKey.Reset();
 if(Workbench.IsValid() && Workbench->IsUp())CloseWorkbench();const auto Campaign=EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));auto Found=Plans.find(Campaign);if(Found==Plans.end())Found=Plans.emplace(Campaign,ei::wiki::plan::blank(Campaign)).first;
 if(Planner->Setup(World.Get(),Pages,Found->second))FSlateApplication::Get().SetKeyboardFocus(Planner,EFocusCause::SetDirectly);
}
void SEIWiki::ClosePlanner(){if(Planner.IsValid())Planner->ReleaseControls();if(bUp)FSlateApplication::Get().SetKeyboardFocus(AsShared(),EFocusCause::SetDirectly);}
void SEIWiki::AddCurrentToPlan(){
 if(!CanAddPlan())return;FString Specification=Variant;
 if(Current.StartsWith(TEXT("spell/")))Specification=TEXT("spell:")+FString(UTF8_TO_TCHAR(ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Current.Mid(6))).c_str()));
 else if(Specification.IsEmpty()){auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data)return;const auto Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));Specification=UTF8_TO_TCHAR(ei::wiki::variants::defaultItem(*Reference.View,ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Current.Mid(5)))).c_str());}
 AddPlanSpecification(Specification);
}
void SEIWiki::AddPlanSpecification(const FString& Specification){
 auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!bUp || !Data || !Data->IsOpen())return;const auto Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));const auto Campaign=EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));auto Found=Plans.find(Campaign);if(Found==Plans.end())Found=Plans.emplace(Campaign,ei::wiki::plan::blank(Campaign)).first;
 const auto Context=ei::wiki::browse::itemContext(*Reference.View->db,TCHAR_TO_UTF8(*Specification));FString ResultKey=UTF8_TO_TCHAR(ei::wiki::browse::uriDecode(Context.key).c_str());int32 RuneAt;if(!Context.spell.empty() && ResultKey.FindChar(TEXT('{'),RuneAt))ResultKey.LeftInline(RuneAt);const bool bCraftTrip=!PlanCraftSlot.IsEmpty();const FString Slot=bCraftTrip && ResultKey==PlanCraftKey?PlanCraftSlot:TEXT("auto");
 const auto Result=EIWikiPlanJson::Append(*Reference.View,Pages,Found->second,Specification,Slot);
 const char* Message=Result==EIWikiPlanJson::AddResult::Added?"Added to your build plan.":Result==EIWikiPlanJson::AddResult::Full?"A plan can contain up to 32 entries.":"This item or spell is unavailable in the current campaign.";
 // PAR-41e1b90 (wiki_panel.gd _add_current_to_plan): only the planner's own craft round trip returns to the planner; an
 // article's Add to plan stays on the article and says what happened there.
 if(bCraftTrip && Result==EIWikiPlanJson::AddResult::Added){OpenPlanner();if(Planner.IsValid() && Planner->IsUp())Planner->Notify(Message);return;}
 const FString Shown=EIWikiPlannerText::T(UTF8_TO_TCHAR(Message));
 if(Workbench.IsValid() && Workbench->IsUp())Workbench->NotifyLocalized(Shown);else CreationStatus=Shown;
}
FText SEIWiki::PlanActionText()const{return FText::FromString(EIWikiPlannerText::T(!PlanCraftSlot.IsEmpty() && PlanCraftSlot!=TEXT("auto") && PlanCraftSlot!=TEXT("inventory")?TEXT("Craft and equip"):TEXT("Add to plan")));}
FString SEIWiki::ResultsCaption() const
{
 // WikiPanel._status: the count of the filtered pages.
 return Results.IsEmpty()?EIWikiBrowseText::T(TEXT("No matching pages")):EIWikiBrowseText::T(TEXT("%d pages")).Replace(TEXT("%d"),*FString::FromInt(Results.Num()));
}

SEIWiki::FWikiFrame SEIWiki::Layout(const FVector2f& Size) const
{
 FWikiFrame F;
 // UiScale.reading of the panel's height, 14 px inside the window.
 F.K = FMath::Clamp((Size.Y-28)/900.0f,.85f,3.0f);
 F.U = F.K*900.0f/1052.0f;
 const float K = F.K;
 F.Panel = FBox2f(FVector2f(14,14),Size-FVector2f(14,14));
 F.Px = FMath::RoundToInt(18*K);
 F.HeadPx = FMath::RoundToInt(36*K);
 F.SectionPx = FMath::RoundToInt(27*K);
 F.ButtonPx = FMath::RoundToInt(16*K);
 F.TitlePx = FMath::RoundToInt(28*K);
 F.RowHeight = FMath::RoundToFloat(65*K);
 F.Row = F.RowHeight+3*K;
 // Every button of the panel: roundi(34 x scale) at least (WikiPanel._layout).
 const float ButtonH=FMath::Max(FMath::RoundToFloat(34*K),WikiPitch(F.ButtonPx)+17),Gap=FMath::RoundToFloat(10*K),Left=F.Panel.Min.X+18,Top=F.Panel.Min.Y+18,Bottom=F.Panel.Max.Y-18;
 // The toolbar: the title, then Back, Forward and Close at the right.
 float Right=F.Panel.Max.X-18;
 auto ToolButton=[&](const TCHAR* Key){const float W=WikiWidth(EIWikiBrowseText::T(Key),F.ButtonPx)+16;const FBox2f R(FVector2f(Right-W,Top),FVector2f(Right,Top+ButtonH));Right-=W+8;return R;};
 F.Close=ToolButton(TEXT("Close"));
 F.Forward=ToolButton(TEXT("Forward"));
 F.Back=ToolButton(TEXT("Back"));
 F.SaveCreationOpen=FBox2f(FVector2f(Right-WikiWidth(EIWikiLibraryText::T(TEXT("Save locally")),F.ButtonPx)-16,Top),FVector2f(Right,Top+ButtonH));
 // The sidebar.
 const float BodyTop=Top+ButtonH+18,SideW=FMath::Clamp(F.Panel.GetSize().X*.23f,190*K,290*K),SideRight=Left+SideW;
 float Y=BodyTop;
 // A flow container: a long translation takes a row of its own.
 auto Inline=[&](float& X,const FString& Text){const float W=WikiWidth(Text,F.ButtonPx)+16;if(X>Left && X+W>SideRight){X=Left;Y+=ButtonH+FMath::RoundToFloat(8*K);}const FBox2f R(FVector2f(X,Y),FVector2f(X+W,Y+ButtonH));X+=W+Gap;return R;};
 {
  float X=Left;
  F.CampaignTab[0]=Inline(X,EIWikiBrowseText::T(TEXT("Base game")));
  F.CampaignTab[1]=Inline(X,EIWikiBrowseText::T(TEXT("Lost in Astral")));
  Y+=ButtonH+Gap;X=Left;
  F.Home=Inline(X,EIWikiBrowseText::T(TEXT("Contents")));
  F.PlannerOpen=Inline(X,EIWikiPlannerText::T(TEXT("Build planner")));
  Y+=ButtonH+Gap;
 }
 F.LibraryOpen=FBox2f(FVector2f(Left,Y),FVector2f(SideRight,Y+ButtonH));Y+=ButtonH+Gap;
 // The constructor covers the sidebar: the library stays reachable in the toolbar. The planning page has its own in its row.
 if(Workbench.IsValid() && Workbench->IsUp())F.LibraryOpen=FBox2f(FVector2f(Right-WikiWidth(EIWikiLibraryText::T(TEXT("Saved creations")),F.ButtonPx)-16,Top),FVector2f(Right,Top+ButtonH));
 F.Search=FBox2f(FVector2f(Left,Y),FVector2f(SideRight,Y+ButtonH-1));Y+=ButtonH-1+Gap;
 F.Category=FBox2f(FVector2f(Left,Y),FVector2f(SideRight,Y+ButtonH));Y+=ButtonH+Gap;
 F.Subtype=FBox2f(FVector2f(Left,Y),FVector2f(SideRight,Y+ButtonH));
 if(Category==6)Y+=ButtonH+Gap;
 const float StatusH=WikiPitch(FMath::RoundToInt(14*K))+2;
 F.Status=FBox2f(FVector2f(Left,Bottom-StatusH),FVector2f(SideRight,Bottom));
 F.List=FBox2f(FVector2f(Left,Y),FVector2f(SideRight-8,F.Status.Min.Y-Gap));
 F.Reload=FBox2f(FVector2f::ZeroVector,FVector2f::ZeroVector);
 // The reading surface.
 F.Paper=FBox2f(FVector2f(SideRight+20,BodyTop),FVector2f(F.Panel.Max.X-18,Bottom));
 F.Article=FBox2f(F.Paper.Min+FVector2f(26,26),F.Paper.Max-FVector2f(26,26));
 F.WorkbenchSurface=FBox2f(FVector2f(F.Panel.Min.X+16,BodyTop),F.Panel.Max-FVector2f(16,16));
 F.ButtonH=ButtonH;
 F.PreviewRoom=FBox2f(ForceInit);F.Preview=FBox2f(ForceInit);
 for(FBox2f& R:F.PreviewControl)R=FBox2f(ForceInit);
 F.WorkbenchOpen=FBox2f(ForceInit);F.AddPlanOpen=FBox2f(ForceInit);F.SaveCreationOpen=FBox2f(ForceInit);
 if(Current==TEXT("home") || Current.IsEmpty())
 {
  // PAR-bc72622: the home page has no action row, so a refusal (a campaign whose data could not be read) goes to the
  // sidebar above the results line, as wiki_panel.gd's _status (:266-269); before, its slot had no size.
  if(!CreationStatus.IsEmpty())
  {
   const int32 SmallPx=FMath::RoundToInt(13*K);
   const float H=WikiSansH(SmallPx)*WikiWrap(CreationStatus,SideW,SmallPx).Num();
   F.ActionStatus=FBox2f(FVector2f(Left,F.Status.Min.Y-Gap-H),FVector2f(SideRight,F.Status.Min.Y-Gap));
   F.List.Max.Y=FMath::Max(F.List.Min.Y,F.ActionStatus.Min.Y-Gap);
  }
  return F;
 }
 // WikiPanel._preview_box beside the column; a map takes more of the panel (WikiPanel._layout).
 const FBox2f Reading=F.Article;
 const auto& P=PageNow.preview;
 const bool bHasPreview=!P.kind.empty(),bMap=P.kind=="map",bScene=P.kind=="scene";
 float ColumnRight=Reading.Max.X;
 if(bHasPreview)
 {
  const float BoxW=FMath::Clamp(F.Panel.GetSize().X*(bMap?.36f:.22f),170*K,(bMap?490:290)*K);
  F.Preview=FBox2f(FVector2f(Reading.Max.X-BoxW,Reading.Min.Y),Reading.Max);
  ColumnRight=F.Preview.Min.X-24;
  const int32 SmallPx=FMath::RoundToInt(13*K);
  const float SmallH=WikiSansH(SmallPx);
  F.ModelTitle=FBox2f(F.Preview.Min,FVector2f(F.Preview.Max.X,F.Preview.Min.Y+SmallH));
  float PaneBottom=F.Preview.Max.Y;
  const auto Note=[&](const char* Text,FBox2f& Out)
  {
   const float H=SmallH*WikiWrap(PageT(Text),BoxW,SmallPx).Num();
   Out=FBox2f(FVector2f(F.Preview.Min.X,PaneBottom-H),FVector2f(F.Preview.Max.X,PaneBottom));PaneBottom-=H+10;
  };
  F.UnavailableNote=FBox2f(ForceInit);F.RepresentativeNote=FBox2f(ForceInit);
  if(P.representative)Note("Authored appearance; this material has no separate texture.",F.RepresentativeNote);
  if(bPreviewFailed)Note("This game data has no model for this entry.",F.UnavailableNote);
  // The buttons' row, centred: turn, turn, nearer, further, reset.
  const float Sep=FMath::RoundToFloat(8*K);
  const bool bTurns=!bMap && !bScene;
  const float PlusW=WikiWidth(TEXT("+"),F.ButtonPx)+16,MinusW=WikiWidth(TEXT("−"),F.ButtonPx)+16,ResetW=WikiWidth(EIWikiBrowseText::T(TEXT("Reset view")),F.ButtonPx)+16,TurnW=36;
  const float RowW=(bTurns?2*(TurnW+Sep):0)+PlusW+Sep+MinusW+Sep+ResetW;
  float X=F.Preview.GetCenter().X-RowW*.5f;
  const float RowY=PaneBottom-ButtonH;
  const auto Control=[&](int32 I,float W){F.PreviewControl[I]=FBox2f(FVector2f(X,RowY),FVector2f(X+W,RowY+ButtonH));X+=W+Sep;};
  if(bTurns){Control(0,TurnW);Control(1,TurnW);}
  Control(2,PlusW);Control(3,MinusW);Control(4,ResetW);
  PaneBottom=RowY-10;
  F.MapChecks.Reset();
  if(bMap)
  {
   const float SearchH=ButtonH-1;
   F.MapSearch=FBox2f(FVector2f(F.Preview.Min.X,PaneBottom-SearchH),FVector2f(F.Preview.Max.X,PaneBottom));
   PaneBottom-=SearchH+10;
   // The filters' flow: a long translation takes a row of its own.
   const char* Names[3]={"Exits","Quest areas","Creatures"};
   float Rows=1,Cx=F.Preview.Min.X;
   const float FlowGap=FMath::RoundToFloat(10*K),RowGap=FMath::RoundToFloat(8*K);
   for(int32 I=0;I<3;++I){FWikiAction Check;Check.Id=FString::FromInt(I);Check.Label=PageT(Names[I]);Check.bOn=MapKinds[I];const float W=WikiWidth(Check.Label,F.ButtonPx)+16+36;if(Cx>F.Preview.Min.X && Cx+W>F.Preview.Max.X){Cx=F.Preview.Min.X;Rows+=1;}Check.Box=FBox2f(FVector2f(Cx,Rows),FVector2f(Cx+W,Rows));Cx+=W+FlowGap;F.MapChecks.Add(Check);}
   const float Height=Rows*ButtonH+(Rows-1)*RowGap,ChecksTop=PaneBottom-Height;
   for(FWikiAction& Check:F.MapChecks){const float Row=Check.Box.Min.Y-1;Check.Box.Min.Y=ChecksTop+Row*(ButtonH+RowGap);Check.Box.Max.Y=Check.Box.Min.Y+ButtonH;}
   PaneBottom=ChecksTop-10;
  }
  F.PreviewRoom=FBox2f(FVector2f(F.Preview.Min.X,F.ModelTitle.Max.Y+10),FVector2f(F.Preview.Max.X,PaneBottom));
  if(bScene && !bPreviewFailed && !(Scene && Scene->IsOpen())){const FString Label=PageT("View location");const float W=WikiWidth(Label,F.ButtonPx)+16;const FVector2f Mid=F.PreviewRoom.GetCenter();F.ViewLocation=FBox2f(Mid-FVector2f(W,ButtonH)*.5f,Mid+FVector2f(W,ButtonH)*.5f);}
 }
 // The column: title, subtitle, the buttons' row, a note, the version, the article.
 Y=Reading.Min.Y;
 const float ColumnW=ColumnRight-Reading.Min.X;
 const auto Found=Pages.find(TCHAR_TO_UTF8(*Current));
 const bool bItem=Current.StartsWith(TEXT("item/"));
 FString PageTitle=Found!=Pages.end()?FString(UTF8_TO_TCHAR(Found->second.title.c_str())):FString();
 if(bItem && !PageNow.variant.empty())PageTitle=UTF8_TO_TCHAR(PageModel.displayItemTitle(PageNow.variant).c_str());
 for(const FString& Line:EITutorial::WrapText(PageTitle,ColumnW,F.HeadPx))F.TitleLines.Add(Line);
 F.TitleY=Y;
 const float HeadH=FMath::CeilToFloat(F.HeadPx*.891113f)+FMath::CeilToFloat(F.HeadPx*.216309f);
 Y+=HeadH*FMath::Max(1,F.TitleLines.Num())+12;
 F.SubtitleY=Y;
 Y+=WikiSansH(FMath::RoundToInt(13*K))+12;
 float Ax=Reading.Min.X;
 const float FlowGap=FMath::RoundToFloat(10*K),RowGap=FMath::RoundToFloat(8*K);
 const auto Action=[&](const TCHAR* Id,const FString& Label,bool bOn=false)
 {
  const float W=WikiWidth(Label,F.ButtonPx)+16;
  if(Ax>Reading.Min.X && Ax+W>ColumnRight){Ax=Reading.Min.X;Y+=ButtonH+RowGap;}
  FWikiAction Row;Row.Id=Id;Row.Label=Label;Row.bOn=bOn;Row.Box=FBox2f(FVector2f(Ax,Y),FVector2f(Ax+W,Y+ButtonH));
  F.Actions.Add(Row);Ax+=W+FlowGap;
  return Row.Box;
 };
 if(CanAddPlan())F.AddPlanOpen=Action(TEXT("plan"),PlanActionText().ToString());
 Action(TEXT("link"),PageT("Copy link"));
 if(!PageNow.guide.empty())Action(TEXT("hints"),PageT("Quest hints"),bGuideShown);
 if(CanAddPlan())F.SaveCreationOpen=Action(TEXT("save"),EIWikiLibraryText::T(TEXT("Save locally")));
 Action(TEXT("library"),EIWikiLibraryText::T(TEXT("Saved creations")));
 if(CanWorkbench())F.WorkbenchOpen=Action(TEXT("constructor"),PageT("Open constructor"));
 Y+=ButtonH+12;
 F.ActionStatus=FBox2f(FVector2f(Reading.Min.X,Y),FVector2f(ColumnRight,Y));
 if(!CreationStatus.IsEmpty())
 {
  const int32 SmallPx=FMath::RoundToInt(13*K);
  const float H=WikiSansH(SmallPx)*WikiWrap(CreationStatus,ColumnW,SmallPx).Num();
  F.ActionStatus.Max.Y=Y+H;Y+=H+12;
 }
 F.VersionTitle=FBox2f(ForceInit);F.Version=FBox2f(ForceInit);
 if(VersionChoices.Num()>1)
 {
  const float H=WikiSansH(FMath::RoundToInt(13*K));
  F.VersionTitle=FBox2f(FVector2f(Reading.Min.X,Y),FVector2f(ColumnRight,Y+H));
  Y+=H+FMath::RoundToFloat(8*K);
  F.Version=FBox2f(FVector2f(Reading.Min.X,Y),FVector2f(ColumnRight,Y+ButtonH));
  Y+=ButtonH+12;
 }
 F.Article=FBox2f(FVector2f(Reading.Min.X,Y),FVector2f(ColumnRight,Reading.Max.Y));
 return F;
}


namespace {
constexpr float WikiLineGap=5,WikiTableHGap=12,WikiTableVGap=3,WikiCellPadX=16,WikiCellPadY=12;
// A run of an article cut at spaces and after hyphens, as the text server's word wrap breaks it.
struct FWikiWord { FString Text, Link; uint8 Style = 0; bool bBreak = false; };
TArray<FWikiWord> WikiWords(const std::vector<ei::wiki::page::Run>& Runs,uint8 BaseStyle)
{
 TArray<FWikiWord> Out;
 for(const auto& Run:Runs)
 {
  const FString Text=UTF8_TO_TCHAR(Run.text.c_str());const FString Link=UTF8_TO_TCHAR(Run.link.c_str());const uint8 Style=Run.bold?1:BaseStyle;
  FString Word;
  const auto Flush=[&]{if(!Word.IsEmpty()){FWikiWord Row;Row.Text=Word;Row.Link=Link;Row.Style=Style;Out.Add(Row);Word.Reset();}};
  for(int32 I=0;I<Text.Len();++I)
  {
   const TCHAR C=Text[I];
   if(C==TEXT('\n')){Flush();FWikiWord Row;Row.bBreak=true;Out.Add(Row);}
   else if(C==TEXT(' ')){Flush();FWikiWord Row;Row.Text=TEXT(" ");Row.Link=Link;Row.Style=Style;Out.Add(Row);}
   else{Word.AppendChar(C);if(C==TEXT('-') && I+1<Text.Len() && Text[I+1]!=TEXT(' '))Flush();}
  }
  Flush();
 }
 return Out;
}
}
void SEIWiki::LayoutFlow(const std::vector<ei::wiki::page::Block>& Blocks,float Width,const FWikiFrame& F) const
{
 using ei::wiki::page::Block;
 Lines.Reset();Bands.Reset();
 const int32 Px=F.Px,HeadPx=F.SectionPx;
 const float NormalH=WikiSansH(Px),NormalStep=NormalH+WikiLineGap,HeadStep=WikiSerifH(HeadPx)+WikiLineGap;
 // The words on lines of Max width from X; empty lines where the text breaks.
 const auto Flow=[&](const TArray<FWikiWord>& Words,float X,float Max,float& Y,float Step,int32 Size)
 {
  FWikiFlowLine Line;Line.H=Step;float Cx=0;
  // The current font's run on this line: measured whole, as Godot shapes it, kerning across spaces included.
  FString Run;float RunAt=0;uint8 RunStyle=255;
  const auto Push=[&]{Line.Y=Y;Lines.Add(Line);Y+=Step;Line.Pieces.Reset();Cx=0;Run.Reset();RunAt=0;RunStyle=255;};
  const auto Add=[&](const FWikiWord& Word,float W)
  {
   if(!Line.Pieces.IsEmpty() && Line.Pieces.Last().Style==Word.Style && Line.Pieces.Last().Link==Word.Link){Line.Pieces.Last().Text+=Word.Text;Line.Pieces.Last().W+=W;}
   else{FWikiPiece Piece;Piece.Text=Word.Text;Piece.Link=Word.Link;Piece.Style=Word.Style;Piece.X=X+Cx;Piece.W=W;Line.Pieces.Add(Piece);}
   if(Word.Style!=RunStyle){RunStyle=Word.Style;RunAt=Cx;Run.Reset();}
   Run+=Word.Text;
   Cx=RunAt+WikiStyleWidth(Run,RunStyle,Size);
  };
  // A word and what is glued to it: a link followed by a comma measures as one.
  for(int32 I=0;I<Words.Num();)
  {
   if(Words[I].bBreak){Push();++I;continue;}
   if(Words[I].Text==TEXT(" ")){Add(Words[I],WikiStyleWidth(TEXT(" "),Words[I].Style,Size));++I;continue;}
   int32 End=I;float W=0;
   while(End<Words.Num() && !Words[End].bBreak && Words[End].Text!=TEXT(" ")){W+=WikiStyleWidth(Words[End].Text,Words[End].Style,Size);++End;}
   // The text server's break: a word and the space after it must both fit.
   const float Trail=End<Words.Num() && Words[End].Text==TEXT(" ")?WikiStyleWidth(TEXT(" "),Words[End].Style,Size):0.f;
   // Whole-run measure where the word keeps the run's font.
   float Reach=Cx+W+Trail;
   if(Cx>0 && Words[I].Style==RunStyle)
   {
    FString Ahead=Run;bool bSame=true;
    for(int32 Glue=I;Glue<End;++Glue){bSame=bSame && Words[Glue].Style==RunStyle;Ahead+=Words[Glue].Text;}
    if(bSame)Reach=RunAt+WikiStyleWidth(Ahead,RunStyle,Size)+Trail;
   }
   // Godot's line measures up to a pixel longer than the font's unhinted advances.
   if(Cx>0 && Reach+1.f>Max)
   {
    // The space it follows stays on the line it ends.
    Push();
   }
   for(;I<End;++I)Add(Words[I],WikiStyleWidth(Words[I].Text,Words[I].Style,Size));
  }
  if(!Line.Pieces.IsEmpty() || Words.IsEmpty() || (Words.Num()>0 && Words.Last().bBreak))Push();
 };
 float Y=0;
 const int32 Count=int32(Blocks.size());
 for(int32 At=0;At<Count;++At)
 {
  const Block& B=Blocks[size_t(At)];
  if(B.kind==Block::Kind::Heading)Flow(WikiWords(B.runs,2),F.Article.Min.X,Width,Y,HeadStep,HeadPx);
  else if(B.kind==Block::Kind::Paragraph)
  {
   TArray<FWikiWord> Words=WikiWords(B.runs,0);
   // WikiHtml: the article's text is stripped at its very end.
   if(At==Count-1)while(!Words.IsEmpty() && Words.Last().bBreak)Words.Pop();
   Flow(Words,F.Article.Min.X,Width,Y,NormalStep,Px);
  }
  else
  {
   // RichTextLabel's table: every column between its longest word and its whole text, then the room left shared out.
   const int32 Cols=FMath::Max(1,B.columns);
   const float SpaceW=WikiStyleWidth(TEXT("  "),0,Px);
   TArray<float> Least,Most,Widths;Least.Init(WikiCellPadX,Cols);Most.Init(WikiCellPadX,Cols);
   TArray<TArray<TArray<FWikiWord>>> Cells;
   for(size_t R=0;R<B.rows.size();++R)
   {
    auto& Row=Cells.AddDefaulted_GetRef();
    for(int32 C=0;C<Cols;++C)
    {
     TArray<FWikiWord> Words=size_t(C)<B.rows[R].size()?WikiWords(B.rows[R][size_t(C)],R==0 && B.headRow?1:0):TArray<FWikiWord>();
     float Whole=0,Word=0,Longest=0;
     for(const FWikiWord& W:Words){const float Wd=W.bBreak?0:WikiStyleWidth(W.Text,W.Style,Px);Whole+=Wd;if(W.Text==TEXT(" ")||W.bBreak){Longest=FMath::Max(Longest,Word);Word=0;}else Word+=Wd;}
     Longest=FMath::Max(Longest,Word);
     Least[C]=FMath::Max(Least[C],Longest+WikiCellPadX);Most[C]=FMath::Max(Most[C],Whole+SpaceW+WikiCellPadX);
     Row.Add(MoveTemp(Words));
    }
   }
   const float Available=Width-WikiTableHGap*Cols;
   float Remaining=Available;int32 Open=0;
   Widths=Least;
   for(int32 C=0;C<Cols;++C){Remaining-=Least[C];if(Most[C]>Least[C])++Open;}
   for(int32 Pass=0;Pass<16 && Remaining>0.01f && Open>0;++Pass)
   {
    const float Share=Remaining/Open;Remaining=0;Open=0;
    for(int32 C=0;C<Cols;++C)
    {
     if(Widths[C]>=Most[C])continue;
     const float Grown=Widths[C]+Share;
     if(Grown>=Most[C]){Remaining+=Grown-Most[C];Widths[C]=Most[C];}
     else{Widths[C]=Grown;++Open;}
    }
   }
   float TotalW=0;for(const float W:Widths)TotalW+=W+WikiTableHGap;
   const float TableX=F.Article.Min.X;
   for(int32 R=0;R<Cells.Num();++R)
   {
    float RowH=NormalH+WikiCellPadY;
    const float RowY=Y;
    float Cx=TableX+WikiTableHGap*.5f+WikiCellPadX*.5f;
    const int32 Before=Lines.Num();
    for(int32 C=0;C<Cols;++C)
    {
     float CellY=RowY+WikiCellPadY*.5f+WikiTableVGap*.5f;
     const float Start=CellY;
     Flow(Cells[R][C],Cx,Widths[C]-WikiCellPadX,CellY,NormalStep,Px);
     RowH=FMath::Max(RowH,CellY-Start-WikiLineGap+WikiCellPadY);
     Cx+=Widths[C]+WikiTableHGap;
    }
    (void)Before;
    FWikiBand Band;Band.X=TableX;Band.Y=RowY;Band.W=TotalW;Band.H=RowH+WikiTableVGap;Band.bOdd=(R%2)==0;Bands.Add(Band);
    Y+=Band.H;
   }
   Y+=WikiLineGap;
  }
  if(At<Count-1)Y+=NormalStep;
 }
 FlowHeight=Y;
}
void SEIWiki::BuildLines(const FWikiFrame& F) const
{
 float Width=F.Article.GetSize().X;
 const FString Revision=Current+TEXT("|")+Variant+(bGuideShown?TEXT("|g"):TEXT("|"));
 if (LinesFor == Revision && LinesWidth == Width && LinesPx == F.Px) return;
 LinesFor = Revision; LinesWidth = Width; LinesPx = F.Px;
 std::vector<ei::wiki::page::Block> Blocks=PageBlocks;
 if(bGuideShown && !PageNow.guide.empty())
 {
  // WikiPanel._navigate: the hints close the article, under their own heading.
  ei::wiki::page::Block Head;Head.kind=ei::wiki::page::Block::Kind::Heading;Head.runs.push_back({std::string(TCHAR_TO_UTF8(*PageT("Quest hints"))),{},false});
  Blocks.push_back(Head);
  for(auto& Row:ei::wiki::page::parseHtml(PageNow.guide))Blocks.push_back(std::move(Row));
 }
 // WikiHtml.to_bbcode ends with strip_edges: empty paragraphs at either end of the article make no room.
 const auto Blank=[](const ei::wiki::page::Block& B){if(B.kind!=ei::wiki::page::Block::Kind::Paragraph)return false;for(const auto& Run:B.runs)for(const char C:Run.text)if(C!=' ' && C!='\n' && C!='\t' && C!='\r')return false;return true;};
 while(!Blocks.empty() && Blank(Blocks.front()))Blocks.erase(Blocks.begin());
 while(!Blocks.empty() && Blank(Blocks.back()))Blocks.pop_back();
 // The scroll bar takes its width from the text once the article is longer than its box.
 bFlowScrolls=false;
 LayoutFlow(Blocks,Width,F);
 if(FlowHeight>F.Article.GetSize().Y){bFlowScrolls=true;LayoutFlow(Blocks,Width-8,F);}
 SEIWiki* Self = const_cast<SEIWiki*>(this);
 Self->ArticleLines.Reset();
 if(!F.TitleLines.IsEmpty())Self->ArticleLines.Add(FString::Join(F.TitleLines,TEXT(" ")));
 for (const auto& L : Lines){FString Text;for(const FWikiPiece& Piece:L.Pieces)Text+=Piece.Text;Self->ArticleLines.Add(Text.TrimEnd());}
}
bool SEIWiki::ModelLinkAt(const FWikiFrame& F,const FVector2f& P,FString* Link) const
{
 if(!F.Article.IsInside(P))return false;
 const float Top=F.Article.Min.Y-ArticleScroll;
 for(const FWikiFlowLine& L:Lines)
 {
  if(P.Y<Top+L.Y || P.Y>=Top+L.Y+L.H)continue;
  for(const FWikiPiece& Piece:L.Pieces)
   if(!Piece.Link.IsEmpty() && P.X>=Piece.X && P.X<Piece.X+Piece.W){if(Link)*Link=Piece.Link;return true;}
 }
 return false;
}
FBox2f SEIWiki::ArticleRoomNow() const{return Layout(LastSize).Article;}
FString SEIWiki::ResultTitle(const FString& Key) const{const auto Row=Pages.find(TCHAR_TO_UTF8(*Key));return Row==Pages.end()?FString():FString(UTF8_TO_TCHAR(Row->second.title.c_str()));}
FVector2f SEIWiki::MapSearchCenterNow() const{return Layout(LastSize).MapSearch.GetCenter();}
FVector2f SEIWiki::LinkCenter(const FString& Contains) const
{
 const auto F=Layout(LastSize);
 const float Top=F.Article.Min.Y-ArticleScroll;
 for(const FWikiFlowLine& L:Lines)for(const FWikiPiece& Piece:L.Pieces)
  if(!Piece.Link.IsEmpty() && Piece.Link.Contains(Contains))return FVector2f(Piece.X+Piece.W*.5f,Top+L.Y+L.H*.5f);
 return FVector2f(-1,-1);
}
FVector2f SEIWiki::ActionCenter(const FString& Id) const
{
 for(const FWikiAction& Row:Layout(LastSize).Actions)if(Row.Id==Id)return Row.Box.GetCenter();
 return FVector2f(-1,-1);
}
FVector2f SEIWiki::MapCheckCenter(int32 Kind) const
{
 const auto F=Layout(LastSize);
 return F.MapChecks.IsValidIndex(Kind)?F.MapChecks[Kind].Box.GetCenter():FVector2f(-1,-1);
}
// WikiPreview._resize_preview: the picture inside the box at its zoom and pan, its aspect kept.
FBox2f SEIWiki::MapPlace(const FWikiFrame& F) const
{
 const FVector2f Box=F.PreviewRoom.GetSize(),View=Box/FMath::Max(.01f,PreviewZoom);
 const FVector2f Bounds=(View-Box)*.5f;
 const FVector2f Pan(FMath::Clamp(MapPan.X,-Bounds.X,Bounds.X),FMath::Clamp(MapPan.Y,-Bounds.Y,Bounds.Y));
 const FVector2f Corner=F.PreviewRoom.Min+(Box-View)*.5f+Pan;
 const FVector2f Image(FMath::Max(1.f,float(PreviewBrush.ImageSize.X)),FMath::Max(1.f,float(PreviewBrush.ImageSize.Y)));
 const float Factor=FMath::Min(View.X/Image.X,View.Y/Image.Y);
 const FVector2f Drawn=Image*Factor,Min=Corner+(View-Drawn)*.5f;
 return FBox2f(Min,Min+Drawn);
}
// WikiPreview._place_pins: the markers grouped in screen space, so that coming nearer reveals detail.
TArray<SEIWiki::FWikiPinGroup> SEIWiki::PinGroups(const FWikiFrame& F) const
{
 TArray<FWikiPinGroup> Out;
 if(PageNow.preview.kind!="map")return Out;
 const FBox2f Place=MapPlace(F);const FVector2f Drawn=Place.GetSize();
 const FVector2f ViewSize=F.PreviewRoom.GetSize()/FMath::Max(.01f,PreviewZoom),ViewCorner=Place.Min-(ViewSize-Drawn)*.5f;
 const FBox2f Shown(F.PreviewRoom.Min-FVector2f(16,16),F.PreviewRoom.Max+FVector2f(16,16));
 const FString Wanted=MapQuery.TrimStartAndEnd().ToLower();
 TMap<FString,int32> Index;
 for(const auto& Pin:PageNow.pins)
 {
  const FString Kind=UTF8_TO_TCHAR(Pin.kind.c_str());
  const int32 KindAt=Kind==TEXT("exit")?0:Kind==TEXT("quest")?1:2;
  if(!MapKinds[KindAt])continue;
  if(KindAt==2 && !Wanted.IsEmpty() && !FString(UTF8_TO_TCHAR(Pin.title.c_str())).ToLower().Contains(Wanted))continue;
  const FVector2f Point=Place.Min+FVector2f(Pin.x,Pin.y)*Drawn;
  if(!Shown.IsInside(Point))continue;
  const float Cell=KindAt==2?82.f:42.f;
  const bool bMarked=KindAt==2 && !MapHighlight.IsEmpty() && MapHighlight==UTF8_TO_TCHAR(Pin.key.c_str());
  const FVector2f Local=Point-ViewCorner;
  const FString Id=Kind+FString::Printf(TEXT("%d,%d"),FMath::FloorToInt(Local.X/Cell),FMath::FloorToInt(Local.Y/Cell))+(bMarked?TEXT("h"):TEXT(""));
  int32 At=INDEX_NONE;if(const int32* Known=Index.Find(Id))At=*Known;
  if(At==INDEX_NONE)
  {
   FWikiPinGroup Group;Group.Count=0;Group.bExit=KindAt==0;Group.bHighlight=bMarked;
   const FVector2f Off=FVector2f(Pin.x,Pin.y)-FVector2f(.5f,.5f);
   Group.Angle=FMath::Abs(Off.Y)>=FMath::Abs(Off.X)?(Off.Y<0?PI:0.f):(Off.X>0?-HALF_PI:HALF_PI);
   Group.Tint=bMarked?FLinearColor(FColor(0xb2,0x26,0x76)):KindAt==1?FLinearColor(FColor(0x90,0x60,0x2d)):KindAt==0?FLinearColor(FColor(0x31,0x5a,0x83)):FLinearColor(FColor(0x3d,0x65,0x58));
   At=Out.Add(Group);Index.Add(Id,At);
  }
  FWikiPinGroup& Group=Out[At];
  Group.Center+=Point;++Group.Count;Group.Pins.push_back(Pin);
  const FString Title=UTF8_TO_TCHAR(Pin.title.c_str());
  if(!Group.Names.Contains(Title))Group.Names+=(Group.Names.IsEmpty()?TEXT(""):TEXT("\n"))+Title;
 }
 for(FWikiPinGroup& Group:Out)Group.Center/=float(Group.Count);
 return Out;
}
int32 SEIWiki::PinGroupCount() const{return PinGroups(Layout(LastSize)).Num();}
FVector2f SEIWiki::PinGroupCenter(int32 At) const{const auto Groups=PinGroups(Layout(LastSize));return Groups.IsValidIndex(At)?Groups[At].Center:FVector2f(-1,-1);}
void SEIWiki::PressPinAt(int32 At){const auto Groups=PinGroups(Layout(LastSize));if(Groups.IsValidIndex(At))OpenPinPopup(Groups[At].Pins);}
void SEIWiki::OpenPinPopup(const std::vector<ei::wiki::page::Pin>& Pins)
{
 // WikiPreview._select_pins: each page once, with how many of it.
 PopupRows.Reset();PopupScroll=0;
 TArray<FString> Order;TMap<FString,int32> Counts;TMap<FString,FString> Titles;FVector2f Sum=FVector2f::ZeroVector;
 for(const auto& Pin:Pins)
 {
  const FString Key=UTF8_TO_TCHAR(Pin.key.c_str());
  if(!Counts.Contains(Key)){Order.Add(Key);Titles.Add(Key,UTF8_TO_TCHAR(Pin.title.c_str()));}
  Counts.FindOrAdd(Key)++;Sum+=FVector2f(Pin.x,Pin.y);
 }
 PopupPoint=Sum/float(FMath::Max<size_t>(1,Pins.size()));
 for(const FString& Key:Order)PopupRows.Add({Key,Titles[Key]+(Counts[Key]>1?FString::Printf(TEXT(" ×%d"),Counts[Key]):FString())});
}
// WikiPreview._position_pin_popup: beside the point, inside the box.
FBox2f SEIWiki::PopupBox(const FWikiFrame& F) const
{
 const float Width=FMath::Min(320.f,F.PreviewRoom.GetSize().X-44)+28,Height=FMath::Min(340.f,PopupRows.Num()*56.f+78);
 const FBox2f Place=MapPlace(F);
 const FVector2f At=Place.Min+PopupPoint*Place.GetSize();
 FVector2f Origin=At+FVector2f(24,-(Height+12)*.5f);
 if(Origin.X+Width>F.PreviewRoom.Max.X-8)Origin.X=At.X-24-Width;
 Origin.X=FMath::Clamp(Origin.X,F.PreviewRoom.Min.X+8,FMath::Max(F.PreviewRoom.Min.X+8,F.PreviewRoom.Max.X-Width-8));
 Origin.Y=FMath::Clamp(Origin.Y,F.PreviewRoom.Min.Y+8,FMath::Max(F.PreviewRoom.Min.Y+8,F.PreviewRoom.Max.Y-Height-8));
 return FBox2f(Origin,Origin+FVector2f(Width,Height));
}
FVector2f SEIWiki::PopupRowCenter(int32 Row) const
{
 const auto F=Layout(LastSize);const FBox2f Box=PopupBox(F);
 return FVector2f(Box.GetCenter().X,Box.Min.Y+14+F.ButtonH+10+Row*56+24-PopupScroll);
}
void SEIWiki::PaintPins(const FWikiFrame& F,const FGeometry& G,FSlateWindowElementList& Out,int32 Layer) const
{
 const float Scale=G.Scale;
 auto Disc=[&](const FVector2f& C,float R,const FLinearColor& Colour,int32 At){const FVector2f Size(R*2,R*2);FSlateBrush Brush=*WikiDisc();Brush.OutlineSettings.CornerRadii=FVector4(R,R,R,R);FSlateDrawElement::MakeBox(Out,At,G.ToPaintGeometry(Size,FSlateLayoutTransform(1/Scale,(C-FVector2f(R,R))/Scale)),&Brush,ESlateDrawEffect::None,Colour);};
 const auto Groups=PinGroups(F);
 for(int32 Pass=0;Pass<2;++Pass)
  for(const FWikiPinGroup& Group:Groups)
  {
   if(Group.bHighlight!=(Pass==1))continue;
   const FVector2f C=Group.Center;
   const float R=Group.Count>1?14.f:Group.bHighlight?9.f:6.f;
   if(Group.bExit)
   {
    // The exit's arrow, pointing out of the map.
    const FVector2f Shape[4]={FVector2f(0,-14),FVector2f(13,9),FVector2f(0,4),FVector2f(-13,9)};
    const float Cs=FMath::Cos(Group.Angle),Sn=FMath::Sin(Group.Angle);
    TArray<FVector2f> Points;for(const FVector2f& V:Shape)Points.Add((C+FVector2f(V.X*Cs-V.Y*Sn,V.X*Sn+V.Y*Cs))/Scale);
    const FSlateBrush* White=FCoreStyle::Get().GetBrush("WhiteBrush");
    const FSlateResourceHandle Handle=FSlateApplication::Get().GetRenderer()->GetResourceHandle(*White);
    TArray<FSlateVertex> Verts;TArray<SlateIndex> Indices;
    const FColor Fill(0x75,0xb5,0x48);
    const FSlateRenderTransform Transform=G.GetAccumulatedRenderTransform();
    for(const FVector2f& Point:Points){FSlateVertex V;V.Position=FVector2f(Transform.TransformPoint(Point));V.Color=Fill;V.TexCoords[0]=V.TexCoords[1]=V.TexCoords[2]=V.TexCoords[3]=.5f;V.MaterialTexCoords=FVector2f(.5f,.5f);Verts.Add(V);}
    Indices={0,1,2,0,2,3};
    FSlateDrawElement::MakeCustomVerts(Out,Layer,Handle,Verts,Indices,nullptr,0,0);
    TArray<FVector2f> Outline=Points;Outline.Add(Points[0]);
    FSlateDrawElement::MakeLines(Out,Layer+1,G.ToPaintGeometry(),Outline,ESlateDrawEffect::None,FLinearColor(FColor(0x28,0x44,0x21)),true,2/Scale);
   }
   else
   {
    Disc(C,R+2,FLinearColor(FColor(0xf4,0xea,0xd2)),Layer);
    Disc(C,R,Group.Tint,Layer+1);
    if(Group.bHighlight)
    {
     TArray<FVector2f> Ring;for(int32 A=0;A<=32;++A){const float Angle=A*2*PI/32;Ring.Add((C+FVector2f(FMath::Cos(Angle),FMath::Sin(Angle))*(R+5))/Scale);}
     FSlateDrawElement::MakeLines(Out,Layer+1,G.ToPaintGeometry(),Ring,ESlateDrawEffect::None,Group.Tint,true,2/Scale);
    }
   }
   if(Group.Count>1)
   {
    const FString Label=FString::FromInt(Group.Count);
    const float W=WikiWidth(Label,12);
    FSlateDrawElement::MakeText(Out,Layer+2,G.ToPaintGeometry(FVector2f(W+8,20),FSlateLayoutTransform(1/Scale,FVector2f(C.X-W*.5f,C.Y-7)/Scale)),Label,EIUIFont::WikiSans(12),ESlateDrawEffect::None,FLinearColor::White);
    if(EIUiState::Recording())EIUiState::WidgetLine(Label,FLinearColor::White,EIUIFont::WikiSans(12),C.X-W*.5f,C.Y-7,W,14,Layer+2);
   }
  }
}
TArray<SEIWiki::FHomeButton> SEIWiki::HomeButtons(const FWikiFrame& F) const
{
 TArray<FHomeButton> Out;
 const float U=F.U,Half=(F.Article.GetSize().X-28*U)*.5f;const FVector2f C=F.Article.Min-FVector2f(0,ArticleScroll);
 auto Route=[&](int32 Index,const TCHAR* Target,const TCHAR* Label,const TCHAR* Note)
 {
  FHomeButton B;const float Y=C.Y+(110+Index*153)*U;
  B.Box=FBox2f(FVector2f(C.X+130*U,Y),FVector2f(C.X+Half,Y+45*U));B.Target=Target;B.Label=EIWikiBrowseText::T(Label);B.Note=EIWikiBrowseText::T(Note);B.bRoute=true;Out.Add(B);
 };
 Route(0,TEXT("category/Items"),TEXT("Find equipment"),TEXT("Compare materials, find possible sources and plan a craft."));
 Route(1,TEXT("category/Spells"),TEXT("Build a spell"),TEXT("Combine runes and check the finished spell requirements."));
 {
  FHomeButton B;const float X=C.X+Half+28*U,Y=C.Y+354*U;
  B.Box=FBox2f(FVector2f(X,Y),FVector2f(X+Half,Y+39*U));B.Target=TEXT("category/Maps");B.Label=EIWikiBrowseText::T(TEXT("Explore the maps"));B.Note=EIWikiBrowseText::T(TEXT("Find exits, creatures and quest areas on the original maps."));Out.Add(B);
 }
 int32 Index=0;
 for(const FHomeRoute& Row:HomeRows)
 {
  FHomeButton B;const float Y=C.Y+(458+Index*57)*U;
  B.Target=Row.Target;B.Label=EIWikiBrowseText::T(Row.Label);B.Note=EIWikiBrowseText::T(Row.Note);B.bQuest=B.Target==TEXT("category/Quests");B.bRow=true;
  // 210 wide at least: a long translation widens it; an expanded icon adds nothing to a button's width.
  const float Wide=FMath::Max(210*U,WikiWidth(B.Label,F.ButtonPx)+16);
  B.Box=FBox2f(FVector2f(C.X,Y),FVector2f(C.X+Wide,Y+39*U));Out.Add(B);++Index;
 }
 return Out;
}

float SEIWiki::HomeScrollMax(const FWikiFrame& F) const
{
 // The lowest edge of the home page's rows and their notes, at no scroll.
 const int32 NotePx=FMath::RoundToInt(14*F.U);float Bottom=F.Article.Min.Y;
 for(const FHomeButton& B:HomeButtons(F))
 {
  float Y=B.Box.Max.Y;
  if(B.bRow)Y=FMath::Max(Y,B.Box.Min.Y+11*F.U+WikiPitch(NotePx)*WikiWrap(B.Note,F.Article.Max.X-(B.Box.Max.X+24*F.U),NotePx).Num());
  Bottom=FMath::Max(Bottom,Y);
 }
 return FMath::Max(0.f,Bottom+ArticleScroll-F.Article.Max.Y);
}

void SEIWiki::PaintHomeViews(const FWikiFrame& F,const FGeometry& G,FSlateWindowElementList& Out,int32 Layer) const
{
 const float Scale=G.Scale,U=F.U,Half=(F.Article.GetSize().X-28*U)*.5f;auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data || !Data->IsOpen())return;
 const FVector2f C=F.Article.Min-FVector2f(0,ArticleScroll);
 const auto Paint=[&](const FBox2f& R,const FSlateBrush* Brush,ESlateDrawEffect Effect){FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(R.GetSize(),FSlateLayoutTransform(1/Scale,R.Min/Scale)),Brush,Effect);};
 // The map: the part its zone covers, its aspect kept, in the column's 235 px.
 const auto& Map=HomeViews[2];
 if(Map.kind==ei::wiki::preview::Kind::Map)
 {
  const FString Value=UTF8_TO_TCHAR(Map.value.c_str());
  if(HomeImageFor!=Value){HomeImageFor=Value;HomeImage.Reset();ei::Image Image=EIWikiCampaign::Source(*Data).loadImage(Map.value);if(Image.valid()){Image.mips.resize(1);auto& Row=Image.mips[0];const size_t Pitch=size_t(Image.width)*4;if(Row.size()>=Pitch*Image.height)for(int Y=0;Y<Image.height/2;++Y)std::swap_ranges(Row.begin()+Y*Pitch,Row.begin()+(Y+1)*Pitch,Row.begin()+(Image.height-1-Y)*Pitch);HomeImage.Reset(EIUnreal::MakeTexture(Image,true,true));}
   if(HomeImage.IsValid()){HomeImageBrush=FSlateBrush();HomeImageBrush.SetResourceObject(HomeImage.Get());const auto Crop=ei::wiki::preview::mapCrop(Image.width,Image.height,Map.width,Map.height);HomeImageBrush.ImageSize=FVector2D(Crop.width,Crop.height);HomeImageBrush.SetUVRegion(FBox2f(FVector2f(0,1-float(Crop.height)/Image.height),FVector2f(float(Crop.width)/Image.width,1)));}}
  if(HomeImage.IsValid())
  {
   const FBox2f Room(FVector2f(C.X+Half+28*U,C.Y+110*U),FVector2f(C.X+Half+28*U+Half,C.Y+345*U));
   const FVector2f Size=FVector2f(HomeImageBrush.ImageSize);const float Fit=FMath::Min(Room.GetSize().X/FMath::Max(1.f,Size.X),Room.GetSize().Y/FMath::Max(1.f,Size.Y));const FVector2f Shown=Size*Fit,Min=Room.GetCenter()-Shown*.5f;
   Paint(FBox2f(Min,Min+Shown),&HomeImageBrush,ESlateDrawEffect::None);
  }
 }
 // The sword and the spell: ItemView cells of their own, as the page's preview.
 // PAR-4d7ddce: the browsed campaign's own sword and spell, as HomeViews are described from it (wiki_panel.gd reads
 // them in its _source scope); before, another campaign's home showed none.
 const ei::GameData& Browsed=EIWikiCampaign::Source(*Data);if(!Browsed.db)return;
 AEIPortraits* Stage=AEIPortraits::Get(World.Get());if(!Stage)return;
 const ei::talk::Frame Frame=ei::talk::fitFrame(LastSize.X,LastSize.Y);const FVector2f Origin(Frame.ox,Frame.oy);
 for(int32 I=0;I<2;++I)
 {
  const auto& View=HomeViews[I];if(View.kind!=ei::wiki::preview::Kind::Item)continue;
  const FBox2f Room(FVector2f(C.X,C.Y+(110+I*153)*U),FVector2f(C.X+112*U,C.Y+(243+I*153)*U));
  const FVector2f Point=(Room.Min-Origin)/Frame.k,Points=Room.GetSize()/Frame.k;
  ei::hud::ItemPlace Place=ei::camp::slotPlace(ei::hud::Rect{Point.X,Point.Y,Points.X,Points.Y},false,Frame,true,ei::camp::bagKind(*Browsed.db,View.value));
  if(UMaterialInstanceDynamic* Material=Stage->ItemView(WikiPreviewCell+1+I,PreviewAsset(UTF8_TO_TCHAR(View.value.c_str())),Place,Frame.k))
  {
   HomeItemBrush[I]=FSlateBrush();HomeItemBrush[I].SetResourceObject(Material);HomeItemBrush[I].ImageSize=FVector2D(Place.pixels.w,Place.pixels.h);
   // A spell's flat picture fills its slot; WikiPreview's fit leaves it 98 of the box's 112 px.
   FBox2f Shown(FVector2f(Place.pixels.x,Place.pixels.y),FVector2f(Place.pixels.x+Place.pixels.w,Place.pixels.y+Place.pixels.h));
   if(I==1){const FVector2f Middle=Room.GetCenter();Shown=FBox2f(Middle-FVector2f(59.4f,59.4f)*U,Middle+FVector2f(59.4f,59.4f)*U);}
   Paint(Shown,&HomeItemBrush[I],AEIPortraits::SlateEffect);
  }
 }
}

int32 SEIWiki::OnPaint(const FPaintArgs& Args, const FGeometry& G, const FSlateRect& Cull, FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bParentEnabled) const
{
 if (!bUp) return Layer;
 const float Scale = G.Scale;
 LastSize = FVector2f(G.GetLocalSize()) * Scale;
 const FWikiFrame F = Layout(LastSize); BuildLines(F);
 const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
 if(FieldFrame.IsValid() && FieldFrame->Grey.IsValid()){FieldBrush=FSlateBrush();FieldBrush.SetResourceObject(FieldFrame->Grey.Get());FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(),&FieldBrush);}
 // The viewport's pointer: the widget fills it.
 FVector2f Pointer(-1,-1);
 if(UGameViewportClient* Viewport=World.IsValid()?World->GetGameViewport():nullptr){FVector2D Mouse;if(Viewport->GetMousePosition(Mouse))Pointer=FVector2f(Mouse);}
 const bool bOverlay=(Workbench.IsValid() && Workbench->IsUp()) || (Planner.IsValid() && Planner->IsUp()) || LibraryUp();
 auto Paint = [&](const FBox2f& R,const FSlateBrush* Brush,int32 At=0) { FSlateDrawElement::MakeBox(Out, Layer+At, G.ToPaintGeometry(R.GetSize(), FSlateLayoutTransform(1 / Scale, R.Min / Scale)), Brush, ESlateDrawEffect::None, Brush->TintColor.GetSpecifiedColor()); };
 auto Box = [&](const FBox2f& R, FLinearColor Color) { FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(R.GetSize(), FSlateLayoutTransform(1 / Scale, R.Min / Scale)), White, ESlateDrawEffect::None, Color); };
 auto Draw = [&](const FString& S, const FVector2f& P, const FSlateFontInfo& Font, float Width, float Height, FLinearColor Color)
 {
  FSlateDrawElement::MakeText(Out, Layer + 2, G.ToPaintGeometry(FVector2f(Width+8,Height), FSlateLayoutTransform(1 / Scale,P / Scale)), S, Font, ESlateDrawEffect::None, Color);
 };
 // The theme's font.
 auto Text = [&](const FString& S, const FVector2f& P, int32 Px, FLinearColor Color){Draw(S,P,EIUIFont::WikiSans(Px),WikiWidth(S,Px),WikiPitch(Px)*2,Color);};
 // Interface800.font: the title, the page's heading and the home page's routes.
 auto Serif = [&](const FString& S, const FVector2f& P, int32 Px, FLinearColor Color){Draw(S,P,EIUIFont::Info(Px),EITutorial::TextWidth(S,Px),EIUIFont::LineHeight(Px)*2,Color);};
 auto Clip = [&](const FBox2f& R) { return FSlateClippingZone(G.ToPaintGeometry(R.GetSize(),FSlateLayoutTransform(1 / Scale,R.Min / Scale))); };
 // A button's caption, centred on its box.
 auto Caption = [&](const FString& S,const FBox2f& R,FLinearColor Color){Text(S,FVector2f(R.GetCenter().X-WikiWidth(S,F.ButtonPx)*.5f,R.GetCenter().Y-WikiPitch(F.ButtonPx)*.5f),F.ButtonPx,Color);};
 auto ToolButton = [&](const FBox2f& R,const FString& S,bool bOn,bool bPressed=false)
 {
  Paint(R,WikiDarkBrush(bPressed || (bOn && R.IsInside(Pointer))));Caption(S,R,!bOn?WikiOff:bPressed?WikiPressedText:WikiText);
 };
 auto IconKind = [&](int32 Kind,const FBox2f& R,FLinearColor Color)
 {
  // The SVG's view box, centred and its aspect kept: character and allod are drawn on 32, the rest on 60.
  const bool bSmallView=Kind<=1;
  const float Side=FMath::Min(R.GetSize().X,R.GetSize().Y),Unit=Side/(bSmallView?32:60);const FVector2f At=R.GetCenter()-FVector2f(Side,Side)*.5f;
  // Reported as Godot's cell: its TextureRect is a little taller than the picture it centres.
  if(EIUiState::Recording())EIUiState::WidgetPicture(WikiIconKinds[Kind],At.X,At.Y-(R.GetSize().Y>=Side?Side*(1.f/9.f)*.5f:0.f),Side,Side*(10.f/9.f),Layer+1);
  for(const FWikiIconLine& Line:WikiIconLines)
  {
   if(Line.Kind!=Kind)continue;
   TArray<FVector2f> Points;Points.Reserve(Line.Count);
   for(int32 I=0;I<Line.Count;++I)Points.Add((At+WikiIconPoints[Line.First+I]*Unit)/Scale);
   FSlateDrawElement::MakeLines(Out,Layer+1,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,Color,true,FMath::Max(1.f,(bSmallView?1.8f:2.5f)*Unit)/Scale);
  }
 };
 auto IconLine=[&](TArray<FVector2f> Points)
 {
  for(auto& Point:Points)Point/=Scale;
  FSlateDrawElement::MakeLines(Out,Layer+1,G.ToPaintGeometry(),Points,ESlateDrawEffect::None,WikiInk,true,2*F.K/Scale);
 };
 Paint(F.Panel,WikiPanelBrush());
 const bool bPlanning=Planner.IsValid() && Planner->IsUp();
 Serif(bPlanning?EIWikiPlannerText::T(TEXT("Build planner")):TEXT("Cursed Lands · ")+EIWikiBrowseText::T(TEXT("Game wiki")),F.Panel.Min+FVector2f(18,19),F.TitlePx,WikiText);
 if(!bPlanning)ToolButton(F.Back,EIWikiBrowseText::T(TEXT("Back")),Visits.back());
 ToolButton(F.Forward,EIWikiBrowseText::T(TEXT("Forward")),Visits.forward());
 ToolButton(F.Close,EIWikiBrowseText::T(TEXT("Close")),true);
 if(bPlanning)
 {
  const int32 PlanningTop=SCompoundWidget::OnPaint(Args,G,Cull,Out,Layer+3,Style,bParentEnabled);
  return PlanningTop;
 }
 if(auto* WikiData=UEIGameDataSubsystem::Get(World.Get()))for(int32 I=0;I<2;++I)
 {
  // Browse this campaign without changing the current game.
  const FString& Id=EIWikiCampaign::Campaigns()[I];const bool bOn=EIWikiCampaign::Selected(*WikiData)==Id,bAvailable=EIWikiCampaign::Available(*WikiData,Id);
  ToolButton(F.CampaignTab[I],EIWikiBrowseText::T(I==0?TEXT("Base game"):TEXT("Lost in Astral")),bAvailable,bOn);
 }
 ToolButton(F.Home,EIWikiBrowseText::T(TEXT("Contents")),true);
 Text(ResultsCaption(),F.Status.Min,FMath::RoundToInt(14*F.K),WikiMuted);
 // WikiResults: the visible rows, their icon, title and subtitle.
 Out.PushClip(Clip(F.List));
 const int32 RowUnder=F.List.IsInside(Pointer) && !bOverlay?FMath::FloorToInt((Pointer.Y-F.List.Min.Y+ListScroll)/F.Row):INDEX_NONE;
 const int32 TitlePx=FMath::RoundToInt(16*F.K),SubPx=FMath::RoundToInt(12*F.K);
 auto Trim=[&](const FString& S,int32 Px,float Width)
 {
  if(WikiWidth(S,Px)<=Width)return S;
  FString Cut=S;while(Cut.Len()>1 && WikiWidth(Cut+TEXT("…"),Px)>Width)Cut.LeftChopInline(1);
  return Cut+TEXT("…");
 };
 for (int32 I = FMath::Max(0,FMath::FloorToInt(ListScroll/F.Row)); I < Results.Num(); ++I)
 {
  const float Y = F.List.Min.Y + I*F.Row - ListScroll;
  if (Y > F.List.Max.Y) break;
  const FBox2f Row(FVector2f(F.List.Min.X,Y),FVector2f(F.List.Max.X,Y+F.RowHeight));
  Paint(Row,WikiRowBrush(Results[I]==Current || I==RowUnder));
  int32 Kind=UE_ARRAY_COUNT(WikiIconKinds)-1;
  const FString Prefix=Results[I].Left(FMath::Max(0,Results[I].Find(TEXT("/"))));
  for(int32 K=0;K<UE_ARRAY_COUNT(WikiIconKinds);++K)if(Prefix==WikiIconKinds[K])Kind=K;
  IconKind(Kind,FBox2f(Row.Min+FVector2f(8,12)*F.K,Row.Min+FVector2f(44,52)*F.K),WikiIcon);
  const float Room=F.List.GetSize().X-64*F.K;
  Text(Trim(Title(Results[I]),TitlePx,Room),Row.Min+FVector2f(52,9)*F.K,TitlePx,WikiText);
  const FString* Sub=Subtitles.Find(Results[I]);
  Text(Trim(Sub?*Sub:FString(),SubPx,Room),Row.Min+FVector2f(52,34)*F.K,SubPx,WikiMuted);
 }
 Out.PopClip();
 {
  // The list's scroll bar.
  const float Total=Results.Num()*F.Row-(F.Row-F.RowHeight),View=F.List.GetSize().Y;
  if(Total>View)
  {
   const float Height=FMath::Max(14.f,View*View/Total),At=F.List.Min.Y+(View-Height)*ListScroll/FMath::Max(1.f,Total-View);
   Paint(FBox2f(FVector2f(F.List.Max.X+1,At),FVector2f(F.List.Max.X+8,At+Height)),WikiPaperButton(false));
  }
 }
 // The reading surface.
 Paint(F.Paper,WikiPaperBrush());
 if(Current==TEXT("home"))
 {
  // WikiHome: the heading, three routes with their pictures, and the guide's rows, scrolled in the article.
  Out.PushClip(Clip(F.Article));
  const FVector2f C=F.Article.Min-FVector2f(0,ArticleScroll);const float U=F.U,Half=(F.Article.GetSize().X-28*U)*.5f;
  const int32 NotePx=FMath::RoundToInt(14*U),RoutePx=FMath::RoundToInt(25*U);
  Serif(EIWikiBrowseText::T(TEXT("Your field guide")),C,FMath::RoundToInt(46*U),WikiInk);
  Text(EIWikiBrowseText::T(TEXT("Find the right equipment, understand the rules and prepare for what lies ahead.")),C+FVector2f(0,69*U),FMath::RoundToInt(19*U),WikiIntro);
  PaintHomeViews(F,G,Out,Layer+1);
  {
   const FBox2f Rule(C+FVector2f(0,438*U),C+FVector2f(F.Article.GetSize().X,438*U+1));
   FSlateDrawElement::MakeBox(Out,Layer+1,G.ToPaintGeometry(Rule.GetSize(),FSlateLayoutTransform(1/Scale,Rule.Min/Scale)),White,ESlateDrawEffect::None,FLinearColor(FColor(0x7b,0x88,0x6a)));
  }
  for(const FHomeButton& B:HomeButtons(F))
  {
   Paint(B.Box,WikiPaperButton(B.Box.IsInside(Pointer) && !bOverlay),1);
   if(B.bRoute)Serif(B.Label,FVector2f(B.Box.Min.X+8*U,B.Box.Min.Y+7*U),RoutePx,WikiInk);
   else if(B.bQuest)Text(B.Label,FVector2f(B.Box.Min.X+(B.Box.GetSize().X+26*U-WikiWidth(B.Label,F.ButtonPx))*.5f,B.Box.GetCenter().Y-WikiPitch(F.ButtonPx)*.5f),F.ButtonPx,WikiInk);
   else Caption(B.Label,B.Box,WikiInk);
   if(B.bQuest){const FBox2f Icon(B.Box.Min+FVector2f(8,8)*U,B.Box.Min+FVector2f(31,31)*U);IconKind(4,Icon,WikiIcon);}
   const bool bRow=B.bRow;
   const float NoteX=bRow?B.Box.Max.X+24*U:B.Box.Min.X,NoteY=bRow?B.Box.Min.Y+11*U:B.Box.Max.Y+(B.bRoute?10:9)*U;
   float Y=NoteY;
   for(const FString& Line:WikiWrap(B.Note,F.Article.Max.X-NoteX,NotePx)){Text(Line,FVector2f(NoteX,Y),NotePx,WikiInk);Y+=WikiPitch(NotePx);}
  }
  Out.PopClip();
 }
 else
 {
  // WikiPanel's column: title, subtitle, the row of buttons, the version, then the article with its scroll bar.
  {
   float Ty=F.TitleY;const float HeadH=FMath::CeilToFloat(F.HeadPx*.891113f)+FMath::CeilToFloat(F.HeadPx*.216309f);
   for(const FString& Line:F.TitleLines){Serif(Line,FVector2f(F.Paper.Min.X+26,Ty),F.HeadPx,WikiInk);Ty+=HeadH;}
   const FString Subtitle=UTF8_TO_TCHAR(PageNow.subtitle.c_str());
   Text(Subtitle,FVector2f(F.Paper.Min.X+26,F.SubtitleY),FMath::RoundToInt(13*F.K),FLinearColor(FColor(0x63,0x70,0x57)));
   for(const FWikiAction& Row:F.Actions)
   {
    if(Row.Id==TEXT("plan")||Row.Id==TEXT("save")||Row.Id==TEXT("constructor"))continue;  // real buttons
    Paint(Row.Box,WikiPaperButton(Row.bOn || (Row.Box.IsInside(Pointer) && !bOverlay)),1);
    Caption(Row.Label,Row.Box,Row.bOn?FLinearColor(FColor(0x1b,0x30,0x1f)):WikiInk);
   }
   if(VersionChoices.Num()>1)Text(UTF8_TO_TCHAR(PageModel.versionTitle(ei::wiki::page::godotKey(TCHAR_TO_UTF8(*Current))).c_str()),F.VersionTitle.Min,FMath::RoundToInt(13*F.K),WikiInk);
  }
  Out.PushClip(Clip(F.Article));
  const float Top0=F.Article.Min.Y-ArticleScroll;
  for(const FWikiBand& Band:Bands)
  {
   const float Y0=Top0+Band.Y;
   if(Y0+Band.H<F.Article.Min.Y || Y0>F.Article.Max.Y)continue;
   const FBox2f BandBox(FVector2f(Band.X,Y0),FVector2f(Band.X+Band.W,Y0+Band.H));
   FSlateDrawElement::MakeBox(Out,Layer+1,G.ToPaintGeometry(BandBox.GetSize(),FSlateLayoutTransform(1/Scale,BandBox.Min/Scale)),White,ESlateDrawEffect::None,Band.bOdd?FLinearColor(FColor(0xe7,0xe6,0xd7)):FLinearColor(FColor(0xee,0xec,0xdf)));
  }
  for(FWikiFlowLine& L:Lines)
  {
   const float Y0=Top0+L.Y;
   if(Y0+L.H<F.Article.Min.Y || Y0>=F.Article.Max.Y-.5f)continue;
   // Slate rounds every glyph's advance, which opens and closes the gaps between words: each glyph stands
   // where the font's true advances put it, as Godot's text server places them at these sizes.
   if(!L.bGlyphs)
   {
    L.bGlyphs=true;L.Glyphs.Reset();
    for(int32 I=0;I<L.Pieces.Num();)
    {
     int32 End=I;FString Line;
     while(End<L.Pieces.Num() && L.Pieces[End].Style==L.Pieces[I].Style){Line+=L.Pieces[End].Text;++End;}
     const uint8 PieceStyle=L.Pieces[I].Style;const int32 Size=PieceStyle==2?F.SectionPx:F.Px;
     int32 At=0;
     while(At<Line.Len())
     {
      if(Line[At]==TEXT(' ')){++At;continue;}
      int32 Stop=At;while(Stop<Line.Len() && Line[Stop]!=TEXT(' '))++Stop;
      const FString Word=Line.Mid(At,Stop-At);
      const float Wx=L.Pieces[I].X+(At>0?WikiStyleWidth(Line.Left(At),PieceStyle,Size):0.f);
      float Sum=0;TArray<float> Advance;
      for(int32 C=0;C<Word.Len();++C){Advance.Add(WikiStyleWidth(Word.Mid(C,1),PieceStyle,Size));Sum+=Advance.Last();}
      const float Fit=Sum>0?WikiStyleWidth(Word,PieceStyle,Size)/Sum:1.f;
      float Cx=0;
      for(int32 C=0;C<Word.Len();++C){FWikiGlyph Glyph;Glyph.C=Word[C];Glyph.X=Wx+Cx;Glyph.Style=PieceStyle;L.Glyphs.Add(Glyph);Cx+=Advance[C]*Fit;}
      At=Stop;
     }
     I=End;
    }
   }
   {
    if(EIUiState::Recording())EIUiState::WidgetGlyphs(FBox2f(F.Article.Min-FVector2f(0,40),F.Article.Max+FVector2f(0,40)));
    for(const FWikiGlyph& Glyph:L.Glyphs)
    {
     const int32 Size=Glyph.Style==2?F.SectionPx:F.Px;
     FSlateDrawElement::MakeText(Out,Layer+2,G.ToPaintGeometry(FVector2f(Size*2.f,L.H+4),FSlateLayoutTransform(1/Scale,FVector2f(FMath::RoundToFloat(Glyph.X),Y0)/Scale)),FString::Chr(Glyph.C),WikiStyleFont(Glyph.Style,Size),ESlateDrawEffect::None,WikiInk);
    }
   }
   // The whole line as one text where one font runs through it; a link is that text with a line under its part.
   for(int32 I=0;I<L.Pieces.Num();)
   {
    int32 End=I;FString Line;
    while(End<L.Pieces.Num() && L.Pieces[End].Style==L.Pieces[I].Style){Line+=L.Pieces[End].Text;++End;}
    const uint8 PieceStyle=L.Pieces[I].Style;const int32 Size=PieceStyle==2?F.SectionPx:F.Px;
    const FString Trimmed=Line.TrimEnd();
    if(!Trimmed.IsEmpty())
    {
     // What the recorder reads: the line's words at their true widths.
     const FSlateFontInfo LineFont=WikiStyleFont(PieceStyle,Size);
     float Wx=L.Pieces[I].X;int32 At=0;
     while(At<Trimmed.Len())
     {
      int32 End2=At;while(End2<Trimmed.Len() && Trimmed[End2]!=TEXT(' '))++End2;
      if(End2>At)
      {
       const FString Word=Trimmed.Mid(At,End2-At);
       Wx+=WikiStyleWidth(Word,PieceStyle,Size);
      }
      At=End2;
      int32 Spaces=0;while(At<Trimmed.Len() && Trimmed[At]==TEXT(' ')){++At;++Spaces;}
      if(Spaces)Wx+=WikiStyleWidth(FString::ChrN(Spaces,TEXT(' ')),PieceStyle,Size);
     }
     if(EIUiState::Recording())EIUiState::WidgetLine(Trimmed,WikiInk,LineFont,L.Pieces[I].X,Y0,Wx-L.Pieces[I].X,L.H-5,Layer+2);
    }
    for(;I<End;++I)
    {
     const FWikiPiece& Piece=L.Pieces[I];
     if(Piece.Link.IsEmpty())continue;
     const FString Word=Piece.Text.TrimEnd();
     const float Base=Y0+FMath::CeilToFloat(Size*.905273f)+FMath::Max(1.f,FMath::RoundToFloat(Size*.08f));
     const FBox2f Rule(FVector2f(Piece.X,Base),FVector2f(Piece.X+WikiStyleWidth(Word,PieceStyle,Size),Base+FMath::Max(1.f,FMath::RoundToFloat(Size/16.f))));
     FSlateDrawElement::MakeBox(Out,Layer+2,G.ToPaintGeometry(Rule.GetSize(),FSlateLayoutTransform(1/Scale,Rule.Min/Scale)),White,ESlateDrawEffect::None,WikiInk);
    }
   }
  }
  Out.PopClip();
  if(bFlowScrolls)
  {
   const FBox2f Track(FVector2f(F.Article.Max.X-8,F.Article.Min.Y),F.Article.Max);
   Paint(Track,WikiBarBrush(false));
   const float View=Track.GetSize().Y,Grab=FMath::Max(16.f,View*View/FMath::Max(1.f,FlowHeight)),At=Track.Min.Y+(View-Grab)*ArticleScroll/FMath::Max(1.f,FlowHeight-View);
   Paint(FBox2f(FVector2f(Track.Min.X,At),FVector2f(Track.Max.X,At+Grab)),WikiBarBrush(true));
  }
 }
 if(!PageNow.preview.kind.empty() && Current!=TEXT("home") && !bOverlay)
 {
  // WikiPanel._preview_box.
  const auto& PreviewInfo=PageNow.preview;
  const FString ModelTitleText=PageT(PreviewInfo.kind=="map"?"Map overview":PreviewInfo.kind=="scene"?"Original location scene":"3D preview");
  const int32 SmallPx=FMath::RoundToInt(13*F.K);
  Text(ModelTitleText,FVector2f(F.ModelTitle.GetCenter().X-WikiWidth(ModelTitleText,SmallPx)*.5f,F.ModelTitle.Min.Y),SmallPx,FLinearColor(FColor(0x63,0x70,0x57)));
  PaintPreview(F,G,Out,Layer+1);
  if(PreviewInfo.kind=="scene" && F.ViewLocation.bIsValid){Paint(F.ViewLocation,WikiPaperButton(F.ViewLocation.IsInside(Pointer)),2);Caption(PageT("View location"),F.ViewLocation,WikiInk);}
  for(int32 I=0;I<5;++I)
  {
   const FBox2f& R=F.PreviewControl[I];if(R.GetSize().X<=0)continue;
   Paint(R,WikiPaperButton(R.IsInside(Pointer)),1);
  }
  for(int32 I=0;I<2;++I)
   {
    // icons/wiki/turn-left.svg and turn-right.svg, 20 units: a three-quarter arc and its head.
    if(F.PreviewControl[I].GetSize().X<=0)continue;
    const FVector2f Mid=F.PreviewControl[I].GetCenter();const float Dir=I==0?1.f:-1.f;
    const auto Svg=[&](float X,float Y){return Mid+FVector2f((X-10)*Dir,Y-10);};
    TArray<FVector2f> Arc;
    const FVector2f Centre(10,10);
    for(int32 A=0;A<=24;++A){const float Angle=FMath::DegreesToRadians(-160.f+A/24.f*270.f);Arc.Add(Svg(Centre.X+6*FMath::Cos(Angle),Centre.Y+6*FMath::Sin(Angle)));}
    IconLine(Arc);
    IconLine({Svg(4,4),Svg(4,8),Svg(8,8)});
   }
  Caption(TEXT("+"),F.PreviewControl[2],WikiInk);
  Caption(TEXT("−"),F.PreviewControl[3],WikiInk);
  Caption(EIWikiBrowseText::T(TEXT("Reset view")),F.PreviewControl[4],WikiInk);
  for(const FWikiAction& Check:F.MapChecks)
  {
   Paint(Check.Box,WikiCheckBrush(Check.bOn),1);
   Text(Check.Label,FVector2f(Check.Box.Min.X+8,Check.Box.GetCenter().Y-WikiPitch(F.ButtonPx)*.5f),F.ButtonPx,Check.bOn?FLinearColor(FColor(0x1b,0x30,0x1f)):WikiInk);
   const FVector2f PillAt(Check.Box.Max.X-8-29,Check.Box.GetCenter().Y-7.5f);
   const FBox2f Pill(PillAt,PillAt+FVector2f(29,15));
   Paint(Pill,WikiToggleBrush(Check.bOn,false),2);
   const FVector2f KnobAt=Check.bOn?FVector2f(Pill.Max.X-13.5f,Pill.Min.Y+2):FVector2f(Pill.Min.X+1.5f,Pill.Min.Y+2);
   Paint(FBox2f(KnobAt,KnobAt+FVector2f(11,11)),WikiToggleBrush(Check.bOn,true),3);
  }
  const auto Notes=[&](const char* Line,const FBox2f& R){if(R.GetSize().Y<=0)return;float Ny=R.Min.Y;for(const FString& Row:WikiWrap(PageT(Line),R.GetSize().X,SmallPx)){Text(Row,FVector2f(R.Min.X,Ny),SmallPx,WikiInk);Ny+=WikiSansH(SmallPx);}};
  Notes("This game data has no model for this entry.",F.UnavailableNote);
  Notes("Authored appearance; this material has no separate texture.",F.RepresentativeNote);
 }
 if(EIUiState::Recording())
 {
  const auto Report=[&](const TSharedPtr<SEditableTextBox>& Edit,const FBox2f& R)
  {
   if(!Edit.IsValid() || !Edit->GetVisibility().IsVisible() || R.GetSize().X<=0)return;
   // The empty box's hint is painted below, where the recorder reads it.
   if(Edit->GetText().IsEmpty())return;
   const FString Shown=Edit->GetText().ToString();
   const float H=WikiSansH(F.ButtonPx);
   EIUiState::WidgetLine(Shown,WikiInk,EIUIFont::WikiSans(F.ButtonPx),R.Min.X+8,R.GetCenter().Y-H*.5f,WikiWidth(Shown,F.ButtonPx),H,Layer+3);
  };
  Report(QueryBox,F.Search);
  Report(MapSearchBox,F.MapSearch);
 }
 const int32 Top=SCompoundWidget::OnPaint(Args,G,Cull,Out,Layer+3,Style,bParentEnabled);
 // LineEdit's placeholder: Slate's own hint is its text at a third of the opacity, not Godot's colours.
 {
  const auto Hint=[&](const TSharedPtr<SEditableTextBox>& Edit,const FBox2f& R,const FString& Words,const FLinearColor& Color)
  {
   if(!Edit.IsValid() || !Edit->GetVisibility().IsVisible() || R.GetSize().X<=0 || !Edit->GetText().IsEmpty())return;
   const float H=WikiSansH(F.ButtonPx);
   FSlateDrawElement::MakeText(Out,Top+1,G.ToPaintGeometry(FVector2f(R.GetSize().X,H+4),FSlateLayoutTransform(1/Scale,FVector2f(R.Min.X+8,FMath::RoundToFloat(R.GetCenter().Y-H*.5f))/Scale)),Words,EIUIFont::WikiSans(F.ButtonPx),ESlateDrawEffect::None,Color);
  };
  Hint(QueryBox,F.Search,EIWikiBrowseText::T(TEXT("Search the wiki…")),WikiMuted);
  Hint(MapSearchBox,F.MapSearch,PageT("Filter creatures by name…"),FLinearColor(FColor(0x65,0x71,0x5a)));
 }
 // WikiPreview._select_pins: the list over the map.
 int32 TopLayer=Top+1;
 if(!PopupRows.IsEmpty() && !bOverlay)
 {
  const FBox2f PopBox=PopupBox(F);
  const auto OnTop=[&](const FBox2f& R,const FSlateBrush* Brush){Paint(R,Brush,TopLayer-Layer);};
  OnTop(FBox2f(PopBox.Min+FVector2f(-6,-1),PopBox.Max+FVector2f(6,12)),WikiPopupShade());
  OnTop(PopBox,WikiPopupBrush());
  ++TopLayer;
  const auto PopText=[&](const FString& S,const FBox2f& R)
  {
   const float W=WikiWidth(S,F.ButtonPx);
   FSlateDrawElement::MakeText(Out,TopLayer+1,G.ToPaintGeometry(FVector2f(W+8,WikiPitch(F.ButtonPx)*2),FSlateLayoutTransform(1/Scale,FVector2f(R.GetCenter().X-W*.5f,R.GetCenter().Y-WikiPitch(F.ButtonPx)*.5f)/Scale)),S,EIUIFont::WikiSans(F.ButtonPx),ESlateDrawEffect::None,WikiInk);
  };
  const FBox2f CloseRow(PopBox.Min+FVector2f(14,14),FVector2f(PopBox.Max.X-14,PopBox.Min.Y+14+F.ButtonH));
  OnTop(CloseRow,WikiPaperButton(CloseRow.IsInside(Pointer)));PopText(EIWikiBrowseText::T(TEXT("Close")),CloseRow);
  Out.PushClip(Clip(PopBox));
  for(int32 Row=0;Row<PopupRows.Num();++Row)
  {
   const float RowY=CloseRow.Max.Y+10+Row*56-PopupScroll;
   const FBox2f R(FVector2f(CloseRow.Min.X,RowY),FVector2f(CloseRow.Max.X,RowY+48));
   if(R.Max.Y<CloseRow.Max.Y || R.Min.Y>PopBox.Max.Y-8)continue;
   OnTop(R,WikiPaperButton(R.IsInside(Pointer)));PopText(PopupRows[Row].Label,R);
  }
  Out.PopClip();
  TopLayer+=2;
 }
 // TipLayer: a result row's title and category at the pointer (WikiPanel._fill_results), the page's own tips.
 FString RowTipText=Results.IsValidIndex(RowUnder)?Title(Results[RowUnder])+TEXT(" · ")+EIWikiBrowseText::T(UTF8_TO_TCHAR(Pages.count(TCHAR_TO_UTF8(*Results[RowUnder]))?Pages.at(TCHAR_TO_UTF8(*Results[RowUnder])).category.c_str():"")):FString();
 if(RowTipText.IsEmpty() && !bOverlay)RowTipText=TipUnder(F,Pointer);
 EITip::Update(RowTip,Pointer,RowTipText);
 const auto TipPx=[&](float X,float Y,float W,float H){return G.ToPaintGeometry(FVector2f(W,H),FSlateLayoutTransform(1/Scale,FVector2f(X,Y)/Scale));};
 return EITip::Paint(Out,TopLayer,TipPx,LastSize,RowTip);
}

FString SEIWiki::TipUnder(const FWikiFrame& F,const FVector2f& P) const
{
 // wiki_panel.gd:254-257: the campaign tabs' tips (PAR-bc72622).
 for(int32 I=0;I<2;++I)if(F.CampaignTab[I].IsInside(P))
 {
  auto* TabData=UEIGameDataSubsystem::Get(World.Get());
  const bool bAvailable=TabData && EIWikiCampaign::Available(*TabData,EIWikiCampaign::Campaigns()[I]);
  return PageT(bAvailable?"Browse this campaign without changing the current game.":"Install this campaign through Game files to browse its wiki.");
 }
 if(Current==TEXT("home") || PageNow.preview.kind.empty() || !F.Preview.IsInside(P))return {};
 if(!PopupRows.IsEmpty() && PopupBox(F).IsInside(P))return {};
 for(const FWikiAction& Check:F.MapChecks)if(Check.Box.IsInside(P))return PageT("Show authored map markers. Quest and creature positions may reveal spoilers.");
 if(!F.PreviewRoom.IsInside(P))return {};
 if(PageNow.preview.kind=="map")
 {
  const auto Groups=PinGroups(F);
  for(int32 I=Groups.Num()-1;I>=0;--I)if(FMath::Abs(P.X-Groups[I].Center.X)<=18 && FMath::Abs(P.Y-Groups[I].Center.Y)<=18)return Groups[I].Names;
  return PageT("Drag to pan. Scroll to zoom.");
 }
 if(PageNow.preview.kind=="scene")return F.ViewLocation.IsInside(P)?PageT("Load the original scenery for this location."):PageT("Scroll to zoom.");
 return PageT("Drag to rotate. Scroll to zoom. The buttons also work with touch and a controller.");
}
void SEIWiki::ClickAt(const FVector2f& P)
{
 if(LibraryUp())return;
 const auto F = Layout(LastSize);
 if(!PopupRows.IsEmpty())
 {
  // A popup panel: its own buttons, and anywhere else only closes it.
  const FBox2f PopBox=PopupBox(F);
  if(PopBox.IsInside(P))
  {
   const FBox2f CloseRow(PopBox.Min+FVector2f(14,14),FVector2f(PopBox.Max.X-14,PopBox.Min.Y+14+F.ButtonH));
   if(CloseRow.IsInside(P)){PopupRows.Reset();return;}
   for(int32 Row=0;Row<PopupRows.Num();++Row)
   {
    const float RowY=CloseRow.Max.Y+10+Row*56-PopupScroll;
    if(P.Y>=RowY && P.Y<RowY+48){const FString Key=PopupRows[Row].Key;PopupRows.Reset();Navigate(Key);return;}
   }
   return;
  }
  PopupRows.Reset();return;
 }
 if (F.Close.IsInside(P)) { Close(); return; }
 if (F.Back.IsInside(P)) HistoryStep(-1);
 if (F.Forward.IsInside(P)) HistoryStep(1);
 if (F.Home.IsInside(P)) Home();
 // wiki_panel.gd:254-257: the tab of a campaign that is not installed is disabled (drawn dim, its tip says why).
 for(int32 I=0;I<2;++I)if(F.CampaignTab[I].IsInside(P))
 {
  auto* TabData=UEIGameDataSubsystem::Get(World.Get());
  if(TabData && EIWikiCampaign::Available(*TabData,EIWikiCampaign::Campaigns()[I]))SelectCampaign(EIWikiCampaign::Campaigns()[I]);
 }
 // PAR-ef496be, CL-653 (WikiPreview.load_scene): the press loads the location's scene, which the preview then draws;
 // one that cannot load is answered as wiki_panel.gd does: the button goes and the page says so.
 if(Current!=TEXT("home") && PageNow.preview.kind=="scene" && F.ViewLocation.bIsValid && F.ViewLocation.IsInside(P)){if(!OpenScene())bPreviewFailed=true;LinesFor.Reset();return;}
 if (F.List.IsInside(P))
 {
  const int32 I = FMath::FloorToInt((P.Y-F.List.Min.Y+ListScroll)/F.Row);
  if (Results.IsValidIndex(I)) Navigate(Results[I]);
 }
 if(Current==TEXT("home"))
 {
  if(F.Article.IsInside(P))for(const FHomeButton& B:HomeButtons(F))if(B.Box.IsInside(P)){Navigate(B.Target);return;}
  return;
 }
 for(const FWikiAction& Row:F.Actions)if(Row.Box.IsInside(P)){DoAction(Row.Id);return;}
 for(const FWikiAction& Check:F.MapChecks)if(Check.Box.IsInside(P)){MapKinds[FCString::Atoi(*Check.Id)]=!MapKinds[FCString::Atoi(*Check.Id)];return;}
 FString Link;
 if(ModelLinkAt(F,P,&Link)){Navigate(Link);return;}
 if(bFlowScrolls && P.X>=F.Article.Max.X-8 && F.Article.IsInside(P))
 {
  // The bar's track pages; the grabber drags.
  const float View=F.Article.GetSize().Y,Grab=FMath::Max(16.f,View*View/FMath::Max(1.f,FlowHeight)),At=F.Article.Min.Y+(View-Grab)*ArticleScroll/FMath::Max(1.f,FlowHeight-View);
  if(P.Y<At)SetArticleScroll(ArticleScroll-View);else if(P.Y>At+Grab)SetArticleScroll(ArticleScroll+View);
 }
}

FReply SEIWiki::OnMouseButtonDown(const FGeometry& G,const FPointerEvent& E)
{
 if(LibraryUp())return FReply::Handled();
 const FVector2f At=FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition()))*G.Scale;
 EITip::Press(RowTip);
 const auto DownFrame=Layout(LastSize);
 if(PopupRows.IsEmpty() && E.GetEffectingButton()==EKeys::LeftMouseButton && Current!=TEXT("home") && !PageNow.preview.kind.empty())
 {
  // WikiPreview._gui_input: a held left button turns the figure under it or pans the map; a marker takes its own press.
  const bool bMap=PageNow.preview.kind=="map";
  if(DownFrame.PreviewRoom.IsInside(At) && (PreviewTurns() || bMap))
  {
   PendingPin=INDEX_NONE;bMapPressMoved=false;
   if(bMap)
   {
    const auto Groups=PinGroups(DownFrame);
    for(int32 I=Groups.Num()-1;I>=0;--I)if(FMath::Abs(At.X-Groups[I].Center.X)<=18 && FMath::Abs(At.Y-Groups[I].Center.Y)<=18){PendingPin=I;break;}
   }
   bPreviewDrag=PendingPin==INDEX_NONE;
   return FReply::Handled().CaptureMouse(AsShared()).SetUserFocus(AsShared());
  }
 }
 if(E.GetEffectingButton()==EKeys::LeftMouseButton && bFlowScrolls && At.X>=DownFrame.Article.Max.X-8 && DownFrame.Article.IsInside(At))
 {
  const float View=DownFrame.Article.GetSize().Y,Grab=FMath::Max(16.f,View*View/FMath::Max(1.f,FlowHeight)),Bar=DownFrame.Article.Min.Y+(View-Grab)*ArticleScroll/FMath::Max(1.f,FlowHeight-View);
  if(At.Y>=Bar && At.Y<=Bar+Grab){bBarDrag=true;return FReply::Handled().CaptureMouse(AsShared()).SetUserFocus(AsShared());}
 }
 ClickAt(At); return FReply::Handled().SetUserFocus(AsShared());
}
FReply SEIWiki::OnMouseMove(const FGeometry& G,const FPointerEvent& E)
{
 if(bBarDrag)
 {
  if(!E.IsMouseButtonDown(EKeys::LeftMouseButton)){bBarDrag=false;return FReply::Handled().ReleaseMouseCapture();}
  const auto F=Layout(LastSize);const float View=F.Article.GetSize().Y,Grab=FMath::Max(16.f,View*View/FMath::Max(1.f,FlowHeight));
  SetArticleScroll(ArticleScroll+E.GetCursorDelta().Y*(FlowHeight-View)/FMath::Max(1.f,View-Grab));
  return FReply::Handled();
 }
 if(PendingPin!=INDEX_NONE)
 {
  // Moved off its marker, a press is no press.
  const FVector2f At=FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition()))*G.Scale;
  const auto Groups=PinGroups(Layout(LastSize));
  if(!Groups.IsValidIndex(PendingPin) || FMath::Abs(At.X-Groups[PendingPin].Center.X)>18 || FMath::Abs(At.Y-Groups[PendingPin].Center.Y)>18)bMapPressMoved=true;
  return FReply::Handled();
 }
 if(!bPreviewDrag)return FReply::Unhandled();
 if(!E.IsMouseButtonDown(EKeys::LeftMouseButton)){bPreviewDrag=false;return FReply::Handled().ReleaseMouseCapture();}
 if(PageNow.preview.kind=="map")
 {
  const auto F=Layout(LastSize);const FVector2f Box=F.PreviewRoom.GetSize(),Bounds=(Box/FMath::Max(.01f,PreviewZoom)-Box)*.5f;
  MapPan+=FVector2f(E.GetCursorDelta());
  MapPan=FVector2f(FMath::Clamp(MapPan.X,-Bounds.X,Bounds.X),FMath::Clamp(MapPan.Y,-Bounds.Y,Bounds.Y));
  return FReply::Handled();
 }
 TurnPreview(E.GetCursorDelta().X/FMath::Max(.01f,Layout(LastSize).K)*ei::wiki::preview::DragTurnPerPoint);
 return FReply::Handled();
}
FReply SEIWiki::OnMouseButtonUp(const FGeometry&,const FPointerEvent& E)
{
 if(E.GetEffectingButton()!=EKeys::LeftMouseButton)return FReply::Unhandled();
 if(bBarDrag){bBarDrag=false;return FReply::Handled().ReleaseMouseCapture();}
 if(PendingPin!=INDEX_NONE)
 {
  const int32 Pressed=PendingPin;PendingPin=INDEX_NONE;
  if(!bMapPressMoved)PressPinAt(Pressed);
  return FReply::Handled().ReleaseMouseCapture();
 }
 if(!bPreviewDrag)return FReply::Unhandled();
 bPreviewDrag=false;
 return FReply::Handled().ReleaseMouseCapture();
}
void SEIWiki::OnMouseCaptureLost(const FCaptureLostEvent&){bPreviewDrag=false;bBarDrag=false;PendingPin=INDEX_NONE;}
FCursorReply SEIWiki::OnCursorQuery(const FGeometry& G,const FPointerEvent& E) const
{
 // RichTextLabel: the hand over a link.
 if(!bUp || Current==TEXT("home"))return FCursorReply::Unhandled();
 const FVector2f At=FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition()))*G.Scale;
 return ModelLinkAt(Layout(LastSize),At,nullptr)?FCursorReply::Cursor(EMouseCursor::Hand):FCursorReply::Unhandled();
}
FReply SEIWiki::OnMouseWheel(const FGeometry& G,const FPointerEvent& E)
{
 if(LibraryUp())return FReply::Handled();
 const auto F=Layout(LastSize); const float Step=-E.GetWheelDelta()*F.Row*3;
 const auto P=FVector2f(G.AbsoluteToLocal(E.GetScreenSpacePosition()))*G.Scale;
 if(!PopupRows.IsEmpty() && PopupBox(F).IsInside(P)){PopupScroll=FMath::Clamp(PopupScroll-E.GetWheelDelta()*56,0.f,FMath::Max(0.f,PopupRows.Num()*56.f-260.f));return FReply::Handled();}
 if(!PageNow.preview.kind.empty() && Current!=TEXT("home") && F.PreviewRoom.IsInside(P)){ZoomPreview(E.GetWheelDelta()>0?ei::wiki::preview::ZoomIn:ei::wiki::preview::ZoomOut);return FReply::Handled();}
 if (F.List.IsInside(P)) ListScroll=FMath::Clamp(ListScroll+Step,0.f,FMath::Max(0.f,Results.Num()*F.Row-(F.Row-F.RowHeight)-F.List.GetSize().Y));
 // RichTextLabel: a sixteenth of the page a notch.
 else SetArticleScroll(ArticleScroll-E.GetWheelDelta()*F.Article.GetSize().Y/16);
 return FReply::Handled();
}
FReply SEIWiki::OnPreviewKeyDown(const FGeometry&,const FKeyEvent& E)
{
 const auto K=E.GetKey();
 if(LibraryUp()){if(K==EKeys::Escape && !FSlateApplication::Get().AnyMenusVisible()){Library->Escape();return FReply::Handled();}if(E.IsControlDown()&&K==EKeys::F){Library->FocusInput();return FReply::Handled();}return FReply::Unhandled();}
 if(Planner.IsValid() && Planner->IsUp()){if(K==EKeys::Escape && !FSlateApplication::Get().AnyMenusVisible()){ClosePlanner();return FReply::Handled();}if(E.IsControlDown() && K==EKeys::F){Planner->FocusQuery();return FReply::Handled();}return FReply::Unhandled();}
 if(Workbench.IsValid() && Workbench->IsUp()) {
  if(K==EKeys::Escape && !FSlateApplication::Get().AnyMenusVisible()){CloseWorkbench();return FReply::Handled();}
  if(E.IsControlDown() && K==EKeys::F){Workbench->FocusQuery();return FReply::Handled();}
  return FReply::Unhandled();
 }
 if(E.IsControlDown() && K==EKeys::F){FocusQuery();return FReply::Handled();}
 if(E.IsControlDown() && K==EKeys::R){Reload();return FReply::Handled();}
 if(E.IsAltDown() && K==EKeys::Left){HistoryStep(-1);return FReply::Handled();}
 if(E.IsAltDown() && K==EKeys::Right){HistoryStep(1);return FReply::Handled();}
 if(E.IsAltDown() && K==EKeys::Home){Home();return FReply::Handled();}
 if(K==EKeys::Escape && !PopupRows.IsEmpty()){PopupRows.Reset();return FReply::Handled();}
 if(K==EKeys::Escape && !FSlateApplication::Get().AnyMenusVisible()){Close();return FReply::Handled();}
 return FReply::Unhandled();
}
FReply SEIWiki::OnKeyDown(const FGeometry&,const FKeyEvent& E)
{
 const auto K=E.GetKey();
 if(LibraryUp() || (Workbench.IsValid() && Workbench->IsUp()) || (Planner.IsValid() && Planner->IsUp()))return K==EKeys::Tab?FReply::Unhandled():FReply::Handled();
 if(K==EKeys::Enter && !Results.IsEmpty())Navigate(Results[0]);
 else if(K==EKeys::Up || K==EKeys::Down)
 {
  const int32 I=Results.IndexOfByKey(Current)+(K==EKeys::Up?-1:1);
  if(Results.IsValidIndex(I)){Navigate(Results[I]);const auto F=Layout(LastSize);ListScroll=FMath::Max(0.f,I*F.Row-F.List.GetSize().Y*.5f);}
 }
 else if(K==EKeys::PageDown || K==EKeys::PageUp)
 {
  const auto F=Layout(LastSize);SetArticleScroll(ArticleScroll+(K==EKeys::PageDown?1:-1)*F.Article.GetSize().Y*.8f);
 }
 else if(K==EKeys::Tab)return FReply::Unhandled(); // Slate focus traversal
 else return FReply::Handled(); // preserve the modal widget's gameplay-key ownership
 return FReply::Handled();
}

// Library callbacks own records/snapshots by value. They never lend row or
// widget-member references across a synchronous modal teardown.
bool SEIWiki::LibraryUp()const{return Library.IsValid() && Library->IsUp();}
void SEIWiki::LibraryClosed(){
 if(!bUp || !FSlateApplication::IsInitialized())return;
 if(const auto Previous=LibraryPreviousFocus.Pin();Previous.IsValid() && Previous->GetVisibility().IsVisible() && Previous->IsEnabled())FSlateApplication::Get().SetKeyboardFocus(Previous,EFocusCause::SetDirectly);
 else if(Planner.IsValid() && Planner->IsUp())FSlateApplication::Get().SetKeyboardFocus(Planner,EFocusCause::SetDirectly);
 else if(Workbench.IsValid() && Workbench->IsUp())FSlateApplication::Get().SetKeyboardFocus(Workbench,EFocusCause::SetDirectly);
 else FSlateApplication::Get().SetKeyboardFocus(AsShared(),EFocusCause::SetDirectly);
 LibraryPreviousFocus.Reset();
}
void SEIWiki::OpenLibrary(){if(!bUp || !Library.IsValid() || LibraryUp())return;LibraryPreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();Library->Open();Library->FocusInput();}
std::optional<ei::wiki::library::Record> SEIWiki::CreationSnapshot()const{
 auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!bUp || !Data || !Data->IsOpen())return {};
 ei::wiki::library::Record Record;
 if(Planner.IsValid() && Planner->IsUp() && Planner->CurrentPlan()){
  Record.type="character";Record.name=TCHAR_TO_UTF8(*EIWikiLibraryText::T(TEXT("Character build")));Record.plan=*Planner->CurrentPlan();return Record;
 }
 const auto Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));if(!Reference.View)return {};Reference.View->language=TCHAR_TO_UTF8(*EIText::Language());Record.plan=ei::wiki::plan::blank(EIWikiReference::Campaign(EIWikiCampaign::Source(*Data)));FString Specification;
 if(Workbench.IsValid() && Workbench->IsUp()){
  const auto& Draft=Workbench->DraftState();const auto& Value=Workbench->Values();if(!Value.valid || !Value.applicable)return {};
  Specification=(Draft.mode==ei::wiki::constructor::Mode::Spell?TEXT("spell:"):TEXT(""))+FString(UTF8_TO_TCHAR(Value.result.c_str()));
 }else{
  if(!CanAddPlan())return {};Specification=Variant;
  if(Current.StartsWith(TEXT("spell/")))Specification=TEXT("spell:")+FString(UTF8_TO_TCHAR(ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Current.Mid(6))).c_str()));
  else if(Specification.IsEmpty())Specification=UTF8_TO_TCHAR(ei::wiki::variants::defaultItem(*Reference.View,ei::wiki::browse::uriDecode(TCHAR_TO_UTF8(*Current.Mid(5)))).c_str());
 }
 if(EIWikiPlanJson::Append(*Reference.View,Pages,Record.plan,Specification,TEXT("inventory"))!=EIWikiPlanJson::AddResult::Added)return {};
 const auto Totals=ei::wiki::plan::totals(*Reference.View,Pages,Record.plan);if(Totals.rows.size()!=1 || !Totals.rows[0].valid)return {};
 Record.type=Record.plan.entries[0].key.rfind("spell/",0)==0?"spell":"item";Record.name=Totals.rows[0].title;return Record;
}
void SEIWiki::SaveCurrentCreation(){
 if(!bUp || !Library.IsValid() || LibraryUp())return;const auto Snapshot=CreationSnapshot();if(!Snapshot){CreationStatus=EIWikiLibraryText::T(TEXT("This creation is invalid and cannot be saved."));return;}
 LibraryPreviousFocus=FSlateApplication::Get().GetKeyboardFocusedWidget();Library->SaveCreation(Snapshot->plan,UTF8_TO_TCHAR(Snapshot->type.c_str()),UTF8_TO_TCHAR(Snapshot->name.c_str()));Library->FocusInput();
}
void SEIWiki::CreationSaved(){
 const auto Message=EIWikiLibraryText::T(TEXT("Saved on this device. Find it in Saved creations."));
 if(Planner.IsValid() && Planner->IsUp())Planner->NotifyLocalized(Message);else if(Workbench.IsValid() && Workbench->IsUp())Workbench->NotifyLocalized(Message);else CreationStatus=Message;
}
void SEIWiki::LoadCreation(ei::wiki::library::Record Record,bool Add){
 if(!bUp || !LibraryUp())return;auto* Data=UEIGameDataSubsystem::Get(World.Get());if(!Data || !Data->IsOpen())return;
 const auto Campaign=EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));
 // Another campaign's creation switches to that campaign first; a campaign not
 // installed refuses before changing any plan, and the record survives.
 if(Record.plan.campaign!=Campaign){if(!SelectCampaign(UTF8_TO_TCHAR(Record.plan.campaign.c_str()))){Library->Refuse(TEXT("Install this campaign through Game files to browse its wiki."));return;}return LoadCreation(MoveTemp(Record),Add);}
 if(Record.type=="character"){
  Plans[Campaign]=Record.plan;Library->Close();OpenPlanner();return;
 }
 if(Record.plan.entries.size()!=1){Library->Refuse(TEXT("This creation is invalid and cannot be saved."));return;}
 if(Add){
  auto Found=Plans.find(Campaign);if(Found==Plans.end())Found=Plans.emplace(Campaign,ei::wiki::plan::blank(Campaign)).first;
  if(Found->second.entries.size()>=ei::wiki::plan::Limit){Library->Refuse(TEXT("A plan can contain up to 32 entries."));return;}
  Found->second.entries.push_back(Record.plan.entries[0]);Library->Close();OpenPlanner();return;
 }
 const auto Reference=EIWikiReference::Create(EIWikiCampaign::Source(*Data));if(!Reference.View){Library->Refuse(TEXT("This creation is invalid and cannot be saved."));return;}Reference.View->language=TCHAR_TO_UTF8(*EIText::Language());const auto Totals=ei::wiki::plan::totals(*Reference.View,Pages,Record.plan);
 if(Totals.rows.size()!=1 || !Totals.rows[0].valid){Library->Refuse(TEXT("Unavailable in this campaign or incompatible combination."));return;}
 const auto& Row=Record.plan.entries[0];const auto Magic=ei::wiki::plan::spell(Row);const FString Specification=Record.type=="spell"?TEXT("spell:")+FString(UTF8_TO_TCHAR(Magic.c_str())):FString(UTF8_TO_TCHAR((Row.variant+(Magic.empty()?"":"|"+Magic)).c_str()));
 Library->Close();if(Planner.IsValid()&&Planner->IsUp())ClosePlanner();if(Workbench.IsValid()&&Workbench->IsUp())CloseWorkbench();OpenContext(Specification);OpenWorkbench();
}
