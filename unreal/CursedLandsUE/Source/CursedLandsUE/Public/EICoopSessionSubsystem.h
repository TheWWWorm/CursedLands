#pragma once
#include "CoreMinimal.h"
#include "EIFormats_coop_departure.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Containers/Ticker.h"
#include "EICoopTypes.h"
#include "EICoopSessionGameplayTypes.h"
#include "EICoopGuestTypes.h"
#include "EIFormats_coop.h"
#include "EIFormats_coopguest.h"
#include "EIFormats_netmenu.h"
#include "EIFormats_unit_view.h"
#include "Engine/EngineBaseTypes.h"
#include "EIFormats_coop_roster.h"
#include "EIFormats_coop_v4.h"
#include "EIFormats_playerswap.h"
#include "EICoopSessionSubsystem.generated.h"
struct FEIQuickFacts;
enum class EEIAckDelivery : uint8;

namespace ei::daylight { struct Zone; }
class AEICoopSessionPlayerController;
class APlayerController;
class AController;
class AEIUnit;
class ULocalPlayer;
struct FEICoopSessionAuthority;
class AGameModeBase;class AEIPlayGameMode;class AEICoopSessionPlayGameMode;
enum class EEICoopSessionWorldPhase:uint8 {Lobby,Loading,Loaded,Failed};
// Mods (GH-307): the host's gameplay packages or their options differ; the guest is sent the host's setup.
enum class EEICoopSessionReply:uint8 {Accepted,WaitingForHost,Protocol,Compatibility,Unauthenticated,Capacity,InvalidName,InvalidRoster,NotReady,NoGameplayBackend,Banned,Password,Mods};
// A player's name above their hero (ui/player_names.gd).
struct FEICoopHeroTag {FVector Location=FVector::ZeroVector;FString Name;int32 Seat=0;};
// Persistent authoritative lobby/transport foundation. This is separate from
// the working protocol3 gameplay bridge; it exposes no normal-menu controls.
UCLASS()
class CURSEDLANDSUE_API UEICoopSessionSubsystem : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    virtual void Deinitialize() override;
    static UEICoopSessionSubsystem* Get(const UObject* Context);
    bool SetLocalIdentity(ULocalPlayer* Local,const FString& Name);
    FString LocalIdentity(const ULocalPlayer* Local) const;
    // Trusted server projection only, never an RPC or legacy-save inference.
    bool ConfigureServer(UWorld* World,const FEICoopManifest& Manifest,const ei::cooprost::Document& Roster,int32 Capacity,FString& Error);
    bool BindLocalHost(APlayerController* Controller);
    bool RegisterRemote(AEICoopSessionPlayerController* Controller);
    EEICoopSessionReply Hello(AEICoopSessionPlayerController* Controller,const FEICoopManifest& Manifest,const FString& Name,const FGuid& ResumeKey={});
    // The hello's gates before the mods (protocol, the peer's identity, the edition): Accepted and the peer when passed.
    EEICoopSessionReply Gate(AEICoopSessionPlayerController* Controller,const FEICoopManifest& Manifest,struct FEICoopSessionPeerRef*& Peer);
    // GH-307: a refused guest's fetch: the same gates and bans, then each asked package from the host's mounted gameplay
    // set as an archive (EIMods::PackForGuest); the peer stays unadmitted, kept while it asks (FetchContinues).
    EEICoopSessionReply Fetch(AEICoopSessionPlayerController* Controller,const FEICoopManifest& Manifest,const FString& Name,
        const TArray<FString>& Keys,TArray<TArray<uint8>>& Packages);
    bool FetchContinues(AEICoopSessionPlayerController* Controller);
    // GH-307: the host's mod setup (its manifest's Mods), sent to a guest refused with EEICoopSessionReply::Mods.
    FString HostModsConfig() const;
    bool ChooseCharacter(AEICoopSessionPlayerController* Controller,const FString& CharacterPrototype);
    bool Acknowledge(AEICoopSessionPlayerController* Controller,int64 Epoch,int64 Revision);
    void Disconnect(AController* Controller);
    void ServiceLobby(UWorld* World);
    void ReleaseWorld(UWorld* World);
    bool ReadOwner(const APlayerController* Controller,int64& Owner) const;
    // Game-thread current authority actor grant + authenticated connected endpoint. This is
    // not the separate client B0/normal-input readiness contract. Never infer
    // human ownership from side, roster position, display name or bPlayerUnit.
    bool ReadControlledHuman(const AEIUnit* Unit,int64& HumanOwner,uint64& WorldEpoch,bool* IsHumanHero=nullptr) const;
    int32 Connected() const;
    bool HasPendingCapacity() const;
    bool CanStart(const APlayerController* Controller) const;
    // Future real world preparation must bind this backend before any Start
    // control can be enabled. Callback success is not gameplay acceptance.
    bool BindGameplayStart(UWorld* World,TFunction<bool(UWorld*,const ei::cooprost::Document&,FString&)> Backend);
    bool RequestStart(APlayerController* Controller,FString& Error);
    // Actual new-campaign ServerTravel backend, still no remote gameplay baseline.
    bool BindNewCampaignStart(AGameModeBase* Lobby,int32 Difficulty=0);
    EEICoopSessionWorldPhase WorldPhase() const;
    int64 WorldEpoch() const;
    bool IsRosterAcknowledged(const AEICoopSessionPlayerController* Controller) const;
    const ei::coopv4::State* HostRoster() const;
    // The Multiplayer screen: what the host starts ("" a new game, else a save).
    void SetMenuStart(const FString& Slot);
    // AEIPlayGameMode's level changes while a session runs: every guest travels
    // with the host's world and keeps their hero (Session.leave_zone).
    bool CanTravelWorld(const AEIPlayGameMode* Mode,FString& Error,const FString& Options=FString()) const;
    bool TravelWorld(AEIPlayGameMode* Mode,const FString& Options,FString& Error,TFunction<void()> Accepted={});
    // Chat, players and the host's co-op rules (EICoopSessionRules.cpp).
    void Chat(AEICoopSessionPlayerController* Controller,const FString& Text);
    void HostSay(const FString& Text);
    // Server chat has no player name. The existing -1 sender carries localized notices.
    static constexpr int32 ScriptSender = -2;
    void ScriptSay(const FString& Text);
    void SendCurrentParty(int32 Seat);
    void KickPlayer(int64 Owner,bool bBan);
    void TogglePermission(int64 Owner,int32 Permission);
    int32 PermissionMask(int64 Owner) const;
    bool RetryServerCampaign(AEIPlayGameMode& Mode, struct FEISaveReply* Reply = nullptr);
    // The authority's facts for AEICampaignViewController::FieldQuickRefusal: a player's (Owner, 0 the host), also
    // outside a session, where the one player may save and load.
    static FEIQuickFacts QuickFacts(const UObject* Context, int64 Owner);
    int32 PeerPing(int64 Owner) const;
    bool IsBanned(const FString& Address) const;
    TArray<FEICoopHeroTag> HeroTags(APlayerController* Local) const;
    static bool IssueQuick(AEIPlayGameMode& Mode, uint8 Command, AEICoopSessionPlayerController* Sender = nullptr);
    bool RunGuestCommand(AEICoopSessionPlayerController* Controller,uint8 Command);
    // The guests' heroes in the session's world, or with a zone in that LMP zone held beside it (AUD-039769e).
    TArray<AEIUnit*> GuestHeroes(const FString& HeldZone = FString()) const;
    // Heroes of guests still connected (a disconnected player's hero is kept for its return).
    TArray<AEIUnit*> ConnectedGuestHeroes() const;
    // The owners of those guests (admitted, not closing), hero or not.
    TArray<int64> ConnectedGuestOwners() const;
    int32 PlayingCount() const;
    void AwardNetworkExperience(const AEIPlayGameMode& Mode, float Amount, bool bSharedReward, int64 Recipient = 0, const char* Source = "kill");
    // LMP: a network character's money and finds are its own (Godot keeps them per player), so the
    // purse scope of its orders, loot and death resolves to them, never to the host's.
    void AdoptLmpPurse(int64 Owner,int32 Money);
    // CoopProgress.before_save / before_load: the guests' entries in the host's save, and back from it
    // (connected guests return to the save's moment; the others resume with it when they rejoin).
    void SaveGuestCheckpoints(class UEISaveGame& Save) const;
    void RestoreGuestCheckpoints(const class UEISaveGame& Save);
    // A progress package's next parts to its guest (called from the guest's controller tick).
    void SendProgressParts(AEICoopSessionPlayerController* PC);
    // Smoke: the checkpoint counters (resumed, rebased and restored guests, package parts sent).
    void CheckpointFields(class FJsonObject& Out, const FString& Prefix) const;
    // A guest's own purse where it lives now: the game state while swapped in, else its entry.
    int32* LiveMoney(int64 Owner);
    TMap<FString,int32>* LiveBag(int64 Owner);
    int64 HeroOwner(const AEIUnit* Hero) const;
    int32 GameplayGuestCount() const;
    bool GameplayGuestReady() const;
    bool InitializeGameplay(AEIPlayGameMode* Mode,FString& Error);
    // LmpTravel.ensure_world's authority half (AUD-039769e): the gameplay of a zone held headless (EILmpWorlds)
    // beside the session's world; its world's own ticks run its input and publication under that context.
    bool HoldGameplay(AEIPlayGameMode* Held,FString& Error);
    void ReleaseHeldGameplay(const FString& Zone);
    // LmpTravel.quest_taken (lmp_travel.gd:242-246): a held quest no party is in is dropped, its world and context
    // released, and the taken quest becomes the one a party may go to (CL-402). True when one was dropped.
    bool LmpQuestTaken(const FString& Quest);
    void TickGameplay(AEIPlayGameMode* Mode,float DeltaSeconds);
    void ApplyQueuedGameplay(AEIPlayGameMode* Mode);
    void PumpGameplay(AEIPlayGameMode* Mode,float DeltaSeconds);
    bool GameplayReady() const;
    // Seat primitive: this seat's session gameplay is live - the authority's world is ready, a guest's controller
    // was activated. The host plays through the play mode's own controller, not a session controller (CL-160).
    bool LocalSeatLive() const;
    // CL-139: while the world waits for its guests (HoldWorldForGuests) the host's loading cover stays up; the hold's
    // end lifts it. The host's own activation asks this before ending its cover.
    bool HoldingWorld() const { return HoldTicker.IsValid(); }
    bool bHostCoverHeld = false;
    int32 HeldCoverEnds = 0;
    void QueueGameplay(AEICoopSessionPlayerController* Controller,int64 Sequence,int64 Epoch,const FString& Zone,const ei::coop::Command& Command);
    bool QueueLocalGameplay(AEICoopSessionPlayerController* Controller,const ei::coop::Command& Command);
    bool GameplayAcknowledge(AEICoopSessionPlayerController* Controller,int64 Epoch,int64 Baseline,int64 Roster,int64 Serial);
    const ei::unitview::Record* GameplayView(int64 Entity);
    AActor* GameplaySubject(int64 Entity) const;
    TArray<int64> GameplaySubjects() const;
    bool GameplayHero(int64 Entity) const;
    // A guest's screens and the rules across every player's hero (EICoopGuestHost.cpp).
    void GuestOrder(AEICoopSessionPlayerController* Controller,const FEICoopGuestOrder& Order);
    void GuestViewAcknowledged(AEICoopSessionPlayerController* Controller,int64 Epoch,int64 Serial);
    void GuestBring(AEICoopSessionPlayerController* Controller,const TArray<uint8>& Payload);
    // GH-316: a guest's answer to the save's hero offers.
    void ClaimHero(AEICoopSessionPlayerController* Controller,uint8 Claim,const FString& Key);
    // GH-316: the saved row this peer's deployment reads (its claim, else its name unless another player holds it).
    FString SavedRowKey(const struct FEICoopSessionPeerRef& Peer,const FString& PlayerName) const;
    void BroadcastGuests(const FEICoopGuestEvent& Event,int64 OnlyOwner=-1);
    // spells.gd "magicfx" to every guest (ONE-magicfx): the unit, the code, its seconds and strength, warn and named.
    void BroadcastMagicFx(const AEIUnit& Unit,const FString& Code,float Secs,float K,bool bWarn,bool bNamed);
    void QueueHitFeedback(const AEIUnit& Unit,int32 Number,uint8 Flags,int32 BloodPart=INDEX_NONE,float BloodLoss=0.f,const FString& Impact = FString());
    int64 GuestOwnerOf(const AEIUnit* Unit) const;
    // A guest's hero in a save's spell rows (CL-988): named by its saved entry's key, as the host's party by its own.
    // The key's player, or -1; the hero's player and body in that mode's world (a held zone has its own registry).
    static const TCHAR* const SpellKeyPrefix;  // "guest:"
    int64 SpellKeyOwner(const FString& Key) const;
    FString SpellKeyOf(int64 Owner) const;
    int64 SpellOwnerOf(const class AEIPlayGameMode& Mode, const AEIUnit* Unit) const;
    AEIUnit* SpellHeroOf(const class AEIPlayGameMode& Mode, int64 Owner) const;
    // That hero has no body in Mode's world yet, and a connected player may still bring it there: its own player, or
    // for a saved hero nobody took up yet any guest that has no hero here.
    bool SpellHeroComes(const class AEIPlayGameMode& Mode, const FString& Key) const;
    // A new hero plays under the name of a saved one that was not taken up: the next save keeps only the new one.
    bool SpellKeyReplaced(const FString& Key) const;
    // From here on this player's hero writes the rows of its name: a zone left in this session names that one, whoever
    // took up the saved hero of the name. Call it once the rows waiting in the hero's world are resolved.
    void TakeSpellName(int64 Owner);
    // Spells that started again in the session's world after a guest was sent its running ones (ReplayStoryEvents).
    void ShowResumedSpells(const UWorld* World, const TArray<struct FEISavedSpell>& Rows, const TArray<const AEIUnit*>& Units);
    // A player left: what waited for its hero alone goes on without it, in every world of the session.
    void ResumeWaitingSpells();
    // Followers (session.gd _merc_owner, spells.gd tame): a companion or pet is the player's who hired or tamed it,
    // -1 for the host's. Its commander is that player while it is connected; else the host commands it (lent).
    int64 FollowerOwnerOf(const AEIUnit* Unit) const;
    // The persistent owner of a registered hero or follower. An absent guest keeps its hire
    // while the host gives orders. For the active controller use EICoopCommand::Commander.
    int64 PartyOwnerOf(const AEIUnit* Unit) const;
    // On a headless campaign the first connected player still in the shared
    // world gives the story party its orders. Its save belongs to the world.
    int64 CampaignLeader() const;
    int64 FollowerCommanderOf(const AEIUnit* Unit) const;
    int64 MercOwner(int32 N) const;
    bool OwnerPresent(int64 Owner) const;
    uint8 GuestGodMode(int64 Owner) const;
    bool SetGuestGodMode(int64 Owner, uint8 Value);
    void AssignFollower(AEIUnit& Unit, int64 Owner);
    void ReleaseMerc(int32 N);
    void ReleaseScriptControl(AEIUnit& Unit);
    TArray<AEIUnit*> FollowersOf(int64 Owner) const;
    // vm.gd recalc_merc_briefings per player: a guest's own merc variables over the shared ones.
    float MercVar(int64 Owner, const std::string& Key, float Shared) const;
    void SetMercVar(int64 Owner, const std::string& Key, float Value);
    void OverlayMercVars(int64 Owner, std::vector<std::pair<std::string, float>>& Vars) const;
    int64 EntityOf(const AEIUnit* Unit) const;
    void HeroFell(AEIPlayGameMode& Mode,AEIUnit* Unit);
    bool CampaignTravelHasSurvivor(const AEIPlayGameMode& Mode) const;
    void ProjectHostRespawn(const AEIUnit& Unit, UEISaveGame& Snapshot, int32 PartyRow) const;
    void RespawnHero(AEIPlayGameMode& Mode,AEIUnit& Unit,bool bPlaceBesideSurvivor=true);
    // An accepted trip: each guest hero's record for the destination, a connected player's fallen hero raised first.
    void CarryGuestHeroes(AEIPlayGameMode& Mode);
    // Session._enter_zone, for the host's party and the guests' heroes alike: a fallen hero, not a mercenary or a
    // pet, of a player who is here (the host, or a connected guest) rises before a trip and pays its toll.
    bool RisesForTrip(const AEIUnit& Unit) const;
    // GH-314 (owner, Q-85): with the revive option on, an ordinary whole-party trip (an exit) waits while a player's
    // hero lies fallen, a hero RisesForTrip would raise: the first such hero, or none. Story moves, respawns and the
    // game-over paths are not ordinary trips; the multiplayer maps keep their zone-change respawn (revive is off there).
    const AEIUnit* FallenHoldsTrip(const AEIPlayGameMode& Mode) const;
    // GitHub #314 stage 2 (owner, Q-86, Q-93): outside LMP a guest's own round trip to the allod's base village and
    // back (ei::coopguest::soloTrip), the rule GuestLeaveExit and both exit ticks ask. ExitTarget is where the exit
    // leads; bExitOpen is the host's ExitOpen for it.
    struct FGuestExit
    {
        bool bLeads = false;
        ei::coopguest::SoloTrip Trip = ei::coopguest::SoloTrip::None;
    };
    FGuestExit GuestExit(const AEIPlayGameMode& Mode, int64 Owner, const AEIUnit* Hero, const FString& ExitTarget, bool bExitOpen) const;
    ei::coopguest::SoloTrip SoloTripAt(const AEIPlayGameMode& Mode,int64 Owner,const AEIUnit* Hero,const FString& ExitTarget,bool bExitOpen) const;
    // Whether a guest's own hero leads out of an exit of the zone it is in (Mode): in a multiplayer map an open exit,
    // in the campaign only its own trip (SoloTripAt). The one answer for its exit ticks, its click and its stars.
    bool GuestLeadsExit(const AEIPlayGameMode& Mode,int64 Owner,const AEIUnit* Hero,const FString& ExitTarget,bool bExitOpen) const;
    bool GuestLeadsExit(const AEIPlayGameMode& Mode,const ei::daylight::Zone& Zone,int64 Owner,const AEIUnit* Hero,int32 Exit) const;
    // The line under a guest's leave box for its trip to the base while it has companions (owner Q-97): they stay
    // with the party, still its own, until it comes back. Empty for any other exit.
    FString SoloTripNote(const AEIPlayGameMode& Mode,int64 Owner,const AEIUnit* Hero,const FString& ExitTarget,bool bExitOpen) const;
    // The first player away at the base on its own while the party is split, or "" (never in LMP, whose quest
    // trips are its own rule).
    FString AwayAtBase() const;
    // Owner Q-97: a guest's hero fallen in the base it visits alone (Mode, a held zone) is carried back to the party
    // as it lies: no rising and no toll on the way; the party's own death and respawn rules take it there (HeroFell
    // at its deployment). True when the fall was such a one (AEIPlayGameMode::HeroDied then does nothing else).
    bool HeldHeroFell(AEIPlayGameMode& Mode, AEIUnit* Unit);
    // The carrying back, once each fallen guest's moment on the ground (FallenReturnDelay) is over.
    void ReturnFallenGuests(double Now);
    static constexpr double FallenReturnDelay = 2.0;
    // A session notice on the host's screen and every admitted guest's (NetStatus notices: joined, gone, a held trip).
    // Traveller: a guest whose own trip the line tells (GitHub #314 stage 2); its copy waits for its next baseline,
    // whose start clears its field log. Any restored history must precede the new notice.
    void NoticeAll(const FString& Line, int64 Traveller = 0);
    // INDEX_NONE addresses everyone. A trade targets just the owner named by its result.
    void NoticePlayers(const FString& Line, int64 Recipient, int64 Traveller = 0);
    void DeliverNotice(AEICoopSessionPlayerController& Peer, const FString& Line) const;
    void NoticeBlockedExit(int64 Recipient);
    // SmileFaces.unit / party (remake option smile_faces, PAR-b83b28f): the host's seat in World and every guest show
    // Unit's smile, or with no unit the party of Player (-1 every player's), through the shared FieldSeatSmile*.
    void SmileAll(UWorld* World, const AEIUnit* Unit, int64 Player = -1);
    void ShowGameOverToGuests(const FString& TitleKey,const FString& TextKey);
    // CL-143: a counted hero lives again after a party-wipe defeat (a revive); the guests' notices go.
    bool DefeatHasSurvivor(const AEIPlayGameMode& Mode) const;
    // A player's money and bag as its view shows them (CL-146): its own purse, the host's live one, or the
    // stored campaign purse, always with the campaign's quest items, which belong to no purse (session.gd sends
    // quest_items to every peer and replaces only money and items with a private purse).
    void GuestViewPurse(int64 Owner, int32& Money, TMap<FString, int32>& Bag) const;
    void DismissGameOverForGuests();
    void GuestTravelOpened(const FString& Edge,const TArray<struct FEITravelOption>& Options,const TArray<FString>& StartZones);
    void GuestTravelClosed();
    // True when the current order belongs to a guest. AddOwnerMessage then leaves the line off the host's log.
    bool RouteGuestMessage(const FString& Text, const FLinearColor& Color);
    void GuestQuestNote(const FString& Label,const FString& Quest,int32 Objective,int32 SoundPriority=0,bool bBird=false);
    // vm.gd "say": a field line spoken on every peer (AUD-3ff485e).
    void GuestSay(const class AEIUnit& Who,const FString& Id,bool bBlock);
    void GuestRemark(const class AEIUnit& Speaker, int32 Code, const TSet<int64>& Audience);
    void SendGuestOrderMarks(int64 Owner, AEIUnit* Unit, const FVector& At, int32 MarkMode, float Reach, const FString& Spell = FString(),
        bool bSpellOnUnit = false);
    // A guest's party speaks only on its owner's machine. A missing recipient cannot redirect it to the host.
    EEIAckDelivery RouteGuestAck(const class AEIUnit& Unit, int32 Code, int32 Said, int64 Context);
    int32 GuestAcksSent=0;
    // Deliver the find to the seats using its purse. Leave the local receipt (possibly empty) for the host.
    void RouteGuestReceived(FEICoopGuestEvent& Receipt);
    bool TakeQuestItemToCampaign(const FString& Id,int32 Count);
    // Briefings._rewards take_items: from the campaign's quest list while a guest's purse stands in the game state.
    bool TakeQuestItemFromCampaign(const FString& Id,int32 Count);
    // CL-393: CampaignState's bag (its quest items, the lever keys): the game state's, or the campaign's store while
    // a guest's purse stands in it (SwapPurse). Null with no hosted session.
    const TMap<FString,int32>* CampaignBagNow() const;
    // The bag containing this player's quest items. Only story campaigns share their keys.
    const TMap<FString,int32>* QuestBagNow(int64 Owner);
    // Session._recharge_items: each present player's own bag, as the game state's (Steps of 55 ms).
    void RechargeGuestBags(int32 Steps);
    // CampaignState.fix_items for the players: their live heroes, records and own bags. The items repaired.
    int32 FixGuestItems();
    FString OwnerLabelOf(int64 Owner) const;
    // The roster seat of a session owner (0: the host, or none); HasSeat: a seated player now.
    int32 SeatOfOwner(int64 Owner) const;
    bool HasSeat(int32 Seat) const;
    int64 OwnerOfSeat(int32 Seat) const;  // -1 when absent
    void SendAllProgress();
    // CoopProgress.before_save / flush: settle the credits and send every guest its package now (AUD-521413c).
    void FlushGuestProgress(bool bLeaving);
    void GuestFields(class FJsonObject& Json) const;
    static FString CopyText(const UObject* Context,const FEICoopGuestEvent& Event);
    // PlayerSwap and NetStatus on the host (EIPlayerSwap.cpp): a player's swap command
    // (Order::Swap; the host's own is owner 0), the offers, each player's purse key
    // and state line, refreshed every second and sent to every guest.
    void SwapCommand(int64 Owner,int32 Sub,int64 Arg,const TArray<FString>& Items,int64 Money);
    void SetTrading(int64 Owner,bool bOn);
    int32 GuestOpenShop(int64 Owner) const;  // the shop the host holds open for that guest (0: none), for the pair driver
    void CancelSwaps();
    void CancelSwapsForDeparture(int64 Owner);
    void PrepareHostLeave(UWorld* World);
    bool RequestHostLeave(UWorld* World);
    bool HostLeavePending() const {return DepartureTicker.IsValid();}
    void DepartureFields(class FJsonObject& Out) const;
    const ei::swap::Table* HostSwapOffers() const;
    bool CancelCampaignPurseSwaps(const AEIPlayGameMode& Mode);
    void AddSwapReturnsToSave(class UEISaveGame& Save) const;
    void AddSwapReturnsToBag(int64 Owner,TMap<FString,int32>& Bag) const;
    // Session._movie_ev / _movie_wait (EICoopBroadcast.h): the movie's serial
    // (-1 none), the players still watching (0 the host), the watchdog.
    int64 MovieSerial=0,MovieActive=-1;
    TSet<int64> MovieWait;
    double MovieDeadline=0;
    FTSTicker::FDelegateHandle MovieTicker;
    TSet<int64> LiveGuests() const;
    // HostMovie: the peers a film was sent to (the rest get it again at their activation).
    void MarkMovieAudience();
    void MovieAck(int64 Owner,int64 Serial);
    void ReleaseMovie(bool bHeldHere);
    void StartMovieWatch();
    // A session entity's unit on the host (the base strip's faces).
    class AEIUnit* EntityUnit(int64 Entity) const;
    void TickStatus(AEIPlayGameMode& Mode,bool bForce=false);
    TMap<int64,int64> SwapKeys;
    TMap<int64,uint8> PlayerStates;
    TMap<int64,int64> HeroEntities;
    int32 SwapCommits=0,SwapNotes=0,StatusSends=0;
    bool bHostTrading=false;
    double NextStatus=0;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopGuestSpellsSurviveLoadTest;
    friend class FEICampaignPhysicalShotSnapshotTest;  // CL-990: the guest's hero's arrows in the same save
    friend class FEICoopSessionFoundationTest;
    friend class FEIPartyDangerPerOwnerTest;  // CursedLands.Campaign.AI.PartyDangerPerOwner (ACC-2457ef6)
    friend class FEICoopDepartureTest;
    friend class FEICoopTravelRefusalTest;
    friend class FEICoopHeldGameplayTest;
    friend class FEICoopSplitGuestBaseTripTest;  // CursedLands.Coop.Split.GuestBaseTrip (GitHub #314)
    friend class FEICoopSplitLoadForgetsAbandonedTest;  // CursedLands.Coop.Split.LoadForgetsAbandonedHeroes (owner Q-97)
    friend class FEICoopNetworkXpTest;
    friend class FEICampaignTravelPreflightTest;
    friend class FEICoopGuestFollowersTest;
    friend class FEIOwnerMessageTest;  // CursedLands.Coop.Session.OwnerLineStaysWithOwner (PAR-158e7c3)
    friend class FEICoopMobScalingTest;
    friend class FEICampaignSceneryRevisitTest;
    friend class FEICoopDefeatReviveTest;
    friend class FEIScriptGuestHeroesTest;
    friend class FEICoopGuestQuestItemsTest;
    friend class FEICoopLeverKeysCampaignBagTest;
    friend class FEILmpSeatRecordTest;
