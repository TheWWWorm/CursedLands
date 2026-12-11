#include "EIShaderWarmup.h"
#include "EIFormats_graphics_options.h"
#include "EIMovieSubsystem.h"
#include "EIMenuGameMode.h"
#include "EIArenaGameMode.h"
#include "EIQuestBird.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Materials/MaterialInterface.h"
#include "UObject/StrongObjectPtr.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Rendering/SlateRenderer.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "PipelineStateCache.h"
#include "LocalVertexFactory.h"
#include "ProceduralMeshComponent.h"
#include "UObject/Package.h"
#include "Rendering/DrawElements.h"
#include "RHI.h"
#include "ShaderPipelineCache.h"
#include "Styling/CoreStyle.h"
#include "Tickable.h"
#include "Widgets/SLeafWidget.h"

namespace {
// ShaderCompilationScreen's colours and text; raw draws so it stays crisp at any size.
const FLinearColor Background(FColor(0x12,0x11,0x0f)),Foreground(FColor(0xed,0xe4,0xd3)),Muted(FColor(0xb7,0xab,0x96)),Accent(FColor(0xbc,0x97,0x60)),Track(FColor(0x3b,0x34,0x2a));
constexpr double StartupBoundSeconds=240.0,ZoneBoundSeconds=45.0;

class SCover : public SLeafWidget {
public:
 SLATE_BEGIN_ARGS(SCover){} SLATE_END_ARGS()
 void Construct(const FArguments&) {SetVisibility(EVisibility::Visible);}
 int32 Done=0,Total=0;
 double Elapsed=0;
 virtual FVector2D ComputeDesiredSize(float) const override {return FVector2D(800,600);}
 virtual bool SupportsKeyboardFocus() const override {return true;}
 virtual FReply OnKeyDown(const FGeometry&,const FKeyEvent&) override {return FReply::Handled();}
 virtual FReply OnMouseButtonDown(const FGeometry&,const FPointerEvent&) override {return FReply::Handled();}
 virtual int32 OnPaint(const FPaintArgs&,const FGeometry& G,const FSlateRect&,FSlateWindowElementList& Out,int32 Layer,const FWidgetStyle&,bool) const override {
  const FVector2f Size(G.GetLocalSize());
  const auto Box=[&](float X,float Y,float W,float H,const FLinearColor& C){
   FSlateDrawElement::MakeBox(Out,Layer,G.ToPaintGeometry(FVector2f(W,H),FSlateLayoutTransform(FVector2f(X,Y))),FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,C);
  };
  Box(0,0,Size.X,Size.Y,Background);
  const float K=FMath::Max(1.f,Size.Y/720.f),Width=FMath::Min(560.f*K,Size.X-48.f*K),Left=(Size.X-Width)*.5f;
  float Y=Size.Y*.5f-90.f*K;
  const auto Line=[&](const FString& S,int32 Px,const FLinearColor& C){
   const FSlateFontInfo Font=EIUIFont::Info(FMath::RoundToInt(Px*K));
   const float TW=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(S,Font).X;
   FSlateDrawElement::MakeText(Out,Layer+1,G.ToPaintGeometry(FVector2f(Width,float(Px)*1.4f*K),FSlateLayoutTransform(FVector2f((Size.X-TW)*.5f,Y))),S,Font,ESlateDrawEffect::None,C);
   Y+=float(Px)*1.5f*K;
  };
  Line(EIText::T(TEXT("Compiling shaders")),32,Foreground);
  Y+=12.f*K;
  Line(EIText::T(Total>0?TEXT("Preparing materials…"):TEXT("Preparing scene shaders…")),20,Foreground);
  Y+=14.f*K;
  Box(Left,Y,Width,5.f*K,Track);
  if(Total>0)Box(Left,Y,Width*FMath::Clamp(float(Done)/float(Total),0.f,1.f),5.f*K,Accent);
  else{
   // No denominator: a moving marker and the elapsed time, never an invented percentage.
   const float Marker=Width*.18f;
   Box(Left+(Width-Marker)*(.5f-.5f*FMath::Cos(float(Elapsed)*2.f)),Y,Marker,5.f*K,Accent);
  }
  Y+=24.f*K;
  FString Detail=EIText::T(Total>0?TEXT("%d of %d materials ready"):TEXT("The first preparation can take longer."));
  if(Total>0)for(const int32 Number:{Done,Total}){const int32 At=Detail.Find(TEXT("%d"));if(At!=INDEX_NONE)Detail=Detail.Left(At)+FString::FromInt(Number)+Detail.Mid(At+2);}
  Line(Detail,18,Muted);
  const int32 Seconds=int32(Elapsed);
  Line(EIText::T(TEXT("Elapsed: %s")).Replace(TEXT("%s"),*FString::Printf(TEXT("%d:%02d"),Seconds/60,Seconds%60)),16,Muted);
  return Layer+1;
 }
};

// Godot's warm-up holds its effect materials from the zone load on. Here a spell's first
// LoadObject would flush the async loader in play: load every material once, under the cover.
TArray<TStrongObjectPtr<UObject>> GPreloaded;
// AUD-993fe55: the preload's own time; it runs before the cover can first show.
double GPreloadMs=0;
void PreloadMaterials() {
 if(!GPreloaded.IsEmpty())return;
 const double Start=FPlatformTime::Seconds();
 ON_SCOPE_EXIT{GPreloadMs+=(FPlatformTime::Seconds()-Start)*1000.0;};
 TArray<FAssetData> Assets;
 FAssetRegistryModule::GetRegistry().GetAssetsByPath(FName(TEXT("/Game/EI")),Assets,true);
 for(const FAssetData& Asset:Assets)if(Asset.IsInstanceOf(UMaterialInterface::StaticClass()))if(UObject* Loaded=Asset.GetAsset())GPreloaded.Emplace(Loaded);
}
struct FHitch {float At=0,Ms=0;};
TArray<FHitch> GTop;

// CL-574: the Arena's fighters and their effects. A fighter is a procedural mesh (UEIFigureComponent) and the effects
// set their materials after registration, so nothing requested these pipelines before the first match drew them: on
// a cold cache the match start showed a second preparation. The Arena's landing (and an online match's world)
// requests them for the local vertex factory under its cover, as CL-408 does for the fade materials.
const TCHAR* const ArenaMaterials[] = {
 TEXT("M_EIFigure"),TEXT("M_EIFigureCulled"),TEXT("M_EIFigureMasked"),TEXT("M_EIFigureMaskedCulled"),TEXT("M_EIFigureFade"),
 TEXT("M_EIFigureMaskedFade"),TEXT("M_EIFigureGhost"),TEXT("M_EIFigureStealth"),TEXT("M_EIFigureUnlit"),TEXT("M_EIFigureItemUnlit"),
 TEXT("M_EIFigureWisp"),TEXT("M_EIFigureSlot"),TEXT("M_EIParticle"),TEXT("M_EIParticleAdd"),TEXT("M_EIParticleThrough"),
 TEXT("M_EIDeployFlame"),TEXT("M_EIHeatHaze"),TEXT("M_EILightning"),TEXT("M_EIHalo"),TEXT("M_EISelection"),TEXT("M_EIOutline"),TEXT("M_EIDecal")};
int32 PrecacheArena() {
 if(!PipelineStateCache::IsPSOPrecachingEnabled())return 0;
 UProceduralMeshComponent* Probe=NewObject<UProceduralMeshComponent>(GetTransientPackage());
 Probe->SetMobility(EComponentMobility::Movable);
 FPSOPrecacheParams Params;
 Probe->SetupPrecachePSOParams(Params);
 int32 Requested=0;
 for(const TCHAR* Name:ArenaMaterials){
  const FString Path=FString::Printf(TEXT("/Game/EI/%s.%s"),Name,Name);
  if(UMaterialInterface* M=LoadObject<UMaterialInterface>(nullptr,*Path,nullptr,LOAD_NoWarn|LOAD_Quiet)){
   M->PrecachePSOs(&FLocalVertexFactory::StaticType,Params);
   ++Requested;
  }
 }
 Probe->MarkAsGarbage();
 return Requested;
}

struct FWarmStats {
 int32 Worlds=0,Shown=0,BundledTotal=0,PeakPrecache=0,Timeouts=0;
 // AUD-32beb02: the last finishing window's presented world draws, its ticks, the draws restarted by new pipeline
 // requests, and whether it ended on ticks because no viewport drew.
 int32 FinishDraws=0,FinishTicks=0,FinishRestarts=0;bool bTickFallback=false;
 // CL-574: the Arena's precached materials (each Arena world) and its worlds' peak pipeline requests.
 int32 ArenaMaterials=0,ArenaWorlds=0;
 // CL-574 (2026-12-07): the engine's pending pipeline requests just before and after the last Arena world's
 // PrecacheArena, so a cold match start tells its own fighter requests from the world's component ones.
 int32 ArenaPendingBefore=0,ArenaPendingAfter=0;
 double LastMs=0,StartupMs=0;
 bool bPrecaching=false;
} GWarmStats;

class FWarm final : public FTickableGameObject {
public:
 TStatId GetStatId() const override {RETURN_QUICK_DECLARE_CYCLE_STAT(FEIShaderWarmup,STATGROUP_Tickables);}
 bool IsTickable() const override {return World.IsValid();}
 bool IsTickableWhenPaused() const override {return true;}
 bool Active() const {return World.IsValid();}
 void ReleaseZoneHold() {bZoneHoldReleased=true;}
 void Begin(UWorld* InWorld) {
  End();
  bZoneHoldReleased=false;
  World=InWorld;Started=FPlatformTime::Seconds();Idle=0;WorldPeak=0;DrawnFrames=0;FinishTicks=0;TotalDraws=0;bFirst=GWarmStats.Worlds==0;++GWarmStats.Worlds;bWorldDrawing=false;
  // frame_post_draw: the hidden world frames are counted as the viewport presents them, not as this ticker runs.
  if(!ViewportDrawn.IsValid())ViewportDrawn=UGameViewportClient::OnViewportRendered().AddRaw(this,&FWarm::OnViewportDrawn);
  GWarmStats.bPrecaching=PipelineStateCache::IsPSOPrecachingEnabled();
  if(UGameViewportClient* V=InWorld->GetGameViewport())V->bDisableWorldRendering=true;
  if(bFirst){FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Precompile);PreloadMaterials();}
 }
 void Tick(float) override {
  UWorld* W=World.Get();
  if(!W){return;}
  // Online arena seats have standalone Unreal worlds. Their shared match keeps advancing during local preparation.
  const auto* Arena=W->GetAuthGameMode<AEIArenaGameMode>();
  if(W->GetNetMode()==NM_Standalone && !(Arena && Arena->OnlineSession()) && !W->IsPaused()){
   UGameplayStatics::SetGamePaused(W,true);
   bPausedHere=W->IsPaused();
  }
  ei::warmup::Work Work;
  Work.bundledRemaining=int(FShaderPipelineCache::NumPrecompilesRemaining());
  GWarmStats.BundledTotal=FMath::Max(GWarmStats.BundledTotal,Work.bundledRemaining);
  Work.bundledTotal=bFirst?GWarmStats.BundledTotal:0;
  if(!bFirst)Work.bundledRemaining=0;
  Work.precacheActive=int(PipelineStateCache::NumActivePrecacheRequests());
  // CL-574: a later world's bar counts its own pipeline requests (the most seen at once, and those finished since).
  WorldPeak=FMath::Max(WorldPeak,Work.precacheActive);
  if(!bFirst){Work.itemsTotal=WorldPeak;Work.itemsDone=WorldPeak-Work.precacheActive;}
  GWarmStats.PeakPrecache=FMath::Max(GWarmStats.PeakPrecache,Work.precacheActive);
  const double Elapsed=FPlatformTime::Seconds()-Started;
  // The opening films may finish before the menu submits its scene's pipeline work.
  const AEIMenuGameMode* Menu=W->GetAuthGameMode<AEIMenuGameMode>();
  const bool bWaitingForScene=Menu && Menu->StartupScenePending();
  Idle=!bWaitingForScene && ei::warmup::idle(Work)?Idle+1:0;
  // -EIWarmupHold=<s>: the cover stays that long and is shot, for the layout checks.
  static float Hold=0.f;static const bool bHold=FParse::Value(FCommandLine::Get(),TEXT("EIWarmupHold="),Hold);
  if(bHold && bFirst && Elapsed>=Hold-.5 && !bHoldShot){bHoldShot=true;FString Log;FParse::Value(FCommandLine::Get(),TEXT("EIPlayLog="),Log);FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log,false)+TEXT("-compile.png"),true,false);}
  static float ZoneHold=0.f;static const bool bZoneHold=FParse::Value(FCommandLine::Get(),TEXT("EIWarmupZoneHold="),ZoneHold);
  const bool Holding=bFirst ? (bHold && Elapsed<Hold) : (bZoneHold && !bZoneHoldReleased && Elapsed<ZoneHold);
  const bool Finished=!bWaitingForScene && ei::warmup::finished(Work,Idle,Elapsed,bFirst?StartupBoundSeconds:ZoneBoundSeconds) && !Holding;
  if(Finished && !bWorldDrawing){
   if(Elapsed>=(bFirst?StartupBoundSeconds:ZoneBoundSeconds))++GWarmStats.Timeouts;
   bWorldDrawing=true;
   if(UGameViewportClient* V=W->GetGameViewport())V->bDisableWorldRendering=false;
  }
  const bool Show=ei::warmup::shown(int32(Elapsed*1000.0),Cover.IsValid(),!Finished || (bWorldDrawing && DrawnFrames<CoverFrames));
  // Let the film and its skip control stay visible while preparation continues behind it.
  const UEIMovieSubsystem* Movie=UEIMovieSubsystem::Get(W);
  const bool bFilm=Movie && Movie->IsPlaying() && !Movie->IsLooping();
  if(Show && !bFilm && !Cover && !FParse::Param(FCommandLine::Get(),TEXT("EINoCompileScreen")))Present(W);
  if(Cover){
   Cover->SetVisibility(bFilm?EVisibility::Collapsed:EVisibility::Visible);
   Cover->Done=ei::warmup::done(Work);Cover->Total=ei::warmup::total(Work);Cover->Elapsed=Elapsed;
  }
  // The world draws behind the cover until CoverFrames presented draws had no pipeline request pending (the draws
  // after a new request start the count again, bounded by MaxFinishDraws). A run where no viewport draws counts ticks.
  if(bWorldDrawing){
   ++FinishTicks;
   if(TotalDraws==0 && FinishTicks>600 && !bTicksCount){bTicksCount=true;UE_LOG(LogTemp,Warning,TEXT("EIShaderWarmup: no viewport draw after %d ticks, counting ticks"),FinishTicks);}
   if(bTicksCount)++DrawnFrames;
   GWarmStats.FinishTicks=FinishTicks;GWarmStats.FinishDraws=TotalDraws;GWarmStats.bTickFallback=bTicksCount;
   if(DrawnFrames>=CoverFrames || TotalDraws>=MaxFinishDraws)End();
  }
 }
 void OnViewportDrawn(FViewport*) {
  if(!bWorldDrawing || !World.IsValid())return;
  ++TotalDraws;
  if(PipelineStateCache::NumActivePrecacheRequests()>0 && DrawnFrames>0){DrawnFrames=0;++GWarmStats.FinishRestarts;}
  else ++DrawnFrames;
 }
 void End() {
  UWorld* W=World.Get();
  if(!W && !Cover){World.Reset();return;}
  GWarmStats.LastMs=(FPlatformTime::Seconds()-Started)*1000.0;
  if(bFirst){GWarmStats.StartupMs=GWarmStats.LastMs;FShaderPipelineCache::SetBatchMode(FShaderPipelineCache::BatchMode::Background);}
  if(W){
   if(UGameViewportClient* V=W->GetGameViewport()){
    V->bDisableWorldRendering=false;
    if(Cover)V->RemoveViewportWidgetContent(Cover.ToSharedRef());
   }
   if(bPausedHere)UGameplayStatics::SetGamePaused(W,false);
  }
  Cover.Reset();bPausedHere=false;World.Reset();bTicksCount=false;
  if(ViewportDrawn.IsValid()){UGameViewportClient::OnViewportRendered().Remove(ViewportDrawn);ViewportDrawn.Reset();}
 }
