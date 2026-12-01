#include "EIWikiConstructorSmoke.h"
#include "EIWiki.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIText.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "Widgets/Text/STextBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Layout/ArrangedChildren.h"
#include "HAL/PlatformMisc.h"
#include "InputCoreTypes.h"
#include "Input/HittestGrid.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/WidgetPath.h"
#include "CoreGlobals.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"
#if __has_include("EIWikiConstructor.h")
#include "EIWikiConstructor.h"
#include "EIWikiConstructorText.h"
#define EI_WIKI_CONSTRUCTOR_PROBE_FEATURE 1
#else
#define EI_WIKI_CONSTRUCTOR_PROBE_FEATURE 0
#endif

namespace {
void WikiConstructorProbeKey(const FKey& Key,bool Ctrl=false,bool Alt=false) {
 auto& App=FSlateApplication::Get();const FModifierKeysState Mods(false,false,Ctrl,false,Alt,false,false,false,false);
 App.ProcessKeyDownEvent(FKeyEvent(Key,Mods,0,false,0,0));App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));
}
TSharedPtr<SWidget> WikiConstructorProbeTag(SWidget& Root,const FName& Tag) {
 if(Root.GetTag()==Tag)return Root.AsShared();
 if(auto* Children=Root.GetChildren())for(int32 Index=0;Index<Children->Num();++Index)
  if(auto Found=WikiConstructorProbeTag(Children->GetChildAt(Index).Get(),Tag))return Found;
 return {};
}
TSharedPtr<STextBlock> WikiConstructorProbeLabel(SWidget& Root) {
 if(Root.GetType()==FName(TEXT("STextBlock")))return StaticCastSharedRef<STextBlock>(Root.AsShared());
 if(auto* Children=Root.GetChildren())for(int32 I=0;I<Children->Num();++I)if(auto Text=WikiConstructorProbeLabel(Children->GetChildAt(I).Get()))return Text;return {};
}
TSharedRef<FJsonObject> WikiConstructorProbeGeometry(const FGeometry& G) {
 const auto Local=G.GetLocalSize(),Min=G.LocalToAbsolute(FVector2D::ZeroVector),Max=G.LocalToAbsolute(Local);auto Out=MakeShared<FJsonObject>();
 Out->SetNumberField(TEXT("local_width"),Local.X);Out->SetNumberField(TEXT("local_height"),Local.Y);Out->SetNumberField(TEXT("layout_scale"),G.Scale);Out->SetNumberField(TEXT("absolute_left"),Min.X);Out->SetNumberField(TEXT("absolute_top"),Min.Y);Out->SetNumberField(TEXT("absolute_right"),Max.X);Out->SetNumberField(TEXT("absolute_bottom"),Max.Y);return Out;
}
bool WikiConstructorProbeFitsGeometry(const FGeometry& Button,const FGeometry& Text,const FVector2D& OneLine) {
 const auto Size=Text.GetLocalSize(),Min=Text.LocalToAbsolute(FVector2D::ZeroVector),Max=Text.LocalToAbsolute(OneLine),ButtonMin=Button.LocalToAbsolute(FVector2D::ZeroVector),ButtonMax=Button.LocalToAbsolute(Button.GetLocalSize());
 const double LocalPixel=1./FMath::Max(.01f,Text.Scale);
 return Size.X+LocalPixel>=OneLine.X && Size.Y<=OneLine.Y+LocalPixel && Min.X>=ButtonMin.X-1 && Min.Y>=ButtonMin.Y-1 && Max.X<=ButtonMax.X+1 && Max.Y<=ButtonMax.Y+1;
}
bool WikiConstructorProbeArrangedLabel(const SWidget& Root,const FGeometry& Geometry,FGeometry& Out) {
 if(Root.GetType()==FName(TEXT("STextBlock"))){Out=Geometry;return true;}FArrangedChildren Children(EVisibility::Visible);Root.ArrangeChildren(Geometry,Children);
 for(int32 I=0;I<Children.Num();++I)if(WikiConstructorProbeArrangedLabel(Children[I].Widget.Get(),Children[I].Geometry,Out))return true;return false;
}
bool WikiConstructorProbeActionFits(const TSharedPtr<SWidget>& Button,const TSharedRef<FJsonObject>& Report,const TCHAR* Key) {
 if(!Button.IsValid())return false;const auto Text=WikiConstructorProbeLabel(*Button);if(!Text.IsValid())return false;const auto& G=Text->GetCachedGeometry();
 // Match STextBlock's full shaping/layout path and its actual prepass scale.
 // FSlateFontMeasure at scale1 is diagnostic only, not the layout oracle.
 const auto Reference=SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false);Reference->SlatePrepass(G.Scale);const FVector2D OneLine=Reference->GetDesiredSize();
 const auto Simple=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Text->GetText(),Text->GetFont());auto Metrics=MakeShared<FJsonObject>();
 Metrics->SetObjectField(TEXT("text"),WikiConstructorProbeGeometry(G));Metrics->SetObjectField(TEXT("button"),WikiConstructorProbeGeometry(Button->GetCachedGeometry()));Metrics->SetNumberField(TEXT("font_point_size"),Text->GetFont().Size);Metrics->SetNumberField(TEXT("unwrapped_layout_width"),OneLine.X);Metrics->SetNumberField(TEXT("unwrapped_layout_height"),OneLine.Y);Metrics->SetNumberField(TEXT("scale1_simple_width"),Simple.X);Metrics->SetNumberField(TEXT("scale1_simple_height"),Simple.Y);
 // A real Slate button arranged in a host half its required text width must
 // fail, including when its centered label overflows rather than wrapping.
 TSharedPtr<SButton> NarrowButton;const FVector2D NarrowSize(FMath::Max(1.,OneLine.X*.5),OneLine.Y+8);
 const auto Narrow=SNew(SBox).WidthOverride(NarrowSize.X).HeightOverride(NarrowSize.Y).Clipping(EWidgetClipping::ClipToBounds)
  [SAssignNew(NarrowButton,SButton).ContentPadding(FMargin(6,2))[SNew(STextBlock).Text(Text->GetText()).Font(Text->GetFont()).AutoWrapText(false)]];
 Narrow->SlatePrepass(G.Scale);const auto Root=FGeometry::MakeRoot(NarrowSize,FSlateLayoutTransform(G.Scale));FArrangedChildren Children(EVisibility::Visible);Narrow->ArrangeChildren(Root,Children);FGeometry LabelGeometry;
 const bool NarrowArranged=Children.Num()==1 && WikiConstructorProbeArrangedLabel(Children[0].Widget.Get(),Children[0].Geometry,LabelGeometry);const bool NarrowRejected=NarrowArranged && !WikiConstructorProbeFitsGeometry(Children[0].Geometry,LabelGeometry,OneLine);
 Metrics->SetBoolField(TEXT("narrow_control_rejected"),NarrowRejected);if(NarrowArranged){Metrics->SetObjectField(TEXT("narrow_button"),WikiConstructorProbeGeometry(Children[0].Geometry));Metrics->SetObjectField(TEXT("narrow_text"),WikiConstructorProbeGeometry(LabelGeometry));}
 const bool Fits=WikiConstructorProbeFitsGeometry(Button->GetCachedGeometry(),G,OneLine);Metrics->SetBoolField(TEXT("actual_fits"),Fits);Report->SetObjectField(Key,Metrics);return Fits && NarrowRejected;
}
FString WikiConstructorProbeFocus(){const auto Focus=FSlateApplication::Get().GetKeyboardFocusedWidget();return Focus.IsValid()?Focus->GetTypeAsString():TEXT("none");}
bool WikiConstructorProbeClick(TSharedPtr<SWidget> Widget,bool Disabled=false) {
 if(!Widget.IsValid() || Widget->GetCachedGeometry().GetLocalSize().GetMin()<=0)return false;
 auto& App=FSlateApplication::Get();const auto Point=Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize()*.5);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Widget.ToSharedRef(),Owner))return false;
 auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 if(!Disabled && !Path.ContainsWidget(Widget.Get()))return false;
 bool WithinConstructor=false;for(int32 Index=0;Index<Path.Widgets.Num();++Index)WithinConstructor|=Path.Widgets[Index].Widget->GetTag()==TEXT("WikiConstructorSurface");
 if(Disabled && !WithinConstructor)return false;
 TSet<FKey> Buttons;App.RoutePointerMoveEvent(Path,FPointerEvent(0,Point,Point,Buttons,EKeys::Invalid,0,FModifierKeysState()),true);
 Buttons.Add(EKeys::LeftMouseButton);const bool Down=App.RoutePointerDownEvent(Path,FPointerEvent(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState())).IsEventHandled();
 Buttons.Reset();const bool Up=App.RoutePointerUpEvent(Path,FPointerEvent(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState())).IsEventHandled();
 return Disabled || (Down && Up);
}
void WikiConstructorProbeFinish(const FString& Output,const TSharedRef<FJsonObject>& Json) {
 FString Text;FJsonSerializer::Serialize(Json,TJsonWriterFactory<>::Create(&Text));
 FFileHelper::SaveStringToFile(Text,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);FPlatformMisc::RequestExit(false);
}
#if EI_WIKI_CONSTRUCTOR_PROBE_FEATURE
FString WikiConstructorProbeNumber(double Value) {
 FString Out=FString::Printf(TEXT("%.3f"),Value);while(Out.EndsWith(TEXT("0")))Out.LeftChopInline(1);
 if(Out.EndsWith(TEXT(".")))Out.LeftChopInline(1);return Out==TEXT("-0")?TEXT("0"):Out;
}
bool WikiConstructorProbeRows(const SEIWikiConstructor& Panel,const TSharedPtr<FJsonObject>& Initial,const TSharedPtr<FJsonObject>& Expected) {
 if(!Initial.IsValid() || !Expected.IsValid())return false;
 const auto& Draft=Panel.DraftState();const auto& Value=Panel.Values();
 if(Draft.item!=TCHAR_TO_UTF8(*Expected->GetStringField(TEXT("item"))) || Draft.spell!=TCHAR_TO_UTF8(*Expected->GetStringField(TEXT("spell"))) || Value.result!=TCHAR_TO_UTF8(*Expected->GetStringField(TEXT("result"))) || Value.valid!=Expected->GetBoolField(TEXT("valid")) || Value.applicable!=Expected->GetBoolField(TEXT("applicable")))return false;
 const auto Row=[&](const char* Label,const FString& Before,const FString& Current){return Panel.VisibleValues.Contains(EIWikiConstructorText::T(UTF8_TO_TCHAR(Label))+TEXT(": ")+Before+TEXT(" | ")+Current);};
 const auto Numbers=[&](const char* Label,const TSharedPtr<FJsonObject>& Before,const TSharedPtr<FJsonObject>& Current,const TCHAR* Field){
  return Row(Label,Before->HasField(Field)?WikiConstructorProbeNumber(Before->GetNumberField(Field)):TEXT("—"),Current->HasField(Field)?WikiConstructorProbeNumber(Current->GetNumberField(Field)):TEXT("—"));};
 const auto BaseSpell=Initial->GetObjectField(TEXT("draft_spell")),Spell=Expected->GetObjectField(TEXT("draft_spell"));
 if(!BaseSpell->Values.IsEmpty() || !Spell->Values.IsEmpty())for(const auto& Pair:TArray<TPair<const char*,const TCHAR*>>{{"Power",TEXT("effect")},{"Stamina cost",TEXT("mana")},{"Complexity",TEXT("complex")},{"Range",TEXT("range")},{"Area",TEXT("area")},{"Radius",TEXT("radius")},{"Duration (ticks)",TEXT("duration")},{"Targets",TEXT("targets")}})
  if(!Numbers(Pair.Key,BaseSpell,Spell,Pair.Value))return false;
 if(Draft.mode==ei::wiki::constructor::Mode::Item) {
  const auto BaseItem=Initial->GetObjectField(TEXT("item_numbers")),Item=Expected->GetObjectField(TEXT("item_numbers"));
  for(const auto& Pair:TArray<TPair<const char*,const TCHAR*>>{{"Weight",TEXT("weight")},{"Durability",TEXT("durability")},{"Rune slots",TEXT("slots")},{"Charge capacity",TEXT("energy")}})if(!Numbers(Pair.Key,BaseItem,Item,Pair.Value))return false;
 }
 if(!Row("Base value",WikiConstructorProbeNumber(Initial->GetNumberField(Initial->GetBoolField(TEXT("applicable"))?TEXT("value"):TEXT("base_value"))),Expected->GetBoolField(TEXT("applicable"))?WikiConstructorProbeNumber(Expected->GetNumberField(TEXT("value"))):TEXT("—")))return false;
 if(Draft.mode==ei::wiki::constructor::Mode::Item) {
  if(!Row("Construction cost",WikiConstructorProbeNumber(Initial->GetNumberField(Initial->GetBoolField(TEXT("applicable"))?TEXT("construction"):TEXT("base_construction"))),Expected->GetBoolField(TEXT("applicable"))?WikiConstructorProbeNumber(Expected->GetNumberField(TEXT("construction"))):TEXT("—")))return false;
  const auto Before=Initial->GetObjectField(TEXT("item_numbers")),Current=Expected->GetObjectField(TEXT("item_numbers"));
  if(Current->HasField(TEXT("minimum"))) {
   const auto Range=[](const TSharedPtr<FJsonObject>& Item){return WikiConstructorProbeNumber(Item->GetNumberField(TEXT("minimum")))+TEXT("–")+WikiConstructorProbeNumber(Item->GetNumberField(TEXT("maximum")));};
   if(!Row("Damage",Range(Before),Range(Current)))return false;
  }
 }
 return true;
}
#endif
}

