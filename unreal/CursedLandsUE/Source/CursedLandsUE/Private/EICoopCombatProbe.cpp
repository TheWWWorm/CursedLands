#include "EICoopGameMode.h"
#include "EICoopPlayerController.h"
#include "EICoopInternal.h"
#include "EICoopState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIMapActor.h"
#include "EISpells.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "Engine/NetConnection.h"
#include "NavigationSystem.h"
#include "NavigationPath.h"
#include "UnrealClient.h"
#include "RHI.h"
#include "Misc/CommandLine.h"
#include "Dom/JsonObject.h"

namespace
{
void CoopCombatHealth(AEIUnit *Unit, float Fraction)
{
    if (!Unit->Body.empty)
        ei::play::riseBody(Unit->Body, Unit->Stats.MaxHP * Fraction);
    Unit->HP = Unit->Body.empty ? Unit->Stats.MaxHP * Fraction : ei::play::bodyHp(Unit->Body);
}
void CoopCombatPlace(AEIUnit *Unit, const FVector &Feet)
{
    Unit->SetActorLocation(Feet + FVector(0, 0, Unit->GetSimpleCollisionHalfHeight()), false, nullptr,
                           ETeleportType::TeleportPhysics);
}
bool CoopCombatReachable(AEICoopGameMode *Mode, AEIUnit *Unit, float Radius, FVector &Out)
{
    auto Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Mode->GetWorld());
    if (!Nav)
        return false;
    for (int32 Index = 0; Index < 48; ++Index)
    {
        const float Angle = Index * UE_TWO_PI / 48;
        FNavLocation Spot;
        if (!Nav->ProjectPointToNavigation(Unit->FeetLocation() +
                                               FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0),
                                           Spot, FVector(100, 100, 2000)))
            continue;
        if (FVector::Dist2D(Unit->FeetLocation(), Spot.Location) < Radius - 100)
            continue;
        bool Free = true;
        for (auto Other : Mode->Units)
            if (Other && Other != Mode->Party[0] && Other != Unit && Other->IsAlive() &&
                FVector::Dist2D(Other->FeetLocation(), Spot.Location) <
                    Other->BodyRadius() + Mode->Party[0]->BodyRadius() + 10)
            {
                Free = false;
                break;
            }
        if (!Free)
            continue;
        auto Path =
            UNavigationSystemV1::FindPathToLocationSynchronously(Mode, Unit->GetActorLocation(), Spot.Location, Unit);
        if (Path && Path->IsValid() && !Path->IsPartial() && Path->GetPathLength() < Radius * 4)
        {
            Out = Spot.Location;
            return true;
        }
    }
    return false;
}
} // namespace
void AEICoopGameMode::QueueCombatIntent(AEICoopPlayerController *Sender, int64 Sequence, int64 Epoch,
                                        const FString &Zone, uint8 Action, int64 Entity, int64 Target,
                                        const FString &Spell, const FVector2D &Goal, int32 Aim, bool bInPlace,
                                        bool bRun, bool HasView, const FVector& ViewOffset, const FVector& ViewDirection)
{
    auto &S = *CoopAuthority;
    if (S.Pending.Num() >= 128 || Zone.Len() > 128 || Spell.Len() > 128)
    {
        if (Sender && Sender->GetNetConnection())
            Sender->GetNetConnection()->Close();
        return;
    }
    FEICoopAuthorityState::FInput Input;
    Input.Sender = Sender;
    Input.Value.sequence = uint64(Sequence);
    Input.Value.epoch = uint64(Epoch);
    Input.Value.zone = TCHAR_TO_UTF8(*Zone);
    auto &Command = Input.Value.command;
    Command.action = ei::coop::Action(Action);
    Command.actor = uint64(Entity);
    Command.target = uint64(Target);
    Command.spell = TCHAR_TO_UTF8(*Spell.ToLower());
    Command.x = Goal.X;
    Command.y = Goal.Y;
    Command.aim = Aim;
    Command.inPlace = bInPlace;
    Command.run = bRun;
    Command.hasView=HasView;Command.viewOffset={float(ViewOffset.X),float(ViewOffset.Y),float(ViewOffset.Z)};
    Command.viewDirection={float(ViewDirection.X),float(ViewDirection.Y),float(ViewDirection.Z)};
    S.Pending.Add(MoveTemp(Input));
}
bool AEICoopGameMode::PrepareCombatProbe()
{
    auto &S = *CoopAuthority;
    auto C = Party[1].Get();
    auto T = Party[0].Get();
    auto AI = Cast<AEIUnitAI>(C->GetController());
    auto Data = UEIGameDataSubsystem::Get(this);
    auto Spells = UEISpellSubsystem::Get(this);
    if (!AI || !Data || !Data->Game().db || !Spells)
        return false;
    const auto Spell = ei::spells::parse(*Data->Game().db, "healing");
    if (!Spell.proto || Spell.range <= 0)
        return false;
    S.HealingRange = float(Spell.range) * 100;
    for (auto Unit : {C, T})
    {
        Unit->Stats.HealthRegen = Unit->Stats.RegenHpPercent = Unit->Stats.ManaRegen = Unit->Stats.RegenManaPercent = 0;
        Unit->bAggressive = false;
        Unit->Buffs.clear();
    }
    T->Armors.Reset();
    T->RefreshEquipment();
    T->Stats.HealthRegen = T->Stats.RegenHpPercent = 0;
    T->Stats.ManaRegen = T->Stats.RegenManaPercent = 0;
    T->Stats.Armour.Init(0, 7);
    T->Stats.Parry = 0;
    T->Stats.HeldWeaponType = 5;
    T->Stats.WeaponTypeId = 5;
    T->Stats.MaxHP = 200;
    if (!T->Body.empty)
        ei::play::setBodyMaxHp(T->Body, 200);
    CoopCombatHealth(T, 1);
    C->Stats.ToHit = 1000;
    C->Stats.HitRandom = 0;
    C->Stats.DamageMin = C->Stats.DamageMax = 5;
    C->Stats.DamageTypes.Init(0, 7);
    C->Stats.DamageTypes[2] = 1;
    C->Spells = {TEXT("healing")};
    for (int32 &Skill : C->Skills)
        Skill = FMath::Max(Skill, int32(Spell.complex) + 1);
    C->Stats.Intel = 25;
    C->Stats.MaxMana = FMath::Max(1000.f, float(Spell.mana) * 3);
    C->Mana = C->Stats.MaxMana;
    // Slow the authored clip normally, preserving its actual ADB hit frame and payment schedule.
    C->Stats.CastAnimSpeed = .5f;
    if (!C->CanUseSpell(TEXT("healing")))
        return false;
    FVector InitialSpot;
    if (!CoopCombatReachable(this, C, 600, InitialSpot))
        return false;
    CoopCombatPlace(T, InitialSpot);
    S.HostStart = T->FeetLocation();
    S.CombatAttackFrom = C->FeetLocation();
    S.AttackHpBefore = T->HP;
    S.HealsStart = Spells->Heals;
    S.CombatCastsStart = AI->CastsStarted;
    S.CombatStrikeStart = AI->Hits;
    ObserveCombatMoves(AI);
    S.CombatPrepared = true;
    return true;
}
void AEICoopGameMode::SendCombatStage(AEICoopPlayerController *Sender, int32 Stage)
{
    auto &S = *CoopAuthority;
    S.CombatStage = Stage;
    S.CombatStageAge = 0;
    Sender->ClientCombatStage(Stage, S.HostEntity, TEXT("healing"), Party[0]->HP, Party[1]->Mana);
}
void AEICoopGameMode::CombatProbeTick(float DeltaSeconds)
{
    auto &S = *CoopAuthority;
    if (!S.CombatPrepared || S.Finished)
        return;
    S.CombatStageAge += DeltaSeconds;
    auto C = Party[1].Get();
    auto T = Party[0].Get();
    auto AI = Cast<AEIUnitAI>(C->GetController());
    auto Spells = UEISpellSubsystem::Get(this);
    if (!AI || !Spells)
    {
        WriteAuthorityResult(TEXT("combat actors lost"));
        return;
    }
    S.CombatHealsNow = Spells->Heals;
    AEICoopPlayerController *Peer = nullptr;
    for (auto &P : S.Peers)
        if (P.Ready)
        {
            Peer = P.Controller.Get();
            break;
        }
    if (!Peer)
        return;
    if (S.CombatStageAge > 35)
    {
        WriteAuthorityResult(FString::Printf(TEXT("combat stage %d timed out"), S.CombatStage));
        return;
    }
    if (S.CombatStage == 1)
    {
        S.AttackTravel = FMath::Max(S.AttackTravel, float(FVector::Dist2D(S.CombatAttackFrom, C->FeetLocation())));
        if (S.Stops >= 1 && AI->IsIdle() && T->HP < S.AttackHpBefore - .5f && AI->Hits > S.CombatStrikeStart)
        {
            S.AttackHpDelta = S.AttackHpBefore - T->HP;
            C->Mana = 0;
            SendCombatStage(Peer, 2);
        }
    }
    else if (S.CombatStage == 2 && S.Stops >= 2 && AI->IsIdle() && AI->CastWaits > 0)
    {
        S.StarvedNoPay = C->Mana == 0 && AI->CastsStarted == S.CombatCastsStart && Spells->Heals == S.HealsStart;
        if (!S.StarvedNoPay)
        {
            WriteAuthorityResult(TEXT("starved cast paid or applied"));
            return;
        }
        FVector Spot;
        if (!CoopCombatReachable(this, C, S.HealingRange + 400, Spot))
        {
            WriteAuthorityResult(TEXT("no complete out-of-range healing path"));
            return;
        }
        CoopCombatPlace(T, Spot);
        S.HealHpBefore = T->HP;
        S.CombatHealFrom = C->FeetLocation();
        C->Mana = C->Stats.MaxMana;
        S.OrdinaryManaBefore = C->Mana;
        SendCombatStage(Peer, 3);
    }
    else if (S.CombatStage == 3)
    {
        S.HealTravel = FMath::Max(S.HealTravel, float(FVector::Dist2D(S.CombatHealFrom, C->FeetLocation())));
        if (S.Stops >= 3 && T->HP > S.HealHpBefore + .5f && AI->CastsStarted == S.CombatCastsStart + 1 &&
            Spells->Heals == S.HealsStart + 1)
        {
            S.HealHpDelta = T->HP - S.HealHpBefore;
            S.OrdinaryCost = S.OrdinaryManaBefore - C->Mana;
            FVector Spot;
            if (!CoopCombatReachable(this, C, 300, Spot))
            {
                WriteAuthorityResult(TEXT("no reachable nearby paid-cast target"));
                return;
            }
            CoopCombatPlace(T, Spot);
            CoopCombatHealth(T, .5f);
            C->Mana = C->Stats.MaxMana;
            S.PaidManaBefore = C->Mana;
            S.PaidHpBefore = T->HP;
            S.PaidHealsBefore = Spells->Heals;
            SendCombatStage(Peer, 4);
        }
    }
    else if (S.CombatStage == 4 && AI->CastsStarted == S.CombatCastsStart + 2)
    {
        if (Spells->Heals != S.PaidHealsBefore || AI->LastCastFire < 4)
        {
            WriteAuthorityResult(TEXT("paid replacement probe missed real scheduled interval"));
            return;
        }
        // CL-940 / PAR-5f4ba87: starting the clip schedules a cost. Only
        // ReleasePending spends it, even when a network Stop intervenes.
        S.ScheduledCost = AI->LastCastCost;
        S.PaidAtStart = S.PaidManaBefore - C->Mana;
        SendCombatStage(Peer, 5);
    }
    else if (S.CombatStage == 5 && S.Stops >= 4 && Spells->Heals == S.PaidHealsBefore + 1 &&
             T->HP > S.PaidHpBefore + .5f)
    {
        S.PaidHpDelta = T->HP - S.PaidHpBefore;
        S.PaidCost = S.PaidManaBefore - C->Mana;
        if (!S.PaidStoppedBeforeRelease || S.PaidAtStart != 0 || S.PaidAtStop != 0 ||
            S.ScheduledCost <= 0 || S.PaidCost <= 0 || FMath::Abs(S.PaidCost - S.ScheduledCost) > .01f ||
            AI->CastsStarted != S.CombatCastsStart + 2)
        {
            WriteAuthorityResult(TEXT("queued heal did not pay exactly once at release after network Stop"));
            return;
        }
        C->Kill(ei::anim::BlowSide::Front);
        if (C->IsAlive())
        {
            WriteAuthorityResult(TEXT("real death path failed"));
            return;
        }
        SendCombatStage(Peer, 6);
    }
    if (S.CombatStage >= 4 && !GUsingNullRHI && FParse::Param(FCommandLine::Get(), TEXT("EICoopCapture")) &&
        !S.CombatScreenshot)
    {
        FScreenshotRequest::RequestScreenshot(S.Result + TEXT(".png"), false, false);
        S.CombatScreenshot = true;
    }
}
void AEICoopGameMode::AppendCombatResult(const TSharedRef<FJsonObject> &Json)
{
    auto &S = *CoopAuthority;
    auto Guest = Party.IsValidIndex(1) ? Party[1].Get() : nullptr;
    auto AI = Guest ? Cast<AEIUnitAI>(Guest->GetController()) : nullptr;
    Json->SetBoolField(TEXT("combat"), true);
    Json->SetNumberField(TEXT("combat_stage"), S.CombatStage);
    Json->SetNumberField(TEXT("attack_intents"), S.Attacks);
    Json->SetNumberField(TEXT("cast_intents"), S.CastIntents);
    Json->SetNumberField(TEXT("attack_damage"), S.AttackHpDelta);
    Json->SetNumberField(TEXT("attack_travel_cm"), S.AttackTravel);
    Json->SetNumberField(TEXT("healing_delta"), S.HealHpDelta);
    Json->SetNumberField(TEXT("healing_travel_cm"), S.HealTravel);
    Json->SetNumberField(TEXT("ordinary_payment"), S.OrdinaryCost);
    Json->SetNumberField(TEXT("scheduled_payment"), S.ScheduledCost);
    Json->SetNumberField(TEXT("paid_payment_at_start"), S.PaidAtStart);
    Json->SetNumberField(TEXT("paid_payment_before_release"), S.PaidAtStop);
    Json->SetNumberField(TEXT("paid_payment"), S.PaidCost);
    Json->SetNumberField(TEXT("paid_heal_delta"), S.PaidHpDelta);
    Json->SetBoolField(TEXT("starved_no_payment"), S.StarvedNoPay);
    Json->SetBoolField(TEXT("stop_before_paid_release"), S.PaidStoppedBeforeRelease);
    Json->SetNumberField(TEXT("casts_started"), AI ? AI->CastsStarted - S.CombatCastsStart : -1);
    Json->SetNumberField(TEXT("heals_applied"), S.CombatHealsNow - S.HealsStart);
    Json->SetBoolField(TEXT("guest_actor_present"), Guest != nullptr);
    Json->SetBoolField(TEXT("guest_actor_dead"), Guest && !Guest->IsAlive());
}
