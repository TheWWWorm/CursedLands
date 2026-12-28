#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "EISaveGame.h"
#include <string>
#include "EIPauseClaim.h"
#include "EIPlayGameMode.generated.h"

namespace ei::training { struct QuestItemZone; }  // EIFormats_training.h

enum class EEIMobLoad : uint8;
class AEIMapActor;
class AEIUnit;
class UEICoopSessionSubsystem;
class UEISaveGame;

// A quick command can be requested by either player. Return one localized warning to that
// player, leaving normal save-screen messages with their caller and queued movie saves pending.
struct FEISaveReply
{
	FString Line;
	bool bDeferred = false;
};
class UEIScriptSubsystem;
class FJsonObject;
class FJsonValue;
namespace ei { class Mob; }

// The playable slice (?game=play): an original zone with collision, every .mob
// unit as a native AEIUnit character with its AI controller, the hero, the
// campaign camera pawn, Enhanced Input controls and the canvas HUD. The
// navmesh is built at runtime around navigation invokers (the units).
// Command line (all optional):
//   -EIRoot=<folder with res/ and maps/>   -EIMap=zone1 -EIMob=zone1
//   -EIStart=x,y     the hero's EI position (zone1: the wake-up point 54,138)
//   -EIParty=1       party size (copies of the hero for formation tests, at most 3)
//   -EINoScripts     the zone without its level script (UEIScriptSubsystem)
//   -EIHour=<h>      the campaign clock held at that hour (daylight screenshots)
//   -EISky=dome|atmosphere  the original sky dome (default) or the engine's sky atmosphere
//   -EIPlayCameraDistance=<cm>  smoke: the camera's zoom once play starts (300 = the closest, 9 degree pitch)
//   -EIPlayCameraTilt=<deg>     smoke: and its tilt (-20..20, as a vertical drag; the pitch stays 5..84)
//   -EIPlayLookUp=<deg>         smoke: the camera itself turned up on its arm (sky screenshots)
//   -EIPlayFocusFx=<n>          smoke: the camera on the n-th particle effect (torch fires)
//   -EIPlayFocusWater           smoke: the camera on the wavy water nearest the hero
//   -EIPlayBlood                smoke: the hero's body bleeds every 0.5 s (hit blood without a fight)
//   -EIPlayStill                smoke: no move order, the party stays at its start
//   -EIPlayFocusFeet            smoke: at 85 % the camera on the newest footprint (a -prints.png at 90 %)
//   -EIWeather=rain|snow  the precipitation on from the start (AEIRainSnow)
//   -EINoWind        still flora (no M_EIFigureFoliage);  -EIWindForce=<0..1> the wind's force (default 0.4)
//   -EIPlayLever[=use]  smoke: switch (or have the hero use) the lever nearest the hero
//   -EIPlayWalkTimestamps  opt-in dispatch/GSSetVar wall, world and frame diagnostics.
//   -EIPlayNoScreenshots   development: suppress this smoke runner's requests, including timers/final.
//   -EIPlayScript=<file>  development: the file's script statements run at 30 % (UEIScriptSubsystem::RunSnippet)
//   -EIPlayJournal   smoke: the journal opens at 60 % (a -journal.png follows)
//   -EIRender=raster no Lumen GI / reflections; pathtracing the stock path tracer
//   -EIPlayLog=<file.json>  smoke test: orders the party at 40 % of -EIPlaySeconds
//                   (default 20) to move 8-14 m, or with -EIPlayFight at 30 % to attack
//                   the nearest hostile unit, then writes counts and a screenshot and quits;
//                   -EIPlaySave quick saves at 75 % and quick loads at 80 %, and the
//                   reloaded level writes the log 5 s later with the restore check
// Quick save / load (F5 / F8, Session.save_game("quick") / load_game_shown):
// the snapshot is a UEISaveGame in the "quick" slot; loading reopens the level
// with ?EILoad=quick and StartPlay puts the snapshot back over the fresh zone.
UCLASS()
class CURSEDLANDSUE_API AEIPlayGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	friend class FEIUiDriver;
	AEIPlayGameMode();
	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UPROPERTY(Transient)
	TObjectPtr<AEIMapActor> Map;

	// The map's particle effects (torch fires).
	UPROPERTY(Transient)
	TObjectPtr<class AEIParticles> Particles;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AEIUnit>> Units;

	UPROPERTY(Transient)
	TArray<TObjectPtr<AEIUnit>> Party;
	// The player's first roster hero (Zak, Party[0]); null outside play mode.
	static AEIUnit* MainHero(const UObject* WorldContext);

	// Writes the quick save; the message window shows "string notify_saving"
	// or the failure. False when it could not be written.
	virtual bool AllowsCampaignPersistence() const {return true;}
	// Session._may_load: whether this game may load a campaign save now (not during LMP).
	virtual bool AllowsCampaignLoad() const {return true;}
	// Loads asked for, and refused by AllowsCampaignLoad (reports).
	int32 LoadRequestCount() const {return LoadRequests;}
	int32 LoadsRefusedCount() const {return LoadsRefused;}
	virtual bool AllowsCampaignTravel() const {return true;}
	// World.simulate_absence is running: no scripts, no presentation (the world's steps run inside the load).
	static bool AbsenceRunning(const UObject* WorldContext);
	// Who the revisit catch-up keeps absent: the travelling party, deployed after it. A resident the zone's script
	// took under control (AddUnitUnderControl, saved with the zone) stays in the world, awake and waking its
	// surroundings, as Godot restores its control before the catch-up (Port audit AUD-c9ec732).
	static bool AwayDuringAbsence(const AEIUnit& U);
	// A travel arrival's party record: the zone left's units are not here, so its Follow and its notices of them
	// (spawn indices of that map) go (Port audit AUD-2cdfc4c: they resolved against the destination's map).
	static void ArrivalPartyRecord(struct FEISavedUnit& P);
	// CL-36: a party member coming back from its record (RedeployParty, also after a SetCurrentParty swap, and a
	// co-op guest's hero returning from a temporary role). The original stores a redeployed party through 0x590a40
	// -> 0x58fd90: a dead mercenary's record is dropped, and 0x523c80 restores every body slot of the record, so
	// the member comes back whole at full health, without spell effects, keeping its mana: ArrivalPartyRecord's
	// rule. False when the record does not come back. Both seats call this one function. bCoop (a co-op or LMP game):
	// Godot's rule instead (Q-44: the original has no co-op): recorded health kept on a whole body, mana kept,
	// effects dropped, a fallen hero back alive at full health and mana.
	static bool ReturningPartyRecord(struct FEISavedUnit& P, bool bCoop);
	// A revisited zone's resident: campaign_state.gd drops a fight with the party that walked out (the attack and
	// the alert rows); party indices would name the arriving roster's members (Port audit AUD-d2a38ae).
	static void RevisitResidentRecord(struct FEISavedUnit& R);
	// A zone change or load inside the campaign: the level returns fresh with these
	// options. A co-op session's world takes its guests along.
	virtual bool CanOpenCampaignLevel() const;
	virtual bool OpenCampaignLevel(const FString& Options, TFunction<void()> Accepted = {});
	// Game.attach_world: the party, the selection and the camera for this controller.
	// StartPlay's own; a session host's controller arrives after StartPlay.
	void BindPlayerController(class AEIPlayerController* PC);
	// The clock dial's pause, the one a co-op session lets through (coop_clock).
	bool bClockKey = false;
	// A co-op session holds the new world while its guests load theirs.
	bool bSessionHold = false;
	bool QuickSave(FEISaveReply* Reply = nullptr);
	// Writes a save slot; every slot but the autosave shows the notice. Beside
	// it the Load screen's info (SaveInfo.write: gtime, allod, zone, Name) and
	// shot (Frame's, else the frame shown now).
	bool SaveToSlot(const TCHAR* Slot, const FString& Name = FString(), const struct FEIFrozenFrame* Frame = nullptr,
		FEISaveReply* Reply = nullptr);
	void SaveWarning(const FString& Line, FEISaveReply* Reply);
	bool CheckLoadSlot(const FString& Slot, FEISaveReply* Reply);
	// The Esc menu and the Load / Save screen (EISaveMenus.cpp; GameHUD
	// _open_menu / _on_esc_board): Esc with nothing else open captures the
	// frame, pauses and shows the signpost; Save / Load open the screen (the
	// board sliding in), closing it closes the menu; Exit asks "quit" first.
	// The global travel map (EITravelFlow.cpp; Session.leave_zone into an
	// edge): the adjacent game zones revealed, the routes' options (start
	// areas only when visited), the map open over the paused game; a pick
	// advances the clocks by its hours and travels (TravelTo), Stay here
	// closes it.
	void OpenTravelMap(const FString& Edge);
	void ChooseRoute(int32 Index);
	bool TravelPicked(const FString& Zone, int32 Entrance, float Hours);
	bool TravelTo(const FString& To, int32 Entrance, float Hours = 0.0f);
	void TravelMapSmoke();
	void TravelMapFields(FJsonObject& J) const;
	// The remake's trips to other islands (EIIslands.cpp, ei::islands):
	// Session.island_return_options / suslanger_revisit_options added to the
	// map's options (routes into another allod marked as buttons); a return
	// pick remembers this island's spot (_remember_island_position) and takes
	// the other's; the arrival clears the entered allod's point and stands the
	// party where it left (_restore_island_position). -EIPlayIslands drives it.
	void AddIslandOptions(const FString& Edge, TArray<struct FEITravelOption>& Options);
	bool IslandPicked(const struct FEITravelOption& O);
	// Session._travel: the island gates checked again at the pick; a return or a Suslanger revisit no longer offered
	// is refused (AUD-22680a8 for revisits).
	bool IslandStillOffered(const struct FEITravelOption& O);
	void IslandArrived();
	bool IslandSpot(int32 PartyIndex, FVector& At, FRotator& Rot) const;
	void IslandSmoke();
	void IslandFields(FJsonObject& J) const;
	UPROPERTY(Transient)
	TObjectPtr<class AEITravelMap> TravelMap;
	FString TravelMapOptions, TravelMapResult;
	int32 TravelMapStays = 0, TravelMapSmokeStep = 0;
	float TravelMapSmokeClock = 0.0f;
	float TravelMapSmokeDoll = -1.0f;  // GitHub #282: the dressing doll's clip at the first sample
	FEIPauseClaim TravelMapPause;
	// The zone objectives screen (EIObjectivesFlow.cpp, ui/zone_objectives.gd):
	// a travel map piece's (its routes' entrances; the check travels), and
	// Game.open_quests (TAB, the clock dial's scroll): the current zone's in a
	// game zone (battle\click.wav), else in a village the browse mode when a
	// quest of its allod is open. Over the frozen frame, the game paused.
	void OpenQuests();
	bool IsObjectivesOpen() const;
	void ObjectivesSmoke();
	void ObjectivesFields(FJsonObject& J) const;
	TSharedPtr<class SEIZoneObjectives> Objectives;
	TSharedPtr<struct FEIFrozenFrame> ObjectivesFrame;
	FString ObjectivesLog;
	int32 ObjectivesSmokeStep = 0;
	float ObjectivesSmokeClock = 0.0f;
	FEIPauseClaim ObjectivesPause;
	bool bObjectivesPending = false;
	// A region pick's captured frame may open the travel objectives page (AUD-e7a3ebb): still the pending pick, map open.
	bool TravelObjectivesWanted(const struct FEIFrozenFrame* Captured) const;
	void OpenEscMenu();
	// The host seat's own screens beside the shared signpost (CL-379, SeatEscBuilt): the Save / Load screen and its
	// Export / Import corner.
	void BuildEscScreens();
	void CloseEscMenu(bool bRestorePause = true);
	bool IsEscMenuOpen() const;
	bool IsLoadedFromSave() const { return LoadedSave != nullptr; }
	// The Esc menu's Options board: the Options screen (SEIOptions, EIOptionsFlow.cpp)
	// over the Esc frame; closing it closes the menu. -EIPlayOptions= drives it.
	void OpenOptions();
	void OptionsSmoke();
	void OptionsFields(FJsonObject& J) const;
	TSharedPtr<class SEIOptions> OptionsPanel;
	FString OptionsLog;
	int32 OptionsSmokeStep = 0;
	float OptionsSmokeClock = 0.0f;
	void EscAction(const FString& Action);
	// The host's quit answer: the main menu (a smoke run records it).
	void EscQuitConfirmed();
	// bFromGameOver: closing without a load goes to the main menu.
	void OpenSaveLoad(bool bSave, bool bSlide, bool bFromGameOver = false);
	bool LoadSlot(const FString& Slot, FEISaveReply* Reply = nullptr);
	// The allod of the zone in play (map.txt), lower case.
	FString CurrentAllod() const;
	// The bytes the save would write (Session.save_bytes_needed).
	int64 SaveBytesNeeded();
	void EscSmoke();
	void EscFields(FJsonObject& J) const;
	TSharedPtr<class SEIEscMenu> EscMenu;
	TSharedPtr<SWidget> EscFooter;  // EscSignpost's BuildVersion
	TSharedPtr<class SEISaveLoad> SaveLoad;
	TSharedPtr<class SEIMessageBox> MenuBox;
	TSharedPtr<struct FEIFrozenFrame> EscFrame;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> MenuSaveload;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> MenuScrollbar;
	bool bEscTickWhenPaused = false, bGameOverLoad = false, bEscLoading = false;
	FEIPauseClaim EscPause;  // AUD-97148e7: only a pause the Esc menu took is released
	int32 EscNotPorted = 0, EscSmokeStep = 0;
	float EscSmokeClock = 0.0f;
	FString EscActions, LastSaveSlot, EscResult;
	// Frames since the play started, for the zone autosave (ei::play::autosaveDue;
	// -EINoAutosave is the Autosave option off).
	int32 PlayFrames = 0, Autosaves = 0;
	bool bAutosave = true;
	// Reopens the level from the quick save; "No quick save." when there is none.
	bool QuickLoad(FEISaveReply* Reply = nullptr);
	// The newer of the quick save and the zone autosave (EISaves::Latest); with neither, QuickLoad's message.
	bool LoadLatest(FEISaveReply* Reply = nullptr);

	// Takes a unit out of the world with its controller (a looted body,
	// RemoveUnitFromServer), keeping its combat counters for the smoke log.
	AEIUnit* SpawnScriptUnit(const struct FEIUnitSpawn& Record);
	void RemoveUnit(AEIUnit* Unit);
	// Script AddMob (vm.gd _add_mob): AEIMapActor::AddMob, then its units
	// spawned (world.spawn_unit) and its torches' fires. Out: the .mob; the
	// new units in NewUnits. False when it was added before or is missing.
	bool AddMob(const FString& File, ei::Mob& Out, TArray<AEIUnit*>& NewUnits, EEIMobLoad LoadMode = {});
	// Script AddUnitUnderControl(player, unit) (vm.gd): the NPC joins the
	// player's side and commands (a party unit's AI without its logics, side
	// 0); not a roster hero: it gains no experience and does not travel.
	// An explicit owner can take over an escort. Leave the saved
	// controller intact on restore and never transfer a permanent hero.
	bool TakeUnderControl(AEIUnit* U, int64 ByPlayer = -1);
	// Script RemoveUnitFromControl(unit) (game.exe 0x4b6760 case 0x84 -> 0x5300d0(0), AUD-59d327e): the owner
	// is cleared and the unit leaves the player's live list. It stays where it stands as an NPC; its side is
	// left as it is (the original changes none). False unless a script took it under control.
	bool ReleaseFromControl(AEIUnit* U);
	int32 UnitsTakenUnderControl = 0, RestoredControlled = 0;
	// Script apartyn<N> = 1 / 0 (session.merc_changed): the zone's "merc<N>"
	// joins the party as a roster hero (after the heroes: GetUnitOfPlayer,
	// GetMercsNumber, Heroes, faces, the camp) or goes back to its village
	// side and logics. False when there is no such unit or nothing changes.
	bool HireMerc(int32 N, int64 ByPlayer = 0);  // ByPlayer: the co-op player who hired it (0 the host)
	// bLeaveNpc false: the farewell's (the unit goes). Outside its home zone (no
	// map record merc<N> here) a dismissed companion leaves the world too,
	// unless a script removed it (RemoveUnitFromParty: a detached NPC).
	bool DismissMerc(int32 N, bool bLeaveNpc = true);
	int32 MercHomeIndex(int32 N) const;
	bool bScriptMercRemoval = false;
	bool HireUnit(AEIUnit* U, int32 N, int64 ByPlayer = 0);
	bool StoryCompanion(int32 N) const;  // session.gd _story_companion: LiA's Kel outside a quest map
	// EIMercTravel.cpp: the farewell (topic n10: the unit leaves the world, or
	// with the remake option merc_travel its record waits for the next zone),
	// and a hire without the zone's unit (its basecam / bz2g map record).
	void FarewellMerc(int32 N);
	// EIEnding.cpp: the end of the campaign (LeaveToZone "endofgame"): the
	// [Crdtfin] movies, the credits over Crdt.bik, the [Crdtfout] movies.
	void BeginEnding();
	void StartCredits();
	void CloseCredits(bool bByUser);
	void EndAfterCredits();
	void EndingSmoke();
	void EndingFields(FJsonObject& J) const;
	// Campaign-flow smoke fields, out of SmokeTick (C4883 on its size).
	void StoryFields(FJsonObject& J) const;
	// -EIPlayLoadAutosave: at 60 % of the run the zone autosave is loaded.
	void AutosaveLoadSmoke();
	bool bAutosaveLoadSmokeDone = false;
	void EndOfGameTick();
	void CloseEndOfGame();
	TSharedPtr<class SEIMessageBox> EndOfGameBox;
	FEIPauseClaim EndOfGamePause;
	bool bEndOfGameTickWhenPaused = false, bEndOfGameCursorBefore = false;
	double EndOfGameUpFor = 0.0;
	int32 EndOfGames = 0, EndOfGameClosed = 0;
	FString EndOfGameTitle, EndOfGameText;
	// Session._simulate_absence (EIAbsence.cpp): the steps this revisit owes and ran,
	// its wall-clock cost and what it did; the wake-up clip's seconds
	// (Session._start_pose); an autosave's VM not started.
	void RunAbsence();
	// -EIAbsenceHurt=<fraction> -EIAbsenceBuff=<ticks>: the zone's units as the party leaves them.
	void AbsenceProbeBeforeLeaving();
	bool bAbsenceRunning = false;
	int32 AbsenceSteps = 0, AbsenceTicksRun = 0, AbsenceUnits = 0, AbsenceMoved = 0, AbsenceFarMoved = 0, AbsenceDied = 0;
	double AbsenceMs = 0.0;
	float AbsenceHpGained = 0.0f, AbsenceHpLost = 0.0f, WakeClipSeconds = 0.0f, ArrivalHourSet = -1.0f;
	bool bAutosaveBeforeVm = false;
	TSharedPtr<class SEICredits> Credits;
	UPROPERTY(Transient)
	TObjectPtr<class UAudioComponent> CreditsMusic;
	bool bEnding = false, bEndingSmokeDone = false, bCreditsByUser = false, bCreditsMovie = false;
	FString EndingStage, CreditsFirst, CreditsTrack;
	int32 Endings = 0, CreditsLines = 0;
	float CreditsSpeed = 0.0f, CreditsShownSeconds = 0.0f, CreditsMusicSeconds = 0.0f;
	// Player zero's script byte. Each guest has its own checkpoint field.
	int32 GodMode = 0;
	static bool GodModeOn(const UObject* WorldContext);
	// AUD-3842ebd: resolve a hero or follower by its owner. Any nonzero
	// value protects it and allows free running. Values >= 2 also affect attacks.
	static uint8 GodModeLevelFor(const class AEIUnit& Unit);
	static bool GodModeFor(const class AEIUnit& Unit);
	// The unit built in any world (the main menu's island creatures too):
	// stats, gear, its AI's logic, patrol and motivations, the hostility
	// network. bOutFailed: its figure could not be built (null returned). bUnbuilt (LDP-ff5c665): a map record the loaded
	// save marks absent gets no gear or figure and does not tick; RestoreSnapshot removes it a few steps later, and
	// BuildUnbuiltSurvivors gives one that stays its gear.
	static AEIUnit* SpawnUnitIn(UWorld* World, const struct FEIUnitSpawn& Spawn, bool bParty, bool* bOutFailed = nullptr,
		bool bUnbuilt = false);
	// LMP (Session._lmp_respawn): the bodies this departure leaves, and the restored ones.
	TArray<struct FEISavedUnit> LmpBodiesLeft;
	AEIUnit* SpawnLmpBody(const struct FEISavedUnit& Body);
	void RestoreLmpBodies(const class UEISaveGame& Save);
	UEISaveGame* CapturePrivateBase() {return MakeSaveGame(false);}
	// copy_stats and copy_items between two records (CL-507: the one record copy of CopyPartyStats and CopyPartyItems,
	// so a co-op guest's role takes its own hero's training and gear as a host's waiting record does, its pools
	// recomputed at the deployment and the shown name copied after the stats).
	void CopyRecordStats(const struct FEISavedUnit& From, struct FEISavedUnit& To) const;
	static void CopyRecordItems(const struct FEISavedUnit& From, struct FEISavedUnit& To);
	bool KeepTravellingMerc(int32 N);
	bool HireAbsentMerc(int32 N, int64 ByPlayer = 0);
	AEIUnit* PartyMerc(int32 N) const;
	bool HasWaitingMerc(int32 N) const;
	void TakeOutOfWorld(AEIUnit* U);
	void FarewellSmoke();
	// -EIPlayTame=<spell>[,<prototype part>[,<casts>]] (EITaming.cpp): from 30 %
	// of the run the hero casts it straight at the nearest living unit outside
	// the party (whose prototype contains the part), every 2 s.
	void TameSmoke();
	// -EIPlayCastAt=<spell>,<x>,<y> (EISpellTimed.cpp): the first hero applies the spell at the point.
	void CastAtSmoke();
	bool bCastAtDone = false;
	// Pets travel with the party (EITaming.cpp; collect_pets / _spawn_pet):
	// their records ride in the save's party list, deploy after the
	// mercenaries, and the zone's own copy of a pet that left is removed.
	// Each pet belongs to the party deployed with it (pet_party, the world's
	// "pet_party"); another party's pets wait in WaitingPets until
	// SetCurrentParty and RedeployParty or a zone entry bring that party.
	void AppendPetRecords(TArray<FEISavedUnit>& Out, TMap<const AEIUnit*, int32>* ShotRows = nullptr) const;
	AEIUnit* DeployPet(const FEISavedUnit& P, const FVector& At, bool bAtSpot = false);
	int32 RedeployPets(const FVector& At, float Yaw, int32 Slot);
	int32 PetsDeployed = 0, PetsLeftZone = 0, PetRedeploys = 0;
	TArray<FEISavedUnit> WaitingPets;
	FString DeployedPetParty;
	// Detached party NPCs (EIMercTravel.cpp; store_zone "detached"):
	// written with the zone, spawned back by name on a load or a revisit.
	void AppendDetached(TArray<FEISavedUnit>& Out, TMap<const AEIUnit*, int32>* ShotRows = nullptr) const;
	void RestoreDetached(const UEISaveGame& Save,TFunction<void(AEIUnit*,const FEISavedUnit&)> IdentityBinding={});
	int32 DetachedRestored = 0, MercsDismissedAway = 0;
	int32 TameSmokeCasts = 0;
	float TameSmokeNext = -1.0f;
	void MercTravelFields(FJsonObject& J) const;
	// One party unit as its record (look, state, F order).
	void WritePartyRecord(const AEIUnit* U, FEISavedUnit& S) const;
	TArray<FEISavedUnit> WaitingMercs;
	int32 MercsTravelWaiting = 0, MercFarewells = 0, MercsHiredAbsent = 0;
	FString HiredAbsentFrom;
	bool bFarewellSmokeDone = false;
	// CampaignState.dismissed_mercs: a dismissed companion's character (its
	// experience, training, gear) travels and saves with the party records;
	// a hire in a zone without its unit takes it up (make_merc), any hire
	// consumes it. -EIPlayRehire=<N>: hires merc<N> at 30 % of a run entered
	// by travel.
	void KeepDismissedMerc(const AEIUnit* U, int32 N);
	void RehireSmoke();
	TArray<FEISavedUnit> DismissedMercs;
	int32 MercsRehiredWithRecord = 0;
	FString RehireSmokeResult;
	int32 MercsHired = 0, MercsDismissed = 0, RestoredMercs = 0;
	// Mercenaries deployed from the trip or the save, and map copies a
	// revisited zone dropped because they left with the party.
	int32 MercsDeployed = 0, MercsLeftZone = 0;
	// The party in the saved order (heroes in turn, mercenaries by number).
	// OutSaved: each party unit's index in Save.Party (-1: none), after sorting.
	void SortPartyLike(const UEISaveGame& Save, TArray<int32>* OutSaved = nullptr);
	// Script AddUnitToParty(player, "[Party::]Unit", prototype) (CampaignState.
	// add_party_unit): a record of the current party, deployed at the next zone
	// entry after the heroes; RemoveUnitFromParty(player, ref): a mercenary is
	// let go (apartyn<N> = 0), a waiting record dropped, a deployed roster
	// member becomes an NPC of side 0 where it stands. Named parties other
	// than the main one are refused (CreateParty is not ported).
	bool AddPartyRecord(const FString& Ref, const FString& Prototype);
	bool RemoveFromParty(const FString& Ref);
	// Named parties (EIParties.cpp; campaign_state.gd create_party,
	// set_current_party, copy_stats, copy_items, move_loot; session.gd
	// redeploy_party). The current party is the units in play with its
	// waiting records; another party is kept as records with its bag and
	// money. SetCurrentParty swaps the rosters and bags at once; the new
	// party's records are deployed by RedeployParty or at the next zone entry
	// (meanwhile, bPartySwapped: saves and trips carry those records).
	bool CreateParty(const FString& Name);
	void RemoveStoredParty(const FString& Name);
	bool SetCurrentParty(const FString& Name);
	bool CopyPartyStats(const FString& From, const FString& To);
	bool CopyPartyItems(const FString& From, const FString& To);
	bool MovePartyLoot(const FString& From, const FString& To, bool bCopy, bool bStoredOnly = false);
	FEILuaPartyLoot LuaPartyLoot;
	void CaptureLuaPartyLoot(FEILuaPartyLoot& Out) const;
	bool RedeployParty();
	// Play log: "<current>[prototypes] | <parked>[prototypes] live<0|1> ...".
	FString PartyRosterText() const;
	FString CurrentParty;
	TArray<FEISavedParty> StoredParties;
	// The quest items (the original's player list and Party::items; Q-138, ACC-53f4846, CL-735): the bag's quest
	// items are the live list, which belongs to QuestParty (SetCurrentParty leaves it); HeldQuestItems is the
	// player's store, QuestParty's items the zone did not give back. Leaving a zone (not an edge zone) collects
	// both into QuestParty's snapshot in PartyQuestItems; deploying gives back what the zone takes from the current
	// party's snapshot (ei::training::questItemReturns: a battle zone its own and its keys, a base all) and holds
	// the rest. HaveItem, EraseQuestItem, the HUD's quest strip and the lever keys read the live list only.
	// CopyLoot / AddLoot read and write the snapshots only.
	FString QuestParty;
	TMap<FString, FEIQuestBag> PartyQuestItems;
	FEIQuestBag HeldQuestItems;
	// RedeployParty (CollectParty + Redeploy): store, then give back what this zone takes.
	void StorePartyQuestItems();
	// A trip's departure: store into the trip's snapshot; only a network game gives back at once, the arrival
	// gives back by its own zone (ArriveQuestItems).
	void SnapshotPartyQuestItems(UEISaveGame& Save) const;
	// An arrival, its levers in place (their saved locks on a revisit): give back what this zone takes.
	void ArriveQuestItems();
	// This zone as the quest-item rule reads it: its id and map.txt kind, a network game, its levers' key ids.
	ei::training::QuestItemZone QuestItemZoneHere() const;
	bool IsQuestItem(const FString& Id) const;
	int32 QuestCollections = 0;
	bool bPartySwapped = false;
	TArray<FEISavedUnit> SwappedRecords;
	int32 PartiesCreated = 0, PartySwaps = 0, StatCopies = 0, ItemCopies = 0, LootMoves = 0, Redeploys = 0, PartyOpsRefused = 0;
	void PartyFields(FJsonObject& J) const;
	// vm.gd recalc_merc_briefings (script RecalcMercBriefings, a party's
	// deployment, every conversation's end): the mercenaries' topic variables
	// (ei::training::mercBriefings) from the current party. MercBriefingDone
	// (merc_briefing_done, before a finished conversation's variable is set
	// to 2): n8 cleared, n1 / n3 hire (amerc_<i> = 2), n2 / n10 dismiss; then
	// the recalculation.
	void RecalcMercBriefings();
	void MercBriefingDone(const FString& Key, int64 ByPlayer = 0);  // ByPlayer: the co-op player who finished it
	int32 MercBriefingRecalcs = 0, MercBriefingHires = 0, MercBriefingDismissals = 0;
	// -EIPlayBriefingDone=<var>[,<var>...]: at 25 % each as a finished
	// conversation (MercBriefingDone, then the variable set to 2), with the
	// open topics before (MercBriefingBefore).
	void PartySmoke();
	FString SmokeBriefingDone, MercBriefingBefore;
	bool bBriefingDoneRun = false;
	FString MercBriefingLast;  // the last recalculation's non-zero topics
	// A deployed waiting record's CopyStats / CopyItems (its training, experience, gear and name).
	void ApplyRecord(AEIUnit* U, const FEISavedUnit& P) const;
	TArray<FEISavedUnit> PendingRecords;
	int32 RosterAdded = 0, RosterRemoved = 0, RosterDeployed = 0, PartyRefsRefused = 0;
	// -EIPlayControl: at 60 % the first controlled unit is selected (its
	// party-list key) and ordered 6 m east; ControlFields logs it.
	void ControlSmoke();
	void ControlFields(FJsonObject& J) const;
	// CameraRig.village_start_view: on a village's entry and on leaving its shop.
	void VillageStartView();
	bool bStartViewPending = false;
	bool bDiagnosticsNoted = false;
	FString SaveTransferResult;
	int32 SaveListBefore = 0, SaveListAfter = 0;
	FString ExtraPagesShot, StripLog;
	int32 StartViewsApplied = 0;
	void PortExtrasTick(float DeltaSeconds);
	// Session.saved_play_clock: modal pause belongs to the interface, not the saved clock.
	bool ClockPausedForSave() const;
	void ClockTakesPause();  // the clock was worked: no screen of the host's holds the pause any more
	// Session.restore_play_clock's pause, once the loaded world has its controller.
	bool bRestorePausedClock = false;
	int32 RestoreExitArmed = -1;  // PAR-acd7acc: a loaded save's armed exit, handed to the first player once it exists
	void RestorePausedClock();
	void PortExtrasFields(FJsonObject& J) const;
	bool bControlSmokeDone = false;
	FVector ControlOrderFrom = FVector::ZeroVector, ControlOrderTo = FVector::ZeroVector;
	int32 ControlSelectedIndex = -1;
	int32 RestoredAddedMobs = 0;
	// Script LeaveToZone (vm.gd _pending_zone -> Session.leave_zone): after
	// this tick, a named zone is entered directly. The zone left is stored
	// (UEICampaignSubsystem), the level reopens on the target's map with the
	// party, purse, campaign variables and clock, the target restored when it
	// was visited before and the party standing at its entrance (1-based).
	// The travel map ("edge" zones) and the ending are not ported.
	void LeaveToZone(const FString& Target, int32 Entrance);

	// Single-player game over (EIGameOver.cpp): Session.check_party_defeat
	// (every party hero dead), sp_game_over (LeaveToZone with the main hero
	// dead) and script_game_over (script GameOver / GameOverMsg, texts.res
	// keys) -> GameHUD._show_game_over: gameover.wav, the game paused under the
	// message box ("string <title>", "string <text>"). The check loads the
	// quick save, else the autosave (the port has no Load screen); the cross
	// (or nothing to load) opens the main menu (EIProto?game=menu).
	void GameOver(const FString& TitleKey, const FString& TextKey, bool bScripted);
	// GameHUD._show_end_of_game (script string event "endofgame"): the ordinary
	// message box, frame frozen; its answers only close it. No shipped script
	// sends it: the campaign ends through LeaveToZone "EndofGame".
	void ShowEndOfGame();
	bool IsEndOfGameUp() const;
	// AEIUnit::Die of a party unit: check_party_defeat.
	void HeroDied(AEIUnit* Unit);
	// The killing blow of a party hero (GH-304): its death is reported (HeroDied) once the clip has played.
	void HeroFalling(AEIUnit* Unit, float ClipSeconds);
	// Session._load's check_party_defeat.call_deferred(): units a save restores as corpses never run the death callback,
	// so a solo save whose every hero and companion is dead offers Load once the load is complete (AUD-63fd396).
	void CheckLoadedPartyDefeat();
	// sp_main_hero_dead: no living party hero that is not a mercenary.
	bool MainHeroDead() const;
	// Field revival on and a living, shown party member under the player's control who could tend Fallen.
	bool ReviveHelperPresent(const AEIUnit* Fallen) const;
	bool IsGameOver() const { return bGameOver; }
	// The single-player game-over box is modal (paused, the field closed). A menu co-op defeat is the
	// non-modal notice (game_hud.gd _death_notice): the camera and Esc stay the player's (CL-143, CL-151).
	bool GameOverBlocksField() const;
	// A loaded camera record's followed unit (CameraFollowId), else the hero (CL-177).
	AEIUnit* SavedCameraFollow(const class UEISaveGame& Save) const;
	// An island return's stored spot for a deployed pet (AUD-1e4d065).
	bool IslandPetSpot(const AEIUnit* Pet, FVector& At, FRotator& Rot) const;
	// campaign_state.gd pet_party: the current party's key for its pets (LiA's temporary parties share "").
	FString PetPartyKey() const;
	// A restored party record's Follow leader: its saved row through the restore's mapping (AUD-f22774c).
	AEIUnit* SavedFollowLeader(const struct FEISavedUnit& S, const TArray<int32>& SavedOf) const;
	// PAR-8ed5a32: a party member's row among the save's party records (WritePartyRecords writes the waiting roster
	// records before the first mercenary), and the live unit a saved row names after the restore (SortPartyLike's
	// SavedOf). The AI's saved attack, blow, cast bar and noticed references name party members by row.
	int32 PartySaveRow(const AEIUnit* U) const;
	AEIUnit* PartyUnitOfRow(int32 Row, const TArray<int32>& SavedOf) const;
	// campaign_state.gd store_follow / apply_follow: the party records' Follow is written when the party leaves a
	// game zone only; a village leaves them as they came, so a field Follow comes back in the next game zone. In a
	// village: follower -> leader as the party arrived (a village save keeps it); its departure writes these
	// (Port audit AUD-bcd3e7f: the village's live order was carried back into the field).
	TMap<TWeakObjectPtr<AEIUnit>, TWeakObjectPtr<AEIUnit>> FieldFollow;
	bool bFieldFollowKept = false;
	// A departure from a village: the party records' Follow from FieldFollow (rows: unit -> its row in Save.Party).
	void WriteFieldFollow(class UEISaveGame& Save, const TMap<const AEIUnit*, int32>& Rows) const;
	// A co-op party-wipe defeat a revive has undone (DeathNoticeTick, CL-143).
	int32 CoopDefeatsLifted = 0;
	bool bGameOver = false, bGameOverScripted = false;
	FString GameOverTitle, GameOverText;
	int32 GameOvers = 0, GameOverAnswer = -1;
	FString GameOverResult;  // "load quick", "load autosave", "main menu"
	// Current normal campaign map resource names, read without exposing mutation.
	const FString& LoadedMapName() const { return CurrentMap; }
	const FString& LoadedMobName() const { return CurrentMob; }
	FString CurrentZone;  // map.txt id (gz4g)
	// A LeaveToZone waits (for the movie playing; UEIMovieSubsystem).
	bool HasPendingTravel() const { return !PendingTravelTo.IsEmpty(); }
	// Port audit AUD-21db16f / AUD-d1dde5e: a film shown, held for the other players or the ending stops the
	// world and its commands (session.gd: world processing and command handling off until the release).
	bool PresentationHoldsWorld() const;
	// Pauses through a co-op session's hold (its policy refuses ordinary pause requests); true once paused.
	bool HoldPause(APlayerController* PC);
	int32 ArrivalEntranceNumber() const { return ArrivalEntrance; }
	bool ArrivedByTravel() const { return bArrival; }  // PAR-8b08698: the co-op baseline's arrival entrance  // the checkpoint runner: the arrival a map route chose

	// Smoke counters of NPCs removed from the world (looted bodies).
	int32 RemovedStrikes = 0, RemovedHits = 0, RemovedFrameTimed = 0, RemovedShots = 0;
	float RemovedWornAbsorbed = 0.0f;

