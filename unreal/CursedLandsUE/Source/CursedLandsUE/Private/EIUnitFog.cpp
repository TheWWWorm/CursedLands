#include "EIUnitFog.h"
#include "EICoopSessionIdentity.h"
#include "EIOptions.h"

#include "Components/CapsuleComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats_fog.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIRainSnow.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIBriefings.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "HAL/IConsoleManager.h"

namespace
{
TAutoConsoleVariable<int32> HoldFirstFogPass(TEXT("ei.Test.HoldFirstFogPass"), 0,
	TEXT("Hold the first authority sight pass for the field-load minimap regression."), ECVF_Cheat);

struct FEye
{
	AEIUnit* Unit = nullptr;
	FVector Feet;  // cm
	float EyeZ = 0.0f, RadiusM = 0.0f, Range = 0.0f;  // EI metres
	float SightReach = 0.0f, Life = 0.0f;  // sight x factor, life sense (per target: ei::fog::reach)
};

}  // namespace

void UEIUnitFogSubsystem::FogBody(const AEIUnit* U, bool bTarget, FVector& Feet, float& EyeZ, float& RadiusM)
{
	const UCapsuleComponent* C = U->GetCapsuleComponent();
	const float Half = C ? C->GetScaledCapsuleHalfHeight() : 90.0f;
	Feet = U->GetActorLocation() - FVector(0.0, 0.0, Half);
	// observer.figure_radius / u.figure_radius: the measured body, wider than the capsule for a large creature.
	RadiusM = U->Figure && U->Figure->FigureRadius > 0.0f ? U->Figure->FigureRadius : (C ? C->GetScaledCapsuleRadius() : 40.0f) / 100.0f;
	// observer.eye_z(false) / u.eye_z(): the figure's height over the ground or floor, a flier's eye, the posture.
	EyeZ = float(U->EyeZ(bTarget) / 100.0);
}

bool UEIUnitFogSubsystem::IsActive() const
{
	// UnitFog.sight_active: world mode 3 (the village screen) lists every object (issue 170).
	return EIOptions::Get("unit_fog") != 0 && !FParse::Param(FCommandLine::Get(), TEXT("EINoUnitFog")) && !UEIBriefingSubsystem::IsVillage(this);
}

bool UEIUnitFogSubsystem::PointSeen(const FVector& At) const
{
	if (!bFogging) return true;
	for (const FVector& C : SightCircles)
		if (FVector::DistSquared2D(At, FVector(C.X, C.Y, 0.0)) <= C.Z * C.Z) return true;
	return false;
}

bool UEIUnitFogSubsystem::Unsettled(const AEIUnit* U) const
{
	return bAwaitingPass && U && !U->bPlayerUnit && IsActive();
}

UEIUnitFogSubsystem* UEIUnitFogSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIUnitFogSubsystem>() : nullptr;
}

void UEIUnitFogSubsystem::SampleSight()
{
	// AUD-09baf09: the AI reads its sight factor here, also through a revisit's catch-up, which runs before the
	// zone's first ordinary update has shown an hour: the campaign clock then (as Godot reads it), not noon.
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(this);
	const float Hour = Day && Day->bHourShown && !AEIPlayGameMode::AbsenceRunning(this) ? Day->ShownHour
		: Clock ? Clock->WorldHour : 12.0f;
	Dark = ei::fog::darkness(Hour);
	const AEIRainSnow* Weather = AEIRainSnow::Find(this);
	Wet = ei::fog::weatherFactor(Weather && Weather->State() != 0);
}

