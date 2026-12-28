#pragma once

#include "CoreMinimal.h"
#include "Math/Ray.h"
#include "AIController.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include <array>
#include "EIFormats.h"
#include "EIFormats_aiopts.h"
#include "EIFormats_audio.h"
#include "EIFormats_campaignai.h"
#include "EIFormats_controls.h"
#include "EIFormats_direct.h"
#include "Perception/AIPerceptionTypes.h"
#include "EIUnitAI.generated.h"

// Shared by the ordinary movement orders created by a single formation click.
struct FEIGroupMove
{
	TArray<TWeakObjectPtr<class AEIUnit>> Members;
	int32 StartingSlot = INDEX_NONE;
	// PAR-db92669: the members' mean logic position at the click (FormationOffsets 0x66fd30), before any of them steps.
	FVector Centre = FVector::ZeroVector;
};

class AEIUnit;
class UAISenseConfig_Sight;
class FEIHeroOrderObserver;

// The calm motivations, noticing and melee of the remake's units
// (game/src/game/ai.gd, unit.gd, combat.gd) on Unreal's AI framework:
//  - Sight is a UAIPerceptionComponent sense with the prototype's senses[0]
//    range and the race's vision arc, blocked by terrain and scenery collision.
//    Teams are the .mob sides; the attitude solver reads the .mob diplomacy
//    table, so only hostile sides (relation 2) are perceived as enemies.
//  - Guard (logic model 1, also 5): walk to a random reachable spot within the
//    guard radius (10 m when < 0) of the home point, then 1-4 glances, each
//    held stay*15/4 .. stay*15 ticks of 55 ms (stay = 10).
//  - Patrol (2): walk the .mob route point by point (ei::play::patrolRoute,
//    starting with point 1, a non-cyclic route walking back), then the point's
//    own glances, or a look round of 10..40 ticks without any. No route: a sentry.
//  - Sentry (3): hold the post and glance round.
//  - Fighting: run to melee reach (both body radii + max(range, 0.6 m)), strike
//    every max(strike delay, clip length), the delay being tuning_actions x
//    15 / actions ticks; the hit lands on the ADB hit frame. It hits when
//    Attack + 2k - (B + 1) reaches the target's Defence (k = 0..B, B = 40);
//    damage min..max loses the natural armour per damage type, then the worn
//    layers of the struck part group. Hit units
//    retaliate; a noticed enemy stays noticed (no leash).
// Party units (side 0) take the player's orders and fight enemies they see
// when idle (the default Aggressive setting).
UCLASS()
class CURSEDLANDSUE_API AEIUnitAI : public AAIController
{
	GENERATED_BODY()

public:
	AEIUnitAI(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get());

	void Configure(int32 InLogicModel, float InGuardRadius, const FVector& InHome, const TArray<FEIPatrolPoint>* InPatrol = nullptr);
	// The unit's sight (cm) and vision arc; the perception's sight sense covers
	// them and the unit's life sense and peripheral range (AEIUnit::CanBeSeenFrom
	// tells them apart).
	void ApplySenses(float SightRadius, float VisionArcDegrees);
	// Half the vision arc (degrees).
	float VisionHalfArc() const { return HalfArc; }
	float SightRadius() const;
	// UpdateCombat's reach of a unit's senses (0x5d4170, ai.gd sense(2)), centimetres: max(its sight radius x the light's
	// factor, its life sense with its buffs). One rule for the notice candidates and the party's engage check (PAR-d4b9c4d).
	static float SensesCm(const AEIUnit& E);
	// can_notice_with's sight term (cm): the sight (x 1.05 while it is seen) x
	// this unit's sight factor x the other's vis_factor x its sight detectability.
	float NoticeRadius(const AEIUnit* Other, bool bWasVisible) const;
	// Smoke: party units this AI noticed and the nearest distance (cm) it first saw one at.
	int32 PartySighted = 0;
	float FirstPartySightDistance = -1.0f;
	int32 StoodToStrike = 0;
	// GameUnit.alert: the combat stance, set while fighting, suspicious or
	// afraid (the Aggression, Suspection and Fear motivations) and cleared by
	// the calm ones; it clears a backstab and keeps a unit out of its relaxed
	// standing clips.
	bool IsAlert() const;
	int32 Backstabs = 0;
	float BackstabDamage = 0.0f;
	// Paths through the water the movement class can cross (EINav::FilterFor).
	void SetMoveClass(int32 MoveClass);
	bool RefreshPostureRoute(const AEIUnit* U);

