// Actual primary-view GPU regression. Never used by ordinary Play/Benchmark.
#include "EIGrassVelocitySmoke.h"
#include "EIGrass.h"
#include "EIGrassRenderHistory.h"
#include "EIPTGrassMaterialDiagnostics.h"
#include "EIWindSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "EIUnrealConvert.h"
#include "EIFormats_grass.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/StaticMesh.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/HierarchicalInstancedStaticMeshComponent.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialParameterCollection.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "SceneViewExtension.h"
#include "UnrealClient.h"
#include "PostProcess/PostProcessMaterialInputs.h"
#include "RenderGraphBuilder.h"
#include "RenderGraphUtils.h"
#include "RHIGPUReadback.h"
#include "RenderingThread.h"
#include "RHICommandList.h"
#include "Misc/ScopeLock.h"
#include "Math/Float16Color.h"
#if WITH_EDITOR
#include "ShaderCompiler.h"
#endif
#include "HAL/IConsoleManager.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace {
const TCHAR* GrassVelocityCaseNames[]={TEXT("wind-a"),TEXT("wind-b"),TEXT("wind-b-steady1"),TEXT("wind-b-steady2"),TEXT("pressure-a"),TEXT("pressure-b"),TEXT("pressure-b-steady1"),TEXT("pressure-b-steady2")};
struct FSample {
 int32 Step=-1,Width=0,Height=0,VelocityFormat=0;uint32 Frame=0;uint64 FamilySerial=0,EngineTick=0,IssuedInputSerial=0,BoundInputSerial=0,IssuedAfterSubmission=0,BoundSubmission=0,BoundEngineTick=0;uint32 BoundSceneFrame=0;bool Lighting=false,Materials=false,PostProcessing=false;FMatrix View=FMatrix::Identity,Projection=FMatrix::Identity;
 TArray<uint8> Velocity,HDR,CurrentState,PreviousState;FEIGrassStatePairFixtureCpu Cpu;uint64 StateLatchTick=0,StateCommittedTick=0;uint32 StateLatchFrame=0,StateCommittedFrame=0;bool StatePair=false;FIntRect Bounds;FVector2D Tip=FVector2D::ZeroVector;int32 Covered=0,Moving=0;double MaxPixels=0,QuantizationPixels=0;FVector2D SumVelocity=FVector2D::ZeroVector;
};
struct FMailbox {
 FCriticalSection Lock;int32 Request=-1;uint64 Families=0,SubmittedFamilies=0,InputSerial=0,BoundInputSerial=0,IssuedAfterSubmission=0,BoundSubmission=0,TicketEngineTick=0,LastSubmittedEngineTick=MAX_uint64;uint32 TicketSceneFrame=0,LastSubmittedSceneFrame=MAX_uint32;bool TicketBound=false,Stop=false,Pending=false,Ready=false;FString Error;
 FSample Sample;TUniquePtr<FRHIGPUTextureReadback> Velocity=MakeUnique<FRHIGPUTextureReadback>(TEXT("EIGrassNativeVelocity"));
 TUniquePtr<FRHIGPUTextureReadback> HDR=MakeUnique<FRHIGPUTextureReadback>(TEXT("EIGrassNativePreTonemapHDR"));
 FPrimitiveComponentId Only;
 bool ReadStatePair=false;TUniquePtr<FRHIGPUTextureReadback> CurrentState,PreviousState;FTextureRHIRef CurrentStateLease,PreviousStateLease;
 TFunction<bool(const FSceneViewFamily&,FTextureRHIRef&,FTextureRHIRef&,uint64&,uint32&,uint64&,uint32&,FEIGrassStatePairFixtureCpu&)> StatePairLease;

};
// Common.ush2064..2131, SM5 gamma encoding. UNORM quantization is measured,
// not an arbitrary world/velocity epsilon. Clear0,0 is invalid, not motion.
double Decode(uint16 V){const double A=(double(V)-32767.0)/65535.0/(.499*.5);return .5*A*FMath::Abs(A);}
TArray<TSharedPtr<FJsonValue>> Pair(double X,double Y){return {MakeShared<FJsonValueNumber>(X),MakeShared<FJsonValueNumber>(Y)};}
void Save(const TSharedRef<FJsonObject>& J,const FString& Output){FString T;FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&T));FFileHelper::SaveStringToFile(T,*Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);}
class FVelocityExtension final : public FSceneViewExtensionBase {
 TWeakObjectPtr<UWorld> OwnerWorld;FSceneInterface* Scene;FRenderTarget* Target;TSharedRef<FMailbox,ESPMode::ThreadSafe> Box;
public:
 FVelocityExtension(const FAutoRegister& A,UWorld* W,FRenderTarget* T,TSharedRef<FMailbox,ESPMode::ThreadSafe> B):FSceneViewExtensionBase(A),OwnerWorld(W),Scene(W->Scene),Target(T),Box(B){}
 // LocalPlayer::CalcSceneView calls SetupView BEFORE GameViewportClient
 // marks its family main. Qualify its actual owner now; require the late
 // main-family flag unchanged at SubscribeToPostProcessingPass/raw capture.
 bool OwnsViewportSetup(const FSceneViewFamily& Family)const {
  const UWorld* World=OwnerWorld.Get();const UGameViewportClient* Viewport=GEngine?GEngine->GameViewport.Get():nullptr;
  return World && Viewport && Viewport->GetWorld()==World && World->Scene==Scene && Family.Scene==Scene && Viewport->Viewport==Target && Family.RenderTarget==Target && Family.EngineShowFlags.Rendering;
 }
 virtual void SetupView(FSceneViewFamily& Family,FSceneView& View)override {
  if(!OwnsViewportSetup(Family) || View.bIsSceneCapture || View.bIsReflectionCapture)return;
  TSet<FPrimitiveComponentId> Only;Only.Add(Box->Only);View.ShowOnlyPrimitives=MoveTemp(Only);View.AntiAliasingMethod=AAM_None;View.BackgroundColor=FLinearColor::Black;
  // Fixture-only unlit primary diagnostic: same production vertex/mask/WPO
  // shader, black clear and no unrelated geometry. No global CVar defaults.
  Family.EngineShowFlags.SetLighting(false);Family.EngineShowFlags.SetFog(false);Family.EngineShowFlags.SetAtmosphere(false);Family.EngineShowFlags.SetTemporalAA(false);
  // Keep velocity allocation genuinely requested with no temporal jitter.
  // The raw copy happens BeforeDOF, before this fixture-only motion-blur pass.
  Family.EngineShowFlags.SetMotionBlur(true);View.FinalPostProcessSettings.MotionBlurAmount=1;View.FinalPostProcessSettings.MotionBlurMax=5;
 }
 virtual void SubscribeToPostProcessingPass(EPostProcessingPass Pass,const FSceneView& View,FPostProcessingPassDelegateArray& Out,bool Enabled)override {
  if(Pass==EPostProcessingPass::BeforeDOF && View.Family && View.Family->Scene==Scene && View.Family->RenderTarget==Target && View.Family->bIsMainViewFamily && !View.bIsSceneCapture && !View.bIsReflectionCapture)
   Out.Add(FPostProcessingPassDelegate::CreateRaw(this,&FVelocityExtension::Capture));
 }
 // GT input changes and request issue precede this first actual submission.
 // Older queued RT families must not consume a newly issued request.
 virtual void PostCreateSceneRenderer(const FSceneViewFamily& Family,ISceneRenderer*)override {
  check(IsInGameThread());if(!OwnsViewportSetup(Family) || !Family.bIsMainViewFamily || Family.Views.IsEmpty())return;
  for(const FSceneView* V:Family.Views)if(!V || V->bIsSceneCapture || V->bIsReflectionCapture || V->bIsPlanarReflection)return;
  FScopeLock Guard(&Box->Lock);
  if(Box->LastSubmittedEngineTick==Family.FrameCounter && Box->LastSubmittedSceneFrame==Family.FrameNumber)return;
  Box->LastSubmittedEngineTick=Family.FrameCounter;Box->LastSubmittedSceneFrame=Family.FrameNumber;++Box->SubmittedFamilies;
  if(!Box->Stop && Box->Request>=0 && !Box->TicketBound){
   Box->TicketBound=true;Box->BoundInputSerial=Box->InputSerial;Box->BoundSubmission=Box->SubmittedFamilies;Box->TicketEngineTick=Family.FrameCounter;Box->TicketSceneFrame=Family.FrameNumber;
  }
 }
 FScreenPassTexture Capture(FRDGBuilder& Graph,const FSceneView& View,const FPostProcessMaterialInputs& Inputs){
  FScopeLock Guard(&Box->Lock);++Box->Families;
  if(Box->Pending && Box->Velocity->IsReady() && Box->HDR->IsReady() && (!Box->ReadStatePair || (Box->CurrentState->IsReady() && Box->PreviousState->IsReady()))){
   auto& S=Box->Sample;int32 Pitch=0,H=0;const uint8* Raw=static_cast<const uint8*>(Box->Velocity->Lock(Pitch,&H));
   if(!Raw || Pitch<S.Width || H<S.Height)Box->Error=TEXT("velocity_readback_pitch_or_lock");
   else {const int32 Bpp=S.VelocityFormat==PF_G16R16?4:8;S.Velocity.SetNumUninitialized(S.Width*S.Height*Bpp);for(int32 Y=0;Y<S.Height;++Y)FMemory::Memcpy(S.Velocity.GetData()+Y*S.Width*Bpp,Raw+Y*Pitch*Bpp,S.Width*Bpp);}if(Raw)Box->Velocity->Unlock();
   Raw=static_cast<const uint8*>(Box->HDR->Lock(Pitch,&H));if(!Raw || Pitch<S.Width || H<S.Height)Box->Error=TEXT("hdr_readback_pitch_or_lock");
   else {S.HDR.SetNumUninitialized(S.Width*S.Height*8);for(int32 Y=0;Y<S.Height;++Y)FMemory::Memcpy(S.HDR.GetData()+Y*S.Width*8,Raw+Y*Pitch*8,S.Width*8);}if(Raw)Box->HDR->Unlock();
   if(Box->ReadStatePair){
    const auto ReadState=[&](FRHIGPUTextureReadback* Readback,TArray<uint8>& Bytes){int32 StatePitch=0,StateHeight=0;const uint8* StateRaw=static_cast<const uint8*>(Readback->Lock(StatePitch,&StateHeight));if(!StateRaw || StatePitch<4 || StateHeight<1)Box->Error=TEXT("state_pair_readback_pitch_or_lock");else{Bytes.SetNumUninitialized(64);FMemory::Memcpy(Bytes.GetData(),StateRaw,64);}if(StateRaw)Readback->Unlock();};
    ReadState(Box->CurrentState.Get(),S.CurrentState);ReadState(Box->PreviousState.Get(),S.PreviousState);
   }
   Box->Pending=false;Box->Ready=true;
  }
  if(!Box->Stop && !Box->Pending && !Box->Ready && Box->Request>=0 && Box->TicketBound && Box->BoundInputSerial==Box->InputSerial && View.Family->FrameCounter==Box->TicketEngineTick && View.Family->FrameNumber==Box->TicketSceneFrame){
   const auto VS=Inputs.GetInput(EPostProcessMaterialInput::Velocity);const auto HS=Inputs.GetInput(EPostProcessMaterialInput::SceneColor);
   if(!VS.IsValid() || !HS.IsValid() || VS.ViewRect!=HS.ViewRect || VS.ViewRect.Width()<256 || VS.ViewRect.Height()<256 || VS.ViewRect.Area()>1024*1024)Box->Error=TEXT("velocity_or_hdr_missing_dummy_or_viewrect");
   else {
    FScreenPassTexture V=FScreenPassTexture::CopyFromSlice(Graph,VS),H=FScreenPassTexture::CopyFromSlice(Graph,HS);const auto F=V.Texture->Desc.Format;
    if((F!=PF_G16R16 && F!=PF_A16B16G16R16) || H.Texture->Desc.Format!=PF_FloatRGBA)Box->Error=TEXT("unsupported_actual_velocity_or_hdr_format");
    else {
     FTextureRHIRef Current,Previous;uint64 LatchTick=0,CommittedTick=0;uint32 LatchFrame=0,CommittedFrame=0;FEIGrassStatePairFixtureCpu Cpu;
     if(Box->ReadStatePair){
      if(!Box->StatePairLease || !Box->StatePairLease(*View.Family,Current,Previous,LatchTick,LatchFrame,CommittedTick,CommittedFrame,Cpu) || !Current.IsValid() || !Previous.IsValid() || Current==Previous || Current->GetDesc().Format!=PF_A32B32G32R32F || Previous->GetDesc().Format!=PF_A32B32G32R32F || Current->GetDesc().Extent!=FIntPoint(4,1) || Previous->GetDesc().Extent!=FIntPoint(4,1) || LatchTick!=View.Family->FrameCounter || LatchFrame!=View.Family->FrameNumber || Cpu.IncomingTick!=LatchTick || Cpu.IncomingSceneFrame!=LatchFrame){Box->Error=TEXT("state_pair_not_distinct_actual_current_family_4x1_rgba32f");return Inputs.ReturnUntouchedSceneColorForPostProcessing(Graph);}
     }
     auto& S=Box->Sample;S=FSample();S.Step=Box->Request;S.Frame=View.Family->FrameNumber;S.EngineTick=View.Family->FrameCounter;S.IssuedInputSerial=Box->InputSerial;S.BoundInputSerial=Box->BoundInputSerial;S.IssuedAfterSubmission=Box->IssuedAfterSubmission;S.BoundSubmission=Box->BoundSubmission;S.BoundEngineTick=Box->TicketEngineTick;S.BoundSceneFrame=Box->TicketSceneFrame;S.FamilySerial=Box->Families;S.Lighting=View.Family->EngineShowFlags.Lighting;S.Materials=View.Family->EngineShowFlags.Materials;S.PostProcessing=View.Family->EngineShowFlags.PostProcessing;S.Width=VS.ViewRect.Width();S.Height=VS.ViewRect.Height();S.VelocityFormat=F;S.View=View.ViewMatrices.GetWorldToView();S.Projection=View.ViewMatrices.GetViewToClipNoAA();
     AddEnqueueCopyPass(Graph,Box->Velocity.Get(),V.Texture,FResolveRect(V.ViewRect));AddEnqueueCopyPass(Graph,Box->HDR.Get(),H.Texture,FResolveRect(H.ViewRect));
     if(Box->ReadStatePair){
      Box->CurrentStateLease=Current;Box->PreviousStateLease=Previous;S.StatePair=true;S.Cpu=Cpu;S.StateLatchTick=LatchTick;S.StateLatchFrame=LatchFrame;S.StateCommittedTick=CommittedTick;S.StateCommittedFrame=CommittedFrame;
      auto C=RegisterExternalTexture(Graph,Current.GetReference(),TEXT("EIGrassActualCurrentState"));auto P=RegisterExternalTexture(Graph,Previous.GetReference(),TEXT("EIGrassActualPreviousState"));
      AddEnqueueCopyPass(Graph,Box->CurrentState.Get(),C,FResolveRect(0,0,4,1));AddEnqueueCopyPass(Graph,Box->PreviousState.Get(),P,FResolveRect(0,0,4,1));
     }
     Box->Pending=true;Box->Request=-1;
    }
   }
  }
  return Inputs.ReturnUntouchedSceneColorForPostProcessing(Graph);
 }
};
bool Analyse(FSample& S,FString& Why){
 const int32 Bpp=S.VelocityFormat==PF_G16R16?4:8;if(S.HDR.Num()!=S.Width*S.Height*8 || S.Velocity.Num()!=S.Width*S.Height*Bpp){Why=TEXT("copied_payload_size_mismatch");return false;}
 S.Bounds=FIntRect(S.Width,S.Height,0,0);int32 Top=MAX_int32,TopN=0;double TopX=0;
 // Two UNORM least-significant steps around encoded zero, including the SM5
 // gamma decode and ACTUAL raw velocity buffer size (not display resolution).
 S.QuantizationPixels=FMath::Sqrt(2.0)*FMath::Abs(Decode(32769))*FMath::Max(S.Width,S.Height)*.5;
 for(int32 Y=0;Y<S.Height;++Y)for(int32 X=0;X<S.Width;++X){const auto* C=reinterpret_cast<const FFloat16Color*>(S.HDR.GetData()+(Y*S.Width+X)*8);const float R=C->R.GetFloat(),G=C->G.GetFloat(),B=C->B.GetFloat();if(!FMath::IsFinite(R+G+B)){Why=TEXT("nonfinite_scene_linear_rgb");return false;}if(R<=0 && G<=0 && B<=0)continue;
  ++S.Covered;S.Bounds.Min.X=FMath::Min(S.Bounds.Min.X,X);S.Bounds.Min.Y=FMath::Min(S.Bounds.Min.Y,Y);S.Bounds.Max.X=FMath::Max(S.Bounds.Max.X,X+1);S.Bounds.Max.Y=FMath::Max(S.Bounds.Max.Y,Y+1);if(Y<Top){Top=Y;TopX=X;TopN=1;}else if(Y==Top){TopX+=X;++TopN;}
  const auto* V=reinterpret_cast<const uint16*>(S.Velocity.GetData()+(Y*S.Width+X)*Bpp);if(V[0]==0 && V[1]==0)continue;const FVector2D P(Decode(V[0])*S.Width*.5,-Decode(V[1])*S.Height*.5);const double L=P.Size();S.MaxPixels=FMath::Max(S.MaxPixels,L);if(L>S.QuantizationPixels){++S.Moving;S.SumVelocity+=P;}
 }
 if(TopN)S.Tip=FVector2D(TopX/TopN,Top);
 if(S.Covered<=64){Why=TEXT("covered_pixels_not_above64");return false;}
 if(S.Bounds.Width()<=4){Why=TEXT("projected_width_not_above4");return false;}
 if(S.Bounds.Height()<=8){Why=TEXT("projected_height_not_above8");return false;}return true;
}
}