protected:
	bool CampaignStartupRejected() const { return bStartupRejected; }
	virtual void OnCampaignStartupRejected(const FString& Error) {}

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICoopGuestSpellsSurviveLoadTest;
	friend class FEICampaignTravelPreflightTest;
	friend class FEIFlierIgnoresSpellAreaTest;
	friend struct FEIGridAccWorld;
	friend class FEITacticalVillageExitTest;
	friend class FEICampaignSceneryRevisitTest;
	friend class FEICoopSplitGuestBaseTripTest;  // CursedLands.Coop.Split.GuestBaseTrip (GitHub #314)
	friend class FEICampaignUnbuiltAbsentTest;  // CursedLands.Campaign.Saves.AbsentRecordsSpawnUnbuilt (LDP-ff5c665)
	friend class FEICampaignSavedPetStrikeTest;
	friend class FEICampaignPhysicalShotSnapshotTest;
	friend class FEISpellPartyIdentityTest;  // CursedLands.Campaign.Party.SpellPartyIdentity (AUD-aba1ed7)
	friend class FEIRedeployKeepsFailedRecord;  // CursedLands.Campaign.Party.RedeployKeepsFailedRecord (and CopyItems)
	friend class FEIRoleCopyRecomputesPools;  // CL-507: CursedLands.Campaign.Party.RoleCopyRecomputesPools
	friend class FEIReturningPartyBothSeats;  // CursedLands.Campaign.Party.ReturningMemberBothSeats (CL-36)
	friend class FEIFollowKeepsLeaderRow;  // CursedLands.Campaign.Party.FollowKeepsLeaderRow (AUD-f22774c)
	friend class FEIAttackKeepsPartyRow;  // CursedLands.Campaign.Party.AttackKeepsPartyRow (PAR-8ed5a32)
	friend class FEIMagicFxRecastTest;  // CursedLands.Campaign.Spells.MagicFxRecastReplaces (AUD-8a3af50)
	friend class FEITravelDropsStaleReferences;  // CursedLands.Campaign.Travel.DropsStaleReferences (AUD-2cdfc4c, AUD-d2a38ae)
	friend class FEIRosterHeroKeepsAuthoredFace;  // CursedLands.Campaign.Party.RosterHeroKeepsAuthoredFace (CL-50)
	friend class FEICampaignQuestItemStackTest;
	friend class FEICampaignQuestItemZoneTest;  // CursedLands.Campaign.Travel.QuestItemsBetweenZones (Q-138)
	friend class FEICampaignSavedLeverUseTest;
	friend class FEILeverUseSpotTest;  // PAR-c087c61
	friend class FEICampaignSavedClipTimeTest;
	friend class FEICampaignSavedLeverMotionTest;
	friend class FEILegacyLeverUseTest;  // CursedLands.Campaign.Lever.LegacyGodotUseExhausted (AUD-5b3fb82)
	friend class FEICampaignArrivalFacingTest;
	friend class FEIArrivalCompanionNpcTest;
	friend class FEICampaignFollowVillageCircleTest;
	friend class FEICampaignFearRetreatSaveTest;
	friend class FEICampaignLootedTombSaveTest;  // CursedLands.Campaign.Script.LootedTombKeepsPosition (AUD-faf0809)
	friend class FEICampaignFearWatchTest;
	friend class FEIOrphanShotTest;
	friend class FEIDetachedBodyTest;
	friend class FEIPetSettleTest;
	friend class FEITameBlowTest;
	friend class FEIHireControlledTest;
	friend class FEIReleaseControlTest;  // CursedLands.Campaign.Quest.RemoveUnitFromControl (AUD-59d327e)
	friend class FEIVillageMoveCircleTest;
	friend class FEIFollowWalkBudgetTest;
	friend class FEICampaignZoneReturnForgetsPartyTest;  // CursedLands.Campaign.Travel.ReturnForgetsParty (GitHub #261)
	friend class FEICampaignEntryPlacementTest;
	friend class FEICoopGuestSceneryTest;
	friend class FEICoopDefeatReviveTest;  // CursedLands.Coop.Defeat.ReviveRestoresControl (CL-143)
	friend class FEIGuestJoinerQuestCreditTest;  // CursedLands.Coop.Guest.ObjectiveCreditBringsTheHostsQuest (PAR-48a629c)
	TFunction<bool(const FString&)> TravelDispatchForTest;
	FString TravelMapOverrideForTest;
