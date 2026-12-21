#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIFigureComponent.h"
#include "EIUnitAI.h"
#include "EIGameEngine.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include <set>
#include "Net/RepLayout.h"
#include "UObject/CoreNet.h"

bool FEIFigureGait::Valid() const
{
    return Clip.IsEmpty() || (Clip.Len() <= 256 && FMath::IsFinite(Angle) && FMath::IsFinite(Speed) && Speed >= 0
        && FMath::IsFinite(ClockScale) && ClockScale >= 0 && FMath::IsFinite(Pose.phase) && Pose.phase >= 0
        && FMath::IsFinite(Pose.legYaw) && FMath::IsWithinInclusive(Pose.weight, 0.f, 1.f)
        && FMath::IsWithinInclusive(Pose.playbackDirection, -1.f, 1.f) && FMath::IsWithinInclusive(Pose.strideWeight, 0.f, 1.f));
}

bool FEIFigureGait::Identical(const FEIFigureGait* Other, uint32) const
{
    if (!Other) return Clip.IsEmpty();
    if (Clip != Other->Clip) return false;
    const auto& B = Other->Pose;
    return Clip.IsEmpty() || (Angle == Other->Angle && Speed == Other->Speed && ClockScale == Other->ClockScale
        && Moving == Other->Moving && Running == Other->Running && Stride == Other->Stride
        && Pose.phase == B.phase && Pose.weight == B.weight && Pose.legYaw == B.legYaw
        && Pose.playbackDirection == B.playbackDirection && Pose.strideWeight == B.strideWeight && Pose.reverse == B.reverse);
}

namespace
{
// A clip or eye-idle name: a packed length (at most 256, as ValidPose allows), one bit for whether any
// character needs 16 bits, then the characters. The usual ASCII clip name costs its length plus one byte.
void SerializeShortString(FArchive& Ar, FString& Value)
{
    uint32 Length = uint32(Value.Len());
    Ar.SerializeIntPacked(Length);
    if (Length > 256) { Ar.SetError(); return; }
    uint8 Wide = 0;
    if (Ar.IsSaving()) for (const TCHAR C : Value) Wide |= uint32(C) > 0x7f;
    Ar.SerializeBits(&Wide, 1);
    if (Ar.IsError()) return;
    if (Ar.IsLoading()) Value = FString::ChrN(int32(Length), TEXT(' '));
    TArray<TCHAR, FString::AllocatorType>& Chars = Value.GetCharArray();
    for (uint32 I = 0; I < Length && !Ar.IsError(); ++I)
    {
        uint16 C = uint16(Chars[int32(I)]);
        if (Wide) Ar << C;
        else { uint8 B = uint8(C); Ar << B; C = B; }
        if (Ar.IsLoading()) Chars[int32(I)] = TCHAR(C);
    }
}
}  // namespace

