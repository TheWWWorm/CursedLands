#pragma once
#include "CoreMinimal.h"
#include "EICoopPlayerController.h"
#include "EICoopSessionGameplayTypes.h"
#include "EICoopGuestTypes.h"
#include "EIFormats_coopguest.h"
#include "EIFormats_enemybars.h"
#include "EIFormats_coop_gameplay.h"
#include "EICoopTypes.h"
#include "EIFormats_coop_v4.h"
#include "EIFormats_playerswap.h"
#include "EIFormats_controls.h"
#include "EIFormats_coop_outbound.h"
#include "EIFormats_coop_snapshots.h"
#include "EIPlayerController.h"
#include <memory>
#include "EICoopSessionPlayerController.generated.h"
namespace ei { class Database; }
struct FEIControlGuideFrame;
class AEIMissile;
class AEIParticles;
class AEIGroundMarks;
// Real authenticated V4 endpoint. Default sessions remain roster-only; the
// explicit gameplay capability enables presentation only after map/B0/ACK.
UCLASS()
class CURSEDLANDSUE_API AEICoopSessionPlayerController : public AEICoopPlayerController
{
    GENERATED_BODY()
public:
    AEICoopSessionPlayerController();
    virtual void BeginPlay() override;
    virtual void PreClientTravel(const FString& PendingURL, ETravelType TravelType, bool bIsSeamlessTravel) override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual ASpectatorPawn* SpawnSpectatorPawn() override {return nullptr;}
    int64 LastGuestOrder() const {return GuestSequence;}
    const ei::unitview::Record* GuestPadLeader();
    // Wheel state belongs to the shared field controls.
    bool GuestAimWheelOpen() const {return bAimWheelOpen;}
    // This seat's primitives of the shared field controls (EIFieldSeat.cpp, EICoopGuestKeys.cpp).
    TArray<int64> GuestOwnUnits();
    virtual FEISeatCharacter SeatCharacter(uint64 Unit) const override;  // FieldStripScienceLevel's (CL-472)
    virtual uint64 SeatHeroKey() const override;
    virtual bool SeatClockEnabled() const override { return GuestState.bClockEnabled; }
    virtual int32 SeatClockMask() const override { return GuestState.Permissions; }
    virtual void SeatApplyClock(int32 Sector) override;
    virtual int32 SeatClockDial() const override { return GuestState.Clock; }
    virtual void SeatApplyGait(const TArray<uint64>& Units, int32 Gait) override;
    virtual void SeatApplyAggression(const TArray<uint64>& Units, bool bOn) override;
    // The spell slots' primitives are every co-op controller's (AEICoopPlayerController, CL-461); the village is this seat's.
    // Game.pending_spell on this seat: the picked spell, or the picked belt item's spell (the host's PendingSpell
    // holds both). SeatAimPending sends that choice at a target or the ground (true: sent, or valid on a preview).
    virtual bool SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly) override;
    virtual FString SeatPendingSpell() const override;
    virtual void SeatClearBelt() override { GuestBelt.Reset(); }
    virtual bool SeatVillage() const override;
    virtual bool SeatWorldLoaded() const override;
    virtual void SeatRoster(FEISeatRoster& Out) const override;
    virtual void SeatLeaveAnswered(int32 Exit, bool bYes, bool bAsked) override;
    virtual FEIQuickFacts SeatQuickFacts() const override;
    // CL-379: the guest's Esc menu lives on this controller; the host's published LMP fact is what it knows of the
    // refused boards (Session._may_load: lmp.is_empty(); the host's mode decides, authority); a press runs the one
    // flow. A network game's menu never stops the shared world (GameHUD._open_menu: not multiplayer_game), and a
    // guest never manages the game, so it has no Save / Load screen to build or keep over the signpost.
    virtual bool SeatScreens(struct FEISeatScreens& Out) override;
    // The guest seat's direct control primitives (CL-358, CL-359; EICoopGuestKeys.cpp).
    virtual void SeatStealOn(uint64 Thief, uint64 Unit, AActor* Body, bool bDouble) override;
    virtual bool SeatFieldSession() const override;
    virtual const int64* SeatPersona(uint64 Unit) const override;
    virtual std::vector<int> SeatLeverQuestIds() const override;
    // The guest's parts of the seats' pad forced order, ring opening and ring facts (CL-444, CL-445, CL-446).
    // The guest's parts of the seats' pad pages and world labels (CL-457, CL-458); transport: its bag and camp arrive
    // with the host's records, its seat is always a network game's, its fog and open exits are the authority's.
    virtual bool SeatBagReady() const override { return GuestInventoryReady(); }
    virtual bool SeatNetworkGame() const override { return true; }
    virtual int32 SeatLabelSight(uint64 Unit) const override;
    virtual bool SeatLabelFog() const override { return GuestState.bFog; }
    virtual bool SeatLabelExitOpen(int32 Exit) const override { return GuestState.OpenExits.Contains(Exit); }
    // The host's answer for this guest (GuestLeadsExit): in a multiplayer map its open exits, in the campaign only
    // its trip to the base and back; the party's other exits follow the host (CheckAloneExits: 'no_way').
    virtual bool SeatLeadsExit(int32 Exit) const override { return GuestState.LeadExits.Contains(Exit); }

    UFUNCTION(Server,Reliable) void ServerSessionHello(const FEICoopManifest& Manifest,const FString& Name,const FGuid& ResumeKey);
    UFUNCTION(Client,Reliable) void ClientSessionResumeKey(const FGuid& ResumeKey);
    UFUNCTION(Server,Reliable) void ServerSessionCharacter(const FString& CharacterPrototype);
    UFUNCTION(Server,Reliable) void ServerSessionReady(int64 Epoch,int64 Revision);
    UFUNCTION(Client,Reliable) void ClientSessionRoster(const FEICoopManifest& Manifest,const TArray<uint8>& Encoded);
    UFUNCTION(Client,Reliable) void ClientSessionRefused(uint8 Reason);
    // GH-307: refused for its mods; the host's setup, which the guest words against its own (EIMods::JoinRefusal).
    UFUNCTION(Client,Reliable) void ClientSessionModsRefused(const FString& HostMods);
    // GH-307: a refused guest's fetch of the host's gameplay packages the catalog does not offer (EICoopModFetch.cpp):
    // the hello's gates, then each package as a stored archive, in parts the guest asks for a few at a time.
    UFUNCTION(Server,Reliable) void ServerSessionFetch(const FEICoopManifest& Manifest,const FString& Name,const TArray<FString>& Keys);
    UFUNCTION(Client,Reliable) void ClientSessionFetchInfo(uint8 Reply,const TArray<int64>& Sizes);
    UFUNCTION(Server,Reliable) void ServerSessionFetchPart(int32 Package,int32 Part);
    UFUNCTION(Client,Reliable) void ClientSessionFetchPart(int32 Package,int32 Part,const TArray<uint8>& Bytes);
    void TickSessionFetch();
    bool AskNextFetchPart();
    TArray<TArray<uint8>> FetchPackages;  // the host's archives for this guest; on the guest, as they arrive
    TArray<int64> FetchSizes;
    int32 FetchAskPackage=0,FetchAskPart=0,FetchGotPackage=0,FetchGotPart=0;
    bool bFetchSent=false;
    UFUNCTION(Client,Reliable) void ClientSessionWorldStatus(int64 Epoch,uint8 Phase);
    // Session._rpc_zone_ahead: the zone the host's world change will build, so this guest builds its map meanwhile.
    UFUNCTION(Client,Reliable) void ClientSessionZoneAhead(int64 Epoch,const FString& Zone,const FString& Map,const FString& Mob);
    // Chat and the guest's permitted clock and save commands.
    UFUNCTION(Server,Reliable) void ServerSessionChat(const FString& Text);
    UFUNCTION(Client,Reliable) void ClientSessionChat(int32 Seat,const FString& Name,const FString& Text);
    UFUNCTION(Server,Reliable) void ServerSessionCommand(uint8 Command);
    UFUNCTION(Client,Reliable) void ClientSessionKicked(bool bBanned);
    // Roster/load observation is not a full-world baseline or command grant.
    bool HasGameplayBaseline() const;
    // This seat's session gameplay is live (the host's ActivateLocalGameplay, a guest's activation).
    bool LocalGameplayActive() const { return GameplayActive; }
    FString SessionDisplayName() const {return LocalName;}
    void AcceptServerIdentity(const FString& Name,const FString& Prototype);
    void ActivateLocalGameplay();
    UFUNCTION(Client,Reliable) void CloseGameplay(const FString& Error);
    UFUNCTION(Server,Reliable) void ServerSessionGameplayAck(int64 Epoch,int64 Baseline,int64 Roster,int64 Serial);
    UFUNCTION(Server,Reliable) void ServerSessionGameplayIntent(int64 Sequence,int64 Epoch,const FString& Zone,uint8 Action,int64 Entity,int64 Target,const FString& Spell,const FVector2D& Goal,int32 Aim,bool InPlace,bool Run, bool HasView, const FVector& ViewOffset, const FVector& ViewDirection);
    UFUNCTION(Client,Reliable) void ClientSessionGameplayBegin(const FEICoopManifest& Manifest,const FEICoopSessionBaseline& Header);
    UFUNCTION(Client,Reliable) void ClientSessionGameplayChunk(int64 Epoch,int64 Baseline,const TArray<FEICoopSessionSpawn>& Rows);
    UFUNCTION(Client,Reliable) void ClientSessionGameplayEnd(int64 Epoch,int64 Baseline);
    UFUNCTION(Client,Reliable) void ClientSessionGameplayActive(int64 Epoch,int64 Baseline);
    void ClientSessionGameplayMetadata(int64 Epoch,const TArray<FEICoopSessionView>& Rows);
    void ClientSessionGameplayMetadata_Implementation(int64 Epoch,const TArray<FEICoopSessionView>& Rows);
    // Same-world membership changes do not revoke the baseline or input lease.
    void ClientSessionGameplayEntities(int64 Epoch,int64 Baseline,int64 Serial,const TArray<FEICoopSessionSpawn>& Added,const TArray<int64>& Removed);
    void ClientSessionGameplayEntities_Implementation(int64 Epoch,int64 Baseline,int64 Serial,const TArray<FEICoopSessionSpawn>& Added,const TArray<int64>& Removed);
    UFUNCTION(Client,Reliable) void ClientSessionGameplayProbeStage(int32 Phase,int64 Target,const FVector2D& Goal,const FString& Spell);
    UFUNCTION(Client,Reliable) void ClientSessionGameplayProbeFinished(const FString& Error);
    virtual ei::coophud::Context HUDContext() const override;
    virtual const ei::unitview::Record* HUDView(int64 Entity) override;
    virtual int64 HUDQuickCastTarget(const ei::unitview::Record& Caster) override;
    int64 GuestQuickCastPick(const ei::unitview::Record& Caster);  // the nearest of the caster's QuickCastEnemies
    virtual AActor* HUDSubject(int64 Entity) const override;
    virtual bool HUDPanelDetailsSupported() const override;
    virtual void HUDRequestPanelDetails(int64 Entity) override;
    virtual const FEICoopPanelDetails* HUDPanelDetails(int64 Entity) const override;
    virtual TArray<int64> HUDParty() override;
    virtual TArray<int64> HUDSubjects() const override;
    virtual bool HUDHero(int64 Entity) const override;
    virtual bool HUDShownFace(int64 Entity) override;
    const ei::coopv4::State& ReadSessionRoster() const {return ClientRoster;}
    // A guest's screens (EICoopGuestClient.cpp): orders up, its record and events down.
    UFUNCTION(Server,Reliable) void ServerGuestOrder(const FEICoopGuestOrder& Order);
    UFUNCTION(Server,Reliable) void ServerGuestBring(const TArray<uint8>& Payload);
    // GH-316: the heroes the host's save holds for guests, and this guest's answer (ei::coopguest::HeroClaim). Refused
    // tells the guest its last answer was not taken (the hero was taken meanwhile).
    UFUNCTION(Client,Reliable) void ClientSessionHeroOffers(const TArray<FEICoopHeroOffer>& Offers,bool bRefused);
    UFUNCTION(Server,Reliable) void ServerSessionClaimHero(uint8 Claim,const FString& Key);
    void ClientGuestView(int64 Epoch,int64 Serial,const TArray<uint8>& Payload);
    void ClientGuestView_Implementation(int64 Epoch,int64 Serial,const TArray<uint8>& Payload);
    UFUNCTION(Server,Reliable) void ServerGuestViewAck(int64 Epoch,int64 Serial);
    void ClientGuestEvent(const FEICoopGuestEvent& Event);
    void ClientGuestEvent_Implementation(const FEICoopGuestEvent& Event);
    UFUNCTION(Client,Reliable) void ClientDurableChunk(int64 Epoch,uint8 Lane,int64 Packet,uint8 Kind,int64 Serial,int32 Total,int32 Offset,const TArray<uint8>& Chunk);
    UFUNCTION(Server,Reliable) void ServerDurableAck(int64 Epoch,uint8 Lane,int64 Packet);
    void FlushDurable();
    bool QueueDurable(uint8 Kind,const TArray<uint8>& Payload,bool bReplaceable,bool bBulk=false);
    bool CanQueueBulk() const {return BulkOut.messages()==0;}
    bool BulkAccepted() const {return CanQueueBulk() && BulkCredit.idle();}
    void QueueIntentReceipt(int64 Sequence,int32 Applied,const TArray<uint8>& Rejected);
    void BeginDurableReceive(int64 Epoch);
    ei::coop::OutboundQueue DurableOut;
    ei::coop::OutboundReceive DurableIn;
    ei::coop::DurableWindow DurableCredit;
    ei::coop::ReliableBudget DurableBytes;
    ei::coop::OutboundQueue BulkOut;
    ei::coop::OutboundReceive BulkIn;
    ei::coop::DurableWindow BulkCredit;
    int64 BulkInPacket=0,BulkAckSent=0;
    bool bDurableDeparting=false;
    int64 DurableInEpoch=0,DurableInPacket=0,DurableAckSent=0;
    UFUNCTION(Client,Unreliable) void ClientVisualSnapshot(int64 Epoch,int64 Baseline,uint8 Stream,int64 Serial,int32 Total,int32 Offset,const TArray<uint8>& Chunk);
    // The host's mutable scenery (EICoopGuest::Pack(FEICoopGuestScenery)): levers, added files, moved objects.
    void ApplyGuestScenery(const TArray<uint8>& Payload);
    void ClientGuestVars(const TArray<FString>& Keys,const TArray<float>& Values);
    void ClientGuestVars_Implementation(const TArray<FString>& Keys,const TArray<float>& Values);
    UFUNCTION(Server,Reliable) void ServerGuestProgressSaved(int64 Epoch,int64 Sequence,bool Saved);
    int64 ProgressOutEpoch=0,ProgressOutSequence=0,ProgressSavedSequence=0,ProgressFailedSequence=0;
    UFUNCTION(Client,Reliable) void ClientGuestProgress(const TArray<uint8>& Payload);
    // A package over one part (zone states): in CoopDb-sized parts, a few a tick (EICoopGuestHost.cpp).
    UFUNCTION(Client,Reliable) void ClientGuestProgressPart(int32 Index,int32 Count,const TArray<uint8>& Part);
    bool QueueGuestProgressPart(int32 Index,int32 Count,const TArray<uint8>& Part);
    TArray<TArray<uint8>> ProgressOut;
    TArray<uint8> ProgressIn;
    int32 ProgressOutNext=0,ProgressInNext=0;
    uint32 ProgressOutCrc=0;
    // CoopDb (EICoopDb.cpp): the joiner's table digests up, the host's differing rows down in parts.
    UFUNCTION(Server,Reliable) void ServerSessionDbDigests(bool bLmp,const TArray<uint8>& Digests);
    bool ClientSessionDbRows(int32 Index,int32 Count,const TArray<uint8>& Part);
    void ClientSessionDbRows_Implementation(int32 Index,int32 Count,const TArray<uint8>& Part);
    std::weak_ptr<ei::Database> DbDigestsFor;
    TArray<TArray<uint8>> DbOut;
    TArray<uint8> DbIn;
    int32 DbOutNext=0,DbInNext=0;
    virtual bool SeatReviveEnabled() const override { return GuestState.bRevive; }
    virtual ei::controls::Circle VillageLimit() const override;
    int32 PresentedOrderPaths() const { return GuestOrderPaths; }
    const FEICoopGuestView& GuestRecord() const {return GuestState;}
    int64 GuestCharacterRevision() const {return GuestAppliedRevision;}
    int64 GuestCharacterEpoch() const {return GuestState.TutorialEpoch;}
    const FEICoopGuestView* GuestParty() const {return GuestState.ForParty(ReplicaEpoch(), GuestOwnEntity());}
    const FEICoopGuestView* GuestEnemyBarView() const;
    bool GuestInventoryReady() const;

    void ReceiveGuestTutorial(const FString& Id, int64 Epoch);
    // PlayerSwap / NetStatus as the host last sent them (EIPlayerSwap.cpp).
    ei::swap::Table GuestSwap;
    TMap<int64,int64> GuestSwapKeys,GuestHeroEntities;
    TMap<int64,uint8> GuestStates;
    TMap<int64,int32> GuestPings;  // the host's round trip per player (NetStatus rows)
    // CreditsPanel: the Credits track under a guest's credits (EICoopBroadcast Ending).
    UPROPERTY(Transient) TObjectPtr<class UAudioComponent> GuestCreditsMusic;
    int64 GuestOwnerId=-1;
    bool bGuestTradingSent=false;
    bool SendGuestOrder(FEICoopGuestOrder& Order);
    int64 GuestOwnEntity() const;
    // CL-36: a unit's facts (life, pools, stance, gait, aggression, owner) come from its view alone, as Godot's
    // snapshots; the saved-hero record carries only what has no unit row (gear, belt, skills, experience).
    bool GuestHeroAlive();  // the player's own hero lives (the view's, not the record's bDead)
    int32 GuestEvents=0,GuestLootCopies=0;
    // A guest's field (EICoopGuestScreens.cpp): the belt's target, the dials' orders,
    // the Esc menu and the quests screen.
    const FString& GuestBeltPending() const {return GuestBelt;}
    void GuestToggleJournal();
    int32 GuestBeltAims=0,GuestQuickSent=0;
    int32 ReceivedAcks = 0, GuestAcksRefused = 0;
    int32 GuestAcks() const { return SelectAcks + ReceivedAcks; }
    virtual bool SeatCursorReady() const override;
    // CL-995: the authority's answers for this player in its view (talk, revive) over the base's read, and hostility.
    virtual void SeatUnitDetails(const FEISeatUnitRef& Ref, FEISeatUnit& Out) const override;
    virtual bool SeatHostileTo(uint64 Against, uint64 Unit) const override;
    virtual bool SeatBeltUseNow(uint64 Holder, const FString& Item, int32 Slot, bool bInPlace) override;
    virtual FEISeatBeltChoice SeatBeltIdentity() const override;
    virtual void SeatArmBelt(uint64 Holder, const FString& Item, const FString& Spell, int32 Slot = INDEX_NONE) override;
    bool SessionFailed() const {return Failed;}
    FString GameplayZone() const {return HasGameplayBaseline()?PendingGameplay.Zone:FString();}
    // Trusted local frontend sets this before joining. Diagnostic launchers may
    // set an explicit name flag; no OS username or durable owner is guessed.
    bool SetSessionIdentity(const FString& Name);
    // Explicit local host command for development acceptance and a future
    // normal frontend; never a remote RPC or automatically launched session.
    UFUNCTION(Exec) void StartSessionCampaign();
