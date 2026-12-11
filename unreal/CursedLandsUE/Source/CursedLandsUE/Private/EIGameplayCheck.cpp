// The Unreal side of unreal/tools/gameplay_checks.py; the Godot side is
// unreal/godot/gameplay_check.gd. It plays one scenario with the normal
// campaign services, ticks, AI, navigation and combat. Only fixture setup changes
// actors: the zone's other units are removed, the actors are placed, and their calm
// logic is set to a post at the placed spot. Measuring only reads state. Without
// -EIGameplayCheck= this does nothing but one cached command-line check.
// An "exact" scenario (unreal/tools/state_checks.py) runs one 55 ms frame per logic
// tick, takes its rolls by purpose (EITestRolls.h) and writes the state after every tick.
#include "EIGameplayCheck.h"
#include "EIGameEngine.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIAudioSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EIObjectActivity.h"
#include "EIRainSnow.h"
#include "EIGridNav.h"
#include "EIScriptSubsystem.h"
#include "EITestRolls.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Navigation/PathFollowingComponent.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "NavigationSystem.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace
{
struct FGCActor
{
    FString Role;
    TWeakObjectPtr<AEIUnit> Unit;
    TSharedPtr<FJsonObject> Spec;
    int64 Id = 0;  // its ScriptId, across a load
    FVector2D LastPos = FVector2D::ZeroVector;
    float LastHp = 0.0f, LastMana = 0.0f, LastXp = 0.0f;
    double PendingUntil = -1.0;
    int32 Strikes = 0, Hits = 0, Escaped = 0, Shots = 0, Casts = 0, Still = 0;
    bool bSteppedThisTick = false;
    bool bDirectWanted = false;  // a direct attack waiting for the unit, as DirectAttackBuffer holds it
    FVector DirectWanted = FVector::ZeroVector;
    bool bInAction = false, bSwinging = false, bBusy = false, bTracked = false, bFleeing = false, bDead = false, bMoving = false;
    FString Target;
    FString LastClip;  // GitHub #289: the figure's clip, for a "clip" event at each change
    TSet<FString> Noticed, BuffNames;
    TArray<TSharedPtr<FJsonValue>> Trace;
};

struct FGCProbe
{
    FString Output, Error;
    int32 Seed = 1, Phase = 0;
    TSharedPtr<FJsonObject> Spec;
    TArray<FGCActor> Actors;
    TArray<TSharedPtr<FJsonObject>> Steps;
    TSet<int32> Fired;
    TMap<FString, double> Seen;
    TArray<TSharedPtr<FJsonValue>> Events;
    TSharedPtr<FJsonObject> Fixture = MakeShared<FJsonObject>();
    FVector2D Anchor = FVector2D::ZeroVector;
    double Start = 0.0, Now = 0.0, PhaseStart = 0.0, StopAt = TNumericLimits<double>::Max(), NextSample = 0.0, NavWait = 0.0;
    int32 HelpCalls = 0, Samples = 0;
    TMap<int32, int32> Acks;
    bool bDone = false;
    // The exact mode: one row per logic tick, read between world ticks.
    bool bExact = false;
    double FrameHz = 0.0;  // authored rolls on frames shorter than a tick; 0: a tick per frame
    bool bLogStates = false;  // a real-time run writes the exact mode's rows too, sampled at each tick: to trace one seed
    int32 Weather = 0;  // the rain or snow last seen; a "weather" event when it changes
    TSharedPtr<FJsonObject> ReloadRow;  // a save and load, or a trip away and back, under way
    int32 ReloadStage = 0;
    TSharedPtr<FJsonObject> LoadBefore;
    float HourBefore = 0.0f;
    double GameHoursBefore = 0.0;
    FString OriginZone;
    TArray<TSharedPtr<FJsonValue>> LoadChecks;
    int32 Frames = 0;
    int32 Tick = 0;
    TArray<TSharedPtr<FJsonValue>> States;
    TWeakObjectPtr<AEIPlayGameMode> Mode;
};

TSharedPtr<FGCProbe> GCProbe;

FVector GCGround(const AEIPlayGameMode& Mode, double X, double Y)
{
    return FVector(X * 100.0, -Y * 100.0, Mode.Map ? double(Mode.Map->HeightAtEI(float(X), float(Y))) * 100.0 : 0.0);
}

FVector2D GCEi(const AEIUnit* U)
{
    const FVector L = U->GetActorLocation();
    return FVector2D(L.X / 100.0, -L.Y / 100.0);
}

AEIUnit* GCUnit(const FGCProbe& P, const FString& Role)
{
    const FGCActor* A = P.Actors.FindByPredicate([&](const FGCActor& Row) { return Row.Role == Role; });
    return A ? A->Unit.Get() : nullptr;
}

FString GCRole(const FGCProbe& P, const AEIUnit* U)
{
    if (U)
    {
        for (const FGCActor& A : P.Actors)
        {
            if (A.Unit.Get() == U)
            {
                return A.Role;
            }
        }
    }
    return FString();
}

void GCMark(FGCProbe& P, const FString& Key)
{
    if (!P.Seen.Contains(Key))
    {
        P.Seen.Add(Key, P.Now);
    }
}

TSharedRef<FJsonObject> GCEvent(FGCProbe& P, const TCHAR* Kind, const FString& Who)
{
    TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
    J->SetNumberField(TEXT("t"), FMath::RoundToDouble(P.Now * 1000.0) / 1000.0);
    J->SetStringField(TEXT("e"), Kind);
    J->SetStringField(TEXT("who"), Who);
    P.Events.Add(MakeShared<FJsonValueObject>(J));
    const FString Name(Kind);
    if (Name == TEXT("strike_start")) GCMark(P, TEXT("swing:") + Who);
    else if (Name == TEXT("blow")) GCMark(P, TEXT("blow:") + Who);
    else if (Name == TEXT("walk_start")) GCMark(P, TEXT("start:") + Who);
    else if (Name == TEXT("walk_stop")) GCMark(P, TEXT("stop:") + Who);
    else if (Name == TEXT("notice")) GCMark(P, TEXT("notice:") + Who);
    else if (Name == TEXT("damage")) GCMark(P, TEXT("hurt:") + Who);
    else if (Name == TEXT("death")) GCMark(P, TEXT("dead:") + Who);
    else if (Name == TEXT("order_end")) GCMark(P, TEXT("order_end:") + Who);
    return J;
}

void GCTargetField(const TSharedRef<FJsonObject>& J, const FString& Role)
{
    if (Role.IsEmpty())
    {
        J->SetField(TEXT("tgt"), MakeShared<FJsonValueNull>());
    }
    else
    {
        J->SetStringField(TEXT("tgt"), Role);
    }
}

void GCWrite(FGCProbe& P)
{
    TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
    J->SetNumberField(TEXT("schema"), 1);
    J->SetStringField(TEXT("engine"), TEXT("ue"));
    J->SetStringField(TEXT("scenario"), P.Spec.IsValid() ? P.Spec->GetStringField(TEXT("name")) : FString());
    J->SetNumberField(TEXT("seed"), P.Seed);
    J->SetStringField(TEXT("error"), P.Error);
    J->SetObjectField(TEXT("fixture"), P.Fixture);
    J->SetArrayField(TEXT("events"), P.Events);
    TSharedRef<FJsonObject> Trace = MakeShared<FJsonObject>();
    for (const FGCActor& A : P.Actors)
    {
        Trace->SetArrayField(A.Role, A.Trace);
    }
    J->SetObjectField(TEXT("trace"), Trace);
    J->SetNumberField(TEXT("end_t"), P.Now);
    J->SetNumberField(TEXT("ticks"), P.Samples);
    J->SetNumberField(TEXT("nav_wait_s"), P.NavWait);
    // AUD-f89ab3a: the frames the engine split into whole world steps, and the steps it ran before each frame's own.
    if (const auto* Stepper = Cast<UEIGameEngine>(GEngine))
    {
        J->SetNumberField(TEXT("frames_split"), Stepper->FramesSplit);
        J->SetNumberField(TEXT("world_steps"), Stepper->StepsRun);
    }
    if (P.bExact || P.bLogStates)
    {
        J->SetArrayField(TEXT("states"), P.States);
        J->SetArrayField(TEXT("load_checks"), P.LoadChecks);
        J->SetArrayField(TEXT("draws"), EITestRolls::DrawLog());
    }
    FString Text;
    FJsonSerializer::Serialize(J, TJsonWriterFactory<TCHAR, TCondensedJsonPrintPolicy<TCHAR>>::Create(&Text));
    FFileHelper::SaveStringToFile(Text, *P.Output, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}

void GCFinish(FGCProbe& P, const FString& Error)
{
    P.Error = Error;
    P.bDone = true;
    GCWrite(P);
    FPlatformMisc::RequestExit(false);
}

// Fixture setup only: the zone's other units leave and the actors stand at their spots.
bool GCPick(AEIPlayGameMode& Mode, FGCProbe& P)
{
    for (const TSharedPtr<FJsonValue>& Value : P.Spec->GetArrayField(TEXT("actors")))
    {
        const TSharedPtr<FJsonObject> Row = Value->AsObject();
        FGCActor A;
        A.Role = Row->GetStringField(TEXT("role"));
        A.Spec = Row;
        int32 Slot = 0;
        if (Row->TryGetNumberField(TEXT("slot"), Slot))
        {
            if (!Mode.Party.IsValidIndex(Slot))
            {
                P.Error = FString::Printf(TEXT("no party slot %d"), Slot);
                return false;
            }
            A.Unit = Mode.Party[Slot];
        }
        else
        {
            TArray<AEIUnit*> Found;
            double Nid = 0.0;
            const bool bNid = Row->TryGetNumberField(TEXT("nid"), Nid);
            const FString Proto = Row->GetStringField(TEXT("proto"));
            for (AEIUnit* U : Mode.Units)
            {
                if (U && !U->bPlayerUnit && U->IsAlive() && (bNid ? U->ScriptId == int64(Nid) : U->Prototype.Equals(Proto, ESearchCase::IgnoreCase)))
                {
                    Found.Add(U);
                }
            }
            Found.Sort([](const AEIUnit& X, const AEIUnit& Y) { return X.ScriptId < Y.ScriptId; });
            int32 Index = 0;
            Row->TryGetNumberField(TEXT("index"), Index);
            if (bNid)
            {
                Index = 0;
            }
            if (!Found.IsValidIndex(Index))
            {
                P.Error = FString::Printf(TEXT("no unit %d of prototype %s"), Index, *Proto);
                return false;
            }
            A.Unit = Found[Index];
        }
        EITestRolls::SetRole(A.Unit.Get(), A.Role);
        A.Id = A.Unit.IsValid() ? A.Unit->ScriptId : 0;
        P.Actors.Add(MoveTemp(A));
    }
    TArray<AEIUnit*> Remove;
    for (AEIUnit* U : Mode.Units)
    {
        if (U && !U->bPlayerUnit && GCRole(P, U).IsEmpty())
        {
            Remove.Add(U);
        }
    }
    for (AEIUnit* U : Remove)
    {
        Mode.RemoveUnit(U);
    }
    return true;
}

// A calm walk under way when the fixture took the unit must not go on from the new spot.
void GCStand(AEIPlayGameMode& Mode, FGCProbe& P, FGCActor& A)
{
    AEIUnit* U = A.Unit.Get();
    AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
    if (!AI)
    {
        return;
    }
    AI->ScriptStop();
    if (UEIGridNav* Grid = UEIGridNav::Get(U))
    {
        Grid->EndMove(U);
    }
    bool bDeployed = false;
    A.Spec->TryGetBoolField(TEXT("deployed"), bDeployed);
    if (bDeployed)
    {
        if (P.bExact)
        {
            AI->ForgetNoticed();  // its first frames saw the zone before the fixture
            U->ForgetClipForCheck();  // and may have started a clip
            // CL-475: and may have taken its first guard step (gz1h's posts, 0.112 m): it starts at its .mob point, as
            // Godot's fixture does, before t = 0 runs its logic.
            U->GetCharacterMovement()->StopMovementImmediately();
            const FVector Post = U->SpawnRecord.Location;
            U->SetActorLocation(GCGround(Mode, Post.X / 100.0, -Post.Y / 100.0) + FVector(0.0, 0.0, U->GetSimpleCollisionHalfHeight()),
                false, nullptr, ETeleportType::TeleportPhysics);
        }
        return;
    }
    const TArray<TSharedPtr<FJsonValue>>& At = A.Spec->GetArrayField(TEXT("at"));
    const FVector Ground = GCGround(Mode, P.Anchor.X + At[0]->AsNumber(), P.Anchor.Y + At[1]->AsNumber());
    U->GetCharacterMovement()->StopMovementImmediately();
    // What it noticed at its zone spot does not carry over to the fixture's.
    if (AEIUnitAI* Fresh = Cast<AEIUnitAI>(U->GetController()))
    {
        Fresh->ForgetNoticed();
    }
    U->SetActorLocation(Ground + FVector(0.0, 0.0, U->GetSimpleCollisionHalfHeight() + (P.bExact ? 0.0 : 2.0)), false, nullptr, ETeleportType::TeleportPhysics);
    const TArray<TSharedPtr<FJsonValue>>* Face = nullptr;
    if (A.Spec->TryGetArrayField(TEXT("face"), Face))
    {
        U->SetActorRotation(FVector((*Face)[0]->AsNumber(), -(*Face)[1]->AsNumber(), 0.0).Rotation());
    }
}

bool GCPlace(AEIPlayGameMode& Mode, FGCProbe& P, FGCActor& A)
{
    AEIUnit* U = A.Unit.Get();
    AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
    if (!U || !AI)
    {
        P.Error = TEXT("actor without a controller: ") + A.Role;
        return false;
    }
    GCStand(Mode, P, A);
    AI->SetActorTickEnabled(false);
    if (!U->bPlayerUnit)
    {
        AI->Motivations() = {};  // until t = 0, when the fixture logic starts
    }
    double Hp = -1.0;
    if (A.Spec->TryGetNumberField(TEXT("hp"), Hp))
    {
        if (!U->Body.empty)
        {
            ei::play::riseBody(U->Body, U->Stats.MaxHP * float(Hp));
        }
        U->HP = U->Body.empty ? U->Stats.MaxHP * float(Hp) : ei::play::bodyHp(U->Body);
    }
    FString Weapon;
    if (U->bPlayerUnit && A.Spec->TryGetStringField(TEXT("weapon"), Weapon))
    {
        // gameplay_check.gd prepare: the kit a direct scenario shoots with, by the ordinary refresh.
        U->Weapons.SetNum(FMath::Max(1, U->Weapons.Num()));
        U->Weapons[0] = Weapon;
        U->WeaponSlots = U->WeaponCells();
        U->RefreshEquipment();
    }
    if (U->bPlayerUnit)
    {
        U->Mana = U->Stats.MaxMana;
    }
    // gameplay_check.gd prepare: a scenario's mana before the fixture is recorded (CL-475: the fixture read the
    // hero's own 50.49 against Godot's 400). GCBegin sets it again after the setup wait's refreshes.
    double FixtureMana = 0.0;
    if (A.Spec->TryGetNumberField(TEXT("mana"), FixtureMana))
    {
        U->Stats.MaxMana = float(FixtureMana);
        U->Mana = float(FixtureMana);
    }
    bool bAggressive = true;
    if (A.Spec->TryGetBoolField(TEXT("aggressive"), bAggressive))
    {
        U->bAggressive = bAggressive;
    }
    return true;
}

// gameplay_check.gd hold_weather: Godot's loop outruns its weather's clock about tenfold, so rain came to one run in
// a hundred there and to one in ten here, and takes 10% off every sight (pack: a wolf's 8.5 m to 7.65, the hero at 8).
void GCHoldWeather(const FGCProbe& P, const UObject* World)
{
    if (AEIRainSnow* Rain = AEIRainSnow::Find(World))
    {
        int32 Wanted = 0;
        P.Spec->TryGetNumberField(TEXT("weather"), Wanted);
        Rain->Force(Wanted);
    }
}

void GCFixture(FGCProbe& P)
{
    for (const FGCActor& A : P.Actors)
    {
        const AEIUnit* U = A.Unit.Get();
        TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
        const FEIUnitStats& S = U->Stats;
        J->SetStringField(TEXT("proto"), U->Prototype);
        J->SetNumberField(TEXT("nid"), U->bPlayerUnit ? 0.0 : double(U->ScriptId));
        if (const AEIUnitAI* MotAI = Cast<AEIUnitAI>(U->GetController()))
        {
            J->SetStringField(TEXT("motivations"), MotAI->MotivationsText());
        }
        J->SetNumberField(TEXT("side"), U->Side);
        J->SetNumberField(TEXT("hp"), U->HP);
        J->SetNumberField(TEXT("max_hp"), S.MaxHP);
        J->SetNumberField(TEXT("max_mana"), S.MaxMana);
        J->SetNumberField(TEXT("to_hit"), S.ToHit);
        J->SetNumberField(TEXT("parry"), S.Parry);
        J->SetNumberField(TEXT("dmg_min"), S.DamageMin);
        J->SetNumberField(TEXT("dmg_max"), S.DamageMax);
        J->SetNumberField(TEXT("reach_m"), S.Reach / 100.0);
        J->SetNumberField(TEXT("walk_mps"), S.WalkSpeed / 100.0);
        J->SetNumberField(TEXT("run_mps"), S.RunSpeed / 100.0);
        J->SetNumberField(TEXT("sight_m"), S.Sight / 100.0);
        J->SetNumberField(TEXT("radius_m"), U->BodyRadius() / 100.0);
        J->SetNumberField(TEXT("figure_half_z"), U->Figure ? U->Figure->FigureHalfZ : 0.9f);
        J->SetStringField(TEXT("map_weapons"), FString::Join(U->bPlayerUnit ? U->Weapons : U->SpawnRecord.Weapons, TEXT("/")));
        {
            FString Armour, Parts;
            for (float V : S.Armour) Armour += FString::Printf(TEXT("%s%.2f"), Armour.IsEmpty() ? TEXT("") : TEXT(","), V);
            if (!U->Body.empty) for (const ei::play::BodyPart& Part : U->Body.parts) Parts += FString::Printf(TEXT("%s%d:%.3f:%.3f"), Parts.IsEmpty() ? TEXT("") : TEXT(" "), Part.state, Part.size, Part.lethal);
            FString DamageTypes;
            for (float V : S.DamageTypes) DamageTypes += FString::Printf(TEXT("%s%.2f"), DamageTypes.IsEmpty() ? TEXT("") : TEXT(","), V);
            J->SetStringField(TEXT("damage_types_text"), DamageTypes);
            J->SetStringField(TEXT("armor_text"), Armour);
            J->SetStringField(TEXT("parts_text"), Parts);
        }
        J->SetNumberField(TEXT("actions"), U->Actions());
        J->SetNumberField(TEXT("ranged"), S.bRanged ? 1 : 0);
        J->SetStringField(TEXT("weapon"), U->bPlayerUnit && !U->Weapons.IsEmpty() ? U->Weapons[0] : FString());
        if (!S.bRanged)
        {
            if (const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
            {
                for (const FGCActor& B : P.Actors)
                {
                    if (&B != &A && B.Unit.IsValid())
                    {
                        J->SetNumberField(TEXT("melee_reach_to_") + B.Role + TEXT("_m"), AI->Reach(B.Unit.Get()) / 100.0);
                    }
                }
            }
        }
        P.Fixture->SetObjectField(A.Role, J);
    }
}

// The scenario's t = 0: AI on, with the calm logic of the fixture.
void GCBegin(AEIPlayGameMode& Mode, FGCProbe& P, UWorld* World)
{
    for (FGCActor& A : P.Actors)
    {
        AEIUnit* U = A.Unit.Get();
        AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
        if (!AI)
        {
            continue;
        }
        GCStand(Mode, P, A);
        AI->SetActorTickEnabled(true);
        if (!U->bPlayerUnit && !A.Spec->HasField(TEXT("ai")))
        {
            AI->SetMotivations(U->SpawnRecord.LogicModel, U->SpawnRecord.Aggression, false);  // its own: the fixture took them for the wait
        }
        FString AiKind;
        if (A.Spec->TryGetStringField(TEXT("ai"), AiKind))
        {
            FEIUnitLogic L = AI->Logics.IsValidIndex(AI->LogicIdx) ? AI->Logics[AI->LogicIdx] : FEIUnitLogic();
            L.LogicModel = AiKind == TEXT("inert") ? 0 : 3;
            int32 Aggression = 0;
            A.Spec->TryGetNumberField(TEXT("aggression"), Aggression);
            L.Aggression = Aggression;
            L.Home = U->FeetLocation();
            L.GuardRadius = 1000.0f;
            L.Patrol.Reset();
            L.AlarmCond = L.AlarmRaise = L.AlarmUse = 0;
            AI->Logics.Reset();
            AI->Logics.Add(L);
            AI->SwitchLogic(0, U->FeetLocation());
        }
        A.LastPos = GCEi(U);
        // Where the actor really stands at t = 0, after the setup wait.
        const TSharedPtr<FJsonObject>* Stats = nullptr;
        if (P.Fixture->TryGetObjectField(A.Role, Stats))
        {
            (*Stats)->SetNumberField(TEXT("start_x"), A.LastPos.X);
            (*Stats)->SetNumberField(TEXT("start_y"), A.LastPos.Y);
        }
        double FixtureMana = 0.0;
        if (A.Spec->TryGetNumberField(TEXT("mana"), FixtureMana))
        {
            U->Stats.MaxMana = float(FixtureMana);  // a fight of casts, with no skill to raise it
            U->Mana = float(FixtureMana);
        }
        A.LastHp = U->HP;
        A.LastMana = U->Mana;
        A.LastXp = U->TotalExperience;
        {
            // What the frames before t = 0 did to it: Godot's fixture has run no tick at all. A real-time run needs it
            // as much: a cooldown runs on below zero, and how far decides whether a unit lets its target come (melee_duel).
            U->RestartRegenClock();
            AI->RestartClocks();
            U->Buffs.clear();
            U->RefreshBuffs();
            double Hp = 1.0;
            A.Spec->TryGetNumberField(TEXT("hp"), Hp);
            if (!U->Body.empty)
            {
                ei::play::riseBody(U->Body, U->Stats.MaxHP * float(Hp));
            }
            U->HP = U->Body.empty ? U->Stats.MaxHP * float(Hp) : ei::play::bodyHp(U->Body);
            A.LastHp = U->HP;
            const TSharedPtr<FJsonObject>* Written = nullptr;
            if (P.Fixture->TryGetObjectField(A.Role, Written))
            {
                (*Written)->SetNumberField(TEXT("hp"), U->HP);
            }
        }
        A.Strikes = AI->Strikes;
        A.Hits = AI->Hits;
        A.Escaped = AI->BlowsEscaped;
        A.Shots = AI->Shots;
        A.Casts = AI->CastsStarted;
    }
    P.Start = World->GetTimeSeconds();
    P.Now = 0.0;
    P.NextSample = 0.0;
    if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(World))
    {
        P.HelpCalls = Net->HelpCalls;
    }
    if (const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World))
    {
        P.Acks = Audio->AcksByCode;
    }
}

// What Godot's poll reads: unit.gd pos. In a real frame the actor stands up to a tick behind it, which made every
// walk start a tick late and every distance a step off. The exact mode's actors stand on their logic position.
FVector2D GCMeasured(const FGCProbe& P, const AEIUnit* U)
{
    FVector2D At = GCEi(U);
    if (const UEIGridNav* Nav = !P.bExact ? UEIGridNav::Get(U) : nullptr)
    {
        Nav->LogicSpot(U, At);
    }
    return At;
}

void GCPollActor(FGCProbe& P, FGCActor& A, bool bSample)
{
    AEIUnit* U = A.Unit.Get();
    if (!U)
    {
        return;
    }
    AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
    const FVector2D Here = GCMeasured(P, U);
    if (U->Figure && U->Figure->CurrentClip() != A.LastClip)
    {
        A.LastClip = U->Figure->CurrentClip();
        TSharedRef<FJsonObject> J = GCEvent(P, TEXT("clip"), A.Role);
        J->SetStringField(TEXT("clip"), A.LastClip);
        J->SetNumberField(TEXT("frame"), U->Figure->ClipFrame());
        J->SetNumberField(TEXT("speed_mps"), U->GetVelocity().Size2D() / 100.0);
    }
    if (bSample)
    {
        const double Moved = FVector2D::Distance(Here, A.LastPos);
        A.LastPos = Here;
        A.bSteppedThisTick = Moved > 0.001;  // a millimetre: a direct unit's capsule settling is no step, a crawl's is 60
        if (Moved > 0.01)
        {
            A.Still = 0;
            if (!A.bMoving)
            {
                A.bMoving = true;
                TSharedRef<FJsonObject> J = GCEvent(P, TEXT("walk_start"), A.Role);
                J->SetNumberField(TEXT("x"), Here.X);
                J->SetNumberField(TEXT("y"), Here.Y);
            }
        }
        else if (A.bMoving && ++A.Still >= 3)
        {
            A.bMoving = false;
            TSharedRef<FJsonObject> J = GCEvent(P, TEXT("walk_stop"), A.Role);
            J->SetNumberField(TEXT("x"), Here.X);
            J->SetNumberField(TEXT("y"), Here.Y);
        }
        TArray<TSharedPtr<FJsonValue>> Row;
        Row.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(P.Now * 1000.0) / 1000.0));
        Row.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Here.X * 1000.0) / 1000.0));
        Row.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(Here.Y * 1000.0) / 1000.0));
        Row.Add(MakeShared<FJsonValueNumber>(FMath::RoundToDouble(double(U->HP) * 100.0) / 100.0));
        A.Trace.Add(MakeShared<FJsonValueArray>(Row));
    }
    const float Lost = A.LastHp - U->HP;
    if (Lost > 0.01f)
    {
        TSharedRef<FJsonObject> J = GCEvent(P, TEXT("damage"), A.Role);
        J->SetNumberField(TEXT("lost"), Lost);
        J->SetNumberField(TEXT("hp"), U->HP);
    }
    A.LastHp = U->HP;
    if (!U->IsAlive() && !A.bDead)
    {
        A.bDead = true;
        GCEvent(P, TEXT("death"), A.Role);
    }
    if (!AI)
    {
        return;  // a corpse keeps no controller
    }
    // A strike commits its blow's time (NoteUICommittedHit), once per swing.
    FJsonObject Ui;
    AI->UICombatFields(Ui);
    const double Pending = Ui.GetNumberField(TEXT("ui_pending_hit_until"));
    const bool bStruck = Pending != A.PendingUntil && Pending > 0.0;
    if (bStruck)
    {
        A.PendingUntil = Pending;
        GCTargetField(GCEvent(P, TEXT("strike_start"), A.Role), GCRole(P, AI->ActTarget()));
        A.bSwinging = true;
    }
    if (AI->Shots != A.Shots)
    {
        A.Shots = AI->Shots;
        GCEvent(P, TEXT("blow"), A.Role)->SetStringField(TEXT("result"), TEXT("shot"));
        A.Strikes = AI->Strikes;
        A.Hits = AI->Hits;
    }
    if (AI->BlowsEscaped != A.Escaped)
    {
        A.Escaped = AI->BlowsEscaped;
        GCEvent(P, TEXT("blow"), A.Role)->SetStringField(TEXT("result"), TEXT("escaped"));
    }
    if (AI->Strikes != A.Strikes)
    {
        const bool bHit = AI->Hits != A.Hits;
        A.Strikes = AI->Strikes;
        A.Hits = AI->Hits;
        GCEvent(P, TEXT("blow"), A.Role)->SetStringField(TEXT("result"), bHit ? TEXT("hit") : TEXT("miss"));
    }
    const bool bInAction = U->InAction();
    if (A.bSwinging && !bInAction && P.Start + P.Now >= A.PendingUntil)
    {
        A.bSwinging = false;
        GCEvent(P, TEXT("swing_end"), A.Role);
    }
    if (bInAction && !A.bInAction && !bStruck && Lost > 0.01f && U->IsAlive())
    {
        GCEvent(P, TEXT("reaction"), A.Role);
    }
    A.bInAction = bInAction;
    const FString Tgt = GCRole(P, AI->ActTarget());
    if (Tgt != A.Target)
    {
        A.Target = Tgt;
        GCTargetField(GCEvent(P, TEXT("target"), A.Role), Tgt);
        if (!Tgt.IsEmpty())
        {
            GCMark(P, TEXT("engage:") + A.Role);
        }
    }
    for (const FGCActor& B : P.Actors)
    {
        const AEIUnit* O = B.Unit.Get();
        if (&B != &A && O && !A.Noticed.Contains(B.Role) && AI->HasNoticed(O))
        {
            A.Noticed.Add(B.Role);
            TSharedRef<FJsonObject> J = GCEvent(P, TEXT("notice"), A.Role);
            J->SetStringField(TEXT("of"), B.Role);
            J->SetNumberField(TEXT("dist"), FVector2D::Distance(Here, GCMeasured(P, O)));
        }
    }
    const bool bFleeing = AI->IsFleeing();
    if (bFleeing != A.bFleeing)
    {
        A.bFleeing = bFleeing;
        GCEvent(P, bFleeing ? TEXT("flee_start") : TEXT("flee_stop"), A.Role);
    }
    if (AI->CastsStarted != A.Casts)
    {
        A.Casts = AI->CastsStarted;
        TSharedRef<FJsonObject> Cast = GCEvent(P, TEXT("cast_start"), A.Role);
        Cast->SetNumberField(TEXT("mana"), U->Mana);
        Cast->SetStringField(TEXT("clip"), AI->LastCastClip);
        Cast->SetNumberField(TEXT("fire"), AI->LastCastFire);
        Cast->SetNumberField(TEXT("hold"), AI->LastCastHold);
    }
    const float Drop = A.LastMana - U->Mana;
    if (Drop > 0.2f && !(U->bRunning && A.bMoving))
    {
        TSharedRef<FJsonObject> J = GCEvent(P, TEXT("mana"), A.Role);
        J->SetNumberField(TEXT("drop"), Drop);
        J->SetNumberField(TEXT("mana"), U->Mana);
    }
    A.LastMana = U->Mana;
    if (U->bPlayerUnit || A.bTracked)
    {
        const bool bBusy = !AI->IsIdle();
        if (A.bBusy && !bBusy)
        {
            GCEvent(P, TEXT("order_end"), A.Role);
        }
        A.bBusy = bBusy;
    }
    if (U->bPlayerUnit)
    {
        if (U->TotalExperience > A.LastXp + 0.001f)
        {
            GCEvent(P, TEXT("xp"), A.Role)->SetNumberField(TEXT("delta"), U->TotalExperience - A.LastXp);
        }
        A.LastXp = U->TotalExperience;
    }
    for (const auto& Buff : U->Buffs)
    {
        const FString Name = UTF8_TO_TCHAR(Buff.first.c_str());
        if (!A.BuffNames.Contains(Name))
        {
            A.BuffNames.Add(Name);
            GCEvent(P, TEXT("buff"), A.Role)->SetStringField(TEXT("name"), Name);
        }
    }
}

