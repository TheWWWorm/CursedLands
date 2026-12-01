#include "EIGrassRenderHistory.h"
#include "EIGrass.h"
#include "EIFormats_grass_history.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Misc/ScopeLock.h"
#include "RenderGraphBuilder.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "SceneView.h"
#include "TextureResource.h"
#include "UnrealClient.h"

namespace {
constexpr int32 SlotCurrentState=0, SlotPreviousState=1, SlotCurrentPressure=2, SlotPreviousPressure=3;
// Project-reserved per-view UserFlags bit. No project asset/volume/config uses
// bit30; other bits are preserved. Material PostVolumeUserFlagTest reads it as
// an integer bitmask in every shader frequency, including vertex/WPO.
constexpr int32 OwnerUserFlagMask=int32(1u<<30);
static_assert(sizeof(FLinearColor)==4*sizeof(float), "Grass state texture requires four32-bit channels");
struct FPacket {
    ei::grass_history::Frame Frame;
    uint64 Pressure=0;
    FIntPoint Size;
    bool bCameraCut=false;
    FLinearColor State[4];
    FTextureResource* Resources[4]={};
    FTextureResource* Live=nullptr;
    const FSceneInterface* Scene=nullptr;
    const FRenderTarget* Target=nullptr;
};
struct FStats {
    uint64 Latches=0, Commits=0, PressureCopies=0, StateUploads=0, StateUploadBytes=0, Duplicates=0;
    uint64 Frame=0, Tick=0, Pressure=0;
    uint64 CommittedFrame=0, CommittedTick=0;
    bool bReady=false, bRetired=false;
    FLinearColor State[4]={FLinearColor::Transparent,FLinearColor::Transparent,FLinearColor::Transparent,FLinearColor::Transparent};
#if WITH_DEV_AUTOMATION_TESTS
    FEIGrassStatePairFixtureCpu Cpu;
#endif
};

void Copy(FRHICommandListImmediate& Cmd,FRHITexture* Source,FRHITexture* Dest) {
    Cmd.Transition(FRHITransitionInfo(Source,ERHIAccess::SRVMask,ERHIAccess::CopySrc));
    Cmd.Transition(FRHITransitionInfo(Dest,ERHIAccess::SRVMask,ERHIAccess::CopyDest));
    Cmd.CopyTexture(Source,Dest,FRHICopyTextureInfo{});
    Cmd.Transition(FRHITransitionInfo(Source,ERHIAccess::CopySrc,ERHIAccess::SRVMask));
    Cmd.Transition(FRHITransitionInfo(Dest,ERHIAccess::CopyDest,ERHIAccess::SRVMask));
}

void UploadState(FRHICommandListImmediate& Cmd,FRHITexture* Texture,
    const ei::grass_history::State& Values,FStats& Stats) {
    static_assert(sizeof(ei::grass_history::State)==4*sizeof(FLinearColor),"State upload must contain fourfloat4 slots");
    Cmd.Transition(FRHITransitionInfo(Texture,ERHIAccess::SRVMask,ERHIAccess::CopyDest));
    TArray<float> Upload;
    Upload.Append(Values.data(),int32(Values.size()));
    Cmd.UpdateTexture2D(Texture,0,FUpdateTextureRegion2D(0,0,0,0,4,1),uint32(sizeof(ei::grass_history::State)),reinterpret_cast<const uint8*>(Upload.GetData()));
    ++Stats.StateUploads; Stats.StateUploadBytes+=sizeof(ei::grass_history::State);
    Cmd.Transition(FRHITransitionInfo(Texture,ERHIAccess::CopyDest,ERHIAccess::SRVMask));
    // Each upload owns its own immutable copy through RHI-thread execution;
    // never hand UpdateTexture2D a pointer into the rotating StatePair storage.
    // This is the public UTexture2D::UpdateTextureRegions lifetime pattern.
    Cmd.EnqueueLambda([Upload=MoveTemp(Upload)](FRHICommandList&){(void)Upload.Num();});
}
}

struct FEIGrassHistoryRenderState {
    FTextureRHIRef Texture[4];
    FTextureRHIRef Live;
    ei::grass_history::History History;
    ei::grass_history::StatePair StatePair;
    FIntPoint LastSize=FIntPoint::ZeroValue;
    bool bRetired=false;
    const FSceneInterface* Scene=nullptr;
    const FRenderTarget* Target=nullptr;
    mutable FCriticalSection StatsMutex;
    FStats Stats;