void EIWikiConstructorSmoke::Start(UWorld* World) {
 FString Output,Oracle;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiConstructorSmoke="),Output))return;
 FParse::Value(FCommandLine::Get(),TEXT("EIWikiConstructorExpected="),Oracle);static bool Started=false;if(Started)return;Started=true;
 struct FConstructorProbeState {
  TWeakObjectPtr<UWorld> World;FString Output;TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();
  TSharedPtr<FJsonObject> Spell,Weapon,Armor,Wand;std::shared_ptr<ei::Database> Database;ei::play::Tuning Tuning;
  size_t Quests=0,Weapons=0;int32 Step=0,Selection=0,Loop=0,ArmorStep=0;uint64 ReadyFrame=0;double Next=FPlatformTime::Seconds()+8;
  bool Paused=false,Fatal=false;
 };
 const auto State=MakeShared<FConstructorProbeState>();State->World=World;State->Output=Output;
 FString Text;TSharedPtr<FJsonObject> Root;if(FFileHelper::LoadFileToString(Text,*Oracle))FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text),Root);
 if(auto* Data=UEIGameDataSubsystem::Get(World)) {
  const FString Campaign=UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str());State->Json->SetStringField(TEXT("campaign"),Campaign);State->Json->SetStringField(TEXT("language"),EIText::Language());
  if(Root.IsValid()) {const TSharedPtr<FJsonObject>* Context=nullptr;if(Root->TryGetObjectField(Campaign+TEXT(":")+EIText::Language(),Context)) {
   const auto& Cases=(*Context)->GetArrayField(TEXT("cases"));if(Cases.Num()==4){State->Spell=Cases[0]->AsObject();State->Weapon=Cases[1]->AsObject();State->Armor=Cases[2]->AsObject();State->Wand=Cases[3]->AsObject();}
  }}
 }
 State->Json->SetBoolField(TEXT("independent_oracle_loaded"),State->Spell.IsValid() && State->Weapon.IsValid() && State->Armor.IsValid() && State->Wand.IsValid());
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float) {
  auto* W=State->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized())return false;
  if(FPlatformTime::Seconds()<State->Next || GFrameCounter<State->ReadyFrame)return true;
  auto* P=EIWiki::Panel(W);auto* Data=UEIGameDataSubsystem::Get(W);if(!P || !Data)return true;
  const auto Set=[&](const TCHAR* Key,bool Value){State->Json->SetBoolField(Key,Value);};
  const auto Next=[&]{++State->Step;State->Next=FPlatformTime::Seconds()+.25;State->ReadyFrame=GFrameCounter+4;};
  const auto Wait=[&]{State->Next=FPlatformTime::Seconds()+.2;State->ReadyFrame=GFrameCounter+4;};
  const auto Tag=[&](const TCHAR* Name){return WikiConstructorProbeTag(*P,FName(Name));};
  const auto Click=[&](const TCHAR* Name){return WikiConstructorProbeClick(Tag(Name));};
  const auto Shot=[&](const TCHAR* Name){FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-")+Name+TEXT(".png"),true,false);};
  if(State->Fatal) {P->Close();Set(TEXT("pause_restored"),UGameplayStatics::IsGamePaused(W)==State->Paused);WikiConstructorProbeFinish(State->Output,State->Json);return false;}
  if(!State->Spell.IsValid() || !State->Armor.IsValid() || !State->Wand.IsValid() || !Data->Game().db){State->Json->SetStringField(TEXT("failure"),TEXT("missing_oracle_or_source"));WikiConstructorProbeFinish(State->Output,State->Json);return false;}
  if(State->Step==0) {
   State->Database=Data->Game().db;State->Quests=State->Database->table("quest_items").size();State->Weapons=State->Database->table("weapons").size();State->Tuning=ei::play::tuning();State->Paused=UGameplayStatics::IsGamePaused(W);
   FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiConstructorProbeKey(EKeys::F7);Next();return true;
  }
  if(State->Step==1){Set(TEXT("ordinary_f7"),P->IsUp());P->Navigate(TEXT("spell/arrow"));Next();return true;}
  if(State->Step==2) {
   const bool Entry=Click(TEXT("WikiWorkbenchOpen"));Set(TEXT("entry_tag_found"),Entry);Shot(Entry?TEXT("entry"):TEXT("missing-entry"));
   if(!Entry){State->Fatal=true;Wait();return true;}
   Next();return true;
  }
#if EI_WIKI_CONSTRUCTOR_PROBE_FEATURE
  auto Surface=Tag(TEXT("WikiConstructorSurface"));auto* C=Surface.IsValid()?static_cast<SEIWikiConstructor*>(Surface.Get()):nullptr;
  const auto Expected=[&](const TSharedPtr<FJsonObject>& Case,int32 Index){return Case.IsValid() && Case->GetArrayField(TEXT("states")).IsValidIndex(Index)?Case->GetArrayField(TEXT("states"))[Index]->AsObject():TSharedPtr<FJsonObject>();};
  const auto Check=[&](const TCHAR* Flag,const TSharedPtr<FJsonObject>& Case,int32 Index){Set(Flag,C && C->IsUp() && WikiConstructorProbeRows(*C,Expected(Case,0),Expected(Case,Index)));};
  const auto Choose=[&](const TCHAR* Control,const FString& Id) {
   if(!C || (State->Selection==0 && (C->ChoiceIndex(FName(Control),Id)==INDEX_NONE || !Click(Control)))){State->Fatal=true;State->Json->SetStringField(TEXT("failed_control"),Control);State->Json->SetStringField(TEXT("failed_choice"),Id);Shot(TEXT("failed-control"));Wait();return false;}
   if(State->Selection==0){State->Selection=1;Wait();return false;}
   if(State->Selection==1){const int32 Index=C->ChoiceIndex(FName(Control),Id);WikiConstructorProbeKey(EKeys::Home);for(int32 At=0;At<Index;++At)WikiConstructorProbeKey(EKeys::Down);WikiConstructorProbeKey(EKeys::Enter);State->Selection=2;Wait();return false;}
   State->Selection=0;return true;
  };
  switch(State->Step) {
  case 3:Set(TEXT("constructor_opened"),C && C->IsUp());Check(TEXT("original_spell_values"),State->Spell,0);Shot(TEXT("spell-open"));Next();break;
  case 4:if(Choose(TEXT("WikiConstructorRune"),TEXT("e1")))Next();break;
  case 5:Set(TEXT("add_clicked"),Click(TEXT("WikiConstructorAddRune")));Next();break;
  case 6:Check(TEXT("one_rune_values"),State->Spell,3);Shot(TEXT("spell-one"));Next();break;
  case 7:Click(TEXT("WikiConstructorAddRune"));Next();break;
  case 8:Check(TEXT("two_rune_values"),State->Spell,4);Click(TEXT("WikiConstructorRemove0"));Next();break;
  case 9:Check(TEXT("arbitrary_remove_values"),State->Spell,3);Click(TEXT("WikiConstructorReset"));Next();break;
  case 10:Check(TEXT("reset_values"),State->Spell,0);Next();break;
  case 11:if(Choose(TEXT("WikiConstructorRune"),TEXT("e1")))Next();break;
  case 12:if(State->Loop++<8){Click(TEXT("WikiConstructorAddRune"));Wait();}else Next();break;
  case 13: {
   const bool BackFits=WikiConstructorProbeActionFits(Tag(TEXT("WikiConstructorBack")),State->Json,TEXT("back_metrics")),ApplyFits=WikiConstructorProbeActionFits(Tag(TEXT("WikiConstructorApply")),State->Json,TEXT("apply_metrics"));Set(TEXT("header_actions_fit"),BackFits && ApplyFits);
   Check(TEXT("eight_rune_values"),State->Spell,10);const auto Button=Tag(TEXT("WikiConstructorAddRune"));const auto Before=C?C->DraftState().spell:std::string();
   Set(TEXT("eight_rune_button_disabled"),Button.IsValid() && !Button->IsEnabled());const bool Attempt=WikiConstructorProbeClick(Button,true);Set(TEXT("disabled_add_no_mutation"),Attempt && C && C->DraftState().spell==Before);Shot(TEXT("eight-runes"));Next();break;
  }
  case 14:Click(TEXT("WikiConstructorRemove2"));Next();break;
  case 15:Check(TEXT("middle_remove_values"),State->Spell,13);Shot(TEXT("middle-remove"));Next();break;
  case 16:Set(TEXT("spell_apply_clicked"),Click(TEXT("WikiConstructorApply")));Next();break;
  case 17: {
   const FString Built=P->Current;Set(TEXT("spell_applied"),(!C || !C->IsUp()) && Built.StartsWith(TEXT("spell/arrow%7B")) && UGameplayStatics::IsGamePaused(W));
   WikiConstructorProbeKey(EKeys::Left,false,true);const bool Back=P->Current==TEXT("spell/arrow");WikiConstructorProbeKey(EKeys::Right,false,true);Set(TEXT("apply_article_history"),Back && P->Current==Built);Next();break;
  }
  case 18:Shot(TEXT("spell-article"));Next();break;
  case 19:P->OpenContext(State->Weapon->GetStringField(TEXT("item")));Next();break;
  case 20:Set(TEXT("item_entry_clicked"),Click(TEXT("WikiWorkbenchOpen")));Next();break;
  case 21:if(Choose(TEXT("WikiConstructorSpell"),TEXT("arrow")))Next();break;
  case 22: {
   Check(TEXT("weapon_invalid_fit_values"),State->Weapon,1);const auto Button=Tag(TEXT("WikiConstructorApply"));const auto Before=P->SelectedVariant();
   Set(TEXT("invalid_apply_disabled"),Button.IsValid() && !Button->IsEnabled());const bool Attempt=WikiConstructorProbeClick(Button,true);Set(TEXT("invalid_apply_no_article_change"),Attempt && P->SelectedVariant()==Before && C && C->IsUp());Shot(TEXT("invalid-item"));Next();break;
  }
  case 23:Click(TEXT("WikiConstructorBack"));Next();break;
  case 24:
   if(State->ArmorStep==0){P->OpenContext(State->Armor->GetStringField(TEXT("item")));++State->ArmorStep;Wait();}
   else if(State->ArmorStep==1){Click(TEXT("WikiWorkbenchOpen"));++State->ArmorStep;Wait();}
   else if(State->ArmorStep==2){if(Choose(TEXT("WikiConstructorMaterial"),Expected(State->Armor,10)->GetStringField(TEXT("item")))){++State->ArmorStep;Wait();}}
   else if(State->ArmorStep==3){Check(TEXT("armor_material_values"),State->Armor,10);Shot(TEXT("armor-material"));++State->ArmorStep;Wait();}
   else if(State->ArmorStep==4){Click(TEXT("WikiConstructorBack"));++State->ArmorStep;Wait();}
   else {P->OpenContext(State->Wand->GetStringField(TEXT("item")));Next();}break;
  case 25:Click(TEXT("WikiWorkbenchOpen"));Next();break;
  case 26:if(Choose(TEXT("WikiConstructorSpell"),TEXT("arrow")))Next();break;
  case 27:Check(TEXT("wand_spell_values"),State->Wand,1);Next();break;
  case 28:if(Choose(TEXT("WikiConstructorRune"),TEXT("it")))Next();break;
  case 29:Click(TEXT("WikiConstructorAddRune"));Next();break;
  case 30:Check(TEXT("wand_trigger_values"),State->Wand,2);Next();break;
  case 31:if(Choose(TEXT("WikiConstructorRune"),TEXT("e1")))Next();break;
  case 32:Click(TEXT("WikiConstructorAddRune"));Next();break;
  case 33:Check(TEXT("wand_effect_values"),State->Wand,3);Next();break;
  case 34:if(Choose(TEXT("WikiConstructorMaterial"),State->Wand->GetArrayField(TEXT("actions"))[3]->AsObject()->GetStringField(TEXT("value"))))Next();break;
  case 35:Check(TEXT("material_change_values"),State->Wand,4);Shot(TEXT("material-change"));Next();break;
  case 36:Click(TEXT("WikiConstructorRemove0"));Next();break;
  case 37:Check(TEXT("wand_remove_values"),State->Wand,5);Next();break;
  case 38:if(Choose(TEXT("WikiConstructorRune"),TEXT("ic")))Next();break;
  case 39:Click(TEXT("WikiConstructorAddRune"));Next();break;
  case 40:Check(TEXT("wand_constant_values"),State->Wand,6);Click(TEXT("WikiConstructorReset"));Next();break;
  case 41:Check(TEXT("wand_valid_values"),State->Wand,9);Shot(TEXT("valid-item"));Next();break;
  case 42:Set(TEXT("item_apply_clicked"),Click(TEXT("WikiConstructorApply")));Next();break;
  case 43:Set(TEXT("item_applied_variant"),P->SelectedVariant()==Expected(State->Wand,9)->GetStringField(TEXT("result")) && (!C || !C->IsUp()));Shot(TEXT("item-article"));Next();break;
  case 44:Click(TEXT("WikiWorkbenchOpen"));Next();break;
  case 45: {
   const bool Clicked=Click(TEXT("WikiConstructorSearch"));WikiConstructorProbeKey(EKeys::A,true);WikiConstructorProbeKey(EKeys::BackSpace);
   for(TCHAR Ch:FString(TEXT("unmatchable_constructor_17934")))FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Ch,FModifierKeysState(),0,false));
   WikiConstructorProbeKey(EKeys::F7);Set(TEXT("constructor_editing_guard"),Clicked && C && C->IsUp() && C->EditingQuery() && C->ChoiceIndex(TEXT("WikiConstructorSpell"),TEXT("arrow"))==INDEX_NONE);
   WikiConstructorProbeKey(EKeys::A,true);WikiConstructorProbeKey(EKeys::BackSpace);Next();break;
  }
  case 46:Set(TEXT("popup_clicked"),Click(TEXT("WikiConstructorRune")));Next();break;
  case 47:WikiConstructorProbeKey(EKeys::Escape);Set(TEXT("popup_escape_owned"),C && C->IsUp() && !FSlateApplication::Get().AnyMenusVisible());State->Json->SetStringField(TEXT("focus_after_popup_escape"),WikiConstructorProbeFocus());Next();break;
  case 48:WikiConstructorProbeKey(EKeys::Escape);Set(TEXT("workbench_escape_owned"),(!C || !C->IsUp()) && P->IsUp() && UGameplayStatics::IsGamePaused(W));Set(TEXT("wiki_after_workbench_escape"),P->IsUp());Set(TEXT("paused_after_workbench_escape"),UGameplayStatics::IsGamePaused(W));State->Json->SetStringField(TEXT("focus_after_workbench_escape"),WikiConstructorProbeFocus());Shot(TEXT("escape-return"));Next();break;
  default: {
   WikiConstructorProbeKey(EKeys::Escape);Set(TEXT("pause_restored"),!P->IsUp() && UGameplayStatics::IsGamePaused(W)==State->Paused);
   Set(TEXT("live_source_unchanged"),Data->Game().db==State->Database && State->Database->table("quest_items").size()==State->Quests && State->Database->table("weapons").size()==State->Weapons && ei::play::tuning().hpVal==State->Tuning.hpVal && ei::play::tuning().mpVal==State->Tuning.mpVal);
   WikiConstructorProbeFinish(State->Output,State->Json);return false;
  }
  }
#else
  Set(TEXT("constructor_opened"),false);WikiConstructorProbeFinish(State->Output,State->Json);return false;
#endif
  return true;
 }));
}
#undef EI_WIKI_CONSTRUCTOR_PROBE_FEATURE