void GCRunStep(const AEIPlayGameMode& Mode, FGCProbe& P, const TSharedPtr<FJsonObject>& Row)
{
    const FString Who = Row->GetStringField(TEXT("who"));
    AEIUnit* U = GCUnit(P, Who);
    AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
    if (!AI)
    {
        return;
    }
    const FString Do = Row->GetStringField(TEXT("do"));
    FString TgtRole;
    Row->TryGetStringField(TEXT("tgt"), TgtRole);
    AEIUnit* T = GCUnit(P, TgtRole);
    bool bRun = false;
    const bool bHasRun = Row->TryGetBoolField(TEXT("run"), bRun);
    TSharedRef<FJsonObject> J = GCEvent(P, TEXT("order"), Who);
    J->SetStringField(TEXT("kind"), Do);
    if (Do == TEXT("attack") && T)
    {
        J->SetStringField(TEXT("tgt"), TgtRole);
        AI->OrderAttack(T, -1, bRun);
    }
    else if (Do == TEXT("move"))
    {
        FVector2D To = FVector2D::ZeroVector;
        FString ToRole;
        const TArray<TSharedPtr<FJsonValue>>* Abs = nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Rel = nullptr;
        if (Row->TryGetStringField(TEXT("to_role"), ToRole) && GCUnit(P, ToRole))
        {
            To = GCEi(GCUnit(P, ToRole));
        }
        else if (Row->TryGetArrayField(TEXT("to_abs"), Abs))
        {
            To = FVector2D((*Abs)[0]->AsNumber(), (*Abs)[1]->AsNumber());
        }
        else if (Row->TryGetArrayField(TEXT("to"), Rel))
        {
            To = P.Anchor + FVector2D((*Rel)[0]->AsNumber(), (*Rel)[1]->AsNumber());
        }
        J->SetNumberField(TEXT("x"), To.X);
        J->SetNumberField(TEXT("y"), To.Y);
        bool bStory = false;
        Row->TryGetBoolField(TEXT("story"), bStory);
        U->MoveTo(GCGround(Mode, To.X, To.Y), bStory && !bHasRun ? ei::play::orderRuns(true, U->bPlayerUnit, U->bGaitRun, false, U->bRunning) : bRun);
    }
    else if (Do == TEXT("impact"))
    {
        // Drive the real physical contact on a known tick without attack timing or range RNG.
        J->SetStringField(TEXT("case"), Row->GetStringField(TEXT("case")));
        J->SetBoolField(TEXT("grid"), EINavQuery::UsesGrid(U));
        J->SetBoolField(TEXT("moving"), AI->IsOrdered() && AI->GetMoveStatus() == EPathFollowingStatus::Moving);
        J->SetBoolField(TEXT("running"), U->bRunning);
        J->SetNumberField(TEXT("hp_before"), U->HP);
        FEIHitDamageEvent Hit;
        Hit.HitInfo.Item = 1;  // torso, so the control does not wound a leg
        Hit.Types[0] = 3.0f;
        U->TakeDamage(3.0f, Hit, nullptr, nullptr);
        J->SetNumberField(TEXT("hp_after"), U->HP);
        J->SetNumberField(TEXT("lock"), U->ActionSeconds());
    }
    else if (Do == TEXT("follow") && T)
    {
        J->SetStringField(TEXT("tgt"), TgtRole);
        AI->OrderFollow(T);
    }
    else if (Do == TEXT("save_load") || Do == TEXT("leave_return"))
    {
        P.ReloadRow = Row;
        P.ReloadStage = 1;
    }
    else if (Do == TEXT("direct_on") && AI)
    {
        AI->SetDirectControlled(true);
    }
    else if (Do == TEXT("direct_attack") && AI && T)
    {
        const FVector To = T->LogicLocation() - U->LogicLocation();
        const FVector Way = FVector(To.X, To.Y, 0.0).GetSafeNormal();
        if (!AI->DirectAttack(Way))
        {
            for (FGCActor& A : P.Actors)
            {
                if (A.Unit.Get() == U)
                {
                    A.bDirectWanted = true;
                    A.DirectWanted = Way;
                }
            }
        }
    }
    else if (Do == TEXT("suspect") && U)
    {
        const TArray<TSharedPtr<FJsonValue>>& Spot = Row->GetArrayField(TEXT("spot"));
        const FVector At = GCGround(Mode, P.Anchor.X + Spot[0]->AsNumber(), P.Anchor.Y + Spot[1]->AsNumber());
        if (AEIUnitAI* SuspectAI = Cast<AEIUnitAI>(U->GetController()))
        {
            SuspectAI->Suspect(At, float(Row->GetNumberField(TEXT("level"))), float(Row->GetNumberField(TEXT("delta"))));
        }
    }
    else if (Do == TEXT("gait"))
    {
        int32 Gait = 2;
        Row->TryGetNumberField(TEXT("gait"), Gait);
        J->SetNumberField(TEXT("gait"), Gait);
        U->SetGait(Gait);
    }
    else if (Do == TEXT("cast") && T)
    {
        const FString Spell = Row->GetStringField(TEXT("spell"));
        J->SetStringField(TEXT("tgt"), TgtRole);
        J->SetStringField(TEXT("spell"), Spell);
        bool bInPlace = false;
        Row->TryGetBoolField(TEXT("in_place"), bInPlace);  // Session "direct_cast"
        AI->OrderCast(Spell, T, T->GetActorLocation(), FString(), bInPlace);
    }
    if (Do != TEXT("gait"))
    {
        for (FGCActor& A : P.Actors)
        {
            if (A.Unit.Get() == U)
            {
                A.bBusy = true;
                A.bTracked = true;
            }
        }
    }
}

