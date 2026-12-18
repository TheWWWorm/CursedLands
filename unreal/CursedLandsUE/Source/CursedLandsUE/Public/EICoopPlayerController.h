#pragma once
#include "CoreMinimal.h"
#include "EICampaignViewController.h"
#include "EICoopTypes.h"
#include "EIFormats_coop_views.h"
#include "EIFormats_coop_hud.h"
#include "EIFormats_cursor.h"
#include "EIFormats_direct.h"
#include "EIFormats_enemybars.h"
#include "EICoopPlayerController.generated.h"
class AEICoopReplica;
class AEIMapActor;
class ACameraActor;
struct FEICoopClientState; struct FEICoopHudState; struct FEICoopPanelDetails; class FJsonObject;
UCLASS()
class CURSEDLANDSUE_API AEICoopPlayerController : public AEICampaignViewController
{
    GENERATED_BODY()
  public:
    AEICoopPlayerController();
    virtual void BeginPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void SetupInputComponent() override;
    // No claimed owner/player/connection fields: UE authenticates this owning RPC endpoint.
    UFUNCTION(Server, Reliable) void ServerHello(const FEICoopManifest &Manifest);
    UFUNCTION(Server, Reliable) void ServerBaselineReady(int64 Epoch, int64 Serial);
    UFUNCTION(Server, Reliable)
    void ServerIntent(int64 Sequence, int64 Epoch, const FString &Zone, uint8 Action, int64 Entity,
                      const FVector2D &Goal, bool bRun);
    UFUNCTION(Server, Reliable)
    void ServerGroupMove(int64 Sequence, int64 Epoch, const FString& Zone, const TArray<int64>& Actors,
                         const FVector2D& Goal, bool bRun, bool bSwarm, int32 Aim);
    UFUNCTION(Server, Reliable)
    void ServerCombatIntent(int64 Sequence, int64 Epoch, const FString &Zone, uint8 Action, int64 Entity, int64 Target,
                            const FString &Spell, const FVector2D &Goal, int32 Aim, bool bInPlace, bool bRun, bool HasView, const FVector& ViewOffset, const FVector& ViewDirection);
    UFUNCTION(Client, Reliable)
    void ClientCombatStage(int32 Stage, int64 Target, const FString &Spell, float Hp, float Mana);
    UFUNCTION(Server, Reliable)
    void ServerProbeComplete(int64 Epoch, int32 Snapshots, int32 Rejects, int32 StaleSnapshots,
                             int32 NoSimulationViolations);
    UFUNCTION(Client, Reliable)
    void ClientBaseline(const FEICoopManifest &Manifest, int64 Epoch, int64 Serial, int64 OwnedEntity, int64 HostEntity,
                        const FVector2D &Goal, int32 LocalPlayer, const TArray<FEICoopSpawn> &Units);
    UFUNCTION(Client, Reliable) void ClientViewMetadata(int64 Epoch, const TArray<FEICoopViewMetadata>& Units);
    const ei::unitview::Record* ReadView(int64 Entity) const;
    int32 LocalPlayerSlot() const; // legacy V3 domain only; not a V4 connected seat.
    int64 LocalCommandOwner() const;
    int64 ReplicaEpoch() const;
    AActor* PresentationActor(int64 Entity) const;
    TArray<int64> PartyViews() const;
    virtual ei::coophud::Context HUDContext() const;
    virtual const ei::unitview::Record* HUDView(int64 Entity);
    virtual AActor* HUDSubject(int64 Entity) const;
    virtual bool HUDPanelDetailsSupported() const {return false;}
    virtual void HUDRequestPanelDetails(int64 Entity) {}
    virtual const FEICoopPanelDetails* HUDPanelDetails(int64 Entity) const {return nullptr;}
    virtual TArray<int64> HUDParty();
    virtual TArray<int64> HUDSubjects() const;
    int64 HUDUnderCursor() const;
    // game.pick_unit(p, exclude): the shown replica at a screen point whose row this seat may inspect, Skip never picked
    // (CL-459: the caller's skip, FieldPointerPickSkip or the leader; this had always skipped the driven entity).
    int64 HUDUnitAt(float X,float Y,int64 Skip) const;
    int32 HUDExitAim(const FVector& Goal) const;  // an open exit under a ground goal, else -1  // the nearest shown unit whose figure covers that screen point
    bool HUDGround(FVector& Point) const;
    ei::cursor::Kind HUDCursorKind();
    std::optional<ei::coop::Command> HUDCastRequest(int64 Target,const FVector* Ground);
    bool HUDCastAt(int64 Target,const FVector* Ground);  // true: the cast went to the host
    void HUDLeftClick();
    void HUDLeftRelease();
    bool HUDSelectionBox(FVector2D& A,FVector2D& B) const;
    uint64 HUDBoxSelect(const FVector2D& A,const FVector2D& B,bool Add);  // the first own unit inside, or 0
    virtual void FlushPressedKeys() override;
    void HUDStop();
    // Every living selected unit stops (FieldPadAction's B and the local seat's S, CL-503): one stop for the co-op
    // seats (the session guest and the local fixture controller).
    virtual void SeatStopSelection() override;
    virtual void HUDSpell(int32 Slot, bool bNow = false);
    // FieldUseSpell's primitives on every co-op controller (CL-461; the session guest's, which adds its belt and village
    // facts): the caster's record and its spell at a slot, the village's cast gate, whether this player may order the
    // caster, the authority's quick-cast enemy, the cast at once, the picked spell, its cancel and the pick. The pad's
    // spell entries use the slots too (SeatUseSpell).
    virtual void SeatUseSpell(int32 Slot, bool bNow) override { HUDSpell(Slot, bNow); }
    virtual bool SeatSpellSlot(uint64 Caster, int32 Slot, FString& Spell, bool& bUsable, std::vector<ei::unitview::SpellNeed>& Needs) override;
    virtual bool SeatCastAllowed() const override;
    virtual bool SeatMayOrderCaster(uint64 Caster) const override;
    virtual bool SeatSpellHasEnemy(uint64 Caster) const override;
    virtual bool SeatCastNow(uint64 Caster, const FString& Spell, bool bOffensive) override;
    virtual FString SeatArmedSpell() const override;
    virtual void SeatDisarmSpell() override { CancelHUDTarget(); }
    // FieldSpellShortcut's primitives, every co-op seat's (CL-468: the local co-op seat's keys had armed through
    // HUDSpell alone, without the double tap's self-cast): the caster's record, its cast clip, the cast on it.
    virtual bool SeatCasterSpell(uint64 Caster, int32 Slot, FString& Spell) override;
    virtual bool SeatSelfCastState(uint64 Caster, const FString& Spell, bool& bStarted, float& ClipTime, float& ClipLength, bool& bWaiting) override;
    virtual bool SeatCastOnCaster(uint64 Caster) override { return HUDCastAt(int64(Caster), nullptr); }
    virtual void SeatCancelPendingChoice() override { CancelHUDTarget(); }
    virtual void SeatPickSpell(uint64 Caster, const FString& Spell) override;
    // INDEX_NONE for lanes without quick-cast relationship data, zero when no enemy qualifies.
    virtual int64 HUDQuickCastTarget(const ei::unitview::Record& Caster) {return INDEX_NONE;}
    virtual bool HUDHero(int64 Entity) const;
    // Shown in the face strip though another player's (ei::coophud::Subject::hero).
    virtual bool HUDShownFace(int64 Entity) {return HUDHero(Entity);}
    const ei::coophud::Selection& HUDSelection() const;
    // The seat's selected own living units (the direct view's leader comes first): every co-op controller's
    // selection, the session guest's and the local fixture's alike (CL-403).
    virtual void SeatOwnSelectedLiving(TArray<uint64>& Out) const override;
    // Game.my_units().size() on this seat: its party's living units it owns (CL-514: the panel's consider line).
    virtual int32 SeatOwnLiving() const override;
    void RefreshHUD();
    bool SelectHUD(int64 Entity, bool Extend = false);
    // Game's player selection (number keys, clicks, faces, the pad's cycle): SelectHUD, and the unit says
    // "Selected" (ack 0) when it is in the selection afterwards (a modifier click that drops it says nothing).
    bool SelectHUDSaid(int64 Entity, bool Extend = false);
    virtual void HUDSaySelected(int64 Entity) {}
    bool InspectHUD(int64 Entity);
    void ClearInspectHUD();
    bool FollowHUD(int64 Entity);
    void StopFollowHUD();
    // A co-op session's guest binds the field keys through the seats' shared FieldKeyAction instead.
    virtual bool BindsFieldKeys() const {return false;}
    bool ArmHUDSpell(const FString& Spell);
    // Game.pending_spell (the session's seat adds a picked belt item's spell); its cast at a target or the
    // ground (true: sent, or valid on a preview).
    virtual std::string GuestPendingSpell() const { return HUDSelection().pendingSpell(); }
    virtual bool GuestAimPending(int64 Target, const FVector* Ground, bool bPreviewOnly);
    // Game.begin_cast's cancel_touch_target: a picked spell takes over from whatever else was picked.
    virtual void HUDSpellPicked() {}
    virtual void CancelHUDTarget();
    class AEICameraPawn* HUDCameraPawn() const {return HUDCamera;}
    // A pending aim other than a spell's took a click on a unit (a face when bFace).
    virtual bool HUDAimedClick(int64 Target,bool bFace) {return false;}
    bool GuestFollowOn(int64 Target, ei::coop::Action Action = ei::coop::Action::Follow);
    int32 GuestFollowOrders = 0;
    int32 SubmitGroundOrder(const FVector& Center, bool bRun, ei::coop::Action Action = ei::coop::Action::Move, int32 Aim = -1);
    bool SubmitHUD(const ei::coop::Command& Command);
    void HUDFields(FJsonObject& Json) const;
    UFUNCTION(Client, Unreliable) void ClientMotion(int64 Epoch, int64 Serial, const TArray<FEICoopMotion> &Units);
    UFUNCTION(Client, Reliable) void ClientIntentReceipt(int64 Sequence, int32 Applied, const TArray<uint8> &Rejected);
    UFUNCTION(Client, Reliable) void ClientFinished(const FString &Error);
    bool SendOwnedMove(const FVector2D &Goal, bool bRun);
    bool SendOwnedAttack(int64 Target, int32 Aim = -1, bool bRun = false);
    bool SendOwnedCast(const FString &Spell, int64 Target, const FVector2D &Goal, bool bInPlace = false);
    bool SendOwnedStop();

