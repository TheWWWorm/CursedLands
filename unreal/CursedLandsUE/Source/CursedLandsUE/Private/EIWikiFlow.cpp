#include "EIWiki.h"
#include "EIArenaGameMode.h"
#include "EIArenaScreen.h"
#include "EIArenaState.h"
#include "EICoopSessionPlayerController.h"
#include "EICamp.h"
#include "EICampScreen.h"
#include "Framework/Application/IInputProcessor.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "EIFormats_hud.h"
#include "EIMenuGameMode.h"
#include "EIPlayGameMode.h"
#include "EIBriefings.h"
#include "EIMovieSubsystem.h"
#include "EIOptionsScreen.h"
#include "EISaveScreens.h"
#include "EIMessageBox.h"
#include "EIGameSetup.h"
#include "EIZoneObjectives.h"
#include "EIText.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"

FString AEIHUD::WikiItemAt(float X,float Y,float W,float H) const
{
 const int32 Belt=ei::hud::beltAt(BeltMask(),DialSize,W,H,X,Y);
 if(BeltItems.IsValidIndex(Belt)) return BeltItems[Belt];
 const int32 Spell=ei::hud::spellCellAt(X,Y,SpellCells.Num(),W,H);
 if(SpellCells.IsValidIndex(Spell)) return TEXT("spell:")+SpellCells[Spell];
 const int32 Weapon=ei::hud::weaponAt(WeaponItems.Num(),DialSize,H,X,Y);
 if(WeaponItems.IsValidIndex(Weapon)) return WeaponItems[Weapon];
 return {};
}

FString SEIZoneObjectives::WikiContext() const
{
 const auto Hit=HitAt(Pointer);
 return Hit.what==ei::objectives::Hit::Row && Quests.IsValidIndex(Hit.index)?TEXT("quest/")+Quests[Hit.index].ToLower():TEXT("map/")+Zone.ToLower();
}

namespace
{
TWeakObjectPtr<UWorld> WikiWorld;
TWeakObjectPtr<UGameViewportClient> WikiViewport;
TSharedPtr<SEIWiki> WikiWidget;
TSharedPtr<SWidget> WikiMenuButton;

bool WikiCanOpen(UWorld* World)
{
 if(!World || World->bIsTearingDown)return false;
 if(const auto* Movie=UEIMovieSubsystem::Get(World);Movie && Movie->IsPlaying())return false;
 if(const auto* Dialog=UEIBriefingSubsystem::Get(World);Dialog && Dialog->IsActive())return false;
 if(const auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>())
 {
  if(Mode->IsGameOver() || Mode->bEscLoading)return false;
  // Trials (AUD-4ee5a66): not over an Arena modal (arena_pve_screen.gd: not _modal_layer.visible).
  if(const auto* Arena=Cast<AEIArenaGameMode>(Mode);Arena && Arena->State() && Arena->State()->Screen.IsValid() && Arena->State()->Screen->WikiBlocked())return false;
  if(Mode->OptionsPanel.IsValid() && Mode->OptionsPanel->IsUp())return false;
  if(Mode->SaveLoad.IsValid() && Mode->SaveLoad->IsUp())return false;
  if(Mode->MenuBox.IsValid() && Mode->MenuBox->IsUp())return false;
 }
 if(const auto* Menu=World->GetAuthGameMode<AEIMenuGameMode>())
  if(!Menu->WikiMayOpen())return false;
 if(const auto* Camp=UEICampSubsystem::Get(World);Camp && Camp->IsOpen() && Camp->Screen.IsValid() && Camp->Screen->bResetDialog)return false;
 return true;
}

}

bool EIWiki::DirectViewKeepsKey(const FKey& Key)
{
 for(const ei::options::Action& A:ei::options::actions())
  if(A.group==ei::options::DirectKeysGroup && AEIPlayerController::DirectBinding(UTF8_TO_TCHAR(A.name)).Contains(Key))return true;
 for(const TCHAR* Action:{TEXT("camera_up"),TEXT("camera_down"),TEXT("camera_left"),TEXT("camera_right")})
  if(AEIPlayerController::OptionKeysNow(Action).Contains(Key))return true;
 return false;
}