#endif
    friend class AEICoopSessionPlayGameMode;
    friend class FEICoopPurseScope;
    friend struct FEIGuestPurseWorld;  // the economy tests' fixture (EIGuestPurseEconomyTests.cpp)
    friend class FEIFixItemsEveryoneTest;  // CursedLands.Coop.Guest.FixItemsEveryone (AUD-5851451)
    friend class FEIGuestBagRechargeTest;  // CursedLands.Coop.Guest.PrivateBagRecharges (AUD-6b2e8c1)
    friend class FEIGuestBrokenGearTest;  // CursedLands.Coop.Guest.BrokenGearToItsOwnersBag (AUD-3f2792d)
    friend class FEIGuestConstrPartyTest;  // CursedLands.Coop.Guest.ConstructorLimitsOfTheActingPlayer (AUD-fa97d67)
    friend class FEICampaignQuestItemStackTest;  // AUD-213f1a7: SwapPurse
    friend class FEIGuestJoinerQuestCreditTest;  // CursedLands.Coop.Guest.ObjectiveCreditBringsTheHostsQuest (PAR-48a629c)
    friend class FEIGuestDetachedQuestItemTest;  // CursedLands.Coop.Guest.DetachedJoinerGetsNoQuestItem (PAR-e9ba709)
    void TickGuests(AEIPlayGameMode& Mode);
    void GuestController(struct FEICoopSessionGuest& Guest,AEICoopSessionPlayerController* Controller);
    void PublishGuest(struct FEICoopSessionPeerRef& Peer,bool bForce);
    // Session._send_world_state: a late or returning peer gets the running movie and conversation (AUD-3a44861, AUD-3db014b).
    void ReplayStoryEvents(struct FEICoopSessionPeerRef& Peer);
    // Returns true when it sent a delta (at most 256 keys a call).
    bool SendGuestVars(struct FEICoopSessionPeerRef& Peer);
    void SendTravelMap(struct FEICoopSessionPeerRef& Peer, FEICoopGuestEvent& Event);
    void SendGuestProgress(struct FEICoopSessionPeerRef& Peer,bool bForce=false);
    // A guest's unit click: the host's own ApplyClickOrder for that player (CL-346).
    void GuestClick(AEIPlayGameMode& Mode,int64 Owner,AEIUnit& Hero,AEIUnit* Clicked,bool bDouble, const TArray<TWeakObjectPtr<AEIUnit>>& Selection, bool bAdd=false,
        const FVector* Ground=nullptr, class AEILever* Lever=nullptr);
    // Session "use_lever" and "steal": the player's own hero walks to the switch or the victim.
    // unit.gd _send_motion_notice: a guest's move, attack or cast's marks, to that player (order_path).
    void GuestSteal(AEIPlayGameMode& Mode,AEIUnit& Hero,AEIUnit* Victim,bool bRun);
    void GuestTopic(AEIPlayGameMode& Mode,int64 Owner,AEIUnit& Hero,const FString& Var,AEIUnit* Partner);
    void GuestAimedBelt(AEIPlayGameMode& Mode,int64 Owner,AEIUnit& Hero,const FEICoopGuestOrder& Order);
    void GuestClock(AEIPlayGameMode& Mode,int64 Owner,int32 Sector);
    bool SanitizeBrought(FEICoopGuestBring& Bring,const FString& PlayerName) const;
    void ApplyBring(struct FEICoopSessionPeerRef& Peer,int64 Owner,const FString& PlayerName);
    // CL-234: a returning player that brings no save of its own takes up the class hero the host's save kept.
    void AdoptSavedClassHero(int64 Owner,const FString& Key,const FString& PlayerName,bool bBrought);
    // Sends this peer the save's hero offers once; false while its first deployment waits for the answer.
    bool OfferSavedHeroes(struct FEICoopSessionPeerRef& Peer,double Now);
    void SendHeroOffers(struct FEICoopSessionPeerRef& Peer,bool bRefused);
    void OfferLobbyHeroes(struct FEICoopSessionPeerRef& Peer);
    void CheckAloneExits(AEIPlayGameMode& Mode);
    void SyncGuestRoles(AEIPlayGameMode& Mode);
    bool ReplaceGuestHero(struct FEICoopSessionPeerRef& Peer,AEIPlayGameMode& Mode,int64 Owner,const FEISavedUnit& Record);
    void CheckLmpExits(AEIPlayGameMode& Mode);
    // LmpTravel.check_exits for one player at Exit (-1 none): the box or the leave; true once it left.
    bool StepGuestExit(AEIPlayGameMode& Mode,int64 Owner,AEIUnit* Unit,int32 Exit,bool bAuto,bool bBusy);
    void ArmGuestExit(int64 Owner,const ei::coop::Command& Command);
    void GuestLeaveExit(AEIPlayGameMode& Mode,int64 Owner,AEIUnit& Hero,int32 Exit);
    // LmpTravel.request/_perform (AUD-039769e): only this player's party leaves the session's world for Target,
    // held headless beside it; the host and the others play on. False leaves everything as it was.
    bool DepartIndependent(AEIPlayGameMode& Mode,int64 Owner,AEIUnit& Hero,const FString& Target,int32 Entrance);
    void GuestZoneEntered(AEIPlayGameMode& Mode);
    void CreditGuests(AEIPlayGameMode& Mode);
    bool StoryMatches(const struct FEICoopSessionGuest& Guest) const;
    // CoopProgress.on_hello for a join into the running world: the joiner's in_sync, clean and present.
    bool JoinRunningWorld(struct FEICoopSessionGuest& Guest, const struct FEICoopGuestBring& Sent);
    int64 PurseKey(int64 Owner) const;
    bool GuestSharing() const;
    void SwapPurse(int64 Key);
    void ShareFound(int64 Finder,int64 FoundIn,const TArray<FString>& Items,int32 Money);
    bool PrepareGameplayPeer(AEICoopSessionPlayerController* Controller,FString& Error);
    void RebaselineGameplay();
    bool SyncGameplayEntities(AEIPlayGameMode& Mode);
    bool CanBeginWorldChange(UWorld* Source,const FString& Options,FString& Error) const;
    bool BeginWorldChange(UWorld* Source,const FString& Options,bool bNewCampaign,FString& Error);
    bool SourceTravelActive() const;
    void RemovePeer(int32 Index,bool bReplaced=false);
    // RemovePeer's part in the gameplay: the connection out of every context that feeds the player, the session's
    // world's and the held zone its party is in (a guest at the base on its own, GitHub #314 stage 2); its hero stays.
    void ReleasePeerGameplay(uint64 Handle,int64 Human);
    void RetireAuthority(bool bWorldLost = false);
    void ResetSwapPresentation();
    bool RefundSessionSwaps(TOptional<int64> Departing = {});
    bool ResolveSwapRefunds();
    void PublishSwapChanges();
    void AddSwapReturnsForPurse(const ei::swap::PurseId& Purse,TMap<FString,int32>& Bag,bool bCurrentPurse=true) const;
