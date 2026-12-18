#pragma once

#include "CoreMinimal.h"
#include "Components/SceneComponent.h"
#include <vector>
#include "EIFormats_talk.h"
#include "EICoopTypes.h"  // FEIFigureGait, carried by FEIFigureCarry
#include "EIFigureComponent.generated.h"

class UMaterialInterface;
class UStaticMeshComponent;
struct FEIFigureRig;
struct FEIFigureGait;

namespace ei
{
namespace play { struct Body; }
struct AnimClip;
struct Vec3;
namespace gear
{
struct Plan;
}
}

// Load profile: the game thread's time (ms) in UEIFigureComponent::SetupGear's parts since the caller reset it.
struct FEIFigureSetupTimes
{
	double PlanMs = 0.0, RigMs = 0.0, MaterialMs = 0.0, PartMeshMs = 0.0, PartComponentMs = 0.0, MorphMs = 0.0,
		PoseMs = 0.0, WoundMs = 0.0, HeadMs = 0.0, ClipMs = 0.0, RadiusMs = 0.0, PartRegisterMs = 0.0;
	// UEIGameDataSubsystem's clip caches: the time in first loads (names, ADB records, clips) and their count.
	double ClipLoadMs = 0.0;
	int32 Parts = 0, ClipLoads = 0;
};
CURSEDLANDSUE_API FEIFigureSetupTimes& EIFigureSetupTimes();

// What a figure keeps across a rebuild (CL-395): the clip it plays at its time and rate, the severed chains and the
// direct pose's gait. A unit rebuilds its figure in place (AEIUnit::RebuildFigure), a guest's replica builds a new
// one for a new look (AEICoopReplica::CommitFigure); both keep this one list (CaptureCarry, RestoreCarry).
struct FEIFigureCarry
{
	FString Clip;
	float Time = 0.0f, Rate = 1.0f;
	int32 Severed = 0;
	FEIFigureGait Gait;
	// A cross-fade under way (AUD-c232ba6): the clip it fades from at its time and rate, the fade's length and what is
	// left of it, and the template they were posed on. A rebuild of the same template goes on fading (Godot's mixer
	// transfer, unit.gd); before, Resume cut the fade and the figure snapped to the current clip's pose.
	FString BlendFrom, Template;
	float BlendFromTime = 0.0f, BlendTotal = 0.0f, BlendLeft = 0.0f;
	TOptional<float> BlendFromRate;
};

