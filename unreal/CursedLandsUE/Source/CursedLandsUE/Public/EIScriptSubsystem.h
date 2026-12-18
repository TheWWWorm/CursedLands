#pragma once

#include "CoreMinimal.h"
#include "EIAuthoritySubsystem.h"
#include "EIFormats.h"
#include "EIFormats_script_world_fx.h"
#include "EIFormats_script_identity.h"
#include "EIFormats_talkoffers.h"
#include "EIMapActor.h"
#include <set>
#include "EIScriptSubsystem.generated.h"

class AEIMapActor;
class AEIUnit;
class AEIUnitAI;
namespace ei::camera { class MissionPath; class Recordings; }
struct FEIScriptHost;
struct FEISavedUnit;
// Stack-only exact save-record to actor binding; not a serialized pointer.
struct FEIScriptIdentityBinding {AEIUnit* Unit=nullptr;const FEISavedUnit* Record=nullptr;bool bMapOrigin=true;};
namespace ei::script { class VM; struct Value; }
namespace ei::missionlua { class Runtime; }
DECLARE_MULTICAST_DELEGATE_TwoParams(FEIOnVariableAssigned, const std::string&, float);

// The zone's level script (the .mob SS_TEXT) on ei::script::VM, at the
// original 55 ms logic tick (vm.gd ScriptVM): the WorldScript runs once when
// the zone starts, then every trigger instance is polled and every body
// thread resumed each tick. The world builtins are answered here over the
// play slice's units (by .mob NID), the party, the .mob objects, the
// diplomacy table, the alarms (UEIHostilitySubsystem) and the world clock.
// A builtin nothing answers yet is counted (UnknownCalls) and does nothing.
UCLASS()
class CURSEDLANDSUE_API UEIScriptSubsystem : public UEIAuthoritySubsystem
{
	GENERATED_BODY()

public:
	// Whether the unit left a body behind for IsDead and WasLooted; a unit RemoveUnitFromServer
	// took leaves none, and ForgetRemovedUnit restores that on a load.
	bool HasTomb(int64 Id) const { return Tombs.Contains(Id); }
	// Where the body was when it left the zone (EI metres), for the zone save; MoveTomb puts it back there after a
	// reload records the tomb at the authored spawn (AUD-faf0809).
	bool TombAt(int64 Id, FVector2D& Out) const { const FTomb* T = Tombs.Find(Id); if (T) Out = T->Pos; return T != nullptr; }
	void MoveTomb(int64 Id, const FVector2D& At) { if (FTomb* T = Tombs.Find(Id)) T->Pos = At; }
	void ForgetRemovedUnit(AEIUnit* Unit);
	static UEIScriptSubsystem* Get(const UObject* WorldContext);
	// HideObject on a map object (a torch: GameSound._torch_tick stops its sound).
	bool IsObjectHidden(int64 Id) const
	{
		const FObject* O = Objects.Find(Id);
		return O && O->bHidden;
	}
	// AUD-ee8940c: a map object is shown while its row is there and not hidden; RemoveObject takes the row, so a
	// removed torch is silent too (IsObjectHidden answered false for it). A script with no object rows (a map
	// without one) shows every object.
	bool ShowsObject(int64 Id) const
	{
		if (Objects.IsEmpty()) return true;
		const FObject* O = Objects.Find(Id);
		return O && !O->bHidden;
	}

