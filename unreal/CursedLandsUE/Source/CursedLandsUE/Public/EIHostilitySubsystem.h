#pragma once

#include "CoreMinimal.h"
#include "EIFormats.h"
#include "EIAuthoritySubsystem.h"
#include "EIHostilitySubsystem.generated.h"

class AEIUnit;

// The units' hostility masks and the spreading of hostility through groups of
// diplomacy friends (ei::play::Hostility; ai.gd _hate, _hostility_tick), on
// the original 55 ms logic tick. A unit whose mask grows looks again at the
// units it perceives and takes on one of a side it now hates.
UCLASS()
class CURSEDLANDSUE_API UEIHostilitySubsystem : public UEIAuthoritySubsystem
{
	GENERATED_BODY()

public:
	static UEIHostilitySubsystem* Get(const UObject* WorldContext);

	// Gives the unit its slot (AEIUnit::HostilityId); help radius in metres (< 0: ai.reg).
	void Register(AEIUnit* Unit, float HelpRadius = -1.0f);
	TConstArrayView<TWeakObjectPtr<AEIUnit>> RegisteredUnits() const { return Registry; }
	// _hate: the side into the unit's mask (the party's for a party unit);
	// bAttacked marks the unit even when the side was there already.
	void Hate(AEIUnit* Unit, int32 Side, bool bAttacked);
	bool Hates(const AEIUnit* Unit, int32 Side) const;
	TArray<int32> Mask(const AEIUnit* Unit) const;
	// propagate_hostility: a damaged unit, if marked, passes its hostility on now.
	void Propagate(AEIUnit* Unit);
	// seen_murder, before the victim falls: its friends that see it or the
	// killer notice the killer and hate the killer's side unless it is a friend.
	int32 SeenMurder(AEIUnit* Dead, AEIUnit* Killer);
	// The AI's sounds (ai.gd call_for_help, noise_event, the delayed sounds):
	// a call for help at the threat's spot reaches the caller's friends within
	// its help radius, a noise the hostile units within 50 m that hear it; each
	// becomes a suspicion of 900 (-3) after 26 ticks.
	void CallForHelp(AEIUnit* Caller, AEIUnit* Threat);
	// hit_hook(u, null): a strike that names no attacker calls at the struck unit's own spot.
	void CallForHelpHere(AEIUnit* Caller);
	// Alarms (ei::play::AlarmWorld): an alerted unit, a raised alarm (scripts
	// will force them), the alarm's point (UE), the unit's alarm state for saves.
	void Alert(AEIUnit* Unit);
	void RaiseAlarm(int32 Index, const FVector& At, bool bForce);
	bool AlarmOn(int32 Index) const { return Index >= 0 && Index < ei::play::AlarmSlots && Alarms.alarms[size_t(Index)].on; }
	FVector AlarmPoint(int32 Index) const;
	// AlarmTime (vm.gd: world.ai.alarm(id).time): the alarm's tick count, 0 for an unknown slot.
	int32 AlarmTime(int32 Index) const { return Index >= 0 && Index < ei::play::AlarmSlots ? Alarms.alarms[size_t(Index)].time : 0; }
	bool IsAlerted(const AEIUnit* Unit) const;
	int32 AlarmLeft(const AEIUnit* Unit) const;
	void RestoreAlarmState(AEIUnit* Unit, int32 LogicIdx, bool bAlerted, int32 Left);
	void SaveAlarms(TArray<bool>& On, TArray<int32>& Time, TArray<FVector>& Pos) const;
	void RestoreAlarms(const TArray<bool>& On, const TArray<int32>& Time, const TArray<FVector>& Pos);
	// PAR-fafc114: the sounds queued for one listener, and one put back on a load.
	TArray<ei::play::DelayedSound> SoundsFor(const AEIUnit* Listener) const;
	AEIUnit* SoundThreat(const ei::play::DelayedSound& Sound) const;
	void RestoreSound(const AEIUnit* Listener, const FVector2D& At, int32 Ticks, const AEIUnit* Threat);
	int32 Alerts = 0, AlarmsRaised = 0, LogicSwitches = 0;
	void Noise(AEIUnit* Source, float Loud);
	// A noise of Source's made at a point (game.exe 0x5c98c0): its enemies within hearing of At come to look at At
	// after Ticks (PAR-2103cfa: a fireball's blast).
	void NoiseAt(AEIUnit* Source, const FVector& At, float Loud, int32 Ticks);
	int32 LogicTicks = 0;
	// world.time: the double sum of the 55 ms steps, as it reads during the units' tick. Deadlines made as
	// time + n x TICK and read against it (ai.gd _calm_busy) land a tick late wherever the sum falls short of
	// the product, so it is the same sum here. The check restarts it at its tick 0, where Godot's reads 0.
	double SimTimeNow() const { return SimClock; }
	// The world seconds gathered toward the next 55 ms tick (UEIGameEngine's whole world steps).
	float SimAccumNow() const { return SimAccum; }
	void RestartSimClock() { SimClock = 0.0; SimAccum = 0.0f; FieldCarry = 0.0; }
	static void SetFieldSpeed(const UObject* Context, int32 Speed);
	float FieldFrameSeconds(float Seconds, float Rate);
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;
	int32 HelpCalls = 0, NoisesMade = 0, NoiseHearers = 0, SoundsDue = 0;
	int64 NoiseListenerSnapshots = 0, NoiseDiplomacyChecks = 0;
	// world.gd set_relation: units of side A no longer hate side B for the old reason.
	void ForgetSide(int32 SideA, int32 SideB);
	// A registered NPC taken under the player's control: a party member's
	// help radius and alarm entry (no alarm logics of its own).
	void JoinParty(AEIUnit* Unit);
	// A dismissed mercenary: an NPC's help radius and its AI's alarm logics again.
	void LeaveParty(AEIUnit* Unit, float HelpRadius);
	// The unit's help radius from its current descriptor (metres, < 0: ai.reg); a party unit keeps the party's.
	void SetHelpRadius(AEIUnit* Unit, float HelpRadius);
	float HelpRadiusOf(const AEIUnit* Unit) const;
	// A load: the saved mask, set directly (no marking, no spreading).
	void RestoreMask(AEIUnit* Unit, const TArray<int32>& Sides);
	// SetPlayer (original 52e970 from the script dispatch 4b6760 case 0x36): the new faction's enemy mask replaces
	// the unit's, so its personal hate for the old faction's reasons is gone; the faction's own enemies come from
	// the diplomacy rows. Claims still on their way to the unit go with it (AUD-a73d602).
	void NewFaction(AEIUnit* Unit);
	// SetEnemy (original 4b6760 case 0x38 -> 52e940): one unit's mask gains the side (side & 31, the original's bit),
	// its faction row unchanged; no attack mark and no spreading to its party. A grown mask looks again at what the
	// unit sees. SetDiplomacy for the unit's row and that column clears it again (ForgetSide). AUD-b5b7a8e.
	void AddEnemy(AEIUnit* Unit, int32 Side);

