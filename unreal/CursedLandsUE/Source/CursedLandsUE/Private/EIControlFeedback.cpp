#include "EIControlGuide.h"
#include "EIUnitView.h"
#include "EIDirectAim.h"
#include "GameFramework/PlayerController.h"

void EIControlGuide::CombatFeedback(APlayerController& PC,const EIUnitView::Presentation& Source,
    TFunctionRef<bool(AActor*)> Hostile,TFunctionRef<AActor*(const FVector&)> MeleeTarget,FEIControlGuideFrame& Out)
{
    FVector Eye;FRotator Look;PC.GetPlayerViewPoint(Eye,Look);
    UWorld* World=PC.GetWorld();
    const auto Combat=Source.CombatState();
    const FVector CameraEnd=Eye+Look.Vector()*6000;
    const float CameraWall=EIDirectAim::SceneFraction(World,Source.Actor,Eye,CameraEnd);
    float AimFraction=CameraWall;
    AActor* Aim=EIDirectAim::ShownBody(World,Source.Actor,Eye,CameraEnd,AimFraction);
    const FVector Point=Eye+(CameraEnd-Eye)*AimFraction,From=EIDirectAim::Muzzle(Source);
    const FVector Direction=(Point-From).GetSafeNormal();
    const float Reach=Combat.ranged?FMath::Clamp(Combat.reach,100.f,10000.f):Source.Radius+FMath::Max(60.f,Combat.range)+200.f;
    const FVector End=From+Direction*FMath::Min(Reach,float(FVector::Dist(From,Point))+25.f);
    const float Wall=EIDirectAim::SceneFraction(World,Source.Actor,From,End);float HitFraction=Wall;
    AActor* Hit=EIDirectAim::ShownBody(World,Source.Actor,From,End,HitFraction);
    AActor* Target=Combat.ranged?Hit:MeleeTarget(Direction);
    EIUnitView::Presentation TargetView,AimView;
    ei::controlguide::PreviewIn In;
    In.target=Target!=nullptr;In.targetShown=EIUnitView::ReadPresentation(Target,TargetView) && TargetView.Visible;
    In.enemy=Target && Hostile(Target);In.ranged=Combat.ranged;
    In.wallBefore=Wall<1;In.cameraWall=CameraWall<1;In.aimUnit=Aim!=nullptr;
    In.aimShown=EIUnitView::ReadPresentation(Aim,AimView) && AimView.Visible;
    In.pointInReach=FVector::Dist(From,Point)<Reach;
    const auto Preview=ei::controlguide::preview(In);
    Out.Kind=Preview.kind;Out.Status=UTF8_TO_TCHAR(Preview.text);Out.Ready=Combat.ready;
    Out.Recovering=!Out.Ready;
    if(Out.Recovering && Out.Status.IsEmpty())Out.Status=TEXT("Recovering");
}
