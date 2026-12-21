#include "EIDirectAim.h"
#include "EICampaignViewController.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EICoopReplica.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_interaction.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIArenaHooks.h"
#include "EIFormats_direct.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"

EIDirectAim::CameraView EIDirectAim::ReadCameraView(const APlayerController& Controller, const FVector& MuzzlePosition)
{
    FVector Eye;
    FRotator Look;
    Controller.GetPlayerViewPoint(Eye, Look);
    return {Eye, Eye - MuzzlePosition, Look.Vector()};
}

FVector EIDirectAim::Muzzle(const EIUnitView::Presentation& View)
{
    return View.Feet+FVector(0,0,FMath::Max(30.f,View.HalfHeight*1.4f));
}
FVector EIDirectAim::Muzzle(const AEIUnit* U)
{
    EIUnitView::Presentation View;View.Feet=U->FeetLocation();View.HalfHeight=U->GetSimpleCollisionHalfHeight();
    return Muzzle(View);
}
AEILever* EIDirectAim::NearbyLever(const AEICampaignViewController& PC, const EIUnitView::Presentation& Source, float Heading)
{
    FVector Eye;
    FRotator Look;
    PC.GetPlayerViewPoint(Eye, Look);
    const FVector From = Muzzle(Source), Forward = FRotator(0, Heading, 0).Vector();
    AEILever* Best = nullptr;
    double BestScore = TNumericLimits<double>::Max();
    for (TActorIterator<AEILever> It(PC.GetWorld()); It; ++It)
    {
        if (!It->IsUsable() || It->IsHidden() || PC.FieldDirectUseBlocked(**It)) continue;
        const FVector At = It->GetActorLocation() + FVector(0, 0, 60);
        const FVector Offset = (At - Source.Feet) * FVector(1, 1, 0);
        const double Distance = Offset.Size() / 100, Dot = FVector::DotProduct(Offset, Forward) / 100;
        const double Camera = FVector::DotProduct(At - Eye, Look.Vector()), Height = (At.Z - From.Z) / 100;
        const double Score = ei::controls::nearbyLeverScore(Distance, Dot, Camera, Height, 0);
        if (!FMath::IsFinite(Score) || Score >= BestScore) continue;
        const double Hidden = FVector::Dist(From, At) * (1 - SceneFraction(PC.GetWorld(), Source.Actor, From, At)) / 100;
        if (!FMath::IsFinite(ei::controls::nearbyLeverScore(Distance, Dot, Camera, Height, Hidden))) continue;
        BestScore = Score;
        Best = *It;
    }
    return Best;
}

bool EIDirectAim::NearbyExit(const UObject* Context, const FVector& Feet, int32& Index, FVector& Centre)
{
    const auto* Day = UEIDaylightSubsystem::Get(Context);
    if (!Day) return false;
    const double X = Feet.X / 100, Y = -Feet.Y / 100;
    for (int32 I = 0; I < int32(Day->Zone.exits.size()); ++I)
    {
        const auto& Exit = Day->Zone.exits[I];
        if (!Exit.hasRemove || Exit.to.empty() || Exit.to == "none") continue;
        const float* R = Exit.removeRect;
        if (X >= R[0] - 2 && X <= R[2] + 2 && Y >= R[1] - 2 && Y <= R[3] + 2)
        {
            Index = I;
            Centre = FVector((R[0] + R[2]) * 50, -(R[1] + R[3]) * 50, Feet.Z);
            return true;
        }
    }
    return false;
}

EIDirectAim::Interaction EIDirectAim::InteractionTarget(const AEICampaignViewController& PC, const EIUnitView::Presentation& Source,
    float Heading, bool bVillage, bool bNearby, const FVector* CrosshairFeet, bool bUsable,
    TFunctionRef<void(TArray<FVector>&)> GatherLoot)
{
    Interaction Out;
    int32 W = 0, H = 0;
    PC.GetViewportSize(W, H);
    AEILever* Near = nullptr;
    using Pick = ei::controls::Interaction;
    const auto Query = [&](Pick Kind) -> bool {
        if (Kind == Pick::NearbyLever) { Near = NearbyLever(PC, Source, Heading); return Near != nullptr; }
        if (Kind == Pick::Lever) { Out.Lever = EIPickLever(PC, W * .5f, H * .5f); return Out.Lever != nullptr; }
        if (Kind == Pick::NearbyLoot)
        {
            // direct_control.gd _nearby_loot: none in a village (shop_available).
            if (bVillage) return false;
            TArray<FVector> Feet;
            GatherLoot(Feet);
            double Best = 9;
            for (int32 I = 0; I < Feet.Num(); ++I)
                if (NearerLoot(Source, Feet[I], Best)) Out.Unit = 1 + I;
            return Out.Unit > 0;
        }
        return NearbyExit(&PC, Source.Feet, Out.Exit, Out.ExitAt);
    };
    const double Distance = CrosshairFeet ? FVector::Dist2D(Source.Feet, *CrosshairFeet) / 100.0 : 0.0;
    const Pick Chosen = ei::controls::interactionTarget(bNearby, CrosshairFeet != nullptr, Distance, bUsable, Query);
    if (Chosen == Pick::Unit) Out.Unit = 0;
    else if (Chosen == Pick::NearbyLever) Out.Lever = Near;
    return Out;
}

