#pragma once
#include "CoreMinimal.h"
#include "EIFormats_directpose.h"
#include "EICoopTypes.generated.h"

USTRUCT()
struct FEICoopManifest
{
    GENERATED_BODY()
    UPROPERTY() int32 Protocol = 3;
    UPROPERTY() FString Campaign;
    UPROPERTY() FString Content;
    UPROPERTY() FString Rules;
    // GH-307: the seat's mod setup (EIMods::CaptureConfig, ModStore.snapshot); the join matches its gameplay
    // packages and their options' values (EIMods::JoinRefusal), not the profile's name or cosmetic packages.
    UPROPERTY() FString Mods;
    // PAR-fc398c1: what the host runs, session.gd's lobby event: "lmp:<base>" or "coop". Not part of the edition.
    UPROPERTY() FString Lobby;
};
USTRUCT()
struct FEICoopLook
{
    GENERATED_BODY()
    UPROPERTY() FString Prototype;
    UPROPERTY() FString Template;
    UPROPERTY() FString Texture;
    UPROPERTY() FVector Complexion = FVector(.5);
    UPROPERTY() TArray<FString> Parts;
    UPROPERTY() bool OwnArmors = false;
    UPROPERTY() bool OwnWeapons = false;
    UPROPERTY() bool Peaceful = false;  // ei::unitview::Appearance::peaceful
    UPROPERTY() bool PreserveFace = false;  // ei::unitview::Appearance::preserveFace (CL-394)
    UPROPERTY() int32 Skin = -1;  // ei::unitview::Appearance::skin (GitHub #311)
    UPROPERTY() FString Voice;  // ei::unitview::Appearance::voice (AUD-5a0db2b)
    UPROPERTY() TArray<FString> Armors;
    UPROPERTY() TArray<FString> Weapons;
    UPROPERTY() FString PortraitTemplate;
    UPROPERTY() FString PortraitTexture;
    UPROPERTY() FVector PortraitComplexion = FVector(.5);
};
USTRUCT()
struct FEICoopSpellNeed
{
    GENERATED_BODY()
    UPROPERTY() FString Skill;
    UPROPERTY() int32 Have = 0;
    UPROPERTY() int32 Need = 0;
};
USTRUCT()
struct FEICoopKnownSpell
{
    GENERATED_BODY()
    UPROPERTY() FString Code;
    UPROPERTY() bool Usable = false;
    UPROPERTY() TArray<FEICoopSpellNeed> Needs;  // ei::unitview::SpellNeed: what an unusable spell lacks
};
USTRUCT()
struct FEICoopPartShape
{
    GENERATED_BODY()
    UPROPERTY() float Maximum = 0;
    UPROPERTY() float Lethal = 0;
    UPROPERTY() int32 Type = -1;
    UPROPERTY() int32 Sever = 0;
};
USTRUCT()
struct FEICoopPartMotion
{
    GENERATED_BODY()
    UPROPERTY() float Health = 0;
    UPROPERTY() int32 State = 0;
};
USTRUCT()
struct FEICoopViewMetadata
{
    GENERATED_BODY()
    UPROPERTY() int64 Entity = 0;
    UPROPERTY() int64 Version = 0;
    UPROPERTY() int32 Owner = -1;
    UPROPERTY() uint8 NameKind = 0;
    UPROPERTY() FString NameValue;
    UPROPERTY() bool Party = false;
    UPROPERTY() bool HasBody = false;
    UPROPERTY() uint8 EnabledActions = 0;
    UPROPERTY() uint8 TargetTraits = 0;
    UPROPERTY() int64 BodyOwner = -1;  // an LMP body's player (AUD-2f31b03)
    UPROPERTY() int32 Level = 0;       // Game.unit_level (PAR-740417a)
    UPROPERTY() float Sight = 0;       // a party unit's sight reach, metres (CL-660)
    UPROPERTY() float WeaponRange = 0;
    UPROPERTY() float WeaponReach = 0;
    UPROPERTY() bool Ranged = false;
    UPROPERTY() float MaxHealth = 0;
    UPROPERTY() float MaxStamina = 0;
    UPROPERTY() float Radius = 0;
    UPROPERTY() bool HasPanelScale = false;
    UPROPERTY() float InfoScale = 1;
    UPROPERTY() float Altitude = 0;
    UPROPERTY() int32 LegSegment = 0;
    UPROPERTY() int32 FootprintType = -1;
    UPROPERTY() bool FirstStepRight = false;
    UPROPERTY() float Detonation = 0;
    UPROPERTY() FEICoopPartShape Body[6];
    UPROPERTY() TArray<FEICoopKnownSpell> Spells;
    UPROPERTY() TArray<FString> Belt;
    UPROPERTY() FEICoopLook Look;
};
// The resolved lower animation layer at the same host timestamp as the upper clip.
USTRUCT()
struct FEIFigureGait
{
    GENERATED_BODY()
    FString Clip;
    ei::directpose::State Pose;
    float Angle = 0, Speed = 0, ClockScale = 1;
    bool Moving = false, Running = false, Stride = false;

