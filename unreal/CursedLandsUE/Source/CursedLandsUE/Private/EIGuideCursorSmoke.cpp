#include "EIGuideCursorSmoke.h"
#include "EIHUD.h"
#include "EIUnit.h"
#include "EIPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIMessageBox.h"
#include "EICamp.h"
#include "EIGuide.h"
#include "EIWiki.h"
#include "EISaveScreens.h"
#include "EIFormats_talk.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Input/HittestGrid.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Layout/WidgetPath.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "EIDaylightSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_COMPLEX_AUTOMATION_TEST(FEIVillageCursorHudTest, "CursedLands.Campaign.Cursor.VillageHud",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

void FEIVillageCursorHudTest::GetTests(TArray<FString>& Names, TArray<FString>& Commands) const
{
	if (FParse::Param(FCommandLine::Get(), TEXT("EIVillageCursorHudTest")))
	{
		Names.Add(GetBeautifiedTestName());
		Commands.Add(FString());
	}
}

bool FEIVillageCursorHudTest::RunTest(const FString& Parameters)
{
	UWorld* World = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWorld() : nullptr;
	auto* PC = World ? Cast<AEIPlayerController>(World->GetFirstPlayerController()) : nullptr;
	auto* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	auto* Daylight = World ? UEIDaylightSubsystem::Get(World) : nullptr;
	if (!TestTrue(TEXT("campaign HUD and daylight subsystem"), Hud && Daylight)) return false;

	const bool bJournalWasOpen = Hud->IsJournalOpen();
	ON_SCOPE_EXIT { Hud->SetJournal(bJournalWasOpen); };
	TGuardValue<std::string> RestoreZoneType(Daylight->Zone.type, "game");
	for (const FIntPoint Resolution : {FIntPoint(2560, 1440), FIntPoint(3840, 2160)})
	{
		const float Scale = Resolution.Y / 600.0f;
		const auto OverPanelTab = [&]
		{
			return Hud->CursorOverHud(10 * Scale, 15 * Scale, Resolution.X, Resolution.Y);
		};
		Daylight->Zone.type = "game";
		Hud->SetJournal(false);
		TestTrue(TEXT("visible field panel receives the cursor at the edge"), OverPanelTab());
		Daylight->Zone.type = "brief";
		TestFalse(TEXT("hidden village panel leaves that point available for NPC targeting"), OverPanelTab());
		Hud->SetJournal(true);
		TestTrue(TEXT("open village journal still captures the cursor"), OverPanelTab());
	}
	return true;
}
#endif