    void Latch(FRHICommandListImmediate& Cmd,const FPacket& Packet) {
        check(IsInRenderingThread());
        if(bRetired) return;
        // InitRHI commands precede this command. Resource pointers are used only
        // here; persistent leases are RHI refs, never UObject/resource pointers.
        bool bResourceChanged=false;
        for(int32 I=0;I<4;++I) {
            if(!Packet.Resources[I] || !Packet.Resources[I]->GetTexture2DRHI()) { FScopeLock Lock(&StatsMutex); Stats.bReady=false; return; }
            bResourceChanged |= Texture[I].GetReference()!=Packet.Resources[I]->GetTexture2DRHI();
        }
        FRHITexture* NewLive=Packet.Live ? Packet.Live->GetTexture2DRHI() : nullptr;
        if(Packet.Live && !NewLive) { FScopeLock Lock(&StatsMutex); Stats.bReady=false; return; }
        bResourceChanged |= Live.GetReference()!=NewLive;
        bResourceChanged |= (Scene && Scene!=Packet.Scene) || (Target && Target!=Packet.Target);
#if WITH_DEV_AUTOMATION_TESTS
        FEIGrassStatePairFixtureCpu Cpu;
        Cpu.IncomingTick=Packet.Frame.tick; Cpu.IncomingSceneFrame=Packet.Frame.scene;
        for(int32 I=0;I<4;++I) Cpu.Incoming[I]=Packet.State[I];
        // Observe the previous actual RT latch before begin, resets or Stats overwrite.
        {
            FScopeLock SnapshotLock(&StatsMutex);
            Cpu.bHasPreviousLatched=Stats.Latches>0;
            Cpu.PreviousLatchedTick=Stats.Tick; Cpu.PreviousLatchedSceneFrame=uint32(Stats.Frame);
            for(int32 I=0;I<4;++I) Cpu.PreviousLatched[I]=Stats.State[I];
        }
        Cpu.BeforeResourceReset={History.active.tick,History.active.scene,History.initialized,History.valid,History.committed};
        Cpu.bResourceChanged=bResourceChanged; Cpu.bCameraCut=Packet.bCameraCut;
        Cpu.bSizeChanged=LastSize!=Packet.Size;
        Cpu.bResetArgument=Packet.bCameraCut || LastSize!=Packet.Size;
#endif
        if(bResourceChanged) History=ei::grass_history::History{};
        for(int32 I=0;I<4;++I) {
            Texture[I]=Packet.Resources[I]->GetTexture2DRHI();
        }
        Live=NewLive;
#if WITH_DEV_AUTOMATION_TESTS
        Cpu.BeforeBegin={History.active.tick,History.active.scene,History.initialized,History.valid,History.committed};
#endif
        const auto Plan=History.begin(Packet.Frame,Packet.Pressure,Packet.bCameraCut || LastSize!=Packet.Size);
        FScopeLock Lock(&StatsMutex);
        if(!Plan.latch) { ++Stats.Duplicates; return; }
#if WITH_DEV_AUTOMATION_TESTS
        Cpu.bPlanLatch=Plan.latch; Cpu.bPlanSeedPrevious=Plan.seedPrevious;
        Cpu.bPlanPromoteState=Plan.promoteState; Cpu.bPlanPromotePressure=Plan.promotePressure;
        Cpu.bPlanUploadPressure=Plan.uploadPressure;
        Stats.Cpu=Cpu;
#endif
        // Material texture reads are external to RDG parameter declarations.
        // Mirror RDG's public initial cross-pipeline fence before overwriting
        // a snapshot: preceding async readers must join graphics as well.
        // This queues a GPU dependency, not a CPU flush/wait or global CVar.
        if(GSupportsEfficientAsyncCompute) Cmd.Transition({},ERHIPipeline::AsyncCompute,ERHIPipeline::Graphics);
        // History's existing Plan remains the only lifecycle authority. Retain
        // exact CPU packets and upload the tested pair to distinct textures;
        // do not promote fourfloat4 state through a GPU current->previous copy.
        ei::grass_history::State Input;
        FMemory::Memcpy(Input.data(),Packet.State,sizeof(Packet.State));
        StatePair.latch(Plan,Input);
        UploadState(Cmd,Texture[SlotPreviousState],StatePair.previous,Stats);
        UploadState(Cmd,Texture[SlotCurrentState],StatePair.current,Stats);
        if(Plan.promotePressure) { Copy(Cmd,Texture[SlotCurrentPressure],Texture[SlotPreviousPressure]); ++Stats.PressureCopies; }
        if(Plan.uploadPressure && Live.IsValid()) { Copy(Cmd,Live,Texture[SlotCurrentPressure]); ++Stats.PressureCopies; }
        if(Plan.seedPrevious) {
            Copy(Cmd,Texture[SlotCurrentPressure],Texture[SlotPreviousPressure]);
            ++Stats.PressureCopies;
        }
        LastSize=Packet.Size;
        Scene=Packet.Scene; Target=Packet.Target;
        ++Stats.Latches;
        Stats.Frame=Packet.Frame.scene; Stats.Tick=Packet.Frame.tick; Stats.Pressure=Packet.Pressure; Stats.bReady=true;
        for(int32 I=0;I<4;++I) Stats.State[I]=Packet.State[I];
    }
    void Complete(ei::grass_history::Frame Frame) {
        check(IsInRenderingThread());
        if(bRetired) return;
        if(History.complete(Frame)) { FScopeLock Lock(&StatsMutex); ++Stats.Commits; Stats.CommittedFrame=Frame.scene; Stats.CommittedTick=Frame.tick; }
    }
    void Retire() {
        check(IsInRenderingThread());
        bRetired=true;
        for(auto& Ref:Texture) Ref.SafeRelease();
        Live.SafeRelease();
        StatePair=ei::grass_history::StatePair{};
        FScopeLock Lock(&StatsMutex); Stats.bRetired=true; Stats.bReady=false;
    }
};

