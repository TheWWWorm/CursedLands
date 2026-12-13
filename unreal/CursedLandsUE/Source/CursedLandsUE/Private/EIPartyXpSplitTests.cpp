#if WITH_DEV_AUTOMATION_TESTS
// GPA-combat-14 / GPA-spells-13: a kill's experience is shared by the party members who are alive or can be revived
// (Revive.revivable, xp_rules.gd:189); with the revive option off, a fallen member gets none.
#include "EIGameplaySettings.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFallenMemberXpTest, "CursedLands.Campaign.Combat.FallenPartyMemberSharesExperience",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFallenMemberXpTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    // The two rules this reads, forced the way SavedLeverMotion forces its option, and put back.
    const int32 PreviousRevive = EIOptions::Get("revive"), PreviousFull = EIOptions::Get("sp_full_xp");
    TGuardValue<int32> DefaultRevive(GetMutableDefault<UEIGameplaySettings>()->Revive, 1);
    TGuardValue<int32> DefaultFull(GetMutableDefault<UEIGameplaySettings>()->SpFullXp, 0);
    ON_SCOPE_EXIT { EIOptions::Set("revive", PreviousRevive); EIOptions::Set("sp_full_xp", PreviousFull); };
    const auto Rules = [&](int32 Revive)
    {
        GetMutableDefault<UEIGameplaySettings>()->Revive = Revive;
        return EIOptions::Set("revive", Revive) && EIOptions::Set("sp_full_xp", 0) && UEIGameplaySettings::ReviveNow() == Revive
            && UEIGameplaySettings::SpFullXpNow() == 0;
    };
    const auto Member = [&](double X)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(X, 0.0, 200.0), FRotator::ZeroRotator);
        if (U)
        {
            U->bPlayerUnit = true;
            U->Side = 0;
            U->Stats.Intel = 25.0f;   // 1.04^(Intel - 25) = 1: the share is the experience
            U->Stats.MaxHP = U->HP = 100.0f;
            U->Body.empty = true;
        }
        return U;
    };
    const auto Foe = [&](double X)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(X, 2000.0, 200.0), FRotator::ZeroRotator);
        if (U)
        {
            U->bPlayerUnit = false;
            U->Side = 1;
            U->Stats.KillExperience = 300.0f;
            U->Stats.MaxHP = U->HP = 10.0f;
            U->Body.empty = true;
        }
        return U;
    };
    AEIUnit* A = Member(0.0);
    AEIUnit* B = Member(300.0);
    AEIUnit* C = Member(600.0);
    AEIUnit* First = Foe(0.0);
    AEIUnit* Second = Foe(300.0);
    if (!TestTrue(TEXT("three party members and two foes"), A && B && C && First && Second)) return false;
    C->Kill();
    if (!TestFalse(TEXT("the third member has fallen"), C->IsAlive())) return false;
    if (!TestTrue(TEXT("the revive option is on and the share is whole"), Rules(1))) return false;
    const float A0 = A->Experience, B0 = B->Experience, C0 = C->Experience;
    const FDamageEvent Blow;
    First->TakeDamage(50.0f, Blow, nullptr, A);
    TestFalse(TEXT("the first foe died"), First->IsAlive());
    TestEqual(TEXT("a living member takes a third (before: half, the fallen one not counted)"), A->Experience - A0, 100.0f);
    TestEqual(TEXT("the other living member too"), B->Experience - B0, 100.0f);
    TestEqual(TEXT("the revivable fallen member takes a third as well"), C->Experience - C0, 100.0f);
    // The option off: the original's dead stay dead and take no share.
    if (!TestTrue(TEXT("the revive option is off"), Rules(0))) return false;
    const float A1 = A->Experience, C1 = C->Experience;
    Second->TakeDamage(50.0f, Blow, nullptr, A);
    TestFalse(TEXT("the second foe died"), Second->IsAlive());
    TestEqual(TEXT("two living members split it"), A->Experience - A1, 150.0f);
    TestEqual(TEXT("the fallen member gets nothing without the option"), C->Experience, C1);
    return !HasAnyErrors();
}
#endif