	// Parses the map's script and runs its WorldScript on the first tick. Units
	// carry their .mob NID (AEIUnit::ScriptId); the party gets ids above 2^32.
	bool Start(AEIMapActor* InMap, const TArray<AEIUnit*>& InUnits, const TArray<AEIUnit*>& InParty,const TArray<AEIUnit*>& RetiringUnits={});
	bool RestoreUnitIdentities(const TArray<FEIScriptIdentityBinding>& Bindings,bool bArrival=false);
	// The source-gated Godot authored recall exception; unrelated levers use
	// their ordinary permission/science rules and consumption unchanged.
	bool IsCatacombRecallSwitch(const class AEILever* Lever) const;
	// story_compat.is_lift_recall_switch: the switch by its zone, campaign and lift alone (no script needed).
	static bool IsCatacombRecallShape(const class AEILever* Lever);
	// authored_village_talk.gd original_stage: the verified topic of a
	// conversation that crosses disconnected scenery; no walking route reaches
	// the partner, so the cast is placed at its marks instead of walking.
	bool OriginalVillageStage(const AEIUnit* Hero, const AEIUnit* Partner, const FString& Topic) const;
	int32 RevengeAreas = 0, VisibilityRefreshes = 0;  // story_revenge.gd / scene_visibility.gd after a load
	int32 WormfaceReleases = 0;  // story_compat.gd wormface_riddle: the levers given back
	int32 ShelterWatchConditions() const;
	bool WormfaceRecognized() const;
	bool HasStarted() const { return bStarted; }
	bool MissionCamera(ei::Vec3& Position, ei::Quat& Rotation) const;
	bool ShowAllUnits() const { return bShowAllUnits; }
	// The machine's passes since this zone's script started (Load resets it).
	int32 PassesRun() const { return bStarted ? Ticks - StartTicks : 0; }
	// The party deploy's five main-script steps (game.exe 0x590700 at 0x5909c8..0x5909fe; CL-610).
	void RunDeploySteps();
	int32 DeployStepsRun = 0;
	// CL-162: the order slot a conversation takes. Queued RotateTo / PlayAnimation steps of the unit are dropped,
	// as the original's staging order (game.exe 608990 through 5d7ae0) replaces a script turn.
	void DropQueuedSteps(AEIUnit* Unit);
	int32 QueuedStepsDropped = 0, CastStepsHeld = 0;
	// Smoke: queued turns and clips run, the last turn's yaw and its time.
	int32 TurnsDone = 0, StepClips = 0, FollowCalmRestores = 0;
	float LastTurnSeconds = 0.0f, LastTurnFrom = 0.0f, LastTurnYaw = 0.0f;
	bool SleepWaitedForTurn = false;
	bool CatacombRecallAvailable(const AEILever* Lever) const;
	void RecallCatacombLift(const AEILever* Lever);
	bool IsRunning() const { return Machine.IsValid(); }
	// Lost in Astral's shipped paid fortune offers on this map (AUD-0e355d3), recognised at script start.
	const std::vector<ei::talkoffers::PaidOffer>& PaidOfferRules() const { return PaidOffers; }
	// Development: statements run as their own WorldScript over the same world
	// builtins and campaign variables (the zone's script must be running),
	// then ticked with it. False with the parse errors.
	// bNow: its first slice runs before returning (the console: ConsoleCommands._eval calls at once, so a command
	// file's next line sees the write, paused or not; AUD-e1b870e). Otherwise it starts on the next script tick.
	bool RunSnippet(const FString& Statements, FString* Errors = nullptr, bool bNow = false);
	// ConsoleCommands._eval: one allowed expression on the running zone's script, at once.
	// OutKind 1 a number, 2 a text, 0 anything else; bCallRoot false checks the root call's
	// arguments (a write) without making it. False: a wrong type, a zero divisor or no script.
	bool ConsoleEval(const FString& Expression, bool bCallRoot, FString& OutText, int32& OutKind);
	// tools/tests/original_checkpoint.gd expression: one recorded console operation through the VM, not
	// the player console's whitelist. bReadOnly refuses anything but pure queries (ScriptVM.PURE_CALLS
	// without Random), nested calls too. False with OutError on a parse error, a refused or unknown call.
	bool RecordedEval(const FString& Expression, bool bReadOnly, double& OutNumber, FString& OutError);
	// Read-only opt-in GSSetVar observation; independent of all quest/change handlers.
	FDelegateHandle ObserveVariableAssignments(FEIOnVariableAssigned::FDelegate Observer);
	void RemoveVariableAssignmentObserver(FDelegateHandle Handle);
	// Builtin 0xa0 AddMob(file) (vm.gd _add_mob): the .mob joins the zone once
	// (AEIPlayGameMode::AddMob); its units and objects become script objects
	// and its script is merged with shared globals, its WorldScript started.
	bool AddMob(const FString& File, EEIMobLoad LoadMode = {});
	int32 MobsAdded = 0, MobUnitsAdded = 0, MobObjectsAdded = 0;
	int32 ScriptGrants = 0;  // GiveSkill / GiveStrength / GiveDexterity / GiveIntelligence applied
	// Builtin 0xdf FixItems() (CampaignState.fix_items): every party hero's
	// weapons, armour and belt and every bag item lose their wear, broken
	// pieces in the bag included; the heroes' gear is refreshed. Returns the
	// items repaired.
	int32 FixItems();
	// CampaignState.fix_items for one live unit, one record and one bag: wear to zero (a charge stays), the
	// belt's worn copies mended. Each returns the items repaired.
	static int32 FixUnit(AEIUnit& U);
	static int32 FixRecord(FEISavedUnit& R);
	static int32 FixBag(TMap<FString, int32>& Bag);
	int32 FixItemsCalls = 0, ItemsFixed = 0;
	int32 MercChanges = 0;  // apartyn<N> hires and dismissals applied
	void AddControlled(AEIUnit* U);
	void RemoveControlled(AEIUnit* U);
	// A hired mercenary joins / leaves the roster after the heroes (it keeps its script id).
	void AddPartyMember(AEIUnit* U);
	void RemovePartyMember(AEIUnit* U);
	// RedeployParty: the party's new units, each with a new script id unless
	// it is a mercenary with its name's (world.gd new_uid).
	bool ReplaceParty(const TArray<AEIUnit*>& NewParty);
	// SetCurrentParty made another party current and its units are not in
	// play yet: GetUnitOfPlayer / GetLeader find none (vm.gd _story_records).
	bool bRosterAway = false;
	int32 NumControlled() const { return Controlled.Num(); }
	// GetUnitOfPlayer(0, k)'s units in order, by map name ("Hero" when it has none; "-" when gone).
	TArray<FString> PartyNames() const;
	// The level script's Heroes group (ids), when it declares one.
	FString HeroesGroup() const;
	FString FixItemsBagBefore;  // the last call's bag stacks, "<item> x<n>"
	TArray<FString> AddMobLog;  // "<file>: <units> units, <objects> objects, <scripts> scripts"

