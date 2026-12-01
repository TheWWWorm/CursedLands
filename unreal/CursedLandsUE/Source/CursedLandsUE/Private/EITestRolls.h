#pragma once

#include "CoreMinimal.h"

class AActor;

// The exact state checks (unreal/tools/state_checks.py) supply every gameplay roll by
// purpose and unit, the same values as unreal/godot/gameplay_check.gd, because the two
// engines draw in a different order and one shared stream would not line up. Inert in a game: nothing
// switches it on but -EIGameplayCheck with an exact scenario, and a roll site only reads one bool.
namespace EITestRolls
{
enum class EPurpose : uint8
{
	Hit,         // the attacker's residue, 0 .. the spread's steps
	Damage,      // the attacker's fraction of its damage range; by strike, not by draw
	Part,        // the victim's row of HIT_TABLE
	PartNear,    // the victim's pick among its intact parts when the neighbours are gone
	Flinch,      // the victim: 1 flinches, 0 does not
	Chatter,     // the speaker's raw value (% 1001)
	Notice,      // the watcher's raw value (& 3): its candidate list's life
	Rest,        // raw value (% 11)
	GlanceCount, // raw value (& 3)
	GlanceAngle, // fraction of a turn
	GlanceTime,  // fraction between a quarter and all of the longest hold
	Clip,        // raw value: the clip among equal ADB records
	Flee,        // fraction of the jitter's range
	Spot,        // fraction of the spot's square
	Suspicion,   // raw value, then pairs of angle and hold
	Count
};

extern bool bActive;
// A logic tick per frame (the exact mode). Off: the rolls stay authored, but frames are shorter than a tick
// and everything else runs as in a game (state_checks.py --frame-hz), to see what only real frames do.
extern bool bTickFrames;
// The arrow starts at a point both engines agree on, not at the animated hand.
extern bool bSharedArrowStart;

inline bool On() { return bActive; }
inline bool TickFrames() { return bActive && bTickFrames; }
// Scenario json: {"default": {"hit": [..], ..}, "<role>": {..}}.
void Configure(const TSharedPtr<class FJsonObject>& Rolls);
void SetRole(const AActor* Unit, const FString& Role);
// Every frame from here on a logic tick long, with no waiting. This engine's targets leave out
// FApp's fixed time step (WITH_FIXED_TIME_STEP_SUPPORT 0), so the step is set where the frame's delta
// has been worked out and the world tick has not yet read it.
void UseFixedStep(float Seconds);
double Value(EPurpose Purpose, const AActor* Who);
// Every draw so far but the clips', for the check's file: [tick, purpose, role, value].
extern int32 CurrentTick;
TArray<TSharedPtr<class FJsonValue>> DrawLog();
// A point for the check's file, in EI metres: [tick, name, x, y, z].
void Note(const TCHAR* Name, const FVector& At);
// The value of `Purpose` for this unit's latest strike (the last Hit it drew), so that a roll made at the
// swing in one engine and at the blow in the other reads the same entry. A direct shot's launch reads it
// too, before its contact draws the hit: gameplay_check.gd damage() at Projectile's strike_record.
double ValueByStrike(EPurpose Purpose, const AActor* Who);

// The site's normal draw unless a check is on.
template <typename FNormal>
inline auto Roll(EPurpose Purpose, const AActor* Who, FNormal&& Normal) -> decltype(Normal())
{
	using FResult = decltype(Normal());
	return UNLIKELY(bActive) ? FResult(Value(Purpose, Who)) : Normal();
}

// A fraction of the range Lo .. Hi.
template <typename FNormal>
inline float RollRange(EPurpose Purpose, const AActor* Who, float Lo, float Hi, FNormal&& Normal)
{
	return UNLIKELY(bActive) ? Lo + float(Value(Purpose, Who)) * (Hi - Lo) : float(Normal());
}
}
