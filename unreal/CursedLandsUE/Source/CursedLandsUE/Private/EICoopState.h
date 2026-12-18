#pragma once
#include "CoreMinimal.h"
#include "EICoopTypes.h"
#include "EICoopReplica.h"
#include "EIFormats_coop.h"
#include "EIFormats_coop_snapshots.h"
#include "EIFormats_coop_views.h"
#include <map>
class AEICoopPlayerController;
class AEIUnit;
struct FEICoopAuthorityState
{
    struct FPeer
    {
        TWeakObjectPtr<AEICoopPlayerController> Controller;
        uint64 Connection = 0;
        int32 PlayerSlot = -1;
        int64 BaselineSerial = 0;
        TMap<int64,int64> SentMetadata;
        TArray<FEICoopViewMetadata> MetadataChunk;
        double HoldProbeMetadataUntil = 0;
        bool Hello = false, Ready = false;
        ei::coop::SnapshotPump Snapshots;
        TArray<FEICoopMotion> MotionChunk;
        bool PendingStaleProbe = false;
        ei::coop::SnapshotPump StaleProbe;
        TArray<FEICoopMotion> StaleProbeChunk;
    };
    struct FInput
    {
        TWeakObjectPtr<AEICoopPlayerController> Sender;
        ei::coop::Envelope Value;
        bool LocalHost = false; // Server-assigned origin, never serialized from a peer.
    };
    TArray<FPeer> Peers;
    TArray<FInput> Pending;
    TUniquePtr<ei::coop::Authority> Core;
    FEICoopManifest Manifest;
    TMap<int64, TWeakObjectPtr<AEIUnit>> Entities;
    TMap<int64,FEICoopViewMetadata> Metadata;
    std::map<int64,ei::coopview::Stream> HUDViews;
    double NextViewMetadata = 0;
    int32 MetadataRPCs = 0, MetadataRows = 0;
    bool ViewProbe = false;
    int32 ViewProbeStage = 0;
    FString Result, ReadyFile, Error;
    FVector2D Goal;
    FVector GuestStart, HostStart, Epoch2Start;
    int64 GuestEntity = 0, HostEntity = 0, Serial = 1;
    uint64 NextConnection = 1, LocalSequence = 0;
    FString Zone = TEXT("gz1g"); // Current bounded same-zone slice; real travel is a following transaction.
    double Age = 0, NextSnapshot = 0, FinishAt = -1, Epoch2Age = 0;
    int32 Applied = 0, Rejected = 0, Duplicates = 0, Received = 0, BaselineAcks = 0, Refused = 0;
    int32 Moves = 0, Stops = 0, Epochs = 1, RemoteCompleted = 0;
    float MaxMove = 0, Epoch2Move = 0;
    bool Combat = false, CombatPrepared = false, StarvedNoPay = false, PaidStoppedBeforeRelease = false;
    int32 CombatStage = 0, Attacks = 0, CastIntents = 0, CombatHealsNow = 0, HealsStart = 0, PaidHealsBefore = 0,
          CombatCastsStart = 0, CombatStrikeStart = 0;
    float CombatStageAge = 0, AttackHpBefore = 0, AttackHpDelta = 0, HealHpBefore = 0, HealHpDelta = 0,
          PaidHpBefore = 0, PaidHpDelta = 0, OrdinaryManaBefore = 0, OrdinaryCost = 0, PaidManaBefore = 0, PaidCost = 0;
    float ScheduledCost = 0, PaidAtStart = -1, PaidAtStop = -1;
    float AttackTravel = 0, HealTravel = 0;
    FVector CombatAttackFrom, CombatHealFrom;
    bool CombatScreenshot = false;
    float HealingRange = 0;
    double NextDiagnostic = 0;
    int32 MoveCompletions = 0, LastMoveCompletionCode = -1;
    uint32 LastMoveCompletionFlags = 0, LastMoveCompletionId = 0;
    float LastMoveCompletionDistance = -1;
    FVector LastMoveCompletionFeet = FVector::ZeroVector;
    bool ObservingCombatMoves = false;
    FVector LastGuestSentFeet = FVector::ZeroVector, BaselineGuestSentFeet = FVector::ZeroVector;
    float LastGuestSentHP = -1;
    int32 GuestSentFrames = 0;
    bool Loaded = false, Probe = false, EpochAdvanced = false, Finished = false;
};
enum class EEICoopClientPhase
{
    AwaitingBeginPlay,
    LoadingManifest,
    ReadyForHello,
    BaselineReady,
    Failed,
    Finished
};
struct FEICoopClientState
{
    ei::coop::VisualSnapshotReceive VisualStreams[5];
    struct FInvalidMotion {
        bool Present=false,WireValid=false,PortableValid=false,MotionHasBody=false,ViewHasBody=false,ViewReady=false;
        int64 Entity=0,Epoch=0,Serial=0,Metadata=0;
        uint64 ViewMetadata=0,ViewSerial=0;
        FString RawFeet,RawPools,RawClip,RawBody;
        int32 ClipLength=0;
    } FirstInvalidMotion;
    EEICoopClientPhase InitPhase = EEICoopClientPhase::AwaitingBeginPlay;
    bool ManifestReady = false;
    int32 HelloAttempts = 0;
    FEICoopManifest Manifest;
    FString Error, Result;
    // A visual snapshot may beat the reliable introduction of its carrier.
    TMap<int64,TArray<AEICoopReplica::FEffect>> PendingEffects;
    std::map<int64, ei::coop::ReplicaFence> Fences;
    int64 Epoch = 0, BaselineSerial = 0, Owned = 0, Host = 0, Outbound = 0;
    int64 LocalPlayer = -1;
    int32 MetadataRPCs = 0, MetadataRows = 0, FutureMotionRows = 0, MaxPendingMotions = 0;
    int32 MetadataPoseViolations = 0;
    int64 InitialViewVersion = 0;
    int32 InitialViewOwner = -1;
    FString InitialViewName;
    float InitialViewMaxHealth = 0, InitialViewMaxStamina = 0;
    FVector2D Goal;
    FVector Start, StopAt, Epoch2Start, Last;
    double Age = 0, NextHello = 0, PhaseAge = 0;
    int32 Phase = 0, ReceivedSnapshots = 0, Rejected = 0, StaleSnapshots = 0, Applied = 0, NoSimulationViolations = 0,
          Baselines = 0;
    int32 ScriptBase = 0, HostilityBase = 0, TrapsBase = 0, SpellsBase = 0, EconomyBase = 0;
    bool Combat = false, CombatSent = false, ObservedDamage = false, ObservedHeal = false, ObservedWait = false,
         ObservedPaid = false, ObservedDead = false, CombatScreenshot = false;
    int32 CombatStage = 0;
    int64 CombatTarget = 0;
    FString CombatSpell;
    float CombatHp = 0, CombatMana = 0, PaidClientManaBefore = 0, PaidClientHpBefore = 0;
    FVector BaselineOwnedWireFeet = FVector::ZeroVector, LastOwnedWireFeet = FVector::ZeroVector, LastOwnedPresentedFeet = FVector::ZeroVector;
    float OwnedWireMove = 0, OwnedPoseMismatch = 0, LastHostWireHP = -1;
    int32 OwnedMotionFrames = 0;
    double NextClientDiagnostic = 0;
    int32 SnapshotCalls = 0, UnknownMotionRows = 0, RefusedMotionRows = 0, OwnedWireRowsSeen = 0, OwnedRefusedMotionRows = 0;
    int64 LastOwnedSeenEpoch = 0, LastOwnedSeenSerial = 0;
    FVector LastOwnedSeenFeet = FVector::ZeroVector;
    TMap<int32, int32> SnapshotSizes;
    TMap<int64, int32> SeenEntityRows;
    bool Baseline = false, Probe = false, ReportSent = false, Finished = false, SimCaptured = false;
    float Moved = 0, Epoch2Moved = 0, StoppedDrift = 0;
};
