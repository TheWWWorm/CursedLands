#include "EIGraphicsOptionsSmoke.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_talk.h"
#include "EIGraphicsSettings.h"
#include "EIGrass.h"
#include "HAL/FileManager.h"
#include "UObject/GarbageCollection.h"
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

namespace EIGraphicsProbe {
struct FInputAction {
 FString Name;
 TFunction<bool()> Ready;
 TFunction<void()> Send;
 double WaitingSince=0;
};
struct FProbe {
 TWeakObjectPtr<UEIDaylightSubsystem> Day;
 TSharedPtr<SEIOptions> Panel;
 FString Output,Case;
 double Start=FPlatformTime::Seconds(),At=0;
 int32 Step=0,RequestedGroup=-1;
 uint64 LastInputFrame=0;
 bool Reload=false,RayCase=false,Vegetation=false;
 TSharedPtr<FJsonObject> LastRecord,PendingShot;
 FString PendingShotFile;FDelegateHandle ShotHandle;double ShotAt=0;
 void CancelShot(){if(ShotHandle.IsValid())FScreenshotRequest::OnScreenshotRequestProcessed().Remove(ShotHandle);ShotHandle.Reset();PendingShot.Reset();PendingShotFile.Reset();}
 ~FProbe(){CancelShot();}
 TArray<uint8> BeforeFile,BeforeRayFile;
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
 if(Probe->Panel.IsValid())Probe->Panel->GraphicsPaintFields(*Out);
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
 if(Group==ei::options::LightingGroup || Group==ei::options::EffectsGroup || Group==ei::options::TerrainGroup) {
  auto Fields=MakeShared<FJsonObject>();Probe->Panel->GraphicsPaintFields(*Fields);
  if(!Fields->GetBoolField(TEXT("graphics_paint_current")))return false;
  const auto& Rows=Probe->Panel->GraphicsPaintRows;
  const auto Has=[&Rows](const TCHAR* Name){return Rows.ContainsByPredicate([Name](const auto& Row){return Row.Name==Name;});};
  if(Group==ei::options::TerrainGroup)return Has(TEXT("gfx_grass")) && Has(TEXT("gfx_biome_cover")) && Has(TEXT("gfx_vegetation_interaction"));
  if(Group==ei::options::EffectsGroup)return Has(TEXT("gfx_clouds"));
  return Has(TEXT("gfx_ssao")) && Has(TEXT("gfx_contact_shadows"));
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
// A row's help point by name: the pages gained rows, so a fixed screen index no longer lands on the row under test.
FVector2D HelpPoint(const char* Name){const auto* Option=ei::options::find(Name);return FVector2D(SEIOptions::RowPoint(Option?Option->row:0,false));}
void Select(const TSharedPtr<FProbe>& Probe,const char* Name) {
 const auto* Option=ei::options::find(Name);if(!Option)return;
 const int32 Group=Option->group,Row=Option->row;
 Queue(Probe,TEXT("select-control"),[Probe,Group,Row](){return PanelReady(Probe,Group) && Probe->Panel->Rows.Contains(Row);},[Probe,Row](){if(Probe->Vegetation){if(auto* Day=Probe->Day.Get())PointerNow(Day->GetWorld(),FVector2D(SEIOptions::RowPoint(Row,false)),true);}else Probe->Panel->Sel=Row;});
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
 Queue(Probe,TEXT("graphics-page-painted"),[Probe,Group](){return PanelReady(Probe,Group);},[Probe,Group](){Probe->Json->SetBoolField(Group==ei::options::TerrainGroup?TEXT("terrain_link_reached"):Group==ei::options::LightingGroup?TEXT("lighting_link_reached"):TEXT("effects_link_reached"),true);});
 Pointer(Probe,World,FVector2D::ZeroVector,false,true);
}
void EditLowOff(const TSharedPtr<FProbe>& Probe,AEIPlayGameMode* Mode) {
 Page(Probe,Mode,ei::options::EffectsGroup);Select(Probe,"gfx_clouds");Key(Probe,EKeys::Right);Key(Probe,EKeys::Right); // past Moving layer
 Page(Probe,Mode,ei::options::LightingGroup);Select(Probe,"gfx_ssao");Key(Probe,EKeys::Right);Select(Probe,"gfx_contact_shadows");Key(Probe,EKeys::Right);
}

}

void EIGraphicsOptionsSmoke::Start(UEIDaylightSubsystem* Day)
{
 static FString Output;static const bool Vegetation=FParse::Value(FCommandLine::Get(),TEXT("EIVegetationProbe="),Output);static const bool Enabled=Vegetation || FParse::Value(FCommandLine::Get(),TEXT("EIGraphicsProbe="),Output);static bool Started=false;
 if(!Enabled || Started || !Day || !Day->IsRunning())return;
 UWorld* World=Day->GetWorld();auto* PC=World?Cast<AEIPlayerController>(World->GetFirstPlayerController()):nullptr;auto* Mode=World?World->GetAuthGameMode<AEIPlayGameMode>():nullptr;
 if(!PC || !Mode || !PC->DirectLeader() || !EIGraphicsProbe::CurrentInput(World))return;
 Started=true;const auto Probe=MakeShared<EIGraphicsProbe::FProbe>();Probe->Day=Day;Probe->Output=Output;Probe->Vegetation=Vegetation;Probe->Json->SetBoolField(TEXT("vegetation_probe"),Vegetation);Probe->Reload=FParse::Param(FCommandLine::Get(),Vegetation?TEXT("EIVegetationReload"):TEXT("EIGraphicsReload"));FParse::Value(FCommandLine::Get(),Vegetation?TEXT("EIVegetationCase="):TEXT("EIGraphicsCase="),Probe->Case);
 Probe->Json->SetStringField(TEXT("lifecycle_world"),World->GetName());Probe->Json->SetBoolField(TEXT("lifecycle_current_world"),true);Probe->Json->SetBoolField(TEXT("lifecycle_player_ready"),true);
 UE_LOG(LogTemp,Display,TEXT("EIGraphicsProbe claimed current playing world %s"),*World->GetName());
 FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Probe](float){
  auto* ActiveDay=Probe->Day.Get();UWorld* ActiveWorld=ActiveDay?ActiveDay->GetWorld():nullptr;
  auto* Controller=ActiveWorld?Cast<AEIPlayerController>(ActiveWorld->GetFirstPlayerController()):nullptr;auto* Play=ActiveWorld?ActiveWorld->GetAuthGameMode<AEIPlayGameMode>():nullptr;
  const double Now=FPlatformTime::Seconds();
  const auto Finish=[&](const TCHAR* Error){
   Probe->CancelShot();Probe->Json->SetStringField(TEXT("error"),Error);Probe->Json->SetNumberField(TEXT("phase"),Probe->Step);Probe->Json->SetArrayField(TEXT("stages"),Probe->Stages);Probe->Json->SetArrayField(TEXT("input_actions"),Probe->Inputs);
   FString Text;FJsonSerializer::Serialize(Probe->Json,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*Probe->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);Probe->Panel.Reset();FPlatformMisc::RequestExit(false);
  };
  if(!ActiveWorld || ActiveWorld->bIsTearingDown){Finish(TEXT("claimed graphics probe world ended"));return false;}
  if(Now-Probe->Start>110){Probe->Json->SetBoolField(TEXT("deadline_controller_ready"),Controller!=nullptr);Probe->Json->SetBoolField(TEXT("deadline_leader_ready"),Controller && Controller->DirectLeader()!=nullptr);Finish(TEXT("native graphics probe deadline"));return false;}
  if(Now<Probe->At || Now-Probe->Start<3)return true;
  if(!Controller || !Play || !Controller->DirectLeader())return true;
  if(!EIGraphicsProbe::CurrentInput(ActiveWorld)){Finish(TEXT("graphics probe lost active viewport input"));return false;}
  if(Probe->PendingShot.IsValid()){
   if(Now-Probe->ShotAt>8){Finish(TEXT("vegetation screenshot callback deadline"));return false;}return true;
  }
  if(!Probe->InputQueue.IsEmpty()){
   auto& Action=Probe->InputQueue[0];if(Action.WaitingSince==0)Action.WaitingSince=Now;
   if(GFrameCounter<=Probe->LastInputFrame || !Action.Ready()){
    if(Now-Action.WaitingSince>8){Probe->Inputs.Add(MakeShared<FJsonValueObject>(EIGraphicsProbe::InputState(Probe,Action.Name)));Finish(TEXT("graphics control did not reach actual paint/focus readiness"));return false;}
    return true;
   }
   Probe->Inputs.Add(MakeShared<FJsonValueObject>(EIGraphicsProbe::InputState(Probe,Action.Name)));
   auto Send=MoveTemp(Action.Send);Probe->InputQueue.RemoveAt(0);Send();Probe->LastInputFrame=GFrameCounter;
   Probe->At=Now;return true;
  }
  if(Probe->AfterCapture){auto Action=MoveTemp(Probe->AfterCapture);Action();Probe->At=Now;return true;}
  const auto Shot=[&](const TCHAR* Name){
   Probe->Json->SetBoolField(TEXT("screenshot_show_ui"),true);
   const FString File=FPaths::GetPath(Probe->Output)/FPaths::GetBaseFilename(Probe->Output)+TEXT("-")+Name+TEXT(".png");
   if(!Probe->Vegetation){FScreenshotRequest::RequestScreenshot(File,true,false,true);return;}
   if(!Probe->LastRecord.IsValid() || Probe->PendingShot.IsValid() || FScreenshotRequest::IsScreenshotRequested() || IFileManager::Get().FileExists(*File)){
    Probe->Json->SetBoolField(TEXT("vegetation_capture_failed"),true);return;
   }
   Probe->PendingShot=Probe->LastRecord;Probe->PendingShotFile=File;Probe->ShotAt=Now;
   Probe->PendingShot->SetBoolField(TEXT("vegetation_paint_capture"),false);Probe->PendingShot->SetStringField(TEXT("screenshot_path"),File);Probe->PendingShot->SetNumberField(TEXT("record_frame"),double(GFrameCounter));
   TWeakPtr<EIGraphicsProbe::FProbe> Weak=Probe;TWeakObjectPtr<UWorld> WorldPin=ActiveWorld;const FString NamePin=Name;
   Probe->ShotHandle=FScreenshotRequest::OnScreenshotRequestProcessed().AddLambda([Weak,WorldPin,File,NamePin](){if(auto Pinned=Weak.Pin()){
    auto Data=Pinned->PendingShot;const bool Identity=Data.IsValid() && WorldPin.IsValid() && !WorldPin->bIsTearingDown && Pinned->Day.IsValid() && Pinned->Day->GetWorld()==WorldPin.Get() && Pinned->PendingShotFile==File && Data->GetStringField(TEXT("phase"))==NamePin && IFileManager::Get().FileExists(*File);
    Pinned->CancelShot();if(!Data)return;if(!Identity){Data->SetStringField(TEXT("capture_error"),TEXT("vegetation stage/file/world identity mismatch"));return;}
    if(Pinned->Panel.IsValid())Pinned->Panel->GraphicsPaintFields(*Data);
    Data->SetBoolField(TEXT("vegetation_paint_capture"),true);Data->SetNumberField(TEXT("screenshot_processed_frame"),double(GFrameCounter));
   }});
   FScreenshotRequest::RequestScreenshot(File,true,false);
  };
  const auto Record=[&](const TCHAR* Name){
   auto Data=MakeShared<FJsonObject>();Data->SetStringField(TEXT("phase"),Name);EIGraphicsSettings::Fields(ActiveWorld,*Data);if(Probe->Panel.IsValid())Probe->Panel->GraphicsPaintFields(*Data);
   int32 Width=0,Height=0;Controller->GetViewportSize(Width,Height);Data->SetNumberField(TEXT("width"),Width);Data->SetNumberField(TEXT("height"),Height);
   FString Saved;FFileHelper::LoadFileToString(Saved,*EIOptions::Path());const auto Values=ei::options::parse(TCHAR_TO_UTF8(*Saved));
   for(const auto& Pair:Values)if(Pair.first=="gfx_clouds" || Pair.first=="gfx_ssao" || Pair.first=="gfx_contact_shadows" || (Probe->Vegetation && (Pair.first=="gfx_grass" || Pair.first=="gfx_biome_cover" || Pair.first=="gfx_vegetation_interaction")))Data->SetNumberField(*(TEXT("file_")+FString(UTF8_TO_TCHAR(Pair.first.c_str()))),Pair.second);
   if(Probe->Vegetation)Data->SetStringField(TEXT("vegetation_file_text"),Saved);
   Probe->LastRecord=Data;Probe->Stages.Add(MakeShared<FJsonValueObject>(Data));
  };
  const auto PendingIs=[&](int32 Clouds,int32 AO,int32 Contact){return Probe->Panel.IsValid() && Probe->Panel->Values.at("gfx_clouds")==Clouds && Probe->Panel->Values.at("gfx_ssao")==AO && Probe->Panel->Values.at("gfx_contact_shadows")==Contact;};
  using namespace EIGraphicsProbe;
  if(Probe->Vegetation){
   const auto Ready=[&](){
    auto Fields=MakeShared<FJsonObject>();EIGraphicsSettings::Fields(ActiveWorld,*Fields);
    const auto& Actors=Fields->GetArrayField(TEXT("vegetation_actors"));if(Actors.Num()!=1)return false;
    const auto A=Actors[0]->AsObject();const bool Grass=A->GetBoolField(TEXT("grass")),Cover=A->GetBoolField(TEXT("cover")),Interaction=A->GetBoolField(TEXT("interaction"));
    return (!Grass || A->GetNumberField(TEXT("tufts"))>0) && (!Cover || A->GetNumberField(TEXT("cover_records"))>0)
     && (!Interaction || (A->GetNumberField(TEXT("pressure_texture_id"))>0 && A->GetNumberField(TEXT("pressure_updates"))>0));
   };
   const auto Edit=[&](const std::initializer_list<const char*>& Names){Page(Probe,Play,ei::options::TerrainGroup);for(auto Name:Names){Select(Probe,Name);Key(Probe,EKeys::Right);}};
   if(Probe->Reload){if(Probe->Step==0){if(!Ready())return true;Record(TEXT("reload"));Shot(TEXT("reload"));++Probe->Step;return true;}Finish(TEXT(""));return false;}
   if(Probe->Case==TEXT("flags")){
    switch(Probe->Step){
    case 0:if(!Ready())return true;Record(TEXT("flags-baseline"));Page(Probe,Play,ei::options::TerrainGroup);for(const char* Name:{"gfx_grass","gfx_biome_cover","gfx_vegetation_interaction"})if(EIGraphicsSettings::LaunchOwns(UTF8_TO_TCHAR(Name))){Select(Probe,Name);Key(Probe,EKeys::Right);}break;
    case 1:Record(TEXT("flags-pending"));Shot(TEXT("flags-pending"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
    case 2:Record(TEXT("flags-accepted"));Shot(TEXT("flags-accepted"));break;
    default:Finish(TEXT(""));return false;}
   }else switch(Probe->Step){
    case 0:if(!Ready())return true;
     FFileHelper::LoadFileToArray(Probe->BeforeFile,*EIOptions::Path());Record(TEXT("baseline"));Edit({"gfx_grass","gfx_biome_cover","gfx_vegetation_interaction"});break;
    case 1:Record(TEXT("pending"));Shot(TEXT("pending"));Probe->AfterCapture=[Probe,ActiveWorld](){Pointer(Probe,ActiveWorld,HelpPoint("gfx_grass"));};break;
    case 2:Record(TEXT("grass-help"));Shot(TEXT("grass-help"));Probe->AfterCapture=[Probe,ActiveWorld](){Pointer(Probe,ActiveWorld,HelpPoint("gfx_biome_cover"));};break;
    case 3:Record(TEXT("cover-help"));Shot(TEXT("cover-help"));Probe->AfterCapture=[Probe,ActiveWorld](){Pointer(Probe,ActiveWorld,HelpPoint("gfx_vegetation_interaction"));};break;
    case 4:Record(TEXT("interaction-help"));Shot(TEXT("interaction-help"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,false);};break;
    case 5:Probe->Json->SetBoolField(TEXT("cancel_prompt"),Play->MenuBox.IsValid() && Play->MenuBox->IsUp());Key(Probe,EKeys::Escape);break;
    case 6:{Probe->Json->SetBoolField(TEXT("esc_keeps"),!Play->MenuBox->IsUp()&&Probe->Panel->IsUp()&&Probe->Panel->Changed());Probe->Panel->Cancel();Play->MenuBox->Answer(false);TArray<uint8> Saved;FFileHelper::LoadFileToArray(Saved,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("cancel_bytes"),Saved==Probe->BeforeFile);Probe->Json->SetBoolField(TEXT("cancel_closed"),!Probe->Panel->IsUp());Record(TEXT("cancelled"));Edit({"gfx_grass","gfx_biome_cover","gfx_vegetation_interaction"});Footer(Probe,ActiveWorld,true);break;}
    case 7:if(!Ready())return true;Record(TEXT("cover-only"));Shot(TEXT("cover-only"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::TerrainGroup);Select(Probe,"gfx_grass");Key(Probe,EKeys::Right);Footer(Probe,ActiveWorld,true);};break;
    case 8:if(!Ready())return true;Record(TEXT("both-on"));Shot(TEXT("both-on"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::TerrainGroup);Select(Probe,"gfx_vegetation_interaction");Key(Probe,EKeys::Right);Footer(Probe,ActiveWorld,true);};break;
    case 9:if(!Ready())return true;Record(TEXT("pressure-off"));Shot(TEXT("pressure-off"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::TerrainGroup);for(const char* Name:{"gfx_grass","gfx_biome_cover"}){Select(Probe,Name);Key(Probe,EKeys::Right);}Footer(Probe,ActiveWorld,true);};break;
    case 10:Record(TEXT("all-off"));Shot(TEXT("all-off"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::TerrainGroup);Footer(Probe,ActiveWorld,true);};break;
    case 11:Record(TEXT("off-repeat"));Edit({"gfx_grass","gfx_biome_cover","gfx_vegetation_interaction"});Footer(Probe,ActiveWorld,true);break;
    case 12:if(!Ready())return true;Record(TEXT("on-again"));Shot(TEXT("on-again"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::TerrainGroup);Footer(Probe,ActiveWorld,true);};break;
    case 13:if(!Ready())return true;Record(TEXT("on-repeat"));CollectGarbage(RF_NoFlags);Probe->Json->SetBoolField(TEXT("actual_gc"),true);break;
    case 14:if(!Ready())return true;Record(TEXT("after-gc"));Shot(TEXT("after-gc"));break;
    default:Finish(TEXT(""));return false;
   }
   ++Probe->Step;Probe->At=Now+1;return true;
  }
  if(Probe->Reload){
   if(Probe->Step==0){Record(TEXT("reload"));Shot(TEXT("reload"));++Probe->Step;Probe->At=Now+1;return true;}
   Finish(TEXT(""));return false;
  }
  if(Probe->Case==TEXT("flags") || Probe->Case==TEXT("renderer")){
   switch(Probe->Step){
   case 0:Record(TEXT("locked-baseline"));Page(Probe,Play,ei::options::EffectsGroup);Select(Probe,"gfx_clouds");Key(Probe,EKeys::Right);break;
   case 1:Record(TEXT("locked-clouds"));Shot(TEXT("locked-clouds"));Probe->AfterCapture=[Probe,Play](){Page(Probe,Play,ei::options::LightingGroup);Select(Probe,"gfx_ssao");Key(Probe,EKeys::Right);Select(Probe,"gfx_contact_shadows");Key(Probe,EKeys::Right);};break;
   case 2:Record(TEXT("locked-lighting"));Shot(TEXT("locked-lighting"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 3:Record(TEXT("locked-accepted"));break;
   default:Finish(TEXT(""));return false;
   }
  }else if(Probe->Case==TEXT("unsupported")){
   switch(Probe->Step){
   case 0:Record(TEXT("unsupported-baseline"));Page(Probe,Play,ei::options::EffectsGroup);break;
   case 1:Record(TEXT("unsupported-choice"));Shot(TEXT("unsupported-choice"));Probe->AfterCapture=[Probe](){Select(Probe,"gfx_clouds");Key(Probe,EKeys::Right);};break;
   case 2:Record(TEXT("supported-pending"));Shot(TEXT("supported-pending"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 3:Record(TEXT("supported-accepted"));break;
   default:Finish(TEXT(""));return false;
   }
  }else{
   switch(Probe->Step){
   case 0:{FFileHelper::LoadFileToArray(Probe->BeforeFile,*EIOptions::Path());if(auto* Marks=AEIGroundMarks::Find(Controller->DirectLeader()))Marks->Hit(Controller->DirectLeader(),1,.2f);Record(TEXT("baseline"));EditLowOff(Probe,Play);break;}
   case 1:Probe->Json->SetBoolField(TEXT("pending_values"),PendingIs(2,0,0));Record(TEXT("pending-lighting"));Shot(TEXT("pending-lighting"));Probe->AfterCapture=[Probe,Play](){Page(Probe,Play,ei::options::EffectsGroup);};break;
   case 2:Record(TEXT("pending-clouds"));Shot(TEXT("pending-clouds"));Probe->AfterCapture=[Probe,ActiveWorld](){Pointer(Probe,ActiveWorld,HelpPoint("gfx_clouds"));};break;
   case 3:Record(TEXT("cloud-help"));Shot(TEXT("cloud-help"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){Page(Probe,Play,ei::options::LightingGroup);Pointer(Probe,ActiveWorld,HelpPoint("gfx_ssao"));};break;
   case 4:Record(TEXT("ao-help"));Shot(TEXT("ao-help"));Probe->AfterCapture=[Probe,ActiveWorld](){Pointer(Probe,ActiveWorld,HelpPoint("gfx_contact_shadows"));};break;
   case 5:Record(TEXT("contact-help"));Shot(TEXT("contact-help"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,false);};break;
   case 6:Probe->Json->SetBoolField(TEXT("cancel_prompt"),Play->MenuBox.IsValid() && Play->MenuBox->IsUp());Key(Probe,EKeys::Escape);break;
   case 7:{Probe->Json->SetBoolField(TEXT("esc_keeps"),!Play->MenuBox->IsUp()&&Probe->Panel->IsUp()&&Probe->Panel->Changed());Probe->Panel->Cancel();Play->MenuBox->Answer(false);TArray<uint8> CurrentFile;FFileHelper::LoadFileToArray(CurrentFile,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("cancel_bytes"),CurrentFile==Probe->BeforeFile);Probe->Json->SetBoolField(TEXT("cancel_closed"),!Probe->Panel->IsUp());Record(TEXT("cancelled"));EditLowOff(Probe,Play);break;}
   case 8:Footer(Probe,ActiveWorld,true);break;
   case 9:Record(TEXT("low-off-accepted"));Shot(TEXT("low-off-accepted"));Probe->AfterCapture=[Probe,Play](){Page(Probe,Play,ei::options::EffectsGroup);Select(Probe,"gfx_clouds");Key(Probe,EKeys::Right);Page(Probe,Play,ei::options::LightingGroup);Select(Probe,"gfx_ssao");Key(Probe,EKeys::Right);Select(Probe,"gfx_contact_shadows");Key(Probe,EKeys::Right);};break;
   case 10:Probe->Json->SetBoolField(TEXT("high_pending_values"),PendingIs(3,1,1));Record(TEXT("high-pending-lighting"));Shot(TEXT("high-pending-lighting"));Probe->AfterCapture=[Probe,Play](){Page(Probe,Play,ei::options::EffectsGroup);};break;
   case 11:Record(TEXT("high-pending-clouds"));Shot(TEXT("high-pending-clouds"));Probe->AfterCapture=[Probe,ActiveWorld](){Footer(Probe,ActiveWorld,true);};break;
   case 12:Record(TEXT("high-on-accepted"));Shot(TEXT("high-on-accepted"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){FFileHelper::LoadFileToArray(Probe->BeforeRayFile,*EIOptions::Path());Probe->RayCase=EIRenderLighting::Supported() && !EIRenderLighting::SelectionBlock();Probe->Json->SetBoolField(TEXT("ray_mode_exercised"),Probe->RayCase);if(Probe->RayCase){Play->OpenOptions();Probe->Panel=Play->OptionsPanel;Probe->Panel->ShowGroup(ei::options::find("lighting_mode")->group);Probe->RequestedGroup=ei::options::find("lighting_mode")->group;Select(Probe,"lighting_mode");Key(Probe,EKeys::Right);Pointer(Probe,ActiveWorld,FVector2D::ZeroVector,false,true);}else Probe->Step=16;};break;
   case 13:Record(TEXT("ray-occlusion"));Footer(Probe,ActiveWorld,false);break;
   case 14:Probe->Json->SetBoolField(TEXT("ray_cancel_prompt"),Play->MenuBox.IsValid() && Play->MenuBox->IsUp());Key(Probe,EKeys::Escape);break;
   case 15:{TArray<uint8> CurrentFile;FFileHelper::LoadFileToArray(CurrentFile,*EIOptions::Path());Probe->Json->SetBoolField(TEXT("ray_cancel_bytes"),CurrentFile==Probe->BeforeRayFile);Record(TEXT("ray-restored"));break;}
   case 16:Page(Probe,Play,ei::options::EffectsGroup);Select(Probe,"gfx_clouds");Key(Probe,EKeys::Right);Footer(Probe,ActiveWorld,true);break; // Volume: High wraps to Off
   case 17:Record(TEXT("clouds-off-accepted"));Shot(TEXT("clouds-off-accepted"));Probe->AfterCapture=[Probe,Play,ActiveWorld](){EditLowOff(Probe,Play);Footer(Probe,ActiveWorld,true);};break;
   case 18:Record(TEXT("final-low-off"));Shot(TEXT("final-low-off"));break;
   default:Finish(TEXT(""));return false;
   }
  }
  ++Probe->Step;Probe->At=Now+1;return true;
 }));
}
