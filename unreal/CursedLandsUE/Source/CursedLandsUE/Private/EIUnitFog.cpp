#include "EIUnitFog.h"
#include "EIServer.h"
#include "EICoopFrontend.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopCommandFacade.h"
#include "EILmp.h"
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
	int64 Owner = 0;  // LMP: the player whose eyes these are
};

uint64 PlayerBit(int64 Player)
{
	return Player >= 0 && Player < 64 ? uint64(1) << Player : 0;
}

}  // namespace

// The fog's sight query setups and its rays, counted for CursedLands.Campaign.Fog.SightQueryBuiltOnce (AUD-520ebd7).
static int32 GEIFogSightQueries = 0, GEIFogSightRays = 0;
void EIUnitFogSightCounts(int32& Queries, int32& Rays) { Queries = GEIFogSightQueries; Rays = GEIFogSightRays; }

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
	if (EIServer::Requested() && !EIServer::Settings().bFog) return false;
	// UnitFog.sight_active: world mode 3 (the village screen) lists every object (issue 170). A network game always
	// limits each player to its relevance list (s.multiplayer_game, the original's server); the option "unit_fog"
	// (Fog of war, single player) only adds it to single player (PAR-b19cdfc: before, the option off showed a co-op
	// or LMP game's every unit on every seat).
	const UEICoopFrontend* Coop = UEICoopFrontend::Get(this);
	const bool bNetworkGame = EILmp::Active(this) || (Coop && Coop->InGame());
	return (bNetworkGame || EIOptions::Get("unit_fog") != 0) && !FParse::Param(FCommandLine::Get(), TEXT("EINoUnitFog"))
		&& !UEIBriefingSubsystem::IsVillage(this);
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
	if (!U || U->bPlayerUnit) return false;
	if (bAwaitingPass) return IsActive();
	// The first row of a mid-game spawn may precede the next sight pass.
	// Its default drawing flag says nothing about either player's sight.
	return bLmpFog && !LmpSeen.Contains(TWeakObjectPtr<const AEIUnit>(U));
}

bool UEIUnitFogSubsystem::FoggedFor(const AEIUnit* U, int64 Player) const
{
	if (!U) return true;
	if (!bLmpFog || U->bPlayerUnit || U->bTalkRevealed || bAwaitingPass) return U->FoggedForPeers();
	// No player has seen an unsettled spawn. FindRef returns the empty
	// mask in that case, keeping the per-viewer check to one lookup.
	const uint64 Seen = LmpSeen.FindRef(TWeakObjectPtr<const AEIUnit>(U));
	return !(Seen & PlayerBit(Player));
}

bool UEIUnitFogSubsystem::FoggedForPlayer(const AEIUnit* U, int64 Player)
{
	const UEIUnitFogSubsystem* Fog = U ? Get(U) : nullptr;
	return Fog ? Fog->FoggedFor(U, Player) : U && U->FoggedForPeers();
}

bool UEIUnitFogSubsystem::VisibleToPlayer(const AEIUnit* U, int64 Player)
{
	// On the authority IsHidden also includes player zero's fog fade. Only the
	// issuing player's sight decides that part, including for a hired follower.
	return U && !U->bScriptHidden && !U->bShotHidden && (!U->IsHidden() || U->FogDrawnOut())
		&& !FoggedForPlayer(U, Player);
}

void UEIUnitFogSubsystem::SightCirclesFor(int64 Player, TArray<FVector>& Out) const
{
	Out = bLmpFog ? LmpCircles.FindRef(Player) : SightCircles;
}

UEIUnitFogSubsystem* UEIUnitFogSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIUnitFogSubsystem>() : nullptr;
}