	// The player's orders.
	// bLine: the stick's move (unit.gd order.line, AUD-1627236): the grid walks the straight line to Goal when it is
	// clear (ei::nav::Mover::line), else the ordinary search.
	void OrderMove(const FVector& Goal, bool bRun, TSharedPtr<const FEIGroupMove> Group = {}, bool bLine = false);
	// The Ctrl / aimed-key ground click (Session "move" with "swarm", ai.gd
	// swarm_tick): a move to Goal that takes on, on the way, an enemy noticed
	// within ai.reg SwarmRadius of Point (or one in its Aggression, or one a
	// party unit within PlayerCallForHelp fights), striking at Aim.
	void OrderSwarm(const FVector& Goal, const FVector& Point, bool bRun, int32 Aim = -1);
	bool IsSwarming() const { return bSwarm && State == EState::Ordered; }
	// The F order (Session "follow", unit.gd _follow_order / _follow_tick, the
	// Player motivation's state 6): keep following Leader until another
	// order; engage on the way unless the leader is on a plain move.
	// VillageCircle: Session "follow"'s village_limit; the follower stops at it with "no path".
	void OrderFollow(AEIUnit* Leader, const ei::controls::Circle& VillageCircle = ei::controls::Circle());
	int32 VillageFollowStops = 0;  // smoke
	// Session "move"'s village_limit on the move just ordered (unit.gd _outside_village_move): a step out of the
	// circle fails the order with "no path". Corridor: the stick's walk_exit, whose steps may take an open exit's way.
	void LimitOrderToCircle(const ei::controls::Circle& Circle, TFunction<bool(const FVector&)> Corridor = {});
	int32 VillageMoveStops = 0;  // smoke
	int32 DirectAimNow() const { return DirectStrikeAim; }
	bool FollowsPartyLeader() const { return PartyLeader.IsValid(); }
	AEIUnit* PartyLeaderUnit() const { return PartyLeader.Get(); }
	AEIUnit* CommandedTargetUnit() const { return CommandedTarget.Get(); }
	bool FollowsOwnPartyLeader(const AEIUnit* Leader) const;
	// ACC-2457ef6: game.exe's party danger (PartyInDanger 0x5d4830: the player's PartyState value 2, written by
	// 0x66e3f0): a living unit of the party fights, or a living unit hostile to one has it as its target within
	// that unit's sight or hearing reach. One rule for every seat's party: the units of the member's commander
	// (EICoopCommand::Commander: the host's, or a co-op guest's heroes and followers).
	static bool PartyInDanger(const AEIUnit* Member);
	static bool InDangerAmong(UWorld* World, TFunctionRef<bool(const AEIUnit*)> InParty);
	// The Player motivation's own engaging: every unit but a Defensive party unit.
	bool EngagesByItself() const;
	// Whether the Player motivation decides this unit's idle think (GH-247). The original's AI tick runs only the
	// motivation of the highest priority: Player is 10 (0x552090), Sentry / Patrol / Follow 50 (0x5d0a80), so a
	// script's UMPlayer then UMSentry (zone1's running villagers, VTriger#0#134) walks the post and never takes the
	// Player's engage check. A player unit, or the Player motivation with no calm model (0, 4), decides as a player.
	bool PlayerRules() const;
	int32 CalmStarts = 0;
	// The leader is walking a plain (not swarm) move order.
	bool OnPlainMove() const { return State == EState::Ordered && !bSwarm && !bFollowMove; }
	// The plain move under way is the stick's line order to Goal (OrderMove's bLine). Asked while the grid plans the
	// order's walk, when a walk it replaces may have just ended the state (Idle until the request returns), so the
	// order is told by its flag and goal, not by OnPlainMove.
	bool WalksStickLine(const FVector& Goal) const
	{
		return bOrderLine && !bSwarm && !bFollowMove && ActiveAttackOrder == 0
			&& (State == EState::Ordered || State == EState::Idle) && FVector::DistSquared2D(Goal, OrderGoal) < 1.0;
	}
	// PadField._side: the side the stick's goal last turned to round an obstacle (+1 / -1), tried first next time so
	// the goal does not flip from one side to the other each re-issue (AUD-1627236). The unit's, so every seat's
	// stick (IssuePadWalk, run by the host for a guest's PadWalk too) keeps its own.
	float PadTurnSide = 1.0f;
	// The stick's walk under way (IssuePadWalk, every seat's): its heading, goal and order. PadWalkTick re-aims it
	// early near its goal (PadField._direct_move's `near`: within 1.6 m), on the host, for the host's stick and for a
	// guest's, so the walk does not stop at a short goal and wait for the stick's next 200 ms issue (AUD-1627236).
	FVector PadWalkDirection = FVector::ZeroVector, PadWalkGoal = FVector::ZeroVector;
	uint32 PadWalkSerial = 0;
	double PadWalkAimedAt = -1.0;
	bool StickWalking() const { return PadWalkSerial != 0 && PadWalkSerial == MoveOrderGeneration && OnPlainMove(); }
	void PadWalkTick(AEIUnit* U);
	uint32 MoveOrderSerial() const { return MoveOrderGeneration; }
	// unit.gd order_failed: the last order ended unsuccessfully (no path, no way to attack), until the next order.
	bool OrderFailed() const { return bOrderFailed; }
	// Script Idle / SetCP: the order or fight under way stops; the unit stands.
	void ScriptStop();
	// A successful taming (0x551ae0) clears the active command and its target; the impact dispatch reads that command,
	// so a swing under way lands on nobody (Port audit AUD-2fc85fc: the detached blow struck the tamer).
	void DropPendingBlow();
	int32 BlowsDropped = 0;
	// The Lua command only resets memory if there is no alarm record.
	// Existing callers also use this to cancel a party unit's orders.
	bool ScriptResetTarget(bool bKeepOrdersWithoutLogic = false);
	void OnGridDisplaced();
	// The script's calm motivation (vm.gd _mode): 0 none, 1 guard (radius cm,
	// stay < 0: ai.reg), 3 sentry at the point, 6 follow the leader (2 m). The
	// new motivation starts in state 0; a fight or flight under way goes on.
	void ScriptCalm(int32 Model, const FVector& Point, float Radius = -1.0f, float InStay = -1.0f, AEIUnit* Leader = nullptr);
	// The calm motivation as ScriptCalm and Configure take it (the script's Follow order puts it back).
	int32 CalmModel() const { return LogicModel; }
	void CalmParams(float& OutRadius, FVector& OutHome, float& OutStay, TArray<FEIPatrolPoint>& OutRoute) const { OutRadius = GuardRadius; OutHome = Home; OutStay = ScriptStay; OutRoute = Route; }
	// Walk / Run (builtins 0x40 / 0x41): the gait of every later calm move.
	bool bScriptRun = false;
	// Smoke: the script set the calm motivation, at this point.
	bool bScriptCalm = false;
	FVector ScriptPoint = FVector::ZeroVector;
	// UMClear / UMStandard / UMAggression...: the non-calm motivations.
	ei::play::Motivations& Motivations() { return Mots; }
	ei::play::Motivations& ScriptMotivations() { bScriptMotivations = true; return Mots; }
	AEIUnit* CalmLeader() const { return FollowTarget.Get(); }
	bool IsOrdered() const { return State == EState::Ordered; }
	FAIRequestID OrdinaryMoveRequest() const;
	bool IsStepping() const;
	const FVector& ScriptMoveGoal() const { return OrderGoal; }  // the move order's goal (story_orders)
	bool IsCasting() const { return State == EState::Casting; }
	// Aim 0-5: the aimed part (keyboard.ini cs_* held at the click), -1 the hit table.
	// Smoke: attacks refused for a flier out of reach, moves without a path.
	int32 TooHighRefusals = 0, NoPathRefusals = 0, GroupMoveRetries = 0, MoveReplans = 0;
	int32 UseApproachPoints = 0, MoveGoalsMoved = 0;
	int32 NoPathStartOff = 0;  // "no path" with the unit itself off its navmesh  // use walks sent to the navigable point nearest the object
	// bRun: the double-click; a party unit otherwise approaches at its gait.
	void OrderAttack(AEIUnit* Target, int32 Aim = -1, bool bRun = false);
	bool IsAttackOrdered() const { return ActiveAttackOrder != 0; }
	// Direct melee commits a direction, never an approach or a locked victim.
	bool DirectMelee(const FVector& Direction, int32 Aim = -1);
    bool DirectAttack(const FVector& Direction, int32 Aim = -1);
    bool SubmitDirectAttack(const FVector& Direction, int32 Aim, bool bAck);
    void CancelDirectInput() { DirectInputs.cancel(); QueuedAttackView.Reset(); bDirectInputAck=false; }
    bool DirectInputPending() const { return DirectInputs.pending; }
    void TickDirectInput();
    ei::direct::TapBuffer DirectInputs;
    TOptional<FRay> QueuedAttackView;  // eye offset from the muzzle and direction at the last queued tap
    bool bDirectInputAck=false;
    int32 DirectAttackRequests=0, DirectBufferPosts=0, DirectBufferFired=0;
    void DirectStrikeTick(float DeltaSeconds);
    bool DirectStrikeDue() const { return bDirectStrikeDue; }
    bool DirectInputBusy() const;
    bool DirectCastPending() const { return State == EState::Casting && bCastInPlace; }
    bool DirectCastProtected() const { return DirectCastPending() && !bCastNotified; }
    void UpdateDirectAim(const FVector& ViewOffset, const FVector& ViewDirection);
    bool DirectCombatTurning() const { return DirectStrikeDue() || DirectInputPending() || DirectCastPending(); }
    void FaceDirectHeading(float Heading);
    const FVector& DirectAimDirection() const { return DirectViewDirection; }
    void DirectMissileContact(AEIUnit* Victim, const ei::direct::Shot& Carried, const FGuid& LaunchWeapon);
	void SetDirectControlled(bool bOn);
	bool bDirectControlled = false;
	// The lever this unit is walking to use, when it stands at At.
	int64 UseObjectKey(const FVector& At) const;
	int32 DirectSwings = 0, DirectContacts = 0;
	int32 StrikeAim = -1;
	int32 AimedBlows = 0, AimedPartHits = 0, AimDropped = 0;
	// The last blow's hit roll adjustment (ei::play::hitAdjustment: distance term, actions term).
	FVector2D LastHitAdjust = FVector2D::ZeroVector;
	// Blows and shots aimed at a part that was already gone (no damage).
	int32 AimGoneBlows = 0;
	int32 PlannedPartGoneBlows = 0;  // PAR-0d7af67: an unaimed blow whose planned part was severed before it landed
	// Smoke: revenge targets dropped once out of notice (a suspicion of their spot).
	int32 LostTargetsDropped = 0;
	// Party attack/cast orders ended with NO_TARGET, once per lost order.
	int32 PartyTargetsLost = 0;
	bool PartyKnows(const AEIUnit* Other) const;
	// unit.gd party_knows with the seat that commands each unit (EICoopCommand::Commander on every seat): of the
	// issuer's side or commander, or noticed by a unit of that commander (AUD-fe1c096).
	bool PartyKnows(const AEIUnit* Other, TFunctionRef<int64(const AEIUnit*)> CommanderOf) const;
	// The loot order: walk to just inside the corpse reach (ei::play::lootReach),
	// face it, play the loot clip and take the loot at its hit frame.
	void OrderLoot(AEIUnit* Corpse, bool bRun);
	float LootApproachRadius(const AEIUnit* Corpse) const;
	int32 LootOrders = 0, LootsTaken = 0;
	int32 LootsRefusedTaken = 0;  // loot uses refused: another actor was already using the corpse (AUD-c89332d)
	// The steal order on a living unit: follow it to just inside the steal reach
	// (ei::play::stealReach), face it, the steal clip (AC_SPECIAL modifier 20),
	// AEIPlayGameState::TakeTheft at its hit frame.
	void OrderSteal(AEIUnit* Victim, bool bRun);
	// Remake option "revive" (Revive.order / begin, EIRevive.cpp): walk to just
	// inside the body's reach (a double-click stands a low helper first), face
	// it, cross into the kneeling pose (phase 4), hold the use clip (AC_SPECIAL
	// modifier 21) for ei::play::ReviveSeconds, then AEIUnit::Rise(ReviveHp)
	// and cross back. Another
	// order, the body moved more than ReviveMoved or the option off ends it.
	// True if the AI accepted this order, including a second click on the same body.
	bool OrderRevive(AEIUnit* Body, bool bRun);
	// Revive.progress: 0..1 in ReviveSteps steps, -1 when not at the work.
	float ReviveProgress() const;
	int32 ReviveOrders = 0, RevivesDone = 0, RevivesStopped = 0;
	int32 RevivePhase() const { return bReviving ? LootPhase : -1; }
	float LastReviveWork = -1.0f;  // seconds the last finished revive held the clip
	float ReviveReach(const AEIUnit* Body) const { return LootReachTo(Body); }
	// A lever (vm.gd _check_interactions, _use_lever): walk to just inside the
	// use reach (own radius + the lever's - 0.1 m), face it, the use clip
	// (AC_SPECIAL modifier 21); at its hit frame the lever's Use lock is tried
	// against the unit's Use value and the party's quest items: it switches to
	// its next state and is used up, or the use fails.
	void OrderUseLever(class AEILever* Lever, bool bRun);
	// The cast order (unit.gd _do_cast): walk until the target (or the point)
	// is within the spell's range, turn to it (not for a self-cast), pay the
	// stamina (ei::spells::castCost; when short, "can't cast" once and wait),
	// play the cast clip held as ei::spells::castPlan says and hand the effect
	// to UEISpellSubsystem after the planned ticks; the unit is then free. A
	// lost target ends it.
	// Item: a belt item the cast uses up instead of stamina.
	const FVector& OrderedCastPoint() const { return CastPoint; }
	void OrderCast(const FString& Spell, AEIUnit* Target, const FVector& Point, const FString& Item = FString(), bool bInPlace = false, bool bRequireKnownSpell = false, int32 ItemSlot = INDEX_NONE);
	// Cast orders a magic effect refused (feeblemind).
	int32 CastRefusals = 0;
	int32 CastRefusalAck = -1;  // the last refusal's ack code (PAR-b7b2d32)
	int32 CastOrders = 0, CastTicks = 0, ScriptStops = 0, AiTicks = 0, CastsStarted = 0, CastWaits = 0, CastNoPath = 0, CastsLost = 0;
	// AI.choose (ei::aiopts) for every AI unit in Aggression: in a fight each
	// logic tick over the noticed enemies (list A: the weapon, damage spells,
	// debuffs) and its friends (list B: protections, buffs, heals);
	// calm (calm_tick) and fleeing (the Fear tick's idle) list B only, not the
	// other buffs, within 30 m of its post or from where it stands. A spell
	// choice is an AI cast order; after it the unit goes back to what it did.
	// Smoke: casts by origin, weapon target changes, ignored targets and the
	// last casts as "<tick>:<spell>@<target>".
	int32 AiCasts = 0, AiCalmCasts = 0, AiFearCasts = 0, AiTargetSwitches = 0, AiIgnores = 0;
	FString AiCastLog;
	bool HasAiSpells();
	// An AI unit with any option (its weapon or spells).
	bool HasAiOptions();
	// The options are built again from the unit's stats (a smoke's added spell).
	void ResetAiOptions() { bAiOptsBuilt = false; }
	int32 LastCastFire = -1, LastCastHold = -1, LastCastC = -1;
	int32 LastCastPose = -1;
	FString LastCastClip;
	float Reach(const AEIUnit* Target) const;
	// arena_match.gd and arena_combat_effects.gd send new fighters straight
	// toward their first opponent until they reach weapon range.
	bool bArenaOpening = false;
	AEIUnit* DirectMeleeTarget(const FVector& Direction, TOptional<float> WeaponRange = {}) const;
	float LastCastCost = -1.0f, LastCastManaLeft = -1.0f;
	int32 CastPhaseNow() const { return State == EState::Casting ? CastPhase : -1; }
	// CanActFrom's sight test for a cast (rebuild combat/combat_sight.cpp FindSightTarget 124-150, CanActFrom
	// 176-189; GH-303): a spell with require_trace needs the AI map's line of sight (at least 0.1) from the
	// caster's eye to the target's eye, or to its point 1 m above the ground, unless the two are within the sum
	// of their standing heights + 0.3 m. A spell without require_trace needs none.
	bool CastSightClear(const FString& Spell, const AEIUnit* T, const FVector& Point) const;
	int32 SightBlockedCasts = 0;  // NPC cast ticks in range held because the line of sight was blocked (GH-303)
	bool CastThenAttacks() const { return State == EState::Casting && bAiCast && bCastThen; }
	double GlanceLeftForCheck() const { return GlanceUntil >= 0.0 ? GlanceUntil - SimNow() : -1.0; }
	int32 LeverUses = 0, LeverUsesFailed = 0, LeverWalksGaveUp = 0;
	float LeverGaveUpCm = -1.0f, LeverReachCm = -1.0f;  // smoke: the last give-up distance and reach
	int32 StealOrders = 0, StealsDone = 0, StealsGaveUp = 0, StealsLeftReach = 0;
	int32 FollowsKeptAction = 0;  // PAR-3c9dfe4: Follow orders given while a fight, cast or use ran on
	// AI._hate: the unit turns on the thief's side (its hostility mask, which
	// spreads to its friends nearby, UEIHostilitySubsystem) and on the thief.
	void Hate(AEIUnit* Thief);
	// A blow or a miss: the attacker's side joins the mask unless it is a friend.
	void HateAttacker(AEIUnit* Attacker);
	bool HatesSide(int32 Side) const;
	// Hostile: the diplomacy's relation 2 or a side in the mask.
	virtual ETeamAttitude::Type GetTeamAttitudeTowards(const AActor& Other) const override;
	// The mask grew: a free unit takes on the nearest perceived unit it now hates.
	void OnHostilityChanged();
	int32 HostilityFights = 0;
	// Suspicion (ei::play::Suspicion; ai.gd suspect, _investigate): a suspected
	// point whose level falls every 55 ms tick. Above 150, with no fight, the
	// unit runs there, looks round 1-4 times and then searches spots within
	// 5 m (each walk is sent back to the point) until the level drops below -50.
	void SetMotivations(int32 InLogicModel, int32 Aggression, bool bHero);
	// The unit's logic descriptors (one per alarm) and the one in use.
	TArray<FEIUnitLogic> Logics;
	int32 LogicIdx = 0;
	// invoke_alarm's switch: the descriptor's model, radii, route and
	// motivations; AI state 0 and no target. Model 5 guards the alarm's point.
	void SwitchLogic(int32 Index, const FVector& AlarmPoint);
	int32 LogicSwitches = 0;
	// _alert / _motivation_alert: by the current descriptor's alarm condition.
	void AlertBy(int32 Reason);  // 0 a noticed hostile, 1 a hit, 2 a new motivation
	bool WatchesCorpses() const { return Mots.corpse; }
	// The motivations fight (Aggression / Revenge); logic models 0 and 4 and
	// aggression modes 2 and 3 do not, not even back (on_attacked).
	bool CanFight() const;
	int32 FearFlag() const { return Mots.fear; }
	// Fear (ei::play::fearPriority / fearStep): a Fleeing state that walks 5 m
	// away from the nearest noticed hostile (or a lasting spell's danger cell,
	// or a suspected point) while within the flee radius, looking round
	// between walks; ranged kiters back off.
	bool IsKiter() const;
	bool IsFleeing() const { return State == EState::Fleeing; }
	// unit.gd talk_ready: the NPC's command is Stop or Rest (_talk_command 0 / 11) with nothing posted: no order, cast,
	// flight, fight or loot under way and no blow on its way (Port audit AUD-0353595).
	bool HoldsTalkCommand() const
	{
		return State != EState::Ordered && State != EState::Casting && State != EState::Fleeing && State != EState::Fighting
			&& State != EState::Looting && !bBlowCommitted;
	}
	int32 FearsEntered = 0, FearsEnded = 0, FearWalks = 0, FearKites = 0, FearGlances = 0;
	// Fear's area-spell danger (350): thinks it was the priority, and walks away from one.
	int32 FearDangers = 0, FearDangerWalks = 0;
	bool HasSuspicionMotive() const { return Mots.suspicion; }
	void Suspect(const FVector& At, float Level, float Delta);
	float SuspicionLevel() const;
	// The kept suspected point (EI), false without one.
	bool SuspicionPoint(ei::Vec2& Out) const { Out = Susp.pos; return Susp.has; }
	// A call for help naming a known enemy: it is noticed (and fought when free).
	void NoticeThreat(AEIUnit* Threat);
	bool IsHostile(const AEIUnit* Other) const;
	bool HasNoticedHostile() const;
	// The nearest living noticed unit it hates (CL-153: Aggression's pick when a script set another target).
	const AEIUnit* NearestNoticedHostile() const;
	// ai.gd enemies(u) is not empty: a noticed living hostile that is not hidden or on the AI's ignore list (the
	// choices NextEnemy takes from). The sight alarm (conditions 0 and 2) asks this (Port audit AUD-cc06b6e).
	bool HasEnemyChoice() const { return NextEnemy() != nullptr; }
	// CorpseWatcher: dead friends this unit has seen (each suspected once).
	TArray<TWeakObjectPtr<AEIUnit>> SeenCorpses;
	// _notice_corpse: a seen body is queued (and suspected at once, 800 / -3);
	// _investigate_corpses takes the queue's first body while no suspicion is
	// above 800 and no body's investigation is under way, so a unit that saw
	// several bodies investigates each in turn.
	void QueueCorpse(AEIUnit* Corpse);
	// ai.gd corpse discovery and _investigate: a body still in the world, dead, not hidden by a script and (with a
	// watcher) its friend. A robbed body counts; a collected one is gone from the world (AUD-574251d).
	static bool InvestigableCorpse(const AEIUnit* Watcher, const AEIUnit* Corpse);
	void InvestigateCorpses();
	TArray<TWeakObjectPtr<AEIUnit>> PendingCorpses;
	int32 CorpsesQueued = 0, CorpsesTaken = 0;
	int32 Suspected = 0, SuspicionsEntered = 0, SuspicionsEnded = 0, SuspicionMoves = 0, SuspicionGlances = 0;
	int32 SuspicionSearches = 0, CorpsesSeen = 0, ThreatsNoticed = 0;
	// Saves (restore_watcher): the suspected point; an active one walks on at
	// once (its investigation order), to the picked spot while it was busy.
	void SaveSuspicion(struct FEISavedSuspicion& Out) const;
	void RestoreSuspicion(const struct FEISavedSuspicion& In);
	void SaveSupportPost(struct FEISavedUnit& Out) const;
	bool SuspLooking() const { return SuspHold >= 0.0f; }
	FString MotivationsText() const { return FString::Printf(TEXT("fight %d revenge %d susp %d fear %d model %d"), Mots.fight ? 1 : 0, Mots.revenge ? 1 : 0, Mots.suspicion ? 1 : 0, Mots.fear, LogicModel); }
	// CampaignState.body_state's phase and ai_state: what a save keeps of the moment.
	void SaveActionState(struct FEISavedUnit& Out) const;
	void RestoreCalm(const struct FEISavedUnit& In);
	void ResumeSavedAction(const struct FEISavedUnit& In, AEIUnit* AttackTarget, AEIUnit* BlowVictim, class AEILever* Lever = nullptr,
		AEIUnit* CastBarTarget = nullptr);
	// Its parts against another unit, also run alone once a guest's hero stands here again (CL-1114).
	void ResumeSavedAttack(const struct FEISavedUnit& In, AEIUnit* AttackTarget);
	void ResumeSavedBlow(const struct FEISavedUnit& In, AEIUnit* BlowVictim, AEIUnit* CastBarTarget);
	void ResumeSavedFearWalk(const struct FEISavedUnit& In);
	void RestoreSupportPost(const struct FEISavedUnit& In);
	// The patrol's route cursor: a walk to point k saves k - 1, so the restored patrol walks to k again.
	void SavePatrol(struct FEISavedUnit& Out) const;
	void RestorePatrol(const struct FEISavedUnit& In);
	bool bSuspicionRestored = false;
	// The logic tick of that restore: a walk failing within RestoreSettleTicks
	// of it is the load's navigation settling, not a failed investigation walk.
	int32 SuspRestoredTick = 0;
	static constexpr int32 RestoreSettleTicks = 40;
	int32 RestoredCorpseRefs = 0;  // queued and seen bodies found again on a load
	float SuspicionNearest = -1.0f;  // cm: the closest the unit came to a suspected point
	FString SuspicionTrace;  // smoke: "tick:event" of the suspicion walk
	// Perceived now, or in sight: the vision arc, the sight radius x the
	// target's vis factor and a clear line (friends are not perceived).
	bool Sees(const AEIUnit* Other) const;
	// A fresh sight / peripheral / life-sense check for scripted pursuit.
	bool SensesNow(const AEIUnit* Other) const;
	// GameSound._hostile_act: the unit is attacking (its attack order,
	// including the approach to the target): the music's combat flag.
	bool HostileAct() const { return (State == EState::Fighting && Target.IsValid()) || (State == EState::Casting && bHostileCast); }
	// GameSound._act_target: the unit its attack or cast is aimed at (else null;
	// the remake's smile_faces fights).
	AEIUnit* ActTarget() const { return State == EState::Fighting ? Target.Get() : State == EState::Casting ? CastTarget.Get() : nullptr; }
	// The exact state checks (EIGameplayCheck.cpp): what they compare with the remake's order and cooldown.
	float StrikeCooldown() const { return Cooldown; }
	void RestartClocks() { Cooldown = StrikeDelayLeft = 0.0f; SuspClock = 0.0f; PartyCallIn = 0.0f; RetryIn = 0.0f; bAiCast = false; AiChooseTick = -1; }  // their t = 0
	const TCHAR* OrderKind() const
	{
		switch (State)
		{
		case EState::Fighting: return TEXT("attack");
		case EState::Casting: return TEXT("cast");
		case EState::Looting: return TEXT("use");
		case EState::Ordered: return bFollowMove ? TEXT("follow") : TEXT("move");
		case EState::Walking: return TEXT("move");
		default: return TEXT("");
		}
	}
	// EnemyBars relationship: issued order, actual committed hit, or the paid
	// cast's animation lifetime. Alert/stale target pointers alone do not count.
	AEIUnit* UICombatTarget() const;
	bool UICombatAction() const;
	void UICombatFields(class FJsonObject& Json) const;
	bool RecoveringFromAttack() const { return Cooldown > 0.0f || DirectImpactIn >= 0.0f || (State == EState::Fighting && ImpactIn >= 0.0f); }
	bool WaitingForCastStamina() const { return State == EState::Casting && CastPhase == 1 && bCastNotified; }
	// GameUnit.is_idle: no order or action (the Bored counter runs).
	bool IsIdle() const { return State == EState::Idle; }
	// seen_murder: the killer is noticed; a free unit takes it on if hostile.
	void NoticeKiller(AEIUnit* Killer);
	int32 KillersNoticed = 0;

