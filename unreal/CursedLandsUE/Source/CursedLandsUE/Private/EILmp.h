#pragma once
// The original multiplayer game on the session layer (game/lmp_mode.gd,
// game/lmp_travel.gd, the LMP half of game/side_quests.gd and game/session.gd,
// game/mp_character.gd). One world a process: a guest that leaves the quest for the
// base runs that base itself and comes back into the host's game by its way to the
// quest (ei::lmp::departure; records/godot-feature-gaps-2026-11-09.md, item 4).
#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIFormats_lmp.h"
#include "EILmp.generated.h"

class AEICoopSessionPlayerController;
class UEICoopFrontend;
class UEIGameDataSubsystem;
class AEIPlayGameMode;
class AEIUnit;
class UEISaveGame;
struct FEISavedUnit;
struct FEIUnitSpawn;
namespace ei { class Database; class ResArchive; }

UCLASS()
class CURSEDLANDSUE_API UEILmpSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	static UEILmpSubsystem* Get(const UObject* Context);
	virtual void Deinitialize() override;
	// LmpMode.available / unavailable_reason.
	bool Available(FString* Why = nullptr) const;
	// GH-308 (the mod driver's report): the sum of a numeric field over a table of the multiplayer database and a
	// textslmp.res entry, read as a network game on the original's multiplayer maps reads them; the game's own
	// database is put back.
	bool ReadNetworkData(const std::string& Table, const std::string& Field, const std::string& Text, double& Sum, ei::Bytes& Read, FString& Error);
	// Session._rpc_lmp: the multiplayer database and maps on this process.
	bool Enter(FString& Error);
	void Leave();
	bool Active() const {return bActive;}
	// The multiplayer database is the one in use (CoopDb's "#lmp").
	bool DataOn() const {return bDataOn;}
	// MpCharPanel: the screens read the multiplayer database's rows.
	bool UseCharacterData(bool bOn, FString* Error = nullptr);

	const TArray<FString>& Bases() const;
	ei::lmp::BaseConfig ConfigFor(const FString& Base) const;
	mutable FString BaseChoice = TEXT("bz1mpg");
	FString BaseTitle(const FString& Base) const;
	FString QuestTitle(const FString& Quest) const;
	ei::lmp::Cycle Cycle;
	FString KnownQuest, LastBase, LastSaid;

	// Host.
	bool BeginGame(const FString& Base, FString& Error);
	bool CharactersReady(UWorld* World, FString& OutMissing) const;
	void WorldReady(AEIPlayGameMode& Mode);
	void PublishTo(AEICoopSessionPlayerController* Controller) const;
	FString Route(const FString& Target) const;
	bool BriefingDone(const UObject* Context, const FString& VarName);
	bool QuestFinished(const UObject* Context, const FString& Quest);
	void BeforeLeaving(AEIPlayGameMode& Mode);
	// The saved departure, including death tolls and bodies, before a world change is accepted.
	// Live heroes and purses are committed by BeforeLeaving only after dispatch succeeds.
	void PrepareDeparture(AEIPlayGameMode& Mode, UEISaveGame& Snapshot) const;
	FString QuestForMob(const UObject* Context, const FString& Mob) const;
	FString BriefingTitle(const UObject* Context, const FString& Id) const;
	void TickFrame(UWorld* World);
	void Tick(UWorld* World, float DeltaSeconds);
	// LmpTravel.ensure_world / _drop_world (AUD-039769e): the zones held headless beside the session's world, by
	// zone id, stepped with it; its players' parties play there. GitHub #314 stage 2: also the campaign's base a
	// guest visits alone, rebuilt from its stored state (Stored) with its story frozen; such a world is stored again
	// when it is released with bPersist, and before every release of all held worlds (a whole-session move).
	UWorld* EnsureHeldWorld(const FString& Zone, FString& Error, UEISaveGame* Stored = nullptr, bool bFrozen = false);
	UWorld* HeldWorld(const FString& Zone) const;
	void ReleaseHeldWorld(const FString& Zone, bool bPersist = false);
	// The release after this frame's held steps: a held world is never destroyed inside its own tick (a party
	// leaving it decides that from within).
	void ReleaseHeldWorldLater(const FString& Zone, bool bPersist);
	void ReleaseHeldWorlds();
	void SendParties(AEIPlayGameMode& Mode);
	// Session._mp_send(idx): one player's party, the host's own (Owner 0) to its file, a guest's to its client.
	// net_status._set_trading sends it whenever a player's trader screen opens or closes (the original's messages 4
	// and 5), and the host sends every party before it leaves to the menu (GitHub #277).
	void SendParty(AEIPlayGameMode& Mode, int64 Owner);
	void PayAll(AEIPlayGameMode& Mode, int32 Money, float Experience);

	// Network characters, kept by this client: <profile>/mp/<n>.mp.
	struct FFile {FString File;ei::lmp::Character C;};
	TArray<FFile> Characters() const;
	FString NewFileName() const;
	bool SaveCharacter(const FString& File, const ei::lmp::Character& C) const;
	void DeleteCharacter(const FString& File);
	void SelectCharacter(const FString& File);
	FString SelectedFile() const;
	bool SelectedCharacter(ei::lmp::Character& Out) const;
	TArray<FString> Faces(bool bFemale) const;
	TArray<FString> Voices(bool bFemale) const;
	bool NewCharacter(const FString& Prototype, ei::lmp::Character& Out) const;
	FString Title(const ei::lmp::Character& C) const;
	static FString ToJson(const ei::lmp::Character& C);
	static bool FromJson(const FString& Text, ei::lmp::Character& Out);
	// The bag kept in the character file (GitHub #123): a live bag into it, sorted; and back.
	static void ReadBag(const TMap<FString, int32>& Bag, ei::lmp::Character& C);
	static TMap<FString, int32> BagOf(const ei::lmp::Character& C);
	bool MakeRecord(const ei::lmp::Character& C, FEISavedUnit& Out, FString& Error) const;
	void ReadRecord(const FEISavedUnit& Saved, int32 Money, ei::lmp::Character& C) const;

	// Session._rpc_mp_char, _ensure_lmp_hero: a guest's character arrives first,
	// its hero is deployed when the session admits it.
	void ReceiveCharacter(AEICoopSessionPlayerController* From, const FString& Json);
	bool TakeGuestRecord(AEICoopSessionPlayerController* Controller, int64 Owner, FEISavedUnit& Out);
	void ReceiveParty(const FString& Json);
	void ReceiveState(const FString& Base, const FString& Quest);
	// The host's own hero (_deploy_parties).
	bool ShapeHero(FEIUnitSpawn& Hero, const FEISavedUnit* Saved) const;
	void HeroSpawned(AEIPlayGameMode& Mode, AEIUnit& Unit, bool bArrival);
	// A network guest's money: its own purse in the session (UEICoopSessionSubsystem::LiveMoney), the
	// one its orders, loot and death use; this table only without a hosting session.
	int32& GuestPurse(int64 Owner);
	int32 PurseOf(int64 Owner) const;
	// LmpTravel._detach_party(player, true): a guest's party leaving a world that stays (its own exit back to
	// a base of its own, or out of a quest held for it): its swaps are cancelled and a fallen hero rises at the
	// LMP toll, its body and finds left behind (Session._lmp_respawn). False when the body could not be left.
	bool DetachParty(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero);
	// PAR-81ec90a: a player's hero whose death clip is over (CUnitServer::RunTick 0x552300 -> the player's
	// OnLeaderDied 0x66f480, network branch) is tolled at once and gets up whole at the zone's first exit, its body
	// with the lost money and finds lying where it fell; the same for the host's hero and every guest's. False when
	// the unit is no player's hero (a companion stays down, as CompanionDied leaves it).
	bool LeaderDied(AEIPlayGameMode& Mode, AEIUnit& Hero);
	int32 LeaderRespawns = 0;
	// Session._lmp_respawn: bodies stay in the zone a dead hero leaves; the body's money
	// goes back to its owner's purse; a looter must be that owner (Session.lootable).
	int32 BodiesLeft = 0, BodiesLooted = 0;

	int32 QuestsTaken = 0, QuestsCompleted = 0, Tolls = 0, PartiesSent = 0, PartiesSaved = 0;
	// Hand-in payees: paid now (connected guests) and held for a guest at its own base (AUD-13463fe).
	int32 HandInsPaid = 0, HandInsHeld = 0;
	int32 LastHandInShare = -1, LastHandInWhole = -1;  // PAR-94b7f79: the last hand-in's gold, each player's and in all
	float LastHandInExpShare = -1.0f, LastHandInExpWhole = -1.0f;  // and its experience

	// LmpTravel's separate worlds (ei::lmp::departure). Away: this process runs the base of a
	// guest that left the host's quest; the host's address and password take it back.
	struct FAway {FString Address, Password, Base, Quest;};
	bool IsAway() const {return Away.IsSet();}
	const FAway* AwayInfo() const {return Away.GetPtrOrNull();}
	// The host's own party leaving for To (already routed): refused, everyone, or back to the host.
	ei::lmp::Departure HostDeparture(const AEIPlayGameMode& Mode, const FString& To) const;
	// ei::lmp::departure's Independent: a guest's exit from the base into the quest (AUD-039769e).
	bool GuestGoesAlone(const AEIPlayGameMode& Mode, const FString& Target) const;
	bool GuestReturnsToBase(const AEIPlayGameMode& Mode, const FString& Target) const;
	// Send the character record before the guest starts its own base.
	bool GuestDeparts(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero);
	// Client: the host sent this guest to the base; the frontend starts it here.
	void ReceiveAway(const FString& Base, const FString& Quest);
	// The disconnecting guest left for its own base (once per departure).
	bool TakeDeparted(int64 Owner);
	// The away base's way to the quest: the character saved, the host's game joined again.
	void Rejoin(AEIPlayGameMode& Mode);
	void CompleteRejoin();
	UEISaveGame* TakePrivateBaseSnapshot();
	int32 AwaySent = 0, AwayBegun = 0, Rejoins = 0, PrivateBaseRestores = 0, HostLeavesRefused = 0;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEILmpDepartureProjectionTest;
	friend class FEICoopNetworkXpTest;
	friend class FEILmpBagKeptTest;
	friend class FEICoopGuestQuestItemsTest;
	friend class FEILmpFieldPurseTest;
	friend class FEICoopGuestFollowersTest;
	friend class FEILmpSeatRecordTest;  // CursedLands.Coop.Lmp.SeatRecordKeepsSwapEscrow (CL-400)
	friend class FEICoopTravelRefusalTest;
	friend class FEICoopOneQuickRuleTest;  // CL-994
	friend class FEILmpSharedClockTest;
	friend class FEILmpLeaveExitTest;  // CursedLands.Coop.Exits.LeaveExitOneRule
	friend class FEIScriptQuestRestockTest;  // CursedLands.Campaign.Script.QuestCompleteNeedsARecord (AUD-6b99c85)
	friend class FEICoopHeldVarsTest;  // CursedLands.Coop.Lmp.HeldSharesVariables (CL-402)
	friend class FEICoopHeldGameplayTest;  // CursedLands.Coop.Lmp.HeldGameplayContext (an LMP departure)
	friend class FEILmpPlayerFogTest;  // CursedLands.Campaign.Fog.LmpNoticedWithinRelevance (PAR-943bd1d)
	friend class FEILmpGuestDebtTest;  // CursedLands.Coop.Lmp.GuestExperienceDebtIsBounded (PAR-dcc24e4)
	friend class FEILmpHandInPayeesTest;  // CursedLands.Coop.Lmp.HandInPaysConnectedPlayersOnly (AUD-13463fe)
