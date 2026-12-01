#include "EIWikiPageSmoke.h"
#include "EIWiki.h"
#include "EIText.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformMisc.h"
#include "Input/HittestGrid.h"
#include "Layout/WidgetPath.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "Misc/Paths.h"

// The article page's controls through real input routes: pointer events through the window's hit
// test, keys through Slate. tools/tests/test_unreal_wikipage.py reads what it writes.
namespace {
FVector2D WikiPageAbsolute(const SEIWiki& P,const FVector2f& At){const auto& G=P.GetCachedGeometry();return G.LocalToAbsolute(FVector2D(At/FMath::Max(.01f,G.Scale)));}
FWidgetPath WikiPagePathAt(const SEIWiki& P,const FVector2D& Point)
{
 FWidgetPath Owner;auto& App=FSlateApplication::Get();
 if(!App.GeneratePathToWidgetUnchecked(ConstCastSharedRef<SWidget>(P.AsShared()),Owner))return {};
 auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(Point,0,false);
 return FWidgetPath(MakeArrayView(Bubble));
}
bool WikiPageMove(const SEIWiki& P,const FVector2D& From,const FVector2D& To,bool bHeld)
{
 auto& App=FSlateApplication::Get();FWidgetPath Path=WikiPagePathAt(P,To);
 TSet<FKey> Buttons;if(bHeld)Buttons.Add(EKeys::LeftMouseButton);
 FPointerEvent Move(0,To,From,Buttons,EKeys::Invalid,0,FModifierKeysState());
 // Held, it is a real move: a synthetic one tells the captor nothing.
 return App.RoutePointerMoveEvent(Path,Move,!bHeld);
}
bool WikiPagePress(const SEIWiki& P,const FVector2f& At,bool bDown)
{
 auto& App=FSlateApplication::Get();const FVector2D Point=WikiPageAbsolute(P,At);FWidgetPath Path=WikiPagePathAt(P,Point);
 if(!Path.IsValid())return false;
 TSet<FKey> Buttons;if(bDown)Buttons.Add(EKeys::LeftMouseButton);
 FPointerEvent Event(0,Point,Point,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState());
 return bDown?App.RoutePointerDownEvent(Path,Event).IsEventHandled():App.RoutePointerUpEvent(Path,Event).IsEventHandled();
}
bool WikiPageClick(const SEIWiki& P,const FVector2f& At)
{
 if(At.X<0)return false;
 WikiPageMove(P,WikiPageAbsolute(P,At),WikiPageAbsolute(P,At),false);
 const bool Down=WikiPagePress(P,At,true);const bool Up=WikiPagePress(P,At,false);
 return Down && Up;
}
void WikiPageWheel(const SEIWiki& P,const FVector2f& At,float Delta)
{
 auto& App=FSlateApplication::Get();const FVector2D Point=WikiPageAbsolute(P,At);FWidgetPath Path=WikiPagePathAt(P,Point);
 FPointerEvent Event(0,Point,Point,TSet<FKey>(),EKeys::Invalid,Delta,FModifierKeysState());
 App.RouteMouseWheelOrGestureEvent(Path,Event,nullptr);
}
void WikiPageKey(const FKey& Key,bool Ctrl=false,bool Alt=false)
{
 const FModifierKeysState Mods(false,false,Ctrl,false,Alt,false,false,false,false);
 auto& App=FSlateApplication::Get();App.ProcessKeyDownEvent(FKeyEvent(Key,Mods,0,false,0,0));App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));
}
}

