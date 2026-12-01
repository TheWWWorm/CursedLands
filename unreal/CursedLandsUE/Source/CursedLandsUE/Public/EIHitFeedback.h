#pragma once
#include "CoreMinimal.h"

struct FEIFlyingNumber;
class AEIParticles;
class AEIGroundMarks;

// One hit as the authority decided it (QueueHitFeedback's row): the shown number, its flags (1 backstab, 2 head,
// 4 electrical, 8 experience), the part that lost HP (-1 none), the body's blood type and the part's lost fraction.
// AgeSeconds is how long ago it happened (0 on the host, the wire's age on a guest).
struct FEIHitShown
{
	int32 Number = 0;
	uint8 Flags = 0;
	int32 BloodPart = INDEX_NONE;
	int32 BloodType = 0;
	float BloodLoss = 0.0f;
	float AgeSeconds = 0.0f;
};

// session.gd "hitnum" and "blood" on every peer (CL-326): FlyingHP.add, game.electrical_hit and ParticleFx.on_event
// "blood" with GroundMarks.hit, on the seat's own body for the unit (its unit on the host, its replica on a guest).
// Each seat supplies only the body, its number list, its particles and its ground marks (null: no mark).
// CL-506, one rule for every seat as the original's client (FUN_0052ef90): a body the seat cannot see (its own
// presentation's Visible: fogged, script-hidden or hidden for it) gets no number (FUN_005117f0 needs the perceived bit)
// and no spark or spray (the fog hides them); its ground mark is still made (FUN_0056ce90 has no perception test) and
// the hit's sound plays on every seat (the callers'; FUN_006b85c0 and the miss have none either).
namespace EIHitFeedback
{
enum : int32 { Blood = 1, Spark = 2 };
// The number, the spark and the blood; returns what it spawned (Blood | Spark).
// FlyingHP.add on either seat: a hit or experience number joins the body's list only while "Show hit result" is on
// (flying_hp.gd drops it on admission; AUD-d6b178d: turning the option back on showed hits taken while it was
// off). Expired numbers go first. False when the option dropped it.
CURSEDLANDSUE_API bool AddNumber(UWorld* World, TArray<FEIFlyingNumber>& Numbers, int32 Number, uint8 Flags, double AgeSeconds = 0.0);
CURSEDLANDSUE_API int32 Present(AActor& Body, const FEIHitShown& Hit, TArray<FEIFlyingNumber>& Numbers, AEIParticles* Fx,
	AEIGroundMarks* Marks);
// The blood alone (ParticleFx.on_event "blood"): the ground mark and the spray from the struck part's bone.
CURSEDLANDSUE_API bool PresentBlood(AActor& Body, const FEIHitShown& Hit, AEIParticles* Fx, AEIGroundMarks* Marks);
}