#endif
	TOptional<FAway> Away;
	UPROPERTY(Transient) TObjectPtr<UEISaveGame> PrivateBaseSnapshot;
	bool SaveHostCharacter(AEIPlayGameMode& Mode);
	TSet<int64> AtPrivateBase;
	// Hand-in rewards for a guest away at its own base, put on the character it brings back (AUD-13463fe).
	TMap<int64, ei::lmp::HandInCredit> BaseCredits;
	// Guests sent to a base of their own: their disconnect takes the hero out of this world.
	TSet<int64> Departed;
	TMap<FString, UWorld*> HeldWorlds;  // rooted by EILmpWorlds::Create until released
	TSet<FString> StoredWorlds;  // the held worlds rebuilt from the campaign's stored state (GitHub #314)
	TMap<FString, bool> PendingReleases;  // ReleaseHeldWorldLater: zone -> persist
	bool RespawnForDeparture(AEIPlayGameMode& Mode, AEIUnit& Unit, int32& Money, int64 Owner,
		TMap<FString, int32>* Bag, bool bWorldStays);
	void Apply(const UObject* Context, const std::vector<ei::lmp::VarOp>& Ops);
	void Say(const UObject* Context, const TCHAR* What, const FString& Quest);
	void Publish(const UObject* Context);
	ei::lmp::QuestScript ScriptOf(const UObject* Context, const std::string& Quest) const;
	std::vector<ei::lmp::QuestZone> QuestZones(const UObject* Context) const;
	bool SwapData(bool bOn, FString& Error);
	FString Directory() const;
	bool bActive = false, bWorldBegun = false, bDataOn = false, bCharacterData = false;
	std::shared_ptr<ei::Database> LmpDatabase, MainDatabase;
	std::shared_ptr<ei::ResArchive> TextsLmp;
	std::string MergedMapBytes;
	ei::lmp::Character HostCharacter;
	FString HostFile;
	TMap<TWeakObjectPtr<AEICoopSessionPlayerController>, FString> Waiting;
	TMap<int64, ei::lmp::Character> GuestCharacters;
	TMap<int64, int32> Purses;
	float Resend = 60;
	// The screen draws every frame; files and archives are read once.
	mutable TArray<FFile> CachedFiles;
	mutable TMap<FString, FString> CachedTitles;
	mutable TArray<FString> BaseIds;
	mutable std::map<std::string, ei::lmp::BaseConfig> BaseConfigs;
	mutable uint64 BaseGeneration = 0, BaseRevision = 0, BaseOptions = 0;
	mutable FString CachedSelected;
	mutable bool bFilesCached = false, bSelectedCached = false, bAvailableKnown = false, bAvailable = false;
	mutable FString AvailableWhy;
	// The game data the availability and the multiplayer database, texts and map were read from
	// (UEIGameDataSubsystem::DataGeneration): another folder drops them (AUD-f293775).
	mutable uint64 AvailableGeneration = 0;
	uint64 DataGeneration = 0;
	uint64 ModsRevision = 0;  // EIMods::MountRevision the multiplayer database and texts were read under (GH-308)
	void FollowData(const UEIGameDataSubsystem& Data);
	friend class FEILmpDataFollowsTheFolderTest;  // CursedLands.Lmp.DataFollowsTheFolder
};

