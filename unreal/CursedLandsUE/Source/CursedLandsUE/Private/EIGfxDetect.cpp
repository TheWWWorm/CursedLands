#include "EIGfxDetect.h"
#include "EIGameEngine.h"
#include "GenericPlatform/GenericApplication.h"
#include "EIFormats_graphics_options.h"
#include "EIFormats_options.h"
#include "EIAudioSubsystem.h"
#include "EIGraphicsSettings.h"
#include "EIMovieSubsystem.h"
#include "EIOptions.h"
#include "EIShaderWarmup.h"
#include "EIText.h"
#include "Misc/ScopeExit.h"
#include "EIUIFont.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "RHI.h"
#include "RHIGlobals.h"
#include "Styling/CoreStyle.h"
#include "Tickable.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SLeafWidget.h"

int32 EIGfxDetect::HoldVSyncOff()
{
 IConsoleVariable* VSync=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync"));
 if(!VSync)return 0;
 const int32 Saved=VSync->GetInt();VSync->SetWithCurrentPriority(0);return Saved;
}
void EIGfxDetect::RestoreVSync(int32 Saved)
{
 if(IConsoleVariable* VSync=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VSync")))VSync->SetWithCurrentPriority(Saved);
}

// Named, not anonymous: a using directive in an anonymous namespace reaches the rest
// of the unity file, and names like Custom and Flat then clash with its locals.
namespace EIGfxDetectLocal {
using namespace ei::gfx_presets;
FString RecordPath() {return EIOptions::Path()+TEXT(".detect");}
Record LoadRecord() {
 FString Text;
 return FFileHelper::LoadFileToString(Text,*RecordPath())?parseRecord(TCHAR_TO_UTF8(*Text)):Record();
}
bool SaveRecord(const Record& R) {
 return FFileHelper::SaveStringToFile(FString(UTF8_TO_TCHAR(serializeRecord(R).c_str())),*RecordPath(),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
std::string Fingerprint() {
 // The platform's own name (a phone recorded "Windows"); a Windows record keeps its fingerprint.
 return TCHAR_TO_UTF8(*FString::Printf(TEXT("%s|%u|%s|%s"),ANSI_TO_TCHAR(FPlatformProperties::IniPlatformName()),GRHIVendorId,*GRHIAdapterName,GDynamicRHI?GDynamicRHI->GetName():TEXT("none")));
}
// gfx_detect.gd prepare_startup: a handheld starts its test with q_aa 0 (the port's TSR slot is no AA on a phone anyway).
Values DetectBase() {return subset(EIOptions::Defaults());}
const TCHAR* TierName(int32 Tier) {
 static const TCHAR* const Names[]={TEXT("High"),TEXT("Medium-high"),TEXT("Medium"),TEXT("Low"),TEXT("Very low"),TEXT("Original look"),TEXT("Original look, lower resolution"),TEXT("Original look, lowest resolution")};
 return Names[FMath::Clamp(Tier,0,LastTier)];
}
UWorld* GameWorld() {return GEngine && GEngine->GameViewport?GEngine->GameViewport->GetWorld():nullptr;}

class SOverlay;
class FRun;
TUniquePtr<FRun> GRun;
bool GRecovered=false,GRecoveredNotice=false;
FString GLastLog;
int32 GLastTier=-1;

// The progress text over the scene (the Godot Overlay's panel, 800 x 600 layout).
class SOverlay : public SLeafWidget {
public:
 SLATE_BEGIN_ARGS(SOverlay){} SLATE_END_ARGS()
 void Construct(const FArguments&) {SetVisibility(EVisibility::Visible);}
 FString Status,Detail,Hint;
 TFunction<void()> OnEscape;
 virtual FVector2D ComputeDesiredSize(float) const override {return FVector2D(800,600);}
 virtual bool SupportsKeyboardFocus() const override {return true;}
 virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent& E) override {
  if(E.GetKey()==EKeys::Escape || E.GetKey()==EKeys::Gamepad_FaceButton_Right){if(OnEscape)OnEscape();return FReply::Handled();}
  return FReply::Handled();
 }
 virtual FReply OnMouseButtonDown(const FGeometry&,const FPointerEvent&) override {return FReply::Handled();}
 virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override {
  if(Status.IsEmpty())return Layer;
  const FVector2f Size(G.GetLocalSize());
  const float K=FMath::Max(.5f,Size.Y/600.f),W=440.f*K,H=86.f*K,X=(Size.X-W)*.5f,Y=Size.Y-130.f*K;
  const auto Box=[&](float BX,float BY,float BW,float BH,const FLinearColor& C){
   FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(FVector2f(BW,BH),FSlateLayoutTransform(FVector2f(BX,BY))),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,C);
  };
  Box(X,Y,W,H,FLinearColor(0,0,0,.72f));
  const auto Line=[&](const FString& S,float LineY,int32 Px,const FLinearColor& C){
   if(S.IsEmpty())return;
   const FSlateFontInfo Font=EIUIFont::Info(FMath::RoundToInt(Px*K));
   const float TW=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(S,Font).X;
   FSlateDrawElement::MakeText(Out,Layer+1,G.ToPaintGeometry(FVector2f(W,float(Px)*1.4f*K),FSlateLayoutTransform(FVector2f(X+(W-TW)*.5f,Y+LineY*K))),S,Font,ESlateDrawEffect::None,C);
  };
  Line(Status,8.f,17,FLinearColor(FColor(0xe4,0xd7,0xa7)));
  Line(Detail,34.f,15,FLinearColor(FColor(0xe4,0xd7,0xa7)));
  Line(Hint,60.f,13,FLinearColor(FColor(0xa0,0xa0,0xa0)));
  return Layer+1;
 }
};

class FRun final : public FTickableGameObject {
public:
 FRun(UWorld* InWorld,bool bInManual):World(InWorld),bManual(bInManual) {
  PreLoadHandle=FCoreUObjectDelegates::PreLoadMap.AddRaw(this,&FRun::OnPreLoadMap);
  ExitHandle=FCoreDelegates::OnEnginePreExit.AddRaw(this,&FRun::OnEngineExit);
 }
 ~FRun() override {FCoreUObjectDelegates::PreLoadMap.Remove(PreLoadHandle);FCoreDelegates::OnEnginePreExit.Remove(ExitHandle);StopCountingDraws();RemoveOverlay();}
 // AUD-1707dde: a normal quit during the test is a cancellation, not a failed driver trial (gfx_detect.gd _exit_tree).
 // Before, only the overlay went: the pending record stayed, so the next start restored the rows as after a crash,
 // marked the device interrupted and skipped the automatic test. A crash never reaches this.
 void OnEngineExit() {End(false);GLastLog=TEXT("cancelled at exit");}
 // GitHub #199: a map load ends the test while its world still stands, so the overlay leaves the viewport and the
 // earlier settings are drawn again. Before, the test noticed only once the old world was collected, dropped its
 // pointer and left the overlay (Z 2100, keyboard focus, every key and press handled) over the new level.
 void OnPreLoadMap(const FString&) {End(true);}
 void BeginForTest() {Prepare();}
 void FinishForTest(int32 Chosen) {Finish(false,Chosen);}
 void DrawForTest() {OnViewportDrawn(nullptr);}
 void TickForTest() {Tick(0.f);}
 bool AcceptingForTest() const {return State==EState::Accept;}
 FString StatusForTest() const {return Overlay?Overlay->Status:FString();}
 TWeakPtr<SWidget> OverlayForTest() const {return Overlay;}
 TStatId GetStatId() const override {RETURN_QUICK_DECLARE_CYCLE_STAT(FEIGfxDetect,STATGROUP_Tickables);}
 bool IsTickable() const override {return true;}
 bool IsTickableWhenPaused() const override {return true;}
 bool Testing() const {return State!=EState::Done;}
 void Cancel() {if(State==EState::Prepare || State==EState::Warm || State==EState::Settle || State==EState::Measure || State==EState::Accept){bCancelled=true;if(Overlay)Overlay->Status=EIText::T(TEXT("Restoring the settings…"));}else if(State==EState::Message)MessageLeft=0;}
 void Tick(float Dt) override {
  // gfx_detect.gd frame_cost: a phone's VSync cannot be turned off, so its frames all read the refresh; the GPU's own time
  // of the frame shows the headroom (Godot's RenderingServer render time).
#if PLATFORM_ANDROID || PLATFORM_IOS
  const double Gpu=FPlatformTime::ToMilliseconds64(RHIGetGPUFrameCycles());
  const double Wall=Gpu>0.0?Gpu:FApp::GetDeltaTime()*1000.0;
#else
  const double Wall=FApp::GetDeltaTime()*1000.0;
#endif
  if(!World.IsValid()){End(true);return;}
  switch(State){
  case EState::Wait:{
   Clock+=FApp::GetDeltaTime();
   // After the compile screen and the start movies, as the Godot test waits for its screens.
   const UEIMovieSubsystem* Movie=UEIMovieSubsystem::Get(World.Get());
   if(EIShaderWarmup::Active() || (Movie && Movie->IsPlaying()) || Clock<.5)return;
   Prepare();break;}
  case EState::Prepare:Next();break;
  case EState::Warm:
   // -EIGfxDetectEsc: the real key, through the overlay's focus, during the first step.
   if(FParse::Param(FCommandLine::Get(),TEXT("EIGfxDetectEsc")) && Frames==5)FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape,FModifierKeysState(),0,false,0,0));
   if(bCancelled){Finish(true);return;}
   Clock+=FApp::GetDeltaTime();++Frames;
   if(EIShaderWarmup::Active()){Clock=0;Frames=0;return;}
   if(Clock>=WarmSeconds && Frames>=10){State=EState::Settle;Clock=0;Frames=0;Batch.clear();Previous=1e30f;}
   break;
  case EState::Settle:
   if(bCancelled){Finish(true);return;}
   Clock+=FApp::GetDeltaTime();Batch.push_back(float(Wall));
   // Until frames stop getting faster (work compiling at its first draw), at most 3 s.
   if(Batch.size()>=4){
    const float Median=quantile(Batch,.5f);Batch.clear();
    if(Median>=Previous*.85f || Clock>=3.0){State=EState::Measure;Clock=0;Frames=0;}
    Previous=Median;
   }
   break;
  case EState::Measure:
   if(bCancelled){Finish(true);return;}
   Clock+=FApp::GetDeltaTime();Batch.push_back(float(Wall));
   if((Clock>=MeasureSeconds && Batch.size()>=6) || Clock>=3.0){
    const float Cost=quantile(Batch,.75f);Costs[Tier]=Cost;
    UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: tier %d %.2f ms (%d frames)"),Tier,Cost,int32(Batch.size()));
    Batch.clear();Next();
   }
   break;
  case EState::Accept:
   // gfx_detect.gd: the result stays a pending test until the renderer presented two frames of it, after the
   // preparation it caused (AUD-dde1bd5). A run where no viewport draws accepts after 600 ticks.
   if(bCancelled){Finish(true);return;}
   ++AcceptTicks;
   if(AcceptDraws>=2 || AcceptTicks>600)Accept();
   break;
  case EState::Message:
   MessageLeft-=FApp::GetDeltaTime();
   if(MessageLeft<=0){State=EState::Done;RemoveOverlay();}
   break;
  case EState::Done:break;
  }
 }
private:
 enum class EState{Wait,Prepare,Warm,Settle,Measure,Accept,Message,Done};
 // The chosen result while it waits for its first presented draws (Accept), and those draws.
 Record Accepted;
 int32 AcceptDraws=0,AcceptTicks=0;
 FDelegateHandle ViewportDrawn;
 void OnViewportDrawn(FViewport*) {if(State==EState::Accept && !EIShaderWarmup::Active())++AcceptDraws;}
 void StopCountingDraws() {if(ViewportDrawn.IsValid()){UGameViewportClient::OnViewportRendered().Remove(ViewportDrawn);ViewportDrawn.Reset();}}
 TWeakObjectPtr<UWorld> World;
 bool bManual=false,bCancelled=false,bFpsSaved=false;
 EState State=EState::Wait;
 double Clock=0,Started=0,MessageLeft=0;
 int32 Frames=0,Tier=0,StartTier=0,SavedVSync=0;
 float SavedMaxFps=0,Previous=1e30f;
 std::vector<float> Batch;
 std::map<int,float> Costs;
 ChooseConfig Config;
 int32 ChosenFps=0;
 Values BeforeRows;
 Record RecordBefore;
 TSharedPtr<SOverlay> Overlay;
 FDelegateHandle PreLoadHandle,ExitHandle;
 void AddOverlay() {
  UGameViewportClient* V=World->GetGameViewport();
  if(!V || Overlay)return;
  Overlay=SNew(SOverlay);
  Overlay->OnEscape=[this]{Cancel();};
  Overlay->Status=EIText::T(TEXT("Testing graphics for this device…"));
  Overlay->Hint=EIText::T(TEXT("Esc: skip the test"));
  V->AddViewportWidgetContent(Overlay.ToSharedRef(),2100);
  if(FSlateApplication::IsInitialized())FSlateApplication::Get().SetKeyboardFocus(Overlay,EFocusCause::SetDirectly);
 }
 void RemoveOverlay() {
  if(!Overlay)return;
  // The viewport outlives the level: with the world gone, its own (GitHub #199).
  UGameViewportClient* V=World.IsValid()?World->GetGameViewport():(GEngine?GEngine->GameViewport.Get():nullptr);
  if(V)V->RemoveViewportWidgetContent(Overlay.ToSharedRef());
  Overlay.Reset();
 }
 void End(bool bRedraw) {
  // A level change or a quit during the test keeps the earlier settings, as Godot's scene replacement and quit.
  StopCountingDraws();
  if(State!=EState::Done && State!=EState::Wait && State!=EState::Message){
   // A result not yet accepted is in the options file already: the earlier values go back there too.
   if(State==EState::Accept)EIOptions::Commit(BeforeRows);
   RestoreFps();EIOptions::Preview(BeforeRows);SaveRecord(bManual?RecordBefore:CancelledRecord());
   // The renderer too, as the cancel's ApplyValues: Preview alone left the tier under test drawn (GitHub #199).
   // Not at exit: nothing draws again.
   if(bRedraw)if(UWorld* W=World.IsValid()?World.Get():GameWorld())EIGraphicsSettings::ApplySaved(W);
  }
  State=EState::Done;RemoveOverlay();
 }
 Record CancelledRecord() const {Record R;R.empty=false;R.version=RecordVersion;R.fingerprint=Fingerprint();R.tier=-1;R.cancelled=1;return R;}
 void Prepare() {
  RecordBefore=LoadRecord();
  const Values All=EIOptions::Values();
  BeforeRows=subset(All);
  for(const char* K:{"graphics_preset","auto_graphics"})BeforeRows[K]=All.at(K);
  Record Pending;Pending.empty=false;Pending.version=RecordVersion;Pending.fingerprint=Fingerprint();Pending.tier=-1;
  Pending.testing=1;Pending.pid=FPlatformProcess::GetCurrentProcessId();Pending.before=BeforeRows;
  if(!SaveRecord(Pending)){ShowMessage(EIText::T(TEXT("Graphics test skipped; the settings are unchanged.")));return;}
  AddOverlay();
  // Wall-clock frames: VSync and the frame cap off for the measurement.
  SavedVSync=EIGfxDetect::HoldVSyncOff();
  SavedMaxFps=GEngine->GetMaxFPS();GEngine->SetMaxFPS(0.f);bFpsSaved=true;
  for(int T=0;T<=LastTier;++T)Config.tiers.push_back(tierValues(T,DetectBase()));
  Config.target=targetFps(0.f); // 60: the engine reports no refresh below the 60 Hz it assumes
  const bool Rt=!GUsingNullRHI && GRHIGlobals.RayTracing.SupportsShaders;
  FTextureMemoryStats Memory;RHIGetTextureMemoryStats(Memory);
  const int32 VramMb=int32(Memory.DedicatedVideoMemory/(1024*1024));
  StartTier=startTier(GRHIDeviceIsIntegrated,VramMb,Rt);
#if PLATFORM_ANDROID || PLATFORM_IOS
  // gfx_detect.gd's handheld rules: start by the GPU's family, 0.8 of the frame for heat, five steps.
  {
   FDisplayMetrics Display;FDisplayMetrics::RebuildDisplayMetrics(Display);
   const int32 Pixels=Display.PrimaryDisplayWidth*Display.PrimaryDisplayHeight;
   StartTier=handheldStartTier(TCHAR_TO_UTF8(*GRHIAdapterName),Pixels,FPlatformMisc::NumberOfCores());
   Config.headroom=HandheldHeadroom;Config.maxSteps=HandheldMaxSteps;Config.handheld=true;Config.zone=HandheldZoneFactor;
  }
#endif
  UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: %s, %d MiB, rt %d, start tier %d, target %.0f FPS"),*GRHIAdapterName,VramMb,Rt?1:0,StartTier,Config.target);
  Started=FPlatformTime::Seconds();
  State=EState::Prepare;
 }
 void Next() {
  if(bCancelled){Finish(true);return;}
  if(FPlatformTime::Seconds()-Started>DeadlineSeconds && !Costs.empty())Config.maxSteps=int(Costs.size());
  const ChooseResult R=choose(StartTier,Costs,Config);
  if(!R.needMeasure){ChosenFps=R.fps;Finish(false,R.tier);return;}
  Tier=R.measure;
  if(Overlay)Overlay->Detail=EIText::T(TierName(Tier))+FString::Printf(TEXT("  (%d)"),int32(Costs.size())+1);
  ApplyValues(Config.tiers[size_t(Tier)]);
  State=EState::Warm;Clock=0;Frames=0;Batch.clear();
 }
 void ApplyValues(const Values& V) {
  EIOptions::Preview(V);
  EIGraphicsSettings::ApplySaved(World.Get());
 }
 void RestoreFps() {
  if(!bFpsSaved)return;
  bFpsSaved=false;
  EIGfxDetect::RestoreVSync(SavedVSync);
  GEngine->SetMaxFPS(SavedMaxFps);
 }
 void Finish(bool bCancel,int32 Chosen=-1) {
  RestoreFps();
  if(bCancel){
   if(State==EState::Accept){StopCountingDraws();EIOptions::Commit(BeforeRows);}
   ApplyValues(BeforeRows);
   SaveRecord(bManual?RecordBefore:CancelledRecord());
   GLastLog=TEXT("cancelled");
   UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: cancelled; settings restored"));
   ShowMessage(EIText::T(TEXT("Graphics test skipped; the settings are unchanged.")));
   return;
  }
  Values Result=tierValues(Chosen,DetectBase());
  Values ToFile=Result;ToFile["graphics_preset"]=Detected;
  // gfx_detect.gd result_values: a handheld stores its frame cap with the tier, 30 when it settled for 30 FPS, else 60.
  if(Config.handheld){const int Limit=ChosenFps==30?1:2;Result["fps_limit"]=Limit;ToFile["fps_limit"]=Limit;}
  EIOptions::Preview(Result);
  if(!EIOptions::Commit(ToFile)){
   // AUD-48e2bae: the options file kept the old values, so the earlier settings come back and the record says
   // nothing was chosen (before: the result was announced and recorded over the old file).
   ApplyValues(BeforeRows);
   SaveRecord(bManual?RecordBefore:CancelledRecord());
   GLastLog=TEXT("not saved");
   UE_LOG(LogTemp,Warning,TEXT("EIGfxDetect: the result could not be saved; settings restored"));
   ShowMessage(EIText::T(TEXT("Could not save settings. Check the settings folder and try again.")));
   return;
  }
  EIGraphicsSettings::ApplySaved(World.Get());
  // The record stays the pending test (Prepare's, with the rollback rows) until the result has been drawn: a failure
  // on its first draws leaves it for the next start's recovery (AUD-dde1bd5).
  Record Done;Done.empty=false;Done.version=RecordVersion;Done.fingerprint=Fingerprint();Done.tier=Chosen;Done.values=Result;Done.fps=ChosenFps==30?30:0;/* the watchdog's target (AUD-59d918e) */
  Accepted=Done;AcceptDraws=0;AcceptTicks=0;State=EState::Accept;
  if(!ViewportDrawn.IsValid())ViewportDrawn=UGameViewportClient::OnViewportRendered().AddRaw(this,&FRun::OnViewportDrawn);
 }
 void Accept() {
  StopCountingDraws();
  SaveRecord(Accepted);
  const int32 Chosen=Accepted.tier;
  GLastTier=Chosen;
  FString CostText;for(const auto& [T,C]:Costs)CostText+=FString::Printf(TEXT(" %d:%.2f"),T,C);
  GLastLog=FString::Printf(TEXT("tier %d (%s) on %s, costs%s"),Chosen,TierName(Chosen),*GRHIAdapterName,*CostText);
  UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: %s"),*GLastLog);
  ShowMessage(EIText::T(TEXT("Graphics set to %s for this device. You can change this in Options.")).Replace(TEXT("%s"),*EIText::T(TierName(Chosen))));
 }
 void ShowMessage(const FString& Text) {
  AddOverlay();
  if(Overlay){Overlay->Status=Text;Overlay->Detail.Reset();Overlay->Hint.Reset();}
  MessageLeft=4.0;State=EState::Message;
 }
};
}