void GCRunSteps(const AEIPlayGameMode& Mode, FGCProbe& P)
{
    for (FGCActor& A : P.Actors)
    {
        AEIUnit* U = A.Unit.Get();
        AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
        if (A.bDirectWanted && U && !U->IsAlive())
        {
            A.bDirectWanted = false;  // unit.gd die() clears the orders, a waiting one too
        }
        if (A.bDirectWanted && AI && AI->DirectAttack(A.DirectWanted))
        {
            A.bDirectWanted = false;
        }
    }
    for (int32 I = 0; I < P.Steps.Num(); ++I)
    {
        if (P.Fired.Contains(I))
        {
            continue;
        }
        const TSharedPtr<FJsonObject>& Row = P.Steps[I];
        double Due = 0.0;
        Row->TryGetNumberField(TEXT("at"), Due);
        FString On;
        if (Row->TryGetStringField(TEXT("on"), On))
        {
            const double* Seen = P.Seen.Find(On);
            if (!Seen)
            {
                continue;
            }
            double Delay = 0.0;
            Row->TryGetNumberField(TEXT("delay"), Delay);
            Due = *Seen + Delay;
        }
        // The exact mode counts whole ticks: 0.55 s is tick 10 in both engines, whatever the sum's last bit says.
        // Godot's clock moves in whole ticks, so an order due at 0.5 fires at 0.55 there. A real frame reaches
        // 0.5 a tick sooner, which walked pack's hero 8 cm further, across a wolf's 8.5 m sight (0 of 51 against 31 of 44).
        const double Tick = double(ei::play::LogicTick);
        const double Fires = P.bExact ? Due : FMath::CeilToDouble(Due / Tick - 1e-6) * Tick;
        if (P.Now + (P.bExact ? 1e-6 : 0.0) >= Fires)
        {
            P.Fired.Add(I);
            GCRunStep(Mode, P, Row);
        }
    }
}