	// The quest journal from the campaign variables (JournalPanel.quest_entries).
	ei::play::JournalEntries Journal() const;
	// texts.res "quest <id>", parsed (cached).
	const ei::play::QuestDoc& QuestDoc(const std::string& Id);
	// A change of a q.* variable (vm.gd _on_var_changed -> GameHUD._quest_note):
	// the text window line "<got / done / failed> <title>" in the quest colours.
	void OnVarChanged(const std::string& Key);
	int32 JournalNotes = 0;
	int32 QuestBirds = 0;  // messenger birds sent (AEIQuestBird)
	// GameHUD._quest_sound: the frame's highest quest sound priority, played
	// on the next tick (ei::play::questSound); the sounds played.
	int32 QuestSoundPending = 0, QuestSounds = 0;
	// GameHUD._play_quest_sound on either seat: the pending one, once.
	void PlayQuestSound();
	FString LastQuestSound;
	// CampaignState.last_quest: the quest of the last q.<zone>.<quest> set to 1
	// (the objectives screen's village mode opens on it).
	FString LastQuest;
	TArray<FString> JournalNoteLines;

	// A unit taken out of the world (a looted body): later lookups still find
	// it dead and looted (the remake keeps such tombstones for IsDead / WasLooted).
	void OnUnitRemoved(AEIUnit* Unit);
	// The unit is carrying out a script order (vm.gd ai_busy, SleepUntilIdle).
	bool IsScriptBusy(const AEIUnit* Unit) const;
	// The ordinary AI move setter (game.exe 608990, LiA539810): the unit walks to To and is busy for SleepUntilIdle until
	// it is there. MoveToPoint and a briefing's staging and walk back all order it (CL-654: the walk back was a bare
	// move, so cz1h's SleepUntilIdle(merc2) passed while merc2 still walked and its next walk missed the door).
	void OrderStoryMove(AEIUnit* Unit, const FVector& To, bool bRun);