    bool Valid() const;
    bool Identical(const FEIFigureGait* Other, uint32 PortFlags) const;
    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& Success);
};

template<> struct TStructOpsTypeTraits<FEIFigureGait> : TStructOpsTypeTraitsBase2<FEIFigureGait>
{
    enum { WithNetSerializer = true, WithIdentical = true };
};

USTRUCT()
struct FEICoopMotion
{
    GENERATED_BODY()
    UPROPERTY() int64 Entity = 0;
    UPROPERTY() int64 MetadataVersion = 0;
    UPROPERTY() bool Visible = true;
    // Not shown because the fog took it (not a script's hide): the replica fades out as the host's unit (ONE-fog-fade).
    UPROPERTY() bool Fogged = false;
    UPROPERTY() bool HasBody = false;
    UPROPERTY() FEICoopPartMotion Body[6];
    UPROPERTY() FVector Feet = FVector::ZeroVector;
    UPROPERTY() float Yaw = 0;
    UPROPERTY() uint8 Stance = 0;
    // The gait run and Aggressive mode (unit.gd snapshot bits 23 and 13): the only copy a guest reads (CL-36).
    UPROPERTY() bool Run = false;
    UPROPERTY() bool Aggressive = true;
    UPROPERTY() float HP = 0;
    UPROPERTY() float Mana = 0;
    UPROPERTY() bool Dead = false;
    UPROPERTY() FString Clip;
    UPROPERTY() float Pose = 0;
    UPROPERTY() FEIFigureGait Gait;
    UPROPERTY() float Rate = 1;
    UPROPERTY() FString EyeIdleClip;
    UPROPERTY() bool InActionClip = false;
    UPROPERTY() uint8 CastStage = 0;  // ei::unitview::CastStage (the authority's order, independent of InActionClip)
    UPROPERTY() bool Steers = true;  // AEIUnit::DirectSteeringScale lets a stick walk it (CL-976)
    // The host's frame clock (FApp::GetCurrentTime) at capture; 0 from a sender
    // that has none. The guest plays poses back by it (ei::coop::PoseTimeline).
    UPROPERTY() double HostTime = 0;
    // A revival this unit is doing: 0 none, else 1 + its step (ei::play::reviveWire).
    UPROPERTY() uint8 ReviveStep = 0;
    UPROPERTY() bool AttackReady = false;
    UPROPERTY() uint32 DirectContacts = 0;
    // A packed row (EICoopViewWire.cpp): about half the bytes of the property-by-property form, so a big
    // fight's units are posed far more often within the same motion byte credit.
    bool NetSerialize(FArchive& Ar, UPackageMap* Map, bool& Success);
};
template<> struct TStructOpsTypeTraits<FEICoopMotion> : TStructOpsTypeTraitsBase2<FEICoopMotion>
{
    enum { WithNetSerializer = true };
};
USTRUCT()
struct FEICoopSpawn
{
    GENERATED_BODY()
    UPROPERTY() FEICoopMotion Motion;
    UPROPERTY() FEICoopViewMetadata View;
    // Existing direct appearance/pose component fixtures retain this API.
    // Protocol3 producer sends View.Look; baseline receiver requires View.Version>0.
    UPROPERTY() int32 Owner = -1;
    UPROPERTY() FString Prototype;
    UPROPERTY() FString Template;
    UPROPERTY() FString Texture;
    UPROPERTY() FVector Complexion = FVector(0.5);
    UPROPERTY() TArray<FString> Parts;
    UPROPERTY() TArray<FString> Armors;
    UPROPERTY() TArray<FString> Weapons;
};
