#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats.h"
#include "EIFormats_camerafade.h"
#include "EILever.generated.h"

class UMaterialInterface;
class UProceduralMeshComponent;
struct FEISavedLever;

// A .mob LEVER (levers.gd LeverSystem; the original CLeverObject): switches,
// gates, doors, chests and bridges whose state is shown by morphing the
// figure. Each state is a morph t = state / (states - 1) along the
// complexion's x; a switch moves the drawn figure from its t to the target
// over the switch time (levers.ldb, in 55 ms ticks), while the collision
// (and so the navmesh) takes the target shape at once. The parts are
// procedural mesh sections, re-posed from their t = 0 and t = 1 shapes.
UCLASS()
class CURSEDLANDSUE_API AEILever : public AActor
{
	GENERATED_BODY()

public:
	AEILever();

	// The figure's parts (ei::leverFigure) with each part's material; t is the
	// placed figure's (the .mob complexion's x) until the first switch.
	void Setup(const ei::MobObject& Object, const FVector& OriginEI, std::vector<ei::LeverPart> InParts, const TArray<UMaterialInterface*>& Materials,
		float SwitchTicks);

	int64 Nid = 0;
	// CameraFade: its number in the map's fade table (ei::camerafade::objectColor on every
	// vertex); -1 for a lever script AddMob placed, which the remake's fade never lists.
	int32 FadeId = -1;
	// The figure's box in EI metres over all its states (a mesh's box with its blend shape).
	bool FadeBox(ei::camerafade::Box& Out) const;
	// The drawn figure's triangles cross this segment (EI metres).
	bool FadeHides(const ei::Vec3& SegFrom, const ei::Vec3& SegTo) const;
	UMaterialInterface* PlainMaterial() const { return Plain; }
	void WearMaterial(UMaterialInterface* Material);
	FString Template, ObjectName;
	ei::play::Lever Rules;
	bool bDoor = false;  // 0xBBAC0007 (Godot's LEVER_IS_DOOR); game.exe reads it as IsDirectUseBlocked (PAR-2baef0c)
	// game.exe lever vtable +0x9c (0x52b2d0): a flagged lever is used only through the Use-skill order (or a key);
	// the hover shows no Use cursor and a plain click, a pad pick or a direct-control use moves instead.
	bool DirectUseBlocked() const { return bDoor; }
	float SwitchTicks = 10.0f;  // levers.ldb switch_time (10 without a row)
	FString SwitchSound;  // levers.ldb switch_sound (none without a row)
	// PAR-c087c61: the row's use spots and the lever's map pose (position, rotation, third complection value).
	ei::play::LeverRow Row;
	ei::Vec3 MapAt;
	ei::Quat MapRotation;
	float SpotPhase = 0.0f;
	// The use spots for a user of this radius (m), in world space; empty when the lever has none.
	TArray<FVector> UseSpots(float UserRadiusM) const;
	int32 SwitchSounds = 0;  // the switches sounded (host) or seen sounded (guest, from the host's row)
	int32 SwitchSoundsPlayed = 0;  // PlaySwitchSound calls on this seat (a guest's own count; the row sets SwitchSounds)
	// LeverSystem._sound: the switch sound at the lever, the one call of every seat (CL-517).
	void PlaySwitchSound();

	// SwitchLeverState(Ex) / use: the new state (< 0 the next one) over the
	// switch time (ticks < 0: the lever's own). Returns the ticks used.
	float SetState(int32 State, float Ticks = -10.0f);
	// Permission and authored recall readiness, shared by cursor, AI and use.
	bool IsUsable() const;
	void ConsumeUse();
	int32 State() const { return Rules.state; }
	// world.gd object_radius, approximated by the drawn figure's horizontal bounds (cm).
	float UseRadius() const;
	float FigureT() const { return T; }
	bool IsMoving() const { return Elapsed >= 0.0f; }
	bool IsFastMoving() const { return bFastMoving; }
	float CollisionT() const { return CollisionMorph; }  // smoke
	float LastSwitchTicks() const { return Ticks; }
	void SaveMotion(FEISavedLever& Out) const;
	void Restore(const FEISavedLever& Saved);
	// CampaignState levers: the save record (state, pose, permission, lock, motion), and back.
	void Capture(FEISavedLever& Out) const;
	void Apply(const FEISavedLever& Saved);
	// A settled pose, also used by older archives with no motion record.
	void Restore(int32 State, float InT, bool bEnabled);

	// Smoke: switches started, drawn re-poses.
	int32 Switches = 0, Reposes = 0;
	// CL-543: the glow outline's mark on the drawn figure (not the hidden collision), as UEIFigureComponent::SetOutline.
	void SetOutline(int32 Stencil);
	int32 Outline() const { return OutlineStencil; }
	bool VisualOutlined(int32 Stencil) const;  // automation

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	// The drawn figure at VisualT; the collision at ShapeT when that is >= 0.
	void Pose(float VisualT, float ShapeT = -1.0f);
	void PoseParts(float At, bool bShape);
	std::vector<ei::LeverPart> Parts;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInterface> Plain;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Visual;
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Shape;  // hidden: the target state's collision
	float T = 0.0f, From = 0.0f, Target = 0.0f, Ticks = 0.0f;
	float Elapsed = -1.0f;  // ticks since the switch began; < 0 when still
	// A fast drop under way (LeverSystem._fast_apply): the whole ticks of its
	// straight move; the collision keeps the raised shape until it ends.
	bool bFastMoving = false;
	float CollisionMorph = 0.0f;
	int32 FastTotal = 0;
	uint8 OutlineStencil = 0;
};

class APlayerController;
namespace ei::controls { struct ScreenRect; }
// Game.pick_lever: the usable lever under a screen point (its drawn parts, else its origin), for the host's
// controller and a co-op guest's alike.
CURSEDLANDSUE_API AEILever* EIPickLever(const APlayerController& PC, float X, float Y);
// PAR-2baef0c: the picked lever if a direct use (a plain click, the hover's Use cursor) may take it, else none.
inline AEILever* EIDirectUseLever(AEILever* Lever) { return Lever && !Lever->DirectUseBlocked() ? Lever : nullptr; }
CURSEDLANDSUE_API bool EIProjectBox(const APlayerController& PC, const FBox& Box, ei::controls::ScreenRect& Out);
std::vector<int> EILeverQuestIds(const ei::Database* Db, const TMap<FString, int32>& Bag);
// CL-393: Session._lever_unit / lever_requirement keys: the campaign's quest items (CampaignState.add_item),
// wherever its bag stands now. The one answer for the host's lever tests, its units and every guest's view.
std::vector<int> EICampaignLeverQuestIds(const UObject* Context);
bool EIFormatLeverSkillTip(const ei::GameData& Data, const AEILever& Lever, const TArray<float>& Skills,
	const std::vector<int>& QuestIds, TArray<FString>& Lines);