	// The campaign clock in hours (CampaignState.world_time): 900 logic ticks
	// an hour unless a script fixed it (FixWorldTime); it runs without a
	// level script too. UEIDaylightSubsystem lights the zone by it.
	float WorldHour = 6.0f;
	// Its running value in double precision (ei::play::advanceSceneHour, AUD-6fb6bf7); a write to WorldHour restarts it.
	double WorldHourPrecise = 6.0;
	bool bTimeFixed = false;
	// GS var "gtime" (CampaignState.campaign_time): hours since day 1's 0:00,
	// run with WorldHour unless fixed; GSSetVar("gtime") sets it. The Save
	// screen's "Day N, h:mm" and scripts' timeouts read it.
	double GameHours = 6.0;
	// A campaign variable's value (0 when unset or without a running script).
	float Var(const std::string& Key) const;
	// LmpTravel's contexts share one session.state (lmp_travel.gd FIELDS swaps only per-world fields): a zone
	// held beside the session's world reads and writes that world's campaign variables, its script's GSGetVar
	// and GSSetVar included (CL-402). Null: its own table again.
	void ShareCampaignVars(UEIScriptSubsystem* Owner);
	// A co-op guest runs no script: its screens read the host's variables (Session "state").
	void SetGuestVar(const std::string& Key, float Value) { GuestVars[Key] = Value; }
	std::map<std::string, float> GuestVars;
	// Conversations (UEIBriefingSubsystem): the campaign variables in their
	// table's order, a variable set with its notes (vm.gd _on_var_changed), an
	// event into the level script (ScriptVM.fire_event), experience split over
	// the living party (XpRules.give) and the script's units.
	std::vector<std::pair<std::string, float>> VarList() const;
	// The variables starting with Prefix in the order conversations read them: the
	// native table's filtered copy ("b." for a unit's topics, "b.<zone>" for its zone's).
	std::vector<std::pair<std::string, float>> BriefingVars(const std::string& Prefix = "b.") const;
	void SetVar(const std::string& Key, float Value);
	// GSDelVar.
	void DelVar(const std::string& Key);
	void FireEvent(const std::string& Name, float Player, const std::string& Text);
	// The level script's ticks run at once, without the world clock (MainScript()->Tick(): a briefing completed in a
	// base zone runs five, ei-rebuild world_quests.cpp QueueBriefingScript; ACC-2823a03). FlushedTicks counts them.
	void RunTicksNow(int32 Count);
	int32 FlushedTicks = 0;
	// Source: XpRules.give's "quest" / "side" / "talk" (a formula mod's context).
	void GivePartyExperience(float Amount, const char* Source = "quest", int64 Owner = 0);
	AEIUnit* Hero() const { return Party.IsEmpty() ? nullptr : Party[0].Get(); }
	AEIUnit* FindScriptUnit(int64 Id) const;
	ei::script::Value CallLuaWorld(const std::string& Name, const std::vector<ei::script::Value>& Args);
	TArray<AEIUnit*> ScriptUnits() const;
	// The campaign driver (EICampaignDriver.cpp): the units a script global holds, one or a group.
	TArray<AEIUnit*> GlobalUnits(const FString& Name) const;
	// The connected co-op guests' heroes in this world, alive and shown (vm.gd _party_records' guest part).
	TArray<AEIUnit*> GuestHeroesHere() const;
	// The roster the late-join trap watchers read (RemakeTrapJoin): the party, the controlled units and the
	// connected guests' heroes, as Heroes has them (vm.gd _party_records; CL-323: the guests were left out).
	std::vector<ei::script::Host::PrisonActor> PrisonActors() const;
	// vm.gd _party_records on the authority (ONE-heroes): every player's controlled living, shown units of this
	// world in roster order, the host's party and script-controlled units first, then each guest's hero. The one
	// list a rule meaning "the players' units" walks, instead of Party plus a guest loop at each call site.
	TArray<AEIUnit*> PlayersHeroesHere() const;
	// story_compat.gd _run_escape_guest / escape_ready (bz1h, CL-152): a guest hero runs past the camp gate,
	// each a step further; ready once every guest hero is past y 80 (idle laggards are sent again).
	void RunEscapeGuest(AEIUnit* Guest, int32 Index);
	bool EscapeGuestsReady();
	// CL-562 (owner, Q-121): in a co-op campaign a hero's fall is no story failure while a counted player hero still
	// stands (the party can revive it); a solo game or a wiped party fails as the original does. One host rule: the
	// Heroes group drops its corpses (CheckFail's Every(Heroes, IsAlive)) and gz1h's Kel watch waits on it.
	bool CoopPartyRecovers() const;
	int32 EscapeGuestRuns = 0;
	// A .mob object's place (EI metres, z above the ground); false when it has none.
	bool ObjectPlace(int64 Id, FVector& OutPlace) const;
	// Whether the running script keeps the zone's object records (a zone with no script keeps none).
	bool HasObjectRecords() const { return !Objects.IsEmpty(); }
	// Campaign variables (GSGetVar / GSSetVar) for saves.
	TMap<FString, float> Vars() const;
	mutable int32 VarTableCopies = 0;  // Vars() copies (PAR-5c6eddb: the camp reads its switches without one)
	void RestoreVars(const TMap<FString, float>& In, const TArray<FString>& Completed);
	TArray<FString> CompletedJournalQuests() const;
	// A Godot save's script-set NPC behaviour, once its units are back (vm.gd _restore "script_ai").
	void SaveNpcBehavior(const AEIUnit& Unit, FEISavedUnit& Out) const;
	void RestoreNpcBehavior(AEIUnit* Unit, const FEISavedUnit& In, bool bFreshParty);
	// A side-quest reward already smiles explicitly, before writing its journal var.
	void RecordRewardedQuest(const std::string& Id) { CompletedQuestIds.insert(Id); }
	// A unit spawned after the zone's start (an absent companion's hire, a
	// restored detached NPC): found by its id and name (world.units).
	void AddUnit(AEIUnit* U);
	// A guest arriving after script startup needs a world-local identity for script groups.
	bool RegisterGuestHero(AEIUnit* U);
	// The running script for saves (EIScriptSave.cpp, vm.gd save_state /
	// _restore): written with the zone; restored in place of the WorldScript
	// start when the save has it. ThreadsRestored / ThreadsDropped: the last
	// restore's instances back and those whose script or body was not found.
	void SaveThreads(class UEISaveGame& Save) const;
	bool RestoreThreads(const class UEISaveGame& Save, bool bDeferOrders = false);
	// game.exe's zone entry after the absence catch-up (EnterZone 0x57a060 -> ScriptResetZone 0x4beb00, a village's
	// LoadZoneScripts 0x596350): the VM's resetZone (instances and runs dropped, globals emptied, every WorldScript
	// started again; the areas stay) and the script's world effects gone (0x4bd540 FX sources, 0x4b1820 lightning).
	// Units, their orders, scenery and campaign variables are the zone's world state and stay. GH-330, CL-736.
	void RestartZoneScripts();
	int32 ZoneRestarts = 0;
	// Campaign start calls this after restoring actor identities and life state.
	bool RestoreScriptOrders(const class UEISaveGame& Save);
	// The last RestoreThreads could not replay the save's scenery changes, so the saved VM was not installed:
	// the world does not match the save (an old save without scene state or VM payload is not a failure).
	bool SceneRestoreFailed() const { return bSceneRestoreFailed; }
	bool bSceneRestoreFailed = false;
	// GitHub #314 stage 2 (owner Q-93): a base a guest visits alone holds its story still. A frozen script machine
	// neither starts nor ticks, takes no event and runs no snippet, so no story event, briefing step or quest
	// handler happens there until the whole party is back (then it is thawed and runs as before).
	void SetStoryFrozen(bool bFrozen) { bStoryFrozen = bFrozen; }
	bool StoryFrozen() const { return bStoryFrozen; }
	bool bStoryFrozen = false;
	// Zone replay.fx after every saved unit/party identity is restored.
	bool RestoreWorldFx(const class UEISaveGame& Save);
	// The journal's commands as saved, for a co-op guest's view, and the guest's side: the host's journal shown
	// on this world's map, only what changed replayed (AUD-5571885). Never on a world that runs a script.
	// bSettleMotion (a save): a moving particle source is kept at its point with the ticks its move has left
	// (ei::scriptworldfx::settleMotion, AUD-6b7d526); a guest's view keeps the commands as they were made.
	void WorldFxRecords(TArray<struct FEISavedScriptFxCommand>& Out, bool bSettleMotion = false) const;
	bool ApplyReplicaWorldFx(const TArray<struct FEISavedScriptFxCommand>& Records, class AEIMapActor* InMap);
	static bool IsScriptPointLight(const class UPointLightComponent& Light);
	int32 ReplicaFxSteps = 0;
	// Moving particle sources a save kept at their point (AUD-6b7d526).
	mutable int32 MotionsSettled = 0;
	mutable int32 ThreadsSaved = 0;
	// vm.gd story_orders: saved with the threads and commanded again on restore.
	mutable int32 OrdersSaved = 0;
	int32 OrdersRestored = 0;
	FString OrdersText() const;  // play log: "<id> s<state> busy ordered @x,y | ..."
	FString RestoredMovesText() const;  // play log: "<id> left=<m> busy<0|1>" per restored move
	int32 ThreadsRestored = 0, ThreadsDropped = 0;
	// Side-quest objectives (ei::script::VM::quests) for saves.
	TArray<struct FEISavedQuest> Quests(FString& Recording) const;
	void RestoreQuests(const TArray<struct FEISavedQuest>& In, const FString& Recording);
	// The recorded quests, their objectives met and the quests finished.
	int32 QuestsRecorded() const;
	int32 QuestObjectivesMet() const;
	int32 QuestsFinished() const;
	FString QuestTrace() const;  // "<id>:<met>/<objectives>[ done]" per quest