namespace {
void GuideProbePress(const FKey& Key,bool Ctrl=false)
{
 const FModifierKeysState Mod(false,false,Ctrl,false,false,false,false,false,false);
 auto& App=FSlateApplication::Get();App.ProcessKeyDownEvent(FKeyEvent(Key,Mod,0,false,0,0));
 App.ProcessKeyUpEvent(FKeyEvent(Key,FModifierKeysState(),0,false,0,0));
}
bool GuideProbeClick(SEIOptions& Panel,const FVector2f& P800)
{
 auto& App=FSlateApplication::Get();const auto& G=Panel.GetCachedGeometry();
 const FVector2f Size=FVector2f(G.GetLocalSize())*G.Scale;const auto Fit=ei::talk::fitFrame(Size.X,Size.Y);
 const FVector2D P=G.LocalToAbsolute(FVector2D(Fit.x(P800.X),Fit.y(P800.Y))/G.Scale);
 FWidgetPath Owner;if(!App.GeneratePathToWidgetUnchecked(Panel.AsShared(),Owner))return false;
 auto Bubble=Owner.GetWindow()->GetHittestGrid().GetBubblePath(P,0,false);FWidgetPath Path(MakeArrayView(Bubble));
 if(!Path.ContainsWidget(&Panel))return false;
 TSet<FKey> Buttons;App.RoutePointerMoveEvent(Path,FPointerEvent(0,P,P,Buttons,EKeys::Invalid,0,FModifierKeysState()),true);
 Buttons.Add(EKeys::LeftMouseButton);const bool Down=App.RoutePointerDownEvent(Path,FPointerEvent(0,P,P,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState())).IsEventHandled();
 Buttons.Reset();return App.RoutePointerUpEvent(Path,FPointerEvent(0,P,P,Buttons,EKeys::LeftMouseButton,0,FModifierKeysState())).IsEventHandled() && Down;
}
struct FGuideCursorProbeState {
 TWeakObjectPtr<UWorld> World;FString Output;TArray<uint8> Before;
 TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Stages,Rows;
 TSharedPtr<SEIOptions> Options;double At=0,Start=FPlatformTime::Seconds();int32 Step=0;
 int32 StoredDisplayMode = INDEX_NONE;
 int32 Cursor=0,Hints=0;bool bReload=false,bDisplay=false;FKey Release;int32 ReleaseFrames=0;double ReleaseAt=0,ShotAfter=0,PendingAt=0;TFunction<void()> Pending;
};
}
void EIGuideCursorSmoke::Start(UWorld* World)
{
 FString Output;if(!FParse::Value(FCommandLine::Get(),TEXT("EIGuideCursorProbe="),Output))return;
 static bool Started=false;if(Started)return;Started=true;
 const auto S=MakeShared<FGuideCursorProbeState>();S->World=World;S->Output=Output;
 S->bReload=FParse::Param(FCommandLine::Get(),TEXT("EIGuideCursorReload"));
 S->bDisplay=FParse::Param(FCommandLine::Get(),TEXT("EIGuideCursorDisplay"));
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([S](float){
 auto* W=S->World.Get();if(!W || W->bIsTearingDown || !FSlateApplication::IsInitialized()){S->Pending=nullptr;S->Options.Reset();return false;}
 const double Now=FPlatformTime::Seconds();
 if(S->Release.IsValid() && --S->ReleaseFrames<=0){if(auto* Controller=Cast<AEIPlayerController>(W->GetFirstPlayerController()))Controller->InputKey(FInputKeyEventArgs::CreateSimulated(S->Release,IE_Released,0));S->Release=FKey();}
 if(S->Pending && Now>=S->PendingAt){auto Action=MoveTemp(S->Pending);Action();S->At=Now+.3;return true;}
 if(Now<S->At || Now-S->Start<5)return true;
 auto* PC=Cast<AEIPlayerController>(W->GetFirstPlayerController());auto* Mode=W->GetAuthGameMode<AEIPlayGameMode>();
 auto* Hud=PC?Cast<AEIHUD>(PC->GetHUD()):nullptr;if(!PC || !Hud || !Mode || !PC->DirectLeader())return true;
 auto Mutate=[&](TFunction<void()> Action){if(Now<S->ShotAfter){S->Pending=MoveTemp(Action);S->PendingAt=S->ShotAfter;}else Action();};
 auto GameKey=[&](FKey Key){TWeakObjectPtr<AEIPlayerController> Player=PC;Mutate([S,Player,Key]{if(auto* Controller=Player.Get())Controller->InputKey(FInputKeyEventArgs::CreateSimulated(Key,IE_Pressed,1));S->Release=Key;S->ReleaseFrames=3;S->ReleaseAt=FPlatformTime::Seconds()+.08;});};
 auto UIKey=[&](FKey Key,bool Ctrl=false){Mutate([Key,Ctrl]{GuideProbePress(Key,Ctrl);});};
 auto Option=[&](const char* Name,int32 Value){Mutate([Name,Value]{EIOptions::Set(Name,Value);});};
 auto Set=[&](const TCHAR* Key,bool Value){S->Json->SetBoolField(Key,Value);};
 auto Shot=[&](const TCHAR* Phase){S->ShotAfter=Now+.2;FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(S->Output,TEXT(""))+TEXT("-")+Phase+TEXT(".png"),true,false);};
 auto Record=[&](const TCHAR* Phase){const auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("phase"),Phase);Hud->ControlGuideFields(*Row);PC->CursorFields(*Row);Row->SetBoolField(TEXT("options_open"),Mode->OptionsPanel.IsValid() && Mode->OptionsPanel->IsUp());Row->SetBoolField(TEXT("wiki_open"),EIWiki::Up(W));Row->SetBoolField(TEXT("journal_open"),Hud->IsJournalOpen());Row->SetBoolField(TEXT("camp_open"),UEICampSubsystem::Get(W)->IsOpen());Row->SetBoolField(TEXT("quests_open"),Mode->IsObjectivesOpen());Row->SetBoolField(TEXT("menu_open"),Mode->IsEscMenuOpen());Row->SetBoolField(TEXT("save_open"),Mode->SaveLoad.IsValid() && Mode->SaveLoad->IsUp());Row->SetBoolField(TEXT("guide_open"),Hud->IsGuideUp());Row->SetBoolField(TEXT("paused"),UGameplayStatics::IsGamePaused(W));PC->DirectFields(*Row);S->Stages.Add(MakeShared<FJsonValueObject>(Row));};
 auto Finish=[&](const FString& Error){S->Json->SetStringField(TEXT("error"),Error);S->Json->SetNumberField(TEXT("phase"),S->Step);S->Json->SetArrayField(TEXT("stages"),S->Stages);S->Json->SetArrayField(TEXT("rows"),S->Rows);FString Text;FJsonSerializer::Serialize(S->Json,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*S->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);S->Options.Reset();FPlatformMisc::RequestExit(false);};
 auto Click=[&](FVector2f Point){const bool Ok=S->Options.IsValid() && GuideProbeClick(*S->Options,Point);if(!Ok)S->Json->SetBoolField(TEXT("all_hit_tests"),false);};
 auto Row=[&](int32 Index){Click(SEIOptions::RowPoint(Index,false));};
 auto Discard=[&]{
  if (!Mode->MenuBox.IsValid() || !Mode->MenuBox->IsUp()) return false;
  Mode->MenuBox->Answer(false);
  return !S->Options->IsUp() && !S->Options->Changed();
 };
 auto CaptureOption=[&](int32 Index,const TCHAR* Name){if(!S->Options->Rows.Contains(Index))return;const auto& Option=S->Options->Rows[Index];const auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("name"),Name);J->SetStringField(TEXT("label"),Option.Label);J->SetStringField(TEXT("help"),Option.Tip);TArray<TSharedPtr<FJsonValue>> Choices;for(const auto& C:Option.Choices)Choices.Add(MakeShared<FJsonValueString>(C));J->SetArrayField(TEXT("choices"),Choices);S->Rows.Add(MakeShared<FJsonValueObject>(J));};
 if(Now-S->Start>105){Finish(TEXT("guide/cursor timeout"));return false;}
 S->At=Now+.6;
 if(S->bDisplay){
  const int32 DisplayStep = S->Step++;
  switch (DisplayStep) {
  case 0:
   S->StoredDisplayMode = EIOptions::Get("display_mode");
   S->Json->SetNumberField(TEXT("stored_display_mode"), S->StoredDisplayMode);
   FSlateApplication::Get().SetAllUserFocusToGameViewport();
   Mode->OpenOptions();S->Options=Mode->OptionsPanel;Set(TEXT("all_hit_tests"),true);break;
  case 1:Click(SEIOptions::GroupPoint(ei::options::ScreenGroup));break;
  case 2:Row(1);break;
  case 3:UIKey(EKeys::Right);break;
  // Screen rows are draft values until Accept. The launched window and the
  // preference on disk may legitimately have different display modes.
  case 4:
  case 6:
  {
   int32 Width=0,Height=0;
   PC->GetViewportSize(Width, Height);
   if (DisplayStep == 4)
   {
    S->Json->SetNumberField(TEXT("draft_display_width"), Width);
    S->Json->SetNumberField(TEXT("draft_display_height"), Height);
    S->Json->SetNumberField(TEXT("changed_resolution_code"), S->Options->Values["resolution"]);
    Shot(TEXT("draft-display"));
   }
   else
   {
    S->Json->SetNumberField(TEXT("changed_display_width"), Width);
    S->Json->SetNumberField(TEXT("changed_display_height"), Height);
    Set(TEXT("changed_display_saved"), EIOptions::Get("resolution") == S->Options->Values["resolution"] && !S->Options->IsUp());
    Shot(TEXT("changed-display"));
   }
   break;
  }
  case 5:Click(FVector2f(250,550));break;
  case 7:Mode->OpenOptions();S->Options=Mode->OptionsPanel;break;
  case 8:Click(SEIOptions::GroupPoint(ei::options::ScreenGroup));break;
  case 9:Row(0);break;
  case 10:UIKey(EKeys::Left);break;
  case 11:
   Set(TEXT("changed_mode_pending"), EIOptions::CurrentDisplayMode() == 0 && S->Options->Values["display_mode"] == 2
       && EIOptions::Get("display_mode") == S->StoredDisplayMode);
   break;
  case 12:Click(FVector2f(550,550));break;
  case 13:Set(TEXT("display_discarded"), Discard());break;
  case 14:
   Set(TEXT("changed_mode_restored"), !S->Options->IsUp() && EIOptions::CurrentDisplayMode() == 0
       && EIOptions::Get("display_mode") == S->StoredDisplayMode);
   Mode->OpenOptions();S->Options=Mode->OptionsPanel;break;
  case 15:Click(SEIOptions::GroupPoint(ei::options::ScreenGroup));break;
  case 16:Row(0);break;
  case 17:UIKey(EKeys::Left);break;
  case 18:Click(FVector2f(250,550));break;
  case 19:Set(TEXT("changed_mode_saved"),EIOptions::CurrentDisplayMode()==2 && EIOptions::Get("display_mode")==2 && !S->Options->IsUp());break;
  case 20:Finish(TEXT(""));return false;
  }return true;
 }
 if(S->bReload){Record(TEXT("reloaded"));Set(TEXT("reload_values"),EIOptions::Get("cursor_size")==3 && EIOptions::Get("direct_hints")==2);Shot(TEXT("reloaded"));if(++S->Step>=2){Finish(TEXT(""));return false;}return true;}
 // Both rows stand on the Interface tab.
 const int32 CursorRow=ei::options::find("cursor_size")->row,HintsRow=ei::options::find("direct_hints")->row;
 switch(S->Step++) {
 case 0:S->Cursor=EIOptions::Get("cursor_size");S->Hints=EIOptions::Get("direct_hints");FFileHelper::LoadFileToArray(S->Before,*EIOptions::Path());Set(TEXT("all_hit_tests"),true);FSlateApplication::Get().SetAllUserFocusToGameViewport();Mode->OpenOptions();S->Options=Mode->OptionsPanel;break;
 case 1:Record(TEXT("options-modal"));Click(SEIOptions::GroupPoint(ei::options::InterfaceGroup));break;
 case 2:break; // Interface is a tab: no link to follow
 case 3:Set(TEXT("interface_link"),S->Options->Group==ei::options::InterfaceGroup);CaptureOption(CursorRow,TEXT("cursor_size"));Row(CursorRow);Shot(TEXT("cursor-option"));break;
 case 4:case 5:case 6:case 7:UIKey(EKeys::Right);break;
 case 8:Set(TEXT("cursor_cycle"),S->Options->Values["cursor_size"]==S->Cursor);break;
 case 9:case 10:break; // the guide's row stands on the same tab
 case 11:Set(TEXT("direct_link"),S->Options->Group==ei::options::InterfaceGroup);CaptureOption(HintsRow,TEXT("direct_hints"));Row(HintsRow);Shot(TEXT("guide-option"));break;
 case 12:case 13:UIKey(EKeys::Right);break;
 case 14:Click(FVector2f(550,550));break;
 case 15:Set(TEXT("cancel_prompt"),Mode->MenuBox.IsValid() && Mode->MenuBox->IsUp());UIKey(EKeys::Escape);break;
 case 16:
 {
  // options_panel.gd _ask_unsaved: Esc dismisses the prompt and retains the
  // draft. Only an explicit No discards the edits and closes the panel.
  Set(TEXT("escape_kept_draft"), Mode->MenuBox.IsValid() && !Mode->MenuBox->IsUp()
      && S->Options->IsUp() && S->Options->Changed());
  S->Options->Cancel();
  Set(TEXT("options_discarded"), Discard());
  int32 Width=0,Height=0;
  PC->GetViewportSize(Width, Height);
  S->Json->SetNumberField(TEXT("cancel_view_width"),Width);
  S->Json->SetNumberField(TEXT("cancel_view_height"),Height);
  TArray<uint8> After;
  FFileHelper::LoadFileToArray(After,*EIOptions::Path());
  Set(TEXT("cancel_bytes"), After==S->Before);
  Set(TEXT("cancel_values"), EIOptions::Get("cursor_size")==S->Cursor && EIOptions::Get("direct_hints")==S->Hints);
  Mode->OpenOptions();S->Options=Mode->OptionsPanel;break;
 }
 case 17:Click(SEIOptions::GroupPoint(ei::options::InterfaceGroup));break;
 case 18:break;
 case 19:Row(CursorRow);for(int I=0;I<4 && S->Options->Values["cursor_size"]!=3;++I)UIKey(EKeys::Right);break;
 case 20:case 21:case 22:break;
 case 23:Row(HintsRow);for(int I=0;I<3 && S->Options->Values["direct_hints"]!=2;++I)UIKey(EKeys::Right);break;
 case 24:Click(FVector2f(250,550));break;
 case 25:{int32 Width=0,Height=0;PC->GetViewportSize(Width,Height);S->Json->SetNumberField(TEXT("accept_view_width"),Width);S->Json->SetNumberField(TEXT("accept_view_height"),Height);}Set(TEXT("accepted_values"),EIOptions::Get("cursor_size")==3 && EIOptions::Get("direct_hints")==2);Set(TEXT("accepted_closed"),!S->Options->IsUp());S->Options.Reset();FSlateApplication::Get().SetAllUserFocusToGameViewport();GameKey(EKeys::F6);break;
 case 26:Record(TEXT("full"));Shot(TEXT("full"));GameKey(EKeys::Tab);break;
 case 27:Record(TEXT("pointer"));Shot(TEXT("pointer"));GameKey(EKeys::Tab);break;
 case 28:{const auto Keys=AEIPlayerController::OptionKeysNow(TEXT("wiki_context"));if(!Keys.IsEmpty())UIKey(Keys[0]);break;}
 case 29:Record(TEXT("wiki-modal"));Shot(TEXT("wiki-modal"));UIKey(EKeys::F,true);break;
 case 30:Record(TEXT("wiki-edit"));UIKey(EKeys::Escape);break;
 case 31:Record(TEXT("wiki-restored"));GameKey(EKeys::J);break;
 case 32:Record(TEXT("journal-modal"));GameKey(EKeys::J);break;
 case 33:GameKey(EKeys::B);break;
 case 34:Record(TEXT("camp-modal"));Shot(TEXT("camp-modal"));UIKey(EKeys::Escape);break;
 case 35:GameKey(EKeys::Q);break;
 case 36:Record(TEXT("quests-modal"));UIKey(EKeys::Escape);break;
 case 37:GameKey(EKeys::Escape);break;
 case 38:Record(TEXT("menu-modal"));Mode->EscAction(TEXT("save"));break;
 case 39:Record(TEXT("save-modal"));UIKey(EKeys::Escape);break;
 case 40:Hud->OpenGuide();break;
 case 41:Record(TEXT("guide-modal"));UIKey(EKeys::Escape);break;
 case 42:UGameplayStatics::SetGamePaused(W,true);break;
 case 43:Record(TEXT("paused"));UGameplayStatics::SetGamePaused(W,false);Option("direct_hints",0);break;
 case 44:Record(TEXT("off"));Shot(TEXT("off"));GameKey(EKeys::Tab);break;
 case 45:Record(TEXT("pointer-off"));GameKey(EKeys::Tab);Option("direct_hints",1);break;
 case 46:Record(TEXT("compact"));Shot(TEXT("compact"));PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_DPad_Up,IE_Pressed,1));break;
 case 47:Record(TEXT("pad"));PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_DPad_Up,IE_Released,0));PC->InputTouch(FTouchId(FInputDeviceId::CreateFromInternalId(0),ETouchIndex::Touch1),ETouchType::Began,FVector2D(800,500),1,0);break;
 case 48:Record(TEXT("touch"));PC->InputTouch(FTouchId(FInputDeviceId::CreateFromInternalId(0),ETouchIndex::Touch1),ETouchType::Ended,FVector2D(800,500),0,0);UIKey(EKeys::LeftShift);{TWeakObjectPtr<AEIPlayerController> Player=PC;S->Pending=[Player]{if(auto* Controller=Player.Get())Controller->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::MouseX,IE_Axis,60));};S->PendingAt=Now+1.1;S->At=Now+1.6;}break;
 case 49:Record(TEXT("keyboard-restored"));GameKey(EKeys::F6);break;
 case 50:if(PC->DirectSelected()){GameKey(EKeys::F6);--S->Step;}break;
 case 51:Option("direct_hints",0);PC->PlaceCursor(800,500);break;
 case 52:Record(TEXT("tactical-off"));Option("cursor_size",0);break;
 case 53:Record(TEXT("cursor-auto"));Shot(TEXT("cursor-auto"));Option("cursor_size",1);break;
 case 54:Record(TEXT("cursor-32"));Shot(TEXT("cursor-32"));Option("cursor_size",2);break;
 case 55:Record(TEXT("cursor-48"));Shot(TEXT("cursor-48"));Option("cursor_size",3);break;
 case 56:Record(TEXT("cursor-64"));Shot(TEXT("cursor-64"));Option("direct_hints",2);break;
 case 57:Finish(TEXT(""));return false;
 }
 return true;
 }));
}