void EIWikiPageSmoke::Start(UWorld* World)
{
 FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiPageSmoke="),Output))return;
 static bool Started=false;if(Started)return;Started=true;
 struct FWikiPageProbe
 {
  TWeakObjectPtr<UWorld> World;FString Output,Map=TEXT("map/gz1g");TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();
  double Next=FPlatformTime::Seconds()+8;int32 Step=0,Pins=0,CreaturePins=0;FVector2f DragFrom=FVector2f::ZeroVector;FString FirstLink,Before;
 };
 const auto S=MakeShared<FWikiPageProbe>();S->World=World;S->Output=Output;
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([S](float)
 {
  auto* W=S->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized())return false;
  if(FPlatformTime::Seconds()<S->Next)return true;
  S->Next=FPlatformTime::Seconds()+.35;
  auto* P=EIWiki::Panel(W);if(!P)return true;
  const auto Set=[&](const TCHAR* Key,bool Value){S->Json->SetBoolField(Key,Value);};
  const auto Shot=[&](const TCHAR* Phase){FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(S->Output,TEXT(""))+TEXT("-")+Phase+TEXT(".png"),true,false);};
  switch(S->Step++)
  {
  case 0:FSlateApplication::Get().SetAllUserFocusToGameViewport();WikiPageKey(EKeys::F7);break;
  case 1:Set(TEXT("opened"),P->IsUp());S->Json->SetNumberField(TEXT("catalog_pages"),P->CatalogPages());S->Json->SetNumberField(TEXT("results"),P->Results.Num());P->Navigate(S->Map);break;
  case 2:
   Set(TEXT("map_page"),P->Current==S->Map);S->Pins=P->PinGroupCount();
   Set(TEXT("creature_filter_click"),WikiPageClick(*P,P->MapCheckCenter(2)));break;
  case 3:
   Set(TEXT("creatures_shown"),P->MapKindOn(2) && P->PinGroupCount()>S->Pins);S->CreaturePins=P->PinGroupCount();Shot(TEXT("creatures"));
   Set(TEXT("exit_filter_click"),WikiPageClick(*P,P->MapCheckCenter(0)));break;
  case 4:
   Set(TEXT("exits_hidden"),!P->MapKindOn(0) && P->PinGroupCount()<S->CreaturePins);
   WikiPageClick(*P,P->MapCheckCenter(0));break;
  case 5:
   // The name filter by real typing: click its box, then key characters.
   Set(TEXT("exits_back"),P->MapKindOn(0) && P->PinGroupCount()==S->CreaturePins);
   WikiPageClick(*P,P->MapSearchCenterNow());
   break;
  case 6:
   for(const TCHAR Ch:FString(TEXT("zzzz")))FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(Ch,FModifierKeysState(),0,false));
   break;
  case 7:
   Set(TEXT("search_typed"),P->MapQueryNow()==TEXT("zzzz"));
   Set(TEXT("search_filters_creatures"),P->PinGroupCount()<S->CreaturePins);Shot(TEXT("search"));
   P->SetMapQuery(TEXT(""));FSlateApplication::Get().SetKeyboardFocus(P->AsShared());break;
  case 8:
   // Scroll to zoom, drag to pan, as WikiPreview._gui_input.
   {const FVector2f Mid=P->PreviewRoomNow().GetCenter();WikiPageWheel(*P,Mid,1);WikiPageWheel(*P,Mid,1);WikiPageWheel(*P,Mid,1);WikiPageWheel(*P,Mid,1);}
   break;
  case 9:
   Set(TEXT("wheel_zooms_map"),P->PreviewZoom<.8f);S->Json->SetNumberField(TEXT("map_zoom"),P->PreviewZoom);
   {
    // A point with no marker: the box's corner.
    const auto Room=P->PreviewRoomNow();S->DragFrom=Room.Min+FVector2f(6,6);
    WikiPageMove(*P,WikiPageAbsolute(*P,S->DragFrom),WikiPageAbsolute(*P,S->DragFrom),false);
    WikiPagePress(*P,S->DragFrom,true);
    const FVector2D From=WikiPageAbsolute(*P,S->DragFrom),To=WikiPageAbsolute(*P,S->DragFrom+FVector2f(30,20));
    WikiPageMove(*P,From,To,true);
    WikiPagePress(*P,S->DragFrom+FVector2f(30,20),false);
   }
   break;
  case 10:
   Set(TEXT("drag_pans_map"),!P->MapPanNow().IsNearlyZero());S->Json->SetNumberField(TEXT("map_pan_x"),P->MapPanNow().X);
   WikiPageClick(*P,P->PreviewRoomNow().Min+FVector2f(6,6));
   // Reset view is the last button of its row.
   P->ResetPreview();break;
  case 11:
   {
    // A marker: its list opens, a row navigates, Back returns with the mark kept.
    int32 Group=INDEX_NONE;const auto Room=P->PreviewRoomNow();
    for(int32 I=0;I<P->PinGroupCount();++I){const auto C=P->PinGroupCenter(I);if(Room.IsInside(C)){Group=I;break;}}
    Set(TEXT("pin_clicked"),Group!=INDEX_NONE && WikiPageClick(*P,P->PinGroupCenter(Group)));
   }
   break;
  case 12:Set(TEXT("pin_list_open"),P->PopupRowCount()>0);Shot(TEXT("popup"));S->Before=P->Current;Set(TEXT("pin_row_clicked"),WikiPageClick(*P,P->PopupRowCenter(0)));break;
  case 13:
   Set(TEXT("pin_row_navigates"),P->Current!=S->Before);S->Json->SetStringField(TEXT("pin_target"),P->Current);
   {const FVector2f Back=P->PreviewRoomNow().Min;(void)Back;P->HistoryStep(-1);}
   break;
  case 14:
   Set(TEXT("back_to_map"),P->Current==S->Map);
   // A link in the article, by pointer.
   S->Before=P->Current;Set(TEXT("article_link_click"),WikiPageClick(*P,P->LinkCenter(TEXT("wiki://"))));break;
  case 15:
   Set(TEXT("article_link_navigates"),P->Current!=S->Before);S->Json->SetStringField(TEXT("link_target"),P->Current);
   WikiPageKey(EKeys::Left,false,true);break;
  case 16:Set(TEXT("alt_left_returns"),P->Current==S->Before);P->Navigate(TEXT("creature/wolfgreyf1"));break;
  case 17:
   // The creature's page: its map link marks it on the map.
   // Its table of places lies below the fold: the wheel's way there, then the click.
   {
    const FBox2f Article=P->ArticleRoomNow();const FVector2f Link=P->LinkCenter(TEXT("wiki://map/"));
    if(Link.X>=0 && !Article.IsInside(Link))P->SetArticleScroll(P->ScrollPosition()+Link.Y-Article.GetCenter().Y);
   }
   S->Before=P->Current;Set(TEXT("creature_map_link"),WikiPageClick(*P,P->LinkCenter(TEXT("wiki://map/"))));break;
  case 18:Set(TEXT("map_marks_the_creature"),P->Current.StartsWith(TEXT("map/")) && !P->MapHighlightNow().IsEmpty() && P->MapKindOn(2));Shot(TEXT("highlight"));P->Navigate(TEXT("item/axe"));break;
  case 19:
   // Scroll by the wheel over the article.
   {const auto Before=P->ScrollPosition();WikiPageWheel(*P,P->ArticleRoomNow().GetCenter(),-3);Set(TEXT("wheel_scrolls_article"),P->ScrollPosition()>Before);}
   S->Before=P->PageShown().html.c_str();
   P->ChooseVersion(TEXT("axe.iron"));
   break;
  case 20:
   Set(TEXT("version_changes_page"),FString(P->PageShown().html.c_str())!=S->Before && P->SelectedVariant()==TEXT("axe.iron"));
   Set(TEXT("copy_link_click"),WikiPageClick(*P,P->ActionCenter(TEXT("link"))));break;
  case 21:
   {FString Clip;FPlatformApplicationMisc::ClipboardPaste(Clip);Set(TEXT("copy_link_value"),Clip.Contains(TEXT("page=item%2Faxe")) && Clip.Contains(TEXT("version=axe.iron")));S->Json->SetStringField(TEXT("clipboard"),Clip);Set(TEXT("copy_link_note"),!P->CreationStatusNow().IsEmpty());Shot(TEXT("copied"));}
   P->Navigate(TEXT("quest/q0g"));break;
  case 22:
   Set(TEXT("hints_on"),P->ArticleLines.ContainsByPredicate([&](const FString& L){return L==UTF8_TO_TCHAR(ei::wiki::page::text("Quest hints",TCHAR_TO_UTF8(*EIText::Language())).c_str());}));
   Set(TEXT("hints_click"),WikiPageClick(*P,P->ActionCenter(TEXT("hints"))));break;
  case 23:
   Set(TEXT("hints_off"),!P->ArticleLines.ContainsByPredicate([&](const FString& L){return L==UTF8_TO_TCHAR(ei::wiki::page::text("Quest hints",TCHAR_TO_UTF8(*EIText::Language())).c_str());}));
   P->Home();break;
  case 24:P->Navigate(TEXT("guide/recent"));Set(TEXT("recent_page"),P->Current==TEXT("guide/recent"));break;
  case 25:P->Navigate(TEXT("mechanics/planning"));break;
  case 26:WikiPageKey(EKeys::Escape);break;
  default:
   {
    S->Json->SetStringField(TEXT("language"),EIText::Language());
    FString Text;FJsonSerializer::Serialize(S->Json,TJsonWriterFactory<>::Create(&Text));
    FFileHelper::SaveStringToFile(Text,*S->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    if(P->IsUp())P->Close();
    FPlatformMisc::RequestExit(false);
   }
   return false;
  }
  return true;
 }));
}
