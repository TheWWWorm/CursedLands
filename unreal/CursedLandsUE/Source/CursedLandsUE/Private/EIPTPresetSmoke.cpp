#include "EIPTPresetSmoke.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_talk.h"
#include "EIGraphicsSettings.h"
#include "EIPTPresets.h"
#include "EIPTGrassMaterialDiagnostics.h"
#include "EIDlss.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "EIGamepadSubsystem.h"
#include "EIGroundMarks.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIRenderLighting.h"
#include "EIUnit.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"

namespace EIPresetProbe {
struct FInputAction {
 FString Name;
 TFunction<bool()> Ready;
 TFunction<void()> Send;
 double WaitingSince=0;
};
struct FProbe {
 TWeakObjectPtr<UEIDaylightSubsystem> Day;
 TSharedPtr<SEIOptions> Panel;
 FString Output,Case,BlockedOptions,BackupOptions;
 bool SaveBackedUp=false;
 double Start=FPlatformTime::Seconds(),At=0;
 int32 Step=0,RequestedGroup=-1;
 uint64 LastInputFrame=0;
 bool Reload=false,WorldShots=false;
 TArray<uint8> BeforeFile,BeforeUnrelated;
 TUniquePtr<EIPTPresets::FChange> GrassPreview;
 TSharedRef<FJsonObject> Json=MakeShared<FJsonObject>();
 TArray<TSharedPtr<FJsonValue>> Stages,Inputs;
 TArray<FInputAction> InputQueue;
 TFunction<void()> AfterCapture;
};
bool CurrentInput(UWorld* World) {
 if(!World || !World->GetGameViewport() || World->GetGameViewport()->GetWorld()!=World)return false;
 const auto* Pad=UEIGamepadSubsystem::Get(World);return Pad && Pad->OwnsViewportInput();
}
TSharedRef<FJsonObject> InputState(const TSharedPtr<FProbe>& Probe,const FString& Action) {
 auto Out=MakeShared<FJsonObject>();Out->SetStringField(TEXT("action"),Action);
 Out->SetNumberField(TEXT("frame"),double(GFrameCounter));Out->SetNumberField(TEXT("phase"),Probe->Step);
 Out->SetBoolField(TEXT("options_up"),Probe->Panel.IsValid() && Probe->Panel->IsUp());
 Out->SetBoolField(TEXT("options_keyboard_focus"),Probe->Panel.IsValid() && Probe->Panel->HasKeyboardFocus());
 Out->SetNumberField(TEXT("options_group"),Probe->Panel.IsValid()?Probe->Panel->Group:-1);
 Out->SetNumberField(TEXT("options_slide"),Probe->Panel.IsValid()?Probe->Panel->Slide:-1);
 if(Probe->Panel.IsValid())Probe->Panel->PathPaintFields(*Out);
 const auto Focus=FSlateApplication::Get().GetKeyboardFocusedWidget();
 Out->SetStringField(TEXT("keyboard_focus_type"),Focus.IsValid()?Focus->GetTypeAsString():TEXT("none"));
 return Out;
}
void Queue(const TSharedPtr<FProbe>& Probe,const TCHAR* Name,TFunction<bool()> Ready,TFunction<void()> Send) {
 Probe->InputQueue.Add({Name,MoveTemp(Ready),MoveTemp(Send),0});
}
bool PanelReady(const TSharedPtr<FProbe>& Probe,int32 Group,bool Keyboard=false) {
 if(!Probe->Panel.IsValid() || !Probe->Panel->IsUp() || Probe->Panel->Slide<1 || Probe->Panel->Group!=Group)return false;
 const auto Size=Probe->Panel->GetCachedGeometry().GetLocalSize();if(Size.X<=0 || Size.Y<=0)return false;
 if(Keyboard && !Probe->Panel->HasKeyboardFocus())return false;
 if(Group==ei::options::PathGroup || Group==0) {
  auto Fields=MakeShared<FJsonObject>();Probe->Panel->PathPaintFields(*Fields);
  if(!Fields->GetBoolField(TEXT("path_paint_current")))return false;
  // The ladder stands on the Graphics tab; the page it links to keeps the renderer's selector and the link to Display.
  int32 Seen=0;
  for(const auto& Drawn:Probe->Panel->PathPaintRows)Seen|=Drawn.Name==TEXT("lighting")?1:Drawn.Name==TEXT("pt_screen")?2:Drawn.Name==TEXT("lighting_mode")?4:8;
  return Group==0?Probe->Panel->PathPaintRows.Num()==1 && Seen==1:Probe->Panel->PathPaintRows.Num()==2 && Seen==6;
 }
 return true;
}
void Key(const TSharedPtr<FProbe>& Probe,const FKey& Input) {
 const int32 Group=Probe->RequestedGroup;
 Queue(Probe,*Input.ToString(),[Probe,Input,Group](){
  if(Input==EKeys::Escape)if(auto* Day=Probe->Day.Get())if(auto* Mode=Day->GetWorld()->GetAuthGameMode<AEIPlayGameMode>())return Mode->MenuBox.IsValid() && Mode->MenuBox->IsUp() && Mode->MenuBox->HasKeyboardFocus();
  return PanelReady(Probe,Group,true);
 },[Input](){
  auto& App=FSlateApplication::Get();
  App.ProcessKeyDownEvent(FKeyEvent(Input,FModifierKeysState(),0,false,0,0));
  App.ProcessKeyUpEvent(FKeyEvent(Input,FModifierKeysState(),0,false,0,0));
 });
}
void PointerNow(UWorld* World,FVector2D Point,bool Click=false,bool Blank=false) {
 if(auto View=World->GetGameViewport()->GetGameViewportWidget()){
  const FGeometry Geometry=View->GetCachedGeometry();const FVector2D Size=Geometry.GetLocalSize()*Geometry.Scale;
  const auto Frame=ei::talk::fitFrame(float(Size.X),float(Size.Y));
  const FVector2D Pixel=Blank?FVector2D(8,Size.Y-12):FVector2D(Frame.x(float(Point.X)),Frame.y(float(Point.Y)));
  auto& App=FSlateApplication::Get();const FVector2D Old=App.GetCursorPos(),Target=Geometry.LocalToAbsolute(Pixel/Geometry.Scale);
  App.SetCursorPos(Target);App.ProcessMouseMoveEvent(FPointerEvent(0,Target,Old,TSet<FKey>(),EKeys::Invalid,0,FModifierKeysState()),true);
  if(Click){TSet<FKey> Pressed;Pressed.Add(EKeys::LeftMouseButton);App.ProcessMouseButtonDownEvent(nullptr,FPointerEvent(0,Target,Target,Pressed,EKeys::LeftMouseButton,0,FModifierKeysState()));App.ProcessMouseButtonUpEvent(FPointerEvent(0,Target,Target,TSet<FKey>(),EKeys::LeftMouseButton,0,FModifierKeysState()));}
 }
}
void Pointer(const TSharedPtr<FProbe>& Probe,UWorld* World,FVector2D Point,bool Click=false,bool Blank=false) {
 const int32 Group=Probe->RequestedGroup;
 Queue(Probe,Click?TEXT("pointer-click"):TEXT("pointer-move"),[Probe,Group](){return PanelReady(Probe,Group);},[World,Point,Click,Blank](){PointerNow(World,Point,Click,Blank);});
}
void Footer(const TSharedPtr<FProbe>& Probe,UWorld* World,bool Accept) {
 const auto& Rect=Accept?ei::options::OkRect:ei::options::CancelRect;
 Pointer(Probe,World,FVector2D(Rect.x+Rect.w*.5f,Rect.y+Rect.h*.5f),true);
}
void SelectLighting(const TSharedPtr<FProbe>& Probe) {
 // The Lighting ladder (ei::options::LightingRow) writes pt_mode, which has no row of its own.
 Probe->RequestedGroup=0;
 Queue(Probe,TEXT("select-lighting"),[Probe](){return PanelReady(Probe,0) && Probe->Panel->Rows.Contains(ei::options::LightingRow);},[Probe](){Probe->Panel->Sel=ei::options::LightingRow;});
}
void Select(const TSharedPtr<FProbe>& Probe,const char* Name) {
 const auto* Option=ei::options::find(Name);if(!Option)return;
 const int32 Group=Option->group,Row=Option->row;
 Queue(Probe,TEXT("select-control"),[Probe,Group,Row](){return PanelReady(Probe,Group) && Probe->Panel->Rows.Contains(Row);},[Probe,Row](){Probe->Panel->Sel=Row;});
}
void Page(const TSharedPtr<FProbe>& Probe,AEIPlayGameMode* Mode,int32 Group) {
 UWorld* World=Mode->GetWorld();Probe->RequestedGroup=Group;
 Queue(Probe,TEXT("open-options"),[](){return true;},[Probe,Mode](){if(!Probe->Panel.IsValid() || !Probe->Panel->IsUp()){Mode->OpenOptions();Probe->Panel=Mode->OptionsPanel;}});
 // The page's tab, then each link row on the way down (ei::options::route).
 const int32 Tab=ei::options::tabOf(Group);
 Queue(Probe,TEXT("tab"),[Probe](){return Probe->Panel.IsValid() && PanelReady(Probe,Probe->Panel->Group);},[World,Tab](){PointerNow(World,FVector2D(SEIOptions::GroupPoint(Tab)),true);});
 for(const ei::options::PageLink& Step:ei::options::route(Group)){
  const int32 From=Step.page,Row=Step.row;
  Queue(Probe,TEXT("page-link"),[Probe,From](){return PanelReady(Probe,From);},[World,Row](){PointerNow(World,FVector2D(SEIOptions::RowPoint(Row,false)),true);});
 }
 Queue(Probe,TEXT("target-page-painted"),[Probe,Group](){return PanelReady(Probe,Group);},[Probe,Group](){Probe->Json->SetBoolField(Group==ei::options::PathGroup?TEXT("path_link_reached"):Group==ei::options::InterfaceGroup?TEXT("unrelated_link_reached"):Group==0?TEXT("graphics_tab_reached"):TEXT("screen_tab_reached"),true);});
 Pointer(Probe,World,FVector2D::ZeroVector,false,true);
}
void ScreenLink(const TSharedPtr<FProbe>& Probe,UWorld* World) {
 Pointer(Probe,World,FVector2D(SEIOptions::RowPoint(ei::options::PathLinkRow,false)),true);Probe->RequestedGroup=ei::options::ScreenGroup;
 Queue(Probe,TEXT("screen-link-painted"),[Probe](){return PanelReady(Probe,ei::options::ScreenGroup);},[Probe](){Probe->Json->SetBoolField(TEXT("screen_link_reached"),true);});
 Pointer(Probe,World,FVector2D::ZeroVector,false,true);
}
bool RestoreStorage(const TSharedPtr<FProbe>& Probe) {
 if(!Probe->SaveBackedUp)return true;
 auto& Files=IFileManager::Get();
 if(Files.DirectoryExists(*Probe->BlockedOptions) && !Files.DeleteDirectory(*Probe->BlockedOptions,false,false))return false;
 if(!Files.Move(*Probe->BlockedOptions,*Probe->BackupOptions,false,false,false,true))return false;
 Probe->SaveBackedUp=false;return true;
}
bool BlockSave(const TSharedPtr<FProbe>& Probe) {
 const FString Options=FPaths::ConvertRelativePathToFull(EIOptions::Path());
 const FString Owned=FPaths::ConvertRelativePathToFull(FPaths::GetPath(Probe->Output)/TEXT("owned-profile"));
 if(!FPaths::IsUnderDirectory(Options,Owned))return false;
 Probe->BlockedOptions=Options;Probe->BackupOptions=Owned/TEXT("pt-save-backup.cfg");auto& Files=IFileManager::Get();
 if(Files.FileExists(*Probe->BackupOptions) || !Files.FileExists(*Options))return false;
 if(!Files.Move(*Probe->BackupOptions,*Options,false,false,false,true))return false;
 Probe->SaveBackedUp=true;return Files.MakeDirectory(*Options,false);
}
}


