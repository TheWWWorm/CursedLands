#pragma once
#include "EIArenaSurround.h"
#include "EIReplicaPlayback.h"
#include "EIArenaFxOwner.h"
#include "EIArenaGameMode.h"
#include "EIFormats_arena_camera.h"
#include "EIGameData.h"
#include "EIFormats_arena_effects.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_arena_online.h"
#include "EIFormats_arena_ui.h"

// A spirit echo's look on any seat: its budget stats, spells and name (the host's notice and a guest's spawn record
// both end here, ONE-echo).
void ArenaShowEcho(class AEIUnit* U, const ei::arena::BudgetStats& Stats, const ei::arena::TunedPrototype& Proto);
ei::arena::BudgetStats ArenaReadStats(const class AEIUnit* U);

struct FEIArenaPlacement
{
	ei::arena::Placement Core;
	int32 EnemySlot=-1;
};
struct FEIArenaActor
{
	TWeakObjectPtr<AEIUnit> Unit;
	ei::arena::EffectActor View;
	FEIArenaPlacement Placement;
	FEIUnitStats Base;
	// A fighter spawned during the fight (echo, summon): its online row key and echo flag.
	int64 OnlineKey=0;
	bool bOnlineEcho=false;
	// Its shield's emitter (ArenaShieldFx), 0 none.
	int32 ShieldFx=0;
	// arena_item_fx.gd _burst's emitters by cue: the effect and the world time its emission ends.
	TMap<FName,TPair<int32,double>> BurstFx;
};
// arena_item_fx.gd's shield (AUD-676741b): a Ward or Guardian notice shows emitter 0x2016 on the fighter for five
// seconds in place of the one before; shield_end (the last point absorbed) removes it at once, with the 0x2028 break
// burst when it broke. Before, the notice asked for magic code prot_all, which has no emitter, and shield_end had no
// handler. The shield emitter showing afterwards (0 none).
int32 ArenaShieldFx(class AEIParticles& Fx, FEIArenaActor& Actor, const ei::arena::EffectNotice& Notice);
// arena_item_fx.gd play for the other item and alliance cues (AUD-24402ce: the adapter dropped them): Fang and Spirit
// heals, Venom, Thorn, Berserker, Hunter mark and Echo bursts on the fighter (one at a time per cue while it emits),
// the Spirit echo's flash and the Storm's bolt from its source. The effect or bolt made (0 none).
int32 ArenaItemFx(class AEIParticles& Fx, FEIArenaActor& Actor, const FEIArenaActor* Source, const ei::arena::EffectNotice& Notice);
// CL-586: ArenaPveMatch._update_corpse_falls for every board's fighters, on the host and on an online guest alike
// (presentation only). The Horror's (figure unmocu) only death clip is an airborne cycle: its figure tips over about its
// body and drops to the ground in 0.8 s, then holds its pose; a figure that lives again, or changes, gets its own place
// back. Delta: game time (the arena speed included).
void ArenaCorpseFalls(struct FEIArenaState& Arena, float Delta);
void ArenaStageMeleeRetarget(struct FEIArenaBoard& Board, AEIUnit& Fighter, AEIUnit& First, AEIUnit& Second);

