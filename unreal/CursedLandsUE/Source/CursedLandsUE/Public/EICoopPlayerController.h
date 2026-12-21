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
    virtual ei::coophud::Context HUDContext() const override;
    virtual int64 SeatLocalPlayer() const override { return int64(HUDContext().player); }  // CL-471
    virtual const ei::unitview::Record* HUDView(int64 Entity);
    virtual AActor* HUDSubject(int64 Entity) const;
    virtual uint64 SeatUnitKey(const AActor* Body) const override;
    virtual void HUDRequestPanelDetails(int64 Entity) {}
    virtual const FEICoopPanelDetails* HUDPanelDetails(int64 Entity) const {return nullptr;}
    virtual TArray<int64> HUDParty();
    virtual TArray<int64> HUDSubjects() const;
    std::optional<ei::coop::Command> HUDCastRequest(int64 Target,const FVector* Ground,bool bForceInPlace=false);
    void HUDStop();
    // The packet already has the destination. The authority uses the full local ground point.
    virtual bool SeatSubmitOrder(const ei::coop::Command& Command, const FVector* Ground = nullptr) override;
    virtual void HUDSpell(int32 Slot, bool bNow = false);
    virtual uint64 SeatQuickEnemy(uint64 Caster) override;
    virtual bool SeatStoreSpell(uint64 Caster, const FString& Spell) override;
    virtual FString SeatPendingSpell() const override;
    virtual void SeatDisarmSpell() override { HUDChoice.cancel(); }
    // INDEX_NONE for lanes without quick-cast relationship data, zero when no enemy qualifies.
    virtual int64 HUDQuickCastTarget(const ei::unitview::Record& Caster) {return INDEX_NONE;}
    virtual bool HUDHero(int64 Entity) const;
    // Shown in the face strip though another player's (ei::coophud::Subject::hero).
    virtual bool HUDShownFace(int64 Entity) {return HUDHero(Entity);}
    const ei::unitview::Record* GuestOwnView(int64 Entity);  // an own unit's view, else null
    virtual void SeatSelectedKeys(std::vector<uint64>& Out) const override;
    virtual const ei::unitview::Record* SeatMemberView(uint64 Unit, ei::unitview::Record& Local, EEISeatView Fields) const override;
    virtual const FEICoopPanelDetails* SeatPanelDetails(uint64 Unit, FEICoopPanelDetails& Local) override;
    virtual AActor* SeatMemberBody(uint64 Unit) const override { return HUDSubject(int64(Unit)); }
    virtual void SeatRoster(FEISeatRoster& Out) const override;
    virtual class AEICameraPawn* SeatCamera() const override { return HUDCameraPawn(); }
    virtual void SeatWriteSelection(const std::vector<uint64>& Units) override;
    virtual void RefreshHUD() override;
    bool SelectHUD(int64 Entity, bool Extend = false);
    bool FollowHUD(int64 Entity);
    void StopFollowHUD();
    // A co-op session's guest binds the field keys through the seats' shared FieldKeyAction instead.
    // Game.pending_spell (the session's seat adds a picked belt item's spell); its cast at a target or the
    // ground (true: sent, or valid on a preview).
    virtual bool SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly) override;
    // Game.begin_cast's cancel_touch_target: a picked spell takes over from whatever else was picked.
    void CancelHUDTarget();
    class AEICameraPawn* HUDCameraPawn() const {return HUDCamera;}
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
    virtual bool SeatVillage() const override;
    // FieldFaceClick's guest primitives (CL-335): the camera on its replica, the direct view's watch, the HUD selection.
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopOneFieldCursorTest;
#endif
    virtual bool IsLegacyCoopLane() const {return true;}
    // CL-995: a record as this seat reads it (the shared Field* code decides from it), its keys and first selection.
    virtual FEISeatUnitRef SeatUnitRef(uint64 Unit) const override;
    virtual void SeatVisitUnits(FEISeatUnitVisitor Visit) const override;
    virtual void SeatUnitDetails(const FEISeatUnitRef& Ref, FEISeatUnit& Out) const override;
    // FieldWorldClick's primitives this lane shares (CL-494): its gesture's double click, its view of the unit under
    // the pointer, Follow's request, and the frame.
    // The shared wheel consumes the press that closes it.
    virtual bool HUDAimWheelTookPress() const {return FieldAimWheelUp();}  // every seat's wheel (CL-436)
    void SendGroupMove(int64 Sequence, int64 Epoch, const FString& Zone, const ei::coop::Command& Request);
    virtual bool DispatchHUDRequest(const ei::coop::Command& Request);
    bool PrepareHUDCamera();
    void TickHUD(float DeltaSeconds);
  public:
    int32 GuestDirectSent[3] = {0, 0, 0};  // steers, strikes, releases (smoke)
    int32 GuestLookSent = 0;
    virtual bool SeatSendDirect(const FEIDirectOrder& Order, float DeltaSeconds) override;
    virtual uint64 SeatDirectHeld() const override { return uint64(FMath::Max<int64>(GuestDirect.Entity, 0)); }
    virtual void SeatBindDirect(uint64 Leader, AActor* Body) override;
  protected:
    // Wire identity and sent commands only. View and input state live on the campaign controller.
    struct FGuestDirect
    {
        int64 Entity = 0;
        bool SentSprint = false;
        FVector2D SentSteer = FVector2D::ZeroVector;
        double NextMoveSend = 0.0, LastViewTime = -1.0;
        FVector LastViewOffset = FVector::ZeroVector, LastViewDirection = FVector::ZeroVector;
        int32 LastHeading = -1;
        bool bStrikeSent=false;  // a sent strike may need a countermand when this seat stops aiming
    } GuestDirect;
    UPROPERTY(Transient) TObjectPtr<class AEICameraPawn> HUDCamera;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICameraSlotWritesTest;  // Exercise the same shortcut on a second local camera.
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
    friend class FEICoopOneDirectHoldTest;  // CL-437: TickDirectView
    friend class FEICoopOneDirectCoverTest;  // CL-451: GuestDirect
    friend class FEICoopOneDirectSwitchTest;  // CL-452: TickDirectView
    friend class FEICoopOneDirectKeysTest;  // CL-453
    friend class FEICoopOneViewKeyTest;  // AUD-2f68cbf
    friend class FEICoopOneAimWheelClickTest;  // CL-454: FieldRelease
    friend class FEICoopOneViewSaveTest;  // CL-464: TickDirectView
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