void EIPTPresetSmoke::Start(UEIDaylightSubsystem* Day)
{
 static FString Output;static const bool Enabled=FParse::Value(FCommandLine::Get(),TEXT("EIPTPresetProbe="),Output);static bool Started=false;
 if(!Enabled || Started || !Day || !Day->IsRunning())return;
 UWorld* World=Day->GetWorld();auto* PC=World?Cast<AEIPlayerController>(World->GetFirstPlayerController()):nullptr;auto* Mode=World?World->GetAuthGameMode<AEIPlayGameMode>():nullptr;
 if(!PC || !Mode || !PC->DirectLeader() || !EIPresetProbe::CurrentInput(World))return;
 Started=true;const auto Probe=MakeShared<EIPresetProbe::FProbe>();Probe->Day=Day;Probe->Output=Output;
 Probe->Reload=FParse::Param(FCommandLine::Get(),TEXT("EIPTPresetReload"));Probe->WorldShots=FParse::Param(FCommandLine::Get(),TEXT("EIPTPresetWorldShots"));FParse::Value(FCommandLine::Get(),TEXT("EIPTPresetCase="),Probe->Case);
 Probe->Json->SetStringField(TEXT("lifecycle_world"),World->GetName());Probe->Json->SetBoolField(TEXT("lifecycle_current_world"),true);Probe->Json->SetBoolField(TEXT("lifecycle_player_ready"),true);Probe->Json->SetBoolField(TEXT("capture_world"),Probe->WorldShots);
 UE_LOG(LogTemp,Display,TEXT("EIPTPresetProbe claimed current playing world %s"),*World->GetName());
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Probe](float){
  using namespace EIPresetProbe;
  auto* ActiveDay=Probe->Day.Get();UWorld* ActiveWorld=ActiveDay?ActiveDay->GetWorld():nullptr;
  auto* Controller=ActiveWorld?Cast<AEIPlayerController>(ActiveWorld->GetFirstPlayerController()):nullptr;auto* Play=ActiveWorld?ActiveWorld->GetAuthGameMode<AEIPlayGameMode>():nullptr;
  const double Now=FPlatformTime::Seconds();
  const auto Finish=[&](const TCHAR* Error){
   if(Probe->GrassPreview){const bool Restored=Probe->GrassPreview->Rollback();Probe->Json->SetBoolField(TEXT("grass_cleanup_rollback"),Restored);Probe->GrassPreview.Reset();}
   const bool StorageRestored=RestoreStorage(Probe);Probe->Json->SetBoolField(TEXT("storage_restored"),StorageRestored);
   Probe->Json->SetStringField(TEXT("error"),Error);Probe->Json->SetNumberField(TEXT("phase"),Probe->Step);Probe->Json->SetArrayField(TEXT("stages"),Probe->Stages);Probe->Json->SetArrayField(TEXT("input_actions"),Probe->Inputs);
   FString Text;FJsonSerializer::Serialize(Probe->Json,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*Probe->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
   Probe->InputQueue.Reset();Probe->AfterCapture=nullptr;Probe->Panel.Reset();FPlatformMisc::RequestExit(false);
  };
  if(!ActiveWorld || ActiveWorld->bIsTearingDown){Finish(TEXT("claimed PT preset world ended"));return false;}
  if(Now-Probe->Start>150){Probe->Json->SetBoolField(TEXT("deadline_controller_ready"),Controller!=nullptr);Probe->Json->SetBoolField(TEXT("deadline_leader_ready"),Controller && Controller->DirectLeader()!=nullptr);Finish(TEXT("native PT preset deadline"));return false;}
  if(Now<Probe->At || Now-Probe->Start<3)return true;
  if(!Controller || !Play || !Controller->DirectLeader())return true;
  if(!CurrentInput(ActiveWorld)){Finish(TEXT("PT preset probe lost active viewport input"));return false;}
  if(!Probe->InputQueue.IsEmpty()){
   auto& Action=Probe->InputQueue[0];if(Action.WaitingSince==0)Action.WaitingSince=Now;
   if(GFrameCounter<=Probe->LastInputFrame || !Action.Ready()){
    if(Now-Action.WaitingSince>8){Probe->Inputs.Add(MakeShared<FJsonValueObject>(InputState(Probe,Action.Name)));Finish(TEXT("PT control did not reach actual paint/focus readiness"));return false;}
    return true;
   }
   Probe->Inputs.Add(MakeShared<FJsonValueObject>(InputState(Probe,Action.Name)));
   auto Send=MoveTemp(Action.Send);Probe->InputQueue.RemoveAt(0);Send();Probe->LastInputFrame=GFrameCounter;Probe->At=Now;return true;
  }
  if(GFrameCounter<=Probe->LastInputFrame)return true;
  if(Probe->AfterCapture){auto Action=MoveTemp(Probe->AfterCapture);Action();Probe->At=Now;return true;}
  const auto Shot=[&](const TCHAR* Name,bool WorldImage=false){
   if(WorldImage && !Probe->WorldShots)return;
   Probe->Json->SetBoolField(TEXT("screenshot_show_ui"),true);
   FScreenshotRequest::RequestScreenshot(FPaths::GetPath(Probe->Output)/FPaths::GetBaseFilename(Probe->Output)+TEXT("-")+Name+TEXT(".png"),true,false);
  };
  const auto Record=[&](const TCHAR* Name){
   auto Data=MakeShared<FJsonObject>();Data->SetStringField(TEXT("phase"),Name);EIPTPresets::Fields(ActiveWorld,*Data);EIRenderLighting::Fields(*Data);EIGraphicsSettings::Fields(ActiveWorld,*Data);
   if(Probe->Case==TEXT("grass-lifecycle"))EIPTGrassMaterialDiagnostics::Append(ActiveWorld,*Data);
   if(Probe->Panel.IsValid())Probe->Panel->PathPaintFields(*Data);
   int32 Width=0,Height=0;Controller->GetViewportSize(Width,Height);Data->SetNumberField(TEXT("width"),Width);Data->SetNumberField(TEXT("height"),Height);
   FString Saved;const bool Readable=FFileHelper::LoadFileToString(Saved,*EIOptions::Path());const auto Values=ei::options::parse(TCHAR_TO_UTF8(*Saved),{});
   Data->SetBoolField(TEXT("file_readable"),Readable);Data->SetStringField(TEXT("file_text"),Saved);Data->SetBoolField(TEXT("file_has_pt_mode"),Values.count("pt_mode")!=0);
   for(const auto* Option:{"pt_mode","lighting_mode","rtx_upscaling","pt_ray_reconstruction","cursor_size"})if(const auto It=Values.find(Option);It!=Values.end())Data->SetNumberField(*(TEXT("file_")+FString(UTF8_TO_TCHAR(Option))),It->second);
   TArray<TSharedPtr<FJsonValue>> Protected;
   for(const TCHAR* CVarName:{TEXT("r.ScreenPercentage"),TEXT("r.TemporalAA.Upscaler"),TEXT("r.TemporalAA.Upsampling"),TEXT("r.NGX.DLSS.Enable"),TEXT("r.NGX.DLSS.DenoiserMode"),TEXT("r.Shadow.Denoiser"),TEXT("r.Lumen.Reflections.ScreenSpaceReconstruction"),TEXT("r.Lumen.Reflections.Temporal"),TEXT("r.Lumen.Reflections.BilateralFilter"),TEXT("r.Lumen.Reflections.ExportHitT"),TEXT("r.SampledLighting.Denoiser")}){
    const FString CVarString=CVarName;
    if(CVarString.StartsWith(TEXT("r.NGX.")) && !EIDlss::Supported())continue;
    if(CVarString.StartsWith(TEXT("r.SampledLighting.")) && !EIRenderLighting::Supported())continue;
    const auto* Variable=IConsoleManager::Get().FindConsoleVariable(CVarName);
    if(!Variable || Variable->TestFlags(ECVF_Unregistered) || Variable->TestFlags(ECVF_CreatedFromIni))continue;
    auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("name"),CVarName);Row->SetStringField(TEXT("value"),Variable->GetString());Row->SetNumberField(TEXT("flags"),uint32(Variable->GetFlags()));Protected.Add(MakeShared<FJsonValueObject>(Row));
   }
   Data->SetArrayField(TEXT("protected_cvars"),Protected);Data->SetBoolField(TEXT("options_up"),Probe->Panel.IsValid() && Probe->Panel->IsUp());Data->SetBoolField(TEXT("error_box_up"),Play->MenuBox.IsValid() && Play->MenuBox->IsUp());
   Probe->Stages.Add(MakeShared<FJsonValueObject>(Data));
  };
  const auto SelectQuality=[&](){Page(Probe,Play,0);SelectLighting(Probe);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);}; // Custom -> Original light -> Lumen -> Performance -> Balanced -> Quality
  if(Probe->Reload){
   if(Probe->Step==0){Record(TEXT("reload"));Shot(TEXT("reload"),true);++Probe->Step;Probe->At=Now+1;return true;}
   Finish(TEXT(""));return false;
  }
  if(Probe->Case==TEXT("cli") || Probe->Case==TEXT("priority") || Probe->Case==TEXT("unsupported") || Probe->Case==TEXT("unknown")){
   switch(Probe->Step){
   case 0:Record(TEXT("special-baseline"));Page(Probe,Play,0);break;
   case 1:Record(TEXT("special-choice"));Shot(TEXT("special-choice"));Probe->AfterCapture=[Probe](){SelectLighting(Probe);Key(Probe,EKeys::Right);};break;
   case 2:Record(TEXT("special-pending"));Shot(TEXT("special-pending"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 3:Record(TEXT("special-accepted"));break;
   default:Finish(TEXT(""));return false;
   }
  }else if(Probe->Case==TEXT("savefailure")){
   switch(Probe->Step){
   case 0:Record(TEXT("failure-baseline"));SelectQuality();Footer(Probe,ActiveWorld,true);break;
   case 1:Record(TEXT("failure-quality"));FFileHelper::LoadFileToArray(Probe->BeforeFile,*EIOptions::Path());Page(Probe,Play,0);SelectLighting(Probe);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);break; // Quality -> Original light -> Lumen -> Performance
   case 2:{Record(TEXT("failure-pending"));const bool Setup=BlockSave(Probe);Probe->Json->SetBoolField(TEXT("save_block_setup"),Setup);if(!Setup){Finish(TEXT("owned profile save-failure setup refused"));return false;}Footer(Probe,ActiveWorld,true);break;}
   case 3:Record(TEXT("failure-rejected"));Shot(TEXT("failure-rejected"));Probe->AfterCapture=[Probe](){const bool Restored=RestoreStorage(Probe);Probe->Json->SetBoolField(TEXT("save_block_restored"),Restored);Key(Probe,EKeys::Escape);};break;
   case 4:Record(TEXT("failure-dismissed"));Pointer(Probe,ActiveWorld,FVector2D::ZeroVector,false,true);SelectLighting(Probe);Key(Probe,EKeys::Right);break; // clear the footer tooltip without clicking/focusing; ordinary keys must reach options
   case 5:{TArray<uint8> Bytes;FFileHelper::LoadFileToArray(Bytes,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("save_failure_bytes"),Bytes==Probe->BeforeFile);Record(TEXT("failure-key-recovered"));Shot(TEXT("failure-key-recovered"));Probe->AfterCapture=[Probe](){Key(Probe,EKeys::Enter);};break;}
   case 6:Record(TEXT("failure-enter-recovered"));Shot(TEXT("failure-enter-recovered"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 7:{TArray<uint8> Bytes;FFileHelper::LoadFileToArray(Bytes,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("save_retry_bytes"),Bytes==Probe->BeforeFile);Record(TEXT("failure-retry-accepted"));break;}
   default:Finish(TEXT(""));return false;
   }
  }else if(Probe->Case==TEXT("grass-lifecycle")){
   // Observe the existing production transaction across real ticker boundaries.
   // This is not an options UI preview: pending UI choices remain unapplied.
   switch(Probe->Step){
   case 0:{
    FString Override;
    if(!EIPTPresets::OwnsSaved() || EIOptions::Get("pt_mode")!=3 || EIPTPresets::CapabilityBlock(ActiveWorld) || EIRenderLighting::EffectiveMode()!=3 || FParse::Value(FCommandLine::Get(),TEXT("EIGrassGroundNormal="),Override)){
     Finish(TEXT("grass lifecycle requires supported saved Performance without grass override"));return false;
    }
    if(!FFileHelper::LoadFileToArray(Probe->BeforeFile,*EIOptions::Path())){Finish(TEXT("grass lifecycle saved profile unavailable"));return false;}
    Probe->Json->SetStringField(TEXT("grass_lifecycle_scope"),TEXT("production saved preset and temporary FChange Off/rollback; no UI preview claim"));
    Record(TEXT("grass-saved-pt"));Shot(TEXT("grass-saved-pt"));
    Probe->AfterCapture=[Probe,ActiveWorld](){Probe->GrassPreview=MakeUnique<EIPTPresets::FChange>();FString Error;const bool Applied=Probe->GrassPreview->Apply(0,ActiveWorld,Error);Probe->Json->SetBoolField(TEXT("grass_preview_applied"),Applied);Probe->Json->SetStringField(TEXT("grass_preview_error"),Error);};
    break;
   }
   case 1:
    if(!Probe->Json->GetBoolField(TEXT("grass_preview_applied")) || EIRenderLighting::EffectiveMode()!=0){Finish(TEXT("grass lifecycle production Off apply failed"));return false;}
    Record(TEXT("grass-preview-off"));Shot(TEXT("grass-preview-off"));
    Probe->AfterCapture=[Probe](){const bool Restored=Probe->GrassPreview && Probe->GrassPreview->Rollback();Probe->Json->SetBoolField(TEXT("grass_rollback"),Restored);if(Restored)Probe->GrassPreview.Reset();};
    break;
   case 2:{
    if(!Probe->Json->GetBoolField(TEXT("grass_rollback")) || EIRenderLighting::EffectiveMode()!=3){Finish(TEXT("grass lifecycle production rollback failed"));return false;}
    TArray<uint8> Bytes;const bool Readable=FFileHelper::LoadFileToArray(Bytes,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("grass_saved_bytes_unchanged"),Readable && Bytes==Probe->BeforeFile);
    Record(TEXT("grass-rollback-pt"));Shot(TEXT("grass-rollback-pt"));break;
   }
   default:Finish(TEXT(""));return false;
   }
  }else if(Probe->Case==TEXT("balanced")){
   switch(Probe->Step){
   case 0:Record(TEXT("balanced-baseline"));Page(Probe,Play,0);break;
   case 1:Record(TEXT("balanced-legacy"));Shot(TEXT("balanced-legacy"));Probe->AfterCapture=[Probe](){SelectLighting(Probe);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);};break; // Custom -> Original light -> Lumen -> Performance -> Balanced legacy Custom ->Performance3 ->Balanced1
   case 2:Record(TEXT("balanced-pending"));Shot(TEXT("balanced-pending"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 3:Record(TEXT("balanced-accepted"));Shot(TEXT("balanced-accepted"),true);break;
   default:Finish(TEXT(""));return false;
   }
  }else{
   switch(Probe->Step){
   case 0:FFileHelper::LoadFileToArray(Probe->BeforeFile,*EIOptions::Path());Record(TEXT("baseline"));Page(Probe,Play,ei::options::InterfaceGroup);Select(Probe,"cursor_size");Key(Probe,EKeys::Right);Footer(Probe,ActiveWorld,true);break;
   case 1:FFileHelper::LoadFileToArray(Probe->BeforeUnrelated,*EIOptions::Path());Record(TEXT("unrelated-accepted"));Page(Probe,Play,0);break;
   case 2:Record(TEXT("legacy-page"));Shot(TEXT("legacy-page"));Probe->AfterCapture=[Probe](){SelectLighting(Probe);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);};break; // Custom -> Original light -> Lumen -> Performance
   case 3:Record(TEXT("pending-performance"));Shot(TEXT("pending-performance"));Probe->AfterCapture=[Probe,ActiveWorld](){Pointer(Probe,ActiveWorld,FVector2D(SEIOptions::RowPoint(ei::options::LightingRow,false)));};break;
   case 4:Record(TEXT("preset-help"));Shot(TEXT("preset-help"));Probe->AfterCapture=[Probe,ActiveWorld](){Key(Probe,EKeys::Right);Pointer(Probe,ActiveWorld,FVector2D::ZeroVector,false,true);};break;
   case 5:Record(TEXT("pending-balanced"));Shot(TEXT("pending-balanced"));Probe->AfterCapture=[Probe](){Key(Probe,EKeys::Right);};break;
   case 6:Record(TEXT("pending-quality"));Shot(TEXT("pending-quality"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,false);};break;
   case 7:Probe->Json->SetBoolField(TEXT("cancel_prompt"),Play->MenuBox.IsValid() && Play->MenuBox->IsUp());Key(Probe,EKeys::Escape);break;
   case 8:{Probe->Json->SetBoolField(TEXT("esc_keeps"),!Play->MenuBox->IsUp()&&Probe->Panel->IsUp()&&Probe->Panel->Changed());Probe->Panel->Cancel();Play->MenuBox->Answer(false);TArray<uint8> CurrentFile;FFileHelper::LoadFileToArray(CurrentFile,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("cancel_bytes"),CurrentFile==Probe->BeforeUnrelated);Probe->Json->SetBoolField(TEXT("cancel_closed"),!Probe->Panel->IsUp());Record(TEXT("cancelled"));SelectQuality();Footer(Probe,ActiveWorld,true);break;}
   case 9:Record(TEXT("quality-accepted"));Shot(TEXT("quality-accepted"),true);Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::PathGroup);ScreenLink(Probe,ActiveWorld);Page(Probe,Play,ei::options::PathGroup);};break; // to Display through the link, then back: the selector stands on the path tracing page
   case 10:Record(TEXT("managed-screen"));Shot(TEXT("managed-screen"));Probe->AfterCapture=[Probe](){Select(Probe,"rt_shadows");Key(Probe,EKeys::Right);Select(Probe,"lighting_mode");Key(Probe,EKeys::Right);};break;
   case 11:Record(TEXT("legacy-blocked"));Footer(Probe,ActiveWorld,false);break;
   case 12:Page(Probe,Play,0);SelectLighting(Probe);Key(Probe,EKeys::Right);break; // Quality -> Original light (the preset lets go)
   case 13:Record(TEXT("pending-off"));Shot(TEXT("pending-off"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 14:Record(TEXT("off-accepted"));Shot(TEXT("off-accepted"),true);Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,0);SelectLighting(Probe);Key(Probe,EKeys::Right);Key(Probe,EKeys::Right);Footer(Probe,ActiveWorld,true);};break; // Original light -> Lumen -> Performance
   case 15:Record(TEXT("performance-accepted"));Shot(TEXT("performance-accepted"),true);break;
   default:Finish(TEXT(""));return false;
   }
  }
  ++Probe->Step;Probe->At=Now+1;return true;
 }));
}
