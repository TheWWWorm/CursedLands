// Opt-in loaded-actor probe. No movement/animation behavior is replaced here.
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/DamageEvents.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIGroundMarks.h"
#include "EIGridNav.h"
#include "EIFormats_spells.h"
#include "EISpells.h"
#include "EIOptions.h"
#include "EIDirectInput.h"
#include "EINavAreas.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "Dom/JsonObject.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/SceneCapture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "ImageUtils.h"
#include "Misc/FileHelper.h"
#include "PrimitiveSceneProxy.h"
#include "RenderCommandFence.h"
#include "RenderingThread.h"
#include "Serialization/BufferArchive.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#endif

struct FEIDirectMotionProbe
{
    FString Case,Error,LockClip,NavFilter;
    FVector Home=FVector::ZeroVector,NavFeet=FVector::ZeroVector,NavEnd=FVector::ZeroVector;
    int32 NavAttempts=0,NavCandidates=0,NavProjected=0,NavRays=0,NavClear=0;
    float PathYaw=0,CorridorLength=550;
    int32 NavDryRejected=0,NavRateRejected=0,RecoveryRepositions=0;
    int32 Step=0,Direction=0,Orders=0,Started=0,Swings=0;
    // CL-130: the held steering, fed to the direct-control axes every frame (GamepadStep clears them), as the
    // footprints case does. A simulated InputKey press left IsInputKeyDown false (raw value 1, never held), so the
    // legs never moved.
    FVector2D Held=FVector2D::ZeroVector;
    double Start=0,Next=0,ActionAt=0;
    float Mana=0,Cost=0,LockTravel=0,RecoveryRatio=0,Spent0=0,LastSpent=0,ManaAdded=0,BeforeFireMana=0,BeforeFireSpent=0;
    int32 RecoverySamples=0;
    struct FResult
    {
        int32 Casts, Swings;
        float Health, ManaDelta, RunSpent;
    };
    TOptional<FResult> Result;
    bool bActionSeen=false,bLockSeen=false,bCastPending=false;
    struct FootprintRow
    {
        int32 Frames=0, Prints=0, SteeredFrames=0, StepEvents=0;
        float Travel=0, MinYaw=0, MaxYaw=0;
        FString GridStats;
    } FootprintRows[4];
    TWeakObjectPtr<AEIGroundMarks> Marks;
    int32 StartPrints=0, StartSteps=0;
    struct Observer { bool Success=false,SameFrame=false,Completed=false; float ClockError=0; double WorldError=0,RenderError=0; int32 Parts=0,RenderParts=0; } Observers[4];
    // CL-223 (hit / run_hit): a blow while steering forward: the clip it plays, the travel and the lowest steer
    // speed while it lasts, the steer scale under it.
    FString HitClip;
    float HitDamage=0,HitTravel=0,HitMinSpeed=TNumericLimits<float>::Max(),HitBaseline=0,HitMinScale=TNumericLimits<float>::Max();
    int32 HitFrames=0;
    FVector HitFrom=FVector::ZeroVector;
    // CL-250: the baseline's last sample and the steady frames in a row behind it.
    float BaselinePrev=-1;
    int32 BaselineSteady=0,BaselineWait=0;
    struct Row { int32 Samples=0; float ObservedPayment=0,ImportedRunSpeed=0,MaxObservedSpeed=0,MinRunThreshold=TNumericLimits<float>::Max(),SlowRunSpent=0,BaselineSpeed=0,ImportedWalkSpeed=0,Ratio=0,LegDelta=0,TorsoError=0,Travel=0,RelativeAngle=0,RelativeAngleError=0; } Rows[4];
};

