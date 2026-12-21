#pragma once

#include "CoreMinimal.h"
#include "EIAuthoritySubsystem.h"
#include "EIUnitFog.generated.h"

// The remake's unit fog (game/unit_fog.gd UnitFog, option "unit_fog", on by
// default; ei::fog): every 0.1 s a unit is shown only within 2 x max(sight x
// sight factor, life sense) + 5 m of a living party member and with a line
// to it: the eye ray through the scene (a WorldStatic trace: terrain and map
// objects), one of four body rays over the terrain, or the observer's life
// sense. Hidden units stay simulated; only their drawing, health bar, picking
// and footprints go. Party units are always shown. -EINoUnitFog turns it off.
UCLASS()
class CURSEDLANDSUE_API UEIUnitFogSubsystem : public UEIAuthoritySubsystem
{
	GENERATED_BODY()

public:
	static UEIUnitFogSubsystem* Get(const UObject* WorldContext);
	// UnitFog.active(): option unit_fog, unless -EINoUnitFog.
	bool IsActive() const;

	virtual void TickAuthority(float DeltaTime) override;
	// CL-171: a zone being built (StartPlay) lists no unit outside the party until the fog has decided what the
	// party sees. Units start unfogged, and the first pass waits for the placed party, so every NPC of the zone
	// was on the minimap (both seats: the guests' subjects are FoggedForPeers) while it loaded.
	void AwaitFirstPass() { bAwaitingPass = true; }
	// Dark and Wet from the clock and the weather (AUD-09baf09: also during a revisit's catch-up).
	void SampleSight();
	// The casting player's exact additions to this tick's visible group.
	void Reveal(class AEIUnit* Caster, class AEIUnit* Unit);
	void ClearReveals();
	void RevealedTo(TFunctionRef<bool(const AEIUnit*)> Owns, TArray<AEIUnit*>& Out) const;
	// The unit's sight by the light and weather (m): the eye's reach, and the vision range a party unit reveals
	// hidden footprints within (PAR-719e62a).
	float SightReachOf(const class AEIUnit* U) const;
	bool Unsettled(const class AEIUnit* U) const;
	// AUD-15a7ba2 (unit_fog.gd _unoccluded): a unit's body for the fog's rays: its stand point (cm), its eye (EI
	// metres: AEIUnit::EyeZ, the standing eye for an observer, the posture's for a target) and its measured figure
	// radius (m; the capsule's, capped at 0.45 m, only without a figure).
	static void FogBody(const class AEIUnit* U, bool bTarget, FVector& Feet, float& EyeZ, float& RadiusM);
	bool AwaitingPass() const { return bAwaitingPass; }
	// GH-268: a world point within some party eye's range (2 x max(sight x factor, life sense) + 5 m, the original's
	// plain relevance radius), or nothing fogged now (option off, a village, a conversation, no party). Spell effects
	// and lights with no unit of their own are drawn only there. The fog runs on the authority (the host); a guest's
	// subsystem never passes and sees every point, its units' effects following their replicas.
	bool PointSeen(const FVector& At) const;
	// The verdict PointSeen reads: the host's own pass, or on a guest the host's eyes from its view (ONE-fog-sight).
	bool Fogging() const { return bFogging; }
	void SetPeerSight(bool bInFogging, const TArray<FVector>& Circles) { bFogging = bInFogging; SightCircles = Circles; }
	// The last pass's eyes: feet X, Y and range (cm) in Z.
	TArray<FVector> SightCircles;
	// LMP (AUD-142d01a): each player sees by its own units only, radially (unit_fog.gd party_eyes_for(player, shared
	// false); _unoccluded passes every ray test under LMP), as the original server keeps relevance per player. The
	// host's own seat shows player 0's verdict (bFogged, SightCircles); each peer is sent its own. Outside LMP every
	// seat keeps the one shared verdict (FoggedForPeers, SightCircles).
	bool LmpFog() const { return bLmpFog; }
	bool FoggedFor(const class AEIUnit* U, int64 Player) const;
	static bool FoggedForPlayer(const class AEIUnit* U, int64 Player);
	// A target shown to this player, accounting for script and shot visibility as well as fog.
	static bool VisibleToPlayer(const class AEIUnit* U, int64 Player);
	void SightCirclesFor(int64 Player, TArray<FVector>& Out) const;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIUnitFogSubsystem, STATGROUP_Tickables); }
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override
	{
		return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
	}

	// Smoke counters: refreshes, units hidden / shown at the last one, and
	// how the shown ones were seen (eye ray, body ray, life sense).
	int32 Refreshes = 0, Hidden = 0, Shown = 0, PeakHidden = 0;
	// Units seen part drawn at a refresh (fading in or out, GitHub #172), and the most at once.
	int32 Fading = 0, PeakFading = 0;
	int32 ByEye = 0, ByBody = 0, ByLife = 0;
	// GitHub #288: units shown because they stand in the party's Clairvoyance, and its areas at the last refresh.
	int32 ByClairvoyance = 0, ClairvoyanceAreas = 0;
	// CL-559/560/563: units shown only because an eye had noticed them, beyond that eye's reach (sight_list_for keeps
	// a noticed unit at any range), at the last refresh and the most at once; and the farthest such sighting this
	// run: the unit, the eye, the distance and reach (m), and the unit's own action and target.
	int32 NoticedFar = 0, PeakNoticedFar = 0;
	float FarthestNoticedM = 0.0f;
	FString FarthestNoticed;
	// The first eye's range (m) and the units within some eye's range.
	float FirstRange = 0.0f;
	int32 InRange = 0;
	// World.darkness and weather_sight_factor now (also with the fog off): the
	// sight factor of every unit (AEIUnit::SightFactor).
	float Dark = 0.0f, Wet = 1.0f;

private:
	TArray<TPair<TWeakObjectPtr<AEIUnit>, TWeakObjectPtr<AEIUnit>>> Reveals;
	float Countdown = 0.0f;
	bool bChecked = false, bOff = false;
	bool bAwaitingPass = false;
	bool bFogging = false;
	bool bLmpFog = false;
	TMap<TWeakObjectPtr<const class AEIUnit>, uint64> LmpSeen;  // bit N: player N sees it
	TMap<int64, TArray<FVector>> LmpCircles;
	friend class FEIFogSpellFxTest;
	friend class FEILmpPlayerFogTest;
	friend class FEIFogClairvoyanceTest;
};