#if WITH_DEV_AUTOMATION_TESTS
    TFunction<bool(UWorld*,const FString&)> WorldTravelOverride;
#endif
    void ApplyMobScaling(AEIPlayGameMode& Mode);
    void HoldWorldForGuests(AEIPlayGameMode& Mode);
    bool TickWorldHold(float DeltaSeconds);
    struct FDeparturePeer {TWeakObjectPtr<AEICoopSessionPlayerController> Controller;uint64 Id=0;int64 Sequence=0;};
    TArray<FDeparturePeer> DeparturePeers;
    ei::coop::Departure Departure;
    TWeakObjectPtr<UWorld> DepartureWorld;
    bool bDepartureWasPaused=false;
    int32 DeparturesCompleted=0,DeparturesFailed=0,DepartureExpected=0,DepartureSaved=0;
    int64 DepartureFinalSequence=0;
    FTSTicker::FDelegateHandle DepartureTicker;
    bool TickHostDeparture(float DeltaSeconds);
    void CancelHostDeparture();
    FTSTicker::FDelegateHandle HoldTicker;
    double HoldDeadline=0,HoldStart=0;
    void AnnouncePlayer(const FString& Name,ei::netmenu::PlayerNotice Notice);
    void BroadcastChat(int32 Seat,const FString& Name,const FString& Text);
    ei::netmenu::ChatBudget ChatFlood;  // NetStatus._relay's per-sender flood limit
    void FailGameplay(const FString& Error);
    bool StartNewCampaign(UWorld* Source,int32 Difficulty,FString& Error);
    bool AdoptNewCampaignWorld(UWorld* Target,const FString& Token,FString& Error);
    bool CompleteNewCampaignWorld(AEIPlayGameMode* Mode,FString& Error);
    uint64 CaptureTravelController(APlayerController* Previous);
    bool RestoreTravelController(uint64 Ticket,APlayerController* Current);
    bool ResetRosterForWorld(UWorld* Target);
    void AbortWorldStart(UWorld* FailingWorld,const FString& Error);
    void TravelFailed(UWorld* World,ETravelFailure::Type Kind,const FString& Error);
    FDelegateHandle TravelFailureHandle;
    TSharedPtr<FEICoopSessionAuthority> Authority;
    TWeakObjectPtr<ULocalPlayer> IdentityPlayer;
    FString PendingLocalName,MenuStartSlot;
    bool PublishRoster(TUniquePtr<ei::cooprost::Kernel> Candidate={});
    void SendRoster(AEICoopSessionPlayerController* Controller,bool Baseline);
};