namespace
{
const FKey MotionKeys[]={EKeys::W,EKeys::D,EKeys::S,EKeys::A};
const float MotionAngleOffsets[]={0,90,180,-90};
const FVector2D MotionAxes[]={{0,1},{1,0},{0,-1},{-1,0}};

// The probe compares actual velocity to the imported gait. A dry, traversable ray can still change
// speed at a cell boundary (483/512 on zone1's uphill run). Ask the same grid as direct steering
// before placing the actor. A five-centimetre sample is a tenth of a navigation cell.
bool MotionKeepsGaitRate(const ei::nav::Grid& Grid, const FVector& Start, const FVector& End, int32 MoveClass)
{
    const auto Metres=[](const FVector& At) { return ei::Vec2{float(At.X/100.0),float(-At.Y/100.0)}; };
    const int32 Steps=FMath::CeilToInt32(FVector::Dist2D(Start,End)/5.0);
    ei::Vec2 From=Metres(Start);
    for(int32 I=1;I<=Steps;++I)
    {
        const ei::Vec2 To=Metres(FMath::Lerp(Start,End,double(I)/Steps));
        if(Grid.stepFactor(From,To,MoveClass)!=1.0) return false;
        From=To;
    }
    return true;
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMotionGaitRateTest, "CursedLands.Direct.MotionGaitRate",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIMotionGaitRateTest::RunTest(const FString& Parameters)
{
    // Both ends are dry and walkable. A 30 cm rise in the middle changes the rate in either direction.
    ei::nav::CellSource Cells;
    Cells.quadsX=Cells.quadsY=32;
    Cells.vertexWidth=33;
    Cells.maxAltitude=51.1;
    Cells.ground.assign(32*32,0);
    Cells.costOf.fill(2);
    Cells.heights.assign(33*33,0.f);
    for(int32 Y=0;Y<33;++Y)
        for(int32 X=16;X<33;++X) Cells.heights[Y*33+X]=.3f;
    const auto Grid=MakeUnique<ei::nav::Grid>();
    if(!TestTrue(TEXT("built terrain"),Grid->build(Cells,{}))) return false;
    const FVector Low(600,-1000,0),High(2200,-1000,30);
    TestTrue(TEXT("level ground"),MotionKeepsGaitRate(*Grid,Low,FVector(1300,-1000,0),ei::nav::WalkClass));
    TestFalse(TEXT("uphill"),MotionKeepsGaitRate(*Grid,Low,High,ei::nav::WalkClass));
    TestFalse(TEXT("downhill"),MotionKeepsGaitRate(*Grid,High,Low,ei::nav::WalkClass));
    return true;
}
#endif

// Separate observer pass: render the EXISTING actual rigid parts, including the
// detailed head/held weapon descendants. No player-camera, input, pose, clock,
// transform, material, replay or animation-state changes.
void MotionObserverCapture(AEIUnit* Unit,FEIDirectMotionProbe::Observer& Row,const FString& Output)
{
    UWorld* World=Unit->GetWorld(); UEIFigureComponent* Figure=Unit->Figure;
    const float Clock=Figure->ClipTime(); const uint64 Frame=GFrameCounter;
    TArray<USceneComponent*> Children; Figure->GetChildrenComponents(true,Children);
    TArray<UStaticMeshComponent*> Parts; TArray<FTransform> Before; FBox Bounds(ForceInit);
    for (auto* Child:Children)
        if (auto* Part=Cast<UStaticMeshComponent>(Child);Part && Part->IsVisible() && Part->GetStaticMesh())
        { Parts.Add(Part); Before.Add(Part->GetComponentTransform()); Bounds+=Part->Bounds.GetBox(); }
    Row.Parts=Parts.Num(); if (Parts.IsEmpty() || !Bounds.IsValid) return;
    const FVector Centre=Bounds.GetCenter(); const float Distance=FMath::Max(300.f,float(Bounds.GetSize().GetMax())*2.4f);
    const FVector Position=Centre+(Unit->GetActorForwardVector()*.8+Unit->GetActorRightVector()*.6)*Distance+FVector(0,0,Distance*.12);
    ASceneCapture2D* Observer=World->SpawnActor<ASceneCapture2D>(Position,(Centre-Position).Rotation()); if (!Observer) return;
    auto* Capture=Observer->GetCaptureComponent2D();
    Capture->bCaptureEveryFrame=false; Capture->bCaptureOnMovement=false;
    Capture->PrimitiveRenderMode=ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
    Capture->CaptureSource=ESceneCaptureSource::SCS_FinalColorLDR; Capture->FOVAngle=45;
    for (auto* Part:Parts) Capture->ShowOnlyComponent(Part);
    UTextureRenderTarget2D* Target=NewObject<UTextureRenderTarget2D>(Observer);
    Target->ClearColor=FLinearColor(.025f,.025f,.025f,1); Target->RenderTargetFormat=RTF_RGBA8;
    Target->InitAutoFormat(1080,1440); Target->UpdateResourceImmediate(true); Capture->TextureTarget=Target;
    World->SendAllEndOfFrameUpdates();
    struct FRenderObservation { bool Completed=false; int32 Parts=0; double Error=0; };
    const auto Read=MakeShared<FRenderObservation,ESPMode::ThreadSafe>();
    TArray<FPrimitiveSceneProxy*> Proxies; for (auto* Part:Parts) Proxies.Add(Part->SceneProxy);
    // CaptureScene queues the actual renderer pass. Observe on that same render
    // queue after it, then wait before reading the completed render target.
    Capture->CaptureScene();
    ENQUEUE_RENDER_COMMAND(EIMotionObserverComplete)([Read,Proxies,Before](FRHICommandListImmediate&)
    {
        for (int32 I=0;I<Proxies.Num();++I)
        {
            if (!Proxies[I]) { Read->Error=1e9;continue; }
            ++Read->Parts;
            for (const auto& P:{FVector::ZeroVector,FVector(100,0,0),FVector(0,100,0),FVector(0,0,100)})
                Read->Error=FMath::Max(Read->Error,FVector::Dist(Before[I].TransformPosition(P),FVector(Proxies[I]->GetLocalToWorld().TransformPosition(P))));
        }
        Read->Completed=true;
    });
    FRenderCommandFence Fence; Fence.BeginFence(); Fence.Wait();
    FBufferArchive Png;
    const bool Exported=FImageUtils::ExportRenderTarget2DAsPNG(Target,Png) && Png.Num()>8 && FFileHelper::SaveArrayToFile(Png,*Output);
    Row.Completed=Read->Completed; Row.RenderParts=Read->Parts; Row.RenderError=Read->Error;
    Row.ClockError=FMath::Abs(Figure->ClipTime()-Clock); Row.SameFrame=GFrameCounter==Frame;
    for (int32 I=0;I<Parts.Num();++I)
        for (const auto& P:{FVector::ZeroVector,FVector(100,0,0),FVector(0,100,0),FVector(0,0,100)})
            Row.WorldError=FMath::Max(Row.WorldError,FVector::Dist(Before[I].TransformPosition(P),Parts[I]->GetComponentTransform().TransformPosition(P)));
    Row.Success=Exported && Row.Completed && Row.RenderParts==Row.Parts && Row.SameFrame && Row.ClockError==0 && Row.WorldError<.001 && Row.RenderError<.01;
    Observer->Destroy();
}

}

void AEIPlayerController::DirectMotionSmoke()
{
    FString Case;
    if(!FParse::Value(FCommandLine::Get(),TEXT("EIPlayDirectMotion="),Case)) return;
    if(Selected.IsEmpty() || !Selected[0].IsValid() || !DirectUsable()) return;
    AEIUnit* U=Selected[0].Get();
    AEIUnitAI* AI=Cast<AEIUnitAI>(U->GetController());
    UEIGameDataSubsystem* Data=UEIGameDataSubsystem::Get(this);
    if(!AI || !U->Figure || U->bScriptBlocked || !Data || !Data->IsOpen() || !Data->Game().db) return;
    const double Now=GetWorld()->GetTimeSeconds();
    if(!DirectMotionProbe)
    {
        DirectMotionProbe=MakeShared<FEIDirectMotionProbe>();
        DirectMotionProbe->Case=Case;DirectMotionProbe->Start=Now;
    }
    auto& P=*DirectMotionProbe;
    if(P.Step==99 || !P.Error.IsEmpty()) return;
    auto Release=[&]() { P.Held=FVector2D::ZeroVector;PadMoveInput=FVector2D::ZeroVector; };
    if(!P.Held.IsZero()) PadMoveInput=P.Held;
    if(Now-P.Start>48) { Release();P.Error=TEXT("motion fixture did not reach its terminal stage");return; }
    const float SpentFrame=FMath::Max(0.f,U->StaminaSpent-P.LastSpent);P.LastSpent=U->StaminaSpent;
    if(Now<P.Next) return;
    const bool bHit=Case==TEXT("hit") || Case==TEXT("run_hit");
    const bool bRun=Case==TEXT("run_cast") || Case==TEXT("run_hit");
    const bool bCast=Case==TEXT("cast") || bRun;
    const bool bFootprints=Case==TEXT("footprints");
    if(P.Step==0)
    {
        if(!bCast && !bFootprints && !bHit && Case!=TEXT("attack")) { P.Error=TEXT("unknown motion case");return; }
        for(TActorIterator<AEIUnit> It(GetWorld());It;++It) if(*It!=U)
        {
            if(auto* Other=Cast<AEIUnitAI>(It->GetController())) { Other->ScriptStop();Other->SetActorTickEnabled(false); }
            It->GetCharacterMovement()->DisableMovement();It->SetActorTickEnabled(false);It->SetScriptHidden(true);
            // WakePass can reactivate an actor whose ticks the fixture stopped. Use the same absence flag
            // as an undeployed party so nothing attacks the walker between two measured directions.
            It->bAbsent=true;
            // CL-203: a frozen, hidden unit leaves the grid too; its stamp refused the hero's steps beside it (a
            // zone1 wolf 1.3 m from the cast cases' corridor: "grid dirs ++++u{Wolf}uuu").
            if (auto* Grid=UEIGridNav::Get(this)) Grid->SetAbsent(*It,true);
        }
        // Keep the actual imported rates. A run corridor scales the proven
        // walk budget; a dry-only auxiliary ray removes water speed changes.
        P.CorridorLength=bRun?550*FMath::Max(1.f,U->RunSpeed/FMath::Max(1.f,U->WalkSpeed))+100:550;
        P.NavDryRejected=P.NavRateRejected=0;
        UNavigationSystemV1* Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
        const FVector Feet=U->GetNavAgentLocation();bool Found=false;
        P.NavFeet=Feet;++P.NavAttempts;P.NavCandidates=P.NavProjected=P.NavRays=P.NavClear=0;
        const ANavigationData* NavData=Nav?Nav->GetDefaultNavDataInstance():nullptr;
        const auto FilterClass=AI->GetDefaultNavigationFilterClass();
        const FSharedConstNavQueryFilter Filter=NavData?UNavigationQueryFilter::GetQueryFilter(*NavData,AI,FilterClass):nullptr;
        P.NavFilter=FilterClass?FilterClass->GetName():TEXT("default");
        // One real corridor is sufficient: rotate the camera for each relative
        // gait so every case uses the same ground, without requiring a plaza.
        // A short walk can also need the next patch of level ground.
        for(int32 Radius=0;Radius<=32 && !Found;++Radius)
            for(int32 X=-Radius;X<=Radius && !Found;++X)
                for(int32 Y=-Radius;Y<=Radius && !Found;++Y)
                {
                    if(Radius && FMath::Abs(X)!=Radius && FMath::Abs(Y)!=Radius) continue;
                    ++P.NavCandidates;FNavLocation At;
                    const FVector Candidate=Feet+FVector(X*(bRun?500:300),Y*(bRun?500:300),0);
                    if(!Nav || !NavData || !Nav->ProjectPointToNavigation(Candidate,At,FVector(120,120,3000),NavData,Filter)) continue;
                    ++P.NavProjected;
                    if(FVector::Dist2D(Candidate,At.Location)>150) continue;
                    for(int32 Angle=0;Angle<24 && !Found;++Angle)
                    {
                        const FRotator Facing(0,Angle*15,0);
                        const FVector End=At.Location+Facing.Vector()*P.CorridorLength;
                        FVector Hit;++P.NavRays;
                        if(UNavigationSystemV1::NavigationRaycast(GetWorld(),At.Location,End,Hit,FilterClass,AI)) continue;
                        FVector DryHit;
                        if(UNavigationSystemV1::NavigationRaycast(GetWorld(),At.Location,End,DryHit,EINav::FilterFor(1),AI)) { ++P.NavDryRejected;continue; }
                        // CL-130: the grid moves the hero, so its corridor must be one the grid walks, in every case: a
                        // Recast-only corridor started the attack/cast cases on a cell the grid had closed on all sides.
                        if (EINavQuery::UsesGrid(this))
                        {
                            EINavQuery::FPath Path;
                            EINavQuery::FPathOptions Options;
                            if (!EINavQuery::FindPath(this,U,At.Location,End,Options,Path) ||
                                FVector::Dist2D(Path.End,End)>25.f || Path.LengthM>P.CorridorLength*.0105)
                                continue;
                            if (!bFootprints)
                            {
                                const ei::nav::Grid* Grid=UEIGridNav::Get(this)->View();
                                if (!Grid || !MotionKeepsGaitRate(*Grid,At.Location,End,U->MoveClass()))
                                {
                                    ++P.NavRateRejected;
                                    continue;
                                }
                            }
                        }
                        ++P.NavClear;P.PathYaw=Facing.Yaw;P.NavEnd=End;
                        P.Home=At.Location+FVector(0,0,U->GetSimpleCollisionHalfHeight()+2);Found=true;
                    }
                }
        if(!Found)
        {
            if(Now-P.Start<6) return;
            P.Error=TEXT("no navigable motion corridor for the imported actor");return;
        }
        if (bFootprints)
        {
            TActorIterator<AEIGroundMarks> Marks(GetWorld());
            if (!Marks) { P.Error=TEXT("ground marks actor is missing");return; }
            P.Marks=*Marks;
            U->SetGait(2);
            DirectMode=3;EIOptions::Keep("control_mode",3);  // CL-203: kept as the chosen view, as F6 does; under Auto (control_mode 0, the default) a keyboard key put the view back to tactical
            P.Step=1;P.Next=Now+.4;return;
        }
        FQuat Rotation;
        if(!U->Figure->AuthoredPartRotation(TEXT("bd"),Rotation) || !U->Figure->AuthoredPartRotation(TEXT("ll1"),Rotation))
        { P.Error=TEXT("imported humanoid torso and leg are unavailable");return; }
        U->Stats.HealthRegen=U->Stats.RegenHpPercent=U->Stats.ManaRegen=U->Stats.RegenManaPercent=0;
        U->Stats.MaxMana=10000;U->Mana=10000;
        U->SetGait(bRun?3:2); // actual imported walk/run rates survive Heal::RefreshSpeeds
        if(bRun) EIOptions::Set("free_run",0);
        if(bRun && (!U->CanRun() || U->FreeRun())) { P.Error=TEXT("imported paid-running fixture is unavailable");return; }
        U->Stats.Actions=bCast?12:30;
        U->Stats.WeaponActions=0;U->Stats.TuningActions=50;
        const auto Spell=ei::spells::parse(*Data->Game().db,"healing");
        if(!Spell.proto) { P.Error=TEXT("actual healing definition unavailable");return; }
        U->Spells.Remove(TEXT("healing"));U->Spells.Insert(TEXT("healing"),0);
        for(int32& Level:U->Skills) Level=FMath::Max(Level,int32(Spell.complex)+1);
        P.Cost=ei::spells::castCost(Spell.mana,U->Stats.Intel,U->bPlayerUnit);P.Mana=U->Mana;
        P.Spent0=P.LastSpent=U->StaminaSpent;
        P.Orders=AI->CastOrders;P.Started=AI->CastsStarted;P.Swings=AI->DirectSwings;
        DirectMode=3;EIOptions::Keep("control_mode",3);DirectHeading=0;DirectTilt=60;  // CL-203: kept as the chosen view, as F6 does; under Auto (control_mode 0, the default) a keyboard key put the view back to tactical
        P.Step=1;P.Next=Now+.4;return;
    }
    if(P.Step==1)
    {
        if(AI->DirectInputBusy()) return;
        Release();AI->ScriptStop();U->GetCharacterMovement()->StopMovementImmediately();
        U->SetActorLocation(P.Home,false,nullptr,ETeleportType::TeleportPhysics);
        // CL-130: every case tells the grid where it put the hero, as a script placing a unit does.
        if (auto* Grid=UEIGridNav::Get(this)) Grid->SyncPlacedUnit(U);
        DirectHeading=FRotator::NormalizeAxis(P.PathYaw-MotionAngleOffsets[P.Direction]);
        U->SetActorRotation(FRotator(0,DirectHeading,0));DirectTilt=-50;
        if(bRun) { P.ManaAdded+=U->Stats.MaxMana-U->Mana;U->Mana=U->Stats.MaxMana; }
        if (bFootprints)
        {
            if (!P.Marks.IsValid()) { Release();P.Error=TEXT("ground marks actor was lost");return; }
            P.StartPrints=P.Marks->Footprints;
            P.StartSteps=P.Marks->Steps;
            P.ActionAt=Now;
            P.Step=6;return;
        }
        P.Held=MotionAxes[P.Direction];PadMoveInput=P.Held;
        P.Step=2;P.Next=Now+.7;return;
    }
    if (P.Step==6)
    {
        if (!P.Marks.IsValid()) { PadMoveInput=FVector2D::ZeroVector;P.Error=TEXT("ground marks actor was lost");return; }
        const float Elapsed=Now-P.ActionAt;
        const float Yaw=P.Direction==0?0.f:18.f*FMath::Sin(Elapsed*2*UE_PI);
        // Feed the normal direct-control axes and heading, so movement and the
        // rendered pose follow the same input path as a turning player.
        PadMoveInput=MotionAxes[P.Direction];
        DirectHeading=FRotator::NormalizeAxis(P.PathYaw-MotionAngleOffsets[P.Direction]+Yaw);
        auto& Row=P.FootprintRows[P.Direction];
        ++Row.Frames;
        Row.SteeredFrames+=!U->DirectSteer.IsNearlyZero();
        Row.MinYaw=FMath::Min(Row.MinYaw,Yaw);
        Row.MaxYaw=FMath::Max(Row.MaxYaw,Yaw);
        Row.Travel=FVector::Dist2D(P.Home,U->GetActorLocation());
        Row.Prints=P.Marks->Footprints-P.StartPrints;
        Row.StepEvents=P.Marks->Steps-P.StartSteps;
        if (Elapsed>=3.f || Row.Travel>=450.f)
        {
            if (auto* Grid=UEIGridNav::Get(this)) Row.GridStats=Grid->DirectStats(U);
            PadMoveInput=FVector2D::ZeroVector;
            SeatStopDirectMove();
            P.Step=++P.Direction<4?1:99;
            P.Next=Now+.3;
        }
        return;
    }
    if(P.Step==2)
    {
        if(U->GetVelocity().Size2D()<50)
        {
            Release();
            // The direct state at the refusal, so a failing run says why the legs did not move.
            P.Error=FString::Printf(TEXT("ordinary held steering did not produce baseline movement (view %d, unit %d, steer %s, pointer %d, usable %d, script blocked %d, speed %.0f, wait neutral %d, forward %.2f, steer scale %.2f, in action %d, key down %d, forward keys %d, raw %.2f, grid motored %d, grid %s)"),
                DirectMode,DirectUnit.Get()==U,*U->DirectSteer.ToString(),bDirectPointer?1:0,DirectUsable()?1:0,U->bScriptBlocked?1:0,U->GetVelocity().Size2D(),
                bDirectWaitNeutral?1:0,EIDirectInput::Sample(*this,DirectKeys,PadMoveInput,DirectMode,bDirectPointer,bAimWheelOpen).forward,U->DirectSteeringScale(),U->InAction()?1:0,
                IsInputKeyDown(MotionKeys[P.Direction])?1:0,DirectKeys.Contains(TEXT("direct_forward"))?DirectKeys[TEXT("direct_forward")].Num():-1,
                PlayerInput?PlayerInput->GetRawKeyValue(MotionKeys[P.Direction]):-1.f,U->bGridMotored?1:0,
                UEIGridNav::Get(this)?*UEIGridNav::Get(this)->DirectStats(U):TEXT("none"));
            return;
        }
        // CL-250: one frame's velocity can be above the walk rate (175.8 for 145.4 cm/s): the baseline is the speed
        // once three frames in a row agree within 1%, waiting at most 90 frames.
        const float BaselineNow=U->GetVelocity().Size2D();
        P.BaselineSteady=FMath::Abs(BaselineNow-P.BaselinePrev)<=FMath::Max(.5f,BaselineNow*.01f)?P.BaselineSteady+1:0;
        P.BaselinePrev=BaselineNow;
        if(P.BaselineSteady<3 && ++P.BaselineWait<90) return;
        P.BaselinePrev=-1;P.BaselineSteady=0;P.BaselineWait=0;
        P.Rows[P.Direction].BaselineSpeed=BaselineNow;
        P.Rows[P.Direction].ImportedWalkSpeed=U->WalkSpeed;
        P.Rows[P.Direction].ImportedRunSpeed=U->RunSpeed;
        if(bRun && bCast && !(P.Rows[P.Direction].BaselineSpeed*.65f<(U->WalkSpeed+U->RunSpeed)*.5f))
        { Release();P.Error=TEXT("imported running rate does not cross the ordinary stamina threshold");return; }
        if(bRun && FMath::Abs(P.Rows[P.Direction].BaselineSpeed-U->RunSpeed)>FMath::Max(.5f,U->RunSpeed*.005f))
        { Release();P.Error=TEXT("prepared running gait did not reach its imported rate");return; }
        P.bCastPending=false;
        if(bHit)
        {
            // CL-223: a blow from nobody (no hate, no answer) on the steered hero; 0x550a80 picks its moving hit.
            const float Before=U->HP;
            U->TakeDamage(FMath::Max(5.f,U->Stats.MaxHP*.05f),FDamageEvent(),nullptr,nullptr);
            P.HitDamage=Before-U->HP;P.HitClip=U->InAction()?U->Figure->CurrentClip():FString();
            P.HitBaseline=P.Rows[P.Direction].BaselineSpeed;P.HitFrom=U->GetActorLocation();P.ActionAt=Now;
            P.Step=7;return;
        }
        if(bCast) { PendingSpell=TEXT("healing");if(!CastOn(U,nullptr,false,true)) { Release();P.Error=TEXT("real moving self cast was refused");return; } }
        else DirectAction(false);
        P.bActionSeen=false;P.ActionAt=Now;P.Step=3;return;
    }
    if(P.Step==7)
    {
        if(U->InAction())
        {
            ++P.HitFrames;P.HitMinSpeed=FMath::Min(P.HitMinSpeed,float(U->GetVelocity().Size2D()));
            P.HitMinScale=FMath::Min(P.HitMinScale,U->DirectSteeringScale());
            P.HitTravel=FVector::Dist2D(P.HitFrom,U->GetActorLocation());
            if(Now-P.ActionAt<2) return;
        }
        Release();SeatStopDirectMove();P.Step=99;return;
    }
    if(P.Step==3)
    {
        const bool Started=bCast?AI->CastsStarted>P.Started+P.Direction:AI->DirectSwings>P.Swings+P.Direction;
        if(!Started) return;
        if(!P.bActionSeen)
        {
            P.bActionSeen=true;P.ActionAt=Now;P.LockClip=U->Figure->CurrentClip();
        }
        if(bCast)
        {
            // PAR-5f4ba87: the original charges a learned spell at release. Measure across that
            // frame alone, subtracting what the held run spent over exactly the same interval.
            const auto* Spells=UEISpellSubsystem::Get(this);
            const bool bPending=Spells && Spells->HasPendingCast(U);
            if(bPending)
            {
                P.BeforeFireMana=U->Mana;
                P.BeforeFireSpent=U->StaminaSpent;
            }
            else if(P.bCastPending)
            {
                P.Rows[P.Direction].ObservedPayment=P.BeforeFireMana-U->Mana-(U->StaminaSpent-P.BeforeFireSpent);
            }
            P.bCastPending=bPending;
        }
        if(U->InAction())
        {
            if(Now-P.ActionAt<.25) return;
            auto& Row=P.Rows[P.Direction];
            FQuat AuthoredChest,AuthoredLeg,Chest,Leg;
            if(!U->Figure->AuthoredPartRotation(TEXT("bd"),AuthoredChest) || !U->Figure->AuthoredPartRotation(TEXT("ll1"),AuthoredLeg)
                || !U->Figure->ShownPartRotation(TEXT("bd"),Chest) || !U->Figure->ShownPartRotation(TEXT("ll1"),Leg))
            { Release();P.Error=TEXT("actual rendered motion pose was unavailable");return; }
            const float Relative=FMath::FindDeltaAngleDegrees(U->GetActorRotation().Yaw,U->GetVelocity().Rotation().Yaw);
            if(Row.Samples==0) Row.RelativeAngle=Relative;
            Row.RelativeAngleError=FMath::Max(Row.RelativeAngleError,FMath::Abs(float(FMath::FindDeltaAngleDegrees(MotionAngleOffsets[P.Direction],Relative))));
            ++Row.Samples;Row.Ratio+=U->GetVelocity().Size2D()/Row.BaselineSpeed;
            const float ObservedSpeed=U->GetVelocity().Size2D();
            Row.MaxObservedSpeed=FMath::Max(Row.MaxObservedSpeed,ObservedSpeed);
            Row.MinRunThreshold=FMath::Min(Row.MinRunThreshold,(U->WalkSpeed+U->RunSpeed)*.5f);
            Row.SlowRunSpent+=SpentFrame;
            if(Row.Samples==1)
            {
                FString Log;
                if(FParse::Value(FCommandLine::Get(),TEXT("EIPlayLog="),Log))
                {
                    FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log,false)+FString::Printf(TEXT(".motion-%d.png"),P.Direction),true,false);
                    if(FParse::Param(FCommandLine::Get(),TEXT("EIDirectMotionObserver")))
                        MotionObserverCapture(U,P.Observers[P.Direction],FPaths::GetBaseFilename(Log,false)+FString::Printf(TEXT(".observer-%d.png"),P.Direction));
                }
            }
            Row.LegDelta=FMath::Max(Row.LegDelta,float(AuthoredLeg.AngularDistance(Leg)));
            Row.TorsoError=FMath::Max(Row.TorsoError,float(AuthoredChest.AngularDistance(Chest)));
            Row.Travel=FMath::Max(Row.Travel,float(FVector::Dist2D(P.Home,U->GetActorLocation())));
            return;
        }
        // The held cast can reach a corridor end at the old full speed.
        // After commitment is complete, rebase position only for recovery:
        // keep held input, velocity, figure clip and lower clock unchanged.
        U->SetActorLocation(P.Home,false,nullptr,ETeleportType::TeleportPhysics);
        ++P.RecoveryRepositions;
        P.Step=4;P.Next=Now+.35;return;
    }
    if(P.Step==4)
    {
        P.RecoveryRatio+=U->GetVelocity().Size2D()/P.Rows[P.Direction].BaselineSpeed;++P.RecoverySamples;
        Release();SeatStopDirectMove();
        if(++P.Direction<4) { P.Step=1;P.Next=Now+.2;return; }
        // An explicitly scripted clip retains its ordinary movement lock.
        AI->ScriptStop();U->GetCharacterMovement()->StopMovementImmediately();
        U->SetActorLocation(P.Home,false,nullptr,ETeleportType::TeleportPhysics);
        if (auto* Grid=UEIGridNav::Get(this)) Grid->SyncPlacedUnit(U);
        DirectHeading=P.PathYaw;U->SetActorRotation(FRotator(0,DirectHeading,0));
        const FString Clip=P.LockClip;
        if(Clip.IsEmpty() || U->PlayScriptClip(Clip)<=.3f) { P.Error=TEXT("actual scripted lock clip unavailable");return; }
        P.Held=MotionAxes[0];PadMoveInput=P.Held;
        P.bLockSeen=true;P.Step=5;P.Next=Now+.25;return;
    }
    if(P.Step==5)
    {
        P.LockTravel=FVector::Dist2D(P.Home,U->GetActorLocation());
        Release();
        SeatStopDirectMove();
        // The map stays live for the rest of the capture. Take the actor's actual totals at the same
        // instant as the final lock measurement, independently of the selection at report time.
        P.Result = FEIDirectMotionProbe::FResult{AI->CastsStarted - P.Started, AI->DirectSwings - P.Swings,
            U->HP, U->Mana - P.Mana, U->StaminaSpent - P.Spent0};
        P.Step=99;
    }
}