// An original unit figure: one rigid mesh per drawn part, posed from the
// template's .anm clips (EIUnitModel + EIAnimPart in the remake). Hidden
// units advance their animation clocks and materialize poses on observation.
// The component's origin is the unit's ground point and its +X axis the EI
// facing; the owner rotates it for yaw.
UCLASS(ClassGroup = (EI), meta = (BlueprintSpawnableComponent))
class CURSEDLANDSUE_API UEIFigureComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UEIFigureComponent();

	// Complexion in EI order (x, y, z); MobParts: the .mob body-part list.
	bool Setup(const FString& Template, const FString& Texture, const FVector& Complexion, const TArray<FString>& MobParts);
	// The prototype's look (ei::gear::plan): the redress skin and armour layers,
	// armour mesh variants, hair, helm and the held weapon. Armors / Weapons
	// replace the prototype's wears and weapon when given (the map's lists).
	bool SetupGear(const FString& Template, const FString& Prototype, const FString& Texture, const FVector& Complexion,
		const TArray<FString>& MobParts, const TArray<FString>* Armors = nullptr, const TArray<FString>* Weapons = nullptr);
	// The standing movement class (ei::play::standingClass; 0 fliers, 3 humans).
	int32 MoveClass() const { return StandingClass; }
	// _classes: crawling, kneeling and standing movement classes (ei::play::postureClasses).
	int32 PostureClass(int32 Stance) const { return PostureClasses[Stance == 2 ? 0 : Stance == 1 ? 1 : 2]; }
	// The held weapon's type ("sword", "bow"...), empty when unarmed.
	const FString& WeaponType() const { return HeldWeaponType; }
	// The body atlas layers (skin first), as composed.
	const TArray<FString>& Layers() const { return LayerNames; }

	// Plays a clip by name ("cidle", "cwalk01"...). Rate scales time; Blend
	// is the cross-fade from the current pose in seconds. The clip playing
	// already continues unless bRestart. Clips not starting with 'c' play
	// once and hold their last key.
	bool Play(const FString& Clip, float Rate = 1.0f, float Blend = 0.15f, bool bRestart = false);
	bool PlayGait(const FString& Clip, float Rate, const FString& OtherGait);
	void SetRate(float Rate) { PlayRate = Rate; }
	bool HasClip(const FString& Clip) const;
	// First clip of the names (exact), else the first name starting with each prefix.
	FString FindClip(std::initializer_list<const TCHAR*> Names) const;
	const FString& CurrentClip() const { return ClipName; }
	float ClipLength() const;
	float ClipTime() const { return Time; }
	// Read the authored clip/crossfade before optional direct pose composition.
	// Native parity probes compare this with the actually presented part.
	bool AuthoredPartRotation(const FString& Name, FQuat& Out) const;
	bool ShownPartRotation(const FString& Name, FQuat& Out) const;
	FEIFigureGait CaptureDirectGait() const;
	void RestoreDirectGait(const FEIFigureGait& Gait, float SecondsAhead = 0);
	// One list of what survives a rebuild, for a unit and a guest's replica (CL-395). RestoreCarry after SetupGear (and
	// the owner's finish): the severed chains shown again without a throw, the clip resumed at its time, and the gait
	// where the figure lost its direct pose (a new figure or model).
	FEIFigureCarry CaptureCarry() const;
	void RestoreCarry(const FEIFigureCarry& Carry);
	void SetDirectMotion(bool bEligible, bool bMoving, bool bRunning, float RelativeAngle, float MetresPerSecond, uint32 LowerCode);
	// A held figure (a stunned unit, Unit::SetStunned's Frozen) reports rate 0, so a co-op replica copying it
	// holds as well.
	float ClipRate() const { return bTimeHeld ? 0.0f : PlayRate; }
	// AdvanceAnimation while Frozen: the clip waits; its time does not advance until released.
	void HoldTime(bool bHold) { bTimeHeld = bHold; }
	bool TimeHeld() const { return bTimeHeld; }
	// Parameters used to build the actual body mesh (the face may be overridden).
	FVector BuiltComplexion() const;
	// Replicated clip rates are expressed per real second, unlike local simulation clips.
	bool bReplicaRealTime = false;
	// A rebuilt figure goes on with the clip it played, at the same time, unblended.
	void Resume(const FString& Clip, float Rate, float AtTime);
	void SyncReplicaClip(const FString& Clip, float Rate, float AtTime, float Interval);
	// The clip's position in ADB frames (55 ms), looped clips wrapped: the
	// remake's current_animation_position x FPS.
	float ClipFrame() const;
	// GitHub #240: the frame the current clip started at: 0, a gait change's matched phase, or a resumed time.
	float ClipStartFrame() const { return StartTime * ei::anim::FPS; }
	// ground_marks.gd _step_frames: while the direct pose moves the feet (its weight over 0), the steps follow its
	// lower clip at its phase, reverse included, whatever the upper body plays (a strafing strike's attack).
	// CL-530: the steps read the attack's frames, so a moving attack left none.
	bool DirectStepClock(FString& Clip, float& Frame, bool& bReverse) const;
	// A clip that plays once has reached its end.
	bool IsFinished() const;
	// The clip playing is an authored cycle (its loop flag).
	bool ClipLoops() const;
	// Jumps to the clip's end with no blend (a loaded corpse lies in its death pose).
	void HoldEnd();
	float HeightK() const;
	// MenuScene._setup_column: the parts whose model name starts with Prefix
	// (and not with ExceptPrefix) drawn with Texture's figure material (the
	// signpost's "but*" label planes: mainmenu00labels). Returns the parts changed.
	int32 SetPartsTexture(const FString& Prefix, const FString& ExceptPrefix, const FString& Texture);
	// InterfaceBoard.is_label_part: the parts of a texture group (2: the
	// labels sheet, also unmoco1's "coloumndetls" foot) drawn with Texture.
	int32 SetGroupTexture(int32 Group, const FString& Texture);
	// MenuMultiplayerBoard.install: a part takes another part's shape, in its own material; a part hides.
	bool ReplacePartShape(const FString& PartName, const FString& DonorName, UMaterialInterface* Material);
	void HidePart(const FString& PartName);
	// InterfaceBoard: every part hidden but the named ones (lower case; all
	// shown when empty). Returns the parts shown.
	int32 ShowOnlyParts(const TArray<FString>& Names);
	// The model's parts by name (lower case), as drawn.
	TArray<FString> PartNames() const;
	// The geometry at a drawn slot, including a worn mesh substituted for its attachment link.
	FString DrawnMeshName(int32 Index) const;
	// The drawn part's pivot (world) and its mesh's bounding radius in metres
	// (the remake's bone_point / bone_size); false when no part has the name.
	// OutExtentM: the part's FIG bounds maximum on EI x and y (GroundMarks _extent).
	bool PartPoint(const FString& Name, FVector& OutLocation, float& OutRadiusM, FVector2D* OutExtentM = nullptr) const;
	// ParticleFx._part_point: a point within the shown part's bounds, its
	// centre plus |e| of the half extent towards the sign of e per EI axis
	// (e (0, -1, 1): the jaw's tip), placed as the part stands now.
	bool PartBoxPoint(const FString& Name, const FVector& ExtentEI, FVector& OutLocation) const;
	// EIFigureGeometry.of(model).centre: the centre of the shown parts' boxes
	// (unrotated) at their current origins, in the figure's own frame (cm,
	// Unreal axes); false without parts.
	bool FigureCentre(FVector& OutLocal) const;
	// A drawn part's mesh bounds in its own space: the static mesh, or a morphing part's procedural mesh (the
	// willowisp's parts all morph; BuildMorphs clears their static meshes, CL-198).
	bool PartLocalBounds(int32 Index, FBoxSphereBounds& Out) const;
	const FString& Template() const { return TemplateName; }
	// The drawn part's mesh vertices in EI world metres, its facing (the
	// part's EI -y axis, Unreal +y, in EI xy) and its world box bottom (EI z);
	// GroundMarks _sole_geometry's input. False when no visible part has the name.
	bool PartVertices(const FString& Name, std::vector<ei::Vec3>& OutPoints, FVector2D& OutForward, float& OutBottom) const;
	// PartVertices(Name) for each name of PartNames() in its order, in one pass (load audit LDP: the Arena's hover
	// asked for each part by name, rescanning every part per name). A name with no visible part is skipped.
	void EachPartVertices(TFunctionRef<void(const std::vector<ei::Vec3>&)> Visit) const;
	// The same part's rest vertices (EI, its own frame) and its world scale (x across, y along): a footprint's size
	// (ei::marks::print, GitHub #166). False when no visible part has the name.
	bool PartRest(const FString& Name, std::vector<ei::Vec3>& OutRest, FVector& OutScale) const;
	// The shown parts (the detailed head too) as their meshes' own boxes and world transforms: unit.gd
	// screen_rects projects each drawn mesh, so a pick follows the silhouette and not the capsule.
	void ShownPartBoxes(TArray<TPair<FBox, FTransform>>& Out) const;

	// Hides the chains of the severed parts (ei::play::severedParts); with
	// bThrow, each newly cut chain leaves as an AEISeveredLimb pushed out
	// along Outward (a ground-plane direction). Returns the limbs thrown.
	int32 SetSevered(int32 Mask, bool bThrow, const FVector& Outward = FVector::ZeroVector);
	int32 SeveredMask() const { return ShownSevered; }
	// _show_severed(mask, fly), one rule for a unit, a guest's replica and an online-arena guest's fighter (CL-396,
	// ONE-severed): a newly cut chain flies only on a live change (bFresh) of a body drawn in the last 0.5 s.
	static bool ThrowsSevered(const AActor* Body, bool bFresh);
	// SetSevered with ThrowsSevered(the owning body, bFresh) as its throw.
	int32 ShowSevered(int32 Mask, bool bFresh);

	// AmbientModel.build (ambient_models.gd): a decorative animal without a
	// unit. Hides the original box helpers, turns shadows off, multiplies the
	// body by Tint (new material instances), scales the rest pose's larger
	// horizontal extent to BodyLengthM and puts its lowest point on the
	// component's origin. Returns the scale (0 when nothing is drawn).
	float Decorate(float BodyLengthM, const FLinearColor& Tint);
	// Trials only: fit the native figure without changing campaign model/cache
	// geometry. Returns the scale and recomputes its local posture classes.
	float FitArena(float& RadiusCm,float& HalfHeightCm);
	bool HasArenaFit() const { return bHasArenaFit; }
	// OrderMarks._lighten: white pushed onto every part's emissive (the
	// figure's "Lit" parameter, its albedo added to the lighting) while any
	// reason wants it (OrderMarks._update_lit's want): a quest light's unit
	// carrier, a selected unit (either select_type, GH-273), a village unit with a pending topic (GitHub #182). Re-applied while on
	// (parts can be rebuilt); white goes once no reason is left.
	enum : uint8 { LitQuest = 1, LitSelected = 2, LitTalk = 4, LitShock = 8 };
	// OrderMarks.flash: lit for Seconds (the longer of two flashes), then the shock reason goes (PAR-f91a243: an
	// electrical hit's 4 ticks, CUnitClientSpecific::RunTick's +0x7c countdown); AdvanceFlash is the tick's countdown.
	void FlashLit(float Seconds);
	void AdvanceFlash(float DeltaTime);
	float FlashLeft = 0.0f;
	uint8 OutlineStencil = 0;
	void SetLit(bool bOn, uint8 Reason = LitQuest);
	// Effective renderer mode comes from the existing saved/live/rollback hook.
	// Sampled PT keeps the request but suppresses its presentation emission.
	void RefreshLighting(int32 EffectiveMode);
	bool IsLit() const { return bLit; }
	bool LitBy(uint8 Reason) const { return (LitReasons & Reason) != 0; }
	// Parts whose material has Lit at 1 (smoke).
	int32 LitParts() const;
	// CL-543: the glow outline's mark (ei::camera::outlineStencil: 0 none, 1 under the pointer, 2 selected): every
	// drawn part renders into custom depth with that stencil, which M_EIOutline rings. Re-applied while marked (parts
	// can be rebuilt); cleared once.
	void SetOutline(int32 Stencil);
	int32 Outline() const { return OutlineStencil; }
	// Drawn parts that carry the stencil now (automation).
	int32 OutlinedParts(int32 Stencil) const;
	// unit_model.gd set_invisible: Amount > 0 (ei::spells::figureStealth) puts
	// every part on its own M_EIFigureStealth instance (the part's overrides
	// copied; AlphaTest for an alpha-tested texture) with Stealth = Amount, the
	// screen door that also thins the shadow; 0 returns the parts to their
	// opaque or masked figure material, overrides kept. Cheap when unchanged;
	// re-applied while on (parts can be rebuilt).
	void SetStealth(float Amount);
	float GetStealth() const { return Stealth; }
	// Parts drawn through the stealth material with Stealth > 0 (smoke).
	int32 StealthParts() const;
	int32 PartCount() const { return PartComponents.Num(); }
	// The world bounds of the shown parts that follow the `Link` part ("hd":
	// the head), or of every shown part when Link is empty; false for none.
	bool PartBounds(const FString& Link, FBox& Out) const;
	// EnemyBars: visible meshes under the actual head node (helmet/hair too),
	// or the visible figure only when no head node exists. No pose sampling.
	bool RenderedHeadBounds(FBox& Out, bool& bHasHead, float& AuthoredHeight) const;
	// flying_hp.gd _anchor (AUD-e76d8fc): true when the model has one of the parts hd / bd / hp, with the first's own
	// drawn bounds in Out (invalid when it is not drawn: hidden or severed). bModel: the figure has its model.
	bool FlyingAnchorPart(FBox& Out, bool& bModel) const;
	bool RestEye(const FString& Idle, FVector& OutLocal);
	void AddEyeViewHiddenParts(TSet<FPrimitiveComponentId>& Hidden) const;
	// Hidden units retain their clip/blend clocks. Geometry consumers and an
	// actor becoming visible materialize the current pose before observing it.
	void SynchronizePose() const;
	// Paperdoll._sync_pose (follow_pose): every part's final transform of the source figure, the same model,
	// copied as it is drawn (the clip, its cross-fade, direct control's legs and upper layer, the head turn).
	// From then on this figure stops animating itself. False when the models differ.
	bool CopyPoseFrom(const UEIFigureComponent* Source);
	bool FollowsPose() const { return bFollowsPose; }
	// While the world runs steps inside a load no pose is built for drawing.
	static bool bPosesDeferred;
	void SetHiddenPoseDeferred(bool bDefer) { if (!bDefer) SynchronizePose(); bDeferHiddenPose = bDefer; }
	bool HiddenPoseDeferred() const { return bDeferHiddenPose; }
	// The field figure of a unit and of a guest's replica, one setup (CL-397): the unarmed-clip weapon mask
	// (AUD-8287463), the hidden-pose cache (off with -EINoHiddenPoseCache) and, on Parent, the models' -90 yaw basis.
	void SetupWorldFigure(USceneComponent* Parent);
	static void AppendPoseStats(UWorld* World, class FJsonObject& Json);
	// The figure's drawn parts (a capture's show-only list).
	const TArray<TObjectPtr<UStaticMeshComponent>>& Parts() const { SynchronizePose(); return PartComponents; }
	// FirstPersonBody: the local eye view's closed collar. Its shadow stays the whole
	// figure's; the drawn body keeps beneath the eye (AlignEyeBody, each camera update).
	void SetEyeView(bool bOn);
	void AlignEyeBody(const FVector& Eye, const FVector& Right, const FVector& Bottom);
	bool EyeViewOn() const { return bEyeView; }
	bool EyeTorsoClosed() const { return EyeTorsoIndex >= 0; }
	int32 EyeRimVertices() const { return EyeRim.Num(); }
	int32 EyeShadowCount() const;
	bool HasDetailedEyeShadow() const;
	// What the renderer is told about this figure's shadow, for the checks.
	void ShadowState(int32& Parts, int32& Cast, int32& CastDynamic, int32& Hidden, int32& SectionsCast, int32& InRayTracing) const;
	FVector EyeShift() const { return EyeShiftLocal; }
	// UnitWounds.apply: the composed wound layer of the six part levels
	// (ei::wounds::levels) over every part's skin, through this figure's own
	// material instances; the detailed head keeps its face. Work is done only
	// when the levels change; all zero turns the layer off.
	void SetWounds(const uint8* Levels);
	// CL-972: a body's wounds on its figure, the one rule for a unit, a guest's replica and an online autochess fighter.
	void ShowWounds(const ei::play::Body& Body);
	// Race type 0x32 (redress layers, hd bd lh rh ll rl codes) and the parts
	// worn armour hides (ei::wounds::armourCover); creatures: false, 0.
	bool WoundCharacter() const { return bWoundCharacter; }
	uint32 WoundCover() const { return WoundCoverMask; }
	// The six part levels shown now (the panel doll copies them, Paperdoll._sync_pose).
	const uint8* WoundLevelsShown() const { return WoundLevels; }
	// Parts showing a wound layer (smoke).
	int32 WoundedParts() const;
	// gfx_detailed_heads (DetailedHead): the fitted interface face worn in
	// place of "hd" and the hair; false for units without one.
	bool HasDetailedHead() const { return DetailHead != nullptr; }
	class UStaticMeshComponent* DetailHeadPart() const { return DetailHead; }
	// The fitted face's texture without its campaign prefix, and the prefix (empty without a detailed head).
	FString DetailFaceTexture, DetailFacePrefix;
	// ArenaCommanderPortrait: a turn at the neck in the head's own axes (quaternion in EI axes,
	// x y z w); the head and everything that follows it, the pose kept under it.
	void SetHeadTurn(const FQuat& InHeadAxes);
	const FQuat& HeadTurn() const { return HeadTurnLocal; }
	bool DetailedHeadLit() const;
	// gfx_detailed_heads attach(preserve_face): the protagonist's portrait face
	// keeps its aspect (a uniform stretch, the cube root of the head-box volume
	// ratio), so body training does not lengthen it. Set before SetupGear.
	bool bPreserveFace = false;
	TOptional<FVector> FaceComplexionOverride;  // Authored face complexion, independent of the body's current build.
	// The detailed head's facts, one setup for a unit, a guest's replica and a doll (CL-394): bPreserve is the host
	// figure's decision (AEIUnit::SetupGear; a replica takes it from the view, Appearance::preserveFace), Authored the
	// face's own complexion (unset: the body's). Set before SetupGear.
	void SetupFace(bool bPreserve, const TOptional<FVector>& Authored);
	// ei::gear::Unit::peaceful: no helm or weapon (a close portrait). Set before SetupGear.
	bool bPeacefulGear = false;
	// ei::gear::Unit::skin (FEIUnitSpawn::Skin, a replica's view): -1 the prototype's. Set before SetupGear.
	int32 SkinOverride = -1;
	// ei::gear::Unit::race (FEIUnitSpawn::LookRace, CL-548): empty the prototype's base race. Set before SetupGear.
	FString LookRace;
	// A unit in the world (and its co-op replica): a clip whose ADB weapon mask is zero hides the held weapon's
	// meshes, as unit_model.gd does; inventory and portrait figures keep theirs (AUD-8287463).
	bool bWeaponMask = false;
	bool WeaponsMasked() const { return bWeaponsMasked; }
	// Portrait.face_names: the interface face figure and texture of a gear
	// figure (empty for a unit without one) and its complexion (EI order).
	FString PortraitFigure, PortraitTexture;
	FVector PortraitComplexion = FVector(0.5);

	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

	// unit_model.gd set_speaking / DialogueMouth: while the unit speaks its head shows the race's mouth strip, shut
	// and open in turn every 3..10 updates of 55 ms; off restores the atlas. copy_speech_from: a doll follows it.
	void SetSpeaking(bool bOn);
	bool IsSpeaking() const { return bSpeaking; }
	bool MouthOpen() const { return bMouthOpen; }
	bool HasMouth() const { return Mouth.valid() && MouthHead >= 0; }
	void CopySpeechFrom(const UEIFigureComponent* Other);
	// The head materials showing a mouth composite now (smoke).
	int32 MouthShown() const;
	// EIUnitModel._apply_morphs: the parts with vertex morphs (EIAnim.morphs) are drawn as their own mesh, moved
	// each pose by the playing clip's two frames. Parts so drawn, their updates and the frame they show (smoke).
	int32 MorphPartCount() const { return MorphParts.Num(); }
	int32 MorphUpdates = 0;
	FString MorphState() const;
	int32 MouthToggles = 0;

    // Default-off developer experiment. Geometry reads always restore authored
    // local part transforms; the logical Figure root is never frozen.
    bool HiddenHierarchyFrozen() const;
    virtual void OnUnregister() override;
    // The parts, face, morph meshes and eye shadows are the actor's own components attached here: destroying the figure
    // alone reparented them to its parent, frozen in their last pose. A co-op replica that changed its look (a buff's
    // complexion, new gear) kept every old figure's meshes beside the new one (AUD-004cdec, 2026-11-16).
    virtual void OnComponentDestroyed(bool bDestroyingHierarchy) override;
    int32 OwnPartsAlive() const;