namespace EIGfxDetectLocal {
// The Watchdog's notice: the 800 x 600 frame's Rect2(170, 40, 460, 74) with its two words.
class SWatchNotice : public SLeafWidget {
public:
 SLATE_BEGIN_ARGS(SWatchNotice){} SLATE_END_ARGS()
 void Construct(const FArguments&) {SetVisibility(EVisibility::HitTestInvisible);}
 FString Message;
 mutable bool bFits=true;
 virtual FVector2D ComputeDesiredSize(float) const override {return FVector2D(800,600);}
 static FBox2f Frame(const FVector2f& Size) {
  // Interface800.fit_rect: the whole 800 x 600 frame, centred.
  const float K=FMath::Max(.01f,FMath::Min(Size.X/800.f,Size.Y/600.f));
  const FVector2f Origin=(Size-FVector2f(800.f,600.f)*K)*.5f;
  return FBox2f(Origin,FVector2f(K,K));
 }
 static FBox2f Rect(const FVector2f& Size,float X,float Y,float W,float H) {
  const FBox2f F=Frame(Size);
  const FVector2f P=F.Min+FVector2f(X,Y)*F.Max.X;
  return FBox2f(P,P+FVector2f(W,H)*F.Max.X);
 }
 virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override {
  const FVector2f Size(G.GetLocalSize());
  const float K=Frame(Size).Max.X;
  const auto Box=[&](const FBox2f& R,const FLinearColor& C,int32 L){
   FSlateDrawElement::MakeBox(Out,L,G.ToPaintGeometry(R.Max-R.Min,FSlateLayoutTransform(R.Min)),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,C);
  };
  const FBox2f Panel=Rect(Size,170,40,460,74),Outer=Rect(Size,165,35,470,84);
  const FLinearColor Edge(.55f,.5f,.4f);
  Box(Panel,FLinearColor(0,0,0,0xa0/255.f),Layer);
  const float W=5.f*K;
  Box(FBox2f(Outer.Min,FVector2f(Outer.Max.X,Outer.Min.Y+W)),Edge,Layer);
  Box(FBox2f(FVector2f(Outer.Min.X,Outer.Max.Y-W),Outer.Max),Edge,Layer);
  Box(FBox2f(Outer.Min,FVector2f(Outer.Min.X+W,Outer.Max.Y)),Edge,Layer);
  Box(FBox2f(FVector2f(Outer.Max.X-W,Outer.Min.Y),Outer.Max),Edge,Layer);
  const int32 Px=FMath::RoundToInt(16.f*K);
  const FSlateFontInfo Font=EIUIFont::Info(Px);
  const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
  const auto Line=[&](const FString& S,const FBox2f& In,float Y,const FLinearColor& C){
   const FVector2D Wide=Measure->Measure(S,Font);
   if(Wide.X>In.Max.X-In.Min.X)bFits=false;
   const FVector2f At(In.Min.X+(In.Max.X-In.Min.X-float(Wide.X))*.5f,Y);
   FSlateDrawElement::MakeText(Out,Layer+1,G.ToPaintGeometry(FVector2f(Wide),FSlateLayoutTransform(At+FVector2f(1,1))),S,Font,ESlateDrawEffect::None,FLinearColor(.03f,.03f,.03f));
   FSlateDrawElement::MakeText(Out,Layer+2,G.ToPaintGeometry(FVector2f(Wide),FSlateLayoutTransform(At)),S,Font,ESlateDrawEffect::None,C);
  };
  // text_block: the message wrapped in Rect2(180, 46, 440, 40).
  const FBox2f Text=Rect(Size,180,46,440,40);
  TArray<FString> Words,Lines;
  Message.ParseIntoArray(Words,TEXT(" "),true);
  FString Current;
  for(const FString& Word:Words){
   const FString Next=Current.IsEmpty()?Word:Current+TEXT(" ")+Word;
   if(!Current.IsEmpty() && Measure->Measure(Next,Font).X>Text.Max.X-Text.Min.X){Lines.Add(Current);Current=Word;}else Current=Next;
  }
  if(!Current.IsEmpty())Lines.Add(Current);
  if(Lines.Num()>2)bFits=false;
  const float LineHeight=EIUIFont::LineHeight(Px);
  for(int32 I=0;I<Lines.Num();++I)Line(Lines[I],Text,Text.Min.Y+LineHeight*I,EIUIFont::TextColor);
  Line(EIText::T(TEXT("Lower")),Rect(Size,250,88,140,20),Rect(Size,0,88,0,0).Min.Y,FLinearColor(FColor(0xff,0xb3,0x31)));
  Line(EIText::T(TEXT("Not now")),Rect(Size,410,88,140,20),Rect(Size,0,88,0,0).Min.Y,FLinearColor(FColor(0xa0,0xa0,0xa0)));
  return Layer+2;
 }
};
struct FWatch {
 uint32 LastFrame=MAX_uint32;
 float Acc=0,Tick=0,Shown=0;
 double TickReal=0;
 int32 Frames=0;
 bool bOffered=false,bVisible=false;
 Record Rec;
 int32 Next=-1;
 FString Log;
 float LastFps=0;
 TSharedPtr<SWatchNotice> Notice;
 TWeakObjectPtr<UWorld> OnWorld;
};
FWatch GWatch;
void WatchHide() {
 // The viewport outlives the level: with the notice's world gone, its own (GitHub #199; before, the notice stayed
 // drawn over the new level until a later garbage collection).
 UGameViewportClient* V=GWatch.OnWorld.IsValid()?GWatch.OnWorld->GetGameViewport():(GEngine?GEngine->GameViewport.Get():nullptr);
 if(GWatch.Notice && V)V->RemoveViewportWidgetContent(GWatch.Notice.ToSharedRef());
 GWatch.Notice.Reset();GWatch.bVisible=false;
}
void WatchLower(UWorld* World) {
 // Watchdog.lower: tier t as the detection would have applied it; the record keeps in step,
 // so the settings still count as the detection's.
 const Values Vals=tierValues(GWatch.Next,DetectBase());
 Values ToFile=Vals;ToFile["graphics_preset"]=Detected;
 const Values Was=EIOptions::Values();
 EIOptions::Preview(Vals);
 if(!EIOptions::Commit(ToFile)){
  // AUD-48e2bae: not saved, the tier stays as it was and so does the record.
  EIOptions::Preview(Was);
  GWatch.Log+=TEXT("lower not saved;");
  UE_LOG(LogTemp,Warning,TEXT("EIGfxDetect: watchdog could not save tier %d"),GWatch.Next);
  return;
 }
 EIGraphicsSettings::ApplySaved(World);
 GWatch.Rec.tier=GWatch.Next;GWatch.Rec.values=Vals;++GWatch.Rec.lowered;
 SaveRecord(GWatch.Rec);
 GWatch.Log+=FString::Printf(TEXT("lowered to tier %d;"),GWatch.Next);
 UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: watchdog lowered to tier %d"),GWatch.Next);
}
}

