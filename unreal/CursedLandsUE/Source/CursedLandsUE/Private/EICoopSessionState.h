#pragma once
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionPlayerController.h"
#include "Engine/NetConnection.h"
#include "EIFormats_coop_world_lease.h"
#include "UObject/ObjectKey.h"
#include "EIFormats_netmenu.h"
#include "EISaveGame.h"
#include "EICoopGuestTypes.h"
#include "EICoopGuest.h"
#include "EIFormats_coopguest.h"
#include "EIFormats_coop_snapshots.h"
#include "EIFormats_lmp.h"
class ULocalPlayer;
class AEIUnit;
struct FEICoopSessionGameplayState;
// A world's identity across a level change. An object index alone can return for
// the next world once the old one is collected: the key counts the object itself.
inline uint64 EICoopWorldKey(const UWorld* World)
{
    if(!World)return 0;
    static TMap<FObjectKey,uint64> Keys;static uint64 Next=1;
    uint64& Value=Keys.FindOrAdd(FObjectKey(World));if(!Value)Value=Next++;
    return Value;
}
// A guest's entry on the host: its own purse, the save's story it brought and
// what it was last told (CoopProgress's joiner entry).
struct FEICoopSessionGuest
{
    bool bOwnPurse=false;
    int32 Money=0;
    TMap<FString,int32> Bag;
    // A new controller (a zone change, a return) counts its orders anew and has no copy yet.
    TWeakObjectPtr<AEICoopSessionPlayerController> LastController;
    TMap<FString,float> MercVars;  // the player's own b.merc* / amerc_* (vm.gd set_pvar), over the shared ones
    int64 LastOrder=0;
    int64 DealSequence=0;bool bDealDone=false;FString DealOp;TArray<FString> DealMade;  // the last camp deal's settlement
    uint32 LastPackage=0;
    EICoopGuest::FViewProducer ViewProducer;
    ei::coop::LatestStateWindow ViewWindow;
    int32 OpenShop=0,ToldExit=-1;
    bool bTrading=false;  // NetStatus._trading: the guest's trader screen is open
    ei::lmp::PlayerExit LmpExit;
    // GitHub #314 stage 2: the entrance (exit number) of the host's zone this guest left by for the base, where it
    // comes back.
    int32 SoloTripEntrance = 0;
    // Session notices about this guest's own zone change (NoticeAll's Traveller), sent right after its next baseline
    // start, which clears its field log.
    TArray<FString> AfterBaseline;
    // CoopGuestRoles' row: the role played (empty: the player's own hero), the own hero and
    // purse waiting for it, the roles' records and whether this player shares the campaign's bag.
    FString RoleParty;
    FEISavedUnit NormalHero;
    int32 NormalMoney=0;
    TMap<FString,int32> NormalBag;
    bool bNormalOwnPurse=false;
    TMap<FString,FEISavedUnit> RoleRecords;
    TMap<FString,int32> RoleMoney;
    TMap<FString,TMap<FString,int32>> RoleBags;
    TMap<FString,float> SentVars;
    // CoopProgress: the joiner's own story, its credits and the package count.
    TMap<FString,float> Vars,Credits;
    TSet<FString> Visited,CreditedZones;
    // The player's name (the save's key), its own quest items and those credited (0: used up), and
    // the zones it shared as they were left (coop_progress.gd credits.quest_items / credits.zones).
    FString Name;
    TMap<FString,int32> QuestItems,CreditedQuestItems;
    TMap<FString,TArray<uint8>> CreditedZoneStates;
    TMap<FString,FString> SideQuests,CreditedSideQuests;
    ei::coopguest::Joiner Joiner;
    FString Tally;
    int64 Sequence=0;
    uint8 GodMode = 0;
    // coop_checkpoint.gd: the host's story and world at this tally's last complete package; a shared
    // resume makes every later package replace the guest's story (Checkpoint.adopt replace_checkpoint).
    FString CheckpointHost,CheckpointWorld;
    bool bReplaceCheckpoint=false;
};
// PAR-aad2ff0: whether a guest is a CoopProgress joiner, one that takes the host's progress packages and whose
// receipt the host's leave waits for: a player on its own purse in the co-op campaign. An LMP player is never one
// (session.gd: "CoopProgress is the co-op campaign's"; its network character goes by Lmp->SendParties), though its
// purse is its own (AdoptLmpPurse). Before, its frontend answered every package "not saved" and the host's leave
// always failed with "Co-op progress could not be saved (2)".
inline bool TakesProgressPackages(const FEICoopSessionGuest& G, bool bLmp)
{
    return !bLmp && (G.RoleParty.IsEmpty() ? G.bOwnPurse : G.bNormalOwnPurse);
}
struct FEICoopSessionPeerRef
{
    TWeakObjectPtr<AEICoopSessionPlayerController> Controller;
    TWeakObjectPtr<UNetConnection> Transport;
    ei::cooprost::Connection Handle;
    int64 TravelOffer=0;
    bool bTravelLeader=false;
    ei::cooprost::Owner Owner;
    TUniquePtr<ei::coopv4::PeerFence> Delivery;
    // NetInput belongs to this connection. The peer holds it only between independent zones.
    ei::coop::Authority::TravelInput TravelInput;
    uint64 LastSent=0;
    double PendingSince=0;
    double LastRosterAt=0;
    double FetchUntil=0;  // GH-307: an unadmitted peer fetching the host's packages is kept until then
    // Session._send_world_state: the world epoch whose story events this peer was given at its
    // activation, and the movie serial it was sent (EICoopBroadcast.cpp ReplayStoryEvents).
    uint64 StoryEpoch=0;
    TArray<FEICoopGuestEvent> ResumedSpells;  // for a guest already playing, once its current baseline is up
    int64 MovieSeen=-1;
    FString CharacterPrototype;
    FGuid ResumeKey;
    TSharedPtr<FEICoopGuestBring> Brought;
    // GH-316: this guest's answer to the save's hero offers (ei::coopguest::HeroClaim), the row it continues and when
    // the offers went (-1: not sent).
    uint8 HeroClaim=0;
    FString ClaimedKey;
    double HeroOffersAt=-1;
    bool bHeroOffered=false;
    bool Admitted=false,Closing=false;
    ei::netmenu::PlayerNotice Departure=ei::netmenu::PlayerNotice::Left;  // KickPlayer's reason, for the others' notice
};
struct FEICoopSessionAuthority
{
    EICoopGuest::FWorldViewProducer WorldViewProducer;
    using FPeer=FEICoopSessionPeerRef;
    using FGuest=FEICoopSessionGuest;
    TSharedPtr<FEICoopSessionGameplayState> Gameplay;
    // LmpTravel.contexts and owners (AUD-039769e): the zones held headless beside World, by zone id, and where
    // each player's party is. A player not in Owners plays in World. A held zone's state is installed as Gameplay
    // while its world runs (FEICoopGameplayScope), as Godot's _with_context installs a world's session fields.
    TMap<FString,TSharedPtr<FEICoopSessionGameplayState>> HeldGameplay;
    ei::lmp::Owners LmpOwners;
    // Baselines are numbered across every context: a peer moved to another zone's context must get a newer one
    // than its last (ei::coopgame::Baseline::begin refuses an older number in the same epoch).
    int64 NextBaseline=1,SerialHigh=0;  // SerialHigh: the latest serial any context published (its guests' views only advance)
    TWeakObjectPtr<UWorld> World;
    TWeakObjectPtr<APlayerController> Host;
    FEICoopManifest Manifest;
    TUniquePtr<ei::cooprost::Kernel> Roster;
    ei::coopv4::State HostProjection;
    TArray<TUniquePtr<FPeer>> Peers;
    std::map<int64,std::string> KnownLabels;
    // The durable roster label backs permissions and survives a controller replacement.
    // The host's current display name is read separately by OwnerLabelOf.
    TOptional<FString> FindLabel(int64 Owner) const
    {
        const auto It = KnownLabels.find(Owner);
        if (It == KnownLabels.end()) return {};
        return FString(UTF8_TO_TCHAR(It->second.c_str()));
    }
    FString KnownLabel(int64 Owner) const
    {
        return FindLabel(Owner).Get(FString());
    }
    TFunction<bool(UWorld*,const ei::cooprost::Document&,FString&)> GameplayStart;
    uint64 NextConnection=1,Epoch=1,Revision=1;
    int32 Capacity=0;
    bool Started=false,Starting=false;
    ei::coopworld::Lease WorldLease;
    TWeakObjectPtr<UWorld> SourceWorld;
    FString TargetPackage,WorldToken,WorldError;
    double WorldStartDeadline=0;
    uint64 WorldTransaction=0,SourceWorldId=0;
    bool SourceSeamlessTravel=false;
    struct FControllerTransfer {
        uint64 Connection=0;
        TWeakObjectPtr<UNetConnection> Transport;
        TWeakObjectPtr<ULocalPlayer> Local;
        uint64 Epoch=0;
    };
    TMap<uint64,FControllerTransfer> Transfers;
    uint64 NextTransfer=1;
    // The Multiplayer screen's session (EICoopSessionRules.cpp).
    FString StartSlot;
    bool bNewCampaignWorld=true;
    TMap<int64,FEISavedUnit> CarriedHeroes;
    // PAR-f187efa: the owners whose carried record is a trip's (CarryGuestHeroes, DepartIndependent): it arrives by
    // the host party's rule (EICoopSessionCharacter::DeployArrival). A saved, brought or LMP-sent record does not.
    TSet<int64> ArrivingHeroes;
    TMap<int64,FEISavedUnit> CheckpointBodies; // host body state survives personal-source rebase
    // CL-556: the zone of the host save those bodies came from (empty for a travel save or one naming no zone): only
    // there does a guest's hero stand where the save had it.
    FString CheckpointZone;
    ei::netmenu::Permissions Permissions;
    TSet<FString> BannedNames,BannedAddresses;
    double NextScaling=0;
    int32 ScaledPlayers=0;
    // A guest's screens: entries by owner, the purse standing in the game state
    // (-1 the campaign's), whose lines go where, the timers (EICoopGuestHost.cpp).
    TMap<int64,FEICoopSessionGuest> Guests;
    // Session._track: the running movie and conversation as broadcast, for a peer activated later.
    FEICoopGuestEvent TrackedMovie,TrackedDialog;
    bool bTrackedMovie=false,bTrackedDialog=false;
    int64 NextTravelOffer=0;
    FEICoopGuestEvent OpenRoute;
    int32 StoryReplays=0;
    int32 CampaignMoney=0;
    TMap<FString,int32> CampaignBag;
    int64 ActivePurse=-1,MessageOwner=-1;
    // Offers and unresolved refunds belong to this authority, including while
    // its world lease is being handed over. They never cross a new session.
    struct FSwapRefund {int64 Owner; ei::swap::Offer Offer;};
    ei::swap::Table SwapOffers;
    TArray<FSwapRefund> SwapRefunds;
    double NextGuestTick=0,NextProgress=0;
    TArray<TPair<TWeakObjectPtr<AEIUnit>,double>> Respawns;
    TArray<TWeakObjectPtr<AEIUnit>> DeferredCheckpointDeaths;
    // GitHub #314 stage 2 (owner Q-97): a guest whose hero fell at the base on its own trip, and when it is carried
    // back to the party, fallen (ReturnFallenGuests).
    TMap<int64,double> FallenReturns;
    double CheckpointDeathDeadline=0;
    FString ZoneNow;
    bool bRolesRead=false;
    FString RolesParty;
    int32 RoleSwaps=0;
    TMap<FString,float> LastHostVars;
    // The campaign's quest items at the last check (CoopProgress._qi_last), and the host save's
    // guests not connected now, by key (they rejoin with these).
    TMap<FString,int32> LastQuestItems;
    TMap<FString,FString> LastSideQuests;
    int32 GuestsRebased=0;
    // Joins into the running world that share the host's story from there (_admit_new_origin, _matches_checkpoint).
    int32 GuestsAdmittedShared=0;
    // Returning players resumed at the host's checkpoint (Checkpoint.eligible / adopt).
    int32 GuestsSharedResumes=0;
    // The last join's admission inputs, for reports.
    FString LastJoinWeighed,LastResumeWeighed;
    // The largest progress package sent, in bytes.
    int32 ProgressBytesMax=0;
    TMap<FString,FEISavedCoopGuest> SavedGuests;
    // GH-316: every guest hero of the loaded save (the joiners' offers) and the player holding each (restored to it
    // at the load, or taken by its claim).
    std::vector<ei::coopguest::SavedHero> SavedHeroRows;
    TMap<FString,int64> HeroHolders;
    // Whose hero this session's zones name by a guest key (UEICoopSessionSubsystem::TakeSpellName, CL-993).
    TMap<FString,int64> SpellNames;
    bool bLobbyHeroRowsRead=false;
    int32 HeroClaims=0,HeroClaimsRefused=0;
    // Followers' players (session.gd's controller of a hired companion or tamed pet), by companion number and pet id.
    TMap<int32,int64> MercOwners;
    TMap<FGuid,int64> PetOwners;
    TMap<FGuid,int64> ScriptControlOwners;
    int32 FollowersAssigned=0,FollowerGrants=0,FollowersLent=0;
    int32 GuestsRestored=0,GuestsResumed=0,ProgressParts=0;
    bool bGuestLoad=false;  // CoopProgress._loading: the next zone entry follows a load
    int32 OrdersSeen=0,OrdersRefused=0,ViewsSent=0,LootCopies=0,NoWayLines=0,RevivesOrdered=0,Respawned=0,PackagesSent=0,LmpExitsTaken=0,LmpOwnDepartures=0,GuestRecharges=0,GuestBagSteps=0,OrderPathsSent=0,GuestLevers=0,GuestThefts=0,CompanionOrders=0;
};
// Godot's lmp_travel.gd _with_context: one context is the session's Gameplay for the scope, the previous one after.
struct FEICoopGameplayScope
{
    FEICoopSessionAuthority& A;
    TSharedPtr<FEICoopSessionGameplayState> Saved;
    FEICoopGameplayScope(FEICoopSessionAuthority& In,const TSharedPtr<FEICoopSessionGameplayState>& Context):A(In),Saved(In.Gameplay){A.Gameplay=Context;}
    // A guest can commit travel for the entire party. TravelWorld retires
    // this context on acceptance. Never reinstall it on return from the RPC.
    ~FEICoopGameplayScope(){if(A.Gameplay)A.Gameplay=Saved;}
    FEICoopGameplayScope(const FEICoopGameplayScope&)=delete;
    FEICoopGameplayScope& operator=(const FEICoopGameplayScope&)=delete;
};
// LmpTravel.command / loaded: a player's orders, views and acknowledgements are for the context its party is in
// (AUD-039769e); a player not placed elsewhere plays in the session's world.
inline TSharedPtr<FEICoopSessionGameplayState> EICoopOwnerContext(FEICoopSessionAuthority& A, int64 Owner)
{
    if (A.LmpOwners.has(Owner))
        if (auto Held = A.HeldGameplay.FindRef(UTF8_TO_TCHAR(A.LmpOwners.zoneOf(Owner).c_str()))) return Held;
    return A.Gameplay;
}
