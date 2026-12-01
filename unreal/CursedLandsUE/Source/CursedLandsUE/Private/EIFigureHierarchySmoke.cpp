#include "EIFigurePoseSmoke.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "CollisionQueryParams.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "EIDlss.h"
#include "EIRenderLighting.h"
#include "EIFigureComponent.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Components/CapsuleComponent.h"
#include "NavigationSystem.h"
#include "NavigationData.h"
#include "NavigationPath.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Engine/World.h"
#include "Engine/LocalPlayer.h"
#include "SceneView.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Materials/Material.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Misc/FileHelper.h"
#include "Misc/DefaultValueHelper.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "NavigationInvokerComponent.h"
#include "PrimitiveSceneProxy.h"
#include "RenderCommandFence.h"
#include "RenderingThread.h"
#include "SceneInterface.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"

struct FEIHierarchyProbeState
{
    TWeakObjectPtr<AEIUnit> Hidden, Eager;
    TWeakObjectPtr<ACameraActor> Camera;
    TSharedRef<FJsonObject> Result=MakeShared<FJsonObject>();
    FString Error, Walk;
    int32 Phase=0,WaitFrames=0,LongFrames=0,OriginalCVar=0,SuppressedDraws=0;
    bool bClearView=false,bQualityPlacement=false;
    bool bNoDraw=false,bDropActor=false,bCancelledUnsubmitted=false,bAnySubmitted=false;
    double PendingAt=0;
    FVector Home,LegacyHome;
    FTransform RootLocal;
    double GeometryError=0;
    int32 GeometryChecks=0,HistoryChecks=0,PreviousValid=0;
    FRenderCommandFence Fence;
    struct FProxy { FPrimitiveSceneProxy* Proxy=nullptr; bool bCPUVisible=false; };
    struct FHistory { bool bCPUVisible=false,bProxy=false,bPrevious=false; FMatrix Current=FMatrix::Identity,Previous=FMatrix::Identity; };
    struct FSample { bool Submitted=false; TArray<FHistory> A,B; };
    TWeakObjectPtr<UGameViewportClient> Viewport; FDelegateHandle EndDrawHandle;
    void Disarm()
    {
        if (Viewport.IsValid() && EndDrawHandle.IsValid()) Viewport->OnEndDraw().Remove(EndDrawHandle);
        EndDrawHandle.Reset();
    }
    ~FEIHierarchyProbeState()
    {
        Disarm();
        if (Pending && Pending->Submitted) Fence.Wait();
    }
    TSharedPtr<FSample,ESPMode::ThreadSafe> Pending;
    FString PendingName;
};

namespace
{
bool HierarchyProxyPairValid(bool VisibleA,bool VisibleB,bool ProxyA,bool ProxyB)
{
    // Null is valid only for an equal CPU-nonrendered pair. A missing visible
    // mesh proxy or mismatched visibility/null flags cannot be skipped.
    return VisibleA==VisibleB && ProxyA==ProxyB && (!VisibleA || ProxyA);
}
TArray<UStaticMeshComponent*> HierarchyParts(UEIFigureComponent* F)
{
    TArray<USceneComponent*> Children; F->GetChildrenComponents(true,Children);
    TArray<UStaticMeshComponent*> Out;
    for (USceneComponent* C:Children) if (auto* P=Cast<UStaticMeshComponent>(C)) Out.Add(P);
    return Out;
}
TArray<FTransform> HierarchyRaw(UEIFigureComponent* F)
{
    TArray<FTransform> Out; for (const auto* P:HierarchyParts(F)) Out.Add(P->GetComponentTransform()); return Out;
}
double HierarchyTransformError(const FTransform& A,const FTransform& B)
{
    double E=0;
    for (const auto& P:{FVector::ZeroVector,FVector(100,0,0),FVector(0,100,0),FVector(0,0,100)})
        E=FMath::Max(E,FVector::Dist(A.TransformPosition(P),B.TransformPosition(P)));
    return E;
}
double HierarchyError(const TArray<FTransform>& A,const TArray<FTransform>& B)
{
    if (A.IsEmpty() || A.Num()!=B.Num()) return 1e9;
    double E=0; for (int32 I=0;I<A.Num();++I) E=FMath::Max(E,HierarchyTransformError(A[I],B[I])); return E;
}
double HierarchyMatrixError(const FMatrix& A,const FMatrix& B)
{
    double E=0;
    for (const auto& P:{FVector::ZeroVector,FVector(100,0,0),FVector(0,100,0),FVector(0,0,100)})
        E=FMath::Max(E,FVector::Dist(FVector(A.TransformPosition(P)),FVector(B.TransformPosition(P))));
    return E;
}
bool HierarchyViewReady(bool Target,bool Rays,bool BodyFrame,bool HeadFrame,double PoseError,double ClockError)
{
    return Target && Rays && BodyFrame && HeadFrame && PoseError==0 && ClockError==0;
}
FBox HierarchyVisibleBounds(UEIFigureComponent* Figure,TArray<FVector>& Points)
{
    FBox Box(ForceInit);
    for(auto* Part:HierarchyParts(Figure))
        if(Part->IsVisible() && !Part->bHiddenInGame && Part->GetStaticMesh())
        { Box+=Part->Bounds.GetBox(); Points.Add(Part->Bounds.Origin); }
    return Box;
}
bool HierarchyClearRays(UWorld* World,FEIHierarchyProbeState& S,const FVector& Eye,const TArray<FVector>& Points,FString& Blocker,int32 CurrentCount,FJsonObject* Diagnostic)
{
    FCollisionQueryParams Query(SCENE_QUERY_STAT(EIHierarchyObserver),true);
    Query.bReturnFaceIndex=true; // Metadata only: keep the same collision query/decision.
    Query.AddIgnoredActor(S.Hidden.Get()); Query.AddIgnoredActor(S.Eager.Get());
    for(int32 PointIndex=0;PointIndex<Points.Num();++PointIndex)
    {
        const FVector& Point=Points[PointIndex];FHitResult Hit;
        // Preserve forward-first short circuit and reverse retry exactly.
        const bool Forward=World->LineTraceSingleByChannel(Hit,Eye,Point,ECC_Visibility,Query);
        const bool Reverse=!Forward && World->LineTraceSingleByChannel(Hit,Point,Eye,ECC_Visibility,Query);
        if(Forward || Reverse)
        {
            auto Component=Hit.GetComponent();Blocker=Component?Component->GetPathName():TEXT("world geometry");
            if(Diagnostic)
            {
                auto Position=[&](const TCHAR* Name,const FVector& V)
                {
                    auto P=MakeShared<FJsonObject>();P->SetNumberField(TEXT("x"),V.X);P->SetNumberField(TEXT("y"),V.Y);P->SetNumberField(TEXT("z"),V.Z);Diagnostic->SetObjectField(Name,P);
                };
                Diagnostic->SetNumberField(TEXT("blocked_point_index"),PointIndex);
                Diagnostic->SetStringField(TEXT("blocked_point_set"),PointIndex<CurrentCount?TEXT("current"):TEXT("envelope"));
                Diagnostic->SetNumberField(TEXT("blocked_point_set_index"),PointIndex<CurrentCount?PointIndex:PointIndex-CurrentCount);
                Diagnostic->SetBoolField(TEXT("query_reverse"),Reverse);
                Diagnostic->SetNumberField(TEXT("hit_distance_cm"),Hit.Distance);Diagnostic->SetNumberField(TEXT("hit_face_index"),Hit.FaceIndex);
                Diagnostic->SetBoolField(TEXT("hit_start_penetrating"),Hit.bStartPenetrating!=0);
                Position(TEXT("ray_eye"),Eye);Position(TEXT("ray_target"),Point);Position(TEXT("query_from"),Reverse?Point:Eye);Position(TEXT("query_to"),Reverse?Eye:Point);
                Position(TEXT("hit_location"),Hit.Location);Position(TEXT("impact_point"),Hit.ImpactPoint);Position(TEXT("impact_normal"),Hit.ImpactNormal);
                Diagnostic->SetStringField(TEXT("component_class"),Component?Component->GetClass()->GetPathName():TEXT("None"));
                Diagnostic->SetBoolField(TEXT("component_visible"),Component && Component->IsVisible());
                Diagnostic->SetBoolField(TEXT("component_hidden_in_game"),Component && Component->bHiddenInGame!=0);
                Diagnostic->SetBoolField(TEXT("component_owner_hidden"),Component && Component->GetOwner() && Component->GetOwner()->IsHidden());
                if(Component){Diagnostic->SetNumberField(TEXT("component_collision_enabled"),int32(Component->GetCollisionEnabled()));Position(TEXT("component_bounds_min"),Component->Bounds.GetBox().Min);Position(TEXT("component_bounds_max"),Component->Bounds.GetBox().Max);Position(TEXT("component_location"),Component->GetComponentLocation());}
                auto Mesh=Cast<UStaticMeshComponent>(Component);Diagnostic->SetStringField(TEXT("mesh_path"),Mesh && Mesh->GetStaticMesh()?Mesh->GetStaticMesh()->GetPathName():TEXT("None"));
                TArray<TSharedPtr<FJsonValue>> Materials,Bases;
                for(int32 Slot=0;Mesh && Slot<Mesh->GetNumMaterials();++Slot)
                {
                    auto Material=Mesh->GetMaterial(Slot);auto Base=Material?Material->GetBaseMaterial():nullptr;
                    Materials.Add(MakeShared<FJsonValueString>(Material?Material->GetPathName():TEXT("None")));
                    Bases.Add(MakeShared<FJsonValueString>(Base?Base->GetPathName():TEXT("None")));
                }
                Diagnostic->SetArrayField(TEXT("material_paths"),Materials);Diagnostic->SetArrayField(TEXT("material_base_paths"),Bases);
            }
            return false;
        }
    }
    return true;
}
void HierarchyVector(FJsonObject& Out,const TCHAR* Name,const FVector& Value)
{
    auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("x"),Value.X);V->SetNumberField(TEXT("y"),Value.Y);V->SetNumberField(TEXT("z"),Value.Z);Out.SetObjectField(Name,V);
}
bool HierarchyControlledVisibility(bool Quality,bool NoFog,bool FogH,bool FogE,bool ScriptH,bool ScriptE,bool PlayerH,bool PlayerE)
{
    return !Quality || (NoFog && !FogH && !FogE && !ScriptH && !ScriptE && !PlayerH && !PlayerE);
}
bool HierarchyProjectedBoxReady(bool Projected,double MinX,double MinY,double MaxX,double MaxY,double Width,double Height,double MinimumHeight)
{
    return Projected && Width>0 && Height>0 && MinX>=Width*.20 && MinY>=Height*.18 && MaxX<=Width*.80 && MaxY<=Height*.84 && MaxY-MinY>=Height*MinimumHeight;
}
bool HierarchyCameraEnvelopeReady(UWorld* World,FEIHierarchyProbeState& S,const FBox& Body,const FBox& Head,FJsonObject& Row)
{
    // Same public projection construction as ULocalPlayer::GetProjectionData.
    // Read only the current real bounds; do not evaluate another clip/time or
    // move a figure to preview future states. All actual frame guards remain.
    auto* ViewportClient=World->GetGameViewport();auto* Viewport=ViewportClient?ViewportClient->Viewport:nullptr;
    auto* PC=World->GetFirstPlayerController();auto* Local=PC?PC->GetLocalPlayer():nullptr;
    if(!Viewport || !Local || !S.Camera.IsValid())return false;
    const FIntPoint Size=Viewport->GetSizeXY();FMinimalViewInfo View;
    S.Camera->GetCameraComponent()->GetCameraView(0,View);
    FSceneViewProjectionData Projection;Projection.SetViewRectangle(FIntRect(0,0,Size.X,Size.Y));Projection.ViewOrigin=View.Location;
    Projection.ViewRotationMatrix=FInverseRotationMatrix(View.Rotation)*FMatrix(FPlane(0,0,1,0),FPlane(1,0,0,0),FPlane(0,1,0,0),FPlane(0,0,0,1));
    FMinimalViewInfo::CalculateProjectionMatrixGivenView(View,Local->AspectRatioAxisConstraint,Viewport,Projection);
    const FMatrix Matrix=Projection.ComputeViewProjectionMatrix();const FIntRect Rect=Projection.GetConstrainedViewRect();
    int32 Boxes=0,Corners=0;
    auto Project=[&](const FBox& Box,const FVector& Offset,const FString& Name,double MinimumHeight)
    {
        FVector2D Lo(TNumericLimits<double>::Max(),TNumericLimits<double>::Max()),Hi(-TNumericLimits<double>::Max(),-TNumericLimits<double>::Max());bool OK=true;
        for(int Mask=0;Mask<8;++Mask)
        {
            const FVector Point=FVector(Mask&1?Box.Max.X:Box.Min.X,Mask&2?Box.Max.Y:Box.Min.Y,Mask&4?Box.Max.Z:Box.Min.Z)+Offset;
            FVector2D Screen;const bool Visible=FSceneView::ProjectWorldToScreen(Point,Rect,Matrix,Screen);OK&=Visible;++Corners;
            if(Visible){Lo.X=FMath::Min(Lo.X,Screen.X);Lo.Y=FMath::Min(Lo.Y,Screen.Y);Hi.X=FMath::Max(Hi.X,Screen.X);Hi.Y=FMath::Max(Hi.Y,Screen.Y);}
        }
        ++Boxes;Row.SetNumberField(Name+TEXT("_min_x"),Lo.X);Row.SetNumberField(Name+TEXT("_min_y"),Lo.Y);Row.SetNumberField(Name+TEXT("_max_x"),Hi.X);Row.SetNumberField(Name+TEXT("_max_y"),Hi.Y);
        return HierarchyProjectedBoxReady(OK,Lo.X,Lo.Y,Hi.X,Hi.Y,Size.X,Size.Y,MinimumHeight);
    };
    const bool BodyFrame=Project(Body,FVector::ZeroVector,TEXT("preflight_body"),.22);
    const bool HeadFrame=Project(Head,FVector::ZeroVector,TEXT("preflight_head"),.018);
    bool Envelope=true;int Index=0;
    for(const FVector& Offset:{FVector(-110,-50,0),FVector(110,-50,0),FVector(-110,90,0),FVector(110,90,0)})
    {
        Envelope&=Project(Body,Offset,FString::Printf(TEXT("preflight_envelope_%d_body"),Index),.22);
        Envelope&=Project(Head,Offset,FString::Printf(TEXT("preflight_envelope_%d_head"),Index),.018);++Index;
    }
    Row.SetNumberField(TEXT("preflight_width"),Size.X);Row.SetNumberField(TEXT("preflight_height"),Size.Y);
    Row.SetNumberField(TEXT("preflight_checked_boxes"),Boxes);Row.SetNumberField(TEXT("preflight_projected_corners"),Corners);
    Row.SetBoolField(TEXT("preflight_body_framed"),BodyFrame);Row.SetBoolField(TEXT("preflight_head_framed"),HeadFrame);Row.SetBoolField(TEXT("preflight_envelope_framed"),Envelope);
    Row.SetBoolField(TEXT("preflight_all_framed"),BodyFrame && HeadFrame && Envelope);
    return BodyFrame && HeadFrame && Envelope;
}