namespace
{
struct FWikiPointerContext {FString Page,Item;};
FWikiPointerContext WikiPointerContext(UWorld* World)
{
 if (const auto* Camp=UEICampSubsystem::Get(World); Camp && Camp->IsOpen() && Camp->Screen.IsValid() && !Camp->Screen->HoverItem.IsEmpty())
  return {{},Camp->Screen->HoverItem};
 // Trials: the creature under the pointer on the board, a card or the rail (arena_pve_screen.gd _open_wiki).
 if(const auto* Arena=World->GetAuthGameMode<AEIArenaGameMode>())
  return {Arena->State() && Arena->State()->Screen.IsValid() ? Arena->State()->Screen->WikiPage() : FString(),{}};
 if(const auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>();Mode && Mode->Objectives.IsValid() && Mode->Objectives->IsUp())return {Mode->Objectives->WikiContext(),{}};
 // The seat's own pointer and unit, the one lookup (FieldWikiPointerContext, CL-364).
 FWikiPointerContext Context;
 if(auto* Seat=Cast<AEICampaignViewController>(World->GetFirstPlayerController()))Seat->FieldWikiPointerContext(Context.Page,Context.Item);
 return Context;
}

class FWikiInputProcessor : public IInputProcessor
{
public:
 void Tick(float,FSlateApplication&,TSharedRef<ICursor>) override {}
 bool HandleKeyDownEvent(FSlateApplication&,const FKeyEvent& E) override
 {
  UWorld* W=WikiWorld.Get();
  if(!W || E.IsRepeat())return false;
  // Popup teardown may leave Slate focus outside its former parent path.
  // The wiki owner still consumes one Escape per modal level.
  if(E.GetKey()==EKeys::Escape && EIWiki::Up(W)) {
   if(FSlateApplication::Get().AnyMenusVisible())return false;
   WikiWidget->Escape();return true;
  }
  if(!AEIPlayerController::OptionKeysNow(TEXT("wiki_context")).Contains(E.GetKey()))return false;
  const auto Focus=FSlateApplication::Get().GetKeyboardFocusedWidget();
  if(Focus.IsValid() && (Focus->GetType()==FName(TEXT("SEditableText")) || Focus->GetType()==FName(TEXT("SMultiLineEditableText"))))return false;
  if(FSlateApplication::Get().AnyMenusVisible())return false;
  if(EIWiki::Up(W))
  {
   if(WikiWidget->EditingQuery())return false;
   WikiWidget->Close();return true;
  }
  if(!WikiCanOpen(W))return false;
  // GameHUD._unhandled_key_input: a direct view keeps its own keys, on every seat (a guest's was not asked).
  if(const auto* Seat=Cast<AEICampaignViewController>(W->GetFirstPlayerController());Seat && Seat->FieldDirectView())
  {
   if(EIWiki::DirectViewKeepsKey(E.GetKey()))return false;
  }
  const auto Context=WikiPointerContext(W);EIWiki::Open(W,Context.Page);
  if(!Context.Item.IsEmpty() && WikiWidget.IsValid())WikiWidget->OpenContext(Context.Item);
  return true;
 }
};
TSharedPtr<FWikiInputProcessor> WikiInputProcessor;

void WikiWorldCleanup(UWorld* World, bool, bool)
{
 if (WikiWorld.Get() != World) return;
 if(WikiWidget.IsValid())WikiWidget->ReleaseControls();
 if (WikiViewport.IsValid())
 {
  if (WikiWidget.IsValid()) WikiViewport->RemoveViewportWidgetContent(WikiWidget.ToSharedRef());
  if (WikiMenuButton.IsValid()) WikiViewport->RemoveViewportWidgetContent(WikiMenuButton.ToSharedRef());
 }
 if (FSlateApplication::IsInitialized() && WikiInputProcessor.IsValid())
  FSlateApplication::Get().UnregisterInputPreProcessor(WikiInputProcessor);
 WikiInputProcessor.Reset();
 WikiMenuButton.Reset();
 WikiWidget.Reset();
 WikiViewport.Reset();
 WikiWorld.Reset();
}


}

bool AEICampaignViewController::FieldWikiPointerContext(FString& Page, FString& Item)
{
 Page.Reset();Item.Reset();
 float X=0,Y=0;int32 W=0,H=0;
 if(!SeatWikiPointer(X,Y))return false;
 GetViewportSize(W,H);
 return FieldWikiContextAt(X,Y,W,H,Page,Item);
}