#endif
	friend struct FEILmpWorldBuild;  // EILmpWorlds: a held LMP zone built headless (AUD-039769e); game code, every build
	void CatacombMotionStartup();
	void CatacombMotionBeginPlay();
	bool CatacombMotionTick(float DeltaSeconds);
	TSharedPtr<struct FEICatacombMotion> CatacombMotion;
	// Explicit owned-fixture disk continuity proof, disabled without its CLI flag.
	bool ConfigureSceneryContinuity(const FString& Root,const FString& MapName,const FString& MobName);
	void SceneryContinuityStartup();
	void SceneryContinuityBeginPlay();
	bool SceneryContinuityTick(float DeltaSeconds);
	TSharedPtr<struct FEISceneryContinuity> SceneryContinuity;
	AEIUnit* SpawnUnit(const struct FEIUnitSpawn& Spawn, bool bParty, bool bUnbuilt = false);
	// The zone's map records (StartPlay): with a loaded save, the rows it marks absent are spawned unbuilt.
	void SpawnMapUnits(const UEISaveGame* Save);
	// An unbuilt record that the restore kept (an early return, a refused save): its gear now, ticking again.
	void BuildUnbuiltSurvivors();
	// Puts the snapshot back over the freshly spawned zone and party; counts mismatches.
	using FDeployedPetRecords = TArray<TPair<AEIUnit*, const FEISavedUnit*>>;
	void RestoreSnapshot(const UEISaveGame& Save, const FDeployedPetRecords& DeployedPets);
	void RestoreSavedActions(const UEISaveGame& Save, const TArray<int32>& SavedOf, const FDeployedPetRecords& DeployedPets,
		bool bRestorePartyActions = true);
	bool RestoreSavedCampaignScript(UEIScriptSubsystem& Script, const FString& LoadSlot);
	bool CheckSavedCampaignScriptRestore(const UEIScriptSubsystem& Script, const FString& LoadSlot);
	bool bStartupRejected = false;
	// GitHub #311: EILmp::PlainStoryFaces' pace and the units it changed (for the tests).
	float PlainFacesLeft = 0.0f;
	int32 PlainFacesChanged = 0;
	bool bScriptIdentityRestoreFailed=false;

	UPROPERTY(Transient)
	TObjectPtr<UEISaveGame> LoadedSave;

	FString CurrentMap, CurrentMob;
	// -EIRender: lumen, raster or pathtracing (EIApplyPathTracer's settings).
	FString RenderMode = TEXT("lumen");
	int32 PathSpp = 0, PathBounces = 0, PathDenoise = 0;
	int32 Saves = 0, SaveFailures = 0, LoadRequests = 0, UnreadableLoads = 0, LoadsRefused = 0, SidecarFailures = 0;
	int32 SaveLogLines = 0;  // save messages put in the log (faults only; the notice is the HUD's line)
	int32 RestoredUnits = 0, RestoredRemoved = 0, RestoredDead = 0, RestoreMismatches = 0, RestoredFollows = 0;
	int32 RestoredUnbuilt = 0, UnbuiltSurvivors = 0;  // LDP-ff5c665: absent records spawned without gear; ones built late
	TArray<TWeakObjectPtr<AEIUnit>> UnbuiltUnits;
	int32 RestoreRowsOnOtherUnits = 0;  // CL-324: zone rows saved for another record's id
	int32 FallenMercsLeft = 0;  // fallen mercenaries an arrival left behind (AUD-bcb4ed9)
	int32 PetIdentitiesRestored = 0;  // in-place pet redeploys that took their script id back (AUD-ed02822)
	int32 RestoredHostile = 0;  // units restored with a hostility mask
	int32 RestoredLevers = 0, RestoredTraps = 0, RestoredTornadoes = 0;
	int32 RetiredQuestLeversReset = 0;  // CL-732
	int32 SavedPools = -1, RestoredPools = -1;
	TArray<FString> RestoredPoolText;
	// Smoke: each loaded lever's Use lock ("<nid>:<flags>/<id>/<value>").
	TArray<FString> RestoredLeverScience;
	bool bSaveSmoke = false, bSmokeSaved = false, bSmokeLoaded = false;
	// -EIPlaySave's loaded world: the saved and restored magic effects and belt (EISpellSmoke.cpp).
	// The crown sight counters and -EIPlaySightRays' rays (EISpellSmoke.cpp).
	void SightRayFields(FJsonObject& J) const;
	// Zone travel's fields (EISpellSmoke.cpp) and -EIPlayTravel=<zone>:<exit>[,...]:
	// at 30 % of each level's run, the next leg (by the trips made so far) as
	// the script's LeaveToZone(0, zone, exit).
	void TravelFields(FJsonObject& J) const;
	void TravelSmoke();
	FString PendingTravelTo;
	int32 PendingTravelEntrance = 0;
	bool bArrival = false;  // this level was entered by LeaveToZone
	bool bTravelSmokeDone = false, bTravelShot = false;
	float TravelRefusedAt = 0.0f;
	FString ArrivedFrom;
	int32 ArrivalEntrance = 0, TravelsRefused = 0;
	bool bRevisit = false;
	FString TravelRefusal;
	TArray<FVector> DeployAt;  // each party slot's arrival spot (UE)
	float DeployYaw = 0.0f;  // authored entrance heading in UE actor coordinates
	void TravelNow();
	// `bCancelSwaps`: open trade offers go back first (PlayerSwap.cancel_all); a size estimate leaves them.
	class UEISaveGame* MakeSnapshot(bool bCancelSwaps = true, bool bSaveShots = false, TMap<const AEIUnit*, int32>* OutPartyRows = nullptr);
	bool CheckDepartureParty(const UEICoopSessionSubsystem* Session, bool bLmp);
	// The whole campaign save as SaveToSlot writes it: the zone snapshot plus the other zones, island
	// returns, side quests, co-op guests and the field speed (CampaignState.save's complete state).
	// bFlushGuests: a co-op host credits and sends its guests' progress first (CoopProgress.before_save); the save
	// dialog's size estimate does not, or one save sent every guest two packages (load audit LDP).
	class UEISaveGame* MakeSaveGame(bool bCancelSwaps, bool bFlushGuests = true);
	// The current party's units, then its waiting records, then its mercenaries, as save records.
	void WritePartyRecords(TArray<FEISavedUnit>& Out, TMap<const AEIUnit*, int32>* ShotRows = nullptr) const;
	FEISavedParty* FindStored(const FString& Name);
	// CampaignState._bag_name over the current and stored parties.
	FString ResolveParty(const FString& Name) const;
	// CampaignState.party_member: the unit (current party) or the record a
	// "[Party::]Unit" reference names; neither: false.
	bool FindMember(const FString& Ref, AEIUnit*& OutUnit, FEISavedUnit*& OutRecord);
	// Script AddMob's fields (EISpellSmoke.cpp).
	void AddMobFields(FJsonObject& J) const;
	void GameOverFields(FJsonObject& J) const;
	// -EIPlayFocusAt=x,y: the camera on that map point (EI metres), not the hero (out of SmokeTick: C4883).
	void FocusAtSmoke(class AEICameraPawn* Cam);
	// -EIPlayPanel: the unit panel's steps (a -panel-general.png at 35 %, the
	// parts view by key at 40 %, a -panel-parts.png at 45 %, the toggle closes
	// it at 55 %, a -panel-closed.png at 70 %, the toggle opens it at 75 %;
	// the shots include the UI; then the attributes by key and a
	// -panel-attributes.png, a strength effect on the hero, the effects view
	// and a -panel-effects.png); PanelFields.
	void PanelSmoke();
	void PanelFields(FJsonObject& J) const;
	int32 PanelSmokeStep = 0;
	FString PanelSmokeTip;  // the tab tip under the placed pointer
	// The box over the paused game; -EIPlayGameOver=<check|cross|wait>
	// answers it 0.6 s (real time) after it is up, with a -gameover.png first.
	void GameOverTick(float DeltaSeconds);
	void AnswerGameOver(bool bYes);
	// The game over's exits: load the quick save, else the autosave (true;
	// nothing to load: the menu), or the main menu; the result ("load quick",
	// "load autosave", "main menu"). A smoke run only records it.
	FString GameOverExit(bool bLoad);
