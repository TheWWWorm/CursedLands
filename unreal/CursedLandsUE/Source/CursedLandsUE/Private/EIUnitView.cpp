#include "EIUnitView.h"
#include "EIFormats_campgrants.h"
#include "EIFormats_ambient.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIPlayerController.h"
#include "EIPlayGameMode.h"
#include "EILmpHits.h"
#include "EICoopReplica.h"
#include "EIGameData.h"
#include "EIFormats_fog.h"
#include "EIUnitFog.h"
#include "EIScriptSubsystem.h"
#include "EIFormats_wounds.h"
#include "Components/CapsuleComponent.h"
#include "EngineUtils.h"

namespace EIUnitView
{
namespace
{
// CL-660: a party unit's vision range by the light (UEIUnitFogSubsystem::SightReachOf), in quarter metres so the record
// does not change with every step of the dusk; 0 without the authority's fog.
float SightReach(const AEIUnit& Unit)
{
    const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(&Unit);
    return Fog ? FMath::RoundToFloat(FMath::Max(0.f, Fog->SightReachOf(&Unit)) * 4.f) / 4.f : 0.f;
}
}
int32 ApplyWoundLevels(const ei::unitview::Record& View, UEIFigureComponent& Figure)
{
    ei::play::Body Body{};
    Body.empty = !View.hasBody;
    Body.maxHp = View.maxHealth;
    if (View.hasBody)
    {
        for (size_t I = 0; I < View.body.size(); ++I)
        {
            const auto& In = View.body[I];
            auto& Out = Body.parts[I];
            Out.type = In.type;
            Out.sever = In.sever;
            Out.lethal = In.lethal;
            Out.cur = In.current;
            Out.max = In.maximum;
            Out.state = In.state;
        }
    }
    Figure.ShowWounds(Body);  // the unit's own function (CL-972)
    return ei::play::severedMask(Body);  // the host's rule (CL-967); a part's `sever` names the damage that cuts it
}

void CaptureLook(const AEIUnit& Unit, FEISavedUnit& Record)
{
    Record.Prototype = Unit.Prototype;
    Record.MobName = Unit.MobName;
    Record.LookTemplate = Unit.SpawnRecord.Template;
    Record.LookTexture = Unit.SpawnRecord.Texture;
    Record.LookParts = Unit.SpawnRecord.Parts;
    Record.LookComplexion = Unit.SpawnRecord.Complexion;
}

void RestoreLook(const FEISavedUnit& Record, FEIUnitSpawn& Spawn)
{
    Spawn.Prototype = Record.Prototype;
    Spawn.Name = Record.MobName;
    Spawn.Template = Record.LookTemplate;
    Spawn.Texture = Record.LookTexture;
    Spawn.Parts = Record.LookParts;
    Spawn.Complexion = Record.LookComplexion;
}

void RestorePartyLook(const FEISavedUnit& Record, FEIUnitSpawn& Spawn, bool bLmp)
{
    RestoreLook(Record, Spawn);
    // unit.gd figure_info and mp_character.gd reshape. Campaign heroes keep the authored
    // face even in a disguise (CL-50). Multiplayer heroes keep the player's chosen build.
    Spawn.bUsePrototypeFace = Record.Merc < 0 && !Record.bPetRecord && !bLmp;
    Spawn.bHasArmors = Spawn.bHasWeapons = !Record.bPending || Record.bGear;
    Spawn.Armors = Record.Armors;
    Spawn.Weapons = Record.Weapons;
}

void CarryCharacterFacts(AEIUnit& Unit, const FEISavedUnit& Record, bool bCharacter, bool bExperience, bool bAuthority)
{
    if (Record.ExtraSkills.Num() == 3) Unit.ExtraSkills = Record.ExtraSkills;
    else if (bCharacter) Unit.ExtraSkills.Reset();
    if (bExperience)
    {
        Unit.Experience = Record.Experience;
        Unit.TotalExperience = Unit.Stats.TotalExperience = Record.TotalExperience;
        Unit.ExperienceDebt = Record.ExperienceDebt;
        if (bAuthority) Unit.LuaPartyVars = Record.LuaPartyVars;
    }
    if (!bCharacter) return;
    if (Record.bSpells) Unit.Spells = Record.Spells;
    if (Record.Skills.Num() == ei::play::SkillCount)
    {
        Unit.Skills = Record.Skills;
        Unit.TrainedPerks = Record.TrainedPerks;
        // CL-592: the record's reset baseline (a GH-310 preset hero's starting skills) goes with its training.
        Unit.StartingPerks = Record.StartingPerks;
        Unit.StartingSkills = Record.StartingSkills.Num() == ei::play::SkillCount ? Record.StartingSkills : TArray<int32>();
    }
    if (Record.Grants.Num() == 3)
    {
        Unit.GrantStr = Record.Grants[0];
        Unit.GrantDex = Record.Grants[1];
        Unit.GrantInt = Record.Grants[2];
    }
    Unit.TrainingRefundCredit = Record.TrainingRefundCredit;  // AUD-4ae3f87
    // The clerk's receipt. A guest's hero deployed from its record had lost it, and EICampGrants::CatchUp reads it.
    if (bAuthority) Unit.CampChoice = UTF8_TO_TCHAR(ei::campgrants::encode(ei::campgrants::sanitize(TCHAR_TO_UTF8(*Record.CampChoice))).c_str());
}

bool ApplyCharacterRecord(AEIUnit& Unit, const FEISavedUnit& Record, bool Incremental)
{
    // Full deployments build a fresh hero before applying its saved wounds.
    // Incremental view snapshots carry no authority over party script state.
    bool Changed = Record.bSpells && (!Incremental || Unit.Spells != Record.Spells);
    const bool HasSkills = Record.Skills.Num() == ei::play::SkillCount;
    if (Record.bSpells) Unit.Spells = Record.Spells;
    if (!Incremental) Unit.LuaPartyVars = Record.LuaPartyVars;
    // A record's voice is the character's (AUD-5a0db2b); a record without one keeps the unit's.
    if (!Record.Voice.IsEmpty() && Unit.SpawnRecord.Voice != Record.Voice) {Unit.SpawnRecord.Voice = Record.Voice;Changed = true;}
    if (!Record.DisplayName.IsEmpty())
    {
        Changed |= Unit.DisplayName != Record.DisplayName;
        RestoreName(Unit, Record);
    }
    const bool Items = Record.bItems && (!Incremental || Unit.QuickItems != Record.QuickItems || Unit.QuestItems != Record.QuestItems);
    if (Items)
    {
        Unit.QuickItems = Record.QuickItems;Unit.QuestItems = Record.QuestItems;Changed = true;
    }
    const bool Gear = Record.bGear && (!Incremental || Unit.Armors != Record.Armors || Unit.Weapons != Record.Weapons);
    if (Record.bGear)
    {
        Changed |= Gear || Unit.ArmorWear != Record.ArmorWear || Unit.WeaponWear != Record.WeaponWear
            || Unit.WeaponSlots != Record.WeaponSlots || Unit.WeaponInstances != Record.WeaponInstances
            || Unit.WeaponCellInstances != Record.WeaponCellInstances;
        if (Gear) {Unit.Armors = Record.Armors;Unit.Weapons = Record.Weapons;}
        Unit.ArmorWear = Record.ArmorWear;Unit.WeaponWear = Record.WeaponWear;
        Unit.ArmorWear.SetNum(Unit.Armors.Num());Unit.WeaponWear.SetNum(Unit.Weapons.Num());
        if (Incremental) Unit.RestoreWeaponCellInstances(Record);
        else
        {
            Unit.WeaponInstances.Reset();Unit.WeaponCellInstances.Reset();
            Unit.WeaponSlots = Record.WeaponSlots;Unit.EnsureWeaponCellInstances();
        }
    }
    const bool HasGrants = Record.Grants.Num() == 3;
    const bool Training = (HasSkills || HasGrants) && (!Incremental
        || (HasSkills && (Unit.Skills != Record.Skills || Unit.TrainedPerks != Record.TrainedPerks || Unit.TrainingRefundCredit != Record.TrainingRefundCredit))
        || (HasGrants && (Unit.GrantStr != Record.Grants[0] || Unit.GrantDex != Record.Grants[1] || Unit.GrantInt != Record.Grants[2]))
        || Unit.TotalExperience != Record.TotalExperience);
    if (HasSkills || HasGrants)
    {
        Changed |= Training || Unit.Experience != Record.Experience || Unit.ExperienceDebt != Record.ExperienceDebt;
        CarryCharacterFacts(Unit, Record, true, true, !Incremental);
    }
    // Training recomputes equipment too. Apply both domains exactly once.
    if (Training) Unit.RefitTraining();
    else if (Gear) Unit.RefreshEquipment();
    else if (Items) Unit.RefreshLoad();
    if (Incremental) {Unit.HP = Record.HP;Unit.Mana = Record.Mana;}
    return Changed;
}

FVector Presentation::FigurePointFromCentre(const FVector& Local) const
{
    return Figure->GetRelativeTransform().TransformPosition(Local)
        - Actor->GetActorTransform().InverseTransformPosition(Centre());
}
bool Presentation::PartPoint(const TCHAR* Name, FVector& Point) const
{
    float RadiusCm=0;return Figure && Figure->PartPoint(Name,Point,RadiusCm);
}
FString Presentation::EyeIdleClip() const
{
    if (const auto* Unit = Cast<AEIUnit>(Actor)) return Unit->EyeIdleClip();
    if (const auto* Replica = Cast<AEICoopReplica>(Actor)) return Replica->EyeIdleClip;
    return {};
}
namespace
{
// A prototype's race type, read once per database (a replica carries only its prototype's name).
int32 PrototypeRace(const UObject* Context, const FString& Prototype)
{
    UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
    if (!Data || !Data->IsOpen() || Prototype.IsEmpty()) return 0;
    static const void* Db = nullptr;
    static TMap<FString, int32> Races;
    if (Db != Data->Game().db.get()) {Races.Reset();Db = Data->Game().db.get();}
    if (const int32* Known = Races.Find(Prototype)) return *Known;
    return Races.Add(Prototype, Data->UnitStats(Prototype).RaceType);
}
}

bool BonePoint(const AActor* Actor, int32 Bone, FVector& OutLocation, float* OutRadiusM)
{
    if (const auto* Unit = Cast<AEIUnit>(Actor))
    {
        if (Bone != INDEX_NONE) return Unit->BonePoint(Bone, OutLocation, OutRadiusM);
        OutLocation = Unit->FeetLocation();
        return true;
    }
    Presentation View;
    if (!ReadPresentation(const_cast<AActor*>(Actor), View)) return false;
    if (Bone == INDEX_NONE) {OutLocation = View.Feet;return true;}
    return FigureBonePoint(View.Figure, PrototypeRace(Actor, View.Prototype()), Bone, OutLocation, OutRadiusM);
}

void BodyBox(const AActor* Actor, FVector& OutCentre, FVector& OutExtent)
{
    OutCentre = OutExtent = FVector::ZeroVector;
    if (!Actor) return;
    if (const auto* Unit = Cast<AEIUnit>(Actor))
    {
        // The unit's own body (its colliding bounds were this capsule alone, also after death turned it off).
        const UCapsuleComponent* Capsule = Unit->GetCapsuleComponent();
        const float R = Capsule->GetScaledCapsuleRadius(), H = Capsule->GetScaledCapsuleHalfHeight();
        OutCentre = Capsule->GetComponentLocation();
        OutExtent = FVector(R, R, H);
        return;
    }
    if (const auto* Replica = Cast<AEICoopReplica>(Actor))
    {
        const float H = Replica->VisualHalfHeight(), R = FMath::Min(45.0f, H);
        OutCentre = Replica->GetActorLocation() + FVector(0.0, 0.0, H);
        OutExtent = FVector(R, R, H);
        return;
    }
    Actor->GetActorBounds(true, OutCentre, OutExtent);
}

FString RigName(const FString& Template)
{
    FString Rig = Template.ToLower();
    int32 Slash = INDEX_NONE;
    if (Rig.FindLastChar(TEXT('/'), Slash)) Rig.RightChopInline(Slash + 1);
    return Rig;
}

bool CastPoint(const AActor* Actor, FVector& OutLocation)
{
    struct FCastPart
    {
        const TCHAR* Rig;
        const TCHAR* Part;
        FVector Extent;  // EI axes
    };
    static const FCastPart Parts[] = {
        {TEXT("unmodg"), TEXT("hd"), FVector(0, -0.25, 1)}, {TEXT("unmoto"), TEXT("jaw-bone"), FVector(0, -1, 1)},
        {TEXT("unanwiba"), TEXT("chelust"), FVector(0, -1, 1)}, {TEXT("unmobe0"), TEXT("bd"), FVector(0, -1, 0.25)},
        {TEXT("unmobe1"), TEXT("bd"), FVector(0, -1, 0.25)}, {TEXT("unmosh"), TEXT("hd"), FVector(0, -1, 0)},
        {TEXT("unmoun"), TEXT("hd"), FVector(0, -1, 1)}, {TEXT("unmoba1"), TEXT("diamond00"), FVector::ZeroVector},
        {TEXT("unmori"), TEXT("rh3.staff00"), FVector(0, -1, 0)}, {TEXT("unmodr"), TEXT("rh3.tube00"), FVector(0, 1, 0)},  // the rig's dotted names (AUD-a78cd8c)
        {TEXT("unmosu"), TEXT("rh3"), FVector::ZeroVector}, {TEXT("unmomi"), TEXT("lh3"), FVector::ZeroVector},
        {TEXT("unmocu"), TEXT("rh4"), FVector(-1, 0, 0)}, {TEXT("unmowi"), TEXT("bd01"), FVector::ZeroVector},
        // CL-546: the deer (Lost in Astral's undead stag) casts from its antlers on its head, not from its body's
        // pivot on its back.
        {TEXT("unanwide"), TEXT("hd"), FVector(0, 0, 1)},
    };
    Presentation View;
    if (!ReadPresentation(const_cast<AActor*>(Actor), View)) return false;
    if (const UEIFigureComponent* Figure = View.Figure)
    {
        // The rig's own name: an expansion figure's template carries its asset prefix ("arena-lia/unanwide", CL-546),
        // as unit_model.gd keeps the prefix in _asset_template and the bare name in template.
        const FString Rig = RigName(Figure->Template());
        for (const FCastPart& P : Parts)
        {
            if (Rig == P.Rig && Figure->PartBoxPoint(P.Part, P.Extent, OutLocation))
            {
                return true;
            }
        }
    }
    return BonePoint(Actor, 0, OutLocation);
}

FVector FeetOf(const AActor* Actor)
{
    if (const auto* Unit = Cast<AEIUnit>(Actor)) return Unit->FeetLocation();
    return Actor ? Actor->GetActorLocation() : FVector::ZeroVector;
}

bool DrawAll(const AActor& Body)
{
    const auto* Script = UEIScriptSubsystem::Get(&Body);
    return Script && Script->ShowAllUnits();
}

void RefreshFogDrawing(UWorld* World)
{
    // A stationary unit may never get another pose. Refresh the existing fogged bodies now.
    auto Refresh = [](AActor& Body, UEIFigureComponent* Figure, float& Shown, bool bHidden, const ei::spells::Buffs& Effects)
    {
        SetFogVisibility(Body, Figure, Shown, true, bHidden, true, false, ei::spells::figureStealth(Effects));
    };
    for (TActorIterator<AEIUnit> It(World); It; ++It)
        if (It->bFogged) Refresh(**It, It->Figure, It->FogShown, It->bScriptHidden || It->bShotHidden, It->Buffs);
    for (TActorIterator<AEICoopReplica> It(World); It; ++It)
        if (It->bFogShownFogged) Refresh(**It, It->Figure, It->FogShown, false, It->Effects);
}

void FogFadeStep(AActor& Body, UEIFigureComponent* Figure, float& Shown, bool bFogged, float SpellStealth, float Dt)
{
    if (bFogged && DrawAll(Body)) bFogged = false;
    const float Was = Shown;
    Shown = ei::fog::fadeStep(Shown, bFogged, Dt);
    if (bFogged && Shown <= 0.0f && Was > 0.0f && !Body.IsHidden()) Body.SetActorHiddenInGame(true);
    // The fully fogged body draws no pixels. Apply the current dither when the body first becomes visible.
    if (bFogged && Shown <= 0.f && Body.IsHidden()) return;
    if (Figure) Figure->SetStealth(FMath::Max(SpellStealth, 1.0f - Shown));
}

void SetFogVisibility(AActor& Body, UEIFigureComponent* Figure, float& Shown, bool bFogged,
    bool bScriptHidden, bool bWasFogged, bool bCanFade, float SpellStealth)
{
    if (bFogged && DrawAll(Body))
    {
        bFogged = false;
        bCanFade = false;
    }
    if (bScriptHidden || !bCanFade)
    {
        Shown = bFogged ? 0.f : 1.f;
        Body.SetActorHiddenInGame(bScriptHidden || bFogged);
        if (!bScriptHidden || !bCanFade) FogFadeStep(Body, Figure, Shown, bFogged, SpellStealth, 0.f);
    }
    else if (bFogged && Shown <= 0.f && !Body.IsHidden())
    {
        // Sight can be lost on the same frame the reveal began.
        Body.SetActorHiddenInGame(true);
    }
    else if (!bFogged && Body.IsHidden())
    {
        Shown = bWasFogged ? 0.f : 1.f;
        Body.SetActorHiddenInGame(false);
        FogFadeStep(Body, Figure, Shown, false, SpellStealth, 0.f);
    }
}

FString Presentation::Prototype() const
{
    if (const auto* Unit = Cast<AEIUnit>(Actor)) return Unit->Prototype;
    if (const auto* Replica = Cast<AEICoopReplica>(Actor))
        if (const auto* View = Replica->ReadView()) return UTF8_TO_TCHAR(View->appearance.prototype.c_str());
    return {};
}
FString Presentation::VoicePrototype() const
{
    // One rule for a unit and a guest's replica (ei::unitview::voicePrototype, AUD-5a0db2b).
    if (const auto* Unit = Cast<AEIUnit>(Actor)) return Unit->VoicePrototype();
    if (const auto* Replica = Cast<AEICoopReplica>(Actor))
        if (const auto* View = Replica->ReadView()) return UTF8_TO_TCHAR(ei::unitview::voicePrototype(View->appearance).c_str());
    return {};
}
bool Presentation::InActionClip() const
{
    if (const auto* Unit = Cast<AEIUnit>(Actor)) return Unit->InActionClip();
    if (const auto* Replica = Cast<AEICoopReplica>(Actor)) return Replica->bInActionClip;
    return false;
}
ei::unitview::Combat ReadCombat(const AEIUnit& Unit)
{
    const auto* AI=Cast<AEIUnitAI>(Unit.GetController());
    ei::unitview::Combat Value;
    Value.range=Unit.Stats.Range;Value.reach=Unit.Stats.Reach;Value.ranged=Unit.Stats.bRanged;
    Value.ready=AI && Unit.IsAlive() && !AI->DirectInputBusy();
    Value.contacts=AI?uint32(AI->DirectContacts):0;
    return Value;
}
ei::unitview::Combat Presentation::CombatState() const
{
    if(const auto* Unit=Cast<AEIUnit>(Actor))return ReadCombat(*Unit);
    if(const auto* Replica=Cast<AEICoopReplica>(Actor))if(const auto* View=Replica->ReadView())return View->combat;
    return {};
}
bool ReadPresentation(AActor* Actor, Presentation& Out, EDetail Detail)
{
    Out = {};
    if (!IsValid(Actor) || Actor->IsActorBeingDestroyed()) return false;
    if (auto* Unit = Cast<AEIUnit>(Actor))
    {

        Out.Actor = Unit;Out.Figure = Unit->Figure;
        Out.Feet = Unit->FeetLocation();
        Out.HalfHeight = Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
        Out.Alive = Unit->IsAlive();
        Out.Health = Unit->HP; Out.MaxHealth = Unit->Stats.MaxHP;
        Out.Visible = !Unit->IsHidden() && !Unit->bScriptHidden && !Unit->bFogged;
        Out.PlayerUnit = Out.Party = Unit->bPlayerUnit;
        Out.Stance = uint8(Unit->Stance);
        if (Detail == EDetail::Body) return true;
        Out.Radius = Unit->BodyRadius();
        Out.Moving = ei::ambient::shownMoving(Unit->GetVelocity().Size2D());
        Out.Silenced = ei::spells::buffSilenced(Unit->Buffs);
        Out.BodyOwner = Unit->LmpBodyOwner;
        Out.FogHidden = Unit->IsHidden() && Unit->bFogged && !Unit->bScriptHidden;
        Out.Sight = Unit->bPlayerUnit ? SightReach(*Unit) : 0.f;
        Out.Conspicuity = Unit->VisFactor();
        Out.Ground = {Unit->Stats.LegSegment,Unit->Stats.FootprintType,Unit->Stats.bFirstStepRight,Unit->Stats.Detonation};
        return true;
    }
    if (auto* Replica = Cast<AEICoopReplica>(Actor))
    {
        const auto* View = Replica->ReadView();
        if (!View) return false;
        Out.Actor = Replica;Out.Figure = Replica->Figure;
        // Read shown transforms, not the newest received pose ahead of playback.
        Out.Feet = Replica->GetActorLocation();Out.HalfHeight = Replica->VisualHalfHeight();
        Out.Alive = View->alive;Out.Visible = View->visible && !Replica->IsHidden();
        Out.Health = View->health; Out.MaxHealth = View->maxHealth;
        Out.PlayerUnit = View->party || View->identity.owner >= 0;
        Out.Party = View->party;
        Out.Stance = View->stance;
        if (Detail == EDetail::Body) return true;
        Out.FogHidden = Replica->IsHidden() && Replica->bFogShownFogged;
        // The host's sight reach on the record; the walker's visibility by the same stance rule (a walker casts nothing).
        Out.Sight = View->sight;Out.Conspicuity = ei::play::visFactor(View->stance, false);
        Out.Radius = View->radius;Out.Ground = View->ground;
        Out.Moving = Replica->IsMoving();
        Out.Silenced = ei::spells::buffSilenced(Replica->Effects);  // the host's effect ledger, read by the same rule
        Out.BodyOwner = View->bodyOwner;
        return true;
    }
    return false;
}

void ForEachPresentation(UWorld& World, TFunctionRef<void(const Presentation&)> Visit)
{
    Presentation View;
    for (TActorIterator<AEIUnit> It(&World); It; ++It)
        if (ReadPresentation(*It, View)) Visit(View);
    for (TActorIterator<AEICoopReplica> It(&World); It; ++It)
        if (ReadPresentation(*It, View)) Visit(View);
}
namespace
{
std::array<float, 3> UnitViewFloatArray(const FVector& Value)
{
    return {float(Value.X), float(Value.Y), float(Value.Z)};
}
std::vector<std::string> UnitViewStrings(const TArray<FString>& Values)
{
    std::vector<std::string> Result;
    Result.reserve(Values.Num());
    for (const FString& Value : Values)
        Result.emplace_back(TCHAR_TO_UTF8(*Value));
    return Result;
}
}
namespace
{
// Orders, spells and belt are gameplay a portrait never reads: the HUD reads a portrait per hero on every draw, and
// eight spell usability checks each (AUD-af95e7c). ReadNative fills them; the portrait read leaves them empty.
ei::unitview::Record ReadUnit(const AEIUnit& Unit, ei::unitview::Identity Identity, ei::unitview::Name Name,
                              bool VisibleToViewer, bool Gameplay);
}

// The authoritative command bits are read locally and sent to the other seat.
uint8 EnabledActions(const AEIUnit& Unit)
{
    using namespace ei::unitview;
    if (!Unit.bPlayerUnit || !Unit.IsAlive()) return 0;
    uint8 Actions = 0;
    auto Available = [&](Action Kind, const char* Order)
    {
        if (AEIPlayerController::Obeys(&Unit, Order)) Actions |= bit(Kind);
    };
    Available(Action::Move, "move");
    Available(Action::Stop, "stop");
    Available(Action::Attack, "attack");
    if (!Unit.CannotCast()) Available(Action::Cast, "cast");
    return Actions;
}

ei::unitview::CastStage CastStageOf(const AEIUnit& Unit)
{
    using ei::unitview::CastStage;
    const auto* AI = Unit.bPlayerUnit && Unit.IsAlive() ? Cast<AEIUnitAI>(Unit.GetController()) : nullptr;
    if (!AI || !AI->IsCasting()) return CastStage::Idle;
    return AI->CastPhaseNow() >= 2 && Unit.Figure ? CastStage::Playing : CastStage::Queued;
}

// A field spell list borrows just the caster's data. Reading a shortcut checks
// one slot. Only the replicated record needs all the missing skill lists.
CasterView ReadSpells(const AActor* Actor)
{
    if (const auto* Unit = Cast<AEIUnit>(Actor)) return {Unit->HasTraining() ? Unit : nullptr, nullptr, Unit->Figure.Get()};
    if (const auto* Replica = Cast<AEICoopReplica>(Actor)) return {nullptr, Replica->ReadView(), Replica->Figure.Get()};
    return {};
}

ei::unitview::CastStage CasterView::Stage() const
{
    return Local ? CastStageOf(*Local) : Published ? Published->castStage : ei::unitview::CastStage::Idle;
}

int32 CasterView::Num() const
{
    return FMath::Min(8, Local ? Local->Spells.Num() : Published ? int32(Published->spells.size()) : 0);
}

FString CasterView::Code(int32 Slot) const
{
    return Local ? Local->Spells[Slot] : FString(UTF8_TO_TCHAR(Published->spells[size_t(Slot)].code.c_str()));
}

int32 CasterView::Find(const FString& Spell) const
{
    // Game.pending_target looks up the code again within the eight displayed slots.
    for (int32 Slot = 0; Has(Slot); ++Slot)
        if (Code(Slot) == Spell) return Slot;
    return INDEX_NONE;
}

bool CasterView::Usable(int32 Slot) const
{
    return Local ? Local->CanUseSpell(Local->Spells[Slot]) : Published->spells[size_t(Slot)].usable;
}

std::vector<ei::unitview::SpellNeed> CasterView::Needs(int32 Slot) const
{
    return Local ? Local->SpellNeeds(Local->Spells[Slot]) : Published->spells[size_t(Slot)].needs;
}

void CasterView::CopyTo(std::vector<ei::unitview::KnownSpell>& Out, bool bIncludeNeeds) const
{
    Out.clear();
    Out.reserve(Num());
    for (int32 I = 0; I < Num(); ++I)
    {
        const bool bUsable = Usable(I);
        Out.push_back({Local ? TCHAR_TO_UTF8(*Local->Spells[I]) : Published->spells[size_t(I)].code, bUsable, {}});
        if (!bUsable && bIncludeNeeds) Out.back().needs = Needs(I);
    }
}

bool PartyHero(const AEIUnit& Unit, const AEIPlayerController* Asker)
{
    // A released actor can keep bPlayerUnit and the old owner for a frame. Only the
    // authority can tell whether it still has a party record. Publish that answer.
    const UWorld* World = Unit.GetWorld();
    if (!World || Unit.IsActorBeingDestroyed() || !Unit.IsPartyHero() || Unit.LmpBodyOwner >= 0) return false;
    const auto InParty = [&Unit, World](const AEIPlayerController* Player)
    {
        return IsValid(Player) && Player->GetWorld() == World && Player->PartyUnits().ContainsByPredicate(
            [&Unit](const TWeakObjectPtr<AEIUnit>& Member) { return Member.Get() == &Unit; });
    };
    if (InParty(Asker)) return true;
    if (const auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>(); Mode && Mode->Party.Contains(&Unit)) return true;
    for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
        if (InParty(Cast<AEIPlayerController>(It->Get()))) return true;
    // The guest hero or hire may belong to another player even when absent from the local list.
    return EILmp::HumanPlayerOf(Unit) > 0;
}

uint8 TargetTraits(const AEIUnit& Unit, const AEIPlayerController* Asker)
{
    using namespace ei::unitview;
    return (Unit.IsLootable()?trait(TargetTrait::Lootable):0)
        | (PartyHero(Unit, Asker)?trait(TargetTrait::PartyHero):0);
}

ei::unitview::Record ReadLocalPortrait(const AEIUnit& Unit)
{
    return ReadUnit(Unit, {uint64(Unit.GetUniqueID()), 1, 1, -1},
        {ei::unitview::NameKind::Literal, TCHAR_TO_UTF8(*Unit.DisplayName)}, true, false);
}

ei::unitview::Record ReadNative(const AEIUnit& Unit, ei::unitview::Identity Identity,
                               ei::unitview::Name Name, bool VisibleToViewer)
{
    return ReadUnit(Unit, Identity, MoveTemp(Name), VisibleToViewer, true);
}

void ReadMember(const AEIUnit& Unit, ei::unitview::Identity Identity, bool VisibleToViewer, ei::unitview::Record& View, bool WithActions)
{
    View.identity = Identity;
    View.party = Unit.bPlayerUnit;
    View.enabledActions = WithActions ? EnabledActions(Unit) : 0;
    View.level = FMath::Max(0, Unit.Level());
    View.alive = Unit.IsAlive();
    // Camera/render-only hiding must not remove an owned hero's HUD portrait.
    // World hit tests separately respect render visibility; this is knowledge.
    View.visible = VisibleToViewer && !Unit.bScriptHidden && !Unit.bFogged;
    View.health = Unit.HP < 0 ? 0.f : Unit.HP;
    View.maxHealth = Unit.Stats.MaxHP;
    const FVector Feet = Unit.FeetLocation();
    View.feet = {Feet.X, Feet.Y, Feet.Z};
    View.stance = uint8(Unit.Stance);
    View.run = Unit.bGaitRun;View.aggressive = Unit.bAggressive;
}

namespace
{
ei::unitview::Record ReadUnit(const AEIUnit& Unit, ei::unitview::Identity Identity, ei::unitview::Name Name,
                              bool VisibleToViewer, bool Gameplay)
{
    using namespace ei::unitview;
    Record View;
    ReadMember(Unit, Identity, VisibleToViewer, View, Gameplay);
    View.name = MoveTemp(Name);
    View.combat = ReadCombat(Unit);
    View.targetTraits = TargetTraits(Unit);
    View.bodyOwner = Unit.LmpBodyOwner >= 0 ? Unit.LmpBodyOwner : -1;
    View.sight = Unit.bPlayerUnit ? SightReach(Unit) : 0.f;
    View.stamina = Unit.Mana < 0 ? 0.f : Unit.Mana;
    View.maxStamina = Unit.Stats.MaxMana;
    View.radius = Unit.BodyRadius(); // Native presentation/picking is in cm.
    View.hasPanelScale = FMath::IsFinite(Unit.Stats.InfoScale) && Unit.Stats.InfoScale > 0 && FMath::IsFinite(Unit.Stats.Altitude);
    View.infoScale = View.hasPanelScale ? Unit.Stats.InfoScale : 1;
    View.altitude = View.hasPanelScale ? Unit.Stats.Altitude : 0;
    View.yaw = Unit.GetActorRotation().Yaw;
    View.ground ={Unit.Stats.LegSegment,Unit.Stats.FootprintType,Unit.Stats.bFirstStepRight,Unit.Stats.Detonation};
    View.hasBody = !Unit.Body.empty;
    if (View.hasBody)
        for (size_t I = 0; I < View.body.size(); ++I)
        {
            const auto& Part = Unit.Body.parts[I];
            View.body[I] = {Part.cur, Part.max, Part.lethal, Part.state, Part.type, Part.sever};
        }
    if (Gameplay)
    {
        View.castStage = CastStageOf(Unit);
        // An owned character publishes the same slots its player can use. An
        // unowned creature's full inspection record still includes its spells.
        const CasterView Slots = View.party && Identity.owner >= 0 ? ReadSpells(&Unit) : CasterView{&Unit};
        Slots.CopyTo(View.spells, View.party);
        for (int32 I = 0; I < FMath::Min(8, Unit.QuickItems.Num()); ++I)
            View.belt.emplace_back(TCHAR_TO_UTF8(*Unit.QuickItems[I]));
    }
    View.appearance.prototype = TCHAR_TO_UTF8(*Unit.Prototype);
    View.appearance.voice = TCHAR_TO_UTF8(*Unit.SpawnRecord.Voice);
    View.appearance.model = TCHAR_TO_UTF8(*Unit.SpawnRecord.Template);
    View.appearance.texture = TCHAR_TO_UTF8(*Unit.SpawnRecord.Texture);
    View.appearance.complexion = UnitViewFloatArray(Unit.FigureComplexion());
    View.appearance.parts = UnitViewStrings(Unit.SpawnRecord.Parts);
    View.appearance.skin = Unit.SpawnRecord.Skin;  // a story NPC's plain face, decided by the host (GitHub #311)
    // Project the outfit the figure is using, including scripted and pet figures.
    if (const auto* Armors = Unit.ShownArmors())
    {
        View.appearance.ownArmors = true;
        View.appearance.armors = UnitViewStrings(*Armors);
    }
    if (const auto* Weapons = Unit.ShownWeapons())
    {
        View.appearance.ownWeapons = true;
        View.appearance.weapons = UnitViewStrings(*Weapons);
    }
    // What the host's figure shows: a guest's replica draws the same peaceful village look (AUD-d1e0c1b).
    View.appearance.peaceful = Unit.Figure && Unit.Figure->bPeacefulGear;
    // And its head fit (AEIUnit::SetupGear): a guest's replica fits the face as this figure does (CL-394).
    View.appearance.preserveFace = Unit.Figure && Unit.Figure->bPreserveFace;
    if (Unit.Figure)
    {
        if (!Unit.Figure->Template().IsEmpty())
            View.appearance.model = TCHAR_TO_UTF8(*Unit.Figure->Template());
        View.appearance.portraitModel = TCHAR_TO_UTF8(*Unit.Figure->PortraitFigure);
        View.appearance.portraitTexture = TCHAR_TO_UTF8(*Unit.Figure->PortraitTexture);
        View.appearance.portraitComplexion = UnitViewFloatArray(Unit.Figure->PortraitComplexion);
    }
    return View;
}
}
}