private:
 static constexpr int32 CoverFrames=4; // the first drawn frames stay hidden: they link the RT pipeline
 static constexpr int32 MaxFinishDraws=CoverFrames*8; // the bound on draws restarted by pipeline requests
 FDelegateHandle ViewportDrawn;
 int32 TotalDraws=0,FinishTicks=0;
 bool bTicksCount=false;
 TWeakObjectPtr<UWorld> World;
 TSharedPtr<SCover> Cover;
 double Started=0;
 int32 Idle=0,DrawnFrames=0,WorldPeak=0;
 bool bFirst=false,bWorldDrawing=false,bPausedHere=false,bHoldShot=false;
 bool bZoneHoldReleased=false;
 void Present(UWorld* W) {
  UGameViewportClient* V=W->GetGameViewport();
  if(!V)return;
  Cover=SNew(SCover);
  V->AddViewportWidgetContent(Cover.ToSharedRef(),3000);
  ++GWarmStats.Shown;
 }
};
FWarm& Warm() {static FWarm W;return W;}
}

namespace EIShaderWarmup {
void WorldBegan(UWorld* World) {
 if(!World || !World->IsGameWorld() || GUsingNullRHI || !World->GetGameViewport() || FParse::Param(FCommandLine::Get(),TEXT("EINoShaderWarmup")))return;
 // CL-614: the launcher's graphics check (EILauncherProbe) needs eight drawn frames within 90 s, and the warmup hides
 // the world for up to StartupBoundSeconds while pipelines precompile (slowly on the launcher's hidden desktop).
 // The check is a throwaway profile: its pipelines compile on first use and nothing it records is kept.
 {FString Probe;if(FParse::Value(FCommandLine::Get(),TEXT("EILauncherProbe="),Probe) && !Probe.IsEmpty())return;}
 Warm().Begin(World);
 // shader_warmup.gd _prepare_bird: every seat's field world (solo, the host's, a guest's client world) builds its
 // messenger bird under the cover, where its figure and pipelines cost nothing a player sees (AUD-2919832). The
 // menu and the Arena have no quests.
 if(!World->GetAuthGameMode<AEIMenuGameMode>() && !World->GetAuthGameMode<AEIArenaGameMode>())AEIQuestBird::Prepare(World);
 if(World->GetAuthGameMode<AEIArenaGameMode>()){
  GWarmStats.ArenaPendingBefore=int32(PipelineStateCache::NumActivePrecacheRequests());
  GWarmStats.ArenaMaterials=PrecacheArena();++GWarmStats.ArenaWorlds;
  GWarmStats.ArenaPendingAfter=int32(PipelineStateCache::NumActivePrecacheRequests());
  UE_LOG(LogTemp,Display,TEXT("EI warmup: Arena world precached %d materials; pending pipeline requests %d before, %d after"),
   GWarmStats.ArenaMaterials,GWarmStats.ArenaPendingBefore,GWarmStats.ArenaPendingAfter);
 }
}
bool Active() {return Warm().Active();}
void ReleaseZoneHold() {Warm().ReleaseZoneHold();}
void NoteFrame(float ElapsedSeconds,float Ms) {
 if(Ms<33.f)return;
 GTop.Add({ElapsedSeconds,Ms});
 GTop.Sort([](const FHitch& A,const FHitch& B){return A.Ms>B.Ms;});
 if(GTop.Num()>8)GTop.SetNum(8);
}
void Fields(FJsonObject& Out) {
 Out.SetBoolField(TEXT("warmup_active"),Active());
 Out.SetBoolField(TEXT("warmup_pso_precaching"),GWarmStats.bPrecaching);
 Out.SetNumberField(TEXT("warmup_worlds"),GWarmStats.Worlds);
 Out.SetNumberField(TEXT("warmup_cover_shown"),GWarmStats.Shown);
 Out.SetNumberField(TEXT("warmup_bundled_total"),GWarmStats.BundledTotal);
 Out.SetNumberField(TEXT("warmup_bundled_remaining"),int32(FShaderPipelineCache::NumPrecompilesRemaining()));
 Out.SetNumberField(TEXT("warmup_precache_peak"),GWarmStats.PeakPrecache);
 Out.SetNumberField(TEXT("warmup_arena_materials"),GWarmStats.ArenaMaterials);
 Out.SetNumberField(TEXT("warmup_arena_worlds"),GWarmStats.ArenaWorlds);
 Out.SetNumberField(TEXT("warmup_arena_pending_before"),GWarmStats.ArenaPendingBefore);
 Out.SetNumberField(TEXT("warmup_arena_pending_after"),GWarmStats.ArenaPendingAfter);
 Out.SetNumberField(TEXT("warmup_timeouts"),GWarmStats.Timeouts);
 Out.SetNumberField(TEXT("warmup_finish_draws"),GWarmStats.FinishDraws);
 Out.SetNumberField(TEXT("warmup_finish_ticks"),GWarmStats.FinishTicks);
 Out.SetNumberField(TEXT("warmup_finish_restarts"),GWarmStats.FinishRestarts);
 Out.SetBoolField(TEXT("warmup_tick_fallback"),GWarmStats.bTickFallback);
 Out.SetNumberField(TEXT("warmup_startup_ms"),GWarmStats.StartupMs);
 Out.SetNumberField(TEXT("warmup_last_ms"),GWarmStats.LastMs);
 Out.SetNumberField(TEXT("warmup_preloaded"),GPreloaded.Num());
 Out.SetNumberField(TEXT("warmup_preload_ms"),GPreloadMs);
 FString Top;for(const FHitch& H:GTop)Top+=FString::Printf(TEXT("%.0f ms at %.1f s; "),H.Ms,H.At);
 Out.SetStringField(TEXT("visible_hitch_top"),Top);
}
}