private:
	// Play's clip change; bApply false leaves the pose to the caller (Resume poses once, at its time).
	bool StartClip(const FString& Clip, float Rate, float Blend, bool bRestart, bool bApply, bool bMatchCycle = false);
	void AdvanceMouth(float Dt);
	void ApplyMouth();
	struct FMorphPart
	{
		int32 Index = -1;  // PartComponents
		const ei::anim::MorphPart* Morph = nullptr;
		std::vector<ei::Vec3> Rest;
		std::vector<uint16_t> Vertex;
		TWeakObjectPtr<class UProceduralMeshComponent> Mesh;
		int32 A = -2, B = -2;
		float T = -1.0f;
	};
	TArray<FMorphPart> MorphParts;
	void BuildMorphs();
	void ApplyMorphs();
	// The components drawing the figure: the parts with a mesh, the detailed face (bFace), the morph meshes.
	void DrawnMeshes(TArray<class UMeshComponent*>& Out, bool bFace = true) const;
	ei::talk::MouthSpec Mouth;
	FString MouthMask;
	int32 MouthHead = -1;  // the drawn "hd" part
	bool bSpeaking = false, bMouthOpen = false;
	float MouthLeft = 0.0f;
	FRandomStream MouthRandom;
	TMap<TWeakObjectPtr<class UMaterialInstanceDynamic>, TWeakObjectPtr<class UTexture2D>> MouthBases;
	bool bHasArenaFit = false, bArenaFitApplied = false;
	float ArenaFitFactor = 1.f;
	void ApplyPose();
	bool bFollowsPose = false;
    TSharedPtr<struct FEIHiddenHierarchyState> HiddenHierarchy;
    void FreezeHiddenHierarchy();
    void RestoreHiddenHierarchy();
	bool RenderedPartBounds(const FString& Link, FBox& Out) const;
	bool bPosePending = false, bDeferHiddenPose = false, bProfilePose = false;
	uint64 PoseApplications = 0, PoseTicks = 0, HiddenPoseTicks = 0;
    uint64 HierarchyFreezes=0,HierarchyThaws=0;
	// The part slot's material as an instance owned by this figure (the shared
	// cached materials are never changed); created on first use.
	class UMaterialInstanceDynamic* OwnMaterial(class UMeshComponent* Part, int32 Slot);
	void ApplyWounds();
	void ApplyWeaponMask();
	bool bWeaponsMasked = false;
	TArray<bool> WeaponWasVisible;  // each masked weapon part's authored visibility, restored by an armed clip
	bool WeaponPart(int32 Index) const;
	FString WoundMask;
	bool bWoundCharacter = false;
	uint32 WoundCoverMask = 0;
	uint8 WoundLevels[6] = {0, 0, 0, 0, 0, 0};
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> WoundLayer;
	void AttachDetailedHead(const ei::gear::Plan& Plan);
	// A drawn part on screen: visible, or replaced by the shown face.
	bool Shown(int32 Index) const;
	TArray<int32> Replaced;
	mutable TArray<int32> EyeHiddenParts;
	void ApplyEyeView(bool bOn);
	bool bEyeView = false;
	int32 EyeTorsoIndex = -1;
	FVector EyeCollarLocal = FVector::ZeroVector, EyeShiftLocal = FVector::ZeroVector;
	FVector EyeCamera = FVector::ZeroVector, EyeRight = FVector::ZeroVector, EyeBottom = FVector::ZeroVector;
	bool bEyeCameraValid = false;
	void ApplyEyeAlignment();
	TArray<FVector> EyeRim;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> EyeTorsoMesh;
	UPROPERTY(Transient) TObjectPtr<UStaticMesh> EyeTorsoOriginal;
	UPROPERTY(Transient) TArray<TObjectPtr<UStaticMeshComponent>> EyeShadows;
	bool bEyeDetailCastShadow = false;
	TArray<bool> EyeCastShadow;
	mutable bool bEyeHiddenPartsReady = false;
	TMap<FString, FVector> RestEyes;
	int32 DetailLink = -1;
	UPROPERTY(Transient)
	TObjectPtr<UStaticMeshComponent> DetailHead;
	FQuat HeadTurnLocal = FQuat::Identity;
	int32 HeadTurnLink = -2;

	TSharedPtr<FEIFigureRig> Rig;
	TSharedPtr<struct FEIDirectFigureState> DirectPose;
	void AdvanceDirectPose(float DeltaTime);
	void ApplyDirectPose();
	bool Build(UMaterialInterface* Body, UMaterialInterface* Secondary);

	FString TemplateName, ClipName, HeldWeaponType;
	int32 StandingClass = 3;
	int32 PostureClasses[3] = {1, 2, 3};