// ArenaPveMatch._update_corpse_falls (CL-586): a fallen Horror's figure, tipping and dropping to the ground.
struct FEIArenaCorpseFall
{
	TWeakObjectPtr<class UEIFigureComponent> Figure;
	FTransform Base;   // the figure's own transform under the unit before the fall
	FVector Pivot;     // the body's centre in the unit's frame (cm)
	float Age=0;
	bool bLanded=false;
};
struct FEIArenaBoard
{
	int32 Player=0,NextUid=100000,Wave=0;
    uint64 FxGeneration=1;bool bFxRetiring=false;
	TMap<TWeakObjectPtr<AEIUnit>,FVector> PreparationMoves;
	float MoveRetry=0;
	bool bFighting=false,bFinished=false;
	// Q-49: wanted placements the last ReconcileBoard could not make a fighter for (a missing prototype or figure).
	int32 MissingFighters=0;
	// Set only for a board in the guest's current projected fight, including its terminal frame.
	TOptional<bool> OnlineBoardDone;
	bool bOnlineEndSent=false;  // the host sent this finished board's last frame
	bool IsPresentingCombat() const
	{
		return ei::arena::ui::boardActive(bFighting, bFinished, OnlineBoardDone.IsSet(), OnlineBoardDone.Get(false));
	}
	double Time=0,LastDamageAt=0;
    double FxFinishRemaining=0; // source1.5simulation-second presentation drain
	std::array<double,2> Damage{};
	TWeakObjectPtr<AEIMapActor> Map;
	TWeakObjectPtr<AActor> NavAnchor;
	TWeakObjectPtr<class AEIGroundMarks> Marks;
	std::vector<ei::arena::Entry> RoundArmy,Opponents;
	std::vector<std::unique_ptr<FEIArenaActor>> Actors;
	ei::arena::EffectWorld World;
	std::unique_ptr<ei::arena::CombatEffects> Effects;
	ei::shops::Pcg Rng;
	// An online guest's copies of the host's effects, loops and bolts on this board, by the host's ids.
	TMap<int64,int32> OnlineFx,OnlineBolts,OnlineLights;
	TMap<int64,TWeakObjectPtr<class UAudioComponent>> OnlineLoops;
	double OnlineSeen=0;  // real time of its last frame
};
struct FEIArenaState
{
	std::unique_ptr<ei::arena::ContentView> Content;
	std::unique_ptr<ei::arena::ContentRules> Rules;
	std::unique_ptr<ei::arena::BotPlanner> Planner;
	std::unique_ptr<ei::arena::Run> Run;
	std::map<int32,std::unique_ptr<FEIArenaBoard>> Boards;
	TMap<TWeakObjectPtr<AEIUnit>,FEIArenaBoard*> Membership;
	TSharedPtr<class SEIArenaScreen> Screen;
    TUniquePtr<FEIArenaSurround> Surround;
	uint64 DataToken=0;
	const ei::Database* OriginalDatabase=nullptr;
	FString CampaignBefore;
	int32 Mode=0,Watched=0,Selected=0,PickedItem=0,IgnorePlacementUid=0,SelectedPlayer=0;
	int32 HiddenSettles=0;
	ei::arena::ui::RoundCues Cues;  // the round and defeat cues this seat played (PAR-f2edecc)  // preparation moves put on their slots on a board this seat does not show (AUD-7786569)
	void ClearPieceSelection();
	bool bLanding=true,bPaused=false,bMenu=false,bOverview=false,bRetiring=false;
	float Speed=1,ResultLeft=4,SaveWait=0,UiWait=0;
	// arena_pve_match.gd settle_remaining: the shown battle's 1.6 s to settle after its fight, on simulation time; the
	// result countdown and the won/lost dock wait for it (PAR-529d868).
	double SettleLeft=0;
	double LastReal=0;
	FString AstralRoot,Commander=TEXT("hero"),Message,SeedText;
	int32 Challenge=0,UnlockedChallenge=0;
	float CameraZoom=float(ei::arena::CameraZoomDefault),CameraYaw=-30,CameraPitch=0,FpsShown=0;
	FVector2D CameraViewport=FVector2D::ZeroVector;
	FVector2D CameraPan=FVector2D::ZeroVector,CameraLastPan=FVector2D::ZeroVector;
	ei::arena::CameraKeyMotion CameraKeys;  // CL-578: the held WASD / Q E velocities
	TMap<TWeakObjectPtr<AEIUnit>,FEIArenaCorpseFall> CorpseFalls;  // CL-586
	// ArenaField.ghost: the placing model and where a click would put it (board-local metres).
	TWeakObjectPtr<AActor> GhostActor;
	TWeakObjectPtr<class UEIFigureComponent> GhostFigure;
	FString GhostKey;
	bool bGhostShown=false,bGhostValid=false;
	FVector2D GhostAt=FVector2D::ZeroVector,GhostHover=FVector2D(-1e9,-1e9);
	uint64 GhostFrame=0;
	int32 GhostBuilt=0;
	// ArenaWinterTerrain._guide_fire: the watched board's, while preparing.
	int32 DeployGuideId=0,DeployGuideBoard=-1,DeployGuideBuilt=0;
	// ArenaPveMatch.friendly_damage by board: player -> run uid -> damage this round.
	TMap<int32,TMap<int32,double>> DamageByPlayer;
	// ArenaPveMatch._remember_damage's army by board: the roster that fought this round (RoundFightBegins, every seat),
	// shown with DamageByPlayer through the next preparation (AUD-e66d1a7).
	TMap<int32,std::vector<ei::arena::Entry>> DamageArmyByPlayer;
	ei::arena::CameraRect CameraSafe{};
	float CameraLastZoom=0,CameraLastYaw=0,CameraLastPitch=0;
	int32 CameraLastWatched=-1;
	bool bCameraFramed=false,bCameraWasOverview=false;
    bool bOverviewAOActive=false,bOverviewAOPriorOverride=false;
    float OverviewAOPriorIntensity=1;
	FString SmokeFile;
	// Q-49 failure injection for the regression (-EIArenaFailBoard=P, -EIArenaFailBoardOnce=P, -EIArenaFailFighters=P): -1 off.
	int32 FailBoard=-1,FailBoardOnce=-1,FailFighters=-1;
	int32 SpawnFailures=0,SmokeStep=0,RecruitClicks=0,FormationChanges=0,RoundStarts=0,RoundFinishes=0,VoidedBoards=0,Saves=0,Continues=0,ScopeRejects=0;
	bool bRestoreVerified=false,bOriginalDbRestored=false,bCodecVerified=false;
	// Online autochess (EIArenaOnlineMode.cpp).
	TWeakObjectPtr<class UEIArenaOnline> Online;
	// arena_online_tournament.gd / arena_online_view.gd: an online run never saves, also after
	// Leave or a lost connection cleared Online (the offline Continue file is the same per mode).
	bool bOnlineRun = false;
	TUniquePtr<ei::arena::online::Game> Room;
	TArray<int32> OnlineSeats;
	TArray<FString> OnlineNames;
	TMap<TWeakObjectPtr<AEIUnit>,FEIReplicaPlayback> OnlinePlayback;  // a guest's fighters, as a co-op replica's (CL-984)
	// AUD-0b0bdbe: weapon missiles in flight. Host: an id per missile. Guest: replicas per local board.
	TMap<TWeakObjectPtr<class AEIMissile>,int64> OnlineMissileIds;
	int64 OnlineMissileNext=1;
	TMap<int32,TMap<int64,TWeakObjectPtr<class AEIMissile>>> OnlineMissiles;
	TMap<int32,double> OnlineMissileSeen;  // local board -> real time of its last frame
	FString OnlineKey,OnlineUiKey,OnlineGlobalStage,OnlineClosedText;
	float OnlineStateLeft=0,OnlineSendLeft=0;
	bool OnlineDirty=false,OnlineReady=false,OnlineCanUndo=false;
	// Godot's ArenaTournamentBattles._prepare_queue: rival courtyards still to build, one at a time during the
	// preparation; the watched board, the human seats', a fight and the overview build theirs at once.
	TArray<int32> PendingBoards;
	// The landing screen's courtyard (board 0) while a run begins: BeginRun clears the boards and builds them again,
	// and board 0 adopts these instead of loading the same courtyard a second time (load audit LDP).
	TWeakObjectPtr<AEIMapActor> KeptCourtyard;
	TWeakObjectPtr<class AEIGroundMarks> KeptCourtyardMarks;
	TWeakObjectPtr<AActor> KeptCourtyardAnchor;
	int32 CourtyardsKept=0;
	float PendingBoardLeft=0;
	bool bBuildingQueued=false;
	int32 BoardsQueued=0;
	bool OnlineTrainPending=false;  // a guest's Train waiting for the host's answer and its sound
	TMap<int32,int32> OnlineSaleQuotes;  // the room's sale_quotes for this guest's company (ArenaOnlineView)
	int32 OnlineBoardsApplied=0;
	// Host: each board's fight presentation since its last frame. Guest: counters for checks.
	std::map<int32,std::vector<ei::arena::online::FightEvent>> OnlineEvents;
	int32 OnlineEventsSent=0,OnlineEventsShown=0,OnlineReplicasSpawned=0;
	// Spirit echoes the fights spawned (host and offline); a guest's echo copies and the severed parts it showed.
	int32 EchoesSpawned=0,OnlineEchoReplicas=0,OnlineSeveredShown=0,PopperFx=0;
	// Host: the board of each captured effect and bolt, effects that follow a non-fighter, the latest places this
	// frame and the spell loops it watches. Guest: true while it makes the host's presentation again.
	TMap<int32,int32> OnlineFxBoard,OnlineBoltBoard,OnlineLightBoard;
	TMap<int32,FVector> OnlineLightPlaced;  // the places since the last frames (EI metres)
	TMap<int32,TWeakObjectPtr<class USceneComponent>> OnlineFxFollow;
	TMap<int32,FVector> OnlineFxPlaced;
	struct FOnlineLoop {int64 Id=0;int32 Board=0;FVector Last=FVector::ZeroVector;};
	TMap<TWeakObjectPtr<class UAudioComponent>,FOnlineLoop> OnlineLoopTrack;
	int64 OnlineLoopNext=1;
	bool bOnlineReplaying=false;
	int32 OnlineCaptured=0,OnlineCaptureDropped=0,OnlineReplayFailed=0,OnlineLocalSuppressed=0;
	TMap<FString,int32> OnlineCapturedKinds,OnlineSentKinds,OnlineShownKinds;  // by event kind (reports)
};