	void OnAttacked(AEIUnit* Attacker);
	void OnDied();
	// AEIUnit::Rise: idle, the sight sense and the sight target back.
	void OnRisen();

	AEIUnit* CurrentTarget() const;

	UPROPERTY(VisibleAnywhere, Category = "EI")
	TObjectPtr<UAISenseConfig_Sight> Sight;
	// The unit's own sight (cm) and half vision arc (degrees), ApplySenses'.
	float SightCm = 1500.0f, HalfArc = 90.0f;

	FString StateName() const;

	// Combat counters for the smoke test.
	int32 Strikes = 0, Hits = 0, Shots = 0;
	// The last struck body part (0 head ... 5 right leg), and the damage worn
	// armour has stopped in the hits this controller landed.
	int32 LastHitPart = -1;
	int32 ImpactsFromFrame = 0;  // strikes timed by the ADB hit frame
	float WornAbsorbed = 0.0f;
	int32 LastMoveResult = -1;  // EPathFollowingRequestResult of the last approach
	int32 PatrolArrivals = 0;   // patrol points reached
	int32 RestGlances = 0;      // glances held resting (the Rest order 0xb)
	int32 DifficultyRolls = 0;  // hit rolls whose ratings the difficulty scaled
	int32 FollowWalks = 0;      // follow moves set off (model 6)
	int32 PartyCallJoins = 0;   // fights joined on a party unit's call (PlayerCallForHelp)
	int32 SwarmEngages = 0;     // swarm moves that took on an enemy on the way
	int32 SwarmWaits = 0;       // swarm walks held for a far follower (WAIT_FOLLOW)
	int32 PartyFollowWalks = 0, PartyFollowEngages = 0;  // the F order's moves and fights
	int32 PartyEngageStops = 0;  // walks and follows another party unit's engage cancelled (ACC-9bf084d)
	// ACC-9bf084d: game.exe's UpdateCombat (0x5d4170, the loop at 0x5d4437): when a party unit engages by itself
	// while its party is out of danger, every other unit of its follow group (0x5d4600: its leaders up the chain and
	// whoever follows one of the group) drops its walk or follow (not an attack, a use or a cast) and keeps its
	// leader; a unit on a walk order of its own that nobody follows walks on. With the party then in danger it does not follow again until the danger
	// is over (ACC-2457ef6). One rule for every seat's party (EICoopCommand::Commander).
	void StopPartyOnEngage(const AEIUnit* Engaged);
	// AUD-dd3f833: follow decisions taken, and those in the walking branch (the leader on a move order).
	int32 FollowDecisions = 0, FollowWalkingDecisions = 0;
	int32 StrikeRescales = 0;  // pending strikes rescheduled by a rate change (ACC-71015af)
	static int32 SightSourceRegistrations;
	// Smoke: blows the optional armour formula raised (armour alone would
	// have stopped more) and the damage it added.
	static int32 ArmorFloorBlows;
	static float ArmorFloorAdded;
	// The first floored blows: "raw=<r> types=<7> armour=<7> layers=<7>;... -> <plain> <floored>".
	static TArray<FString> ArmorFloorLog;
	// The script follow's distance to its leader in metres (-1 without one).
	float FollowDistance() const;
	// The order marks' reaches (centimetres, preview_order_path): an attack's
	// on Target, a lever's use.
	float OrderReach(const AEIUnit* Foe) const { return Foe ? Reach(Foe) : -1.0f; }
	float OrderUseReach(const class AEILever* Lever) const { return Lever ? UseReachTo(Lever) : -1.0f; }
	float OrderStealReach(const AEIUnit* Victim) const { return Victim ? StealReachTo(Victim) : -1.0f; }
	// GameUnit.resting: holding a rest glance (ST_REST) until the next order.
	bool IsResting() const { return State == EState::Glancing && bRestHold; }
	float PatrolWalked = 0.0f;  // cm, start to arrival, summed
	float PatrolMissed = 0.0f;  // cm left to the points at arrival, summed
	int32 PatrolFailed = 0;     // walks that ended over 1 m short
	int32 NavNotReady = 0;      // walks retried while the navmesh was building
	TMap<FString, int32> PatrolFailReasons;  // EPathFollowingResult names
	bool HasPatrolRoute() const { return !Route.IsEmpty(); }

protected:
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void OnPossess(APawn* InPawn) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result) override;
	virtual FPathFollowingRequestResult MoveTo(const FAIMoveRequest& MoveRequest, FNavPathSharedPtr* OutPath = nullptr) override;