float UEIUnitFogSubsystem::SightReachOf(const AEIUnit* U) const
{
	return U ? U->SightCm() / 100.0f * ei::fog::sightFactor(Dark, U->NightSight(), Wet) : 0.0f;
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

void UEIUnitFogSubsystem::Reveal(AEIUnit* Caster, AEIUnit* Unit)
{
	if (!Caster || !Caster->bPlayerUnit || !Unit || Unit->bAbsent) return;
	Reveals.AddUnique(TPair<TWeakObjectPtr<AEIUnit>, TWeakObjectPtr<AEIUnit>>(Caster, Unit));
	Countdown = 0.0f; // A spell tick can be shorter than the usual fog refresh.
}

void UEIUnitFogSubsystem::ClearReveals()
{
	if (Reveals.IsEmpty()) return;
	Reveals.Reset();
	Countdown = 0.0f;
}

void UEIUnitFogSubsystem::RevealedTo(TFunctionRef<bool(const AEIUnit*)> Owns, TArray<AEIUnit*>& Out) const
{
	for (const auto& Pair : Reveals)
		if (Pair.Key.IsValid() && Pair.Value.IsValid() && Owns(Pair.Key.Get())) Out.AddUnique(Pair.Value.Get());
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
		bLmpFog = false;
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
	// LMP: whose eyes each member's are (Session's controller: a guest's hero, the commander of its follower, else
	// the host's 0).
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	const bool bLmp = Session && EILmp::Active(this);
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
		E.SightReach = SightReachOf(U);
		E.Life = U->LifeSense();
		E.Owner = bLmp ? EICoopCommand::Commander(U) : 0;
		Eyes.Add(E);
	}
	if (Eyes.IsEmpty())
	{
		// No party (the map viewer, or the whole party fallen): nothing to fog by. A zone without a party at all
		// (the map viewer) lists by the camera as before; one whose party is not placed yet waits for it.
		const AEIPlayGameMode* Mode = Cast<AEIPlayGameMode>(World->GetAuthGameMode());
		if (!Mode || Mode->Party.IsEmpty()) bAwaitingPass = false;
		bFogging = false;
		bLmpFog = false;
		return;
	}
	SightCircles.Reset(Eyes.Num());
	for (const FEye& E : Eyes) SightCircles.Add(FVector(E.Feet.X, E.Feet.Y, E.Range * 100.0));
	// GitHub #288: the party's running Clairvoyances. The original puts every unit within one's radius in the
	// casting player's visible group (0x682610 case 0x14 -> +0x50f8, read by PlayerSee and IsUnitVisible), so those
	// units show with no line of sight; and its circle is seen ground, where the spell's ring and light are drawn
	// (PointSeen, also on a guest, which receives these circles with the eyes).
	// A reveal contributes only that unit, never a sight circle or a nearby body.
	TMap<AEIUnit*, uint64> Revealed;
	for (const auto& Pair : Reveals)
		if (Pair.Key.IsValid() && Pair.Value.IsValid())
			Revealed.FindOrAdd(Pair.Value.Get()) |= PlayerBit(bLmp ? EICoopCommand::Commander(Pair.Key.Get()) : 0);
	TArray<FVector> Clairvoyance;
	if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
		Spells->ClairvoyanceAreas([](const AEIUnit* C) { return C->bPlayerUnit; }, Clairvoyance);
	SightCircles.Append(Clairvoyance);
	ClairvoyanceAreas = Clairvoyance.Num();
	// LMP: each player's own circles and Clairvoyances (the casting player's visible group, 0x682610 case 0x14).
	bLmpFog = bLmp;
	LmpSeen.Reset();
	LmpCircles.Reset();
	TMap<int64, TArray<FVector>> LmpClairvoyance;
	if (bLmp)
	{
		for (const FEye& E : Eyes) LmpCircles.FindOrAdd(E.Owner).Add(FVector(E.Feet.X, E.Feet.Y, E.Range * 100.0));
		TArray<int64> Owners;
		LmpCircles.GetKeys(Owners);
		for (const int64 Owner : Owners)
		{
			TArray<FVector>& Areas = LmpClairvoyance.Add(Owner);
			if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
				Spells->ClairvoyanceAreas([Owner](const AEIUnit* C) { return EICoopCommand::Commands(Owner, C); }, Areas);
			LmpCircles[Owner].Append(Areas);
		}
		SightCircles = LmpCircles.FindRef(0);  // the host's own seat
	}
	++Refreshes;
	Hidden = Shown = ByEye = ByBody = ByLife = InRange = Fading = ByClairvoyance = NoticedFar = 0;
	FirstRange = Eyes[0].Range;
	// World.terrain_ray runs on the nav grid, which carries the map objects'
	// heights, so the body rays are scene traces too.
	// Crowns let it through (sight_ray > 0.0001): their meshes are left out of
	// the trace and the ray through a trunk's column stops it.
	const AEIMapActor* Map = AEIMapActor::Find(this);
	// The map's crowns, left out of every ray, go into one query for the whole pass; each pair copies it once and adds
	// its two units. Before, each ray (an eye ray and up to four body rays a pair) copied the query and walked the
	// map's list again (AUD-520ebd7).
	FCollisionQueryParams Sight(SCENE_QUERY_STAT(EIUnitFog), false);
	if (Map)
	{
		Map->IgnoreSightPass(Sight);
	}
	++GEIFogSightQueries;
	auto Clear = [World, Map](const FVector& A, const FVector& B, const FCollisionQueryParams& Params)
	{
		++GEIFogSightRays;
		return !World->LineTraceTestByObjectType(A, B, FCollisionObjectQueryParams(ECC_WorldStatic), Params) && (!Map || Map->SightRay(A, B) > 0.0001f);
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
		const uint64 RevealMask = Revealed.FindRef(U);
		bool bSeen = RevealMask != 0, bNear = false;
		if (bLmp)
		{
			// unit_fog.gd sees under LMP: a player's eye within its reach sees it, with no ray (the original's
			// radial relevance); a player's Clairvoyance shows what stands in it.
			uint64 Seen = RevealMask;
			for (const auto& [Owner, Areas] : LmpClairvoyance)
				for (const FVector& A : Areas)
					if (FVector::DistSquared2D(U->GetActorLocation(), FVector(A.X, A.Y, 0.0)) < A.Z * A.Z) Seen |= PlayerBit(Owner);
			for (const FEye& E : Eyes)
			{
				const float EX = float(E.Feet.X / 100.0), EY = float(-E.Feet.Y / 100.0);
				const float D = FMath::Sqrt((TX - EX) * (TX - EX) + (TY - EY) * (TY - EY));
				const float Reach = ei::fog::reach(E.SightReach, U->VisFactor(), U->SightDetect(), E.Life);
				// PAR-943bd1d, sight_list_for(player): what this player's own eye has noticed or seen dead shows within
				// the relevance radius (CL-559, as the shared pass); the pooled bNoticed would leak another player's.
				const AEIUnitAI* EyeAI = Cast<AEIUnitAI>(E.Unit->GetController());
				const bool bMine = EyeAI && (EyeAI->HasNoticed(U) || EyeAI->SeenCorpses.Contains(TWeakObjectPtr<AEIUnit>(U)));
				if (ei::fog::eyeTests(D, Reach, bMine, ei::fog::relevance(E.Range))) Seen |= PlayerBit(E.Owner);
				bNear |= D < Reach;
			}
			LmpSeen.Add(TWeakObjectPtr<const AEIUnit>(U), Seen);
			bSeen = (Seen & PlayerBit(0)) != 0;
			U->SetFogged(!bSeen, false);
			InRange += bNear ? 1 : 0;
			Fading += U->FogShown > 0.0f && U->FogShown < 1.0f ? 1 : 0;
			++(bSeen ? Shown : Hidden);
			continue;
		}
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
		// The eye that saw it, when every eye that did stood beyond its reach (the noticed rule alone).
		const FEye* FarEye = nullptr;
		float FarD = 0.0f, FarReach = 0.0f;
		for (const FEye& E : Eyes)
		{
			if (bSeen) break;
			const float EX = float(E.Feet.X / 100.0), EY = float(-E.Feet.Y / 100.0);
			const float D = FMath::Sqrt((TX - EX) * (TX - EX) + (TY - EY) * (TY - EY));
			// GitHub #128: the target's posture, casting and detectability scale the reach, as the original's sight does.
			const float Reach = ei::fog::reach(E.SightReach, U->VisFactor(), U->SightDetect(), E.Life);
			if (!ei::fog::eyeTests(D, Reach, bNoticed, ei::fog::relevance(E.Range)))
			{
				continue;
			}
			bNear |= D < Reach;
			FarEye = D < Reach ? nullptr : &E;
			FarD = D;
			FarReach = Reach;
			// _unoccluded: life sense, then the eye ray, then the body rays.
			if (ei::fog::lifeSees(E.Unit->LifeSense(), U->LifeDetect(), D, !U->IsAlive()))
			{
				bSeen = true;
				++ByLife;
				break;
			}
			FCollisionQueryParams Params = Sight;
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
		if (bSeen && FarEye && !bNear)
		{
			++NoticedFar;
			if (FarD > FarthestNoticedM)
			{
				FarthestNoticedM = FarD;
				const AEIUnitAI* Its = Cast<AEIUnitAI>(U->GetController());
				const AEIUnit* Aim = Its ? Its->ActTarget() : nullptr;
				FarthestNoticed = FString::Printf(TEXT("%s seen by %s at %.1f m (reach %.1f m), %s %s%s"), *U->Prototype,
					*FarEye->Unit->Prototype, FarD, FarReach, U->IsAlive() ? TEXT("alive") : TEXT("dead"),
					Its ? *Its->StateName() : TEXT("no ai"), Aim ? *(TEXT(" at ") + Aim->Prototype) : TEXT(""));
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
	PeakNoticedFar = FMath::Max(PeakNoticedFar, NoticedFar);
}
