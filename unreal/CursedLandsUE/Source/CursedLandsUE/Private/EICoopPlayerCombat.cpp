#include "EICoopPlayerController.h"
#include "EICoopGameMode.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "Engine/World.h"
#include "UnrealClient.h"
#include "RHI.h"
#include "Misc/CommandLine.h"
#include "HAL/FileManager.h"

void AEICoopPlayerController::ServerCombatIntent_Implementation(int64 Sequence, int64 Epoch, const FString &Zone,
                                                                uint8 Action, int64 Entity, int64 Target,
                                                                const FString &Spell, const FVector2D &Goal, int32 Aim,
                                                                bool bInPlace, bool bRun, bool HasView, const FVector& ViewOffset, const FVector& ViewDirection)
{
    if (auto Mode = GetWorld()->GetAuthGameMode<AEICoopGameMode>())
        Mode->QueueCombatIntent(this, Sequence, Epoch, Zone, Action, Entity, Target, Spell, Goal, Aim, bInPlace, bRun, HasView, ViewOffset, ViewDirection);
}
void AEICoopPlayerController::ClientCombatStage_Implementation(int32 Stage, int64 Target, const FString &Spell,
                                                               float Hp, float Mana)
{
    if (GetNetMode() != NM_Client)
        return;
    auto &S = *CoopClient;
    if (!S.Combat || Stage <= S.CombatStage)
        return;
    S.CombatStage = Stage;
    S.CombatTarget = Target;
    S.CombatSpell = Spell;
    S.CombatHp = Hp;
    S.CombatMana = Mana;
    S.CombatSent = false;
    S.PhaseAge = 0;
    if (Stage == 4)
    {
        S.PaidClientManaBefore = Mana;
        S.PaidClientHpBefore = Hp;
    }
}
bool AEICoopPlayerController::SendOwnedAttack(int64 Target, int32 Aim, bool bRun)
{
    auto &S = *CoopClient;
    if (!S.Baseline || GetNetMode() != NM_Client)
        return false;
    ServerCombatIntent(++S.Outbound, S.Epoch, TEXT("gz1g"), 3, S.Owned, Target, FString(), FVector2D::ZeroVector, Aim,
                       false, bRun, false, FVector::ZeroVector, FVector::ZeroVector);
    return true;
}
bool AEICoopPlayerController::SendOwnedCast(const FString &Spell, int64 Target, const FVector2D &Goal, bool bInPlace)
{
    auto &S = *CoopClient;
    if (!S.Baseline || GetNetMode() != NM_Client)
        return false;
    ServerCombatIntent(++S.Outbound, S.Epoch, TEXT("gz1g"), 4, S.Owned, Target, Spell, Goal, -1, bInPlace, false, false, FVector::ZeroVector, FVector::ZeroVector);
    return true;
}
void AEICoopPlayerController::CombatProbeTick(float DeltaSeconds)
{
    auto &S = *CoopClient;
    auto Own = Replicas.FindRef(S.Owned);
    auto Target = Replicas.FindRef(S.CombatTarget);
    if (!S.Baseline || !Own || !Target || S.ReportSent)
        return;
    if (S.CombatStage >= 5 && Target->HP > S.PaidClientHpBefore + .5f && Own->Mana < S.PaidClientManaBefore - .1f)
        S.ObservedPaid = true;
    if (S.CombatStage == 1)
    {
        if (!S.CombatSent && S.PhaseAge > .3)
        {
            ServerCombatIntent(1, S.Epoch, TEXT("gz1g"), 4, S.Host, S.Host, S.CombatSpell, FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            S.Outbound = 1;
            SendOwnedAttack(S.Host);
            ServerCombatIntent(2, S.Epoch, TEXT("gz1g"), 3, S.Owned, S.Host, FString(), FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            ServerCombatIntent(3, S.Epoch, TEXT("gz1g"), 4, S.Owned, 999999, S.CombatSpell, FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            ServerCombatIntent(4, S.Epoch, TEXT("gz1g"), 4, S.Owned, S.Host, TEXT("fireworks"), FVector2D::ZeroVector,
                               -1, false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            S.Outbound = 4;
            S.CombatSent = true;
        }
        if (S.CombatSent && Target->HP < S.CombatHp - .5f && S.Outbound == 4)
        {
            S.ObservedDamage = true;
            SendOwnedStop();
        }
    }
    else if (S.CombatStage == 2)
    {
        if (!S.CombatSent && Own->Mana == 0)
        {
            SendOwnedCast(S.CombatSpell, S.Host, FVector2D::ZeroVector);
            ServerCombatIntent(6, S.Epoch, TEXT("gz1g"), 4, S.Owned, S.Host, S.CombatSpell, FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            S.CombatSent = true;
            S.PhaseAge = 0;
        }
        if (S.CombatSent && S.PhaseAge > 2.5 && Own->Mana == 0 && FMath::Abs(Target->HP - S.CombatHp) < .01f &&
            S.Outbound == 6)
        {
            S.ObservedWait = true;
            SendOwnedStop();
        }
    }
    else if (S.CombatStage == 3)
    {
        if (!S.CombatSent && Own->Mana > 0)
        {
            SendOwnedCast(S.CombatSpell, S.Host, FVector2D::ZeroVector, true);
            SendOwnedCast(S.CombatSpell, S.Host, FVector2D::ZeroVector);
            ServerCombatIntent(9, S.Epoch, TEXT("gz1g"), 4, S.Owned, S.Host, S.CombatSpell, FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            S.CombatSent = true;
        }
        if (S.CombatSent && Target->HP > S.CombatHp + .5f && Own->Mana < S.CombatMana - .1f && S.Outbound == 9)
        {
            S.ObservedHeal = true;
            SendOwnedStop();
        }
    }
    else if (S.CombatStage == 4 && !S.CombatSent && Own->Mana >= S.CombatMana - .01f &&
             Target->HP <= S.CombatHp + .1f && S.PhaseAge > .3)
    {
        if (!GUsingNullRHI && FParse::Param(FCommandLine::Get(), TEXT("EICoopCapture")))
        {
            FScreenshotRequest::RequestScreenshot(S.Result + TEXT(".png"), false, false);
            S.CombatScreenshot = true;
        }
        SendOwnedCast(S.CombatSpell, S.Host, FVector2D::ZeroVector);
        ServerCombatIntent(11, S.Epoch, TEXT("gz1g"), 4, S.Owned, S.Host, S.CombatSpell, FVector2D::ZeroVector, -1,
                           false, false, false, FVector::ZeroVector, FVector::ZeroVector);
        S.CombatSent = true;
    }
    else if (S.CombatStage == 5 && !S.CombatSent)
    {
        SendOwnedStop();
        ServerCombatIntent(11, S.Epoch, TEXT("gz1g"), 4, S.Owned, S.Host, S.CombatSpell, FVector2D::ZeroVector, -1,
                           false, false, false, FVector::ZeroVector, FVector::ZeroVector);
        S.CombatSent = true;
    }
    else if (S.CombatStage == 6)
    {
        if (!S.CombatSent && Own->Dead)
        {
            S.ObservedDead = true;
            SendOwnedAttack(S.Host);
            ServerCombatIntent(13, S.Epoch, TEXT("gz1g"), 3, S.Owned, S.Host, FString(), FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            SendOwnedCast(S.CombatSpell, S.Host, FVector2D::ZeroVector);
            ServerCombatIntent(14, S.Epoch, TEXT("gz1g"), 4, S.Owned, S.Host, S.CombatSpell, FVector2D::ZeroVector, -1,
                               false, false, false, FVector::ZeroVector, FVector::ZeroVector);
            ServerCombatIntent(15, 0, TEXT("gz1g"), 3, S.Owned, S.Host, FString(), FVector2D::ZeroVector, -1, false,
                               false, false, FVector::ZeroVector, FVector::ZeroVector);
            S.Outbound = 15;
            SendOwnedStop();
            S.CombatSent = true;
            S.PhaseAge = 0;
        }
        const bool CaptureReady = GUsingNullRHI || !FParse::Param(FCommandLine::Get(), TEXT("EICoopCapture")) ||
                                  IFileManager::Get().FileExists(*(S.Result + TEXT(".png")));
        if (S.CombatSent && S.PhaseAge > 1.2 && S.Rejected >= 8 && S.ObservedDamage && S.ObservedHeal &&
            S.ObservedWait && S.ObservedPaid && S.ObservedDead && CaptureReady)
        {
            S.ReportSent = true;
            ServerProbeComplete(S.Epoch, S.ReceivedSnapshots, S.Rejected, S.StaleSnapshots, S.NoSimulationViolations);
        }
    }
}
