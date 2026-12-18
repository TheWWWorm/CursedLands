#include "EIHitFeedback.h"

#include "EIFigureComponent.h"
#include "EIFlyingNumber.h"
#include "EIFormats_marks.h"
#include "EIGroundMarks.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIOptions.h"
#include "Engine/World.h"

namespace
{
// An effect a guest hears of this many ticks late is over (the spark's 7, the spray's 11 ticks of emission).
int32 AgeTicks(float AgeSeconds)
{
	return FMath::FloorToInt(FMath::Max(0.0f, AgeSeconds) / AEIParticles::TickSeconds);
}
}

bool EIHitFeedback::PresentBlood(AActor& Body, const FEIHitShown& Hit, AEIParticles* Fx, AEIGroundMarks* Marks)
{
	if (Hit.BloodPart < 0 || Hit.BloodPart > 5 || Hit.BloodType <= 0 || Hit.BloodType > 8 || Hit.BloodLoss <= 0.0f) return false;
	EIUnitView::Presentation Shown;
	if (!EIUnitView::ReadPresentation(&Body, Shown) || !Shown.Figure) return false;
	// GroundMarks.hit: the splatter's spread is the shown body's radius (the "marks" option and the type are HitPart's).
	if (Marks) Marks->HitPart(Shown.Figure, Hit.BloodType, Hit.BloodPart, Hit.BloodLoss, Shown.Radius / 100.0f);
	if (!Shown.Visible) return false;  // CL-506: the spray on a body this seat cannot see is hidden by the fog
	// particle_system.gd "blood" (1748-1760): BLOOD_TYPES at PART_BONES, (0, 0, 0.1) up, radius * 2.5, k118 the lost
	// fraction, k11c 1/30, carried by the bone. A guest's had sprayed once from a fixed point on the replica's root.
	static const int32 PartBones[6] = {1, 7, 3, 4, 5, 6};
	const int32 Type = ei::marks::bloodParticle(Hit.BloodType);
	const int32 Bone = PartBones[Hit.BloodPart];
	FVector At;
	float Radius = 0.0f;
	if (Type == 0 || !Fx || AgeTicks(Hit.AgeSeconds) >= 11 || !EIUnitView::BonePoint(&Body, Bone, At, &Radius) || Radius <= 0.0f)
		return false;
	return Fx->SpawnOn(Type, &Body, Bone, {0.0f, 0.0f, 0.1f}, Radius * 2.5f, FMath::Clamp(Hit.BloodLoss, 0.1f, 1.0f),
		1.0f / 30.0f, 0, Hit.AgeSeconds);
}

bool EIHitFeedback::AddNumber(UWorld* World, TArray<FEIFlyingNumber>& Numbers, int32 Number, uint8 Flags, double AgeSeconds)
{
	const double Now = World ? World->GetRealTimeSeconds() : 0.0;
	Numbers.RemoveAll([Now](const FEIFlyingNumber& F) { return Now - F.Start > 3.5; });
	if (EIOptions::Get("show_flying_hp") == 0)
	{
		return false;
	}
	Numbers.Add({Number, Flags, Now - AgeSeconds});
	return true;
}

int32 EIHitFeedback::Present(AActor& Body, const FEIHitShown& Hit, TArray<FEIFlyingNumber>& Numbers, AEIParticles* Fx,
	AEIGroundMarks* Marks)
{
	EIUnitView::Presentation Shown;
	const bool bRead = EIUnitView::ReadPresentation(&Body, Shown);
	// CL-506: only a body this seat sees takes the number (the original's perceived bit), on the host and a guest alike.
	const bool bSeen = !bRead || Shown.Visible;
	// FlyingHP.add: the number from when it happened; the electrical bit is the spark's, not the label's.
	if (bSeen && AddNumber(Body.GetWorld(), Numbers, Hit.Number, uint8(Hit.Flags & 0x0b), Hit.AgeSeconds))
	{
		if (AEIUnit* Unit = Cast<AEIUnit>(&Body)) ++Unit->FlyingNumbersAdded;  // the report's count (CL-473)
	}
	int32 Spawned = 0;
	if (!bRead || !Shown.Figure) return Spawned;
	// game.electrical_hit (game.gd:1438): 0x2043 on bone 7 sized by the body's height, k118 10; a figure without that bone
	// or "bd" carries it at its feet raised by its height (particle_system.gd _sample_unit_point, 487-496). The host's had
	// followed the capsule, a guest's the replica's root at a fixed height.
	if (bSeen && (Hit.Flags & 4) && AgeTicks(Hit.AgeSeconds) < 7)
	{
		const float Size = Shown.HalfHeight / 50.0f;
		// An online autochess guest passes no effects: its spark comes with the host's recorded ones, the flash does not (CL-985).
		if (Fx && (Fx->SpawnOn(0x2043, &Body, 7, {0.0f, 0.0f, 0.0f}, Size, 10.0f, 0.0f, 0, Hit.AgeSeconds)
			|| Fx->SpawnOn(0x2043, &Body, INDEX_NONE, {0.0f, 0.0f, Size}, Size, 10.0f, 0.0f, 0, Hit.AgeSeconds)))
			Spawned |= Spark;
		// PAR-f91a243: and the struck figure lit for 4 ticks (game.gd:1444 marks.flash(u, 4); the original's
		// electrical wound handler 0x537c00), less the time the seat heard it late.
		Shown.Figure->FlashLit(4.0f * AEIParticles::TickSeconds - FMath::Max(0.0f, Hit.AgeSeconds));
	}
	if (PresentBlood(Body, Hit, Fx, Marks)) Spawned |= Blood;
	return Spawned;
}
