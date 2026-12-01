#pragma once
#include "CoreMinimal.h"
class AEIUnit;
class AEILever;
class UWorld;
class AActor;
class APlayerController;
namespace EIUnitView {struct Presentation;}
namespace EIDirectAim {
struct CameraView
{
    FVector Eye, Offset, Direction;
};
CameraView ReadCameraView(const APlayerController& Controller, const FVector& MuzzlePosition);
struct SpellTarget
{
    AActor* Body = nullptr;
    TOptional<FVector> Ground;
};
SpellTarget PickSpellTarget(AActor& Caster, const FVector& Eye, const FVector& Direction);
FVector Muzzle(const AEIUnit* Unit);
FVector Muzzle(const EIUnitView::Presentation& View);
AEILever* NearbyLever(const APlayerController& PC, const EIUnitView::Presentation& Source, float Heading);
bool NearbyExit(const UObject* Context, const FVector& Feet, int32& Index, FVector& Centre);
bool NearerLoot(const EIUnitView::Presentation& Source, const FVector& Feet, double& BestDistanceSquared);
// The interact key's target in direct control, for the host and every guest seat (CL-36): the crosshair unit, the
// lever under the crosshair, a lever ahead, loot nearby or an exit, chosen by ei::controls::interactionTarget.
// A seat supplies only what it sees: the crosshair unit's feet (null when none) and whether it can be used, and
// GatherLoot, which lists the feet of the shown lootable bodies other than the leader. Unit is -1 for none, 0 for
// the crosshair unit, and 1 + n for the n-th gathered body.
struct Interaction
{
    int32 Unit = -1;
    AEILever* Lever = nullptr;
    int32 Exit = -1;
    FVector ExitAt = FVector::ZeroVector;
};
Interaction InteractionTarget(const APlayerController& PC, const EIUnitView::Presentation& Source, float Heading,
    bool bVillage, bool bNearby, const FVector* CrosshairFeet, bool bUsable, TFunctionRef<void(TArray<FVector>&)> GatherLoot);
float SceneFraction(UWorld* World, AActor* Source, const FVector& Start, const FVector& End);
AActor* ShownBody(UWorld* World,AActor* Source,const FVector& Start,const FVector& End,float& Fraction);
AActor* ShownMelee(UWorld* World,const EIUnitView::Presentation& Source,const FVector& Direction);
AEIUnit* RayBody(UWorld* World, AEIUnit* Source, const FVector& Start, const FVector& End, float& Fraction, bool bShownOnly=false);
bool GroundPoint(UWorld* World, const FVector& Eye, const FVector& Direction, FVector& Out);
bool GroundUnderPointer(const APlayerController& Controller, const FVector2D& Pixel, FVector& Out);
FVector Converged(AEIUnit* Source, const FVector& ViewOffset, const FVector& ViewDirection);
}