bool FEICoopMotion::NetSerialize(FArchive& Ar, UPackageMap* Map, bool& Success)
{
    // Every field of the property form, losslessly except Feet (single precision: well under a millimetre
    // across any map). Body travels only when it says anything; the usual Rate 1 and empty eye clip are bits.
    uint64 Id = uint64(Entity), Version = uint64(MetadataVersion);
    Ar.SerializeIntPacked64(Id);
    Ar.SerializeIntPacked64(Version);
    bool bBody = HasBody;
    if (Ar.IsSaving()) for (const auto& Part : Body) bBody |= Part.Health != 0 || Part.State != 0;
    uint8 Flags = uint8(Visible) | uint8(HasBody) << 1 | uint8(Dead) << 2 | uint8(InActionClip) << 3 | uint8(AttackReady) << 4
        | uint8(bBody) << 5 | uint8(Rate == 1.f) << 6 | uint8(EyeIdleClip.IsEmpty()) << 7;
    Ar << Flags;
    FVector3f Point(Feet);
    // The stance (0..2) takes the low bits of its byte; bit 7 is the fog's hide (ONE-7f913f9), so a guest fades the
    // unit out as the host does instead of popping it (unit_fog.gd sets visible the same way on every peer).
    // Bits 5 and 6 are the gait run and a Defensive unit (unit.gd snapshot bits 23 and 13, CL-36).
    // Bit 4: the stick may not walk it (CL-976).
    uint8 Posture = uint8((Stance & 0x0f) | uint8(!Steers) << 4 | uint8(Run) << 5 | uint8(!Aggressive) << 6 | uint8(Fogged) << 7);
    Ar << Point.X << Point.Y << Point.Z << Yaw << Posture << HP << Mana;
    SerializeShortString(Ar, Clip);
    Ar << Pose;
    bool bGait = true;
    Gait.NetSerialize(Ar, Map, bGait);
    if (!(Flags & 64)) Ar << Rate;
    if (!(Flags & 128)) SerializeShortString(Ar, EyeIdleClip);
    Ar << HostTime << ReviveStep;
    Ar.SerializeIntPacked(DirectContacts);
    // Keep the stance and its invalid codes intact. The fourth cast code is reserved.
    uint8 Stage = FMath::Min(CastStage, uint8(3));
    Ar.SerializeBits(&Stage, 2);
    if (Ar.IsLoading()) CastStage = Stage;
    if (Flags & 32)
    {
        // Only the parts that say anything, behind a 6-bit mask: one wounded part costs a few bytes, not all six
        // (CL-201: an idle row with one part set came to about 78 bytes).
        uint8 Parts = 0;
        if (Ar.IsSaving())
            for (int32 I = 0; I < 6; ++I) Parts |= uint8(Body[I].Health != 0 || Body[I].State != 0) << I;
        Ar.SerializeBits(&Parts, 6);
        for (int32 I = 0; I < 6 && !Ar.IsError(); ++I)
        {
            auto& Part = Body[I];
            if (!(Parts & (1 << I)))
            {
                if (Ar.IsLoading()) Part = FEICoopPartMotion();
                continue;
            }
            uint32 State = uint32(Part.State);
            Ar << Part.Health;
            Ar.SerializeIntPacked(State);
            Part.State = int32(State);
        }
    }
    if (Ar.IsLoading())
    {
        Entity = int64(Id); MetadataVersion = int64(Version);
        Visible = Flags & 1; HasBody = Flags & 2; Dead = Flags & 4; InActionClip = Flags & 8; AttackReady = Flags & 16;
        // Undefined stance bits are kept, so ValidPose still refuses a hostile posture.
        Stance = Posture & 0x0f; Steers = !(Posture & 0x10); Run = (Posture & 0x20) != 0; Aggressive = !(Posture & 0x40); Fogged = (Posture & 0x80) != 0;
        if (Flags & 64) Rate = 1.f;
        if (Flags & 128) EyeIdleClip.Reset();
        if (!(Flags & 32)) for (auto& Part : Body) Part = FEICoopPartMotion();
        Feet = FVector(Point);
    }
    Success = bGait && !Ar.IsError();
    return true;
}

bool FEIFigureGait::NetSerialize(FArchive& Ar, UPackageMap*, bool& Success)
{
    uint8 Active = !Clip.IsEmpty();
    Ar.SerializeBits(&Active, 1);
    if (Active)
    {
        SerializeShortString(Ar, Clip);
        Ar << Angle << Speed << ClockScale << Pose.phase << Pose.weight << Pose.legYaw
           << Pose.playbackDirection << Pose.strideWeight;
        uint8 Flags = uint8(Moving) | (uint8(Running) << 1) | (uint8(Stride) << 2) | (uint8(Pose.reverse) << 3);
        Ar.SerializeBits(&Flags, 4);
        if (Ar.IsLoading())
        {
            Moving = Flags & 1;
            Running = Flags & 2;
            Stride = Flags & 4;
            Pose.reverse = Flags & 8;
        }
    }
    else if (Ar.IsLoading()) *this = {};
    Success = !Ar.IsError();
    return true;
}

