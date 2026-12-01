#include "EIWikiBrowseInteraction.h"
#include "EIWiki.h"
#include "EIWikiBrowseText.h"
#include "EIUIFont.h"
#include "EIWikiPlannerText.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/SlateRenderer.h"
#include "EIWikiReference.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIMenuGameMode.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIZoneObjectives.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_shops.h"
#include "EIText.h"
#include "Engine/World.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "HAL/PlatformMisc.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

namespace {
void WikiBrowsePress(const FKey& Key,bool Ctrl=false,bool Alt=false)
{
 const FModifierKeysState Modifiers(false,false,Ctrl,false,Alt,false,false,false,false);
 auto& App=FSlateApplication::Get();App.ProcessKeyDownEvent(FKeyEvent(Key,Modifiers,0,false,0,0));
 App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));
}
void WikiBrowseType(const FString& Text)
{
 WikiBrowsePress(EKeys::F,true);WikiBrowsePress(EKeys::A,true);
 WikiBrowsePress(EKeys::BackSpace);
 for(TCHAR Character:Text)FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Character,FModifierKeysState(),0,false));
}
TSharedPtr<SWidget> WikiBrowseControl(SWidget& Root,const FString& Type)
{
 if(Root.GetTypeAsString().StartsWith(Type))return Root.AsShared();
 if(auto* Children=Root.GetChildren())for(int32 Index=0;Index<Children->Num();++Index)
  if(auto Found=WikiBrowseControl(Children->GetChildAt(Index).Get(),Type))return Found;
 return {};
}
bool WikiBrowseClick(TSharedPtr<SWidget> Widget)
{
 if(!Widget.IsValid())return false;auto& App=FSlateApplication::Get();
 const FVector2D Point=Widget->GetCachedGeometry().LocalToAbsolute(Widget->GetCachedGeometry().GetLocalSize()*.5);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Widget.ToSharedRef(),Owner))return false;
 auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 if(!Path.ContainsWidget(Widget.Get()))return false;
 TSet<FKey> Buttons;FPointerEvent Move(0,Point,Point,Buttons,EKeys::Invalid,0,FModifierKeysState());
 App.RoutePointerMoveEvent(Path,Move,true);Buttons.Add(EKeys::LeftMouseButton);
 FPointerEvent Down(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());const bool Pressed=App.RoutePointerDownEvent(Path,Down).IsEventHandled();
 Buttons.Reset();FPointerEvent Up(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
 return App.RoutePointerUpEvent(Path,Up).IsEventHandled() && Pressed;
}
bool WikiBrowseGeometry(SEIWiki& Panel,const TSharedRef<FJsonObject>& Json)
{
 const auto& G=Panel.GetCachedGeometry();const FVector2f Size=FVector2f(G.GetLocalSize())*G.Scale;
 // wiki_panel.gd's sidebar: 14 + 18 from the window; a long translation takes a row of its own.
 const float K=FMath::Clamp((Size.Y-28)/900.f,.85f,3.f),Left=32,Px=FMath::RoundToFloat(16*K),Gap=FMath::RoundToFloat(10*K),ButtonH=FMath::Max(FMath::RoundToFloat(34*K),FMath::RoundToFloat(Px*1.2f)+17);
 const float SideRight=Left+FMath::Clamp((Size.X-28)*.23f,190*K,290*K);
 // The font's true widths (eight times the size, as the panel measures).
 const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();const FSlateFontInfo Font=EIUIFont::WikiSans(int32(Px)*8);
 float RowY=Left+ButtonH+18;
 auto Row=[&](const FString& First,const FString& Second)
 {
  const float A=float(Measure->Measure(First,Font).X)/8+16,B=float(Measure->Measure(Second,Font).X)/8+16;
  // HFlowContainer: a wrapped row stands 8 scaled units under the first; the sidebar's own gap follows.
  const float Y=RowY;RowY+=ButtonH+Gap+(Left+A+Gap+B>SideRight?ButtonH+FMath::RoundToFloat(8*K):0.f);return Y;
 };
 Row(EIWikiBrowseText::T(TEXT("Base game")),EIWikiBrowseText::T(TEXT("Lost in Astral")));
 const float HomeY=Row(EIWikiBrowseText::T(TEXT("Contents")),EIWikiPlannerText::T(TEXT("Build planner")));
 const float HomeW=float(Measure->Measure(EIWikiBrowseText::T(TEXT("Contents")),Font).X)/8+16;
 const float SearchY=RowY+ButtonH+Gap,CategoryY=SearchY+ButtonH-1+Gap,SubtypeY=CategoryY+ButtonH+Gap;
 const FBox2f Expected[]={FBox2f(FVector2f(Left,SearchY),FVector2f(SideRight,SearchY+ButtonH-1)),
  FBox2f(FVector2f(Left,CategoryY),FVector2f(SideRight,CategoryY+ButtonH)),
  FBox2f(FVector2f(Left,SubtypeY),FVector2f(SideRight,SubtypeY+ButtonH)),
  FBox2f(FVector2f(Left,HomeY),FVector2f(Left+HomeW,HomeY+ButtonH))};
 auto* Root=Panel.GetChildren();if(!Root || Root->Num()!=1)return false;
 // Query, category, item types, Contents, Reload, then the constructor's, planner's, library's and preview's, the version and the map's search.
 auto* Slots=Root->GetChildAt(0)->GetChildren();if(!Slots || Slots->Num()!=23)return false;
 bool Valid=true;TArray<TSharedPtr<FJsonValue>> Rectangles;
 for(int32 I=0;I<4;++I)
 {
  const auto& Child=Slots->GetChildAt(I)->GetCachedGeometry();
  const FVector2f Low=FVector2f(G.AbsoluteToLocal(Child.LocalToAbsolute(FVector2D::ZeroVector)))*G.Scale;
  const FVector2f High=FVector2f(G.AbsoluteToLocal(Child.LocalToAbsolute(Child.GetLocalSize())))*G.Scale;
  Valid &= Low.Equals(Expected[I].Min,3.f) && High.Equals(Expected[I].Max,3.f);
  TArray<TSharedPtr<FJsonValue>> Values;
  for(float V:{Low.X,Low.Y,High.X,High.Y})Values.Add(MakeShared<FJsonValueNumber>(V));
  Rectangles.Add(MakeShared<FJsonValueArray>(Values));
 }
 Json->SetArrayField(TEXT("control_rectangles"),Rectangles);
 // The controls stand one under another in the sidebar, left of the reading surface; offset
 // and extent checks above also reject the former default half-size alignment shift.
 return Valid && Expected[3].Max.Y<Expected[0].Min.Y && Expected[0].Max.Y<Expected[1].Min.Y && Expected[1].Max.Y<Expected[2].Min.Y && Expected[2].Max.X<SideRight+1;
}
FString WikiBrowseTypo(const FString& Title)
{
 TArray<FString> Words;Title.ParseIntoArrayWS(Words);
 for(FString Word:Words)if(Word.Len()>=5)
  for(int32 Index=1;Index+1<Word.Len();++Index)if(Word[Index]!=Word[Index+1] && FChar::IsAlpha(Word[Index]) && FChar::IsAlpha(Word[Index+1]))
   {Swap(Word[Index],Word[Index+1]);return Word;}
 return {};
}
TSharedPtr<SEIOptions> WikiBrowseOptions(UWorld* World)
{
 if(auto* Play=World->GetAuthGameMode<AEIPlayGameMode>()){Play->OpenOptions();return Play->OptionsPanel;}
 if(auto* Menu=World->GetAuthGameMode<AEIMenuGameMode>()){return Menu->WikiTestOpenOptions();}
 return {};
}
}