namespace EIGfxDetect {
using namespace EIGfxDetectLocal;
void WatchTick(UWorld* World,float Dt) {
 FWatch& W=GWatch;
 // -EIGfxWatchSeed=<tier>: a device the test placed at that tier (a test run only).
 static int32 Seed=-1;
 static const bool bSeed=FParse::Value(FCommandLine::Get(),TEXT("EIGfxWatchSeed="),Seed);
 if(bSeed && Seed>=0 && World){
  // The values alone: a commit would also take the window to the option's resolution.
  const Values Vals=tierValues(Seed,DetectBase());
  EIOptions::Preview(Vals);
  Record R;R.empty=false;R.version=RecordVersion;R.fingerprint=Fingerprint();R.tier=Seed;R.values=Vals;
  SaveRecord(R);
  W.Log+=FString::Printf(TEXT("seeded tier %d;"),Seed);
  Seed=-1;
 }
 if(!World || World->IsPaused())return; // paused: nothing counts
 // CL-725: the watch is shared across worlds. Measure real frames, independent of simulation speed.
 if(W.LastFrame==GFrameNumber)return;
 W.LastFrame=GFrameNumber;
 Dt=UEIGameEngine::ShownFrameSeconds();
 if(W.bVisible){
  W.Shown+=Dt;
  if(W.Shown>WatchShown){WatchHide();W.Log+=TEXT("expired;");}
  return;
 }
 if(W.bOffered)return;
 ++W.Frames;
 W.Tick+=Dt;
 const double RealNow=FPlatformTime::Seconds();
 if(W.TickReal==0)W.TickReal=RealNow;
 if(W.Tick<1.f)return;
 const float Step=W.Tick;
 const float Fps=float(W.Frames/FMath::Max(RealNow-W.TickReal,.001));
 W.Tick=0;W.Frames=0;W.TickReal=RealNow;W.LastFps=Fps;
 const bool bFocused=FApp::IsUnattended() || !FSlateApplication::IsInitialized() || FSlateApplication::Get().IsActive();
 if(EIOptions::Get("auto_graphics")==0 || !bFocused){W.Acc=0;return;}
 if(W.Acc==0)W.Rec=LoadRecord();
 if(!watchApplies(W.Rec,EIOptions::Values()))return;
 W.Acc=watchStep(W.Acc,Fps,watchTarget(W.Rec,0.f),Step);
 if(W.Acc>=WatchSeconds){
  W.bOffered=true;W.Next=W.Rec.tier+1;W.Shown=0;W.bVisible=true;W.OnWorld=World;
  W.Log+=FString::Printf(TEXT("offered tier %d from %d at %.0f fps;"),W.Next,W.Rec.tier,Fps);
  if(UGameViewportClient* V=World->GetGameViewport()){
   W.Notice=SNew(SWatchNotice);
   W.Notice->Message=EIText::T(TEXT("The game runs slowly here. Lower the graphics to %s?")).Replace(TEXT("%s"),*EIText::T(TierName(W.Next)));
   V->AddViewportWidgetContent(W.Notice.ToSharedRef(),1600);
  }
 }
}
bool WatchClick(UWorld* World,float X,float Y) {
 FWatch& W=GWatch;
 if(!W.bVisible || !W.Notice || !World)return false;
 int32 Px=0,Py=0;
 if(const APlayerController* PC=World->GetFirstPlayerController())PC->GetViewportSize(Px,Py);
 const FVector2f Size{float(Px),float(Py)},At{X,Y};
 const auto Hit=[&](float RX,float RW){
  const FBox2f R=SWatchNotice::Rect(Size,RX-4,84,RW+8,28);
  return At.X>=R.Min.X && At.X<=R.Max.X && At.Y>=R.Min.Y && At.Y<=R.Max.Y;
 };
 if(Hit(250,140)){
  UEIAudioSubsystem::Ui(World,TEXT("buttons\\messbox\\ok.wav"));
  WatchHide();WatchLower(World);
  return true;
 }
 if(Hit(410,140)){
  UEIAudioSubsystem::Ui(World,TEXT("buttons\\messbox\\cancel.wav"));
  WatchHide();W.Log+=TEXT("not now;");
  return true;
 }
 return false; // the rest of the screen plays on
}
void WatchFields(FJsonObject& Out) {
 const FWatch& W=GWatch;
 Out.SetStringField(TEXT("gfx_watch_log"),W.Log);
 Out.SetBoolField(TEXT("gfx_watch_offered"),W.bOffered);
 Out.SetBoolField(TEXT("gfx_watch_visible"),W.bVisible);
 Out.SetNumberField(TEXT("gfx_watch_acc"),W.Acc);
 Out.SetNumberField(TEXT("gfx_watch_fps"),W.LastFps);
 Out.SetNumberField(TEXT("gfx_watch_next"),W.Next);
 Out.SetBoolField(TEXT("gfx_watch_fits"),!W.Notice || W.Notice->bFits);
 const Record R=LoadRecord();
 Out.SetNumberField(TEXT("gfx_watch_record_tier"),R.tier);
 Out.SetNumberField(TEXT("gfx_watch_record_lowered"),R.lowered);
 Out.SetNumberField(TEXT("gfx_watch_preset"),EIOptions::Get("graphics_preset"));
 Out.SetBoolField(TEXT("gfx_watch_untouched"),untouched(R,EIOptions::Values()));
}
}

