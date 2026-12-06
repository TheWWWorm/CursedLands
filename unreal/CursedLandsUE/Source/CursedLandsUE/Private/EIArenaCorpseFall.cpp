#include "EIArenaState.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Engine/World.h"

namespace
{
// ArenaPveMatch._corpse_clearance: how far the shown parts' lowest vertex stands above the ground under the unit (cm).
float ArenaCorpseClearance(const AEIUnit& Unit)
{
	float Lowest = TNumericLimits<float>::Max();
	Unit.Figure->EachPartVertices([&](const std::vector<ei::Vec3>& Points)
	{
		for (const ei::Vec3& P : Points) Lowest = FMath::Min(Lowest, P.z * 100.0f);
	});
	if (Lowest == TNumericLimits<float>::Max()) return 0.0f;
	const FVector Feet = Unit.FeetLocation();
	float Ground = Feet.Z;
	if (const UWorld* World = Unit.GetWorld())
	{
		FHitResult Hit;
		FCollisionQueryParams Query(SCENE_QUERY_STAT(ArenaCorpseGround), false, &Unit);
		if (World->LineTraceSingleByChannel(Hit, Feet + FVector(0, 0, 50), Feet - FVector(0, 0, 2000), ECC_WorldStatic, Query))
			Ground = Hit.ImpactPoint.Z;
	}
	return FMath::Max(0.0f, Lowest - Ground);
}
}

void ArenaCorpseFalls(FEIArenaState& Arena, float Delta)
{
	TSet<const AEIUnit*> Present;
	for (auto& Pair : Arena.Boards)
	{
		if (!Pair.second) continue;
		for (auto& Actor : Pair.second->Actors)
		{
			AEIUnit* Unit = Actor->Unit.Get();
			if (!Unit || !Unit->Figure) continue;
			FEIArenaCorpseFall* Fall = Arena.CorpseFalls.Find(Unit);
			if (Unit->IsAlive() || Unit->Figure->Template() != TEXT("unmocu"))
			{
				if (Fall)
				{
					if (Fall->Figure.Get() == Unit->Figure)
					{
						Unit->Figure->SetRelativeTransform(Fall->Base);
						Unit->Figure->HoldTime(false);
					}
					Arena.CorpseFalls.Remove(Unit);
				}
				continue;
			}
			Present.Add(Unit);
			if (!Fall || Fall->Figure.Get() != Unit->Figure)
			{
				FEIArenaCorpseFall Start;
				Start.Figure = Unit->Figure;
				Start.Base = Unit->Figure->GetRelativeTransform();
				FVector Centre;
				Start.Pivot = Unit->Figure->FigureCentre(Centre) ? Start.Base.TransformPosition(Centre) : Start.Base.GetLocation();
				Fall = &Arena.CorpseFalls.Add(Unit, Start);
			}
			if (Fall->bLanded) continue;
			Fall->Age += FMath::Max(0.0f, Delta);
			const float Age = Fall->Age;
			// Turned about the body, not the raised rig origin, so the corpse stays where it fell as it collapses.
			const FQuat Tilt(FVector::XAxisVector, PI * 0.5f * FMath::SmoothStep(0.0f, 0.8f, Age));
			Unit->Figure->SetRelativeTransform(Fall->Base * FTransform(Tilt, Fall->Pivot - Tilt.RotateVector(Fall->Pivot)));
			const float Clearance = ArenaCorpseClearance(*Unit);
			FVector At = Unit->Figure->GetRelativeLocation();
			At.Z -= Age >= 0.8f ? Clearance : FMath::Min(490.0f * Age * Age, Clearance);
			Unit->Figure->SetRelativeLocation(At);
			if (Age >= 0.8f)
			{
				Unit->Figure->HoldTime(true);
				Fall->bLanded = true;
			}
		}
	}
	for (auto It = Arena.CorpseFalls.CreateIterator(); It; ++It)
		if (!Present.Contains(It.Key().Get())) It.RemoveCurrent();
}