void UEIUnitFogSubsystem::TickAuthority(float DeltaTime)
{
	if (bAwaitingPass && HoldFirstFogPass.GetValueOnGameThread() != 0) return;
	if (AEIPlayGameMode::AbsenceRunning(this))
	{
		SampleSight();  // the residents simulating the revisit see by its hour and weather
		return;  // the party that sees is not placed yet
	}
	Countdown -= DeltaTime;
	if (Countdown > 0.0f)
	{
		return;
	}
	Countdown = ei::fog::Refresh;
	SampleSight();
	// Asked at each refresh: the zone is known once the map has loaded, and the option can change in play.
	if (!IsActive())
	{
		bFogging = false;
		bAwaitingPass = false;
		if (!bOff)
		{
			// _process, `not on and _was_on`: what the fog hid shows again.
			bOff = true;
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				It->SetFogged(false);
			}
			Hidden = 0;
		}
		return;
	}
	bOff = false;
	UWorld* World = GetWorld();
	// The party's eyes: living, shown members (party_eyes_for).
	TArray<FEye> Eyes;
	TArray<AEIUnit*> Others;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		AEIUnit* U = *It;
		if (!U->bPlayerUnit)
		{
			Others.Add(U);
			continue;
		}
		U->SetFogged(false);
		if (!U->IsAlive() || U->bScriptHidden)
		{
			continue;
		}
		FEye E;
		E.Unit = U;
		FogBody(U, false, E.Feet, E.EyeZ, E.RadiusM);
		const FEIUnitStats& S = U->Stats;
		// The senses with their magic effects (eagle sight, infravision, detect life).
		E.Range = ei::fog::range(U->SightCm() / 100.0f, ei::fog::sightFactor(Dark, U->NightSight(), Wet), U->LifeSense());
		E.SightReach = U->SightCm() / 100.0f * ei::fog::sightFactor(Dark, U->NightSight(), Wet);
		E.Life = U->LifeSense();
		Eyes.Add(E);
	}
	if (Eyes.IsEmpty())
	{
		// No party (the map viewer, or the whole party fallen): nothing to fog by. A zone without a party at all
		// (the map viewer) lists by the camera as before; one whose party is not placed yet waits for it.
		const AEIPlayGameMode* Mode = Cast<AEIPlayGameMode>(World->GetAuthGameMode());
		if (!Mode || Mode->Party.IsEmpty()) bAwaitingPass = false;
		bFogging = false;
		return;
	}
	SightCircles.Reset(Eyes.Num());
	for (const FEye& E : Eyes) SightCircles.Add(FVector(E.Feet.X, E.Feet.Y, E.Range * 100.0));
	// GitHub #288: the party's running Clairvoyances. The original puts every unit within one's radius in the
	// casting player's visible group (0x682610 case 0x14 -> +0x50f8, read by PlayerSee and IsUnitVisible), so those
	// units show with no line of sight; and its circle is seen ground, where the spell's ring and light are drawn
	// (PointSeen, also on a guest, which receives these circles with the eyes).
	TArray<FVector> Clairvoyance;
	if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
		Spells->ClairvoyanceAreas([](const AEIUnit* C) { return C->bPlayerUnit; }, Clairvoyance);
	SightCircles.Append(Clairvoyance);
	ClairvoyanceAreas = Clairvoyance.Num();
	++Refreshes;
	Hidden = Shown = ByEye = ByBody = ByLife = InRange = Fading = ByClairvoyance = 0;
	FirstRange = Eyes[0].Range;
	// World.terrain_ray runs on the nav grid, which carries the map objects'
	// heights, so the body rays are scene traces too.
	// Crowns let it through (sight_ray > 0.0001): their meshes are left out of
	// the trace and the ray through a trunk's column stops it.
	const AEIMapActor* Map = AEIMapActor::Find(this);
	auto Clear = [World, Map](const FVector& A, const FVector& B, const FCollisionQueryParams& Params)
	{
		FCollisionQueryParams Q = Params;
		if (Map)
		{
			Map->IgnoreSightPass(Q);
		}
		return !World->LineTraceTestByObjectType(A, B, FCollisionObjectQueryParams(ECC_WorldStatic), Q) && (!Map || Map->SightRay(A, B) > 0.0001f);
	};
	auto ToUE = [](const ei::Vec3& P) { return FVector(P.x * 100.0, -P.y * 100.0, P.z * 100.0); };
	// _process: while a conversation holds the camera the whole cast shows, wherever the actors stand.
	const UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(this);
	// Single player only (unit_fog.gd: not multiplayer_game): in co-op every seat keeps the fog's one verdict
	// (ONE-fog-talk).
	const bool bTalk = Talk && Talk->IsActive() && !EICoopSessionIdentity::MenuSession();
	bFogging = !bTalk;
	for (AEIUnit* U : Others)
	{
		FVector Feet;
		float TargetZ, RadiusM;
		FogBody(U, true, Feet, TargetZ, RadiusM);
		// sight_list_for: what the party has noticed or seen dead is tested at any range.
		bool bNoticed = false;
		for (const FEye& E : Eyes)
		{
			const AEIUnitAI* AI = Cast<AEIUnitAI>(E.Unit->GetController());
			bNoticed |= AI && (AI->HasNoticed(U) || AI->SeenCorpses.Contains(TWeakObjectPtr<AEIUnit>(U)));
		}
		const float TX = float(Feet.X / 100.0), TY = float(-Feet.Y / 100.0);
		bool bSeen = false, bNear = false;
		for (const FVector& A : Clairvoyance)
		{
			// The group's test (ClairvoyanceSeen, 0x5c0bd0): the 2D distance below the radius.
			if (FVector::DistSquared2D(U->GetActorLocation(), FVector(A.X, A.Y, 0.0)) < A.Z * A.Z)
			{
				bSeen = true;
				++ByClairvoyance;
				break;
			}
		}
		for (const FEye& E : Eyes)
		{
			if (bSeen) break;
			const float EX = float(E.Feet.X / 100.0), EY = float(-E.Feet.Y / 100.0);
			const float D = FMath::Sqrt((TX - EX) * (TX - EX) + (TY - EY) * (TY - EY));
			// GitHub #128: the target's posture, casting and detectability scale the reach, as the original's sight does.
			const float Reach = ei::fog::reach(E.SightReach, U->VisFactor(), U->SightDetect(), E.Life);
			if (!ei::fog::eyeTests(D, Reach, bNoticed))
			{
				continue;
			}
			bNear |= D < Reach;
			// _unoccluded: life sense, then the eye ray, then the body rays.
			if (ei::fog::lifeSees(E.Unit->LifeSense(), U->LifeDetect(), D, !U->IsAlive()))
			{
				bSeen = true;
				++ByLife;
				break;
			}
			FCollisionQueryParams Params(SCENE_QUERY_STAT(EIUnitFog), false);
			Params.AddIgnoredActor(E.Unit);
			Params.AddIgnoredActor(U);
			const FVector From(E.Feet.X, E.Feet.Y, E.EyeZ * 100.0);
			const FVector To(Feet.X, Feet.Y, TargetZ * 100.0);
			if (Clear(From, To, Params))
			{
				bSeen = true;
				++ByEye;
				break;
			}
			for (const ei::fog::Ray& R : ei::fog::bodyRays(EX, EY, E.EyeZ, E.RadiusM, TX, TY, TargetZ, RadiusM))
			{
				if (Clear(ToUE(R.a), ToUE(R.b), Params))
				{
					bSeen = true;
					break;
				}
			}
			if (bSeen)
			{
				++ByBody;
				break;
			}
		}
		U->SetFogged(!bSeen && !bTalk, !bSeen && bTalk);  // peers keep the fog's own result
		InRange += bNear ? 1 : 0;
		Fading += U->FogShown > 0.0f && U->FogShown < 1.0f ? 1 : 0;
		++(bSeen ? Shown : Hidden);
	}
	bAwaitingPass = false;  // every unit now carries the fog's verdict
	PeakHidden = FMath::Max(PeakHidden, Hidden);
	PeakFading = FMath::Max(PeakFading, Fading);
}