// The messages the session has no channel for. A component, so the session's
// controller needs only its one line.
UCLASS(ClassGroup = EI)
class UEILmpLink : public UActorComponent
{
	GENERATED_BODY()
public:
	UEILmpLink();
	virtual void BeginPlay() override;
	UFUNCTION(Server, Reliable) void ServerCharacter(const FString& Json);
	UFUNCTION(Client, Reliable) void ClientParty(const FString& Json);
	UFUNCTION(Client, Reliable) void ClientState(const FString& Base, const FString& Quest);
	// The guest left the quest for the base: it runs that base itself (after its ClientParty).
	UFUNCTION(Client, Reliable) void ClientAway(const FString& Base, const FString& Quest);
};

namespace EILmp
{
bool Active(const UObject* Context);
// LmpMode.exit_var.
std::string ExitVar(const UObject* Context, const std::string& To);
// Session._exit_is_open: exit N of this zone leads somewhere and its variable is not 1, or it is one of
// the LiA Portal cellar's two return passages (story_compat.gd portal_cellar_return_open).
bool ExitOpen(const UObject* Context, const ei::daylight::Zone& Zone, int32 N);
// A tagged move or a steering corridor also admits a visiting hero's own return (GH-314).
// This does not open the story gate for the party, objectives or another unit.
bool MovementExitOpen(const UObject* Context, const ei::daylight::Zone& Zone, int32 N);
// Mode.Party is the save roster. A remote hero is deployed separately and its hired heroes can be
// in that roster. The exit belongs to the player who currently commands them.
TArray<const class AEIUnit*> ExitParty(const AEIPlayGameMode& Mode, int64 Owner, const AEIUnit* Primary = nullptr);
// _party_exit: the open exit every living hero of this party stands in (in a village its first member alone, as in
// _village_exit_check), or -1 (CL-341: the host's exit tick and
// the guests' alone-exit check ask it the same way).
int32 PartyExit(const UObject* Context, const ei::daylight::Zone& Zone, const TArray<const class AEIUnit*>& Party);
// CL-391: Session "leave_exit" (session.gd), one rule for the host's yes (AEIPlayerController::SeatLeaveAnswered) and a
// guest's order (UEICoopSessionSubsystem::GuestLeaveExit). Outside LMP only the host leads (leave_player()). In LMP no
// travel may be pending, exit N must still be open and, while any of the player's heroes lives, they must all still
// stand in it (_party_exit); a fallen party may finish the box it got before death.
// GH-314 (owner, Q-85): an ordinary whole-party trip waits while a player's hero lies fallen with the revive option on
// (UEICoopSessionSubsystem::FallenHoldsTrip). One rule for the host's exits (TickExits) and the shared leave rule;
// bTell tells every seat why the exit does not lead.
bool TripHeldByFallen(const AEIPlayGameMode& Mode, bool bTell);
// GitHub #314 stage 2 (owner, Q-86): the party's trip also waits while a guest is away at the base on its own
// (ei::lmp::Owners::split); bTell names the player on every seat. TripHeld asks both, as every exit does.
bool TripHeldBySplit(const AEIPlayGameMode& Mode, bool bTell);
bool TripHeld(const AEIPlayGameMode& Mode, bool bTell);
bool LeaveExitAllowed(const AEIPlayGameMode& Mode, const ei::daylight::Zone& Zone, int32 Exit, int64 Leader,
	const TArray<const class AEIUnit*>& Party);
// The whole session goes through exit N with its leader (LeaveToZone). A guest's lead is told on the host's screen
// (remake text, not in the original or Godot); the host chose its own lead, so that has no notice.
void LeaveWithEveryone(AEIPlayGameMode& Mode, const ei::daylight::Zone& Zone, int32 Exit, int64 Leader);
// NetStatus: the players list's place, "On Base" in a base (textslmp lmp_status_base).
FString PlaceLine(const UEICoopFrontend* Frontend, const FString& InZone);
// GitHub #311: the authority's world (the host's, or a guest's own base) gives a story NPC whose character a player
// plays the race's plain face (ei::lmp::plainStoryFace), and its own face back when nobody plays it. The guests see
// it through the unit's view (Appearance::skin). Returns the units changed.
int32 PlainStoryFaces(UWorld* World);
}