bool HierarchyChooseClearCamera(UWorld* World,FEIHierarchyProbeState& S)
{
    UEIFigureComponent* H=S.Hidden->Figure;UEIFigureComponent* E=S.Eager->Figure;
    const auto BeforeH=HierarchyRaw(H),BeforeE=HierarchyRaw(E);const float ClockH=H->ClipTime(),ClockE=E->ClipTime();
    TArray<FVector> Points;const FBox Body=HierarchyVisibleBounds(H,Points);
    FBox Head;bool HasHead=false;float Height=0;
    if(!Body.IsValid || !H->RenderedHeadBounds(Head,HasHead,Height) || !HasHead)
    { S.Error=TEXT("observer body/head bounds unavailable");return false; }
    Points.Add(Head.GetCenter());Points.Add(FVector(Body.GetCenter().X,Body.GetCenter().Y,Body.Min.Z+5));
    const auto Current=Points;
    HierarchyVector(*S.Result,TEXT("observer_original_home"),S.LegacyHome);
    HierarchyVector(*S.Result,TEXT("observer_actual_actor"),S.Hidden->GetActorLocation());HierarchyVector(*S.Result,TEXT("observer_actual_nav"),S.Hidden->GetNavAgentLocation());
    HierarchyVector(*S.Result,TEXT("observer_body_min"),Body.Min);HierarchyVector(*S.Result,TEXT("observer_body_max"),Body.Max);
    HierarchyVector(*S.Result,TEXT("observer_head_min"),Head.Min);HierarchyVector(*S.Result,TEXT("observer_head_max"),Head.Max);
    S.Result->SetNumberField(TEXT("observer_current_rays"),Current.Num());

    // Existing short/long hidden movements, including the45degree turn, need
    // clear sight as well as the initial pose. Actual frames are checked again.
    for(const FVector& Point:Current)for(const FVector& Move:{FVector(-110,-50,0),FVector(110,-50,0),FVector(-110,90,0),FVector(110,90,0)})Points.Add(Point+Move);
    S.Result->SetNumberField(TEXT("observer_envelope_rays"),Points.Num()-Current.Num());
    const FVector Aim=Body.GetCenter()+FVector(-5,20,0);
    const double Distance=FMath::Max(500.,FMath::Max(Body.GetExtent().Z*5.,FMath::Max(Body.GetExtent().X,Body.GetExtent().Y)*4.));
    FString Text;TArray<FVector> Eyes;
    if(FParse::Value(FCommandLine::Get(),TEXT("EIFigureHierarchyCamera="),Text,false))
    {
        TArray<FString> Values;Text.ParseIntoArray(Values,TEXT(","),false);FVector Offset;
        if(Values.Num()!=3 || !FDefaultValueHelper::ParseDouble(Values[0],Offset.X) || !FDefaultValueHelper::ParseDouble(Values[1],Offset.Y) || !FDefaultValueHelper::ParseDouble(Values[2],Offset.Z) || Offset.ContainsNaN() || Offset.Size()<100 || Offset.Size()>3000)
        { S.Error=TEXT("invalid observer camera offset");return false; }
        Eyes.Add(S.Home+Offset);
    }
    else for(int Ring=0;Ring<2;++Ring)for(int Angle=0;Angle<8;++Angle)
    {
        const double Yaw=FMath::DegreesToRadians(Angle*45.);
        Eyes.Add(Aim+FVector(FMath::Cos(Yaw)*Distance*(1+Ring*.25),FMath::Sin(Yaw)*Distance*(1+Ring*.25),120+Ring*120));
    }
    TArray<TSharedPtr<FJsonValue>> Candidates;bool Chosen=false,AnyClear=false;
    for(int Index=0;Index<Eyes.Num();++Index)
    {
        auto Row=MakeShared<FJsonObject>();FString Blocker;const bool Clear=HierarchyClearRays(World,S,Eyes[Index],Points,Blocker,Current.Num(),&*Row);
        HierarchyVector(*Row,TEXT("eye"),Eyes[Index]);Row->SetBoolField(TEXT("physical_clear"),Clear);Row->SetStringField(TEXT("blocked_by"),Blocker);Candidates.Add(MakeShared<FJsonValueObject>(Row));
        if(!Clear)continue;AnyClear=true;
        S.Camera->SetActorLocationAndRotation(Eyes[Index],(Aim-Eyes[Index]).Rotation());S.Camera->GetCameraComponent()->SetFieldOfView(60);
        if(S.bQualityPlacement && !HierarchyCameraEnvelopeReady(World,S,Body,Head,*Row))continue;
        S.Result->SetNumberField(TEXT("observer_selected_candidate"),Index);Chosen=true;break;
    }
    S.Result->SetArrayField(TEXT("observer_candidates"),Candidates);S.Result->SetNumberField(TEXT("observer_candidate_rays"),Points.Num());
    const double Pose=FMath::Max(HierarchyError(BeforeH,HierarchyRaw(H)),HierarchyError(BeforeE,HierarchyRaw(E)));
    const double Clock=FMath::Max(FMath::Abs(ClockH-H->ClipTime()),FMath::Abs(ClockE-E->ClipTime()));
    S.Result->SetNumberField(TEXT("observer_setup_pose_error_cm"),Pose);S.Result->SetNumberField(TEXT("observer_setup_clock_error"),Clock);
    if(Pose!=0 || Clock!=0){S.Error=TEXT("observer setup changed actual pose or clock");return false;}
    if(!Chosen)S.Error=AnyClear && S.bQualityPlacement?TEXT("observer movement-envelope framing unavailable"):TEXT("observer camera is physically occluded");
    return Chosen;
}
bool HierarchyObserveClearView(UWorld* World,FEIHierarchyProbeState& S,const FString& Name)
{
    auto Row=MakeShared<FJsonObject>();S.Result->SetObjectField(Name+TEXT("_view"),Row);
    auto PC=World->GetFirstPlayerController();
    if(!PC || !S.Camera.IsValid()){S.Error=TEXT("observer actual viewport unavailable");return false;}
    UEIFigureComponent* H=S.Hidden->Figure;UEIFigureComponent* E=S.Eager->Figure;
    const auto BeforeH=HierarchyRaw(H),BeforeE=HierarchyRaw(E);const float ClockH=H->ClipTime(),ClockE=E->ClipTime();
    TArray<FVector> Points;const FBox Body=HierarchyVisibleBounds(H,Points);FBox Head;bool HasHead=false;float Height=0;
    const bool HeadPresent=H->RenderedHeadBounds(Head,HasHead,Height) && HasHead;
    if(HeadPresent)Points.Add(Head.GetCenter());
    FVector Eye;FRotator Rotation;PC->GetPlayerViewPoint(Eye,Rotation);int32 W=0,VH=0;PC->GetViewportSize(W,VH);
    auto Project=[&](const FBox& Box,const TCHAR* Prefix,double MinimumHeight)
    {
        FVector2D Lo(TNumericLimits<double>::Max(),TNumericLimits<double>::Max()),Hi(-TNumericLimits<double>::Max(),-TNumericLimits<double>::Max());bool OK=Box.IsValid!=0;
        for(int I=0;I<8 && OK;++I)
        {
            const FVector Point((I&1)?Box.Max.X:Box.Min.X,(I&2)?Box.Max.Y:Box.Min.Y,(I&4)?Box.Max.Z:Box.Min.Z);FVector2D Screen;
            OK=PC->ProjectWorldLocationToScreen(Point,Screen,false);if(!OK)break;
            Lo.X=FMath::Min(Lo.X,Screen.X);Lo.Y=FMath::Min(Lo.Y,Screen.Y);Hi.X=FMath::Max(Hi.X,Screen.X);Hi.Y=FMath::Max(Hi.Y,Screen.Y);
        }
        Row->SetNumberField(FString(Prefix)+TEXT("_min_x"),Lo.X);Row->SetNumberField(FString(Prefix)+TEXT("_min_y"),Lo.Y);Row->SetNumberField(FString(Prefix)+TEXT("_max_x"),Hi.X);Row->SetNumberField(FString(Prefix)+TEXT("_max_y"),Hi.Y);
        return OK && W>0 && VH>0 && Lo.X>=W*.20 && Lo.Y>=VH*.18 && Hi.X<=W*.80 && Hi.Y<=VH*.84 && Hi.Y-Lo.Y>=VH*MinimumHeight;
    };
    const bool BodyFrame=Project(Body,TEXT("body"),.22),HeadFrame=HeadPresent && Project(Head,TEXT("head"),.018);
    FString Blocker;const bool Clear=HierarchyClearRays(World,S,Eye,Points,Blocker,Points.Num(),&*Row),Target=PC->GetViewTarget()==S.Camera.Get();
    const double Pose=FMath::Max(HierarchyError(BeforeH,HierarchyRaw(H)),HierarchyError(BeforeE,HierarchyRaw(E)));
    const double Clock=FMath::Max(FMath::Abs(ClockH-H->ClipTime()),FMath::Abs(ClockE-E->ClipTime()));
    Row->SetBoolField(TEXT("view_target_observer"),Target);Row->SetBoolField(TEXT("physical_clear"),Clear);Row->SetStringField(TEXT("blocked_by"),Blocker);
    Row->SetBoolField(TEXT("body_framed"),BodyFrame);Row->SetBoolField(TEXT("head_framed"),HeadFrame);Row->SetNumberField(TEXT("ray_targets"),Points.Num());
    Row->SetNumberField(TEXT("pose_error_cm"),Pose);Row->SetNumberField(TEXT("clock_error"),Clock);Row->SetNumberField(TEXT("width"),W);Row->SetNumberField(TEXT("height"),VH);Row->SetNumberField(TEXT("frame"),double(GFrameCounter));
    HierarchyVector(*Row,TEXT("actual_eye"),Eye);HierarchyVector(*Row,TEXT("camera_actor_eye"),S.Camera->GetActorLocation());
    if(!HierarchyViewReady(Target,Clear,BodyFrame,HeadFrame,Pose,Clock)){S.Error=TEXT("observer body/head view is not clear and readable");return false;}
    return true;
}
void HierarchyCapture(UObject* Owner,UWorld* World,FEIHierarchyProbeState& S,const FString& Name)
{
    // Submission alone precedes RendererScene's application of proxy changes.
    // Read after the actual viewport draw has queued the rendered view, then
    // fence the render-thread observation. No private renderer headers.
    UGameViewportClient* Viewport=World->GetGameViewport();
    if (!Viewport) { S.Error=TEXT("no actual game viewport for render-history observation"); return; }
    S.Disarm(); // retire any previous observation before replacing its sample
    World->SendAllEndOfFrameUpdates();
    S.Pending=MakeShared<FEIHierarchyProbeState::FSample,ESPMode::ThreadSafe>();
    S.PendingName=Name; S.Viewport=Viewport; S.PendingAt=World->GetTimeSeconds();
    S.bNoDraw=FParse::Param(FCommandLine::Get(),TEXT("EIFigureHierarchyNoDraw"));
    S.bDropActor=FParse::Param(FCommandLine::Get(),TEXT("EIFigureHierarchyDropActor"));
    S.EndDrawHandle=Viewport->OnEndDraw().AddWeakLambda(Owner,[&S,Name]()
    {
        // Fixture-only suppression exercises an actually armed but unsubmitted
        // observation without stalling the renderer or the real test deadline.
        if (S.bNoDraw) { ++S.SuppressedDraws; return; }
        // Keep this closure alive throughout Broadcast: Remove immediately
        // destroys its captured S/Name storage. Disarm from the next GT tick.
        if (!S.Pending || S.PendingName!=Name || S.Pending->Submitted || !S.Error.IsEmpty()) return;
        if (S.bDropActor && S.Hidden.IsValid()) S.Hidden->Destroy();
        if (!S.Pending || !S.Hidden.IsValid() || !S.Eager.IsValid() || !S.Hidden->Figure || !S.Eager->Figure)
        {
            S.Error=TEXT("fixture actor lost before render-history submission");
            S.Pending.Reset(); return; // no render command or proxy capture exists
        }
        UEIFigureComponent* FigureH=S.Hidden->Figure; UEIFigureComponent* FigureE=S.Eager->Figure;
        auto Game=MakeShared<FJsonObject>();
        const bool TicksOff=!S.Hidden->IsActorTickEnabled() && !S.Eager->IsActorTickEnabled() &&
            !FigureH->IsComponentTickEnabled() && !FigureE->IsComponentTickEnabled() &&
            !S.Hidden->GetCharacterMovement()->IsComponentTickEnabled() && !S.Eager->GetCharacterMovement()->IsComponentTickEnabled();
        const bool SameClip=FigureH->CurrentClip()==FigureE->CurrentClip();
        const double ClockError=FMath::Abs(FigureH->ClipTime()-FigureE->ClipTime());
        const double RateError=FMath::Abs(FigureH->ClipRate()-FigureE->ClipRate());
        const double GameError=HierarchyError(HierarchyRaw(FigureH),HierarchyRaw(FigureE));
        Game->SetBoolField(TEXT("all_registered_ticks_off"),TicksOff);
        Game->SetBoolField(TEXT("hidden_h"),S.Hidden->IsHidden()); Game->SetBoolField(TEXT("hidden_e"),S.Eager->IsHidden());
        Game->SetBoolField(TEXT("hierarchy_frozen_h"),FigureH->HiddenHierarchyFrozen());
        const bool NoFog=FParse::Param(FCommandLine::Get(),TEXT("EINoUnitFog"));
        Game->SetBoolField(TEXT("unit_fog_disabled"),NoFog);
        Game->SetBoolField(TEXT("fogged_h"),S.Hidden->bFogged);Game->SetBoolField(TEXT("fogged_e"),S.Eager->bFogged);
        Game->SetBoolField(TEXT("script_hidden_h"),S.Hidden->bScriptHidden);Game->SetBoolField(TEXT("script_hidden_e"),S.Eager->bScriptHidden);
        Game->SetBoolField(TEXT("player_h"),S.Hidden->bPlayerUnit);Game->SetBoolField(TEXT("player_e"),S.Eager->bPlayerUnit);
        const bool ControlledVisibility=HierarchyControlledVisibility(S.bQualityPlacement,NoFog,S.Hidden->bFogged,S.Eager->bFogged,
            S.Hidden->bScriptHidden,S.Eager->bScriptHidden,S.Hidden->bPlayerUnit,S.Eager->bPlayerUnit);
        Game->SetBoolField(TEXT("controlled_visibility"),ControlledVisibility);
        Game->SetBoolField(TEXT("same_clip"),SameClip);
        Game->SetStringField(TEXT("clip_h"),FigureH->CurrentClip()); Game->SetStringField(TEXT("clip_e"),FigureE->CurrentClip());
        Game->SetNumberField(TEXT("time_h"),FigureH->ClipTime()); Game->SetNumberField(TEXT("time_e"),FigureE->ClipTime());
        Game->SetNumberField(TEXT("clock_error"),ClockError); Game->SetNumberField(TEXT("rate_error"),RateError);
        Game->SetNumberField(TEXT("world_error_cm"),GameError); S.Result->SetObjectField(Name+TEXT("_game"),Game);
        if (!ControlledVisibility || !TicksOff || !SameClip || ClockError>.0001 || RateError>.0001 || GameError>.01 || S.Hidden->IsHidden() || S.Eager->IsHidden())
        { S.Error=TEXT("fixture game pose/clock/tick/visibility drift before render-history observation"); return; }
        TArray<FEIHierarchyProbeState::FProxy> A,B;
        auto Collect=[](UEIFigureComponent* Figure,TArray<FEIHierarchyProbeState::FProxy>& Out)
        {
            for (auto* Part:HierarchyParts(Figure))
                Out.Add({Part->SceneProxy,Part->IsVisible() && !Part->bHiddenInGame && Part->GetStaticMesh()!=nullptr});
        };
        Collect(FigureH,A); Collect(FigureE,B);
        int32 VisibleH=0,VisibleE=0;
        for(const auto& Entry:A) VisibleH+=Entry.bCPUVisible;
        for(const auto& Entry:B) VisibleE+=Entry.bCPUVisible;
        Game->SetBoolField(TEXT("has_detailed_head_h"),FigureH->HasDetailedHead());
        Game->SetBoolField(TEXT("has_detailed_head_e"),FigureE->HasDetailedHead());
        Game->SetNumberField(TEXT("raw_components_h"),A.Num()); Game->SetNumberField(TEXT("raw_components_e"),B.Num());
        Game->SetNumberField(TEXT("cpu_visible_meshes_h"),VisibleH); Game->SetNumberField(TEXT("cpu_visible_meshes_e"),VisibleE);
        // This fixture uses the fixed original protagonist rig:17 rigid parts;
        // detailed head replaces hidden hd/hair with one actual visible face.
        const int32 ExpectedH=FigureH->HasDetailedHead()?18:17,ExpectedE=FigureE->HasDetailedHead()?18:17;
        const int32 ExpectedVisibleH=FigureH->HasDetailedHead()?16:17,ExpectedVisibleE=FigureE->HasDetailedHead()?16:17;
        if(A.Num()!=ExpectedH || B.Num()!=ExpectedE || VisibleH!=ExpectedVisibleH || VisibleE!=ExpectedVisibleE)
        { S.Error=TEXT("fixture raw/visible component counts differ from current rig and active detailed head"); return; }
        if(S.bClearView && !HierarchyObserveClearView(S.Hidden->GetWorld(),S,Name))return;
        const auto Sample=S.Pending;
        ENQUEUE_RENDER_COMMAND(EIHierarchyHistory)([Sample,A=MoveTemp(A),B=MoveTemp(B)](FRHICommandListImmediate&)
        {
            auto Read=[](const TArray<FEIHierarchyProbeState::FProxy>& Proxies,TArray<FEIHierarchyProbeState::FHistory>& Out)
            {
                for (const auto& Entry:Proxies)
                {
                    const auto* Proxy=Entry.Proxy;
                    auto& Row=Out.AddDefaulted_GetRef(); Row.bCPUVisible=Entry.bCPUVisible; Row.bProxy=Proxy!=nullptr;
                    if (!Proxy) continue;
                    Row.Current=Proxy->GetLocalToWorld();
                    Row.bPrevious=Proxy->GetScene().GetPreviousLocalToWorld(Proxy->GetPrimitiveSceneInfo(),Row.Previous);
                }
            };
            Read(A,Sample->A); Read(B,Sample->B);
        });
        Sample->Submitted=true; S.bAnySubmitted=true; S.Fence.BeginFence();
    });
}
bool HierarchyObserve(FEIHierarchyProbeState& S)
{
    if (!S.Pending) return true;
    if (!S.Pending->Submitted) return false;
    // TickHierarchy calls this outside OnEndDraw Broadcast. The submitted
    // sample owns its render work until the fence completes.
    S.Disarm();
    if (!S.Fence.IsFenceComplete()) return false;
    const auto& A=S.Pending->A; const auto& B=S.Pending->B;
    double Current=0,Previous=0; int32 Valid=0,Live=0,HiddenNull=0,MissingVisible=0,NullMismatch=0;
    bool bAll=A.Num()==B.Num() && !A.IsEmpty(),bVisibilityMatches=true;
    for (int32 I=0;I<FMath::Min(A.Num(),B.Num());++I)
    {
        bAll&=HierarchyProxyPairValid(A[I].bCPUVisible,B[I].bCPUVisible,A[I].bProxy,B[I].bProxy);
        bVisibilityMatches&=A[I].bCPUVisible==B[I].bCPUVisible;
        MissingVisible+=(A[I].bCPUVisible && !A[I].bProxy) || (B[I].bCPUVisible && !B[I].bProxy);
        NullMismatch+=A[I].bProxy!=B[I].bProxy;
        if (!A[I].bProxy || !B[I].bProxy)
        {
            HiddenNull+=!A[I].bCPUVisible && !B[I].bCPUVisible && !A[I].bProxy && !B[I].bProxy;
            continue; // already rejected above unless the matching pair is CPU-nonrendered
        }
        ++Live; bAll&=A[I].bPrevious==B[I].bPrevious;
        Current=FMath::Max(Current,HierarchyMatrixError(A[I].Current,B[I].Current));
        if (A[I].bPrevious && B[I].bPrevious) { ++Valid; Previous=FMath::Max(Previous,HierarchyMatrixError(A[I].Previous,B[I].Previous)); }
    }
    bAll&=Live>0;
    TSharedRef<FJsonObject> Row=MakeShared<FJsonObject>();
    Row->SetBoolField(TEXT("all_proxies_and_history_flags_match"),bAll);
    Row->SetNumberField(TEXT("part_count"),A.Num()); Row->SetNumberField(TEXT("previous_valid"),Valid);
    Row->SetBoolField(TEXT("cpu_visibility_matches"),bVisibilityMatches);
    Row->SetNumberField(TEXT("live_proxy_count"),Live); Row->SetNumberField(TEXT("matched_hidden_null_count"),HiddenNull);
    Row->SetNumberField(TEXT("missing_visible_proxy_count"),MissingVisible); Row->SetNumberField(TEXT("null_proxy_mismatch_count"),NullMismatch);
    Row->SetNumberField(TEXT("current_error_cm"),Current); Row->SetNumberField(TEXT("previous_error_cm"),Previous);
    S.Result->SetObjectField(S.PendingName,Row); ++S.HistoryChecks; S.PreviousValid+=Valid;
    if (!bAll || Current>.01 || Previous>.01) S.Error=TEXT("actual render current/previous transform mismatch");
    S.Pending.Reset(); return true;
}
bool HierarchyQualityReady(bool Projected,bool CompletePath,bool Walkable,bool OverlapFree,bool NavCorners,bool CapsuleCorners,bool Camera,bool SameAnimation,double PoseError,double ClockError)
{
    return Projected && CompletePath && Walkable && OverlapFree && NavCorners && CapsuleCorners && Camera && SameAnimation && PoseError<.01 && ClockError==0;
}
bool HierarchyChooseQualityContext(UWorld* World,FEIHierarchyProbeState& S,AEIUnit* Hero)
{
    // The legacy geometry/lifecycle oracle above remains at its original home.
    // Only the two controlled, tick-disabled twins enter this separate quality
    // context. Never hide/relocate scenery, the hero or other world actors.
    auto* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
    const ANavigationData* NavData=Nav?Nav->GetDefaultNavDataInstance():nullptr;
    auto* AI=Hero?Cast<AEIUnitAI>(Hero->GetController()):nullptr;
    if(!Nav || !NavData || !AI){S.Error=TEXT("quality context native navigation unavailable");return false;}
    const auto FilterClass=AI->GetDefaultNavigationFilterClass();
    const auto Filter=UNavigationQueryFilter::GetQueryFilter(*NavData,AI,FilterClass);
    if(!Filter){S.Error=TEXT("quality context native movement filter absent");return false;}
    UEIFigureComponent* H=S.Hidden->Figure;UEIFigureComponent* E=S.Eager->Figure;
    const auto BeforeH=HierarchyRaw(H),BeforeE=HierarchyRaw(E);
    const FString ClipH=H->CurrentClip(),ClipE=E->CurrentClip();
    const float ClockH=H->ClipTime(),ClockE=E->ClipTime(),RateH=H->ClipRate(),RateE=E->ClipRate();
    const FVector CentreOffset=S.Hidden->GetActorLocation()-S.Hidden->GetNavAgentLocation();
    float Radius=0,HalfHeight=0;S.Hidden->GetCapsuleComponent()->GetScaledCapsuleSize(Radius,HalfHeight);
    const FCollisionShape Capsule=FCollisionShape::MakeCapsule(Radius,HalfHeight);
    FCollisionQueryParams Query(SCENE_QUERY_STAT(EIHierarchyQualityPlacement),true);
    Query.AddIgnoredActor(S.Hidden.Get());Query.AddIgnoredActor(S.Eager.Get());
    const FVector Corners[]={FVector(-110,-50,0),FVector(110,-50,0),FVector(-110,90,0),FVector(110,90,0)};
    TArray<TSharedPtr<FJsonValue>> Attempts;bool Found=false;
    S.Result->SetNumberField(TEXT("quality_legacy_geometry_checks"),S.GeometryChecks);
    S.Result->SetStringField(TEXT("quality_navigation_filter"),FilterClass?FilterClass->GetPathName():TEXT("default"));
    S.Result->SetNumberField(TEXT("quality_capsule_radius_cm"),Radius);S.Result->SetNumberField(TEXT("quality_capsule_half_height_cm"),HalfHeight);
    HierarchyVector(*S.Result,TEXT("quality_measured_actor_nav_offset"),CentreOffset);
    // At most169 nearby native placements; no replay, animation tick, clip
    // reconstruction or new camera candidates. A valid body/movement envelope
    // still has to pass the original16camera/90ray and all later frame gates.
    for(int Ring=0;Ring<=6 && !Found;++Ring)for(int X=-Ring;X<=Ring && !Found;++X)for(int Y=-Ring;Y<=Ring && !Found;++Y)
    {
        if(Ring && FMath::Abs(X)!=Ring && FMath::Abs(Y)!=Ring)continue;
        auto Row=MakeShared<FJsonObject>();Attempts.Add(MakeShared<FJsonValueObject>(Row));
        const FVector Requested=S.LegacyHome-CentreOffset+FVector(X*300,Y*300,0);
        HierarchyVector(*Row,TEXT("requested_feet"),Requested);FNavLocation At;
        const bool Projected=Nav->ProjectPointToNavigation(Requested,At,FVector(80,80,300),NavData,Filter);
        Row->SetBoolField(TEXT("projected"),Projected);if(!Projected)continue;
        HierarchyVector(*Row,TEXT("projected_feet"),At.Location);
        FPathFindingQuery PathQuery(AI,*NavData,Hero->GetNavAgentLocation(),At.Location,Filter);PathQuery.SetAllowPartialPaths(false);
        const auto Path=Nav->FindPathSync(PathQuery);
        const bool CompletePath=Path.IsSuccessful() && Path.Path.IsValid() && !Path.Path->IsPartial() && Path.Path->GetPathPoints().Num()>=2;
        Row->SetBoolField(TEXT("complete_filtered_path"),CompletePath);if(!CompletePath)continue;
        Row->SetNumberField(TEXT("complete_path_points"),Path.Path->GetPathPoints().Num());
        Row->SetNumberField(TEXT("complete_path_length_cm"),Path.Path->GetLength());
        FHitResult Floor;
        const bool FloorHit=World->SweepSingleByChannel(Floor,At.Location+CentreOffset+FVector(0,0,100),At.Location+CentreOffset-FVector(0,0,100),FQuat::Identity,ECC_Pawn,Capsule,Query);
        const bool Walkable=FloorHit && !Floor.bStartPenetrating && S.Hidden->GetCharacterMovement()->IsWalkable(Floor);
        Row->SetBoolField(TEXT("walkable_capsule_floor"),Walkable);if(!Walkable)continue;
        HierarchyVector(*Row,TEXT("floor_impact"),Floor.ImpactPoint);HierarchyVector(*Row,TEXT("floor_normal"),Floor.ImpactNormal);
        const FVector Home=Floor.Location+FVector(0,0,2),Feet=Home-CentreOffset;
        HierarchyVector(*Row,TEXT("grounded_actor"),Home);HierarchyVector(*Row,TEXT("grounded_feet"),Feet);
        const bool OverlapFree=!World->OverlapBlockingTestByChannel(Home,FQuat::Identity,ECC_Pawn,Capsule,Query);
        Row->SetBoolField(TEXT("capsule_overlap_free"),OverlapFree);if(!OverlapFree)continue;
        bool NavCorners=true,CapsuleCorners=true;TArray<TSharedPtr<FJsonValue>> Traversals;
        for(const FVector& Corner:Corners)
        {
            auto Check=MakeShared<FJsonObject>();FVector Boundary;FNavLocation End;
            const bool EndProjected=Nav->ProjectPointToNavigation(Feet+Corner,End,FVector(2,2,30),NavData,Filter);
            const bool NavClear=EndProjected && !UNavigationSystemV1::NavigationRaycast(World,Feet,Feet+Corner,Boundary,FilterClass,AI);
            const bool CapsuleClear=!World->OverlapBlockingTestByChannel(Home+Corner,FQuat::Identity,ECC_Pawn,Capsule,Query) &&
                !World->SweepTestByChannel(Home,Home+Corner,FQuat::Identity,ECC_Pawn,Capsule,Query);
            NavCorners&=NavClear;CapsuleCorners&=CapsuleClear;
            HierarchyVector(*Check,TEXT("offset"),Corner);HierarchyVector(*Check,TEXT("feet_from"),Feet);HierarchyVector(*Check,TEXT("feet_to"),Feet+Corner);
            Check->SetBoolField(TEXT("endpoint_projected"),EndProjected);if(EndProjected)HierarchyVector(*Check,TEXT("projected_endpoint"),End.Location);
            Check->SetBoolField(TEXT("native_nav_clear"),NavClear);Check->SetBoolField(TEXT("capsule_traversal_clear"),CapsuleClear);
            Traversals.Add(MakeShared<FJsonValueObject>(Check));
        }
        Row->SetArrayField(TEXT("corner_traversals"),Traversals);
        Row->SetBoolField(TEXT("all_nav_corners_clear"),NavCorners);Row->SetBoolField(TEXT("all_capsule_corners_clear"),CapsuleCorners);
        if(!NavCorners || !CapsuleCorners)continue;
        // Only these controlled twins move. Their authored pose/clip/clock must
        // remain identical, apart from the explicit common world translation.
        S.Home=Home;S.Hidden->SetActorLocation(Home);S.Eager->SetActorLocation(Home);
        auto ExpectedH=BeforeH,ExpectedE=BeforeE;const FVector Delta=Home-S.LegacyHome;
        for(auto* Expected:{&ExpectedH,&ExpectedE})for(auto& Part:*Expected)Part.AddToTranslation(Delta);
        const double Pose=FMath::Max(HierarchyError(ExpectedH,HierarchyRaw(H)),HierarchyError(ExpectedE,HierarchyRaw(E)));
        const double Clock=FMath::Max(FMath::Abs(ClockH-H->ClipTime()),FMath::Abs(ClockE-E->ClipTime()));
        const bool SameAnimation=ClipH==H->CurrentClip() && ClipE==E->CurrentClip() && RateH==H->ClipRate() && RateE==E->ClipRate();
        Row->SetNumberField(TEXT("rebase_pose_error_cm"),Pose);Row->SetNumberField(TEXT("clock_error"),Clock);Row->SetBoolField(TEXT("same_authored_animation"),SameAnimation);
        if(Pose>=.01 || Clock!=0 || !SameAnimation){S.Error=TEXT("quality placement changed authored pose or clock");break;}
        const bool Camera=HierarchyChooseClearCamera(World,S);Row->SetBoolField(TEXT("full90_camera_clear"),Camera);
        if(!Camera)
        {
            if(S.Error!=TEXT("observer camera is physically occluded") && S.Error!=TEXT("observer movement-envelope framing unavailable"))break;
            S.Error.Reset();continue;
        }
        Found=HierarchyQualityReady(Projected,CompletePath,Walkable,OverlapFree,NavCorners,CapsuleCorners,Camera,SameAnimation,Pose,Clock);
        if(Found){S.Result->SetObjectField(TEXT("quality_selected_placement"),Row);HierarchyVector(*S.Result,TEXT("quality_home"),S.Home);}
    }
    S.Result->SetArrayField(TEXT("quality_placement_attempts"),Attempts);S.Result->SetBoolField(TEXT("quality_context_found"),Found);
    if(!Found && S.Error.IsEmpty())S.Error=TEXT("no native clear quality context satisfies complete placement and full90 rays");
    return Found;
}