	virtual void TickAuthority(float DeltaTime) override;
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIScriptSubsystem, STATGROUP_Tickables); }

	// SetCP / SetCPFast on a unit: it drops its script order and AI action and stands at once at (X, Y) EI metres,
	// PlacementZ above the standable ground. The console's teleport goes the same way (AUD-1ad3b50).
	void RelocateUnit(AEIUnit* Unit, float X, float Y, float PlacementZ);

	// Smoke counters.
	int32 QuestLeversPrepared = 0, QuestLeverChecksRearmed = 0;  // smoke (AUD-94c3446)
	int32 LeverChecksHeld() const;  // the VM's held lever checks (Q-59)
	int32 Ticks = 0, Scripts = 0, ParseErrors = 0, Moves = 0, Teleports = 0, Kills = 0, Hides = 0, Removes = 0, AlarmsInvoked = 0;
	int32 DiplomacyChanges = 0, Rotations = 0, Attacks = 0, Idles = 0, VarChanges = 0, Animations = 0, AnimationsMissing = 0, MotivationChanges = 0, LightsMade = 0, LeverSwitches = 0, ScriptCastsFrom = 0, ScienceSets = 0;
	// Items, quest items and money: grants, checks and removals; quests completed and their experience.
	// UnitSee / GroupSee / PlayerSee: each watcher's noticed units, kept while the script tick runs until a builtin
	// that is not a pure query does (vm.gd _seen_memo; AUD-2f33378: every predicate rescanned every unit, about 88%
	// of the Foothills' script time). NoticeScans counts the full scans.
	bool bSightMemo = false;
	int32 NoticeScans = 0;
	TMap<const AEIUnit*, TArray<AEIUnit*>> SightMemo;
	int32 ItemsGiven = 0, MoneyGiven = 0, QuestItemsErased = 0, UnitQuestItemsGiven = 0, UnitQuestItemsRemoved = 0, ItemChecks = 0, QuestsCompleted = 0, UnknownQuestsCompleted = 0;
	// QuestComplete's Session.restock_shops: trader records flagged to restock.
	int32 ShopRestocksFlagged = 0;
	// Quests completed in the original multiplayer, which keep the traders' stock (AUD-6b99c85).
	int32 ShopRestocksKept = 0;
	// ResetTarget calls; Cast orders given / refused (no usable first spell); GetFutureX / GetFutureY on a unit.
	int32 TargetResets = 0, ScriptCasts = 0, ScriptCastsRefused = 0, FutureQueries = 0;
	// world.gd water_levels (SetWaterLevel, ei::script::WaterLevels): material
	// -> (ticks left, offset m, step m); ticked with the script, applied to
	// the map (AEIMapActor::SetWaterOffset); saved with the zone.
	TMap<int32, FVector> WaterLevels;
	void RestoreWater(const TMap<int32, FVector>& In);
	int32 WaterLevelCalls = 0;
	// CreateRunPoint / CreateRunPoint1 / CreateRunway / CreateRandomizedFXSource calls (no effect, as in the remake).
	int32 PresentationIgnored = 0;
	int32 MoviesPlayed = 0;  // PlayMovie calls
	int32 GodModeCalls = 0;
	// The active side quest merged into the zone (lower case; empty none) and
	// whether its objectives were all met (SideQuests "done").
	FString SideQuestId;
	bool bSideQuestDone = false;
	float QuestExperience = 0.0f;
	int32 LightsNow() const;
	void StepWorldFx(class AEIParticles& Particles);
	// ParticleFx.script_cmd: particle sources made / with an unknown name, sizes, moves, stops, attaches; bolts.
	int32 ParticleSourcesMade = 0, ParticleSourcesUnknown = 0, ParticleSizes = 0, ParticleMoves = 0, ParticleStops = 0, ParticleAttaches = 0;
	int32 BoltsMade = 0, BoltsRemoved = 0;
	int32 ParticleSourcesNow() const;
	int32 BoltsNow() const { return Bolts.Num(); }
	// The seat's script sound loops by id, as playing now (the original's list at +0x34): wav (AUD-78ae33b).
	TMap<int32, FString> FxSounds;
	// SendStringEvent commands ("#output", "say"...) and PlayMusic requests ("music"; played by UEIMusicSubsystem).
	TMap<FString, int32> StringEvents;
	TMap<FString, int32> Fired() const;
	int32 Threads() const;
	int32 Triggers() const;
	int32 Spawned() const;
	int32 Instances() const;
	TMap<FString, int32> UnknownCalls() const;
	// ACC-01144cb: the original's parser rejects an unknown builtin; ours does nothing, so each new name is
	// logged once as a warning and kept here.
	TSet<FString> LoggedUnknownCalls;
	void LogUnknownCalls();