protected:
    virtual bool IsLegacyCoopLane() const override {return false;}
    // FieldOrderOn's session primitives (CL-338; transport: the order on a unit and the lever go to the authority).
    virtual bool SeatClickOrder(uint64 Unit, const TArray<uint64>& Units, bool bAdd, bool bDouble, const FVector* Ground, class AEILever* Lever) override;
    virtual bool SeatUseLever(class AEILever& Lever, bool bRun, const TArray<uint64>& Units) override;
    virtual bool SeatBeltPicked() const override { return !GuestBelt.IsEmpty(); }  // FieldWorldClick's (CL-494)
    virtual bool HUDAimWheelTookPress() const override {return FieldAimWheelUp() || FieldPressTaken();}

    virtual bool DispatchHUDRequest(const ei::coop::Command& Request) override;
private:
    friend struct FEICoopSessionGameplayProbe;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopExitShownTest;  // GH-314
    friend class FEICoopGuestQuickReasonTest;  // PAR-7727972
    friend class FEICoopGuestTutorialTest;
    friend class FEICoopGuestStateIsolationTest;
    friend class FEICoopWorldRolesTest;
    friend class FEICoopProjectileVisualsTest;
    friend class FEICoopOneAimWheelTest;
    friend class FEICoopOneAimWheelGateTest;
    friend class FEICoopOneSideQuestsTest;
    friend class FEICoopOneUnitFactsTest;
    friend class FEICoopOneDirectStrikeTest;
    friend class FEICoopOneDirectInteractTest;
    friend struct FEICoopOnePadSeats;  // CL-429, CL-431: the guest view's hostility and presentation
    friend struct FCampGuestSeat;  // the guest baseline for camp orders
    friend struct FEICoopOnePageSeats;  // CL-457, CL-458: the guest view's hostility and presentation
    friend class FEICoopOneForcedOnTest;  // CL-333: the guest view's village
    friend class FEICoopOneUnderMenusTest;
    friend class FEICoopOneClockRequestTest;  // CL-355: the guest view's clock facts
    friend class FEICoopOneStripCellsTest;  // CL-472: the guest's hero record
    friend class FEICoopOneBeltTest;
    friend class FEICoopOneFieldPointerTest;
    friend class FEICoopOneMouseLookPointerTest;
    friend class FEICoopOneFieldReadyTest;
    friend class FEICoopOneFieldOpenTest;
    friend class FEICoopOneEscMenuTest;  // CL-379: the guest view's LMP fact
    friend class FEICoopOneControlGuideTest;  // CL-430: the guest's guide primitives
    friend class FEICoopOneDirectFieldGateTest;  // CL-435: the guest view's clock and belt
    friend class FEICoopOneAimWheelUpTest;  // CL-436: HUDAimWheelTookPress
    friend class FEICoopOneDirectHoldTest;  // CL-437
    friend class FEICoopOneDirectCoverTest;  // CL-451: the guest view's clock
    friend class FEICoopOneDirectSwitchTest;  // CL-452
    friend class FEICoopOneDirectKeysTest;  // CL-453: the direct key gate
    friend class FEICoopOneViewKeyTest;  // AUD-2f68cbf
    friend class FEICoopOneAimWheelClickTest;  // CL-454
    friend class FEICoopOneViewSaveTest;  // CL-464: the guest view's clock
    friend class FEICoopOneDirectTakeTest;  // CL-336
    friend class FEICoopOneCancelPressTest;  // CL-334
    friend class FEICoopOneFaceClickTest;  // CL-335
    friend class FEICoopOneWorldClickTest;  // CL-494
    friend class FEICoopOneScreenListTest;  // CL-329
    friend class FEICoopOneClickRefusedTest;  // CL-465