void GCGlobalEvents(FGCProbe& P, const UWorld* World)
{
    if (const AEIRainSnow* Rain = AEIRainSnow::Find(World); Rain && Rain->State() != P.Weather)
    {
        P.Weather = Rain->State();
        GCEvent(P, TEXT("weather"), TEXT("world"))->SetNumberField(TEXT("w"), P.Weather);
    }
    if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(World))
    {
        if (Net->HelpCalls != P.HelpCalls)
        {
            P.HelpCalls = Net->HelpCalls;
            GCEvent(P, TEXT("help"), TEXT("any"));
        }
    }
    if (const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World))
    {
        for (const TPair<int32, int32>& Code : Audio->AcksByCode)
        {
            int32& Known = P.Acks.FindOrAdd(Code.Key);
            for (; Known < Code.Value; ++Known)
            {
                GCEvent(P, TEXT("ack"), TEXT("party"))->SetNumberField(TEXT("code"), Code.Key);
            }
        }
    }
}

double GCRound(double Value, double Scale)
{
    return FMath::RoundToDouble(Value * Scale) / Scale;
}

// One unit as gameplay_check.gd exact_unit writes it.
TSharedRef<FJsonObject> GCUnitState(const FGCProbe& P, const FGCActor& A)
{
    TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
    const AEIUnit* U = A.Unit.Get();
    if (!U)
    {
        J->SetBoolField(TEXT("gone"), true);
        return J;
    }
    const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
    FVector2D Here = GCEi(U);
    if (P.FrameHz > 0.0 || P.bLogStates)
    {
        // The row is logic: Godot's pos. The actor stands up to a tick behind it.
        if (const UEIGridNav* Nav = UEIGridNav::Get(U))
        {
            Nav->LogicSpot(U, Here);
        }
    }
    const FVector Forward = U->GetActorForwardVector();
    const FVector2D Face = FVector2D(Forward.X, -Forward.Y).GetSafeNormal();
    // A walk's last step ends it inside the tick; Godot's _moving still says it stepped.
    // 10 cm/s: a direct unit's capsule settling on the ground is no step; a crawl is over 30.
    const bool bMoving = U->GetVelocity().Size2D() > 10.0 || A.bSteppedThisTick;
    J->SetNumberField(TEXT("x"), GCRound(Here.X, 10000.0));
    J->SetNumberField(TEXT("y"), GCRound(Here.Y, 10000.0));
    J->SetNumberField(TEXT("fx"), GCRound(Face.X, 10000.0));
    J->SetNumberField(TEXT("fy"), GCRound(Face.Y, 10000.0));
    const TCHAR* Action = !U->IsAlive() ? TEXT("death") : !U->InAction() || U->bCrossClip ? (bMoving ? TEXT("move") : TEXT("idle"))
        : U->bCastClip ? TEXT("cast") : U->InCombatAction() ? TEXT("attack") : U->bActionClip ? TEXT("anim") : TEXT("hit");
    J->SetStringField(TEXT("action"), Action);
    // The flag of a unit not on its feet walking means nothing in either engine: gameplay_check.gd names it alike.
    J->SetBoolField(TEXT("running"), U->bRunning && FCString::Strcmp(Action, TEXT("move")) == 0);
    J->SetBoolField(TEXT("dead"), !U->IsAlive());
    J->SetBoolField(TEXT("awake"), !U->bActivityFrozen);
    {
        FVector2D End = FVector2D::ZeroVector;
        // A walk's end from its first step on: Unreal plans at the order, Godot on the order's first tick.
        if (const UEIGridNav* Nav = UEIGridNav::Get(U); Nav && FCString::Strcmp(Action, TEXT("move")) == 0)
        {
            Nav->PathEnd(U, End);
        }
        J->SetNumberField(TEXT("path_x"), GCRound(End.X, 10000.0));
        J->SetNumberField(TEXT("path_y"), GCRound(End.Y, 10000.0));
    }
    J->SetNumberField(TEXT("hp"), GCRound(FMath::Max(double(U->HP), 0.0), 1000.0));
    J->SetNumberField(TEXT("mana"), GCRound(U->Mana, 1000.0));
    // The death clip holds its last key under a lock of 1e9 here; Godot's corpse keeps none.
    J->SetNumberField(TEXT("lock"), U->IsAlive() ? GCRound(FMath::Max(double(U->ActionSeconds()), 0.0), 1000.0) : 0.0);
    TArray<TSharedPtr<FJsonValue>> Parts;
    if (!U->Body.empty)
    {
        for (const ei::play::BodyPart& Part : U->Body.parts)
        {
            Parts.Add(MakeShared<FJsonValueNumber>(Part.state));
        }
    }
    J->SetArrayField(TEXT("parts"), Parts);
    TArray<FString> Effects;
    for (const auto& Buff : U->Buffs)
    {
        Effects.Add(UTF8_TO_TCHAR(Buff.first.c_str()));
    }
    Effects.Sort();
    TArray<TSharedPtr<FJsonValue>> EffectRows;
    for (const FString& Name : Effects)
    {
        EffectRows.Add(MakeShared<FJsonValueString>(Name));
    }
    J->SetArrayField(TEXT("effects"), EffectRows);
    FString Order, Target, State = TEXT("dead");
    double Cooldown = 0.0;
    bool bFear = false;
    TArray<FString> Noticed;
    if (AI)
    {
        Order = AI->OrderKind();
        const FString Name = AI->StateName();
        State = Name == TEXT("patrol walk") ? FString(TEXT("guard walk")) : Name;  // gameplay_check.gd calls any calm walk the guard's
        bFear = AI->IsFleeing();
        if ((bFear || Name == TEXT("suspicion")) && AI->GetMoveStatus() == EPathFollowingStatus::Moving)
        {
            Order = TEXT("move");
        }
        else if (Name != TEXT("fight") && Name != TEXT("cast") && Name != TEXT("loot") && AI->PartyLeaderUnit())
        {
            Order = TEXT("follow");  // a persistent order in Godot, also while it stands close enough
            State = TEXT("order");
        }
        Target = GCRole(P, AI->ActTarget());
        // Godot's cast order ends as its clip starts; here the state runs to the clip's end. Named alike.
        if (FCString::Strcmp(Action, TEXT("cast")) == 0)
        {
            if (AI->CastThenAttacks())
            {
                Order = TEXT("attack");
            }
            else if (AI->CastPhaseNow() >= 2)
            {
                // Below it the state is a new cast order waiting out this clip: Godot's order holds it too.
                Order.Empty();
                Target.Empty();
            }
            State = TEXT("cast clip");
        }
        else if (Name == TEXT("cast") && AI->CastClipEnded())
        {
            Order.Empty();
            Target.Empty();
            State = AI->CalmLookWaits() ? TEXT("look round") : TEXT("idle");
        }
        if (Name == TEXT("suspicion") && AI->SuspLooking())
        {
            Order = TEXT("wait");  // _investigate's glance is a wait order
        }
        // A wish still waiting at the death: die() cleared it this tick in Godot; GCRunSteps drops it at the next.
        if (AI->DirectStrikeDue() || (A.bDirectWanted && U->IsAlive()))
        {
            Order = TEXT("direct_attack");
            State = TEXT("order");
        }
        Cooldown = FMath::Max(double(AI->StrikeCooldown()), 0.0);
        for (const FGCActor& B : P.Actors)
        {
            // Hostile units: Unreal keeps no others on this list, and scripts ask on demand.
            if (&B != &A && B.Unit.IsValid() && B.Unit->IsAlive() && AI->IsHostile(B.Unit.Get()) && AI->HasNoticed(B.Unit.Get()))
            {
                Noticed.Add(B.Role);
            }
        }
    }
    J->SetStringField(TEXT("order"), Order);
    J->SetStringField(TEXT("target"), Target);
    J->SetStringField(TEXT("ai"), State);
    J->SetNumberField(TEXT("cooldown"), GCRound(Cooldown, 1000.0));
    J->SetBoolField(TEXT("fear"), bFear);
    Noticed.Sort();
    TArray<TSharedPtr<FJsonValue>> NoticedRows;
    for (const FString& Name : Noticed)
    {
        NoticedRows.Add(MakeShared<FJsonValueString>(Name));
    }
    J->SetArrayField(TEXT("noticed"), NoticedRows);
    return J;
}