private:
	friend class FEIHeroOrderObserver;
	friend class AEIUnit;
	friend class UEIScriptSubsystem;
	TSharedPtr<FEIHeroOrderObserver> HeroOrderTrace;
	friend class FEIArenaAIPolicyTest;
	friend class FEIRangedSightOverTerrainTest;
	friend class FEIFlierIgnoresSpellAreaTest;
	friend class FEISuspicionHeightTest;  // CursedLands.Campaign.AI.SuspicionIsMeasuredFromTheUnitsHeight (ACC-2c6eb93)
	friend class FEIFearElevationTest;  // CursedLands.Campaign.AI.FearTakesTheHeightOfAttackerAndWatcher (AUD-34ba622)
	friend class FEIFearDangerHoldTest;  // CursedLands.Campaign.AI.DangerWaitsForAStrongInvestigation (AUD-e39456e)
	friend class FEINoticeOrderTest;
	friend class FEIAttackSightRangeTest;  // PAR-93ec8fc
	friend class FEILeverUseSpotTest;  // PAR-c087c61
	friend class FEIFollowLeaderOverheadTest;  // PAR-ea82e4a
	friend class FEIPlannedPartTest;  // PAR-0d7af67
	friend class FEIAiWeaponRefreshTest;
	friend class FEICampaignTargetLossTest;
	friend class FEICoopDirectInputTest;
	friend class FEICampaignFearWatchTest;
	friend class FEICampaignAggressionPickTest;  // CL-153
	friend class FEITameBlowTest;
	friend class FEIPrototypeDamageRollTest;  // CursedLands.Campaign.Combat.PrototypeDamageSteps (AUD-77162e8)
	friend class FEIKiteSpotTest;  // CursedLands.Campaign.AI.KiteSpotMustShoot (ACC-46dcd5b)
	friend class FEIVillageTalkReadyTest;
	friend class FEIHitSpeedTermTest;  // ACC-edd7267
	friend class FEIFollowWalkBudgetTest;
	friend class FEIReviveKneelTest;  // AUD-343a34e
	friend class FEIInterruptedUseBlowTest;  // PAR-2d32bee
	friend class FEICampaignSavedStrikeTest;
	friend class FEICampaignSavedDirectStrikeTest;
	friend class FEICampaignSavedPetStrikeTest;
	friend class FEICampaignPhysicalShotSnapshotTest;  // CL-1114: a guard's fight with a guest's hero in the save
	friend class FEICampaignRaisedStrikeTest;
	friend class FEIMeleeImpactBlockerTest;
	friend class FEICampaignSupportPostTest;
	friend class FEIScriptFollowDeadLeaderTest;  // CursedLands.Campaign.AI.ScriptFollowDeadLeader (PAR-423494f)
	friend class FEICampaignPatrolCursorTest;
	friend class FEICampaignEmptyPatrolTest;  // CursedLands.Campaign.AI.EmptyPatrolOwnPoint (ACC-9bf084d)
	friend class FEIPartyDangerPerOwnerTest;  // CursedLands.Campaign.AI.PartyDangerPerOwner (ACC-2457ef6)
	friend class FEICampaignBackstabReloadTest;
	friend class FEICampaignDirectStrikeReloadTest;
	friend class FEICampaignCastBarReloadTest;
	friend class FEICampaignLockedFollowSwarmTest;
	friend class FEICoopGuestFollowersTest;
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEIPathFollowingCompletionTest;
	friend class FEIInteractionWalkReplacementTest;
	friend class FEIFollowKeepsActionTest;  // CursedLands.Campaign.Party.FollowKeepsTheAction (PAR-3c9dfe4)
	friend class FEIStealLeftReachTest;  // CursedLands.Campaign.Interaction.StealNeedsTheVictimInReach (PAR-b1b92f5)
	friend class FEISwingFacesTargetTest;  // CL-410
	friend class FEIShortHitReactionTest;  // AUD-874d99e
	friend class FEICorpseLootReservationTest;  // AUD-c89332d
	friend class FEIUseKneelTest;  // CursedLands.Campaign.Interaction.UseKneelsFirst (AUD-59ddebe)
	friend class FEICampaignFearRetreatSaveTest;
	friend class FEIElementalStrikeAccuracyTest;
	friend class FEIGameplayCallForHelpOnSightTest;
	friend class FEIGameplayEscapedBlowMissTest;
	friend class FEIGameplayArrowFromHandTest;
	friend class FEIStrikeGaitSpeedTest;  // CursedLands.Campaign.Combat.StrikeLimitGaitSpeed (GH-294)
	friend class FEILmpFreeRunOwnFightTest;  // CursedLands.Campaign.Stamina.LmpFreeRunOwnFight (AUD-8f4d7b0)
	friend class FEIGridCasterQueueTest;  // CursedLands.Campaign.Movement.CastersQueueOnSharedTarget (AUD-9d50b8d)