  protected:
    virtual bool HUDFieldBlocked() const {return false;}
    // The mouse's field clicks and cursor: HUDFieldBlocked, except that the open journal does not hold them (the
    // host's FieldInputBlocked; GameHUD.blocks_input). The journal's own panel takes its clicks (ClickJournal).
    virtual bool HUDClicksBlocked() const {return HUDFieldBlocked();}
    virtual bool HUDVillage() const {return false;}
    // A unit's facts for ei::cursor::field (its replica's and the authority's: hostile, talkable, revivable) and the
    // seat's lever and exit tests; false: no field cursor yet (Default).
    virtual bool HUDCursorFacts(int64 Target, ei::cursor::FieldHover& F, ei::cursor::FieldProbes& P) {return false;}
    // Game.pending_target's test on a unit or a ground point: the armed belt item's, else the armed spell's.
    void HUDPendingCursorFacts(int64 Target, const FVector* Ground, ei::cursor::FieldProbes& P);
    // FieldCursorKind's guest primitives (CL-365, EICoopHudInput.cpp) and FieldWikiPointerContext's (CL-364, EIWikiFlow.cpp).
    virtual bool SeatCursorCovered() const override;
    // FieldClickRefused's guest primitive (CL-465): its screens and panels over the field (HUDClicksBlocked).
    virtual bool SeatClicksCovered() const override {return HUDClicksBlocked();}
    // FieldFaceClick's guest primitives (CL-335): Follow and a picked belt item (HUDAimedClick) or spell (HUDCastAt) on
    // the face, the camera on its replica, the direct view's watch, the HUD selection.
    virtual bool SeatPortraitArmed() const override;
    virtual void SeatCastPortrait(uint64 Unit, AActor* Body) override;
    virtual bool SeatFollowFace(uint64 Unit, AActor* Body) override { return FollowHUD(int64(Unit)); }
    virtual void SeatSelectFace(uint64 Unit, AActor* Body) override { SelectHUD(int64(Unit)); }
    virtual bool SeatFieldGestureActive() const override;
    virtual bool SeatCursorFace(float X, float Y, int32 W, int32 H, FEISeatCursorFace& Face) override;
    virtual bool SeatCursorFacts(ei::cursor::FieldHover& F, ei::cursor::FieldProbes& P) override;
    virtual bool SeatWikiPointer(float& X, float& Y) const override {return HUDPointer(X, Y);}
    virtual FString SeatWikiCreature() override;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopOneFieldCursorTest;
#endif
    virtual TOptional<bool> HUDBeltAimValid(int64 Target,const FVector* Ground) {return {};}
    virtual bool IsLegacyCoopLane() const {return true;}
    // FieldOrderOn's primitives this lane shares (CL-338): its view's facts, its pointer's ground, the ground move and
    // the village walk requests, the HUD selection.
    // CL-995: a record as this seat reads it (the shared Field* code decides from it), its keys and first selection.
    virtual void SeatUnits(TArray<uint64>& Out) const override;
    virtual bool SeatUnit(uint64 Unit, FEISeatUnit& Out) const override;
    virtual uint64 SeatFirstSelected() const override;
    virtual uint64 SeatUnitAtScreen(const FVector2D& At, uint64 Skip) const override;
    virtual bool SeatPointerGround(FVector& Out) override { return HUDGround(Out); }
    virtual bool SeatGroundMove(const FVector& To, bool bRun) override;
    virtual void SeatVillageMove(uint64 Leader, const FVector& Goal, bool bRun) override;
    virtual bool SeatSelectClicked(uint64 Unit, AActor* Body, bool bAdd) override;
    virtual void SeatSaySelected(uint64 Unit, AActor* Body) override { HUDSaySelected(int64(Unit)); }
    // FieldWorldClick's primitives this lane shares (CL-494): its gesture's double click, its view of the unit under
    // the pointer, Follow's request, the picked belt item's or spell's use (HUDAimedClick, HUDCastAt) and the frame.
    virtual bool SeatClickDouble() override;
    virtual void SeatFieldUnit(FEIForcedTarget& Out) const override;
    virtual void SeatFollowClick(const FEIForcedTarget& On) override { GuestFollowOn(int64(On.Unit)); }
    virtual void SeatFollowLeader(uint64 Leader) override { GuestFollowOn(int64(Leader), ei::coop::Action::FormationFollow); }
    virtual void SeatCastClick(const FEIForcedTarget& On, const FVector* Ground) override;
    virtual bool SeatBoxSelect(const FVector2D& A, const FVector2D& B, bool bAdd, uint64& First, AActor*& FirstBody) override
    {
        First = HUDBoxSelect(A, B, bAdd);
        FirstBody = First ? HUDSubject(int64(First)) : nullptr;
        return First != 0;
    }
public:
    // The field cursor for a unit with no pointer state (ei::cursor::field), as the probes ask it.
    ei::cursor::Kind HUDContextCursor(int64 Target);
    // EIKeymap.set_bindings for a guest: Options' saved keys take effect at once.
    void ApplyGuestKeyBindings();
    int32 GuestKeyBindingsApplied = 0;
protected:
    virtual bool HUDAcceptsDead() const {return false;}
    // Game._click's forced orders, the aimed strike and its wheel (a guest's: EICoopGuestAim.cpp); the click the wheel
    // takes is every seat's FieldClickRefused (CL-465); the click itself is every seat's FieldWorldClick (CL-494).
    // HUDForcedCursor: the attack pointer for a held or armed forced attack. HUDDirectAim: a direct strike's part.
    virtual bool HUDForcedCursor() const {return IsInputKeyDown(EKeys::LeftControl) || IsInputKeyDown(EKeys::RightControl);}
    virtual int32 HUDDirectAim() const {return -1;}
    // The wheel is up, or closed this frame on this press (the host's TickAimWheel: "that press does nothing else").
    virtual bool HUDAimWheelTookPress() const {return FieldAimWheelUp();}  // every seat's wheel (CL-436)
    virtual void HUDEscape() {CancelHUDTarget();}
    void SendGroupMove(int64 Sequence, int64 Epoch, const FString& Zone, const ei::coop::Command& Request);
    virtual bool DispatchHUDRequest(const ei::coop::Command& Request);
    void TickHUD(float DeltaSeconds);
    // DirectControl for a guest (session.gd direct_control / direct_look / direct_move / direct_attack): the view
    // key cycles tactical, third and first person on the owned replica; the direct keys steer it and the mouse
    // turns it through DirectMove intents (renewed within the host's 500 ms), the attack key strikes ahead.
    void TickGuestDirect(float DeltaSeconds);
    // Back to the tactical view: FieldDirectRelease (the kept pose returns, centred on the hero held; CL-336).
    void EndGuestDirect();
    void CancelGuestDirectInput();
    // direct_pointer (the key or the pad's pointer), as the host's: ends a buffered strike, the posture key and a
    // field gesture, then waits for the sticks to come back.
  public:
    int32 GuestDirectMode() const { return GuestDirect.Mode; }
    int32 GuestDirectSent[3] = {0, 0, 0};  // steers, strikes, releases (smoke)
    int32 GuestLookSent = 0;
    void SetGuestDirectMode(int32 Mode) { GuestDirect.Request = Mode; }
    // The pointer for hovering and clicking: FieldPointerAt (CL-418, CL-425), the seats' one read: a placed pointer, the
    // crosshair at the screen's centre in mouse look (the hidden cursor's last position is stale), else the mouse.
    bool HUDPointer(float& X, float& Y) const;
    FVector2D GuestDirectProbeAxis = FVector2D::ZeroVector;  // the session probe's held direct keys
    AActor* DirectViewSubject() const override { return GuestDirect.Entity ? HUDSubject(GuestDirect.Entity) : nullptr; }
    virtual void SeatSetDirectPointer(bool bOn) override { GuestDirect.Pointer = bOn; }
    virtual void SeatCancelFieldGesture() override;
    virtual bool SeatDirectPointer() const override { return GuestDirect.Pointer; }  // Tab's pointer (FieldDirectCursor)
    virtual const TMap<FString, TArray<FKey>>* SeatDirectBindings() const override { return &GuestDirect.Keys; }
    virtual bool SeatDirectSteers() const override;
    virtual bool SeatDirectSteer(const ei::direct::ControlFrame& Frame, bool bSprint, float DeltaSeconds) override;
    virtual void SeatDirectFace() override;
    bool SendGuestDirect(ei::coop::Command& Command, float Heading, bool bView);  // the view with it, as the heartbeat
    virtual AActor* SeatDirectBody(uint64 Leader) const override;  // FieldDirectBody's: the drawn replica (CL-437)
    // FieldCoverDirect's guest primitives (CL-451): the direct-move stop for a walk this seat steers, the stick
    // waiting for neutral and the posture's hold ended.
    virtual void SeatStopDirectMove() override;
    virtual void SeatDirectHoldNeutral() override;
    // FieldDirectTake's and FieldDirectRelease's guest primitives (CL-336; transport: the authority's unit is taken
    // and given back by its "direct_control" request).
    virtual uint64 SeatDirectHeld() const override { return uint64(FMath::Max<int64>(GuestDirect.Entity, 0)); }
    virtual AActor* SeatDirectHeldBody() const override { return GuestDirect.Entity ? HUDSubject(GuestDirect.Entity) : nullptr; }
    virtual void SeatDirectHold(uint64 Leader, AActor* Body, float Heading, float Tilt) override;
    virtual float SeatDirectTiltNow() const override { return GuestDirect.Tilt; }
    virtual void SeatDirectLetGo() override;
    virtual void SeatDirectFollow(uint64 Leader, AActor* Body) override { FollowHUD(int64(Leader)); }
    // The seat's own input record. Its pad drive is read into it by the readers (FieldInputUse -> SeatRefreshInputUse,
    // CL-440), not here: a write through this pointer (the aim wheel's warp grace) must not drop a pad the record holds
    // (CL-383). Every guest seat's, the local co-op one's too (CL-448: its Auto view read no record and kept tactical).
    virtual ei::enemybars::InputUse* SeatInputUse() override {return &GuestEnemyBarInput;}
    virtual void SeatRefreshInputUse() override;
  protected:
    ei::enemybars::InputUse GuestEnemyBarInput;
    struct FGuestDirect
    {
        int32 Mode = 1, Request = -1;
        bool Pointer = false, WaitNeutral = true, MouseCaptured = false;
        int64 Entity = 0;
        float Heading = 0.0f, Tilt = -7.0f, PostureHeld = -1.0f;
        bool SentSprint = false;
        FVector2D SentSteer = FVector2D::ZeroVector;
        double NextMoveSend = 0.0, LastViewTime = -1.0;
        FVector LastViewOffset = FVector::ZeroVector, LastViewDirection = FVector::ZeroVector;
        int32 LastHeading = -1;
        bool bStrikeSent=false;  // a sent strike may need a countermand when this seat stops aiming
        TMap<FString, TArray<FKey>> Keys;
    } GuestDirect;
    bool GuestDirectHeld(const TCHAR* Action) const;
    bool GuestDirectPressed(const TCHAR* Action) const;
    virtual bool SeatDirectKeyPressed(const TCHAR* Action) const override { return GuestDirectPressed(Action); }
    void HUDRightDown();
    void HUDMiddleDown();
    bool HUDMouseLooks() const;
    void HUDRightUp();
    void HUDWheel(float Notches);
    // The guest's tactical camera takes its keys: no direct view and every seat's FieldCameraBlocked clear (CL-496).
    bool GuestTacticalCameraOn() const { return !GuestDirect.Entity && !FieldCameraBlocked(); }
    UPROPERTY(Transient) TObjectPtr<class AEICameraPawn> HUDCamera;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopHudPlayerTest;
    friend class FEICoopClientLifecycleTest;
    friend class FEICoopMotionReceiveTest;
    friend class FEICoopViewReceiveTest;
    friend class FEICoopWorldRolesTest;
    friend class FEICoopOneAimWheelTest;
    friend class FEICoopOneAimWheelGateTest;
    friend class FEICoopOneUnitFactsTest;
    friend class FEICoopOneBeltTest;
    friend class FEICoopOneClickHostilityTest;
    friend class FEICoopOnePadFieldStepTest;
    friend class FEICoopOneFieldPointerTest;
    friend class FEICoopOneMouseLookPointerTest;
    friend class FEICoopOneFieldReadyTest;
    friend class FEICoopOnePadFieldGateTest;
    friend class FEICoopOneDirectCursorTest;
    friend class FEICoopOneFieldOpenTest;
    friend class FEICoopOneDirectStrikeTest;
    friend class FEICoopOneDirectInteractTest;
    friend class FEICoopOneControlGuideTest;
    friend class FEICoopOneDirectFieldGateTest;  // CL-435
    friend class FEICoopOneAimWheelUpTest;  // CL-436: the right and middle presses
    friend class FEICoopOneDirectHoldTest;  // CL-437: TickGuestDirect
    friend class FEICoopOneDirectCoverTest;  // CL-451: GuestDirect
    friend class FEICoopOneDirectSwitchTest;  // CL-452: TickGuestDirect
    friend class FEICoopOneDirectKeysTest;  // CL-453
    friend class FEICoopOneViewKeyTest;  // AUD-2f68cbf
    friend class FEICoopOneAimWheelClickTest;  // CL-454: HUDLeftRelease
    friend class FEICoopOneViewSaveTest;  // CL-464: TickGuestDirect
    friend class FEICoopOneDirectTakeTest;  // CL-336: GuestDirect
    friend class FEICoopOneCancelPressTest;  // CL-334
    friend class FEICoopOneFaceClickTest;  // CL-335
    friend class FEICoopOneWorldClickTest;  // CL-494
    friend class FEICoopOneScreenListTest;  // CL-329
    friend class FEICoopOneClickRefusedTest;  // CL-465
    friend struct FEICoopOnePadSeats;  // CL-429, CL-431: the replicas
    friend struct FEICoopOnePageSeats;  // CL-457, CL-458: the replicas
    friend class FEICoopOneEnemyBarDirectTest;  // CL-449: GuestDirect
    friend class FEICoopOneLocalSpellSlotTest;  // CL-461: the local co-op seat's client state and replicas
#endif
    void ConfigureClientDiagnostics(const TCHAR *CommandLine);
    void InitializeReplicaClient();
    void TickReplicaClient(float DeltaSeconds);
    bool TrySendHello();
    TSharedPtr<FEICoopClientState> CoopClient;
    TSharedPtr<FEICoopHudState> CoopHUD;
    UPROPERTY() TObjectPtr<AEIMapActor> ReplicaMap;
    UPROPERTY() TObjectPtr<ACameraActor> ReplicaCamera;
    UPROPERTY() TMap<int64, TObjectPtr<AEICoopReplica>> Replicas;
    bool InstallViewActors(int64 Epoch, int64 Serial, int32 LocalPlayer, int64 Owned, int64 Host, const TArray<FEICoopSpawn>& Units);
    void ReceiveViewMetadata(int64 Epoch, const TArray<FEICoopViewMetadata>& Units);
    void ProbeTick(float DeltaSeconds);
    void CombatProbeTick(float DeltaSeconds);
    void AppendClientLiveDiagnostics(const TSharedRef<FJsonObject>& Json);
    void AppendClientViewDiagnostics(const TSharedRef<FJsonObject>& Json);
    void WriteClientResult(const FString &Error);
};