void HierarchyScreenshot(const FString& Output,const TCHAR* Name)
{
    FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(Output,TEXT(""))+Name+TEXT(".png"),false,false);
}
}

void UEIFigurePoseProbeSubsystem::TickHierarchy(float DeltaSeconds)
{
    Age+=DeltaSeconds;
    if (!Hierarchy) Hierarchy=MakeShared<FEIHierarchyProbeState>();
    auto& S=*Hierarchy;
    auto Finish=[&]()
    {
        // Also disarm callbacks that returned an error without a Pending sample.
        // This runs on the game thread after Broadcast has returned.
        S.Disarm();
        // An armed delegate with no submission owns no render work: cancel it
        // before serializing timeout/error. Submitted proxy reads MUST still
        // finish their fence before any fixture actor can be destroyed.
        if (S.Pending && !S.Pending->Submitted)
        {
            S.Pending.Reset(); S.bCancelledUnsubmitted=true;
        }
        else if (S.Pending && !HierarchyObserve(S)) return;
        if (auto* C=IConsoleManager::Get().FindConsoleVariable(TEXT("ei.FigureHiddenHierarchy"))) C->Set(S.OriginalCVar,ECVF_SetByConsole);
        EIDlss::Fields(*S.Result); EIRenderLighting::Fields(*S.Result);
        S.Result->SetStringField(TEXT("error"),S.Error);
        S.Result->SetNumberField(TEXT("geometry_error_cm"),S.GeometryError);
        S.Result->SetNumberField(TEXT("geometry_checks"),S.GeometryChecks);
        S.Result->SetNumberField(TEXT("history_checks"),S.HistoryChecks);
        S.Result->SetNumberField(TEXT("previous_valid_total"),S.PreviousValid);
        S.Result->SetBoolField(TEXT("cancelled_unsubmitted"),S.bCancelledUnsubmitted);
        S.Result->SetBoolField(TEXT("any_render_submitted"),S.bAnySubmitted);
        S.Result->SetBoolField(TEXT("pending_delegate_active"),S.EndDrawHandle.IsValid());
        S.Result->SetBoolField(TEXT("pending_observation"),S.Pending.IsValid());
        S.Result->SetNumberField(TEXT("suppressed_draw_callbacks"),S.SuppressedDraws);
        S.Result->SetNumberField(TEXT("pending_age_seconds"),S.PendingAt?GetWorld()->GetTimeSeconds()-S.PendingAt:0);
        FString Json; FJsonSerializer::Serialize(S.Result,TJsonWriterFactory<>::Create(&Json));
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output),true); FFileHelper::SaveStringToFile(Json,*Output);
        if (S.Hidden.IsValid()) S.Hidden->Destroy(); if (S.Eager.IsValid()) S.Eager->Destroy(); if (S.Camera.IsValid()) S.Camera->Destroy();
        bFinished=true; FPlatformMisc::RequestExit(false);
    };
    const bool bNoDrawDeadline=S.bNoDraw && S.Pending && GetWorld()->GetTimeSeconds()-S.PendingAt>.5;
    if (Age>60 || bNoDrawDeadline) { S.Error=TEXT("hierarchy probe exceeded bounded runtime"); Finish(); return; }
    if (!S.Error.IsEmpty()) { Finish(); return; }
    if (!HierarchyObserve(S)) return;
    if (!S.Error.IsEmpty()) { Finish(); return; }
    if (S.Phase==0)
    {
        AEIUnit* Hero=AEIPlayGameMode::MainHero(this); if (!Hero && Age<15) return;
        auto* CVar=IConsoleManager::Get().FindConsoleVariable(TEXT("ei.FigureHiddenHierarchy"));
        if (!Hero || !Hero->Figure || !CVar) { S.Error=TEXT("hero or experiment CVar absent"); Finish(); return; }
        int32 Expected=-1;
        if (!FParse::Value(FCommandLine::Get(),TEXT("EIFigureHierarchyExpected="),Expected) || Expected<0 || Expected>1)
        { S.Error=TEXT("explicit expected hierarchy CVar missing"); Finish(); return; }
        if (CVar->GetInt()!=Expected)
        {
            if (Age<5) return;
            S.Error=TEXT("expected hierarchy CVar not ready before fixture setup"); Finish(); return;
        }
        S.OriginalCVar=CVar->GetInt(); S.Result->SetNumberField(TEXT("requested_cvar"),S.OriginalCVar);
        S.Result->SetNumberField(TEXT("expected_cvar"),Expected); S.Result->SetBoolField(TEXT("startup_cvar_ready"),true);
        S.Home=Hero->GetActorLocation()+FVector(300,0,0); S.LegacyHome=S.Home;
        for (int32 I=0;I<2;++I)
        {
            const FTransform At(FRotator::ZeroRotator,S.Home);
            AEIUnit* U=GetWorld()->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),At,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            U->AutoPossessAI=EAutoPossessAI::Disabled; U->SetActorTickEnabled(false);
            U->Figure->SetComponentTickEnabled(false); U->GetCharacterMovement()->SetComponentTickEnabled(false);
            if (auto* N=U->FindComponentByClass<UNavigationInvokerComponent>()) N->UnregisterComponent();
            U->FinishSpawning(At); U->SetActorEnableCollision(false);
            // BeginPlay registration can re-enable bStartWithTickEnabled. Make
            // the controlled twin manual only AFTER registration has finished.
            auto Before=MakeShared<FJsonObject>();
            Before->SetBoolField(TEXT("actor"),U->IsActorTickEnabled());
            Before->SetBoolField(TEXT("figure"),U->Figure->IsComponentTickEnabled());
            Before->SetBoolField(TEXT("movement"),U->GetCharacterMovement()->IsComponentTickEnabled());
            S.Result->SetObjectField(FString::Printf(TEXT("ticks_after_finish_before_disable_%d"),I),Before);
            U->SetActorTickEnabled(false); U->Figure->SetComponentTickEnabled(false);
            U->GetCharacterMovement()->SetComponentTickEnabled(false);
            const bool TicksOff=!U->IsActorTickEnabled() && !U->Figure->IsComponentTickEnabled() && !U->GetCharacterMovement()->IsComponentTickEnabled();
            S.Result->SetBoolField(FString::Printf(TEXT("registered_ticks_off_%d"),I),TicksOff);
            if (!TicksOff) S.Error=TEXT("post-registration fixture ticks still enabled");
            if (I==0) S.Hidden=U; else S.Eager=U;
            if (!U->SetupGear(Hero->SpawnRecord)) S.Error=TEXT("real imported figure setup failed");
        }
        if (!S.Error.IsEmpty()) { Finish(); return; }
        UEIFigureComponent* H=S.Hidden->Figure; UEIFigureComponent* E=S.Eager->Figure;
        E->SetHiddenPoseDeferred(false); S.Walk=H->FindClip({TEXT("cwalk"),TEXT("cwalk01")});
        if (S.Walk.IsEmpty() || H->PartNames().IsEmpty()) { S.Error=TEXT("real walking clip or parts absent"); Finish(); return; }
        H->Resume(S.Walk,1,.123f); E->Resume(S.Walk,1,.123f); S.RootLocal=H->GetRelativeTransform();
        auto Move=[&](const FVector& Offset,const FRotator& Rot,const FVector& Scale)
        { for (auto* U:{S.Hidden.Get(),S.Eager.Get()}) { U->SetActorLocationAndRotation(S.Home+Offset,Rot); U->SetActorScale3D(Scale); } };
        auto Tick=[&]() { H->TickComponent(.05f,LEVELTICK_All,nullptr); E->TickComponent(.05f,LEVELTICK_All,nullptr); };
        auto Compare=[&](const TCHAR* Name)
        {
            const double Error=HierarchyError(HierarchyRaw(H),HierarchyRaw(E));
            S.Result->SetNumberField(Name,Error); S.GeometryError=FMath::Max(S.GeometryError,Error); ++S.GeometryChecks;
        };
        const FString Part=H->PartNames().Contains(TEXT("hd"))?TEXT("hd"):H->PartNames()[0];
        FVector A,B; float RA=0,RB=0;
        S.Hidden->SetActorHiddenInGame(true); S.Eager->SetActorHiddenInGame(true); Tick();
        const auto Frozen=HierarchyRaw(H); S.Result->SetBoolField(TEXT("frozen_before_move"),H->HiddenHierarchyFrozen());
        Move(FVector(80,20,35),FRotator(0,41,0),FVector(1.15,.9,1.3));
        S.Result->SetNumberField(TEXT("raw_hidden_parent_drift_cm"),HierarchyError(Frozen,HierarchyRaw(H)));
        S.Result->SetNumberField(TEXT("logical_root_local_error_cm"),HierarchyTransformError(H->GetRelativeTransform(),S.RootLocal));
        if (!H->PartPoint(Part,A,RA) || !E->PartPoint(Part,B,RB)) S.Error=TEXT("first geometry point missing");
        S.GeometryError=FMath::Max(S.GeometryError,FVector::Dist(A,B)+FMath::Abs(RA-RB)*100); Compare(TEXT("first_query_error_cm"));
        // No animation tick here: bPosePending is now false. A second parent
        // movement/query must still see the exact current world transform.
        Move(FVector(-40,90,5),FRotator(0,-63,0),FVector(.95,1.1,1.2));
        if (!H->PartBoxPoint(Part,FVector(0,-1,1),A) || !E->PartBoxPoint(Part,FVector(0,-1,1),B)) S.Error=TEXT("second geometry point missing");
        S.GeometryError=FMath::Max(S.GeometryError,FVector::Dist(A,B)); Compare(TEXT("second_same_frame_query_error_cm"));
        Tick(); Move(FVector(20,-50,15),FRotator(0,23,0),FVector(1.05,.85,1.25));
        const float Clock=H->ClipTime(); FBox Box; bool bHead=false; float Height=0;
        H->RenderedHeadBounds(Box,bHead,Height); E->RenderedHeadBounds(Box,bHead,Height);
        S.Result->SetNumberField(TEXT("read_only_clock_error"),FMath::Abs(H->ClipTime()-Clock));
        // Rendered bounds thaw only hierarchy, not animation. Explicit geometry
        // then samples the pending authored pose before exact comparison.
        H->Parts(); E->Parts(); Compare(TEXT("bounds_then_pose_error_cm"));
        Tick(); CVar->Set(0,ECVF_SetByConsole); H->TickComponent(0,LEVELTICK_All,nullptr);
        S.Result->SetBoolField(TEXT("disabled_while_hidden_thawed"),!H->HiddenHierarchyFrozen()); CVar->Set(S.OriginalCVar,ECVF_SetByConsole);
        // Hidden rendering contributors remain live; the experiment must
        // decline them rather than leaving stale shadow/GI geometry behind.
        auto HP=HierarchyParts(H); auto EP=HierarchyParts(E);
        HP[0]->SetCastHiddenShadow(true); EP[0]->SetCastHiddenShadow(true); Tick();
        S.Result->SetBoolField(TEXT("hidden_shadow_declined"),!H->HiddenHierarchyFrozen());
        HP[0]->SetCastHiddenShadow(false); EP[0]->SetCastHiddenShadow(false);
        HP[0]->SetAffectIndirectLightingWhileHidden(true); EP[0]->SetAffectIndirectLightingWhileHidden(true); Tick();
        S.Result->SetBoolField(TEXT("hidden_gi_declined"),!H->HiddenHierarchyFrozen());
        HP[0]->SetAffectIndirectLightingWhileHidden(false); EP[0]->SetAffectIndirectLightingWhileHidden(false);
        const uint8 Wounds[]={1,0,0,0,0,0}; H->SetWounds(Wounds); E->SetWounds(Wounds);
        H->SetStealth(.4f); E->SetStealth(.4f); H->SetStealth(0); E->SetStealth(0);
        Tick(); H->SetSevered(1,false); E->SetSevered(1,false); Compare(TEXT("sever_error_cm"));
        H->SetSevered(0,false); E->SetSevered(0,false);
        Tick();
        // Diagnostic only. Do NOT synchronize the hidden pose before rebuilding:
        // retain the exact OFF failure, and observe actual surviving children.
        TArray<TWeakObjectPtr<UStaticMeshComponent>> OldFaceH,OldFaceE;
        TArray<FTransform> OldWorldH,OldWorldE;
        auto Faces=[](UEIFigureComponent* Figure,TArray<TWeakObjectPtr<UStaticMeshComponent>>& Out,TArray<FTransform>& Poses)
        {
            for (auto* Part:HierarchyParts(Figure))
                if (Part->GetAttachParent() && Part->GetAttachParent()!=Figure)
                { Out.Add(Part); Poses.Add(Part->GetComponentTransform()); }
        };
        Faces(H,OldFaceH,OldWorldH); Faces(E,OldFaceE,OldWorldE);
        S.Result->SetNumberField(TEXT("rebuild_old_nested_faces_h"),OldFaceH.Num());
        S.Result->SetNumberField(TEXT("rebuild_old_nested_faces_e"),OldFaceE.Num());
        S.Result->SetNumberField(TEXT("rebuild_raw_meshes_before_h"),HierarchyParts(H).Num());
        S.Result->SetNumberField(TEXT("rebuild_raw_meshes_before_e"),HierarchyParts(E).Num());
        S.Result->SetNumberField(TEXT("rebuild_old_face_error_before_cm"),HierarchyError(OldWorldH,OldWorldE));
        S.Result->SetStringField(TEXT("rebuild_before_clip_h"),H->CurrentClip());
        S.Result->SetStringField(TEXT("rebuild_before_clip_e"),E->CurrentClip());
        S.Result->SetNumberField(TEXT("rebuild_before_time_h"),H->ClipTime());
        S.Result->SetNumberField(TEXT("rebuild_before_time_e"),E->ClipTime());
        if (!S.Hidden->SetupGear(Hero->SpawnRecord) || !S.Eager->SetupGear(Hero->SpawnRecord)) S.Error=TEXT("gear rebuild failed");
        H->Resume(S.Walk,1,.321f); E->Resume(S.Walk,1,.321f);
        S.Result->SetStringField(TEXT("rebuild_current_clip_h"),H->CurrentClip());
        S.Result->SetStringField(TEXT("rebuild_current_clip_e"),E->CurrentClip());
        S.Result->SetNumberField(TEXT("rebuild_current_time_h"),H->ClipTime());
        S.Result->SetNumberField(TEXT("rebuild_current_time_e"),E->ClipTime());
        S.Result->SetNumberField(TEXT("rebuild_current_rate_h"),H->ClipRate());
        S.Result->SetNumberField(TEXT("rebuild_current_rate_e"),E->ClipRate());
        TArray<FTransform> ActiveH,ActiveE,NewFaceH,NewFaceE;
        for (UStaticMeshComponent* ActivePart:H->Parts()) ActiveH.Add(ActivePart->GetComponentTransform());
        for (UStaticMeshComponent* ActivePart:E->Parts()) ActiveE.Add(ActivePart->GetComponentTransform());
        TArray<TWeakObjectPtr<UStaticMeshComponent>> ActiveFaceH,ActiveFaceE;
        Faces(H,ActiveFaceH,NewFaceH); Faces(E,ActiveFaceE,NewFaceE);
        S.Result->SetNumberField(TEXT("rebuild_current_parts_error_cm"),HierarchyError(ActiveH,ActiveE));
        S.Result->SetNumberField(TEXT("rebuild_current_face_error_cm"),HierarchyError(NewFaceH,NewFaceE));
        S.Result->SetNumberField(TEXT("rebuild_current_parts_h"),H->PartCount());
        S.Result->SetNumberField(TEXT("rebuild_current_parts_e"),E->PartCount());
        S.Result->SetNumberField(TEXT("rebuild_raw_meshes_after_h"),HierarchyParts(H).Num());
        S.Result->SetNumberField(TEXT("rebuild_raw_meshes_after_e"),HierarchyParts(E).Num());
        S.Result->SetBoolField(TEXT("rebuild_active_detail_h"),H->HasDetailedHead());
        S.Result->SetBoolField(TEXT("rebuild_active_detail_e"),E->HasDetailedHead());
        FQuat AuthH,AuthE;
        if(H->AuthoredPartRotation(TEXT("bd"),AuthH) && E->AuthoredPartRotation(TEXT("bd"),AuthE))
            S.Result->SetNumberField(TEXT("rebuild_authored_torso_error_rad"),AuthH.AngularDistance(AuthE));
        TArray<TSharedPtr<FJsonValue>> Survivors;
        for(int32 I=0;I<FMath::Max(OldFaceH.Num(),OldFaceE.Num());++I)
        {
            auto Entry=MakeShared<FJsonObject>();
            UStaticMeshComponent* SurvivorH=OldFaceH.IsValidIndex(I)?OldFaceH[I].Get():nullptr;
            UStaticMeshComponent* SurvivorE=OldFaceE.IsValidIndex(I)?OldFaceE[I].Get():nullptr;
            Entry->SetBoolField(TEXT("old_h_survives"),SurvivorH && SurvivorH->IsRegistered());
            Entry->SetBoolField(TEXT("old_e_survives"),SurvivorE && SurvivorE->IsRegistered());
            Entry->SetBoolField(TEXT("old_h_parent_is_figure"),SurvivorH && SurvivorH->GetAttachParent()==H);
            Entry->SetBoolField(TEXT("old_e_parent_is_figure"),SurvivorE && SurvivorE->GetAttachParent()==E);
            Entry->SetStringField(TEXT("old_h_component"),GetNameSafe(SurvivorH));
            Entry->SetStringField(TEXT("old_e_component"),GetNameSafe(SurvivorE));
            if(SurvivorH && SurvivorE)
            {
                Entry->SetNumberField(TEXT("old_face_error_after_cm"),HierarchyTransformError(SurvivorH->GetComponentTransform(),SurvivorE->GetComponentTransform()));
                Entry->SetNumberField(TEXT("old_h_world_change_cm"),HierarchyTransformError(SurvivorH->GetComponentTransform(),OldWorldH[I]));
                Entry->SetNumberField(TEXT("old_e_world_change_cm"),HierarchyTransformError(SurvivorE->GetComponentTransform(),OldWorldE[I]));
            }
            Survivors.Add(MakeShared<FJsonValueObject>(Entry));
        }
        S.Result->SetArrayField(TEXT("rebuild_old_face_survivors"),Survivors);
        // Preserve the original exact raw-render-child comparison and failure.
        Compare(TEXT("gear_rebuild_error_cm"));
        // A plain non-gear rebuild must also remove the prior portrait face
        // and clear its replacement indices. Exercise sever/reset so stale
        // indices cannot leave the new plain hd/hair hidden.
        const FEIUnitSpawn& Original=Hero->SpawnRecord;
        if (!S.Hidden->SetupFigure(Original.Template,Original.Texture,Original.Complexion,Original.Parts) ||
            !S.Eager->SetupFigure(Original.Template,Original.Texture,Original.Complexion,Original.Parts))
            S.Error=TEXT("plain figure lifecycle transition failed");
        H->SetSevered(1,false); E->SetSevered(1,false); H->SetSevered(0,false); E->SetSevered(0,false);
        bool PlainShownH=true,PlainShownE=true;
        for (UStaticMeshComponent* Plain:H->Parts()) PlainShownH&=Plain->IsVisible();
        for (UStaticMeshComponent* Plain:E->Parts()) PlainShownE&=Plain->IsVisible();
        S.Result->SetBoolField(TEXT("plain_has_detail_h"),H->HasDetailedHead()); S.Result->SetBoolField(TEXT("plain_has_detail_e"),E->HasDetailedHead());
        S.Result->SetBoolField(TEXT("plain_all_current_parts_shown_h"),PlainShownH); S.Result->SetBoolField(TEXT("plain_all_current_parts_shown_e"),PlainShownE);
        S.Result->SetNumberField(TEXT("plain_raw_components_h"),HierarchyParts(H).Num()); S.Result->SetNumberField(TEXT("plain_raw_components_e"),HierarchyParts(E).Num());
        S.Result->SetNumberField(TEXT("plain_current_parts_h"),H->PartCount()); S.Result->SetNumberField(TEXT("plain_current_parts_e"),E->PartCount());
        Compare(TEXT("plain_figure_transition_error_cm"));
        if (!S.Hidden->SetupGear(Original) || !S.Eager->SetupGear(Original)) S.Error=TEXT("restored gear lifecycle transition failed");
        H->Resume(S.Walk,1,.321f); E->Resume(S.Walk,1,.321f);
        S.Result->SetBoolField(TEXT("restored_has_detail_h"),H->HasDetailedHead()); S.Result->SetBoolField(TEXT("restored_has_detail_e"),E->HasDetailedHead());
        S.Result->SetNumberField(TEXT("restored_raw_components_h"),HierarchyParts(H).Num()); S.Result->SetNumberField(TEXT("restored_raw_components_e"),HierarchyParts(E).Num());
        Compare(TEXT("restored_gear_transition_error_cm"));
        Move(FVector::ZeroVector,FRotator::ZeroRotator,FVector::OneVector);
        S.Hidden->SetActorHiddenInGame(false); S.Eager->SetActorHiddenInGame(false); Compare(TEXT("same_frame_reveal_error_cm"));
        S.Result->SetNumberField(TEXT("clock_error"),FMath::Abs(H->ClipTime()-E->ClipTime()));
        if (S.GeometryError>.01) S.Error=TEXT("geometry differs from eager imported twin");
        if (!S.Error.IsEmpty()) { Finish(); return; }
        S.bClearView=FParse::Param(FCommandLine::Get(),TEXT("EIFigureHierarchyClearView"));
        S.Result->SetBoolField(TEXT("clear_view_required"),S.bClearView);
        S.bQualityPlacement=FParse::Param(FCommandLine::Get(),TEXT("EIFigureHierarchyQualityPlacement"));
        S.Result->SetBoolField(TEXT("quality_context_required"),S.bQualityPlacement);
        if(S.bQualityPlacement && !S.bClearView){S.Error=TEXT("quality placement requires clear-view gate");Finish();return;}
        S.Camera=GetWorld()->SpawnActor<ACameraActor>(S.Home+FVector(-450,-450,230),FRotator::ZeroRotator);
        if (S.Camera.IsValid())
        {
            S.Camera->SetActorRotation((S.Home-S.Camera->GetActorLocation()).Rotation()); S.Camera->GetCameraComponent()->SetFieldOfView(50);
            if(S.bQualityPlacement){S.Phase=8;return;}
            if(S.bClearView && !HierarchyChooseClearCamera(GetWorld(),S)){Finish();return;}
            if (auto* PC=GetWorld()->GetFirstPlayerController()) PC->SetViewTarget(S.Camera.Get());
        }
        S.WaitFrames=3; S.Phase=1; return;
    }
    if (!S.Hidden.IsValid() || !S.Eager.IsValid()) { S.Error=TEXT("fixture actor lost"); Finish(); return; }
    UEIFigureComponent* H=S.Hidden->Figure; UEIFigureComponent* E=S.Eager->Figure;
    if(S.Phase==8)
    {
        // Await real initial nav tiles without repeating or changing any of
        // the completed legacy geometry/lifecycle oracle above.
        auto* Hero=AEIPlayGameMode::MainHero(this);
        auto* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());FNavLocation Ready;
        if((!Hero || !Nav || !Nav->ProjectPointToNavigation(Hero->GetNavAgentLocation(),Ready,FVector(100,100,300))) && Age<15)return;
        if(!HierarchyChooseQualityContext(GetWorld(),S,Hero)){Finish();return;}
        if(auto* PC=GetWorld()->GetFirstPlayerController())PC->SetViewTarget(S.Camera.Get());
        S.WaitFrames=3;S.Phase=1;return;
    }
    if (S.WaitFrames-->0) return;
    if (S.Phase==1) { HierarchyCapture(this,GetWorld(),S,TEXT("warm_history")); S.Phase=2; return; }
    if (S.Phase==2)
    {
        S.Hidden->SetActorHiddenInGame(true); S.Eager->SetActorHiddenInGame(true);
        H->TickComponent(.15f,LEVELTICK_All,nullptr); E->TickComponent(.15f,LEVELTICK_All,nullptr);
        for (auto* U:{S.Hidden.Get(),S.Eager.Get()}) U->SetActorLocationAndRotation(S.Home+FVector(60,0,0),FRotator(0,45,0));
        S.Hidden->SetActorHiddenInGame(false); S.Eager->SetActorHiddenInGame(false);
        HierarchyCapture(this,GetWorld(),S,TEXT("same_frame_reveal_history")); HierarchyScreenshot(Output,TEXT(".short-reveal")); S.Phase=3; return;
    }
    if (S.Phase==3) { HierarchyCapture(this,GetWorld(),S,TEXT("same_frame_reveal_next_history")); S.Phase=4; return; }
    if (S.Phase==4)
    {
        S.Hidden->SetActorHiddenInGame(true); S.Eager->SetActorHiddenInGame(true);
        H->TickComponent(.1f,LEVELTICK_All,nullptr); E->TickComponent(.1f,LEVELTICK_All,nullptr);
        for (auto* U:{S.Hidden.Get(),S.Eager.Get()}) U->SetActorLocation(S.Home+FVector(-20-S.LongFrames*10,40,0));
        if (++S.LongFrames<5) return;
        S.Hidden->SetActorHiddenInGame(false); S.Eager->SetActorHiddenInGame(false);
        HierarchyCapture(this,GetWorld(),S,TEXT("long_hidden_reveal_history")); HierarchyScreenshot(Output,TEXT(".long-reveal")); S.Phase=5; return;
    }
    if (S.Phase==5)
    {
        if (S.Camera.IsValid()) S.Camera->AddActorWorldOffset(FVector(20,15,0));
        HierarchyCapture(this,GetWorld(),S,TEXT("long_hidden_reveal_next_history")); S.Phase=6; return;
    }
    if (S.Phase==6)
    {
        if(S.bClearView && !HierarchyObserveClearView(GetWorld(),S,TEXT("moving_camera_screenshot"))){Finish();return;}
        HierarchyScreenshot(Output,TEXT(".moving-camera")); S.WaitFrames=3; S.Phase=7; return;
    }
    if (S.Phase==7)
    {
        if (S.HistoryChecks!=5 || S.PreviousValid==0) S.Error=TEXT("render motion-history observations missing");
        Finish();
    }
}