bool EIDirectAim::NearerLoot(const EIUnitView::Presentation& Source, const FVector& Feet, double& BestDistanceSquared)
{
    const double Distance = FVector::DistSquared2D(Source.Feet, Feet) / 10000;
    const double Height = (Feet.Z - Source.Feet.Z) / 100;
    if (Distance > BestDistanceSquared || !ei::controls::nearbyLoot(Distance, Height, 1)) return false;
    const float Clear = SceneFraction(Source.Actor->GetWorld(), Source.Actor, Muzzle(Source), Feet + FVector(0, 0, 30));
    if (!ei::controls::nearbyLoot(Distance, Height, Clear)) return false;
    BestDistanceSquared = Distance;
    return true;
}

float EIDirectAim::SceneFraction(UWorld* World, AActor* Source, const FVector& Start, const FVector& End)
{
    FCollisionQueryParams Params(SCENE_QUERY_STAT(EIDirectScenery),false,Source);
    // Bodies use the source cylinder rule below; never mix mesh/capsule hits
    // into the scenery order. Includes corpses, which do not stop a direct ray.
    for(TActorIterator<AEIUnit> It(World);It;++It) Params.AddIgnoredActor(*It);
    for (TActorIterator<AEICoopReplica> It(World); It; ++It) Params.AddIgnoredActor(*It);
    // Direct geometry passes through authored CROWN and EMPTY parts, like
    // the original navigation spans used by the remake's direct sweep.
    if (const AEIMapActor* Map = Source ? AEIMapActor::Find(Source) : AEIMapActor::Find(World))
    {
        Map->IgnoreSightPass(Params);
    }
    FCollisionObjectQueryParams Objects;
    Objects.AddObjectTypesToQuery(ECC_WorldStatic); Objects.AddObjectTypesToQuery(ECC_WorldDynamic);
    FHitResult Hit;
    return World->LineTraceSingleByObjectType(Hit,Start,End,Objects,Params)?FMath::Clamp(Hit.Time,0.f,1.f):1.f;
}
AActor* EIDirectAim::ShownBody(UWorld* World,AActor* Source,const FVector& Start,const FVector& End,float& Fraction)
{
    AActor* Best=nullptr;
    const ei::direct::RayPoint A{float(Start.X),float(Start.Y),float(Start.Z)},B{float(End.X),float(End.Y),float(End.Z)};
    EIUnitView::ForEachPresentation(*World,[&](const EIUnitView::Presentation& P){
        bool Visible=P.Visible;
        // A host may locally see a talk-revealed actor that peers cannot see.
        if(const auto* Native=Cast<AEIUnit>(P.Actor))Visible=!Native->IsHidden() && !Native->bScriptHidden && !Native->bFogged;
        if(P.Actor==Source || !P.Alive || !Visible)return;
        if(auto* Native=Cast<AEIUnit>(P.Actor);Native && Cast<AEIUnit>(Source) && !EIArenaHooks::Scope(Cast<AEIUnit>(Source),Native,false))return;
        const float Hit=ei::direct::bodyFraction(A,B,{float(P.Feet.X),float(P.Feet.Y),float(P.Feet.Z)},FMath::Max(15.f,P.Radius),FMath::Max(30.f,P.HalfHeight*2));
        if(Hit<Fraction){Fraction=Hit;Best=P.Actor;}
    });
    return Best;
}
AEIUnit* EIDirectAim::RayBody(UWorld* World, AEIUnit* Source, const FVector& Start, const FVector& End, float& Fraction, bool bShownOnly)
{
    AEIUnit* Best=nullptr;
    const ei::direct::RayPoint A{float(Start.X),float(Start.Y),float(Start.Z)}, B{float(End.X),float(End.Y),float(End.Z)};
    for(TActorIterator<AEIUnit> It(World);It;++It)
    {
        AEIUnit* T=*It;
        if(T==Source || !T->IsAlive() || T->bScriptHidden || (bShownOnly && T->bFogged) || !EIArenaHooks::Scope(Source,T,false)) continue;
        const FVector Foot=T->FeetLocation();
        const float F=ei::direct::bodyFraction(A,B,{float(Foot.X),float(Foot.Y),float(Foot.Z)},
            FMath::Max(15.f,T->BodyRadius()),FMath::Max(30.f,T->GetSimpleCollisionHalfHeight()*2));
        if(F<Fraction) { Best=T; Fraction=F; }
    }
    return Best;
}
FVector EIDirectAim::Converged(AEIUnit* U, const FVector& Offset, const FVector& Direction)
{
    const FVector From=Muzzle(U), Eye=From+Offset, End=Eye+Direction.GetSafeNormal()*6000;
    float Fraction=SceneFraction(U->GetWorld(),U,Eye,End);
    RayBody(U->GetWorld(),U,Eye,End,Fraction);
    const FVector D=FMath::Lerp(Eye,End,Fraction)-From;
    return D.IsNearlyZero()?Direction.GetSafeNormal():D.GetSafeNormal();
}

