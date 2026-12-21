#pragma once
#include "CoreMinimal.h"
#include "EIFormats_unit_view.h"

class AEIUnit;
class AEIPlayerController;
class AActor;
class UWorld;
class UEIFigureComponent;
struct FEISavedUnit;
struct FEIUnitSpawn;
namespace EIUnitView
{
// The local and network actor types are adapters, not separate presentation
// implementations. Consumers use shown coordinates and these read-only values;
// they never need an AI controller, authority game mode, or a hidden menu unit.
// This lightweight frame view does not copy inventory or saved records.
struct CURSEDLANDSUE_API CasterView
{
    const AEIUnit* Local = nullptr;
    const ei::unitview::Record* Published = nullptr;
    const UEIFigureComponent* Shown = nullptr;
    ei::unitview::CastStage Stage() const;
    int32 Num() const;
    bool Has(int32 Slot) const { return Slot >= 0 && Slot < Num(); }
    FString Code(int32 Slot) const;
    int32 Find(const FString& Spell) const;
    bool Usable(int32 Slot) const;
    std::vector<ei::unitview::SpellNeed> Needs(int32 Slot) const;
    void CopyTo(std::vector<ei::unitview::KnownSpell>& Out, bool bIncludeNeeds) const;
};
CURSEDLANDSUE_API CasterView ReadSpells(const AActor* Actor);
CURSEDLANDSUE_API ei::unitview::CastStage CastStageOf(const AEIUnit& Unit);

// Common to the local party read and the published record. Writes just the fields the controller
// needs for a member, without building the portrait, equipment, spells, combat or name.
CURSEDLANDSUE_API void ReadMember(const AEIUnit& Unit, ei::unitview::Identity Identity, bool VisibleToViewer, ei::unitview::Record& View, bool WithActions);

struct Presentation
{
    AActor* Actor = nullptr;
    UEIFigureComponent* Figure = nullptr;
    FVector Feet = FVector::ZeroVector;
    float HalfHeight = 0.f, Radius = 0.f;
    uint8 Stance = 0;
    ei::unitview::GroundStyle Ground;
    bool Alive = false, Visible = false, PlayerUnit = false;
    bool Party = false;  // exact party membership. An owned escort can have player presentation without a party voice.
    float Health = 0.f, MaxHealth = 0.f;
    bool Moving = false;  // walking now: a unit's own velocity, a replica's between its last two poses
    bool Silenced = false;  // under Silence: its steps are not heard (AUD-a9542e1)
    int64 BodyOwner = -1;  // an LMP body's player (AEIUnit::LmpBodyOwner, the replica's record), else -1
    // CL-660: hidden only by the fog (a fogged unit walks on and leaves hidden footprints), a party unit's vision range
    // by the light in metres (the record's sight), and its visibility (conspicuity[0], AEIUnit::VisFactor).
    bool FogHidden = false;
    float Sight = 0.f, Conspicuity = 1.f;
    FVector Centre() const { return Feet + FVector::UpVector * HalfHeight; }
    // Over the head, where the flying numbers start (CL-521: one anchor for a unit and a replica; the host had
    // computed it from the capsule centre, a guest from the replica's feet).
    FVector OverHead() const { return Feet + FVector::UpVector * (HalfHeight * 1.8f); }
    // Camera-only data is lazy: a light/grass census must not allocate animation
    // strings or evaluate camera state for every unit on every frame.
    CURSEDLANDSUE_API float ReviveProgress() const;
    CURSEDLANDSUE_API bool PartPoint(const TCHAR* Name, FVector& Point) const;
    CURSEDLANDSUE_API FString EyeIdleClip() const;
    CURSEDLANDSUE_API FString Prototype() const;
    CURSEDLANDSUE_API FString VoicePrototype() const;  // the prototype whose voice folders it speaks with
    CURSEDLANDSUE_API bool InActionClip() const;
    CURSEDLANDSUE_API ei::unitview::Combat CombatState() const;
    CURSEDLANDSUE_API FVector FigurePointFromCentre(const FVector& Local) const;
};
// Apply the recorded body damage to the shown mesh and return the mask of severed parts.
CURSEDLANDSUE_API int32 ApplyWoundLevels(const ei::unitview::Record& View, UEIFigureComponent& Figure);
// Neither function runs simulation. Hidden menu mirrors are not world entities.
CURSEDLANDSUE_API ei::unitview::Combat ReadCombat(const AEIUnit& Unit);
// Revive.revivable and can_help require a current party record for either actor.
CURSEDLANDSUE_API bool PartyHero(const AEIUnit& Unit, const AEIPlayerController* Asker = nullptr);
CURSEDLANDSUE_API uint8 TargetTraits(const AEIUnit& Unit, const AEIPlayerController* Asker = nullptr);
CURSEDLANDSUE_API uint8 EnabledActions(const AEIUnit& Unit);
// Body reads stop after the transform, figure, health, visibility, party and stance. A HUD scan
// should not evaluate buffs, sight or movement for every model.
enum class EDetail : uint8 { Body, Full };
CURSEDLANDSUE_API bool ReadPresentation(AActor* Actor, Presentation& Out, EDetail Detail = EDetail::Full);
CURSEDLANDSUE_API void ForEachPresentation(UWorld& World, TFunctionRef<void(const Presentation&)> Visit);
// particle_system.gd unit_point: a carrier bone's point on the shown figure (0 the right hand or a 0x33 race's jaw,
// else the figure centre; 1-7 the named parts). One rule for a unit and a guest's replica (ONE-fx-bone).
CURSEDLANDSUE_API bool FigureBonePoint(const UEIFigureComponent* Figure, int32 RaceType, int32 Bone, FVector& OutLocation, float* OutRadiusM = nullptr);
// The same on a shown actor: a unit's own figure and race, a replica's figure and its prototype's race. Bone
// INDEX_NONE is the feet.
CURSEDLANDSUE_API bool BonePoint(const AActor* Actor, int32 Bone, FVector& OutLocation, float* OutRadiusM = nullptr);
// The authored animated mouth or casting hand, with bone zero as the fallback.
CURSEDLANDSUE_API bool CastPoint(const AActor* Actor, FVector& OutLocation);
// The rig's own name for CastPoint's table: lower case, without an expansion figure's asset prefix
// ("arena-lia/unanwide" is "unanwide", CL-546).
CURSEDLANDSUE_API FString RigName(const FString& Template);
// The shown body's feet (a unit's FeetLocation, a replica's root); the actor's location for anything else.
CURSEDLANDSUE_API FVector FeetOf(const AActor* Actor);
// The shown body's box, centre and half extent (cm): a unit's capsule, and for a guest's replica the same capsule
// rule from its shown figure (radius min(45, half height), centred a half height above the feet), which the unit's
// FinishFigure sets. The spell effects a body carries are sized from it and the missiles aimed at its middle (CL-554:
// they read the actor's colliding bounds, and a replica has no collision, so on a guest every carried effect shrank
// to a 10 cm speck at the map's zero height and missiles homed on the map's origin). Other actors: their colliding
// bounds.
CURSEDLANDSUE_API void BodyBox(const AActor* Actor, FVector& OutCentre, FVector& OutExtent);
// ShowAllUnits is presentation only. Simulation and peer visibility keep their sight flags.
CURSEDLANDSUE_API bool DrawAll(const AActor& Body);
CURSEDLANDSUE_API void RefreshFogDrawing(UWorld* World);
// GitHub #172's fog fade, one step for a unit and a guest's replica (ONE-fog-fade): Shown moves towards 0 while
// fogged and 1 otherwise, the body hides when it has faded out, and the figure dithers by the larger of the spell
// stealth and the fade.
CURSEDLANDSUE_API void FogFadeStep(AActor& Body, UEIFigureComponent* Figure, float& Shown, bool bFogged, float SpellStealth, float Dt);
// Begin a visibility change on either seat. A body with no drawable transition goes straight to its final state.
CURSEDLANDSUE_API void SetFogVisibility(AActor& Body, UEIFigureComponent* Figure, float& Shown, bool bFogged,
    bool bScriptHidden, bool bWasFogged, bool bCanFade, float SpellStealth);
// One interpreter for loaded and live character records. Live updates invalidate
// only affected domains; they do not repeat load-time equipment/training work.
// The return value indicates character/menu content changed (not just live pools).
// CL-975: a character's progress from its record, for a loaded unit (AEIUnit::RestoreState) and a deployed or watched
// record alike. `bAuthority`: the record is the authority's, not a seat's view. The caller refits the limits: a load has
// them saved, a deployment works them out (AEIUnit::RefitTraining).
CURSEDLANDSUE_API void CarryCharacterFacts(AEIUnit& Unit, const FEISavedUnit& Record, bool bCharacter, bool bExperience, bool bAuthority);
CURSEDLANDSUE_API bool ApplyCharacterRecord(AEIUnit& Unit, const FEISavedUnit& Record, bool Incremental);
// The saved body uses the permanent build. Temporary effects and story skins belong to the live figure.
CURSEDLANDSUE_API void CaptureLook(const AEIUnit& Unit, FEISavedUnit& Record);
CURSEDLANDSUE_API void RestoreLook(const FEISavedUnit& Record, FEIUnitSpawn& Spawn);
CURSEDLANDSUE_API void RestorePartyLook(const FEISavedUnit& Record, FEIUnitSpawn& Spawn, bool bLmp);
CURSEDLANDSUE_API ei::unitview::Name SavedName(const FEISavedUnit& Record);
CURSEDLANDSUE_API void SetSavedName(FEISavedUnit& Record, const FString& Shown, const ei::unitview::Name& Name);
CURSEDLANDSUE_API void RestoreName(AEIUnit& Unit, const FEISavedUnit& Record);
// Default character label only: fresh primary hero / newly authored Hero record.
// Never changes script/map name, identity, ownership, prototype or formation.
CURSEDLANDSUE_API bool SetCampaignHeroName(AEIUnit& Unit, const UObject* Context);
CURSEDLANDSUE_API bool SetCampaignHeroName(FEISavedUnit& Record, const UObject* Context);
// The open campaign's hero as the game names him (CampaignState.hero_name): Kir in Lost in Astral, else Zak's title.
CURSEDLANDSUE_API FString CampaignHeroName(const UObject* Context);
CURSEDLANDSUE_API FString StoryLabel(FString Name, int32 Skin);
CURSEDLANDSUE_API FString LocalizedName(const AEIUnit& Unit);
CURSEDLANDSUE_API FString LocalizedName(const ei::unitview::Record& View, const UObject* Context);
// CL-520: "Help %s up" for a unit's view record on every seat (a guest's view, the host's ReadNative of its unit),
// named by LocalizedName as the unit panel and the faces name it (EIRevive.cpp).
CURSEDLANDSUE_API FString RevivePrompt(const FString& Name);
CURSEDLANDSUE_API FString RevivePrompt(const ei::unitview::Record& View, const UObject* Context);
// Single-seat portrait identity for a local actor. Network views carry their registered identity.
CURSEDLANDSUE_API ei::unitview::Record ReadLocalPortrait(const AEIUnit& Unit);
// Explicit identity/name metadata comes from the local campaign or authenticated
// session registry. Never infer network ownership from bPlayerUnit/actor order.
// Values are copied on the game thread; the result holds no gameplay object.
CURSEDLANDSUE_API ei::unitview::Record ReadNative(const AEIUnit& Unit,
    ei::unitview::Identity Identity, ei::unitview::Name Name, bool VisibleToViewer);
}