public:
	// Remake option sp_death_notice (EIDeathNotice.cpp): Session.hero_died's
	// notice at the main hero's death, with the revive hint while a companion
	// could help; it goes when the hero is up again or the game is over.
	void ShowDeathNotice(AEIUnit* Fallen);
	void ShowCoopGameOver(const FString& TitleKey, const FString& TextKey);
	// -EIPadWheelShots: the notice stays up over a living hero while the pad smoke drives it.
	bool bHoldDeathNotice = false;
	// The notice shown over the field (FieldScreenUp's SeatNoticeUp, CL-329).
	TSharedPtr<class SEIDeathNotice> DeathNoticeWidget() const { return DeathNotice; }
private:
	void DeathNoticeTick();
	void DeathNoticeSmoke();
	void DeathNoticeFields(FJsonObject& J) const;
	TSharedPtr<class SEIDeathNotice> DeathNotice;
	int32 DeathNotices = 0, DeathNoticesClosed = 0, DeathNoticeSmokeStep = 0;
	FString DeathNoticeHint, DeathNoticeChoice, DeathNoticeResult;
	// The fallen hero whose notice waits for the last possible helper, and how often a notice waited.
	TWeakObjectPtr<AEIUnit> DeathNoticeFallen;
	int32 DeathNoticesDeferred = 0;
	// GH-304: when the last party hero fell (the blow) and when its death was reported (HeroDied, after the
	// death clip), in play seconds; -1 before. -EIPlayKillHero kills the main hero at 40 %.
	float HeroFellAt = -1.0f, HeroDeathReportedAt = -1.0f, HeroDeathClip = -1.0f;
	// The camera and the minimap's zoom a load put back (smoke).
	FString CameraRestored;
	void CameraSaveSmoke();
	bool bCameraPosed = false;
	FString CameraPosed;
	TSharedPtr<class SEIMessageBox> GameOverBox;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> GameOverSaveload;
	FString SmokeGameOver;
	FString SmokeWaterProbe;  // -EIPlayWaterProbe=x,y: the cell's water level and class in the log
	// -EIPlayMovie=<name>: that movie at 30 % of the run (EIMovieSubsystem.cpp).
	void MovieSmoke();
	// -EIPlayRevive: the remake option "revive" step by step (EIRevive.cpp).
	void ReviveSmoke();
	void ReviveFields(FJsonObject& J) const;
	int32 ReviveSmokeStep = 0;
	TWeakObjectPtr<AEIUnit> ReviveVictim;
	FString ReviveHoverSeen;
	bool bReviveOrdered = false, bReviveProgressShot = false;
	double ReviveOrderedAt = -1.0;
	FString SmokeMovie;
	bool bMovieSmokeStarted = false;
	float GameOverUpFor = 0.0f;
	bool bGameOverShot = false;
	void GrantFields(FJsonObject& J) const;
	// -EIPlayCorpses2 (with -EIPlayCorpse): a second friend the watcher sees
	// dies right after the first; the watcher's queue and how close it came
	// to each body (EISpellSmoke.cpp).
	void CorpseQueueSmoke();
	// -EIPlayTrapBait=<nid>: once, the first living unit of a side the trap
	// casts at (a party hero first) stands at its first area's centre.
	// It stays there: the run's default party walk is not ordered.
	// -EIPlayTrapBaitAt=<seconds>: not before then; -EIPlayTrapBaitPos=<x>,<y>:
	// there instead of the area's centre.
	void TrapSmoke();
	bool bTrapBaited = false;
	// -EIPlayRevenge[=<attacker id>,<target id>]: at 30 % that pair (the target
	// stood 5 m in front of the attacker), else the
	// nearest pair of a calm NPC that fights and a unit of another side within
	// its notice radius that it sees but is not hostile to; the NPC is ordered to
	// attack it (script Attack), and 0.5 s later (before a blow) the target stands 60 m away.
	// The log has the drop and the suspicion (`revenge_*`).
	// Opt-in loaded-data campaign AI regression; no new world is created.
	void CampaignAIProbeStartup();
	bool CampaignAISmoke(float DeltaSeconds);
	TSharedPtr<struct FEICampaignAIProbe> CampaignAIProbe;
	void RevengeSmoke();
	void RevengeFields(FJsonObject& J) const;
	TWeakObjectPtr<AEIUnit> RevengeAttacker, RevengeTarget;
	float RevengeOrderedAt = -1.0f, RevengeMovedAt = -1.0f;
	FVector RevengeMovedTo = FVector::ZeroVector;
	FString RevengeNotice;
	FString TrapBaitUnit, TrapBaitRay;
	TWeakObjectPtr<AEIUnit> TrapBait;
	// The bait's health losses ("<seconds>:<loss>") and its health before the next.
	TArray<FString> TrapBaitLosses;
	float TrapBaitHp = 0.0f;
	void CorpseQueueFields(FJsonObject& J) const;
	TWeakObjectPtr<AEIUnit> CorpseFirst, CorpseSecond;
	bool bCorpseSecondTried = false;
	float CorpseNearest[2] = {-1.0f, -1.0f};
	void SaveEffectFields(class FJsonObject& J) const;
	// -EIPlaySave's save moment: 75 %, or with -EIPlaySaveOnSpell the first
	// moment after 40 % that a spell is in flight, landing later or lasting.
	bool SaveSmokeDue() const;
	bool TickSaveSmoke();
	// A unit in a save's spell records: a .mob spawn index, -2 - a party index, GuestSpellRef - a guest's owner while
	// the rows are being written or resumed (the save keeps its key instead, CL-988), -1 none.
	static constexpr int32 GuestSpellRef = -1000000;
	int32 SpellRef(const AEIUnit* U) const;
	AEIUnit* UnitOfRef(int32 Ref) const;
	static FString SpellPartyKey(const AEIUnit* U);
	// ActorRefs.of / resolve for the party actors of running spells (AUD-aba1ed7): the key a party unit is saved by, and
	// the saved rows put back on this party: each ref re-pointed at the unit with its key, a row whose party actor is not
	// here dropped. Rows without keys (older saves) keep their index.
	void KeySpellParty(TArray<FEISavedSpell>& Rows) const;
	// The rows to run now. One that needs a guest's hero not standing here yet goes to WaitingSpells.
	TArray<FEISavedSpell> SpellRowsForParty(const TArray<FEISavedSpell>& Rows);
	void SaveSpells(class UEISaveGame* Save) const;
	// The hero a saved guest key names, if it stands here; else whether its player is here and its body on its way.
	AEIUnit* GuestHeroOfKey(const FString& Key, bool& bOnWay) const;
	// CL-1114: a unit's fight with a guest's hero (its attack, the blow and the cast on their way, its notice, the calls
	// it is to hear) waits for that body as the shots and spells do. The record keeps only the keys still waiting.
	struct FWaitingFight
	{
		TWeakObjectPtr<AEIUnit> Unit;
		FEISavedUnit Record;
	};
	TArray<FWaitingFight> WaitingFights;
	void HoldWaitingFight(AEIUnit& Unit, const FEISavedUnit& Record, bool bZoneActions);
	void ResumeWaitingFights();
	void ResumeWaitingShots();  // the arrows' part: AEIMissile::ResumeWaiting (CL-990)
	// The saved spells by or on a guest's hero until its body is deployed (UEICoopSessionSubsystem::
	// PrepareGameplayPeer). They belong to this world: a trip leaves them in its stored zone, as the host's (CL-155).
	TArray<FEISavedSpell> WaitingSpells;