#endif
    TMap<int64,TWeakObjectPtr<AEIMissile>> ProjectileVisuals;  // the level holds them
    int64 ProjectileVisualBaseline=0,ProjectileVisualRevision=0;
    void ApplyProjectileVisuals(const FEICoopGuestEvent& Event);
    void ResetProjectileVisuals();
    int64_t LastHitFeedback=0;
    TWeakObjectPtr<AEIParticles> HitFeedbackParticles;
    void ApplyHitFeedback(const FEICoopGuestEvent& Event);
    void PresentHitFeedback(int64 Entity,int32 Number,uint8 Flags,int32 BloodPart,int32 BloodType,float BloodLoss,float AgeSeconds);
    void ResetHitFeedbackPresentation(bool bKeepGroundMarks = false);
    AEIGroundMarks* EnsureGuestGroundMarks(bool bCreate = true);
    // AEIPlayGameMode::StartPlay's local presentation for the guest's map (EICoopHitFeedbackPresentation.cpp).
    void InstallGuestPresentation();
    int32 GuestPresentationInstalls = 0;
    // The host's water, weather, quest lights and whites, after each view (EICoopHitFeedbackPresentation.cpp).
    void ApplyGuestPresentation();
    void TickGuestPresentation(float DeltaSeconds);
    void ApplyGuestTornadoes(const FEICoopGuestEvent& Event);
    void ApplyGuestStrike(const FEICoopGuestEvent& Event);
    void ApplyGuestSpeech(const FEICoopGuestEvent& Event);
    // The host sends order replies only to their owner. Local selections go through FieldSaySelected.
    void ApplyGuestAck(const FEICoopGuestEvent& Event);
    void ApplyGuestSmile(const FEICoopGuestEvent& Event);
    bool GuestSayAck(int64 Entity, int32 Code, int32 Said, int64 Context = -1);
    void ApplyGuestSpellCue(const FEICoopGuestEvent& Event);
    void ApplyGuestVisionFog(const FEICoopGuestEvent& Event);
    void ApplyGuestEffects(const FEICoopGuestEvent& Event);
    void InstallGuestReplica(int64 Id,AEICoopReplica* Actor);
    void ApplyGuestMagicFx(const FEICoopGuestEvent& Event);
    void ApplyGuestRunningSpells(const FEICoopGuestEvent& Event);
    void ApplyGuestScriptSound(const FEICoopGuestEvent& Event);
    int32 GuestScriptSounds = 0;
    TWeakObjectPtr<AActor> GuestVisionActor;
    double GuestVisionUntil = 0;
    int64 GuestEffectRevision = -1;
    int32 GuestCues = 0, GuestVisionDraws = 0, GuestEffectLedgers = 0;
    TWeakObjectPtr<class AEIRainSnow> GuestRain;
    // The zone's presentation actors and what the replica map was built from: a baseline for another zone (an LMP
    // party's own departure, AUD-039769e) replaces them in the same world.
    TArray<TWeakObjectPtr<AActor>> GuestSceneActors;
    FString ReplicaMapKey, GuestRenderMode;
    int32 ReplicaMapsReplaced = 0;
    TWeakObjectPtr<class AEITornadoes> GuestTornadoes;
    TWeakObjectPtr<class AEIQuestLights> GuestQuestLights;
    TMap<int32, FVector> AppliedWaterLevels;
    int64 GuestTornadoRevision = -1;
    // The scenery stream's revisions this baseline (-1 before its first snapshot).
    int64 SceneryLeverRevision = -1, SceneryObjectRevision = -1;
    bool bGuestQuestMobApplied = false;
    int32 GuestSceneries = 0, GuestStealOrders = 0, GuestMagicFx = 0, GuestRunningSpells = 0;
    void ApplyGuestOrderPath(const FEICoopGuestEvent& Event);
    TMap<int64, TArray<int32>> GuestPausedMarks;
    int32 GuestOrderPaths = 0;
    int32 GuestStrikes = 0, GuestSpeech = 0;
    int64 CorpsePoolRevision=-1;
    void ApplyCorpsePools(const FEICoopGuestEvent& Event);
    struct FGuestTutorialRequest
    {
        int64 Epoch;
        FString Id;
        double Received;
    };
    TArray<FGuestTutorialRequest> PendingTutorials;
    void StageGuestTutorial(const FString& Id, int64 Epoch, double Now);
    TArray<FString> TakeGuestTutorials(int64 Epoch, double Now);
    void FlushGuestTutorials();
    void EnableGameplayPresentation();
    void ApplyGuestView();
    void FlushGuestPanelDetails();
    void ResetGuestPanelDetails();
    ei::coopguest::PanelRequest SentPanelRequest;
    int64 WantedPanelEntity = 0;
    double LastPanelDraw = 0.0, NextPanelRequest = 0.0;
    void GuestCloseScreens();
    void ShowGuestGameOver(const FEICoopGuestEvent& Event);
    bool GuestAimBelt(int64 Target, const FVector* Ground, bool bPreviewOnly);
    void SendGuestNumber(ei::coopguest::Order Kind, int32 Number, bool bFlag, const TArray<uint64>& Units = {});
    void GuestRemoveMenus();
    FString GuestBelt;
    int32 GuestBeltSlot = INDEX_NONE;  // AUD-b4c1ab1: its belt cell
    bool bGuestObjectivesPending=false;
    TSharedPtr<class SEIEscMenu> GuestEsc;
    TSharedPtr<class SWidget> GuestEscFooter;  // EscSignpost's BuildVersion (CL-379)
    TSharedPtr<class SEIMessageBox> GuestBox;
    TSharedPtr<class SEIOptions> GuestOptionsPanel;
    TSharedPtr<class SEIZoneObjectives> GuestObjectiveScreen;
    TSharedPtr<struct FEIFrozenFrame> GuestFrame,GuestObjectiveFrame;
    UPROPERTY(Transient) TObjectPtr<class UTexture2D> GuestSaveloadTexture;
    UPROPERTY(Transient) TObjectPtr<class UTexture2D> GuestScrollTexture;
    UPROPERTY(Transient) TObjectPtr<class AEITravelMap> GuestMap;
    UPROPERTY(Transient) TObjectPtr<class UTexture2D> GuestNoticeTexture;
    TSharedPtr<class SEIDeathNotice> GuestNotice;
    FEICoopGuestView GuestState,PendingView;
    int64 GuestViewEpoch=0,GuestViewSerial=0;
    int64 GuestAppliedRevision=0;
    bool bPendingView=false,bBringSent=false;
    bool bGuestInventoryReady=false;
    int64 GuestSequence=0;
    bool InstallGameplayActors();
    ei::coopgame::Baseline IncomingGameplay;
    FEICoopSessionBaseline PendingGameplay;
    TArray<FEICoopSessionSpawn> PendingRows;
    bool GameplayActive=false;
    // CL-24: a same-world re-baseline (the host's roster changed) keeps drawing the
    // replicas it has until the new rows are installed; orders still wait for it.
    bool bHeldPresentation=false,bBaselineNewWorld=true;
    // CL-1011: the latest HUD order given on the held field, sent once that refresh is active.
    TOptional<ei::coop::Command> HeldOrder;
    bool HasGameplayPresentation() const;
    bool WaitingForParty() const;
public:
    // Replica actors a same-world re-baseline kept instead of rebuilding (the pair driver reads it).
    int32 HeldReplicasReused=0;
    bool HoldingPresentation() const {return bHeldPresentation;}
    bool HoldingOrder() const {return HeldOrder.IsSet();}
    int64 BaselinesInstalled() const;
private:
    FString LocalCharacter;
    FEICoopManifest LocalManifest;
    FString LocalName;
    ei::coopv4::State ClientRoster;
    bool ManifestReady=false,Failed=false;
    double NextHello=0;
    int64 ObservedWorldEpoch=0;
    uint8 ObservedWorldPhase=0;
};