FEIGrassRenderHistory::FEIGrassRenderHistory(const FAutoRegister& AutoReg,AEIGrass* InOwner,
    UMaterialInstanceDynamic* InMaterial,UTexture2D* InPressure,const TArray<TObjectPtr<UTexture2D>>& InTextures)
    : FWorldSceneViewExtension(AutoReg,InOwner->GetWorld()),Owner(InOwner),Material(InMaterial),LivePressure(InPressure),
      RenderState(MakeShared<FEIGrassHistoryRenderState,ESPMode::ThreadSafe>()) {
    for(UTexture2D* Texture:InTextures) Textures.Add(Texture);
    WindCollection=LoadObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/EI/MPC_EIWind.MPC_EIWind"));
}

bool FEIGrassRenderHistory::IsActiveThisFrame_Internal(const FSceneViewExtensionContext& Context) const {
    check(IsInGameThread());
    const AEIGrass* Grass=Owner.Get();
    UWorld* HistoryWorld=Grass ? Grass->GetWorld() : nullptr;
    const UGameInstance* Game=HistoryWorld ? HistoryWorld->GetGameInstance() : nullptr;
    const UGameViewportClient* Viewport=Game ? Game->GetGameViewportClient() : nullptr;
    return !bStopped && HistoryWorld && (HistoryWorld->WorldType==EWorldType::Game || HistoryWorld->WorldType==EWorldType::PIE)
        && Viewport && Viewport->GetWorld()==HistoryWorld && Context.GetWorld()==HistoryWorld;
}

// SetupView runs inside LocalPlayer::CalcSceneView, BEFORE GameViewportClient
// marks the family main. Only identities already established there qualify
// this view-local tag; late render ownership is checked separately in Owns.
bool FEIGrassRenderHistory::OwnsViewportSetup(const FSceneViewFamily& Family) const {
    const AEIGrass* Grass=Owner.Get();
    UWorld* HistoryWorld=Grass ? Grass->GetWorld() : nullptr;
    const UGameInstance* Game=HistoryWorld ? HistoryWorld->GetGameInstance() : nullptr;
    const UGameViewportClient* Viewport=Game ? Game->GetGameViewportClient() : nullptr;
    if(bStopped || !HistoryWorld || !Viewport || Viewport->GetWorld()!=HistoryWorld || Family.Scene!=HistoryWorld->Scene
       || Family.RenderTarget!=Viewport->Viewport || !Family.EngineShowFlags.Rendering) return false;
    return true;
}

void FEIGrassRenderHistory::SetupView(FSceneViewFamily& Family,FSceneView& View) {
    check(IsInGameThread());
    // This extension is active for same-world auxiliary views so inherited
    // primary flags are cleared AFTER their final PP settings are resolved.
    // Changing this view-local tag never latches/commits/switches a texture.
    View.FinalPostProcessSettings.UserFlags &= ~OwnerUserFlagMask;
    if(OwnsViewportSetup(Family) && Material.IsValid() && WindCollection.IsValid()
       && !View.bIsSceneCapture && !View.bIsReflectionCapture && !View.bIsPlanarReflection) {
        View.FinalPostProcessSettings.UserFlags |= OwnerUserFlagMask;
    }
}