void GCCaptureState(FGCProbe& P, const AEIPlayGameMode& Mode, const UWorld* World)
{
    TSharedRef<FJsonObject> Units = MakeShared<FJsonObject>();
    for (const FGCActor& A : P.Actors)
    {
        Units->SetObjectField(A.Role, GCUnitState(P, A));
    }
    TSharedRef<FJsonObject> Common = MakeShared<FJsonObject>();
    Common->SetNumberField(TEXT("time"), GCRound(P.Now, 1000000.0));
    const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
    Common->SetNumberField(TEXT("hour"), GCRound(Script ? Script->WorldHour : 0.0, 10000.0));
    TSharedRef<FJsonObject> Vars = MakeShared<FJsonObject>();
    const TArray<TSharedPtr<FJsonValue>>* Watch = nullptr;
    if (Script && P.Spec->TryGetArrayField(TEXT("watch_vars"), Watch))
    {
        for (const TSharedPtr<FJsonValue>& Key : *Watch)
        {
            Vars->SetNumberField(Key->AsString(), Script->Var(TCHAR_TO_UTF8(*Key->AsString())));
        }
    }
    Common->SetObjectField(TEXT("vars"), Vars);
    TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("tick"), P.Tick);
    Row->SetObjectField(TEXT("world"), Common);
    Row->SetObjectField(TEXT("units"), Units);
    P.States.Add(MakeShared<FJsonValueObject>(Row));
}