	virtual void TickAuthority(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIHostilitySubsystem, STATGROUP_Tickables); }

	// Smoke counters: masks grown by a claim (spreading), claims made.
	int32 Spread = 0, ClaimsMade = 0, Witnesses = 0, Propagated = 0, StepNoises = 0;
	// ACC-2457ef6: AIViewer::Refresh's countdown per hostility id (8 + Rand & 3 ticks); at 0 the unit trades claims
	// with its allies in reach, as UnitServer::PropagateHostility does after each nearby-list refresh.
	TArray<int32> NearbyCountdown;
	int32 Reshares = 0;
	int32 PendingClaims() const { return int32(Net.pending.size()); }

private:
	friend class FEIHearingFeetTest;
	friend class FEIAlarmSightEnemyListTest;  // CursedLands.Campaign.AI.AlarmSightEnemyList (AUD-cc06b6e)
	friend class FEICorpseScanWatchersTest;  // CursedLands.Campaign.AI.CorpseScanWatchers (AUD-ebfbfc0)
	void SimTickStart(UWorld* InWorld, ELevelTick TickType, float DeltaSeconds);
	FDelegateHandle SimTickHandle;
	double SimClock = 0.0;
	float SimAccum = 0.0f;
	double FieldCarry = 0.0;  // world seconds owed (or advanced) by a change of tick period
	void Refresh();
	void Changed(const TArray<TArray<int32>>& Before);
	TArray<TArray<int32>> Masks() const;
	std::vector<ei::play::Listener> Listeners() const;
	void QueueNoise(AEIUnit* Source, float Loud, TOptional<std::vector<ei::play::Listener>>& ListenersForPass);
	// CorpseWatcher: living units that see a dead friend suspect its body (800, -3).
	void CorpseScan();
	int32 CorpsePairChecks = 0;  // body and watcher pairs CorpseScan looked at (AUD-ebfbfc0)
	std::vector<ei::play::DelayedSound> Sounds;
	std::vector<ei::play::AlarmUnit> AlarmUnits;
	ei::play::AlarmWorld Alarms;
	void Switched(const std::vector<int>& Units);
	void AlarmChecks();
	int32 AlarmsRaisedCount() const
	{
		int32 N = 0;
		for (const ei::play::Alarm& A : Alarms.alarms)
		{
			N += A.on ? 1 : 0;
		}
		return N;
	}

	TArray<TWeakObjectPtr<AEIUnit>> Registry;
	std::vector<ei::play::HostilityUnit> Units;
	ei::play::Hostility Net;
	float Clock = 0.0f;
};