namespace EIGfxDetect {
using namespace EIGfxDetectLocal;
void Recover() {
 if(GRecovered)return;
 GRecovered=true;
 Record R=LoadRecord();
 if(!R.testing || R.before.empty())return;
 if(R.pid!=FPlatformProcess::GetCurrentProcessId()){
  // Android has no process query (a fatal error there) and runs one process of the app.
#if PLATFORM_DESKTOP
  FProcHandle Other=FPlatformProcess::OpenProcess(R.pid);
  const bool Alive=Other.IsValid() && FPlatformProcess::IsProcRunning(Other);
  if(Other.IsValid())FPlatformProcess::CloseProc(Other);
#else
  const bool Alive=false;
#endif
  if(Alive)return; // another live instance owns the test
 }
 if(!EIOptions::Commit(R.before)){
  // AUD-48e2bae: the earlier settings are not back in the file; the record keeps the test pending for the next start.
  UE_LOG(LogTemp,Warning,TEXT("EIGfxDetect: the previous test did not finish and the earlier settings could not be saved"));
  return;
 }
 Record After;After.empty=false;After.version=RecordVersion;After.fingerprint=Fingerprint();After.tier=-1;After.interrupted=1;
 SaveRecord(After);
 GRecoveredNotice=true;
 UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: the previous test did not finish; earlier settings restored, automatic testing skipped"));
}
bool Running() {return GRun && GRun->Testing();}
Record LoadDetectRecord() {return LoadRecord();}
bool SaveDetectRecord(const Record& R) {return SaveRecord(R);}
std::string DetectFingerprint() {return Fingerprint();}
bool Start(UWorld* World,bool bManual) {
 if(!World || GUsingNullRHI || Running() || !World->GetGameViewport())return false;
 GRun=MakeUnique<FRun>(World,bManual);
 return true;
}
void AutoStart(UWorld* World) {
 if(!World || GUsingNullRHI)return;
 const bool Asked=FParse::Param(FCommandLine::Get(),TEXT("EIGfxDetect"));
 if(!Asked && (FApp::IsUnattended() || FParse::Param(FCommandLine::Get(),TEXT("EINoGfxDetect"))))return;
 const Record R=LoadRecord();
 const std::string Reason=autoReason(R,EIOptions::Values(),DetectBase(),Fingerprint(),EIOptions::Get("auto_graphics")!=0);
 if(Reason=="manual" && !Asked){
  Record M;M.empty=false;M.version=RecordVersion;M.fingerprint=Fingerprint();M.tier=-1;M.manual=1;SaveRecord(M);
 }else if(!Reason.empty() || Asked){
  UE_LOG(LogTemp,Display,TEXT("EIGfxDetect: automatic test (%s)"),UTF8_TO_TCHAR(Reason.c_str()));
  Start(World,false);
 }
}
void Fields(FJsonObject& Out) {
 Out.SetBoolField(TEXT("gfx_detect_running"),Running());
 Out.SetNumberField(TEXT("gfx_detect_tier"),GLastTier);
 Out.SetStringField(TEXT("gfx_detect_log"),GLastLog);
 Out.SetBoolField(TEXT("gfx_detect_recovered"),GRecoveredNotice);
 Out.SetStringField(TEXT("gfx_detect_fingerprint"),UTF8_TO_TCHAR(Fingerprint().c_str()));
}
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGfxDetectLevelChangeTest, "CursedLands.Development.GfxDetect.LevelChange",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGfxDetectLevelChangeTest::RunTest(const FString& Parameters)
{
	using namespace EIGfxDetectLocal;
	// GitHub #199: a map load during the graphics test left its overlay over the new level, taking every key
	// (Space, Esc, the console's ~) and every press until the next garbage collection swept it.
	UWorld* World = GameWorld();
	if (!TestNotNull(TEXT("a game world with a viewport"), World) || !World->GetGameViewport() || GRun) return false;
	FString RecordText;
	const bool bHadRecord = FFileHelper::LoadFileToString(RecordText, *RecordPath());
	const Values Before = EIOptions::Values();
	GRun = MakeUnique<FRun>(World, true);
	GRun->BeginForTest();
	const TWeakPtr<SWidget> Overlay = GRun->OverlayForTest();
	bool bOk = TestTrue(TEXT("the test shows its overlay"), Overlay.IsValid());
	GRun->Tick(0.0f);  // the first tier under test
	bOk &= TestTrue(TEXT("the test is running"), EIGfxDetect::Running());
	GRun->OnPreLoadMap(TEXT("/Game/Maps/EIProto"));
	bOk &= TestFalse(TEXT("the map load ends the test"), EIGfxDetect::Running());
	bOk &= TestFalse(TEXT("the overlay has left the viewport"), Overlay.IsValid());
	for (const auto& [Key, Value] : subset(Before))
		bOk &= TestTrue(FString::Printf(TEXT("%s is as before"), UTF8_TO_TCHAR(Key.c_str())), EIOptions::Values().at(Key) == Value);
	GRun.Reset();
	EIOptions::Preview(Before);
	if (bHadRecord) FFileHelper::SaveStringToFile(RecordText, *RecordPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	else IFileManager::Get().Delete(*RecordPath());
	return bOk;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGfxDetectExitTest, "CursedLands.Development.GfxDetect.ExitCancels",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGfxDetectExitTest::RunTest(const FString& Parameters)
{
	using namespace EIGfxDetectLocal;
	// AUD-1707dde: a clean exit during the automatic test left the pending record, so the next start took it for a
	// crash: "interrupted", and the automatic test skipped for the device. The engine's pre-exit now cancels it.
	UWorld* World = GameWorld();
	if (!TestNotNull(TEXT("a game world with a viewport"), World) || !World->GetGameViewport() || GRun) return false;
	FString RecordText;
	const bool bHadRecord = FFileHelper::LoadFileToString(RecordText, *RecordPath());
	const Values Before = EIOptions::Values();
	const FString LogWas = GLastLog;
	ON_SCOPE_EXIT
	{
		GRun.Reset();
		GLastLog = LogWas;
		EIOptions::Preview(Before);
		if (bHadRecord) FFileHelper::SaveStringToFile(RecordText, *RecordPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*RecordPath());
	};
	GRun = MakeUnique<FRun>(World, false);
	GRun->BeginForTest();
	GRun->Tick(0.0f);  // the first tier under test
	if (!TestTrue(TEXT("the test is running"), EIGfxDetect::Running())) return false;
	TestTrue(TEXT("its record is pending while it runs"), LoadRecord().testing != 0);
	const TWeakPtr<SWidget> Overlay = GRun->OverlayForTest();
	GRun->OnEngineExit();
	TestFalse(TEXT("the exit ends the test"), EIGfxDetect::Running());
	TestFalse(TEXT("the overlay has gone"), Overlay.IsValid());
	const Record After = LoadRecord();
	// Before: testing 1 with the rollback rows, which the next start read as a crash.
	TestEqual(TEXT("no test pending"), After.testing, 0);
	TestEqual(TEXT("recorded as cancelled"), After.cancelled, 1);
	TestEqual(TEXT("not as interrupted"), After.interrupted, 0);
	for (const auto& [Key, Value] : subset(Before))
		TestTrue(FString::Printf(TEXT("%s is as before"), UTF8_TO_TCHAR(Key.c_str())), EIOptions::Values().at(Key) == Value);
	return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGfxWatchLevelChangeTest, "CursedLands.Development.GfxDetect.WatchLevelChange",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGfxWatchLevelChangeTest::RunTest(const FString& Parameters)
{
	using namespace EIGfxDetectLocal;
	// GitHub #199: the watchdog's notice, shown and then hidden after its world went (a map load), stays in the viewport.
	UGameViewportClient* V = GEngine ? GEngine->GameViewport.Get() : nullptr;
	if (!TestNotNull(TEXT("a game viewport"), V) || GWatch.Notice) return false;
	const FWatch Was = GWatch;
	GWatch.Notice = SNew(SWatchNotice);
	GWatch.bVisible = true;
	GWatch.OnWorld = nullptr;  // the level it was shown on has gone
	V->AddViewportWidgetContent(GWatch.Notice.ToSharedRef(), 1600);
	const TWeakPtr<SWidget> Notice = GWatch.Notice;
	WatchHide();
	const bool bOk = TestFalse(TEXT("the notice has left the viewport"), Notice.IsValid()) & TestFalse(TEXT("hidden"), GWatch.bVisible);
	if (const TSharedPtr<SWidget> Left = Notice.Pin()) V->RemoveViewportWidgetContent(Left.ToSharedRef());
	GWatch = Was;
	return bOk;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
namespace EIOptions { extern bool GCommitFailsForTest; }
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGfxDetectUnsavedTest, "CursedLands.Development.GfxDetect.UnsavedResult",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGfxDetectUnsavedTest::RunTest(const FString& Parameters)
{
	using namespace EIGfxDetectLocal;
	// AUD-48e2bae: the test announced and recorded its result though the options file could not be written, and the
	// watchdog advanced its record the same way. A refused write now brings the earlier settings back and records nothing.
	UWorld* World = GameWorld();
	if (!TestNotNull(TEXT("a game world with a viewport"), World) || !World->GetGameViewport() || GRun) return false;
	FString RecordText;
	const bool bHadRecord = FFileHelper::LoadFileToString(RecordText, *RecordPath());
	const Values Before = EIOptions::Values();
	const FWatch WatchWas = GWatch;
	ON_SCOPE_EXIT
	{
		EIOptions::GCommitFailsForTest = false;
		GRun.Reset();
		GWatch = WatchWas;
		EIOptions::Preview(Before);
		EIOptions::Commit(Before);
		if (bHadRecord) FFileHelper::SaveStringToFile(RecordText, *RecordPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*RecordPath());
	};
	const int32 Tier = EIOptions::Get("graphics_preset") == 0 ? 1 : 0;
	const Values Chosen = subset(tierValues(Tier, DetectBase()));
	bool bDiffers = false;
	for (const auto& [Key, Value] : Chosen) bDiffers |= EIOptions::Values().at(Key) != Value;
	if (!TestTrue(TEXT("the chosen tier changes something"), bDiffers)) return false;

	// The result with its write refused (before: "Graphics set to ...", the record at the tier, the old file).
	GRun = MakeUnique<FRun>(World, true);
	GRun->BeginForTest();
	EIOptions::GCommitFailsForTest = true;
	GRun->FinishForTest(Tier);
	EIOptions::GCommitFailsForTest = false;
	TestEqual(TEXT("logged as not saved"), GLastLog, FString(TEXT("not saved")));
	TestTrue(TEXT("the player is told"), GRun->StatusForTest() == EIText::T(TEXT("Could not save settings. Check the settings folder and try again.")));
	TestTrue(TEXT("the record names no tier"), LoadRecord().tier != Tier || LoadRecord().testing);
	for (const auto& [Key, Value] : subset(Before))
		TestTrue(FString::Printf(TEXT("%s is as before"), UTF8_TO_TCHAR(Key.c_str())), EIOptions::Values().at(Key) == Value);
	GRun.Reset();

	// Control: the same result saved, announced once it has been drawn (AUD-dde1bd5).
	GRun = MakeUnique<FRun>(World, true);
	GRun->BeginForTest();
	GRun->FinishForTest(Tier);
	GRun->DrawForTest();
	GRun->DrawForTest();
	GRun->TickForTest();
	TestTrue(TEXT("a saved result is announced"), GLastLog.StartsWith(TEXT("tier ")));
	TestEqual(TEXT("and recorded"), LoadRecord().tier, Tier);
	GRun.Reset();

	// The watchdog's lower with its write refused keeps its tier and record.
	GWatch.Rec = LoadRecord();
	GWatch.Next = Tier == 0 ? 1 : 0;
	const int32 Lowered = GWatch.Rec.lowered;
	const Values Kept = EIOptions::Values();
	EIOptions::GCommitFailsForTest = true;
	WatchLower(World);
	EIOptions::GCommitFailsForTest = false;
	TestEqual(TEXT("the watchdog's record keeps its tier"), GWatch.Rec.tier, Tier);
	TestEqual(TEXT("and is not counted as lowered"), GWatch.Rec.lowered, Lowered);
	for (const auto& [Key, Value] : subset(Kept))
		TestTrue(FString::Printf(TEXT("watchdog: %s kept"), UTF8_TO_TCHAR(Key.c_str())), EIOptions::Values().at(Key) == Value);
	return !HasAnyErrors();
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGfxDetectAcceptTest, "CursedLands.Development.GfxDetect.ResultPendingUntilDrawn",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIGfxDetectAcceptTest::RunTest(const FString& Parameters)
{
	using namespace EIGfxDetectLocal;
	// AUD-dde1bd5: the result was previewed, committed and recorded as done in one call, before the renderer drew it,
	// so a failure on its first draws left a completed record and the next start had no pending test to recover.
	// gfx_detect.gd keeps the test pending until two presented frames. So does the port now.
	UWorld* World = GameWorld();
	if (!TestNotNull(TEXT("a game world with a viewport"), World) || !World->GetGameViewport() || GRun) return false;
	FString RecordText;
	const bool bHadRecord = FFileHelper::LoadFileToString(RecordText, *RecordPath());
	const Values Before = EIOptions::Values();
	const FString LogWas = GLastLog;
	ON_SCOPE_EXIT
	{
		GRun.Reset();
		GLastLog = LogWas;
		EIOptions::Preview(Before);
		EIOptions::Commit(Before);
		if (bHadRecord) FFileHelper::SaveStringToFile(RecordText, *RecordPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*RecordPath());
	};
	const int32 Tier = EIOptions::Get("graphics_preset") == 0 ? 1 : 0;
	GLastLog.Reset();
	GRun = MakeUnique<FRun>(World, true);
	GRun->BeginForTest();
	GRun->FinishForTest(Tier);
	TestTrue(TEXT("the result waits for its draws"), GRun->AcceptingForTest());
	TestTrue(TEXT("its record is still the pending test (before: done at once)"), LoadRecord().testing != 0 && !LoadRecord().before.empty());
	TestFalse(TEXT("nothing announced yet"), GLastLog.StartsWith(TEXT("tier ")));
	GRun->DrawForTest();
	GRun->TickForTest();
	TestTrue(TEXT("one draw is not enough"), LoadRecord().testing != 0);
	GRun->DrawForTest();
	GRun->TickForTest();
	TestFalse(TEXT("two draws accept it"), GRun->AcceptingForTest());
	TestEqual(TEXT("the record names the tier"), LoadRecord().tier, Tier);
	TestEqual(TEXT("and no test is pending"), LoadRecord().testing, 0);
	TestTrue(TEXT("announced"), GLastLog.StartsWith(TEXT("tier ")));
	GRun.Reset();

	// A level change before the draws: the earlier values go back to the options file and the record.
	EIOptions::Preview(Before);
	EIOptions::Commit(Before);
	const Record Prior = LoadRecord();
	GRun = MakeUnique<FRun>(World, true);
	GRun->BeginForTest();
	GRun->FinishForTest(Tier);
	GRun->OnPreLoadMap(FString());
	TestFalse(TEXT("the test ended"), GRun->Testing());
	TestTrue(TEXT("the record is the one from before the test"), LoadRecord().testing == Prior.testing && LoadRecord().tier == Prior.tier && LoadRecord().values == Prior.values);
	for (const auto& [Key, Value] : subset(Before))
		TestTrue(FString::Printf(TEXT("%s is as before"), UTF8_TO_TCHAR(Key.c_str())), EIOptions::Values().at(Key) == Value);
	return !HasAnyErrors();
}
#endif