bool FEIGrassRenderHistory::Owns(const FSceneViewFamily& Family) const {
    if(!OwnsViewportSetup(Family) || !Family.bIsMainViewFamily || Family.Views.IsEmpty()) return false;
    for(const FSceneView* View:Family.Views) {
        if(!View || View->bIsSceneCapture || View->bIsReflectionCapture || View->bIsPlanarReflection) return false;
    }
    return true;
}

void FEIGrassRenderHistory::PostCreateSceneRenderer(const FSceneViewFamily& Family,ISceneRenderer*) {
    check(IsInGameThread());
    if(!Owns(Family) || Textures.Num()!=4 || !Material.IsValid() || !WindCollection.IsValid()) return;
    FPacket Packet;
    Packet.Frame={Family.FrameCounter,Family.FrameNumber};
    Packet.Pressure=uint64(Owner->PressureUpdates());
    Packet.Size=Family.RenderTarget->GetSizeXY();
    Packet.Scene=Family.Scene; Packet.Target=Family.RenderTarget;
    for(const FSceneView* View:Family.Views) Packet.bCameraCut |= View->bCameraCut;
    UWorld* HistoryWorld=Owner->GetWorld();
    Packet.State[0]=UKismetMaterialLibrary::GetVectorParameterValue(HistoryWorld,WindCollection.Get(),TEXT("WindState"));
    Packet.State[1]=UKismetMaterialLibrary::GetVectorParameterValue(HistoryWorld,WindCollection.Get(),TEXT("WindPhases"));
    // These are the exact values written by the actor at the existing Focus /
    // PressureFocus update points. Do not rely on unused legacy parameters
    // surviving uniform-expression pruning in the regenerated/cooked graph.
    Packet.State[2]=Owner->GrassHistoryFocus;
    Packet.State[3]=Owner->GrassHistoryPressureFocus;
    for(int32 I=0;I<4;++I) {
        if(!Textures[I].IsValid()) return;
        Packet.Resources[I]=Textures[I]->GetResource();
    }
    Packet.Live=LivePressure.IsValid() ? LivePressure->GetResource() : nullptr;
    // Public PostCreateSceneRenderer runs after actual familyFrameNumber is
    // assigned and BEFORE the corresponding scene-render command is queued.
    // Thus these external-material textures are updated outside the draw RDG;
    // no undeclared RDG texture read or pass-order assumption is introduced.
    const auto State=RenderState;
    ENQUEUE_RENDER_COMMAND(EIGrassLatchRenderedInputs)([State,Packet](FRHICommandListImmediate& Cmd){State->Latch(Cmd,Packet);});
}

void FEIGrassRenderHistory::PostRenderViewFamily_RenderThread(FRDGBuilder& GraphBuilder,FSceneViewFamily& Family) {
    // No UObject reads here. Only families whose GT callback actually queued
    // a latch can complete the matching ticket. Same-world auxiliary views
    // use SetupView only; these exact main-family guards exclude their graph.
    const auto State=RenderState;
    if(State->bRetired || Family.Scene!=State->Scene || Family.RenderTarget!=State->Target
       || !Family.bIsMainViewFamily || !Family.EngineShowFlags.Rendering || Family.Views.IsEmpty()) return;
    for(const FSceneView* View:Family.Views) {
        if(!View || View->bIsSceneCapture || View->bIsReflectionCapture || View->bIsPlanarReflection) return;
    }
    const ei::grass_history::Frame Frame{Family.FrameCounter,Family.FrameNumber};
    GraphBuilder.AddPostExecuteCallback([State,Frame](){State->Complete(Frame);});
}

void FEIGrassRenderHistory::Stop() {
    check(IsInGameThread());
    if(bStopped) return;
    bStopped=true;
    const auto State=RenderState;
    ENQUEUE_RENDER_COMMAND(EIGrassRetireHistory)([State](FRHICommandListImmediate&){State->Retire();});
}