#endif
	UFUNCTION()
	void OnTargetPerception(AActor* Actor, FAIStimulus Stimulus);

	AEIUnit* Unit() const;
	void StartCalm();
	// bKeepState: the glances of another motivation (Fear) than the calm one.
	// bRestFlag: the sentry / guard look round's rest flag (ei::play::restRoll).
	void StartGlances(const FVector2D& Bias, float TMaxTicks, bool bKeepState = false, bool bRestFlag = false);
	void ArrivePatrolPoint();
	bool PickGuardSpot(FVector& Out);
	void Fight(AEIUnit* Target);
	void FightTick(float DeltaSeconds);
	bool DistantAIThinks(const AEIUnit* U);
	uint32 DistantStep = 0;
public:
	uint32 DistantSkips = 0;
private:
	AEIUnit* NextEnemy() const;
	// AggressionMode::Evaluate (0x5d2390 -> Choose 0x5d0030 -> CanReach 0x5cf3c0): the nearest known foe one of
	// its options reaches within 3 d + 10; an unreachable one is ignored for 0x14 ticks (GH-250).
	AEIUnit* ReachableEnemy();
	// ai.gd _player_target: what a party unit engages by itself.
	AEIUnit* PartyTarget();
	// The target of an idle unit's engage check (the party's rules, or an NPC's).
	AEIUnit* EngageTarget();
	// A unit fights what it notices (ai.gd: standard, aggression; not revenge).
	bool EngagesOnNotice() const { return Mots.fight && !Mots.revenge; }
	void AddKnownTo(TArray<AActor*>& Out) const;
	void NoticedTick();
	// ai.gd _notice_candidates: the hostile units near enough to look at, a list
	// kept for 8 to 11 logic ticks. Sight is tested on them every tick.
	void RefreshNoticeCandidates();
	TArray<TWeakObjectPtr<AEIUnit>> NoticeCandidates;
	TArray<TWeakObjectPtr<AEIUnit>> FriendCandidates;  // ai.gd _notice_candidates' whole list: a spell's friends