struct FEIGrassTemporalVelocityFixture {
 TWeakObjectPtr<AEIGrass> Grass;TWeakObjectPtr<UHierarchicalInstancedStaticMeshComponent> HISM;TWeakObjectPtr<ACameraActor> Camera;
 TStrongObjectPtr<UMaterialParameterCollection> Wind;TSharedRef<FMailbox,ESPMode::ThreadSafe> Box=MakeShared<FMailbox,ESPMode::ThreadSafe>();TSharedPtr<FVelocityExtension,ESPMode::ThreadSafe> Extension;
 TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> Rows;TArray<FSample> Samples;TArray<FString> Failures;FString Output,Error;double Started=FPlatformTime::Seconds();int32 Step=0;uint64 WarmUntil=0;bool Initialised=false,Finished=false;
 FLinearColor SavedWind,SavedPhases;FTransform StaticTransform,StaticInstance;
 uint64 Families(){FScopeLock Guard(&Box->Lock);return Box->Families;}
 void Pressure(bool Pressed){auto* G=Grass.Get();TArray<uint8> Bytes;Bytes.SetNumUninitialized(128*128*4);for(int32 I=0;I<128*128;++I){Bytes[I*4]=Pressed?255:128;Bytes[I*4+1]=128;Bytes[I*4+2]=Pressed?255:0;Bytes[I*4+3]=255;}
  auto* Data=static_cast<uint8*>(FMemory::Malloc(Bytes.Num()));FMemory::Memcpy(Data,Bytes.GetData(),Bytes.Num());auto* Region=new FUpdateTextureRegion2D(0,0,0,0,128,128);G->PressureTexture->UpdateTextureRegions(0,1,Region,512,4,Data,[](uint8* P,const FUpdateTextureRegion2D* R){FMemory::Free(P);delete R;});++G->Pressure.updates;
 }
 void WindState(float Strength,float Phase){UKismetMaterialLibrary::SetVectorParameterValue(Grass.Get(),Wind.Get(),TEXT("WindState"),FLinearColor(1.0f,0.0f,Strength,0.1f));UKismetMaterialLibrary::SetVectorParameterValue(Grass.Get(),Wind.Get(),TEXT("WindPhases"),FLinearColor(Phase,Phase,0,0));}
 bool Setup(UWorld* W){
  auto* PC=W->GetFirstPlayerController();if(!PC || !GEngine || !GEngine->GameViewport || !GEngine->GameViewport->Viewport)return false;
  if(auto* WindSystem=UEIWindSubsystem::Get(W);WindSystem && WindSystem->IsRunning()){Error=TEXT("fixture_unexpected_live_wind_producer");return false;}FParse::Value(FCommandLine::Get(),TEXT("EIGrassVelocityReport="),Output);if(Output.IsEmpty()){Error=TEXT("explicit_output_required");return false;}
  auto* Pass=IConsoleManager::Get().FindConsoleVariable(TEXT("r.VelocityOutputPass"));auto* Enabled=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Velocity.EnableVertexDeformation"));auto* Forced=IConsoleManager::Get().FindConsoleVariable(TEXT("r.Velocity.ForceOutput"));
  if(!Pass || !Enabled || !Forced || !(Forced->GetInt()!=0 || Enabled->GetInt()==1 || (Enabled->GetInt()==2 && Pass->GetInt()!=2))){Error=TEXT("static_vertex_velocity_disabled_by_actual_renderer_policy");return false;}
  auto* G=W->SpawnActor<AEIGrass>();Grass=G;G->SetActorTickEnabled(false);G->GetRootComponent()->SetMobility(EComponentMobility::Static);auto* Base=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EI/M_EIGrass.M_EIGrass"));if(!Base){Error=TEXT("actual_production_material_missing");return false;}
  G->GrassHistoryFocus=FLinearColor(0,0,0,0);G->GrassHistoryPressureFocus=FLinearColor(0,0,0,0);G->Material=UMaterialInstanceDynamic::Create(Base,G);G->Material->SetVectorParameterValue(TEXT("Focus"),FLinearColor(0,0,0,0));G->Material->SetVectorParameterValue(TEXT("PressureFocus"),FLinearColor(0,0,0,0));
  Wind.Reset(LoadObject<UMaterialParameterCollection>(nullptr,TEXT("/Game/EI/MPC_EIWind.MPC_EIWind")));if(!Wind){Error=TEXT("actual_wind_collection_missing");return false;}
  SavedWind=UKismetMaterialLibrary::GetVectorParameterValue(G,Wind.Get(),TEXT("WindState"));SavedPhases=UKismetMaterialLibrary::GetVectorParameterValue(G,Wind.Get(),TEXT("WindPhases"));
  G->PressureTexture=UTexture2D::CreateTransient(128,128,PF_R8G8B8A8);G->PressureTexture->SRGB=false;G->PressureTexture->Filter=TF_Bilinear;G->PressureTexture->AddressX=TA_Wrap;G->PressureTexture->AddressY=TA_Wrap;G->PressureTexture->CompressionSettings=TC_VectorDisplacementmap;G->PressureTexture->UpdateResource();G->Material->SetTextureParameterValue(TEXT("Pressure"),G->PressureTexture);Pressure(false);WindState(10,0);G->SetupTemporalHistory();
  Box->ReadStatePair=FParse::Param(FCommandLine::Get(),TEXT("EIGrassVelocityStatePair"));Report->SetBoolField(TEXT("gpu_state_pair_requested"),Box->ReadStatePair);
  if(Box->ReadStatePair){
   const auto History=G->GrassRenderHistory;if(!History){Error=TEXT("state_pair_requires_bound_actual_history");return false;}
   Box->CurrentState=MakeUnique<FRHIGPUTextureReadback>(TEXT("EIGrassActualCurrentState"));Box->PreviousState=MakeUnique<FRHIGPUTextureReadback>(TEXT("EIGrassActualPreviousState"));
   Box->StatePairLease=[History](const FSceneViewFamily& Family,FTextureRHIRef& Current,FTextureRHIRef& Previous,uint64& LatchTick,uint32& LatchFrame,uint64& CommittedTick,uint32& CommittedFrame,FEIGrassStatePairFixtureCpu& Cpu){return History->ReadbackStatePairForFixture_RenderThread(Family,Current,Previous,LatchTick,LatchFrame,CommittedTick,CommittedFrame,Cpu);};
  }

  const auto Mesh=ei::grass::bladeMesh(true);std::vector<ei::Color> Colors;for(float S:Mesh.shade)Colors.push_back({S,S,S,1});EIUnreal::FMeshInput In;In.Positions=&Mesh.positions;In.Normals=&Mesh.normals;In.UV=&Mesh.uv;In.Indices=&Mesh.indices;In.Colors=&Colors;G->NearMesh=EIUnreal::BuildMesh(G,In,G->Material,false);if(!G->NearMesh){Error=TEXT("actual_near_mesh_failed");return false;}
  auto* H=NewObject<UHierarchicalInstancedStaticMeshComponent>(G);HISM=H;G->AddInstanceComponent(H);H->SetupAttachment(G->GetRootComponent());H->SetMobility(EComponentMobility::Static);H->SetStaticMesh(G->NearMesh);H->SetMaterial(0,G->Material);H->NumCustomDataFloats=7;H->SetCollisionEnabled(ECollisionEnabled::NoCollision);H->SetCanEverAffectNavigation(false);H->RegisterComponent();H->AddInstance(FTransform(FRotator::ZeroRotator,FVector::ZeroVector,FVector(.7,.7,.6)));const float Custom[]={.2f,.8f,.2f,.37f,14,.08f,1};H->SetCustomData(0,MakeArrayView(Custom),true);StaticTransform=H->GetComponentTransform();if(!H->GetInstanceTransform(0,StaticInstance,true)){Error=TEXT("actual_instance_transform_missing");return false;}
  auto* C=W->SpawnActor<ACameraActor>(FVector(0,-250,80),(FVector(0,0,25)-FVector(0,-250,80)).Rotation());Camera=C;C->GetCameraComponent()->ProjectionMode=ECameraProjectionMode::Orthographic;C->GetCameraComponent()->OrthoWidth=180;C->GetCameraComponent()->bConstrainAspectRatio=false;PC->SetViewTarget(C);PC->bShowMouseCursor=true;FInputModeUIOnly Input;Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);PC->SetInputMode(Input);
  const bool NoCapture=GEngine->GameViewport->GetMouseCaptureMode()==EMouseCaptureMode::NoCapture,NoLock=GEngine->GameViewport->GetMouseLockMode()==EMouseLockMode::DoNotLock;
  Report->SetBoolField(TEXT("cursor_visible"),PC->bShowMouseCursor);Report->SetBoolField(TEXT("mouse_capture_none"),NoCapture);Report->SetBoolField(TEXT("mouse_lock_none"),NoLock);
  if(!PC->bShowMouseCursor || !NoCapture || !NoLock){Error=TEXT("fixture_cursor_not_free");return false;}
  Box->Only=H->GetPrimitiveSceneId();Extension=FSceneViewExtensions::NewExtension<FVelocityExtension>(W,GEngine->GameViewport->Viewport,Box);WarmUntil=Families()+4;Initialised=true;
  Report->SetStringField(TEXT("scope"),TEXT("actual main-view isolated static production nearHISM, unlit HDR silhouette and raw velocity; not RR colour-quality/performance acceptance"));Report->SetStringField(TEXT("material"),Base->GetPathName());Report->SetBoolField(TEXT("static_hism"),H->Mobility==EComponentMobility::Static);Report->SetNumberField(TEXT("instances"),H->GetInstanceCount());
  for(const TCHAR* N:{TEXT("r.VelocityOutputPass"),TEXT("r.Velocity.EnableVertexDeformation"),TEXT("r.Velocity.ForceOutput"),TEXT("r.MotionBlurQuality")}){auto* V=IConsoleManager::Get().FindConsoleVariable(N);Report->SetNumberField(N,V?V->GetInt():-999);}return true;
 }
 void Apply(){if(Step==1)WindState(10,PI*.5);if(Step==4){WindState(0,0);Pressure(false);WarmUntil=Families()+4;}if(Step==5)Pressure(true);}
 void ArmCurrentInput(){
  check(IsInGameThread());FScopeLock Guard(&Box->Lock);
  check(Box->Request<0 && !Box->Pending && !Box->Ready);
  ++Box->InputSerial;Box->IssuedAfterSubmission=Box->SubmittedFamilies;Box->TicketBound=false;Box->Request=Step;
 }
 void CaptureTicketFields(const FSample& S,const TSharedRef<FJsonObject>& J){
  J->SetNumberField(TEXT("issued_input_serial"),double(S.IssuedInputSerial));J->SetNumberField(TEXT("bound_input_serial"),double(S.BoundInputSerial));
  J->SetNumberField(TEXT("issued_after_submission_ordinal"),double(S.IssuedAfterSubmission));J->SetNumberField(TEXT("bound_submission_ordinal"),double(S.BoundSubmission));
  J->SetNumberField(TEXT("bound_family_engine_tick"),double(S.BoundEngineTick));J->SetNumberField(TEXT("bound_family_scene_frame"),double(S.BoundSceneFrame));J->SetNumberField(TEXT("captured_family_engine_tick"),double(S.EngineTick));
 }
 void StatePairFields(const FSample& S,const TSharedRef<FJsonObject>& J,bool WriteRaw=false){
  J->SetBoolField(TEXT("gpu_state_pair_copied"),S.StatePair);if(!S.StatePair)return;
  const FString Prefix=FPaths::ChangeExtension(Output,TEXT(""))+TEXT(".")+GrassVelocityCaseNames[S.Step];const FString C=Prefix+TEXT(".current-state.rgba32f"),P=Prefix+TEXT(".previous-state.rgba32f");
  J->SetNumberField(TEXT("state_pair_latched_engine_tick"),double(S.StateLatchTick));J->SetNumberField(TEXT("state_pair_latched_scene_frame"),double(S.StateLatchFrame));J->SetNumberField(TEXT("state_pair_committed_engine_tick"),double(S.StateCommittedTick));J->SetNumberField(TEXT("state_pair_committed_scene_frame"),double(S.StateCommittedFrame));
  J->SetStringField(TEXT("state_pair_storage"),TEXT("4x1-rgba32f-raw-current-and-previous"));J->SetNumberField(TEXT("state_pair_width"),4);J->SetNumberField(TEXT("state_pair_height"),1);J->SetBoolField(TEXT("state_pair_distinct_rhi_resources"),true);
  J->SetStringField(TEXT("raw_current_state"),C);J->SetStringField(TEXT("raw_previous_state"),P);
  auto CPU=MakeShared<FJsonObject>();const auto& D=S.Cpu;
  CPU->SetNumberField(TEXT("incoming_engine_tick"),double(D.IncomingTick));CPU->SetNumberField(TEXT("incoming_scene_frame"),double(D.IncomingSceneFrame));CPU->SetBoolField(TEXT("has_previous_latched"),D.bHasPreviousLatched);CPU->SetNumberField(TEXT("previous_latched_engine_tick"),double(D.PreviousLatchedTick));CPU->SetNumberField(TEXT("previous_latched_scene_frame"),double(D.PreviousLatchedSceneFrame));
  const auto HistoryFields=[](const FEIGrassStatePairFixtureCpu::FHistory& H){auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("engine_tick"),double(H.Tick));V->SetNumberField(TEXT("scene_frame"),double(H.SceneFrame));V->SetBoolField(TEXT("initialized"),H.bInitialized);V->SetBoolField(TEXT("valid"),H.bValid);V->SetBoolField(TEXT("committed"),H.bCommitted);return V;};
  CPU->SetObjectField(TEXT("before_resource_reset"),HistoryFields(D.BeforeResourceReset));CPU->SetObjectField(TEXT("before_begin"),HistoryFields(D.BeforeBegin));
  CPU->SetBoolField(TEXT("resource_changed"),D.bResourceChanged);CPU->SetBoolField(TEXT("camera_cut"),D.bCameraCut);CPU->SetBoolField(TEXT("size_changed"),D.bSizeChanged);CPU->SetBoolField(TEXT("reset_argument"),D.bResetArgument);CPU->SetBoolField(TEXT("plan_latch"),D.bPlanLatch);CPU->SetBoolField(TEXT("plan_seed_previous"),D.bPlanSeedPrevious);CPU->SetBoolField(TEXT("plan_promote_state"),D.bPlanPromoteState);CPU->SetBoolField(TEXT("plan_promote_pressure"),D.bPlanPromotePressure);CPU->SetBoolField(TEXT("plan_upload_pressure"),D.bPlanUploadPressure);
  const FString I=Prefix+TEXT(".incoming-cpu-state.rgba32f"),L=Prefix+TEXT(".previous-latched-cpu-state.rgba32f");CPU->SetStringField(TEXT("raw_incoming_state"),I);CPU->SetStringField(TEXT("raw_previous_latched_state"),L);CPU->SetStringField(TEXT("storage"),TEXT("4x1-rgba32f-cpu-packet-state"));J->SetObjectField(TEXT("cpu_latch"),CPU);
  if(WriteRaw){TArray<uint8> Incoming,Previous;Incoming.Append(reinterpret_cast<const uint8*>(D.Incoming),64);Previous.Append(reinterpret_cast<const uint8*>(D.PreviousLatched),64);if(!FFileHelper::SaveArrayToFile(Incoming,*I) || !FFileHelper::SaveArrayToFile(Previous,*L))Error=TEXT("raw_cpu_latch_state_write_failed");}

  if(WriteRaw && (S.CurrentState.Num()!=64 || S.PreviousState.Num()!=64 || !FFileHelper::SaveArrayToFile(S.CurrentState,*C) || !FFileHelper::SaveArrayToFile(S.PreviousState,*P)))Error=TEXT("raw_gpu_state_pair_write_failed");
 }
 TSharedRef<FJsonObject> RetainRawSample(const FSample& S){
  auto J=MakeShared<FJsonObject>();CaptureTicketFields(S,J);StatePairFields(S,J,true);J->SetNumberField(TEXT("captured_family_serial"),double(S.FamilySerial));J->SetNumberField(TEXT("readback_accept_family_serial"),double(Families()));J->SetNumberField(TEXT("warm_until_family_serial"),double(WarmUntil));J->SetBoolField(TEXT("capture_predates_rearmed_warmup"),S.FamilySerial<WarmUntil);J->SetBoolField(TEXT("captured_lighting"),S.Lighting);J->SetBoolField(TEXT("captured_materials"),S.Materials);J->SetBoolField(TEXT("captured_postprocessing"),S.PostProcessing);J->SetStringField(TEXT("phase"),GrassVelocityCaseNames[S.Step]);J->SetNumberField(TEXT("render_frame"),S.Frame);J->SetNumberField(TEXT("width"),S.Width);J->SetNumberField(TEXT("height"),S.Height);J->SetNumberField(TEXT("velocity_format"),S.VelocityFormat);J->SetNumberField(TEXT("velocity_channels"),S.VelocityFormat==PF_G16R16?2:4);J->SetNumberField(TEXT("velocity_payload_bytes"),S.Velocity.Num());J->SetNumberField(TEXT("hdr_payload_bytes"),S.HDR.Num());J->SetStringField(TEXT("hdr_storage"),TEXT("rgba16f-scene-linear-pre-tonemap"));J->SetStringField(TEXT("velocity_storage"),TEXT("unorm16-sm5-gamma"));
  TArray<TSharedPtr<FJsonValue>> View,Projection;for(int32 R=0;R<4;++R)for(int32 C=0;C<4;++C){View.Add(MakeShared<FJsonValueNumber>(S.View.M[R][C]));Projection.Add(MakeShared<FJsonValueNumber>(S.Projection.M[R][C]));}J->SetArrayField(TEXT("actual_world_to_view"),View);J->SetArrayField(TEXT("actual_projection_noaa"),Projection);
  const FString Prefix=FPaths::ChangeExtension(Output,TEXT(""))+TEXT(".")+GrassVelocityCaseNames[S.Step];const FString V=Prefix+TEXT(".velocity.u16"),H=Prefix+TEXT(".scene-linear.f16");
  const bool WroteV=FFileHelper::SaveArrayToFile(S.Velocity,*V),WroteH=FFileHelper::SaveArrayToFile(S.HDR,*H);J->SetStringField(TEXT("raw_velocity"),V);J->SetStringField(TEXT("raw_hdr"),H);J->SetBoolField(TEXT("raw_velocity_saved"),WroteV);J->SetBoolField(TEXT("raw_hdr_saved"),WroteH);
  if(auto* Mesh=HISM.Get()){
   J->SetBoolField(TEXT("component_registered"),Mesh->IsRegistered());J->SetBoolField(TEXT("render_state_created"),Mesh->IsRenderStateCreated());J->SetBoolField(TEXT("primitive_scene_id_valid"),Mesh->GetPrimitiveSceneId().IsValid());J->SetBoolField(TEXT("show_only_id_matches_component"),Mesh->GetPrimitiveSceneId()==Box->Only);J->SetNumberField(TEXT("instance_count"),Mesh->GetInstanceCount());J->SetNumberField(TEXT("custom_data_channels"),Mesh->NumCustomDataFloats);
   TArray<TSharedPtr<FJsonValue>> Custom;for(float Value:Mesh->PerInstanceSMCustomData)Custom.Add(MakeShared<FJsonValueNumber>(Value));J->SetArrayField(TEXT("actual_cpu_custom_data"),Custom);J->SetBoolField(TEXT("gpu_custom_data_binding_observed"),false);
   const FBox Bounds=Mesh->Bounds.GetBox();J->SetBoolField(TEXT("cpu_component_bounds_valid"),Bounds.IsValid!=0);J->SetArrayField(TEXT("cpu_component_bounds_min"),{MakeShared<FJsonValueNumber>(Bounds.Min.X),MakeShared<FJsonValueNumber>(Bounds.Min.Y),MakeShared<FJsonValueNumber>(Bounds.Min.Z)});J->SetArrayField(TEXT("cpu_component_bounds_max"),{MakeShared<FJsonValueNumber>(Bounds.Max.X),MakeShared<FJsonValueNumber>(Bounds.Max.Y),MakeShared<FJsonValueNumber>(Bounds.Max.Z)});
   FTransform Instance;if(Mesh->GetInstanceTransform(0,Instance,true)){TArray<TSharedPtr<FJsonValue>> Matrix;const FMatrix M=Instance.ToMatrixWithScale();for(int32 R=0;R<4;++R)for(int32 C=0;C<4;++C)Matrix.Add(MakeShared<FJsonValueNumber>(M.M[R][C]));J->SetArrayField(TEXT("actual_instance_world_matrix"),Matrix);}
   if(Mesh->GetStaticMesh())J->SetStringField(TEXT("mesh"),Mesh->GetStaticMesh()->GetPathName());
  }
  if(auto* C=Camera.Get()){auto* CameraComponent=C->GetCameraComponent();J->SetNumberField(TEXT("camera_projection_mode"),int32(CameraComponent->ProjectionMode));J->SetNumberField(TEXT("camera_ortho_width"),CameraComponent->OrthoWidth);J->SetBoolField(TEXT("camera_auto_ortho_planes"),CameraComponent->bAutoCalculateOrthoPlanes);J->SetNumberField(TEXT("camera_near_setting"),CameraComponent->OrthoNearClipPlane);J->SetNumberField(TEXT("camera_far_setting"),CameraComponent->OrthoFarClipPlane);}
  // Existing helper: actual GTresource/map status only, neverGPUfallback proof.
  if(Grass.IsValid())EIPTGrassMaterialDiagnostics::Append(Grass->GetWorld(),*J);J->SetStringField(TEXT("cpu_diagnostic_scope"),TEXT("game-thread metadata after copied rendered frame; camera matrices/payload belong to actual captured render frame"));
#if WITH_EDITOR
  J->SetBoolField(TEXT("shader_manager_compiling_at_readback"),GShaderCompilingManager && GShaderCompilingManager->IsCompiling());J->SetNumberField(TEXT("shader_jobs_at_readback"),GShaderCompilingManager?GShaderCompilingManager->GetNumRemainingJobs():0);
#endif
  Report->SetObjectField(TEXT("latest_raw_sample"),J);if(!WroteV || !WroteH)Error=TEXT("raw_gpu_evidence_write_failed");return J;
 }
 void Accept(FSample S){
  auto Raw=RetainRawSample(S);if(!Error.IsEmpty())return;if(S.IssuedInputSerial!=uint64(S.Step+1) || S.BoundInputSerial!=S.IssuedInputSerial || S.BoundSubmission!=S.IssuedAfterSubmission+1 || S.BoundEngineTick!=S.EngineTick || S.BoundSceneFrame!=S.Frame){Error=TEXT("capture_not_first_submitted_input_family");return;}FString Why;const bool GeometryReadable=Analyse(S,Why);Raw->SetBoolField(TEXT("analysis_passed"),GeometryReadable);Raw->SetNumberField(TEXT("covered_pixels_after_analysis"),S.Covered);Raw->SetNumberField(TEXT("moving_pixels_after_analysis"),S.Moving);Raw->SetNumberField(TEXT("max_velocity_pixels_after_analysis"),S.MaxPixels);Raw->SetStringField(TEXT("analysis_failure_reason"),Why);
  if(!GeometryReadable){Report->SetObjectField(TEXT("failed_raw_sample"),Raw);Error=TEXT("actual_rendered_grass_geometry_unreadable");return;}FTransform ActualInstance;if(!HISM.IsValid() || HISM->GetInstanceCount()!=1 || !HISM->GetComponentTransform().Equals(StaticTransform,0) || !HISM->GetInstanceTransform(0,ActualInstance,true) || !ActualInstance.Equals(StaticInstance,0)){Error=TEXT("fixture_transform_changed");return;}
  if(Samples.Num() && S.Frame<=Samples.Last().Frame){Error=TEXT("reused_or_out_of_order_render_frame");return;}
  if(Samples.Num() && (!S.View.Equals(Samples[0].View,1.e-12) || !S.Projection.Equals(Samples[0].Projection,1.e-12))){Error=TEXT("actual_camera_or_projection_changed");return;}
  auto J=MakeShared<FJsonObject>();CaptureTicketFields(S,J);StatePairFields(S,J);J->SetBoolField(TEXT("actual_gpu_readbacks_completed"),true);J->SetBoolField(TEXT("same_camera_and_projection"),true);J->SetBoolField(TEXT("static_transform_unchanged"),true);J->SetNumberField(TEXT("pressure_upload_generation"),Grass->Pressure.updates);J->SetStringField(TEXT("geometry_observation"),TEXT("nonblack actual pre-tonemap linearHDR silhouette, primary unlit show-only staticHISM; tip is raster silhouette top-row centre, not a CPU sway formula"));J->SetStringField(TEXT("phase"),GrassVelocityCaseNames[S.Step]);J->SetNumberField(TEXT("render_frame"),S.Frame);J->SetNumberField(TEXT("velocity_format"),S.VelocityFormat);J->SetNumberField(TEXT("velocity_channels"),S.VelocityFormat==PF_G16R16?2:4);J->SetStringField(TEXT("velocity_storage"),TEXT("unorm16-sm5-gamma"));J->SetStringField(TEXT("hdr_storage"),TEXT("rgba16f-scene-linear-pre-tonemap"));J->SetArrayField(TEXT("raw_size"),Pair(S.Width,S.Height));J->SetNumberField(TEXT("covered_pixels"),S.Covered);J->SetNumberField(TEXT("moving_pixels"),S.Moving);J->SetArrayField(TEXT("mean_moving_velocity_pixels"),Pair(S.Moving?S.SumVelocity.X/S.Moving:0,S.Moving?S.SumVelocity.Y/S.Moving:0));J->SetNumberField(TEXT("max_velocity_pixels"),S.MaxPixels);J->SetNumberField(TEXT("format_quantization_pixels"),S.QuantizationPixels);J->SetArrayField(TEXT("projected_actual_silhouette_tip"),Pair(S.Tip.X,S.Tip.Y));J->SetArrayField(TEXT("projected_bounds_min"),Pair(S.Bounds.Min.X,S.Bounds.Min.Y));J->SetArrayField(TEXT("projected_bounds_max"),Pair(S.Bounds.Max.X,S.Bounds.Max.Y));
  J->SetStringField(TEXT("raw_velocity"),Raw->GetStringField(TEXT("raw_velocity")));J->SetStringField(TEXT("raw_hdr"),Raw->GetStringField(TEXT("raw_hdr")));
  if((S.Step==0 || S.Step==4) && S.MaxPixels>S.QuantizationPixels)Failures.Add(FString(GrassVelocityCaseNames[S.Step])+TEXT("_baseline_not_zero_after_warmup"));
  if(S.Step==1 || S.Step==5){const auto& A=Samples.Last();const double Delta=(S.Tip-A.Tip).Size();J->SetNumberField(TEXT("actual_tip_delta_pixels"),Delta);const bool Aligned=S.Moving>0 && FVector2D::DotProduct(S.SumVelocity,S.Tip-A.Tip)>0;J->SetBoolField(TEXT("flow_aligns_with_actual_tip_motion"),Aligned);if(S.Moving>0 && !Aligned)Failures.Add(FString(GrassVelocityCaseNames[S.Step])+TEXT("_velocity_opposes_actual_projected_motion"));if(Delta<=2){Error=TEXT("input_did_not_move_actual_projected_blade_geometry");}else if(S.Moving==0 || S.MaxPixels<=S.QuantizationPixels){Failures.Add(FString(GrassVelocityCaseNames[S.Step])+TEXT("_moved_geometry_missing_velocity"));}}
  if(S.Step==2 || S.Step==3 || S.Step==6 || S.Step==7){const auto& B=Samples[S.Step<4?1:5];const double Delta=(S.Tip-B.Tip).Size();J->SetNumberField(TEXT("unchanged_actual_tip_delta_pixels"),Delta);if(Delta>2 || S.Bounds!=B.Bounds)Error=TEXT("unchanged_input_did_not_hold_actual_geometry");else if(S.MaxPixels>S.QuantizationPixels)Failures.Add(FString(GrassVelocityCaseNames[S.Step])+TEXT("_unchanged_input_stale_velocity"));}
  Rows.Add(MakeShared<FJsonValueObject>(J));Samples.Add(MoveTemp(S));Report->SetArrayField(TEXT("samples"),Rows);++Step;
  // Apply queues actual MPC/pressure RHI commands now, before the next GT
  // submission. Arm in THIS call, never a later Tick after B may have drawn.
  if(Step<8){Apply();if(Step!=4)ArmCurrentInput();}
 }
 void Tick(UWorld* W){if(Finished)return;if(FPlatformTime::Seconds()-Started>90)Error=TEXT("native_probe_timeout");if(!Initialised && Error.IsEmpty())Setup(W);if(!Initialised || !Error.IsEmpty()){if(!Error.IsEmpty())Finish();return;}
  #if WITH_EDITOR
  if(Step==0 && GShaderCompilingManager && GShaderCompilingManager->IsCompiling()){WarmUntil=Families()+4;return;}
#endif
  FScopeLock Guard(&Box->Lock);if(!Box->Error.IsEmpty()){Error=Box->Error;FinishUnlocked();return;}if(Box->Ready){FSample S=MoveTemp(Box->Sample);Box->Ready=false;Guard.Unlock();Accept(MoveTemp(S));if(!Error.IsEmpty() || Step==8){Finish();return;}return;}if(Box->Request<0 && !Box->Pending && Box->Families>=WarmUntil){Guard.Unlock();ArmCurrentInput();}
 }
 void FinishUnlocked(){if(Grass.IsValid()){Grass->DeformationHistoryFields(*Report);Report->SetStringField(TEXT("history_diagnostic_scope"),TEXT("game-thread snapshot after completed raw readback; not claimed atomically paired to captured render frame"));}if(Error.IsEmpty() && !Failures.IsEmpty())Error=Failures[0];TArray<TSharedPtr<FJsonValue>> FailureRows;for(const auto& F:Failures)FailureRows.Add(MakeShared<FJsonValueString>(F));Report->SetArrayField(TEXT("failures"),FailureRows);Box->Stop=true;Finished=true;Report->SetStringField(TEXT("error"),Error);Report->SetStringField(TEXT("status"),Error.IsEmpty()?TEXT("PASS"):TEXT("FAIL"));Report->SetArrayField(TEXT("samples"),Rows);if(!Output.IsEmpty())Save(Report,Output);FPlatformMisc::RequestExitWithStatus(false,Error.IsEmpty()?0:1);}
 void Finish(){FScopeLock Guard(&Box->Lock);FinishUnlocked();}
 void Cleanup(){
  if(!Finished){Error=TEXT("world_ended_before_native_probe_completed");Report->SetStringField(TEXT("status"),TEXT("FAIL"));Report->SetStringField(TEXT("error"),Error);if(!Output.IsEmpty())Save(Report,Output);}
  {FScopeLock Guard(&Box->Lock);Box->Stop=true;}Extension.Reset();auto Keep=Box;ENQUEUE_RENDER_COMMAND(EIGrassVelocityDrain)([Keep](FRHICommandListImmediate& RHICmdList){RHICmdList.SubmitAndBlockUntilGPUIdle();});FlushRenderingCommands();
  if(Grass.IsValid() && Wind){UKismetMaterialLibrary::SetVectorParameterValue(Grass.Get(),Wind.Get(),TEXT("WindState"),SavedWind);UKismetMaterialLibrary::SetVectorParameterValue(Grass.Get(),Wind.Get(),TEXT("WindPhases"),SavedPhases);Report->SetBoolField(TEXT("wind_parameters_restored_exact_gt"),UKismetMaterialLibrary::GetVectorParameterValue(Grass.Get(),Wind.Get(),TEXT("WindState"))==SavedWind && UKismetMaterialLibrary::GetVectorParameterValue(Grass.Get(),Wind.Get(),TEXT("WindPhases"))==SavedPhases);if(!Output.IsEmpty())Save(Report,Output);}if(Camera.IsValid())Camera->Destroy();if(Grass.IsValid())Grass->Destroy();
 }
};
#else
struct FEIGrassTemporalVelocityFixture{};
#endif
void FEIGrassTemporalVelocityFixtureDeleter::operator()(FEIGrassTemporalVelocityFixture* Value) const
{
 delete Value;
}
AEIGrassVelocitySmokeGameMode::AEIGrassVelocitySmokeGameMode(){PrimaryActorTick.bCanEverTick=true;DefaultPawnClass=nullptr;HUDClass=nullptr;}
AEIGrassVelocitySmokeGameMode::~AEIGrassVelocitySmokeGameMode()=default;
void AEIGrassVelocitySmokeGameMode::StartPlay(){Super::StartPlay();
#if WITH_DEV_AUTOMATION_TESTS
 Fixture.Reset(new FEIGrassTemporalVelocityFixture());
#else
 FPlatformMisc::RequestExitWithStatus(false,1);
#endif
}
void AEIGrassVelocitySmokeGameMode::Tick(float D){Super::Tick(D);
#if WITH_DEV_AUTOMATION_TESTS
 if(Fixture)Fixture->Tick(GetWorld());
#endif
}
void AEIGrassVelocitySmokeGameMode::EndPlay(const EEndPlayReason::Type R){
#if WITH_DEV_AUTOMATION_TESTS
 if(Fixture){Fixture->Cleanup();Fixture.Reset();}
#endif
 Super::EndPlay(R);
}