public:
	// GameUnit.figure_radius (m, ei::play::figureRadius): the use radius's base,
	// measured on the idle clip's first frame when the parts are built.
	float FigureRadius = 0.5f;
	float FigureHalfZ = 0.9f;  // unit.gd figure_half_z (metres), which eye_z measures from
private:
	bool bCharacterFigure = false;
	int32 ShownSevered = 0;
	TArray<FString> LayerNames;
	TArray<FString> Clips;
	const ei::AnimClip* Current = nullptr;
	const ei::AnimClip* Previous = nullptr;
	FString PreviousName;  // Previous's clip name (CaptureCarry)
	float Time = 0.0f, StartTime = 0.0f, PreviousTime = 0.0f, PlayRate = 1.0f, BlendTotal = 0.0f, BlendLeft = 0.0f;
	bool bTimeHeld = false;
	TOptional<float> PreviousCycleRate;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UStaticMeshComponent>> PartComponents;
	bool bLit = false;
	int32 HighlightLightingMode = -1;
	// AUD-e085969: what the white cue was last written for (its emission, traced light, drawn parts and their
	// materials), so a steady carrier's every-frame SetLit writes nothing; and the writes and skips, for a test.
	uint32 LitAppliedKey = 0;
	int32 LitApplies = 0, LitSkips = 0;
	uint32 LitKey(bool bEmission, float TracedLight) const;
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEIFigurePTSelectionGlowTest;
    friend class FEIFigureLitSteadyTest;  // CursedLands.Rendering.Figure.SteadyHighlightWritesOnce (AUD-e085969)
    friend class FEIFigureMorphPickTest;  // CursedLands.Figure.MorphedPartVertices (AUD-953f21f)
    friend class FEIHiddenFigurePoseTest;  // CursedLands.Campaign.Figure.HiddenBoardFigureSkipsPose (LDP-a4155dd)
#endif
	uint8 LitReasons = 0;
	float Stealth = 0.0f;
	bool bStealthApplied = false;
};