public:
	// PAR-dcfa2e9: the voice state of 0x5aea80 (AI +0xb10). UEIAudioSubsystem::React raises it; StepRemarks, once per
	// tick, says the remark and mutes the nearby allies while it is active.
	ei::acks::Remarks Remarks;
	void StepRemarks();
	int32 RemarksSaid = 0;
	friend class FEINpcRemarkGroupTest;  // CursedLands.Campaign.AI.RemarkSpeaksForAllies: sets the nearby list
private:
	double NoticeCandidatesDue = -1.0;  // ai_near_t, on the double clock as Godot reads it
	bool bWaitingForTarget = false;  // _approach stands and lets a coming target reach it
	void Notice(AEIUnit* Other);
	void DetachBlow();
	// strike_roll: the outcome is decided when the swing starts.
	float MeleeReach(const AEIUnit* Target, float WeaponRange) const;
	bool RollBlow(AEIUnit* T, int32 Aim, bool bBackstab, const ei::direct::Shot* Carried = nullptr,
		const FEISavedDirectWeapon* DirectWeapon = nullptr);
	struct FBlowDamage
	{
		float Raw = 0.0f;  // zero when damage is sampled at impact
		std::array<float, 7> Types{};
		float BackstabFactor = 1.0f;
		bool bAllLocations = false;
		bool bRanged = false;
		bool bShotFlies = false;  // PAR-f6bed84: a held bow / crossbow (or a direct weapon) at the commit
		// PAR-0d7af67: an unaimed melee blow's part, drawn when the swing is planned (0x54f970 from the plan builders,
		// kept at plan+0x2c), -1 when none was drawn: the blow lands on it as on an aimed part, nothing if it is gone.
		int32 Part = -1;
	};
	// PAR-0d7af67: the committed swing's part, for a blow that lands (and is not aimed) on a body with parts.
	void DrawCommittedPart(const AEIUnit* T);
	FBlowDamage SampleBlowDamage(bool bBackstab, const FEISavedDirectWeapon* DirectWeapon = nullptr) const;
	void ResolveHitWith(AEIUnit* T, const ei::direct::Shot* Carried, bool bArrival, bool bCommittedBackstab,
		const FGuid& LaunchWeapon = FGuid(), const FBlowDamage* Committed = nullptr,
		const FEISavedDirectWeapon* DirectWeapon = nullptr);
	void LandBlow(AEIUnit* T, float Reach2, bool bBackstab, const FBlowDamage* Committed);
	float StrikeLimit2(const AEIUnit* T, float R, float ImpactSeconds) const;
	// 52f920: the target's gait speed (cm/s) by its stats, standing or moving (the strike limit's speed, GH-294).
	static float TargetGaitSpeed(const AEIUnit* T);
	bool StrikeClear(const AEIUnit* T);
	// CanActFrom's sight test for an attack beyond sqrt(10) m (rebuild combat/combat_sight.cpp:176-189): the AI
	// map's line of sight from the attacker's eye to the target must be at least 0.1 (ACC-a16fabe).
	bool AttackSightClear(const AEIUnit* T) const;
	// A kiting spot is taken only where the unit could shoot its foe from (FindFlightPoint's CanReachAndPlanFrom,
	// ACC-46dcd5b): not out of reach in height, within the unit's ranged reach of it, and a clear sight line from the
	// spot (the attack's own sight test, from there). The original plans the whole attack there; its range, height
	// and line tests are these.
	bool KiteSpotUsable(const AEIUnit* T, const FVector& End) const;
	int32 SightBlockedAttacks = 0;
	int32 FightEndForgets = 0;  // fights won whose noticed point was forgotten (ACC-288ae84)  // attack ticks held because terrain blocked the line (diagnostics, tests)
	bool StrikeLineClear(const AEIUnit* T, const FVector& At, int32 ImpactTicks) const;
	bool MeleeHeightClear(const AEIUnit* T) const;
	void Approach(AEIUnit* T, float D, float R, bool bLineBlocked);
	void FailAttack(AEIUnit* T);
	FAIRequestID PostureRouteRequest;
	void ActionLockTick(const AEIUnit* U);
	bool TargetStepping(const AEIUnit* T) const;
	FVector TargetFuture(const AEIUnit* T, int32 Ticks) const;
	void OrderProgressTick(const AEIUnit* U, float DeltaSeconds);
	// ai.gd _player_target's second list: the nearest living enemy a party
	// unit within ai.reg PlayerCallForHelp is fighting (party units only).
	AEIUnit* PartyCallTarget() const;
	float PartyCallIn = 0.0f;
	// ai.gd _in_aggression: an AI unit that fights (its Aggression motivation)
	// a friend of this unit, or has noticed an enemy of its own.
	bool InAggression(const AEIUnit* Other) const;
	AEIUnit* SwarmTarget() const;
	bool bSwarm = false;
	bool bOrderLine = false;  // OrderMove's bLine
	bool bSwarmChecked = false, bSwarmWaiting = false;
	// ai.gd _follower_far: a party unit following this one farther than
	// FollowMaxDist x K + 1.
	bool FollowersFar(float K) const;
	TWeakObjectPtr<AEIUnit> PartyLeader;
	// ACC-9bf084d: the Player motivation's commanded target (game.exe motivation+8): an attack order sets it, a walk
	// order clears it (CommandWalk 0x5d39e0, GoTo 0x5d3ae0); follow, use and cast orders keep it. UpdateCombat
	// (0x5d4170) engages it first while it lives and can be reached, without stopping the party.
	TWeakObjectPtr<AEIUnit> CommandedTarget;
	ei::controls::Circle FollowCircle;
	ei::controls::Circle OrderCircle;            // the village circle on the current move order (AUD-d088680)
	TFunction<bool(const FVector&)> OrderCorridor;
	uint32 OrderCircleGeneration = 0;
	void OrderCircleTick(AEIUnit* U);
	bool bFollowMove = false;
	// ACC-2457ef6: the Follow action (game.exe action 6) is running. The Player motivation (0x5d4c32) starts it only
	// while the party is out of danger; one already running keeps on. Another action (a fight, a walk) ends it.
	bool bFollowAction = false;
	FVector FollowGoal = FVector::ZeroVector;
	int32 FollowCounter = 0;
	float FollowIn = 0.0f;
	void PartyFollowTick();
	// Limit: _follow_walk's walk_limit, the route's budget in metres (3 x distance + 10 for a follow walk; AUD-d5e7f40).
	void FollowWalk(const FVector& To, double Limit = 1e6);
	bool bSightSource = false;
	FVector SwarmPoint = FVector::ZeroVector;
	int32 SwarmAim = -1;
	float SwarmIn = 0.0f;
public:
	int32 FollowChecks = 0, SwarmChecks = 0;  // the follow / swarm checks run (AUD-56ccc17)