// The Godot loop runs its units one after the other in unit_rows' order (the zone's, then the party);
// a unit's whole tick comes before the next unit's. Unreal's own order follows when each tick
// function was last enabled, which the fixture has just stirred. The fixture also woke these
// units here where Godot's wake pass opens tick 1 (ObjectActivity), so they think on tick 1.
void GCOrderTicks(AEIPlayGameMode& Mode, FGCProbe& P)
{
    TArray<AEIUnit*> Order;
    for (AEIUnit* U : Mode.Units)
    {
        if (U && !U->bPlayerUnit && !GCRole(P, U).IsEmpty())
        {
            Order.Add(U);
        }
    }
    for (AEIUnit* U : Mode.Party)
    {
        if (U && !GCRole(P, U).IsEmpty())
        {
            Order.Add(U);
        }
    }
    if (UEIObjectActivity* Activity = UEIObjectActivity::Get(&Mode))
    {
        Activity->WakePassNow();
    }
    if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(&Mode); Net && Mode.AbsenceTicksRun == 0)
    {
        Net->RestartSimClock();  // world time starts afresh; an absence's steps are on that clock
    }
    if (UEIGridNav* Grid = UEIGridNav::Get(&Mode))
    {
        Grid->RestartClockForCheck();
    }
    AEIUnit* Before = nullptr;
    for (AEIUnit* U : Order)
    {
        if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
        {
            if (Before)
            {
                AI->AddTickPrerequisiteActor(Before);
            }
        }
        Before = U;
        UE_LOG(LogTemp, Display, TEXT("GameplayCheck: tick order %s"), *GCRole(P, U));
    }
}

TSharedRef<FJsonObject> GCActorRows(const FGCProbe& P)
{
    TSharedRef<FJsonObject> Rows = MakeShared<FJsonObject>();
    for (const FGCActor& A : P.Actors)
    {
        Rows->SetObjectField(A.Role, GCUnitState(P, A));
    }
    return Rows;
}

// A save and load, or a trip away and back, between two ticks (gameplay_check.gd run_reload).
void GCStartReload(AEIPlayGameMode& Mode, FGCProbe& P)
{
    P.LoadBefore = GCActorRows(P);
    FString Kind;
    P.ReloadRow->TryGetStringField(TEXT("do"), Kind);
    if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(&Mode))
    {
        P.HourBefore = Script->WorldHour;
        P.GameHoursBefore = Script->GameHours;
    }
    P.OriginZone = Mode.CurrentZone;
    P.Phase = 3;
    if (Kind == TEXT("save_load"))
    {
        P.ReloadStage = 3;
        if (!Mode.SaveToSlot(TEXT("gc-check")))
        {
            GCFinish(P, TEXT("save failed"));
            return;
        }
        Mode.LoadSlot(TEXT("gc-check"));
        return;
    }
    P.ReloadStage = 2;
    // Now, between two ticks, as run_reload calls enter_zone: LeaveToZone would run one more tick before it stores the zone.
    Mode.TravelTo(P.ReloadRow->GetStringField(TEXT("zone")).ToLower(), int32(P.ReloadRow->GetNumberField(TEXT("entrance"))));
}

