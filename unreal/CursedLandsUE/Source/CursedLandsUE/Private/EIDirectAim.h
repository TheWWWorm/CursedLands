#pragma once
#include "CoreMinimal.h"
class AEIUnit;
class AEILever;
class UWorld;
class AActor;
class APlayerController;
class AEICampaignViewController;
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
AEILever* NearbyLever(const AEICampaignViewController& PC, const EIUnitView::Presentation& Source, float Heading);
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
Interaction InteractionTarget(const AEICampaignViewController& PC, const EIUnitView::Presentation& Source, float Heading,
    bool bVillage, bool bNearby, const FVector* CrosshairFeet, bool bUsable, TFunctionRef<void(TArray<FVector>&)> GatherLoot);
float SceneFraction(UWorld* World, AActor* Source, const FVector& Start, const FVector& End);
AActor* ShownBody(UWorld* World,AActor* Source,const FVector& Start,const FVector& End,float& Fraction);
// direct_combat.gd melee_target: the nearest body in the swing's contact (ei::direct::meleeContact, reach both radii +
// max(Range, 0.6 m / 0.2 m)) with a clear line from muzzle to muzzle (SceneFraction: through CROWN and EMPTY parts).
// The one rule of the authority's strike and every seat's reticle (CL-655, PAR-6b00257); Eligible: which bodies count.
AActor* MeleePick(UWorld* World,const EIUnitView::Presentation& Source,const FVector& Direction,float Range,
    TFunctionRef<bool(const EIUnitView::Presentation&)> Eligible);
// A seat's reticle preview: MeleePick over the living bodies it shows, at its combat range.
AActor* ShownMelee(UWorld* World,const EIUnitView::Presentation& Source,const FVector& Direction);
AEIUnit* RayBody(UWorld* World, AEIUnit* Source, const FVector& Start, const FVector& End, float& Fraction, bool bShownOnly=false);
bool GroundPoint(UWorld* World, const FVector& Eye, const FVector& Direction, FVector& Out);
bool GroundUnderPointer(const APlayerController& Controller, const FVector2D& Pixel, FVector& Out);
FVector Converged(AEIUnit* Source, const FVector& ViewOffset, const FVector& ViewDirection);
}
