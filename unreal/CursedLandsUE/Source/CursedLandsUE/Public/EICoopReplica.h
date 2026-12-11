#pragma once
#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EICoopTypes.h"
#include "EIFlyingNumber.h"
#include "EIFormats_coop_views.h"
#include "EIFormats_coop_timeline.h"
#include "EIFormats_spells.h"
#include "EICoopReplica.generated.h"
class UEIFigureComponent;
// Visual only: not a Pawn/Character, has no AI, movement, combat or economy.
UCLASS()
class CURSEDLANDSUE_API AEICoopReplica : public AActor
{
    GENERATED_BODY()
  public:
    AEICoopReplica();
    virtual void Tick(float DeltaSeconds) override;
    bool Initialize(const FEICoopSpawn &Spawn, int64 Epoch = 1, int64 Serial = 1);
    // Validated portable read-model entry for signed64 session owners. This
    // does not admit a peer, publish a world baseline or grant any commands.
    bool InitializeReadView(ei::coopview::Metadata Metadata,const FEICoopMotion& Motion,int64 Serial);
    ei::coopview::Decision ApplyReadViewMetadata(ei::coopview::Metadata Metadata);
    ei::coopview::Decision ApplyViewMotion(int64 Epoch, int64 Serial, const FEICoopMotion& Motion);
    ei::coopview::Decision ApplyViewMetadata(int64 Epoch, const FEICoopViewMetadata& Metadata);
    const ei::unitview::Record* ReadView() const { return View.read(); }
    uint64 MetadataVersion() const { return View.metadataVersion(); }
    uint64 MotionSerial() const { return View.motionSerial(); }
    int32 PendingViewMotions() const { return int32(View.pending()); }
    // Presentation feedback dies with the replica and never changes the read view.
    TArray<FEIFlyingNumber> FlyingNumbers;
    float VisualHalfHeight() const;
    // The pools and death of the pose being shown (they move with playback, behind the newest received view):
    // presentation state for the snap rule and the drawn body, not a copy of the unit's facts. The unit's
    // current facts are ReadView() alone (CL-36).
    float HP = 0, Mana = 0;
    float ReviveProgress = -1.0f;  // a revival this unit is doing, from the host (-1 none)
    bool Dead = false;
    FString EyeIdleClip;
    bool bInActionClip = false;
    // The host's running effects on this unit (presentation only: stealth, the magic particles, their start sounds).
    struct FEffect { FString Effect, Shown; int32 Ticks = 0; float Strength = 0; bool bNamed = false; };
    // The fog fade, as a unit's FogShown (ONE-fog-fade): 1 drawn, 0 faded out; fogged now; shown at least once.
    float FogShown = 1.f;
    bool bFogShownFogged = false, bEverShown = false;
    void ApplyEffects(const TArray<FEffect>& In);
    ei::spells::Buffs Effects;

    // Walking between the last two poses (ambient critters keep their distance).
    bool IsMoving() const { return FVector::DistSquared2D(PresentationStart, PresentationGoal) > 4.0; }
    void Apply(const FEICoopMotion &Motion);
    UPROPERTY(VisibleAnywhere) TObjectPtr<UEIFigureComponent> Figure;
    int64 Entity = 0;
private:
    void ApplySnapshot(const FEICoopMotion& Motion);
    void ApplySnapshotState(const FEICoopMotion& Motion, bool bShowClipNow);
    bool FogFadePending() const { return !IsHidden() && (bFogShownFogged ? FogShown > 0.f : FogShown < 1.f); }
    bool bTickOnlyForFog = false;
    // CL-18: poses play back on the host's clock, a little behind the newest,
    // so late or bunched packets no longer stop and surge the walk. A pose's
    // clip starts when playback reaches it. -EICoopChasePlayback keeps the old
    // chase toward each newest pose for comparison.
    struct FTimedClip {
        uint64 Id = 0;
        double Host = 0;
        FString Clip;
        float Rate = 1, Pose = 0;
        FString EyeIdleClip;
        bool InActionClip = false;
        FEIFigureGait Gait;
    };
    ei::coop::PoseTimeline Line;
    TArray<FTimedClip> Clips;
    uint64 NextPoseId = 0, ShownPoseId = 0;
    double Clock = 0;  // the replica's own playback clock, advanced by its ticks
    double LastPoseHost = 0;
    FVector LastPoseFeet = FVector::ZeroVector;
    double LastApp = 0;  // the frame clock at the last tick, to catch up after ticks stop
    // The playback clock now: a pose arrives before this frame's tick (network receive
    // runs first), so the time since the last tick counts, a long frame's included.
    double ArrivalClock() const;
    ei::coop::TimedPose TimedPose(const FEICoopMotion& Motion);
    void ShowReachedClip();
public:
    static bool ChasePlayback();
    double PlaybackDelay() const { return Line.delay(); }
    // How far playback stands behind the newest pose held; below zero it holds that pose.
    double PlaybackLag() const { return LastPoseHost - Line.render(); }
    double NewestPoseHost() const { return LastPoseHost; }
    FVector NewestPoseFeet() const { return LastPoseFeet; }
    // A same-world re-baseline of this unit (the host's roster changed: a loot, a spawn):
    // the read view starts again from the row, the figure stays when its look is unchanged
    // and the pose joins the playback instead of snapping (CL-24).
    bool RebaseReadView(ei::coopview::Metadata Metadata,const FEICoopMotion& Motion,int64 Serial);
private:
    FVector PresentationStart = FVector::ZeroVector, PresentationGoal = FVector::ZeroVector;
    float StartYaw = 0.f, GoalYaw = 0.f;
    float SnapshotInterval = .1f, PresentationAge = 0.f;
    double LastSnapshotTime = -1.;
    bool InitializeResolved(ei::coopview::Metadata Metadata,const FEICoopLook& Look,const FEICoopMotion& Motion,int64 Serial);
    ei::coopview::Decision ApplyResolvedMetadata(ei::coopview::Metadata Metadata,const FEICoopLook& Look);
    ei::coopview::Stream View;
    FEICoopLook CurrentLook;
    TOptional<FEICoopMotion> PendingPose;
    int64 PendingSerial = 0;
    UEIFigureComponent* PrepareFigure(const FEICoopLook& Look);
    friend class FEIPeacefulVillageGearTest;  // CursedLands.Campaign.Village.PeacefulGear
    friend class FEIStoryFacePlainTest;  // CursedLands.Coop.Lmp.StoryNpcPlainFace (GitHub #311)
    friend class FEICoopOneWorldFigureTest;  // CursedLands.Coop.Architecture.OneWorldFigure
    friend class FEIOneFootprintEyesTest;  // CursedLands.Coop.Architecture.OneFootprintEyes (CL-660)
    friend class FEICoopOneFigureRebuildTest;  // CursedLands.Coop.Architecture.OneFigureRebuild
    friend class FEICoopOneHeadFitTest;  // CursedLands.Coop.Architecture.OneHeadFit
    void CommitFigure(UEIFigureComponent* NewFigure, const FEICoopLook& Look);
    // bLive: a live update, whose newly severed chains fly from a figure on screen (AUD-9727b9c).
    void ApplyViewWounds(bool bLive = false);
};