private:
	bool IsFree() const;
	void SuspicionLogic();
	bool CanEvaluateFear(const AEIUnit* U) const;
	bool FearLogic();
	ei::play::FearState Fear;
	// Origins of an AI choice (what the unit goes back to after the cast).
	enum class EAiFrom : uint8 { Fight, Calm, Fear };
	bool AiChoose(EAiFrom From);
	void AiCastDone(bool bNoPath);
	void CalmCastLogic();
	ei::aiopts::Candidate AiCandidate(const AEIUnit* T, int32 Id) const;
	bool AiReach(const ei::aiopts::Option& O, const AEIUnit* T) const;
	bool AiAreaSafe(const ei::aiopts::Option& O, const AEIUnit* T) const;
	bool IsAiIgnored(const AEIUnit* T) const;
	void AiIgnore(const AEIUnit* T, int32 Ticks);
	ei::aiopts::Options AiOpts;
	bool bAiOptsBuilt = false;
	bool bAiCast = false;
	EAiFrom AiCastFrom = EAiFrom::Fight;
	int32 AiChooseTick = -1;
	int32 FightIssuedTick = -1;  // think's choice runs in its tick; rechoose's in the next
	bool bCastThen = false;  // ai.gd rechoose: the cast's "then" is the attack it replaced
	TMap<TWeakObjectPtr<const AEIUnit>, int32> AiIgnored;  // left out of the choices until that logic tick
	void MoveFearWalk(const FVector& Goal);
	FVector FleeWalkGoal = FVector::ZeroVector;
	FAIRequestID FleeWalkRequest = FAIRequestID::InvalidRequest;
	FAIRequestID RestoredFleeRequest = FAIRequestID::InvalidRequest;
	bool bRestoreFleeWalkDue = false;
	bool bFleeWalk = false;
	bool bFleeGlanceNew = false;
	bool bLookRolled = false;
	bool bCalmWalkDue = false;  // a restored calm walk: its order goes out on the first tick
	void RollLookForWalk(const FVector& Dest);
	FVector LookSpot = FVector::ZeroVector;  // _calm_go's destination, for the look round's ray
	bool bLookSpotSet = false;
	TWeakObjectPtr<AEIUnit> LastAttacker;
	int32 LastAttackedTick = -100;
	TWeakObjectPtr<AEIUnit> PendingFearAttacker;
	void SuspicionGo(const ei::Vec2& Dest);
	void SuspicionWalk(const ei::Vec2& Dest);
	int32 LogicTick() const;
	ei::play::Motivations Mots;
	bool bScriptMotivations = false;
	ei::play::Suspicion Susp;
	float SuspClock = 0.0f;
	void OrderTickAmongUnits(const AEIUnit* U);
	bool bTickOrdered = false, bTickOrderedAsParty = false;
	float SuspHold = -1.0f;  // seconds left of a look-round glance; < 0: none
	float SuspYaw = 0.0f;
	bool bSuspMoveFailed = false;
	// The point as walked to (nearest_walkable): arrival is measured to it, as
	// a point off this unit's navmesh (a large body near scenery) is never reached.
	FVector SuspPointGoal = FVector::ZeroVector;
	void ResolveHit(AEIUnit* Target, const ei::direct::Shot* Carried, bool bBackstab);
	void DirectMeleeTick(float DeltaSeconds);
	void NoteUICombatAction(float Length);
	void NoteUICommittedHit(AEIUnit* Victim, float ImpactSeconds, float ClipSeconds);
	void NoteUIPaidCast(AEIUnit* Victim, float Duration);
	void ClearUICombat();
	TWeakObjectPtr<AEIUnit> UIHitTarget, UICastTarget;
	double UIHitUntil = -1.0, UICastUntil = -1.0, UIActionUntil = -1.0;
	FString UIActionClip;
	float DirectImpactIn = -1.0f;
	FEISavedDirectWeapon CaptureDirectWeapon();
	FEISavedDirectWeapon DirectStrikeWeapon;
	FVector DirectStrikeDirection = FVector::ForwardVector;
    FVector DirectViewOffset = FVector::ZeroVector, DirectViewDirection = FVector::ForwardVector;
    FVector DirectStrikeViewOffset = FVector::ZeroVector, DirectStrikeViewDirection = FVector::ForwardVector;
    double DirectViewUntil = -1;
    bool bDirectStrikeView = false;
	int32 DirectStrikeAim = -1;
	// A missile carrying the blow decided now (AEIMissile).
	void Shoot(AEIUnit* Target, bool bHit, const ei::direct::Shot& Record);

	void StopWalkForInteraction();
	void BeginLeverUse(class AEILever* Lever, bool bRunning);
	void LootTick(float DeltaSeconds);
	// Another living actor already playing its loot use on this corpse (AUD-c89332d; the original's 54c760).
	bool CorpseUseTaken(const AEIUnit* Corpse) const;
	float LootReachTo(const AEIUnit* Corpse) const;

	enum class EState : uint8 { Idle, Walking, Glancing, Fighting, Ordered, Looting, Suspicious, Fleeing, Dead, Casting };
	FString CastSpell;
	// The belt item the cast uses up instead of stamina ("" for none).
	FString CastItem;
	int32 CastItemSlot = INDEX_NONE;  // AUD-b4c1ab1: its belt slot when it was picked
	bool bCastRequiresKnownSpell = false;
	TWeakObjectPtr<AEIUnit> CastTarget;
	// GH-303's sight-blocked cast with no way to its target: the order fails, and an AI cast ends through AiCastDone
	// (_fail_order's 15-tick ignore of that target) before the cast's target is cleared (PAR-dcb1ae8).
	void CastFoundNoWay();
	FVector CastPoint = FVector::ZeroVector;
	float CastRange = 0.0f;  // cm
	// The cast walk's path following acceptance (cm): it walks on until CastTick sees the range.
	static constexpr float CastWalkAccept = 10.0f;
	int32 CastPhase = 0;     // 0 walking into range, 1 turning and paying
	bool bCastNotified = false;
	bool bHostileCast = false;
    bool bCastInPlace = false;
	void CastTick(float DeltaSeconds);
	TWeakObjectPtr<AEIUnit> LootTarget;
	TWeakObjectPtr<class AEILever> UseTarget;  // the Looting state's lever, when set
	// PAR-c087c61: the use spot the order walks to (FindUseSpot); bUseSpot false for a lever without spots.
	bool bUseSpot = false;
	FVector UseSpot = FVector::ZeroVector;
	int32 UseSpotFails = 0;  // tests: orders given up for no reachable spot
	int32 UseSpotFallbacks = 0;  // tests: levers whose every spot the grid closes, used by the reach rule
	// FindUseSpot: the reachable spot (its path ends within ei::play::UseSpotReach of it) with the least turning.
	// False when the lever has spots and none is reachable; true with bUseSpot false when it has none.
	bool FindLeverUseSpot(const class AEILever* Lever);
	float UseReachTo(const class AEILever* Lever) const;
	int32 LootPhase = 0;
	bool bStealing = false;  // the Looting state's order is a theft
	bool bReviving = false;  // the Looting state's order is a revive (phase 3: the held clip)
	FVector ReviveAt = FVector::ZeroVector;  // where the body lay when ordered
	float ReviveHeld = 0.0f, ReviveClipLeft = 0.0f;
	// The pose a kneeling-in helper showed (ADB state), crossed back to at the end; -1: no crossing (AUD-343a34e).
	int64 ReviveCrossFrom = -1;
	// AUD-59ddebe: a lever use, theft or crawling loot crosses into kneeling first (LootPhase 5), plays its clip
	// (7 the clip after the crossing, then 2), and after the clip crosses back to this pose (6); -1: no crossing.
	int64 UseCrossFrom = -1;
	int32 UseCrossesIn = 0, UseCrossesBack = 0;
	bool UseCrossIn(AEIUnit* U, bool bLoot, const TCHAR* Action);
	void EndUse(AEIUnit* U);
	// _cross_clip: the model's crossing clip between two ADB pose states with its weapon (empty: none).
	static FString KneelCrossClip(const AEIUnit* U, uint32 From, uint32 To);
	float ReviveSeconds = 6.0f;  // this hold's length (revival.seconds, a formula's revival_seconds)
	void ReviveTick(float DeltaSeconds);
	float StealReachTo(const AEIUnit* Victim) const;
	void LeverTick(float DeltaSeconds);  // 0 walking, 1 turning, 2 the clip until its hit frame
	EState State = EState::Idle;
	// _retry_group_move: the goal of a move that found no path, retried while
	// a party unit near it still walks (ei::play::groupMoveRetry).
	FVector RetryGoal = FVector::ZeroVector;
	bool bOrderFailed = false;  // unit.gd order_failed (AUD-5db09b1): read by OrderFailed() in every build
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICampaignDeferredMoveTest;
	friend class FEITutorialFailedOrderTest;  // AUD-5db09b1
	friend class FEICampaignMechanismCastTest;
	friend class FEICampaignBeltCastNoiseTest;
	friend class FEICastSightTest;
	friend class FEIRecastInvalidationTest;
	friend class FEIRetaliationRulesTest;  // GPA-ai-7, GPA-ai-2
