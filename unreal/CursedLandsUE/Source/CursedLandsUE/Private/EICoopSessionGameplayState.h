#pragma once
#include "EICoopSessionGameplayTypes.h"
#include "EIFormats_coop_gameplay.h"
#include "EIFormats_coop.h"
#include "EIFormats_coop_snapshots.h"
#include "EIFormats_coopguest.h"
#include "EICoopGuestTypes.h"
#include "EISaveGame.h"
#include "EICoopProjectileVisuals.h"
class AEIPlayGameMode;class AEIUnit;class AEICoopSessionPlayerController;
struct FEICoopSessionAuthority;
struct FEICoopSessionGameplayState {
    FEICoopSessionBaseline BaselineFor(const FEICoopSessionAuthority& Session, int64 Owner, int64 Baseline) const;
    // unit.gd _buff_snapshot: the units' running effects, as the guests are sent them (UnitEffects).
    struct FEffectRow {int64 Entity=0;FString Effect,Shown;int32 Ticks=0;float Strength=0;bool bNamed=false;};
    struct FPeer {
        TArray<FEffectRow> EffectRows;
        int64 EffectRevision=0;
        uint64 EffectSample=MAX_uint64;
        FEICoopSessionBaseline Header;
        int64 FieldLogEpoch=0;
        TArray<FEICoopSessionSpawn> Rows;
        TMap<int64,int64> SentMetadata;
        ei::coopgame::Permit Permit;
        ei::coopgame::Activation Activation;
        ei::coop::SnapshotPump Motion;
        ei::coop::TransientBudget SnapshotBytes;
        ei::coop::VisualSnapshotSend VisualStreams[5];
        struct FSentPose {FEICoopMotion Pose;double Time=-1;};
        TMap<int64,FSentPose> LastMotion;
        TArray<FEICoopMotion> Chunk;
        // CL-18: the players' heroes, sent ahead of the sweep (see HeroPeriod).
        double NextHeroes=0;int64 HeroSerial=0;TSet<int64> HeroRows;int32 HeroSweepCursor=0;
        int32 NextRow=0,Stage=0;
        ei::coopgame::DeliveryRotation DeliveryRotation;
        uint64 LastSendFrame=0;
        int32 CallsThisFrame=0,MaxCallsPerFrame=0,Acknowledgements=0;
        int32 MotionThisFrame=0,MaxMotionPerFrame=0;
        bool bMotionBudgetExceeded=false;
        TMap<int64,int32> SentMotionRows;
        int64 LastHitFeedback=0;
        ei::coopguest::PanelRequest PanelRequest;
        FEICoopPanelDetails PanelDetails;
        int64 SampledPanelSequence=0;
        double NextPanelSample=0.0;
        bool Ready=false;
    };
    using FReceipt=ei::coopgame::Receipt;
    TMap<uint64,FReceipt> PendingReceipts;
    struct FInput {TWeakObjectPtr<AEICoopSessionPlayerController> Controller;uint64 Connection=0;ei::coop::Envelope Envelope;};
    TWeakObjectPtr<AEIPlayGameMode> Mode;
    TUniquePtr<ei::coop::Authority> Core;
    TMap<int64,TWeakObjectPtr<AEIUnit>> Entities;
    TMap<TWeakObjectPtr<AEIUnit>,int64> EntityForUnit;
    TArray<uint64> EntityIds;
    TMap<int64,FEICoopSessionView> Metadata;
    struct FCapturedPose {FEICoopMotion Pose;int64 Serial=0;size_t Bytes=0;};
    TMap<int64,FCapturedPose> CapturedMotion;
    std::map<int64,ei::coopview::Stream> HostViews;
    TMap<uint64,FPeer> Peers;
    EICoopProjectileVisuals::FAuthority ProjectileVisuals;
    struct FQueuedHitFeedback {ei::coopguest::HitFeedback Hit;double Born=0.0;FString Impact;};
    TArray<FQueuedHitFeedback> HitFeedback;
    int64 HitFeedbackSerial=0;
    TSet<uint64> CoreAdmitted;
    TArray<FEffectRow> EffectRows;uint64 EffectSample=0;
    // The replaceable scenery stream: revisions that follow what the map shows, whoever changed it.
    int64 LeverRevision=0,ObjectRevision=0,SceneryRevision=0;uint32 LeverSignature=0,ObjectSignature=0;bool bScenerySigned=false;
    TMap<int64,int64> OwnerEntity;
    TSet<int64> CreatedOwners;
    TArray<FInput> Pending;
    int64 NextEntity=1,Serial=1,NextBaseline=1,Host=0;
    uint64 LocalSequence=0;
    double NextMetadata=0,NextCycle=0,NextSceneryScan=0;
    int32 Applied[uint8(ei::coop::Action::Count)]={},Rejected=0,NoSimulationViolations=0,BodyMetadataRefreshes=0;  // indexed by ei::coop::Action
    bool Ready=false,Failed=false;
    FString Error;
    // LmpTravel.contexts: the zone this context holds headless beside the session's world; empty for that world's
    // own (AUD-039769e).
    FString HeldZone;
};