#if WITH_DEV_AUTOMATION_TESTS
bool FEIGrassRenderHistory::ReadbackStatePairForFixture_RenderThread(const FSceneViewFamily& Family,
    FTextureRHIRef& Current,FTextureRHIRef& Previous,
    uint64& LatchTick,uint32& LatchSceneFrame,
    uint64& CommittedTick,uint32& CommittedSceneFrame,FEIGrassStatePairFixtureCpu& Cpu) const {
    check(IsInRenderingThread());
    Current.SafeRelease(); Previous.SafeRelease();
    LatchTick=CommittedTick=0; LatchSceneFrame=CommittedSceneFrame=0;
    Cpu=FEIGrassStatePairFixtureCpu{};
    if(!RenderState.IsValid()) return false;
    const auto& State=*RenderState;
    FScopeLock Lock(&State.StatsMutex);
    if(State.bRetired || State.Stats.bRetired || !State.Stats.bReady
       || Family.Scene!=State.Scene || Family.RenderTarget!=State.Target
       || !Family.bIsMainViewFamily || !Family.EngineShowFlags.Rendering || Family.Views.IsEmpty()
       || State.Stats.Tick!=Family.FrameCounter || State.Stats.Frame!=Family.FrameNumber) return false;
    for(const FSceneView* View:Family.Views) {
        if(!View || View->bIsSceneCapture || View->bIsReflectionCapture || View->bIsPlanarReflection) return false;
    }
    if(!State.Texture[SlotCurrentState].IsValid() || !State.Texture[SlotPreviousState].IsValid()
       || State.Texture[SlotCurrentState].GetReference()==State.Texture[SlotPreviousState].GetReference()) return false;
    const auto& C=State.Texture[SlotCurrentState]->GetDesc();
    const auto& P=State.Texture[SlotPreviousState]->GetDesc();
    if(C.Extent!=FIntPoint(4,1) || P.Extent!=FIntPoint(4,1)
       || C.Format!=PF_A32B32G32R32F || P.Format!=PF_A32B32G32R32F) return false;
    if(State.Stats.Cpu.IncomingTick!=Family.FrameCounter || State.Stats.Cpu.IncomingSceneFrame!=Family.FrameNumber) return false;
    Cpu=State.Stats.Cpu;
    Current=State.Texture[SlotCurrentState]; Previous=State.Texture[SlotPreviousState];
    LatchTick=State.Stats.Tick; LatchSceneFrame=uint32(State.Stats.Frame);
    CommittedTick=State.Stats.CommittedTick; CommittedSceneFrame=uint32(State.Stats.CommittedFrame);
    return true;
}
#endif

void FEIGrassRenderHistory::Fields(FJsonObject& Out) const {
    FScopeLock Lock(&RenderState->StatsMutex);
    const auto& S=RenderState->Stats;
    Out.SetBoolField(TEXT("grass_history_ready"),S.bReady);
    Out.SetBoolField(TEXT("grass_history_retired"),S.bRetired);
    Out.SetNumberField(TEXT("grass_history_latches"),double(S.Latches));
    Out.SetNumberField(TEXT("grass_history_commits"),double(S.Commits));
    Out.SetNumberField(TEXT("grass_history_pressure_copies"),double(S.PressureCopies));
    Out.SetNumberField(TEXT("grass_history_state_uploads"),double(S.StateUploads));
    Out.SetNumberField(TEXT("grass_history_state_upload_bytes"),double(S.StateUploadBytes));
    Out.SetNumberField(TEXT("grass_history_duplicates"),double(S.Duplicates));
    Out.SetNumberField(TEXT("grass_history_scene_frame"),double(S.Frame));
    Out.SetNumberField(TEXT("grass_history_engine_tick"),double(S.Tick));
    Out.SetNumberField(TEXT("grass_history_pressure_generation"),double(S.Pressure));
    Out.SetNumberField(TEXT("grass_history_committed_scene_frame"),double(S.CommittedFrame));
    Out.SetNumberField(TEXT("grass_history_committed_engine_tick"),double(S.CommittedTick));
    const TCHAR* Names[]={TEXT("grass_history_wind_state"),TEXT("grass_history_wind_phases"),TEXT("grass_history_focus"),TEXT("grass_history_pressure_focus")};
    for(int32 I=0;I<4;++I) {
        TArray<TSharedPtr<FJsonValue>> Values;
        for(float V:{S.State[I].R,S.State[I].G,S.State[I].B,S.State[I].A}) Values.Add(MakeShared<FJsonValueNumber>(double(V)));
        Out.SetArrayField(Names[I],Values);
    }
}