#endif
	enum class EDeferredMove : uint8 { None, Start, Refuse };
	EDeferredMove DeferredMove = EDeferredMove::None;
	bool bRestoringMove = false;  // a walk restored behind its saved action
	void StartOrderPath();
	double RetryUntil = -1.0, RetryAt = 0.0;
	// The move order's goal and its replans after a walk that lost its path.
	FVector OrderGoal = FVector::ZeroVector;
	uint32 MoveOrderGeneration = 0;
	TSharedPtr<const FEIGroupMove> MoveGroup;
	// Imported script waits identify the exact admitted attack, even when its
	// combat AI temporarily casts at a different target.
	uint64 AttackOrderSequence = 0, ActiveAttackOrder = 0;
	TWeakObjectPtr<AEIUnit> AiCastAttackTarget;
	int32 OrderReplans = 0;
	bool MoveOrFail(const FVector& Goal);
	void FailNoPath(const FVector& Goal);
	bool GroupMemberNear() const;
	int32 LogicModel = 0;
	float GuardRadius = 1000.0f;
	// A script calm order's own stay (seconds; < 0: ai.reg).
	float ScriptStay = -1.0f;
	// config/ai.reg (GameData.ai_value), the fallback without the file.
	float AiReg(const char* Section, const char* Key, float Fallback) const;
	// The look round's stay in seconds: ai.gd _sentry takes [Logic]
	// SentryStayTime, or GuardStayTime with the rest flag; _guard its own stay
	// or GuardStayTime.
	float LookStay(bool bRestFlag) const;
	FVector Home = FVector::ZeroVector;
	// Last two calm motivation posts; a legitimate origin is valid.
	ei::campaignai::SupportPost SupportPost;
	void SetSupportPost(const FVector& Point);
	bool AiNearPost(const ei::aiopts::Option& O, const AEIUnit* T) const;
	struct FGlanceStep
	{
		float Yaw = 0.0f;       // degrees
		float Hold = 0.0f;      // seconds
		float TurnRate = 0.0f;  // degrees per second; 0: the unit's own
		bool bRest = false;     // the Rest order 0xb once the unit faces the glance
	};
	bool bRestHold = false;
	TArray<FGlanceStep> Glances;
	TArray<FEIPatrolPoint> Route;
	TWeakObjectPtr<AEIUnit> FollowTarget;  // the script's follow motivation (model 6)
	int32 RouteIndex = 0;
	bool bPatrolWalk = false;
	FVector PatrolFrom = FVector::ZeroVector;
	// ai.gd _calm_busy: until (< 0: not set yet), and when the last glance was dropped.
	double GlanceUntil = -1.0, GlancesEndedAt = -1.0;
	TArray<FGlanceStep> CalmLookKept;
	double CalmLookUntil = -1.0;
	bool bCalmLookKept = false;
	double SuspSetAt = 0.0;  // _susp_level's t0
public:
	bool CalmLookWaits() const { return bCalmLookKept; }
private:
public:
	bool CastClipEnded() const;
private:
	bool bDirectStrikeDue = false;
	bool bDirectAlert = false;  // unit.alert from _do_direct_attack
	bool bLogicFrame = true;  // this frame holds a logic tick: decisions wait for one, as they are a tick's in unit.gd
	bool bGlanceTurns = false;  // the turn of the glance in front has had its think
	bool bHoldStepThisTick = false;  // rechoose replaced the order in _do_attack: the new order starts next tick
	bool bStunPaused = false;        // the move was paused by a stun (ACC-99c04d2) and resumes when it ends
	int32 StunnedTicks = 0;          // ticks this unit spent stunned (diagnostics and tests)
	double SimNow() const;
	float RetryIn = 0.0f;
	FVector2D GlanceBias = FVector2D::ZeroVector;
	TWeakObjectPtr<AEIUnit> Target;
	float Cooldown = 0.0f;
	// The strike delay part of Cooldown, its swing part, and the rate it was timed at (ACC-71015af).
	float StrikeDelayLeft = 0.0f;
	float StrikeClipLeft = 0.0f;
	float StrikeDelayRate = 0.0f;
	float ImpactIn = -1.0f;
	float RepathIn = 0.0f;
	TWeakObjectPtr<AEIUnit> ChaseGoal;
	// unit.gd _pending_hit: a swing's blow stays with its target and planned
	// reach, and outlives a new order (the detached copy).
	bool bBlowCommitted = false;
	TWeakObjectPtr<AEIUnit> BlowTarget;
	float BlowReach2 = -1.0f;
	bool bBlowLands = false;
	bool bBlowBackstab = false;
	int32 BlowAim = -1;
	FBlowDamage BlowDamage;
	float DetachedBlowIn = -1.0f;
	TWeakObjectPtr<AEIUnit> DetachedBlowTarget;
	float DetachedBlowReach2 = -1.0f;
	bool bDetachedLands = false;
	bool bDetachedBackstab = false;
	int32 DetachedAim = -1;
	FBlowDamage DetachedBlowDamage;
	// The roll a landing blow carries (LandBlow to ResolveHit).
	bool bRollCarried = false;
	bool bCarriedLands = false;
	int32 CarriedAim = -1;
	// The attack target whose stamp lifts for the grid's route, and its path limit.
	TWeakObjectPtr<AEIUnit> GridTarget;
	double GridLimit = 1e6;
	// The object whose footprint lifts for the next route (order.use_object).
	int64 GridObject = -1;
	// ai.gd find_spot's spot_cool and _guard's calm fails.
	int32 SpotCool = 0;
	int32 GuardSpotFails = 0;
	// The attack order's double click: it runs while the unit stands (_approach).
	bool bAttackRun = false;
	int32 ApproachTick = -1;
	// _anim_lock: the walk held while a clip plays out.
	bool bLockPaused = false;
	// _approach: the spot the unit heads for and when it expects to be there.
	FVector ChasePoint = FVector::ZeroVector;
	double ChaseArriveAt = 0.0;
	int32 ClearTick = -1;
	bool bLineClear = true;
	float LineBlockedFor = 0.0f;
	// The next melee strike's clip, picked once for the plan's impact tick and played by that strike
	// (54ca40 plans every tick; the pick draws a random clip).
	FString PlannedStrikeClip, PlannedClipWeapon;
	// The plan a strike keeps from the tick 54ca40 found it until it starts (54d960 starts the action at once, its
	// turn and delay inside it): replanned on every tick, a target walking away failed the plan again (CL-251).
	ei::play::StrikePlan KeptPlan;
	TWeakObjectPtr<AEIUnit> KeptPlanTarget;
	int32 KeptPlanStartTick = -1;
	// 54ca40 for this tick's melee strike (GitHub #252): ok, the delay, the impact point, the limit.
	bool PlanMeleeStrike(const AEIUnit* T, const FString& Clip, ei::play::StrikePlan& Plan);
	int32 HelpNextTick = 0;
	// The noticed list (ai.gd perceive): kept beyond the current sight.
	TSet<TWeakObjectPtr<AEIUnit>> Noticed;
	// Walk progress: a walk that stops getting closer ends or plans again.
	FVector ProgressGoal = FVector::ZeroVector;
	float ProgressBest = TNumericLimits<float>::Max();
	float ProgressStalled = 0.0f;
	int32 OrderLegs = 0;
	double OrderIssuedAt = 0.0;
public:
	// The current logic descriptor's flag; an alarm switches it (object_activity.gd).
	bool AlwaysActive() const { return Logics.IsValidIndex(LogicIdx) && Logics[LogicIdx].bAlwaysActive; }
	// Lua reads the last AI update. A new corpse leaves that list on the next think.
	void NoticedUnits(TArray<AEIUnit*>& Out, bool bIncludePendingDeaths = false) const;
	bool HasNoticed(const AEIUnit* Other) const;
	void ForgetNoticed() { Noticed.Reset(); NoticeCandidatesDue = -1.0; }
	// CorpsePools.prepare_restore: the saved list as it was, no call for help.
	void RestoreNoticed(AEIUnit* Known) { if (Known) { Noticed.Add(Known); } }
	bool CanReactFor(float Seconds) const;
	// A walk under way or about to start: an order's, or an attack's approach.
	bool WillWalk() const;
	// A missile's arrival: Combat.melee with the shot's record.
	void ShotArrives(AEIUnit* T, const ei::direct::Shot& Record);
	// Combat.melee after the struck armour's spells: the aimed part, natural and worn armour, wear and the damage
	// event. Self null is a missile whose shooter is gone (553f40 with no attacker): no weapon wears, no instigator,
	// no counters (Port audit AUD-4589d6e: that shot took natural armour and a torso hit).
	static void ApplyLandedHit(AEIUnitAI* Self, AEIUnit* T, float Raw, const std::array<float, 7>& Types, int32 Aim,
		bool bBackstab, float BackstabFactor, const FVector& Direction, bool bPlannedPart = false, bool bAllLocations = false);
	int32 AttackWaysFailed = 0;
	int32 BlowsEscaped = 0;
	int32 StrikesPredicted = 0;  // melee strikes begun before the target was in reach (54ca40, GitHub #252)
	int32 BlowsDetached = 0;
	int32 WalkArrivalsClosed = 0;
	int32 WalkStallReplans = 0;
	int32 WalkLegsContinued = 0;
private:
};