public:
	// The key a save names a menu session's guest hero by; empty for every other unit.
	FString GuestKeyOf(const AEIUnit* U) const;
	// A save made before the hero is back: what still waits for it goes along in this unit's record.
	void KeepWaitingFight(const AEIUnit& Unit, FEISavedUnit& Out) const;
	void ResumeWaitingSpells();
	bool ScriptEffectWaits(int64 Player) const;
private:
	// -EIPlayGait=<0..3>: the party's gait once the navmesh is ready (0 crawl, 1 sneak).
	int32 SmokeGait = -1;
	float SmokeWound = -1.0f;
	// -EIPlayLimp=<0..1>: the hero's legs held at this fraction of their health (the limp).
	float SmokeLimp = -1.0f;
	float HeroTopSpeed = 0.0f;
	// -EIPlayBackstab: at 30 % the hero stands 1 m behind the nearest calm unit and attacks it.
	bool bBackstabSmoke = false, bBackstabbed = false;
	// -EIPlayNoise: a noise behind a calm hostile unit, then the hero goes back.
	bool bNoiseSmoke = false, bNoiseMade = false, bNoiseHeroBack = false, bNoiseShot = false;
	// -EIPlayCorpse: a unit in sight of a corpse-watching friend dies with no killer.
	bool bCorpseSmoke = false, bCorpseMade = false;
	// -EIPlayLever: the camera on the lever nearest the hero at 25 %, which is
	// switched to its next state at 30 % (screenshots before, midway and after).
	FString SmokeScript, SnippetResult;  // -EIPlayScript=<file>
	bool bSnippetRun = false;
	bool bWalkTimestamps = false, bWalkTimestampOverflow = false;
	FDelegateHandle WalkTimestampObserver;
	TWeakObjectPtr<UEIScriptSubsystem> WalkTimestampScript;
	TSharedPtr<FJsonObject> WalkDispatchBegin, WalkDispatchEnd;
	TArray<TSharedPtr<FJsonValue>> WalkTimestampSamples;
	TSharedRef<FJsonObject> CaptureWalkTimestamp() const;
	void RecordWalkVariable(const std::string& Key, float Value);
	bool bJournalSmoke = false, bJournalOpened = false, bJournalScrolled = false;
	int32 SmokeJournalScroll = 0;
	bool bDialSmoke = false;
	int32 DialSmokeStep = 0, DialSmokeClicks = 0;
	FString DialSmokeTip;  // the crawl sector's tip under the resting pointer, and the pointer
	// The dial smoke's keyboard.ini presses (Space, KP_MINUS, KP_PLUS, TAB),
	// three frames each: press, release, the state then ("key:paused,speed,journal").
	int32 DialKeyFrame = 0;
	TArray<FString> DialKeyLog;
	void TickDialKeys();
	bool bFacesSmoke = false;
	// Frame pacing after a 3 s warm-up: the real frame time and the game,
	// render and GPU thread times (as AEIBenchmark), and the frames during
	// which shaders were still compiling (the engine's on-screen notice).
	float VisibleFrameMsMax = 0.0f;
	int32 VisibleHitches50 = 0, VisibleHitches100 = 0;
	TArray<float> FrameMsAll, GameMsAll, RenderMsAll, GpuMsAll;
	int32 ShaderJobsMax = 0, ShaderJobFrames = 0;
	bool bGpuProfiled = false;
	int32 FacesSmokeStep = 0, FacesSmokeClicks = 0;
	FString FacesSmokeExpressions;  // the faces' expression:flash at the -expr.png
	// -EIPlayWeapons: the first hero alone selected and given weapons of three
	// more types, a -weapons.png, a click on the third cell, the mouse over
	// the second (its tooltip) and a -weapontip.png.
	bool bWeaponsSmoke = false;
	int32 WeaponsSmokeStep = 0, WeaponsSmokeClicks = 0, WeaponsGiven = 0, WeaponsSmokeBlockedFrames = 0;
	bool WeaponsSmokeClickBlocked = false;
	const TArray<TWeakObjectPtr<class AEIUnit>> NoUnits;
	FString WeaponsSmokeTip;
	// -EIPlayBelt: the first unblocked hero alone selected with the first four
	// quick items (and the first three quest items in the bag) that have
	// inventory figures, a -belt.png, a click on a filled cell, the mouse
	// over the first cell and a -belttip.png.
	bool bBeltSmoke = false;
	// -EIPlayMessageLog: pickups of the first quick items and weapons with
	// money (Receive's lines), a long line, the listing rebuilt (as a load);
	// a -log.png (messages at the end), K (collected items) and a -logitems.png,
	// the mouse on the Messages tab and a -logtip.png, a click on Open / Close
	// and a -logclosed.png, then L (open on Messages).
	bool bLogSmoke = false;
	// -EIPlayTrophies (GitHub #194): the "Collected items" listing at the start, after an item put straight into
	// the bag (not a pickup), after a pickup of two of a weapon and money (no rebuild asked for), then a save to the
	// slot "trophies"; with ?EILoad=trophies the listing and the log as loaded.
	bool bTrophySmoke = false;
	// -EIPlayTurnEase (GitHub #151): at 40 % of the run the hero's heading turns 90 degrees at once; the drawn
	// figure's lag behind it, sampled for a second ("turn_ease": seconds after, degrees left).
	bool bTurnEaseSmoke = false;
	float TurnEaseAt = -1.0f;
	TArray<TSharedPtr<class FJsonValue>> TurnEaseSamples;
	int32 TrophySmokeStep = 0;
	TSharedPtr<class FJsonObject> TrophySmokeReport;
	// -EIPlayMinimap: a -minimap.png, the mouse on "+" and a -minimaptip.png
	// with a click on it (then zoom 3), a click on N (the camera's yaw after),
	// a -minimapzoom.png, a click on the zoomed picture (the camera's jump),
	// a click on Open / Close and a -minimapclosed.png, then M (open again).
	bool bMinimapSmoke = false;
	int32 MinimapSmokeStep = 0, MinimapSmokeClicks = 0;
	float MinimapSmokeYaw = 0.0f, MinimapSmokeMoved = 0.0f;
	bool bMinimapSmokeFollowing = false;
	FString MinimapSmokeTip, MinimapSmokeStates;
	int32 LogSmokeStep = 0, LogSmokeClicks = 0, LogSmokeReceived = 0;
	FString LogSmokeTip, LogSmokeStates;
	TArray<FString> LogSmokeItems;
	int32 BeltSmokeStep = 0, BeltSmokeClicks = 0, BeltQuickGiven = 0, BeltQuestGiven = 0;
	// GitHub #317: the wand or potion cell the smoke picks, the cell the HUD drew picked after the pick, and after the
	// same cell again cancelled it.
	int32 BeltSmokePickCell = INDEX_NONE, BeltSmokePicked = INDEX_NONE, BeltSmokeUnpicked = INDEX_NONE;
	int32 BeltSmokeInspected = INDEX_NONE;  // the quest cell drawn picked after the smoke opened its information
	FString BeltSmokeTip;
	// -EIPlaySpell=<type>: a magic effect on the hero every 1.5 s from 40 % (spell lights).
	int32 SmokeSpell = 0, SmokeSpellSpawns = 0;  // SmokeSpell -1: -EIPlayBolt alone
	bool bSmokeBolt = false;
	// -EIPlayFireWall: one 3 m FireWall 4 m ahead of the hero at 40 % (11 s).
	bool bSmokeWall = false, bSmokeWallCast = false;
	// -EIPlayWisp: the hero carries the wisp stars (0x204d) from the start.
	bool bSmokeWisp = false;
	double ShaderWaitMs = 0.0;
	int32 SmokeFrames = 0;
	bool bSkipSmokeDelta = false;
	float NextSmokeSpell = 0.0f;
	float SmokeCameraDistance = -1.0f, SmokeCameraTilt = 0.0f, SmokeLookUp = 0.0f;
	// Opt-in exact original .mob NID camera only; never takes control of the NPC.
	void TickNpcCameraSmoke(float Elapsed);
	void WriteNpcCameraSmoke(FJsonObject& Out) const;
	FString SmokeNpcFollowText, SmokeNpcFollowError;
	int64 SmokeNpcFollowId = -1;
	bool bNpcFollowRequested = false, bNpcFollowAttached = false;
	TWeakObjectPtr<AEIUnit> SmokeNpcFollowTarget;
	struct FNpcCameraSample { double Wall=0,UtcUnix=0,World=0;FVector Position{},Velocity{};FString Clip;float ClipTime=0;bool bAlive=false,bHidden=false,bFigureVisible=false,bFollowed=false; };
	TArray<FNpcCameraSample> SmokeNpcFollowSamples;
	double NextNpcFollowSample = -1;
	int32 NpcFollowDroppedSamples = 0;

	bool bSmokeMoveTo = false;  // -EIPlayMoveTo=x,y: the order's goal (EI metres) instead of a random point
	FVector2D SmokeMoveTo = FVector2D::ZeroVector;
	int32 SmokeFocusFx = -1;  // -EIPlayFocusFx
	bool bBloodShot = false;  // the first blood's -blood.png
	bool bFeetShot = false;   // -feet.png once the party has left 12 prints
	bool bViewShot = false;   // -EIPlayShotAt=<s>: -view.png once, of whatever the camera shows
	bool bFocusFeet = false, bFeetFocused = false;  // -EIPlayFocusFeet
	bool bBloodSmoke = false;  // -EIPlayBlood
	float NextBlood = 0.0f;
	bool bSmokeFocusWater = false;  // -EIPlayFocusWater
	bool bWildlifeFocused = false;  // -EIPlayFocusWildlife
	// -EIPlayFaceYaw=: -EIPlayFocusFace's camera yaw from the unit's facing (degrees).
	float FaceYaw = 180.0f;
	FString SmokeFocus;             // where it went (EI metres)  // -EIPlayCameraDistance, -EIPlayCameraTilt, -EIPlayLookUp
	bool bLeverSmoke = false, bLeverUse = false;  // -EIPlayLever=use: the hero walks over and uses it
	TWeakObjectPtr<class AEILever> SmokeLever;
	float LeverAt = -1.0f, LeverTicks = 0.0f;
	int32 LeverShots = 0;
	bool bLeverOrdered = false;
	FString LeverTrace;
	// -EIPlayAlarm=<n>: alarm n raised (forced, as script InvokeAlarm) at the hero at 30 %.
	int32 SmokeAlarm = -1;
	bool bAlarmRaised = false;
	FString AlarmStartDistances;  // cm, each switched unit at the raise
	// -EIPlayFear=flee|kite: the hero 3 m in front of the nearest calm unit that flees (no fighting motivation) or kites.
	FString SmokeFear;
	bool bFearPlaced = false, bFearHeroStopped = false;
	float FearHeroStoppedAt = -1.0f;
	TWeakObjectPtr<AEIUnit> FearTarget;
	float FearAt = -1.0f, FearMaxDistance = 0.0f, FearStartDistance = 0.0f;
	FString FearStates;
	TMap<FString, int32> MotivationKinds;
	TWeakObjectPtr<AEIUnit> CorpseWatcher;
	FString CorpseVictim;
	float CorpseAt = -1.0f;
	TWeakObjectPtr<AEIUnit> NoiseTarget;
	FVector NoiseHeroFrom = FVector::ZeroVector;
	float NoiseAt = -1.0f, NoiseDistance = 0.0f, NoiseLoud = 0.0f, NoiseSuspectedAt = -1.0f, NoiseEnteredAt = -1.0f, NoiseEndedAt = -1.0f;
	float NoiseSpotDistance = -1.0f;  // cm from the noise spot when the target got nearest
	FString NoiseStates;
	// -EIPlayTargetTrace=<script id> (CL-153): the unit's attack or cast target, "seconds:name/side" at each change.
	int64 TargetTraceId = 0;
	TWeakObjectPtr<AEIUnit> TargetTraceUnit;
	FString TargetTrace, TargetTraceLast;
	FString BackstabVictim;
	float BackstabVictimHpBefore = 0.0f;
	TWeakObjectPtr<AEIUnit> BackstabTarget;
	// -EIPlaySteal=<n>: at 30 % the hero steals n times from the nearest living
	// unit not of the party; -EIPlayStealValue=<v> sets the hero's Use/Steal value.
	int32 SmokeSteals = 0, StealOrdersGiven = 0;
	float SmokeStealValue = -1.0f;
	bool bStealShot = false;
	TWeakObjectPtr<AEIUnit> StealTarget;
	bool bGaitSet = false, bStanceShot = false;
	// -EIPlayGaitFlip (GitHub #240): the hero switches walk / run every 1.5 s, each switch keeping the cycle's phase.
	bool bGaitFlipSmoke = false;
	float NextGaitFlip = -1.0f;
	int32 GaitFlips = 0;
	FString StanceClipSeen;
	void StanceProbe();
	// Once the runtime navmesh is built: party units deployed off it move to its nearest point.
	void FinishPartyEntry();
	void SettleParty(class UNavigationSystemV1* Nav);
	int32 PartySettled = 0;
	float PartySettledCm = 0.0f;
	int32 ProbeSeen[3] = {0, 0, 0};
	int32 ProbeInRadius = 0;
	int32 ProbePlaced[3] = {-1, -1, -1};
	float ProbePlacedRadius = 0.0f;
	FString ProbeDetail;
	float StanceSpeedSeen = 0.0f;
	void SmokeTick(float DeltaSeconds);
	// SmokeTick's end of the run: the play log (EIPlayGameModeReport.cpp) and its script fields
	// (EIPlayGameModeScriptReport.cpp).
	void WriteSmokeReport(class UNavigationSystemV1* Nav);
	void ScriptReportFields(const TSharedRef<FJsonObject>& J);
	void MinimapSmokeTick();
	void DialSmokeTick();
	// -EIPlaySpells (EISpellSmoke.cpp): its steps and its log fields.
	void SpellSmokeTick();
	void MeleeGapSmoke(AEIUnit* Target);
	void FightSmokeTick();
	void SpellSmokeFields(class FJsonObject& J) const;
	int32 SpellSmokeStep = 0, SpellSmokeSlot = -1, SpellSmokeBlockedFrames = 0;
	TWeakObjectPtr<AEIUnit> SpellSmokeHero, SpellSmokeTarget;
	// The unit nearest the target (invisibility: the radius it notices it within).
	TWeakObjectPtr<AEIUnit> SpellSmokeObserver;
	// -EIPlaySightProbe: the observer placed in front of the target at set
	// distances once the spell applied, and whether it sees the target there.
	bool bSpellSmokeSightProbed = false;
	void SpellSmokeSightProbe();
	FVector SpellSmokeHeroFrom = FVector::ZeroVector;
	bool bSpellSmokeCastShot = false;
	TArray<TPair<FString, FString>> SpellSmokeLog;
	TWeakObjectPtr<AEIUnit> AiHealUnit;  // -EIPlayAiHeal's wounded caster

	FString PlayLog;
	float PlaySeconds = 20.0f;
	float NavReadySeconds = -1.0f;  // when the runtime navmesh build first had no task left
	float Elapsed = 0.0f;
	double LoadMs = 0.0;
	// Load profile (load_*_ms): the map, the map's units, the party and the rest, the presentation, the nav join.
	double LoadMapMs = 0.0, LoadUnitsMs = 0.0, LoadPartyMs = 0.0, LoadPresentationMs = 0.0, LoadNavJoinMs = 0.0;
	// The map units' spawn (load_unit_*_ms): actor, stats, gear (the figure), the rest.
	double LoadUnitActorMs = 0.0, LoadUnitStatsMs = 0.0, LoadUnitGearMs = 0.0, LoadUnitRestMs = 0.0;
	TMap<FString, double> LoadFigureMs;  // the map units' figures (load_figure_*_ms, EIFigureSetupTimes)
	bool bOrdered = false;
	bool bFightSmoke = false;
	bool bXpShot = false;
	bool bLootShot = false;
	bool bShotShot = false;
	TWeakObjectPtr<AEIUnit> FightTarget;
	FVector OrderGoal = FVector::ZeroVector;
	FVector PartyStart = FVector::ZeroVector;
	FVector2D DeployStart = FVector2D::ZeroVector;  // the zone's deploy centre (EI metres)
	float OrderedAt = 0.0f;
	int32 SpawnFailures = 0;
};