// Between two world ticks, as the Godot loop's poll and steps run after w._tick.
bool GCExactStep(float)
{
    if (!GCProbe.IsValid() || GCProbe->bDone)
    {
        return false;
    }
    FGCProbe& P = *GCProbe;
    if (P.Phase == 3)
    {
        return true;  // a new world opens: EIGameplayCheck::AfterStartPlay goes on
    }
    AEIPlayGameMode* Mode = P.Mode.Get();
    UWorld* World = Mode ? Mode->GetWorld() : nullptr;
    if (!World)
    {
        GCFinish(P, TEXT("the world went away"));
        return false;
    }
    if (P.Phase == 1)
    {
        UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        const double Waited = World->GetTimeSeconds() - P.PhaseStart;
        // The grid finishes its build in its first tick and the activity set arms there. The wait below
        // holds the actors' AI, which a wake would start, and a scenario on the navmesh could not be exact.
        // Its wake pass comes first: the grid reads a woken unit's new spot in its next tick.
        if (UEIObjectActivity* Activity = UEIObjectActivity::Get(World))
        {
            Activity->WakePassNow();
        }
        for (FGCActor& A : P.Actors)
        {
            if (AEIUnitAI* Held = A.Unit.IsValid() ? Cast<AEIUnitAI>(A.Unit->GetController()) : nullptr)
            {
                Held->SetActorTickEnabled(false);
            }
        }
        // Thirty ticks: the subsystems' logic clocks are running by then, and a first plan is not held up.
        if (++P.Samples < (P.FrameHz > 0.0 ? int32(30.0 * 0.055 * P.FrameHz) + 1 : 30) || (!EINavQuery::UsesGrid(World) && Nav && Nav->IsNavigationBuildInProgress() && Waited < 30.0))
        {
            return true;
        }
        P.Samples = 0;
        P.NavWait = Waited;
        GCBegin(*Mode, P, World);
        GCOrderTicks(*Mode, P);
        if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World))
        {
            Script->bTimeFixed = false;  // -EIHour fixes it; the Godot clock runs from 12:00
            Script->WorldHour = 12.0f;
        }
        P.Tick = 0;
        EITestRolls::CurrentTick = 1;
        P.Now = 0.0;
        GCCaptureState(P, *Mode, World);
        GCRunSteps(*Mode, P);
        P.Phase = 2;
        return true;
    }
    // The hero's death pauses a campaign world in its tick: that tick still counts, and is the last.
    const bool bPaused = World->IsPaused();
    if (P.FrameHz > 0.0)
    {
        // Frames shorter than a tick: the row of a tick is the first frame at or past it.
        ++P.Frames;
        const double FrameNow = double(P.Frames) / P.FrameHz;
        if (!bPaused && FrameNow + 1e-9 < (P.Tick + 1) * 0.055)
        {
            return true;
        }
    }
    ++P.Tick;
    EITestRolls::CurrentTick = P.Tick + 1;  // the draws of the world tick that follows; written at its end
    ++P.Samples;
    P.Now = P.Tick * double(ei::play::LogicTick);
    GCGlobalEvents(P, World);
    for (FGCActor& A : P.Actors)
    {
        GCPollActor(P, A, true);
    }
    GCCaptureState(P, *Mode, World);
    if (bPaused)
    {
        GCEvent(P, TEXT("paused"), TEXT("world"));
        GCFinish(P, FString());
        return false;
    }
    GCRunSteps(*Mode, P);
    if (P.ReloadStage == 1)
    {
        GCStartReload(*Mode, P);
        return !P.bDone;
    }
    if (P.StopAt == TNumericLimits<double>::Max())
    {
        for (const TSharedPtr<FJsonValue>& Key : P.Spec->GetArrayField(TEXT("stop_on")))
        {
            if (P.Seen.Contains(Key->AsString()))
            {
                P.StopAt = P.Now + P.Spec->GetNumberField(TEXT("stop_delay"));
                break;
            }
        }
    }
    if (P.Now + 1e-6 >= P.Spec->GetNumberField(TEXT("duration")) || P.Now + 1e-6 >= P.StopAt)
    {
        GCFinish(P, FString());
        return false;
    }
    return true;
}

// The world is back, before its first tick: the same roles on its new actors.
void GCRebind(AEIPlayGameMode& Mode, FGCProbe& P)
{
    P.Mode = &Mode;
    GCHoldWeather(P, &Mode);
    for (FGCActor& A : P.Actors)
    {
        A.Unit = nullptr;
        int32 Slot = 0;
        if (A.Spec->TryGetNumberField(TEXT("slot"), Slot))
        {
            if (Mode.Party.IsValidIndex(Slot))
            {
                A.Unit = Mode.Party[Slot];
            }
        }
        else
        {
            for (AEIUnit* U : Mode.Units)
            {
                if (U && !U->bPlayerUnit && U->ScriptId == A.Id)
                {
                    A.Unit = U;
                    break;
                }
            }
        }
        EITestRolls::SetRole(A.Unit.Get(), A.Role);
        if (AEIUnit* U = A.Unit.Get())
        {
            A.LastPos = GCEi(U);  // where the world came back, the absence's steps included
            A.bSteppedThisTick = false;
            bool bAggressive = true;
            if (A.Spec->TryGetBoolField(TEXT("aggressive"), bAggressive))
            {
                U->bAggressive = bAggressive;
            }
        }
    }
    if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(&Mode); Net && Mode.AbsenceTicksRun == 0)
    {
        Net->RestartSimClock();  // world time starts afresh; the absence's steps are on that clock
    }
    if (UEIGridNav* Grid = UEIGridNav::Get(&Mode))
    {
        Grid->RestartClockForCheck();
    }
    if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(&Mode))
    {
        Script->bTimeFixed = false;  // -EIHour fixes it again on each world's start
        Script->WorldHour = P.HourBefore;
    }
    GCOrderTicks(Mode, P);
}

bool GCStart(FGCProbe& P)
{
    const TCHAR* Cmd = FCommandLine::Get();
    FString UserDir, Options, ScenarioPath, Text;
    if (!FParse::Value(Cmd, TEXT("UserDir="), UserDir) || !FParse::Value(Cmd, TEXT("EIOptionsFile="), Options)
        || !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Options), FPaths::ConvertRelativePathToFull(UserDir)))
    {
        P.Error = TEXT("the check requires options inside an explicitly isolated UserDir");
        return false;
    }
    FParse::Value(Cmd, TEXT("EIGameplaySeed="), P.Seed);
    if (!FParse::Value(Cmd, TEXT("EIGameplayScenario="), ScenarioPath) || !FFileHelper::LoadFileToString(Text, *ScenarioPath)
        || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), P.Spec) || !P.Spec.IsValid())
    {
        P.Error = TEXT("scenario file unreadable");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>& Anchor = P.Spec->GetArrayField(TEXT("anchor"));
    P.Anchor = FVector2D(Anchor[0]->AsNumber(), Anchor[1]->AsNumber());
    for (const TSharedPtr<FJsonValue>& Step : P.Spec->GetArrayField(TEXT("steps")))
    {
        P.Steps.Add(Step->AsObject());
    }
    // Scrambled: rand() from small consecutive seeds starts with almost the same rolls.
    const int32 Mixed = int32(uint32(P.Seed) * 2654435761u >> 1);
    FMath::RandInit(Mixed);
    FMath::SRandInit(Mixed);
    P.Spec->TryGetBoolField(TEXT("exact"), P.bExact);
    P.Spec->TryGetBoolField(TEXT("log_states"), P.bLogStates);
    if (P.bExact)
    {
        const TSharedPtr<FJsonObject>* Rolls = nullptr;
        if (!P.Spec->TryGetObjectField(TEXT("rolls"), Rolls))
        {
            P.Error = TEXT("an exact scenario without rolls");
            return false;
        }
        EITestRolls::Configure(*Rolls);
        P.Spec->TryGetNumberField(TEXT("frame_hz"), P.FrameHz);
        EITestRolls::bTickFrames = P.FrameHz <= 0.0;
        bool bHand = false;
        P.Spec->TryGetBoolField(TEXT("arrow_hand"), bHand);
        EITestRolls::bSharedArrowStart = !bHand;
        EITestRolls::UseFixedStep(P.FrameHz > 0.0 ? float(1.0 / P.FrameHz) : ei::play::LogicTick);
    }
    return true;
}
}