EIDirectAim::SpellTarget EIDirectAim::PickSpellTarget(AActor& Caster, const FVector& Eye, const FVector& Direction)
{
    SpellTarget Target;
    UWorld* World = Caster.GetWorld();
    const FVector End = Eye + Direction * 6000;
    float Fraction = SceneFraction(World, &Caster, Eye, End);
    Target.Body = ShownBody(World, &Caster, Eye, End, Fraction);
    FVector Surface;
    if (!Target.Body && GroundPoint(World, Eye, Direction, Surface))
        Target.Ground = Surface;
    return Target;
}

bool EIDirectAim::GroundPoint(UWorld* World, const FVector& Eye, const FVector& Direction, FVector& Out)
{
    const AEIMapActor* Map=AEIMapActor::Find(World);
    if(!Map) return false;
    const FVector Dir = Direction.GetSafeNormal();
    if (Dir.IsNearlyZero()) return false;

    constexpr double MaxDistance = 60000.0, Step = 50.0;
    const auto Floor = Map->AuthoredFloorRayFraction(Eye, Eye + Dir * MaxDistance);
    const double Limit = Floor.value_or(1.0) * MaxDistance;
    const auto BelowTerrain = [Map](const FVector& Point)
    {
        return Point.Z <= Map->HeightAtEI(float(Point.X / 100.0), float(-Point.Y / 100.0)) * 100.0;
    };
    // Compare the BASE face with the existing terrain query. The last sample
    // must include the exact floor hit, even when it falls between steps.
    for (double Lo = 0.0; Lo < Limit;)
    {
        double Hi = FMath::Min(Lo + Step, Limit);
        if (!BelowTerrain(Eye + Dir * Hi))
        {
            Lo = Hi;
            continue;
        }
        for (int I = 0; I < 12; ++I)
        {
            const double Mid = (Lo + Hi) * 0.5;
            if (BelowTerrain(Eye + Dir * Mid)) Hi = Mid;
            else Lo = Mid;
        }
        Out = Eye + Dir * Hi;
        return true;
    }
    if (!Floor) return false;
    Out = Eye + Dir * Limit;
    return true;
}

bool EIDirectAim::GroundUnderPointer(const APlayerController& Controller, const FVector2D& Pixel, FVector& Out)
{
    if (const AHUD* Hud = Controller.GetHUD(); Hud && Hud->GetHitBoxAtCoordinates(Pixel, true)) return false;
    const AEIMapActor* Map = AEIMapActor::Find(Controller.GetWorld());
    const ei::Terrain* Terrain = Map ? Map->TerrainData() : nullptr;
    if (!Terrain) return false;

    // A click names a destination on land or an authored BASE face. Scenery
    // and foliage still block the path itself through the navigation grid.
    FVector Origin, Direction, Surface;
    if (!Controller.DeprojectScreenPositionToWorld(Pixel.X, Pixel.Y, Origin, Direction)
        || !GroundPoint(Controller.GetWorld(), Origin, Direction, Surface)) return false;
    const FVector2D Local = Map->TerrainLocalEI(float(Surface.X / 100), float(-Surface.Y / 100));
    if (Local.X < 0 || Local.Y < 0 || Local.X > Terrain->sectorsX * ei::Terrain::SECTOR
        || Local.Y > Terrain->sectorsY * ei::Terrain::SECTOR) return false;
    Out = Surface;
    return true;
}

AActor* EIDirectAim::ShownMelee(UWorld* World,const EIUnitView::Presentation& Source,const FVector& Direction)
{
    return MeleePick(World,Source,Direction,Source.CombatState().range,
        [](const EIUnitView::Presentation& Target){return Target.Alive && Target.Visible;});
}

AActor* EIDirectAim::MeleePick(UWorld* World,const EIUnitView::Presentation& Source,const FVector& Direction,float Range,
    TFunctionRef<bool(const EIUnitView::Presentation&)> Eligible)
{
    AActor* Best=nullptr;double Nearest=TNumericLimits<double>::Max();
    const FVector From=Muzzle(Source);
    EIUnitView::ForEachPresentation(*World,[&](const EIUnitView::Presentation& Target){
        if(Target.Actor==Source.Actor || !Eligible(Target))return;
        const FVector Offset=Target.Feet-Source.Feet;const double Distance=Offset.Size2D();
        const float Reach=Source.Radius+Target.Radius+FMath::Max(Range,Source.PlayerUnit && Target.PlayerUnit?20.f:60.f);
        if(Distance>=Nearest || !ei::direct::meleeContact(Offset.X/100.,Offset.Y/100.,Direction.X,Direction.Y,Direction.Z,
            Target.Radius/100.,Reach/100.,Source.Feet.Z/100.,Source.HalfHeight*2/100.,Target.Feet.Z/100.,Target.HalfHeight*2/100.))return;
        if(SceneFraction(World,Source.Actor,From,Muzzle(Target))<1)return;
        Best=Target.Actor;Nearest=Distance;
    });
    return Best;
}