namespace EICoopViewWire
{
namespace
{
std::vector<std::string> CoopViewStrings(const TArray<FString>& Values)
{
    std::vector<std::string> Out;Out.reserve(Values.Num());
    for(const auto& Value:Values)Out.emplace_back(TCHAR_TO_UTF8(*Value));return Out;
}
TArray<FString> CoopWireStrings(const std::vector<std::string>& Values)
{
    TArray<FString> Out;Out.Reserve(int32(Values.size()));
    for(const auto& Value:Values)Out.Add(UTF8_TO_TCHAR(Value.c_str()));return Out;
}
std::array<float,3> CoopViewVector(const FVector& Value) { return {float(Value.X),float(Value.Y),float(Value.Z)}; }
}
FEICoopLook FromAppearance(const ei::unitview::Appearance& Look)
{
    FEICoopLook Out;
    Out.Prototype = UTF8_TO_TCHAR(Look.prototype.c_str());
    Out.Template = UTF8_TO_TCHAR(Look.model.c_str());
    Out.Texture = UTF8_TO_TCHAR(Look.texture.c_str());
    Out.Complexion = FVector(Look.complexion[0], Look.complexion[1], Look.complexion[2]);
    Out.Parts = CoopWireStrings(Look.parts);
    Out.OwnArmors = Look.ownArmors;
    Out.OwnWeapons = Look.ownWeapons;
    Out.Peaceful = Look.peaceful;
    Out.PreserveFace = Look.preserveFace;
    Out.Skin = Look.skin;
    Out.Voice = UTF8_TO_TCHAR(Look.voice.c_str());
    Out.Armors = CoopWireStrings(Look.armors);
    Out.Weapons = CoopWireStrings(Look.weapons);
    Out.PortraitTemplate = UTF8_TO_TCHAR(Look.portraitModel.c_str());
    Out.PortraitTexture = UTF8_TO_TCHAR(Look.portraitTexture.c_str());
    Out.PortraitComplexion = FVector(Look.portraitComplexion[0], Look.portraitComplexion[1], Look.portraitComplexion[2]);
    return Out;
}
FEICoopViewMetadata Capture(const AEIUnit& Unit,int64 Entity,int32 Player)
{
    const auto View=EIUnitView::ReadNative(Unit,{uint64(Entity),1,1,Player},Unit.ReadNameSource(),true);
    FEICoopViewMetadata Out;Out.Entity=Entity;Out.Version=1;Out.Owner=Player;
    Out.NameKind=uint8(View.name.kind);Out.NameValue=UTF8_TO_TCHAR(View.name.value.c_str());
    Out.Party=View.party;Out.HasBody=View.hasBody;Out.EnabledActions=View.enabledActions;Out.TargetTraits=View.targetTraits;Out.BodyOwner=View.bodyOwner;Out.Level=View.level;Out.Sight=View.sight;
    Out.WeaponRange=View.combat.range;Out.WeaponReach=View.combat.reach;Out.Ranged=View.combat.ranged;
    Out.MaxHealth=View.maxHealth;Out.MaxStamina=View.maxStamina;Out.Radius=View.radius;
    Out.LegSegment=View.ground.legSegment;Out.FootprintType=View.ground.footprintType;
    Out.FirstStepRight=View.ground.firstStepRight;Out.Detonation=View.ground.detonation;
    Out.HasPanelScale=View.hasPanelScale;Out.InfoScale=View.infoScale;Out.Altitude=View.altitude;
    for(size_t I=0;I<6;++I){Out.Body[I].Maximum=View.body[I].maximum;Out.Body[I].Lethal=View.body[I].lethal;Out.Body[I].Type=View.body[I].type;Out.Body[I].Sever=int32(View.body[I].sever);}
    for(const auto& Spell:View.spells){FEICoopKnownSpell Slot;Slot.Code=UTF8_TO_TCHAR(Spell.code.c_str());Slot.Usable=Spell.usable;
        for(const auto& Need:Spell.needs)Slot.Needs.Add({UTF8_TO_TCHAR(Need.skill.c_str()),Need.have,Need.need});Out.Spells.Add(MoveTemp(Slot));}
    Out.Belt=CoopWireStrings(View.belt);
    Out.Look = FromAppearance(View.appearance);
    return Out;
}
FEICoopMotion CaptureMotion(const AEIUnit& Unit,int64 Entity,int64 MetadataVersion)
{
    FEICoopMotion Out;Out.Entity=Entity;Out.MetadataVersion=MetadataVersion;
    Out.Stance=uint8(Unit.Stance);Out.Feet=Unit.FeetLocation();Out.Yaw=Unit.GetActorRotation().Yaw;
    Out.Run=Unit.bGaitRun;Out.Aggressive=Unit.bAggressive;
    Out.HP=Unit.HP;Out.Mana=Unit.Mana;Out.Dead=!Unit.IsAlive();
    Out.Visible=!Unit.bScriptHidden && !Unit.FoggedForPeers();
    Out.Fogged=!Unit.bScriptHidden && !Out.Visible;
    Out.HasBody=!Unit.Body.empty;
    for(size_t I=0;I<6;++I){Out.Body[I].Health=Unit.Body.parts[I].cur;Out.Body[I].State=Unit.Body.parts[I].state;}
    if(Unit.Figure){Out.Clip=Unit.Figure->CurrentClip();Out.Pose=Unit.Figure->ClipTime();Out.Rate=Unit.Figure->ClipRate();}
    // Host poses are timestamped in real time; the client animation rate must use
    // that same domain, including shared pause and accelerated simulation.
    const float ClockScale=Unit.GetWorld()->IsPaused()?0.f:Unit.GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation();
    Out.Rate*=ClockScale;
    if (Unit.Figure && Out.Visible && !Out.Dead)
    {
        Out.Gait=Unit.Figure->CaptureDirectGait();
        Out.Gait.ClockScale=ClockScale;
    }
    Out.EyeIdleClip=Unit.EyeIdleClip();Out.InActionClip=Unit.InActionClip();Out.Steers=Unit.DirectSteeringScale()>0;
    Out.HostTime=UEIGameEngine::MotionTime(Unit.GetWorld());
    const AEIUnitAI* AI=Cast<AEIUnitAI>(Unit.GetController());
    Out.CastStage=uint8(EIUnitView::CastStageOf(Unit));
    Out.ReviveStep=ei::play::reviveWire(AI?AI->ReviveProgress():-1.0f);
    const auto Combat=EIUnitView::ReadCombat(Unit);
    Out.AttackReady=Combat.ready;
    Out.DirectContacts=Combat.contacts;
    return Out;
}
ei::coopview::Metadata Decode(const FEICoopViewMetadata& In,int64 Epoch)
{
    ei::coopview::Metadata Out;Out.entity=In.Entity>0?uint64(In.Entity):0;Out.epoch=Epoch>0?uint64(Epoch):0;Out.version=In.Version>0?uint64(In.Version):0;// This adapter is exclusively the unchanged V3 wire, whose owner domain
    // remains -1/0..5. Shared read models also serve durable64 V4 owners.
    Out.owner=In.Owner>=-1 && In.Owner<=5?In.Owner:-2;
    Out.name={ei::unitview::NameKind(In.NameKind),TCHAR_TO_UTF8(*In.NameValue)};
    Out.party=In.Party;Out.hasBody=In.HasBody;Out.enabledActions=In.EnabledActions;Out.targetTraits=In.TargetTraits;Out.bodyOwner=In.BodyOwner>=-1?In.BodyOwner:-2;Out.level=In.Level;Out.sight=In.Sight;
    Out.weaponRange=In.WeaponRange;Out.weaponReach=In.WeaponReach;Out.ranged=In.Ranged;
    Out.maxHealth=In.MaxHealth;Out.maxStamina=In.MaxStamina;Out.radius=In.Radius;
    Out.ground={In.LegSegment,In.FootprintType,In.FirstStepRight,In.Detonation};
    Out.hasPanelScale=In.HasPanelScale;Out.infoScale=In.InfoScale;Out.altitude=In.Altitude;
    for(size_t I=0;I<6;++I){Out.body[I].maximum=In.Body[I].Maximum;Out.body[I].lethal=In.Body[I].Lethal;Out.body[I].type=In.Body[I].Type;Out.body[I].sever=uint32(In.Body[I].Sever);}
    for(const auto& Spell:In.Spells){Out.spells.push_back({TCHAR_TO_UTF8(*Spell.Code),Spell.Usable});
        for(const auto& Need:Spell.Needs)Out.spells.back().needs.push_back({TCHAR_TO_UTF8(*Need.Skill),Need.Have,Need.Need});}Out.belt=CoopViewStrings(In.Belt);
    auto& Look=Out.appearance;Look.prototype=TCHAR_TO_UTF8(*In.Look.Prototype);Look.model=TCHAR_TO_UTF8(*In.Look.Template);Look.texture=TCHAR_TO_UTF8(*In.Look.Texture);
    Look.complexion=CoopViewVector(In.Look.Complexion);Look.parts=CoopViewStrings(In.Look.Parts);Look.ownArmors=In.Look.OwnArmors;Look.ownWeapons=In.Look.OwnWeapons;Look.peaceful=In.Look.Peaceful;Look.preserveFace=In.Look.PreserveFace;Look.skin=In.Look.Skin;
    Look.voice=TCHAR_TO_UTF8(*In.Look.Voice);
    Look.armors=CoopViewStrings(In.Look.Armors);Look.weapons=CoopViewStrings(In.Look.Weapons);Look.portraitModel=TCHAR_TO_UTF8(*In.Look.PortraitTemplate);
    Look.portraitTexture=TCHAR_TO_UTF8(*In.Look.PortraitTexture);Look.portraitComplexion=CoopViewVector(In.Look.PortraitComplexion);return Out;
}
ei::coopview::Motion Decode(const FEICoopMotion& In,int64 Epoch,int64 Serial)
{
    ei::coopview::Motion Out;Out.entity=In.Entity>0?uint64(In.Entity):0;Out.epoch=Epoch>0?uint64(Epoch):0;Out.serial=Serial>0?uint64(Serial):0;Out.metadata=In.MetadataVersion>0?uint64(In.MetadataVersion):0;
    Out.feet={In.Feet.X,In.Feet.Y,In.Feet.Z};Out.yaw=In.Yaw;Out.health=In.HP;Out.stamina=In.Mana;
    Out.castStage=ei::unitview::CastStage(In.CastStage);
    Out.stance=In.Stance;Out.run=In.Run;Out.aggressive=In.Aggressive;Out.attackReady=In.AttackReady;Out.directContacts=In.DirectContacts;Out.alive=!In.Dead;Out.visible=In.Visible;Out.hasBody=In.HasBody;
    for(size_t I=0;I<6;++I){Out.bodyHealth[I]=In.Body[I].Health;Out.bodyState[I]=In.Body[I].State;}return Out;
}
bool ValidPose(const FEICoopMotion& In)
{
    return ei::unitview::valid(ei::unitview::CastStage(In.CastStage)) && In.Gait.Valid() && In.Stance<=2 && In.Entity>0 && In.MetadataVersion>0 && !In.Feet.ContainsNaN() && FMath::IsFinite(In.Yaw) && FMath::IsFinite(In.HP) && In.HP>=0 &&
        FMath::IsFinite(In.Mana) && In.Mana>=0 && In.Clip.Len()<=256 && FMath::IsFinite(In.Pose) && FMath::IsFinite(In.Rate) && In.Rate>=0 &&
        FMath::IsFinite(In.HostTime) && In.HostTime>=0 && In.EyeIdleClip.Len()<=256;
}
bool SameLook(const FEICoopLook& A,const FEICoopLook& B) { return FEICoopLook::StaticStruct()->CompareScriptStruct(&A,&B,0); }
bool SameMotionState(const FEICoopMotion& A,const FEICoopMotion& B) {
    // HostTime and idle phase advance even for a stationary actor. Active action
    // phases remain sampled so repeated attacks in one clip are not suppressed.
    if(A.CastStage!=B.CastStage || A.Stance!=B.Stance || A.Steers!=B.Steers || A.Run!=B.Run || A.Aggressive!=B.Aggressive || A.Entity!=B.Entity || A.MetadataVersion!=B.MetadataVersion || A.Visible!=B.Visible || A.Fogged!=B.Fogged || A.HasBody!=B.HasBody ||
       !A.Feet.Equals(B.Feet,.01) || FMath::Abs(FMath::FindDeltaAngleDegrees(A.Yaw,B.Yaw))>.01f ||
       A.HP!=B.HP || A.Mana!=B.Mana || A.Dead!=B.Dead || A.Clip!=B.Clip || A.Rate!=B.Rate ||
       A.EyeIdleClip!=B.EyeIdleClip || A.InActionClip!=B.InActionClip || A.ReviveStep!=B.ReviveStep || A.AttackReady!=B.AttackReady || A.DirectContacts!=B.DirectContacts ||
       !A.Gait.Identical(&B.Gait,0) || (A.InActionClip && A.Pose!=B.Pose))return false;
    for(int I=0;I<6;++I)if(A.Body[I].Health!=B.Body[I].Health || A.Body[I].State!=B.Body[I].State)return false;
    return true;
}
size_t MotionBytes(const FEICoopMotion& Value) {
    // The packed row as the RPC carries it (FEICoopMotion::NetSerialize).
    auto Copy=Value;FNetBitWriter Wire(nullptr,65536);bool Success=true;
    Copy.NetSerialize(Wire,nullptr,Success);
    return Wire.IsError() || !Success ? 0 : size_t((Wire.GetNumBits()+7)/8);
}
bool ValidBaseline(const TArray<FEICoopSpawn>& Units,int64 Epoch,int64 Serial,int32 LocalPlayer,int64 Owned,int64 Host)
{
    if(Epoch<=0 || Serial<=0 || LocalPlayer<0 || LocalPlayer>5 || Owned<=0 || Host<=0 || Units.IsEmpty() || Units.Num()>256)return false;
    std::set<int64> Seen;bool FoundOwned=false,FoundHost=false;
    for(const auto& Row:Units)
    {
        if(!Seen.insert(Row.Motion.Entity).second || Row.View.Entity!=Row.Motion.Entity || !ValidPose(Row.Motion))return false;
        ei::coopview::Stream Candidate;
        if(!Candidate.prepare(uint64(Epoch)) || !Candidate.baseline(Decode(Row.View,Epoch),Decode(Row.Motion,Epoch,Serial)))return false;
        if(Row.Motion.Entity==Owned){if(Row.View.Owner!=LocalPlayer || !Row.View.Party)return false;FoundOwned=true;}
        if(Row.Motion.Entity==Host){if(Row.View.Owner!=0)return false;FoundHost=true;}
    }
    return FoundOwned && FoundHost;
}
}