void EIGameplayCheck::AfterStartPlay(AEIPlayGameMode& Mode)
{
    if (!GCProbe.IsValid() || GCProbe->bDone || GCProbe->Phase != 3)
    {
        return;
    }
    FGCProbe& P = *GCProbe;
    if (P.ReloadStage == 2)
    {
        // Away. The time away is what the absence simulation runs on.
        if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(&Mode))
        {
            // -EINoScripts: this world's clock is unset.
            Script->GameHours = P.GameHoursBefore + P.ReloadRow->GetNumberField(TEXT("hours"));
            P.HourBefore += float(P.ReloadRow->GetNumberField(TEXT("hours")));
        }
        P.ReloadStage = 3;
        Mode.LeaveToZone(P.OriginZone, int32(P.ReloadRow->GetNumberField(TEXT("back"))));
        return;
    }
    GCRebind(Mode, P);
    TSharedRef<FJsonObject> Check = MakeShared<FJsonObject>();
    Check->SetNumberField(TEXT("at"), P.Tick);
    Check->SetStringField(TEXT("kind"), P.ReloadRow->GetStringField(TEXT("do")));
    Check->SetNumberField(TEXT("absence_steps"), Mode.AbsenceTicksRun);
    Check->SetNumberField(TEXT("absence_planned"), Mode.AbsenceSteps);
    if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(&Mode))
    {
        Check->SetNumberField(TEXT("clock"), Net->SimTimeNow());
    }
    {
        TSharedRef<FJsonObject> Left = MakeShared<FJsonObject>();
        for (const FGCActor& A : P.Actors)
        {
            const AEIUnitAI* AI = A.Unit.IsValid() ? Cast<AEIUnitAI>(A.Unit->GetController()) : nullptr;
            Left->SetNumberField(A.Role, AI ? AI->GlanceLeftForCheck() : -1.0);
        }
        Check->SetObjectField(TEXT("calm_left"), Left);
    }
    Check->SetObjectField(TEXT("before"), P.LoadBefore);
    Check->SetObjectField(TEXT("after"), GCActorRows(P));
    P.LoadChecks.Add(MakeShared<FJsonValueObject>(Check));
    P.ReloadRow.Reset();
    P.ReloadStage = 0;
    P.Phase = 2;
}

bool EIGameplayCheck::BeforeStartPlay()
{
    static int32 Requested = -1;
    if (Requested < 0)
    {
        FString Output;
        Requested = FParse::Value(FCommandLine::Get(), TEXT("EIGameplayCheck="), Output) ? 1 : 0;
        if (Requested)
        {
            GCProbe = MakeShared<FGCProbe>();
            GCProbe->Output = Output;
            GCStart(*GCProbe);
        }
    }
    return Requested == 1;
}

void EIGameplayCheck::Tick(AEIPlayGameMode& Mode, float DeltaSeconds)
{
    const bool Requested = BeforeStartPlay();
    if (!Requested || !GCProbe.IsValid() || GCProbe->bDone)
    {
        return;
    }
    FGCProbe& P = *GCProbe;
    UWorld* World = Mode.GetWorld();
    static double NextBeat = 0.0;
    if (FPlatformTime::Seconds() >= NextBeat)
    {
        NextBeat = FPlatformTime::Seconds() + 15.0;
        UE_LOG(LogTemp, Display, TEXT("GameplayCheck: phase %d, world time %.1f, t %.1f, party %d, map %d, error '%s'"), P.Phase, World->GetTimeSeconds(), P.Now, Mode.Party.Num(), Mode.Map ? 1 : 0, *P.Error);
    }
    if (!P.Error.IsEmpty())
    {
        GCFinish(P, P.Error);
        return;
    }
    const double WorldNow = World->GetTimeSeconds();
    bool bEarly = false;
    P.Spec->TryGetBoolField(TEXT("early"), bEarly);
    if (P.Phase == 0)
    {
        const int32 PartySize = int32(P.Spec->GetNumberField(TEXT("party")));
        if (!Mode.Map || Mode.Party.Num() < PartySize)
        {
            if (WorldNow > 120.0)
            {
                GCFinish(P, FString::Printf(TEXT("party of %d not deployed"), PartySize));
            }
            return;
        }
        if (!GCPick(Mode, P))
        {
            GCFinish(P, P.Error);
            return;
        }
        for (FGCActor& A : P.Actors)
        {
            if (!GCPlace(Mode, P, A))
            {
                GCFinish(P, P.Error);
                return;
            }
        }
        GCFixture(P);
        GCHoldWeather(P, World);
        UE_LOG(LogTemp, Display, TEXT("GameplayCheck: %d actors placed, world time %.1f"), P.Actors.Num(), WorldNow);
        P.Phase = 1;
        P.PhaseStart = WorldNow;
        if (P.bExact)
        {
            P.Mode = &Mode;
            FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateStatic(&GCExactStep));
            return;
        }
        if (!bEarly)
        {
            return;
        }
    }
    if (P.bExact)
    {
        return;  // from t = 0 the ticker reads it, between world ticks
    }
    if (P.Phase == 1)
    {
        // The placed actors' navmesh builds first; only the "early" walk starts at once.
        UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);
        const double Waited = WorldNow - P.PhaseStart;
        // Godot's fixture has every actor awake at t = 0. Asleep here, a unit took no step until its next wake pass, while
        // the hero, seeing it stand, walked out to it and it stood to let him come (melee_duel, 2 seeds in 5).
        if (UEIObjectActivity* Activity = UEIObjectActivity::Get(World))
        {
            Activity->WakePassNow();
        }
        for (FGCActor& A : P.Actors)
        {
            if (AEIUnitAI* Held = A.Unit.IsValid() ? Cast<AEIUnitAI>(A.Unit->GetController()) : nullptr)
            {
                Held->SetActorTickEnabled(false);  // a wake starts its AI: t = 0 does
            }
        }
        if (!bEarly && (Waited < 1.5 || (Nav && Nav->IsNavigationBuildInProgress() && Waited < 30.0)))
        {
            return;
        }
        P.NavWait = Waited;
        UE_LOG(LogTemp, Display, TEXT("GameplayCheck: t=0 after %.1f s of setup, world time %.1f"), Waited, WorldNow);
        GCBegin(Mode, P, World);
        // As Godot's loop: t = 0 is a tick, and each frame's reading and orders come after its units' ticks.
        // Otherwise an order due on a tick ran in that tick, a tick ahead of Godot's, by whichever ticked first.
        if (UEIGridNav* Grid = UEIGridNav::Get(World))
        {
            Grid->RestartClockForCheck();
        }
        for (const FGCActor& A : P.Actors)
        {
            if (AEIUnit* U = A.Unit.Get())
            {
                Mode.AddTickPrerequisiteActor(U);
                Mode.AddTickPrerequisiteActor(U->GetController());
            }
        }
        GCRunSteps(Mode, P);
        P.Phase = 2;
        return;
    }
    P.Now = WorldNow - P.Start;
    const bool bSample = P.Now >= P.NextSample;
    if (bSample)
    {
        P.NextSample = P.Now + ei::play::LogicTick;
        ++P.Samples;
    }
    GCGlobalEvents(P, World);
    for (FGCActor& A : P.Actors)
    {
        GCPollActor(P, A, bSample);
    }
    if (bSample && P.bLogStates)
    {
        P.Tick = P.Samples;
        GCCaptureState(P, Mode, World);
    }
    if (World->IsPaused())
    {
        // The hero's death pauses a campaign world (the game over screen): no more game time.
        UE_LOG(LogTemp, Display, TEXT("GameplayCheck: world paused at %.1f s, %d events"), P.Now, P.Events.Num());
        GCEvent(P, TEXT("paused"), TEXT("world"));
        GCFinish(P, FString());
        return;
    }
    GCRunSteps(Mode, P);
    if (P.StopAt == TNumericLimits<double>::Max())
    {
        for (const TSharedPtr<FJsonValue>& Key : P.Spec->GetArrayField(TEXT("stop_on")))
        {
            if (P.Seen.Contains(Key->AsString()))
            {
                P.StopAt = P.Now + P.Spec->GetNumberField(TEXT("stop_delay"));
                break;
            }
        }
    }
    if (P.Now >= P.Spec->GetNumberField(TEXT("duration")) || P.Now >= P.StopAt)
    {
        UE_LOG(LogTemp, Display, TEXT("GameplayCheck: done at %.1f s, %d samples, %d events"), P.Now, P.Samples, P.Events.Num());
        GCFinish(P, FString());
    }
}