void AEIPlayerController::DirectMotionFields(FJsonObject& J) const
{
    if(!DirectMotionProbe) return;
    const auto& P=*DirectMotionProbe;
    J.SetNumberField(TEXT("direct_motion_corridor_cm"),P.CorridorLength);J.SetNumberField(TEXT("direct_motion_nav_dry_rejected"),P.NavDryRejected);
    J.SetNumberField(TEXT("direct_motion_recovery_repositions"),P.RecoveryRepositions);
    J.SetNumberField(TEXT("direct_motion_cost_per_cast"),P.Cost);
    J.SetNumberField(TEXT("direct_motion_nav_attempts"),P.NavAttempts);J.SetNumberField(TEXT("direct_motion_nav_candidates"),P.NavCandidates);
    J.SetNumberField(TEXT("direct_motion_nav_projected"),P.NavProjected);J.SetNumberField(TEXT("direct_motion_nav_rays"),P.NavRays);
    J.SetNumberField(TEXT("direct_motion_nav_clear"),P.NavClear);J.SetNumberField(TEXT("direct_motion_path_yaw"),P.PathYaw);
    J.SetNumberField(TEXT("direct_motion_nav_rate_rejected"),P.NavRateRejected);
    J.SetStringField(TEXT("direct_motion_nav_filter"),P.NavFilter);J.SetStringField(TEXT("direct_motion_nav_feet"),P.NavFeet.ToString());
    J.SetStringField(TEXT("direct_motion_nav_home"),P.Home.ToString());J.SetStringField(TEXT("direct_motion_nav_end"),P.NavEnd.ToString());
    J.SetStringField(TEXT("direct_motion_error"),P.Error);J.SetNumberField(TEXT("direct_motion_step"),P.Step);
    if (P.Case==TEXT("hit") || P.Case==TEXT("run_hit"))
    {
        J.SetStringField(TEXT("direct_hit_clip"),P.HitClip);J.SetNumberField(TEXT("direct_hit_damage"),P.HitDamage);
        J.SetNumberField(TEXT("direct_hit_frames"),P.HitFrames);J.SetNumberField(TEXT("direct_hit_travel_cm"),P.HitTravel);
        J.SetNumberField(TEXT("direct_hit_baseline_cm_s"),P.HitBaseline);
        J.SetNumberField(TEXT("direct_hit_min_speed_cm_s"),P.HitFrames?P.HitMinSpeed:0);
        J.SetNumberField(TEXT("direct_hit_min_steer_scale"),P.HitFrames?P.HitMinScale:0);
        return;
    }
    if (P.Case==TEXT("footprints"))
    {
        TArray<TSharedPtr<FJsonValue>> Rows;
        for (const auto& Sample:P.FootprintRows)
        {
            auto Row=MakeShared<FJsonObject>();
            Row->SetNumberField(TEXT("frames"),Sample.Frames);
            Row->SetNumberField(TEXT("prints"),Sample.Prints);
            Row->SetNumberField(TEXT("steered_frames"),Sample.SteeredFrames);
            Row->SetNumberField(TEXT("step_events"),Sample.StepEvents);
            Row->SetStringField(TEXT("grid"),Sample.GridStats);
            Row->SetNumberField(TEXT("travel_cm"),Sample.Travel);
            Row->SetNumberField(TEXT("yaw_range_deg"),Sample.MaxYaw-Sample.MinYaw);
            Rows.Add(MakeShared<FJsonValueObject>(Row));
        }
        J.SetArrayField(TEXT("direct_footprints"),Rows);
        return;
    }
    J.SetNumberField(TEXT("direct_motion_lock_travel_cm"),P.LockTravel);J.SetBoolField(TEXT("direct_motion_lock_seen"),P.bLockSeen);
    J.SetNumberField(TEXT("direct_motion_recovery_ratio"),P.RecoverySamples?P.RecoveryRatio/P.RecoverySamples:0);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for(const auto& Row:P.Rows)
    {
        auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("samples"),Row.Samples);
        R->SetNumberField(TEXT("baseline_speed_cm_s"),Row.BaselineSpeed);R->SetNumberField(TEXT("imported_walk_speed_cm_s"),Row.ImportedWalkSpeed);
        R->SetNumberField(TEXT("imported_run_speed_cm_s"),Row.ImportedRunSpeed);R->SetNumberField(TEXT("max_speed_cm_s"),Row.MaxObservedSpeed);
        R->SetNumberField(TEXT("observed_payment"),Row.ObservedPayment);
        R->SetNumberField(TEXT("ordinary_run_threshold_cm_s"),Row.MinRunThreshold);R->SetNumberField(TEXT("slow_run_spent"),Row.SlowRunSpent);
        R->SetNumberField(TEXT("speed_ratio"),Row.Samples?Row.Ratio/Row.Samples:0);
        R->SetNumberField(TEXT("relative_angle_deg"),Row.RelativeAngle);R->SetNumberField(TEXT("relative_angle_error_deg"),Row.RelativeAngleError);
        R->SetNumberField(TEXT("leg_delta_rad"),Row.LegDelta);R->SetNumberField(TEXT("torso_error_rad"),Row.TorsoError);
        R->SetNumberField(TEXT("travel_cm"),Row.Travel);Rows.Add(MakeShared<FJsonValueObject>(R));
    }
    J.SetArrayField(TEXT("direct_motion_directions"),Rows);
    TArray<TSharedPtr<FJsonValue>> Observers;
    for(const auto& O:P.Observers)
    {
        auto Row=MakeShared<FJsonObject>();Row->SetBoolField(TEXT("success"),O.Success);Row->SetBoolField(TEXT("same_frame"),O.SameFrame);
        Row->SetBoolField(TEXT("render_complete"),O.Completed);Row->SetNumberField(TEXT("parts"),O.Parts);Row->SetNumberField(TEXT("render_parts"),O.RenderParts);
        Row->SetNumberField(TEXT("clock_error"),O.ClockError);Row->SetNumberField(TEXT("world_error_cm"),O.WorldError);Row->SetNumberField(TEXT("render_error_cm"),O.RenderError);
        Observers.Add(MakeShared<FJsonValueObject>(Row));
    }
    J.SetArrayField(TEXT("direct_motion_observers"),Observers);
    if (P.Result.IsSet())
    {
        const auto& End = P.Result.GetValue();
        J.SetNumberField(TEXT("direct_motion_end_hp"), End.Health);
        J.SetNumberField(TEXT("direct_motion_mana_delta"), End.ManaDelta);
        J.SetNumberField(TEXT("direct_motion_run_spent"), End.RunSpent);
        J.SetNumberField(TEXT("direct_motion_expected_mana_delta"), (P.Case==TEXT("attack")?0:-4*P.Cost)-End.RunSpent+P.ManaAdded);
        J.SetNumberField(TEXT("direct_motion_casts"), End.Casts);
        J.SetNumberField(TEXT("direct_motion_swings"), End.Swings);
    }
}