void EIWikiBrowseInteraction::Start(UWorld* World)
{
 FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiBrowseSmoke="),Output))return;
 static bool Started=false;if(Started)return;Started=true;
 struct FWikiBrowseInteractionState
 {
  TWeakObjectPtr<UWorld> World;FString Output,Item,Title,Unicode,Typo,Specification,Spell,Quest;
  TSharedPtr<SEIOptions> Options;TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();
  double Start=FPlatformTime::Seconds();float Scroll=0,QuestBefore=0;int Step=0;bool Paused=false;
  TFunction<void()> AfterShot;double AfterAt=0;
 };
 const auto State=MakeShared<FWikiBrowseInteractionState>();State->World=World;State->Output=Output;
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([State](float)
 {
  auto* W=State->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()){State->AfterShot=nullptr;State->Options.Reset();return false;}
  const double Now=FPlatformTime::Seconds();
  if(State->AfterShot){if(Now<State->AfterAt)return true;auto Action=MoveTemp(State->AfterShot);Action();return true;}
  if(Now-State->Start<8+State->Step*2)return true;
  auto* P=EIWiki::Panel(W);if(!P)return false;auto* Data=UEIGameDataSubsystem::Get(W);
  const auto Set=[&](const TCHAR* Key,bool Value){State->Json->SetBoolField(Key,Value);};
  const auto Shot=[&](const TCHAR* Phase){FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(State->Output,TEXT(""))+TEXT("-")+Phase+TEXT(".png"),true,false);};
  const auto Defer=[&](TFunction<void()> Action){State->AfterShot=MoveTemp(Action);State->AfterAt=Now+.5;};
  switch(State->Step++)
  {
  case 0:
   State->Paused=UGameplayStatics::IsGamePaused(W);FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiBrowsePress(EKeys::F7);break;
  case 1:
   Set(TEXT("ordinary_home"),P->IsUp() && P->Current==TEXT("home"));Set(TEXT("owns_pause"),UGameplayStatics::IsGamePaused(W));
   Set(TEXT("modal_space_consumed"),P->OnKeyDown(P->GetCachedGeometry(),FKeyEvent(EKeys::SpaceBar,FModifierKeysState(),0,false,0,0)).IsEventHandled());
   WikiBrowsePress(EKeys::SpaceBar);Set(TEXT("world_pause_unchanged"),UGameplayStatics::IsGamePaused(W));Shot(TEXT("home"));
   Defer([P,S=&State.Get()]{P->CategoryAt(6);P->SubcategoryAt(1);S->Json->SetBoolField(TEXT("real_sword_filter"),P->SubcategoryId()==TEXT("weapon_sword") && !P->Results.IsEmpty());
    if(!P->Results.IsEmpty()){S->Item=P->Results[0];P->Navigate(S->Item);}});break;
  case 2:
   Set(TEXT("controls_geometry"),WikiBrowseGeometry(*P,State->Json));
   // The page's title: it stands above the article's lines now, as in WikiPanel.
   // The result row's own title, as the page's title line once was; the page's heading adds its material.
   State->Title=P->ResultTitle(State->Item);
   State->Unicode=State->Title.Replace(TEXT(" "),TEXT("\u00A0"));
   WikiBrowseType(State->Unicode);Set(TEXT("real_edit_input"),P->Query==State->Unicode && P->EditingQuery());
   Set(TEXT("editing_keeps_pause"),UGameplayStatics::IsGamePaused(W));
   Set(TEXT("unicode_result"),!State->Item.IsEmpty() && P->Results.Contains(State->Item));Shot(TEXT("unicode"));break;
  case 3:
   WikiBrowsePress(EKeys::F7);Set(TEXT("editing_shortcut_guard"),P->IsUp());
   State->Typo=WikiBrowseTypo(State->Title);WikiBrowseType(State->Typo);
   Set(TEXT("real_fuzzy_result"),!State->Typo.IsEmpty() && P->Results.Contains(State->Item));
   State->Json->SetStringField(TEXT("title"),State->Title);State->Json->SetStringField(TEXT("typo"),State->Typo);
   Shot(TEXT("fuzzy"));Defer([P]{P->Filter(TEXT(""));FSlateApplication::Get().SetKeyboardFocus(P->AsShared());});break;
  case 4:
   Set(TEXT("combo_clicked"),WikiBrowseClick(WikiBrowseControl(*P,TEXT("SComboBox"))));break;
  case 5:
   Set(TEXT("popup_open"),FSlateApplication::Get().AnyMenusVisible());Shot(TEXT("subtypes"));break;
  case 6:
   WikiBrowsePress(EKeys::Escape);Set(TEXT("popup_escape_ownership"),P->IsUp() && !FSlateApplication::Get().AnyMenusVisible());
   P->SubcategoryAt(14);Set(TEXT("real_boots_filter"),P->SubcategoryId()==TEXT("armor_boots") && !P->Results.IsEmpty());Shot(TEXT("boots"));
   Defer([P,S=&State.Get()]{FSlateApplication::Get().SetKeyboardFocus(P->AsShared());P->Navigate(TEXT("mechanics/magic"));WikiBrowsePress(EKeys::PageDown);
    S->Scroll=P->ScrollPosition();P->Navigate(TEXT("mechanics/armor"));WikiBrowsePress(EKeys::Left,false,true);});break;
  case 7:
   Set(TEXT("history_scroll"),P->Current==TEXT("mechanics/magic") && State->Scroll>0 && FMath::IsNearlyEqual(P->ScrollPosition(),State->Scroll));
   WikiBrowsePress(EKeys::Right,false,true);Set(TEXT("history_forward"),P->Current==TEXT("mechanics/armor"));
   WikiBrowsePress(EKeys::Home,false,true);WikiBrowsePress(EKeys::R,true);
   Set(TEXT("home_reload_filter"),P->Current==TEXT("home") && P->SubcategoryId()==TEXT("armor_boots") && P->Query.IsEmpty());Shot(TEXT("history"));
   Defer([P,S=&State.Get()]
   {
    auto* ContextData=UEIGameDataSubsystem::Get(S->World.Get());if(!ContextData || !ContextData->Game().db)return;
    P->CategoryAt(6);P->SubcategoryAt(1);
    for(const auto& Row:ContextData->Game().db->table("weapons"))
    {
     const auto Id=ei::lower(ei::Database::text(Row,"name"));const auto Materials=ei::shops::materialsFor(*ContextData->Game().db,"bp:"+Id);
     if(Materials.empty() || !P->Results.Contains(UTF8_TO_TCHAR(ei::wiki::itemKey(Id).c_str())))continue;
     S->Specification=UTF8_TO_TCHAR((Id+"."+Materials[0]+"@3").c_str());break;
    }
    P->OpenContext(S->Specification);
   });
   break;
  case 8:
   Set(TEXT("material_wear_context"),!State->Specification.IsEmpty() && P->SelectedVariant()==State->Specification);
   if(auto* ContextData=UEIGameDataSubsystem::Get(W))
   {
    const auto Reference=EIWikiReference::Create(ContextData->Game());
    const FString PrimaryTitle=UTF8_TO_TCHAR(ei::play::itemTitle(ContextData->Game(),TCHAR_TO_UTF8(*State->Specification)).c_str());
    const FString ReferenceTitle=UTF8_TO_TCHAR(ei::play::itemTitle(*Reference.View,TCHAR_TO_UTF8(*State->Specification)).c_str());
    State->Json->SetStringField(TEXT("item_context_specification"),State->Specification);
    State->Json->SetStringField(TEXT("item_primary_title"),PrimaryTitle);
    State->Json->SetStringField(TEXT("item_reference_title"),ReferenceTitle);
    Set(TEXT("reference_caption_language"),PrimaryTitle==ReferenceTitle || !P->ArticleLines.Contains(PrimaryTitle));
   }
   P->Home();P->HistoryStep(-1);Set(TEXT("variant_history"),P->SelectedVariant()==State->Specification);
   P->Reload();Set(TEXT("variant_reload"),P->SelectedVariant()==State->Specification);Shot(TEXT("item-context"));
   Defer([P,S=&State.Get()]{S->Spell=TEXT("spell:arrow{e1}");P->OpenContext(S->Spell);});break;
  case 9:
   State->Json->SetStringField(TEXT("spell_actual_key"),P->Current);State->Json->SetStringField(TEXT("spell_actual_variant"),P->SelectedVariant());
   Set(TEXT("spell_rune_context"),P->Current==TEXT("spell/arrow%7Be1%7D") && P->SelectedVariant()==State->Spell);
   P->Reload();Set(TEXT("spell_reload"),P->Current==TEXT("spell/arrow%7Be1%7D"));Shot(TEXT("spell-context"));
   Defer([P,S=&State.Get()]{P->Close();S->Json->SetBoolField(TEXT("pause_restored"),UGameplayStatics::IsGamePaused(S->World.Get())==S->Paused);S->Options=WikiBrowseOptions(S->World.Get());});break;
  case 10:
   if(State->Options.IsValid())
   {
    State->Options->ShowGroup(10);
    int32 WikiRow=INDEX_NONE;for(const auto& Entry:State->Options->Rows)if(Entry.Value.Name==TEXT("wiki_context"))WikiRow=Entry.Key;
    State->Options->Sel=WikiRow;State->Options->bWaiting=true;
    WikiBrowsePress(EKeys::F7);Set(TEXT("options_capture_guard"),!P->IsUp() && !State->Options->bWaiting && State->Options->KeyAssigns>0);
    const auto* Row=State->Options->Rows.Find(WikiRow);
    Set(TEXT("localized_binding_option"),Row && Row->Label==EIWikiBrowseText::T(TEXT("Wiki under pointer")) && Row->Tip.Contains(EIWikiBrowseText::T(TEXT("Open the wiki for the item, spell, creature or quest under the pointer. With no subject under the pointer, open the wiki home page."))));
    State->Options->bWaiting=true;WikiBrowsePress(EKeys::Pause);Shot(TEXT("binding"));
   }
   break;
  case 11:
   if(State->Options.IsValid())State->Options->Accept();
   FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiBrowsePress(EKeys::F7);Set(TEXT("old_key_unmapped"),!P->IsUp());
   WikiBrowsePress(EKeys::Pause);Set(TEXT("rebound_key_open"),P->IsUp());
   WikiBrowsePress(EKeys::Pause);Set(TEXT("rebound_key_close"),!P->IsUp());
   {
    auto Keys=EIOptions::Keys();Keys["wiki_context"]={};EIOptions::Commit(EIOptions::Values(),&Keys);
    WikiBrowsePress(EKeys::Pause);Set(TEXT("explicit_unbind"),!P->IsUp());
    Keys["wiki_context"]={"F7"};EIOptions::Commit(EIOptions::Values(),&Keys);
   }
   if(auto* Mode=W->GetAuthGameMode<AEIPlayGameMode>())
   {
    if(auto* Script=UEIScriptSubsystem::Get(W))
    {
     const std::string Variable="q."+std::string(TCHAR_TO_UTF8(*Mode->CurrentZone.ToLower()))+".z12q1";
     State->Quest=UTF8_TO_TCHAR(Variable.c_str());State->QuestBefore=Script->Var(Variable);Script->SetVar(Variable,1);
    }
    Mode->OpenQuests();
   }
   break;
  case 12:
   if(auto* Mode=W->GetAuthGameMode<AEIPlayGameMode>())
   {
    if(Mode->Objectives.IsValid() && Mode->Objectives->IsUp())
    {
     Mode->Objectives->RestPointer(FVector2f(100,42));const FString Expected=Mode->Objectives->WikiContext();
     WikiBrowsePress(EKeys::F7);Set(TEXT("quest_pointer_context"),Expected.StartsWith(TEXT("quest/")) && P->Current==Expected);
     Shot(TEXT("quest-context"));
     Defer([P,Mode,S=&State.Get()]{P->Close();Mode->Objectives->Close();if(auto* Script=UEIScriptSubsystem::Get(S->World.Get());Script && !S->Quest.IsEmpty())Script->SetVar(TCHAR_TO_UTF8(*S->Quest),S->QuestBefore);});
    }
    else Set(TEXT("quest_pointer_context"),false);
   }
   break;
  default:
   State->Json->SetStringField(TEXT("language"),EIText::Language());State->Json->SetStringField(TEXT("campaign"),Data?UTF8_TO_TCHAR(EIWikiReference::Campaign(Data->Game()).c_str()):TEXT(""));
   FString Text;FJsonSerializer::Serialize(State->Json,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*State->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
   if(P->IsUp())P->Close();State->Options.Reset();FPlatformMisc::RequestExit(false);return false;
  }
  return true;
 }));
}