private:
	friend class FEITorchRemovedTest;  // CursedLands.Campaign.Audio.RemovedTorchSilent (AUD-ee8940c)
	friend class FEIParticleMoveSaveTest;  // CursedLands.Campaign.Fx.SavedMoveProgress (AUD-6b7d526)
	friend class FEIParticleNumericCarrierTest;  // CursedLands.Campaign.Fx.NumericCarrier (AUD-8de60b6)
	friend class FEIPoisonFogStaysTest;  // CursedLands.Campaign.Fx.ScriptedPoisonFogStays (AUD-957596d)
	std::set<std::string> CompletedQuestIds;
	friend struct FEIScriptHost;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FEIScriptIdentityTestAccess;
#endif
	bool ApplyUnitIdentityPlan(const std::vector<ei::scriptidentity::Request>& Requests,const std::vector<ei::scriptidentity::Occupied>& Extra={},const TSet<uint64>& Retiring={});
	bool InitializeUnitIdentities(AEIMapActor* InMap,const TArray<AEIUnit*>& InUnits,const TArray<AEIUnit*>& InParty,const TArray<AEIUnit*>& RetiringUnits);
	int64 NextPartyScriptId=ei::scriptidentity::DynamicBase;
	bool bPartyScriptIdExhausted=false;
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FEICatacombMotionAccess;
#endif
	TSharedPtr<FEIScriptHost> Host;
	FEIOnVariableAssigned VariableAssignments;
	TSharedPtr<ei::script::VM> Machine;
	TSharedPtr<ei::missionlua::Runtime> Mission;
	TArray<FString> MissionSources;
	void EnsureMission();
	void TickMission();
	bool QueueMission(const FString& File);
	// ShareCampaignVars: the script whose variables this one uses; CampaignVars points the machine at them
	// (again on each use, so a rebuilt owner's machine is never left dangling). Machine must be valid.
	TWeakObjectPtr<UEIScriptSubsystem> CampaignOwner;
	std::map<std::string, float>& CampaignVars() const;
	TArray<TSharedPtr<ei::script::VM>> Snippets;
	// A finished snippet goes after its tick (AUD-1d80ea4: before, every console action's VM stayed and was ticked
	// for the rest of the zone); the unknown builtins it met stay counted here.
	std::map<std::string, int> RetiredUnknownCalls;