bool AEICampaignViewController::FieldWikiContextAt(float X,float Y,int32 W,int32 H,FString& Page,FString& Item)
{
 // GameHUD._unhandled_key_input on every seat (CL-364): WikiContext.hovered (a belt item, a spell cell or a weapon
 // dial, then the interface's own key), else, off the interface, the unit under the seat's pointer
 // (WikiContext.for_unit). The host and a guest each had this order written out in WikiPointerContext.
 Page.Reset();Item.Reset();
 const auto* Hud=Cast<AEIHUD>(GetHUD());
 if(!Hud)return false;
 Item=Hud->WikiItemAt(X,Y,float(W),float(H));
 if(!Item.IsEmpty())return true;
 // PartyFaces.wiki_context (party_faces.gd:321, every peer): a party face is its unit's page. CL-421: the seat's own
 // faces (SeatCursorFace); AEIHUD::WikiContextAt asked the host's strip on every seat, so a guest's faces had none.
 FEISeatCursorFace Face;
 if(SeatCursorFace(X,Y,W,H,Face))
 {
  if(Face.Prototype.IsEmpty())return false;
  Page=TEXT("creature/")+Face.Prototype.ToLower();
  return true;
 }
 if(Hud->CursorOverHud(X,Y,float(W),float(H)))return false;
 const FString Prototype=SeatWikiCreature();
 if(Prototype.IsEmpty())return false;
 Page=TEXT("creature/")+Prototype.ToLower();
 return true;
}

FString AEIPlayerController::SeatWikiCreature()
{
 // The host's unit under its pointer (game.pick_unit).
 const AEIUnit* Unit=HoveredUnit();
 return Unit?Unit->Prototype:FString();
}

FString AEICoopPlayerController::SeatWikiCreature()
{
 // The replica under the guest's pointer: the prototype in the authority's record.
 const int64 Id=HUDUnderCursor();
 const auto* View=Id?HUDView(Id):nullptr;
 return View?FString(UTF8_TO_TCHAR(View->appearance.prototype.c_str())):FString();
}

namespace EIWiki
{
SEIWiki* Panel(UWorld* World)
{
 if (!World || World->bIsTearingDown || !World->IsGameWorld() || !World->GetGameViewport() || !FSlateApplication::IsInitialized()) return nullptr;
 if (WikiWorld.Get() == World && WikiWidget.IsValid()) return WikiWidget.Get();
 if(WikiWidget.IsValid())WikiWidget->ReleaseControls();
 if (WikiViewport.IsValid())
 {
  if (WikiWidget.IsValid()) WikiViewport->RemoveViewportWidgetContent(WikiWidget.ToSharedRef());
  if (WikiMenuButton.IsValid()) WikiViewport->RemoveViewportWidgetContent(WikiMenuButton.ToSharedRef());
 }
 static bool CleanupRegistered = false;
 if (!CleanupRegistered)
 {
  FWorldDelegates::OnWorldCleanup.AddStatic(&WikiWorldCleanup);
  CleanupRegistered = true;
 }
 WikiWorld = World;
 if (!WikiInputProcessor.IsValid())
 {
  WikiInputProcessor=MakeShared<FWikiInputProcessor>();
  FSlateApplication::Get().RegisterInputPreProcessor(WikiInputProcessor);
 }
 WikiViewport = World->GetGameViewport();
 WikiWidget = SNew(SEIWiki);
 WikiWidget->Setup(World);
 WikiViewport->AddViewportWidgetContent(WikiWidget.ToSharedRef(), 49);
 TWeakObjectPtr<UWorld> Weak(World);
 WikiMenuButton = SNew(SOverlay)
 + SOverlay::Slot().HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(20)
 [ SNew(SBox).WidthOverride(180).HeightOverride(44)
  .Visibility_Lambda([Weak]
  {
   UWorld* W = Weak.Get();
   const AEIMenuGameMode* M = W ? W->GetAuthGameMode<AEIMenuGameMode>() : nullptr;
   const AEIPlayGameMode* P = W ? W->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
   return W && WikiCanOpen(W) && !Up(W) && P && P->IsEscMenuOpen() ? EVisibility::Visible : EVisibility::Collapsed;
  })
  [ SNew(SButton).Text_Lambda([] { return FText::FromString(EIText::T(TEXT("Game wiki")) + TEXT("  ")+AEIPlayerController::OptionKeys(TEXT("wiki_context"))); })
   .OnClicked_Lambda([Weak] { Open(Weak.Get()); return FReply::Handled(); }) ] ];
 WikiViewport->AddViewportWidgetContent(WikiMenuButton.ToSharedRef(), 48);
 return WikiWidget.Get();
}

bool Up(UWorld* World) { return WikiWorld.Get() == World && WikiWidget.IsValid() && WikiWidget->IsUp(); }

void Open(UWorld* World, const FString& Key)
{
 if (SEIWiki* W = Panel(World)) W->Open(Key);
}

void Tick(UWorld* World)
{
 if (!Panel(World)) return;
 SmokeStart(World);

}
}