public:
	int32 SnippetsLive() const { return Snippets.Num(); }
private:
	std::map<std::string, ei::play::QuestDoc> Docs;
	TWeakObjectPtr<AEIMapActor> Map;
	TMap<int64, TWeakObjectPtr<AEIUnit>> ById;
	TArray<TWeakObjectPtr<AEIUnit>> Party;
	// AddUnitUnderControl's units: among the player's own units (vm.gd
	// _own_units), not the story roster GetUnitOfPlayer / GetLeader index.
	TArray<TWeakObjectPtr<AEIUnit>> Controlled;
	struct FTomb
	{
		FVector2D Pos = FVector2D::ZeroVector;
		bool bLooted = false;
		int32 Merc=-1; // exact role for an ordinary named-mercenary redeployment
		FGuid PetId;   // the pet whose redeployment may take its id back (AUD-ed02822)
	};
	TMap<int64, FTomb> Tombs;
	TMap<int32, TWeakObjectPtr<class UPointLightComponent>> Lights;  // CreatePointLight ids
	TMap<int32, int32> ParticleSources;  // CreateParticleSource ids -> AEIParticles effect ids
	TMultiMap<int32, int32> Bolts;            // CreateLightning ids -> AEILightning bolt ids
	// The next automatic ids (the original's two counters at +0x68 and +0x6c, both reset to -2; AUD-f973ade: one
	// counter from -1, so deleting -2 after two automatic sounds removed the second): particle sources and sounds.
	int32 FxAuto = -2;
	int32 FxSoundAuto = -2;
	ei::scriptworldfx::Journal WorldFx;
	bool bReplayingWorldFx = false;
	bool bReplicaWorldFx = false;
	const ei::scriptworldfx::Command* ResumeMotion = nullptr;
	struct FLightMove { FVector Target; int32 Left; bool bRemove; };
	TMap<int32, FLightMove> LightMoves;
	TSet<int32> RemoveOnArrival;
	void TrackWorldFx(const std::string& Name,const std::vector<ei::script::Value>& Args,int32 Id);
	void ReplayWorldFxCommand(const ei::scriptworldfx::Command& Command);
	void ClearWorldFxRuntime();
	void EnsureReplicaHost();
	// .mob objects that are not units (levers, gates, scenery with a NID).
	struct FObject
	{
		int32 ClassId = -1;
		void Init(const ei::MobObject& Record);
		FVector Pos = FVector::ZeroVector;  // EI metres; z relative to the ground
		FString Name;
		bool bHidden = false;
	};
	TMap<int64, FObject> Objects;
	// vm.gd ai_state: 1 a script move or turn, 3 a script attack (and its target).
	struct FOrder
	{
		int32 State = 0;
		TWeakObjectPtr<AEIUnit> Target;
		bool bRun = false;  // Run(unit): script moves run
		// unit.gd orders: RotateTo and PlayAnimation wait behind the order under
		// way and the clip playing, in their order (a new order drops them).
		struct FStep
		{
			bool bTurn = false;
			float Yaw = 0.0f;   // degrees
			float Left = -1.0f;  // seconds; a turn another writer holds still ends
			FString Clip;
			uint8 ImportedCommand = 0;
			int64 Target = 0;
			FVector Point = FVector::ZeroVector;
			bool bRun = false;
			FString Spell;
		};
		TArray<FStep> Steps;
		TOptional<FStep> ActiveImported;
		uint64 ImportedAttackOrder = 0;
		int32 ImportedCastOrder = 0;
		// The script's Follow is an order: the calm motivation it set aside comes
		// back when the target is gone, a hostile takes over or another order comes.
		bool bStoryFollow = false, bCalmWasScript = false;
		int32 CalmModel = 0;
		float CalmRadius = -1.0f, CalmStay = -1.0f;
		FVector CalmHome = FVector::ZeroVector;
		TArray<FEIPatrolPoint> CalmRoute;
		TWeakObjectPtr<AEIUnit> CalmTarget;
	};
	TMap<TWeakObjectPtr<AEIUnit>, FOrder> Orders;
	// Restored MoveToPoint goals, ordered on the first script tick (the world's movement is not
	// running yet while a save is restored).
	struct FRestoredMove { TWeakObjectPtr<AEIUnit> Unit; FVector Goal; bool bRun = false; };
	TArray<FRestoredMove> RestoredMoves, RestoredMoveLog;
	// vm.gd ai_busy: UMClear / Idle (mode "none"): no motivation, so the AI tick
	// resets the unit's state with one more sleep, whatever order is under way.
	TSet<TWeakObjectPtr<AEIUnit>> NoMotivation;
	void TickSteps(float DeltaTime);
	void TickStoryRepairs();
	void BeginStoryFollow(AEIUnit& Unit, AEIUnitAI& AI, AEIUnit& Leader, FOrder& Order);
	void EndStoryFollow(AEIUnit* Unit, FOrder& Order);
	bool ImportedStepActive(const AEIUnit& Unit, const FOrder& Order) const;
	bool StartImportedStep(AEIUnit& Unit, FOrder& Order, const FOrder::FStep& Step);
	bool StepsWait(const AEIUnit* Unit) const;
	bool bShowAllUnits = false;
	TSharedPtr<ei::camera::MissionPath> CameraTrack;
	TSharedPtr<ei::camera::Recordings> CameraFiles;
	float Clock = 0.0f;
	bool bCatacombRecallSource = false;
	// Lost in Astral's shipped paid fortune offers on this map (AUD-0e355d3), recognised at script start.
	std::vector<ei::talkoffers::PaidOffer> PaidOffers;
	bool bStarted = false;
	int32 StartTicks = 0;
	// The merged side quest's levers still wait for their start state (AUD-94c3446): set when its script starts
	// fresh, or from a save made without it; applied on the first logic tick, after the saved lever rows.
	bool bQuestLeversPending = false;
	void PrepareQuestLevers();
	void TickWater();
	void RefreshHeroes();
};
