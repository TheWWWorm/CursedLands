#if WITH_DEV_AUTOMATION_TESTS
// CL-423: the pad's target hostility (pad_field.gd _candidates, _verb and _ring_entries, world_labels.gd: world.is_enemy
// against leader() on every peer) was the leader's AI on the host and the hero's list (FEICoopGuestView::Hostile) on a
// guest. Both read AEICampaignViewController::FieldEnemyOf for the seat's leader now: the host asks it, a guest reads the
// authority's answer for its leader from the view's PartyHostile (EICoopGuest::AddPartyHostile, PartyHostileTo).
#include "EICampaignViewController.h"
#include "EICoopGuest.h"
#include "EICoopGuestTypes.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* OnePadHostilityGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}
}

// A party of a hero (hostile to the enemy's side) and a companion at peace with that side. With either one leading,
// the host's own pad (UpdatePadTarget's candidates, SeatPadClick, PadWorldLabels' red name) and a guest's read of the
// authority's view for that leader agree. The old guest read its hero's list whoever led, so with the companion
// leading it marked a unit at peace with its leader as the target to attack.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePadHostilityTest, "CursedLands.Coop.Architecture.OnePadHostility",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOnePadHostilityTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (UGameInstance* GI = OnePadHostilityGame()) World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("world hostility service"), Hostility)) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TArray<AEIUnit*> Units;
    for (int32 I = 0; I < 3; ++I)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(1000 + 120 * I, -1000, 0), FRotator::ZeroRotator, Spawn);
        // The isolated world never begins play, so nothing auto-possesses the unit: give it its AI as play would.
        if (U && !U->GetController()) U->SpawnDefaultController();
        if (!TestNotNull(TEXT("unit"), U) || !TestNotNull(TEXT("the unit's AI"), Cast<AEIUnitAI>(U->GetController()))) return false;
        U->Prototype = TEXT("Human Hero");
        U->DisplayName = FString::Printf(TEXT("Unit %d"), I);
        U->Stats.MaxHP = 50;
        U->HP = 50;
        Units.Add(U);
    }
    AEIUnit* Hero = Units[0];
    AEIUnit* Companion = Units[1];
    AEIUnit* Enemy = Units[2];
    Hero->bPlayerUnit = Companion->bPlayerUnit = true;
    Hero->SetSide(1);
    Companion->SetSide(2);
    Enemy->SetSide(7);
    for (AEIUnit* U : Units) Hostility->Register(U);
    Hostility->RestoreMask(Hero, {7});
    Hostility->RestoreMask(Companion, {7});
    Companion->PeaceSides.Add(7);
    if (!TestTrue(TEXT("the hero is hostile to the enemy, the companion at peace with it"),
        AEICampaignViewController::FieldEnemyOf(Hero, Enemy) && !AEICampaignViewController::FieldEnemyOf(Companion, Enemy))) return false;

    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("the host's seat"), Host)) return false;
    Host->SetParty({Hero, Companion});

    // The authority's view for a guest with the same party, as PublishGuest builds it over the field's units.
    constexpr int64 HeroId = 1, CompanionId = 2, EnemyId = 3;
    const TArray<TPair<const AEIUnit*, int64>> Party{{Hero, HeroId}, {Companion, CompanionId}};
    FEICoopGuestView View;
    for (const auto& Entry : TArray<TPair<const AEIUnit*, int64>>{{Hero, HeroId}, {Companion, CompanionId}, {Enemy, EnemyId}})
    {
        EICoopGuest::AddPartyHostile(Party, Entry.Key, Entry.Value, View.PartyHostile);
        if (AEICampaignViewController::FieldEnemyOf(Hero, Entry.Key)) View.Hostile.Add(Entry.Value);  // the hero's list
    }

    // The host's soft target: the hero leading picks the enemy (a neutral is no candidate, ei::pad::unitTargetScore).
    Host->SelectOnly(Hero);
    if (!TestTrue(TEXT("the hero leads the host's pad"), Host->DirectLeader() == Hero)) return false;
    Host->UpdatePadTarget(FVector::ZeroVector);
    if (!TestTrue(TEXT("the host's pad targets the enemy with the hero leading"), Host->PadSoftTarget().Unit.Get() == Enemy)) return false;

    const auto LabelRed = [&]
    {
        TArray<AEIPlayerController::FPadWorldLabel> Labels;
        AEIPlayerController::PadWorldLabels(*Host, Labels);
        const FLinearColor Red(FColor(255, 120, 90));
        for (const auto& L : Labels)
            if (L.Text.Contains(Enemy->DisplayName)) return L.Colour.Equals(Red);
        AddError(TEXT("the enemy's world label is shown"));
        return false;
    };
    struct FCase {const TCHAR* Name; AEIUnit* Lead; int64 LeadId; bool bHostile;};
    for (const FCase& Case : TArray<FCase>{{TEXT("the hero leads"), Hero, HeroId, true},
        {TEXT("the companion leads (before: a guest answered from its hero's list)"), Companion, CompanionId, false}})
    {
        Host->SelectOnly(Case.Lead);
        TestTrue(FString::Printf(TEXT("%s: the host's leader"), Case.Name), Host->DirectLeader() == Case.Lead);
        // The soft target stays on the enemy (no refresh): the click's verb judges it against the new leader.
        const FEISeatClick Click = Host->FieldPadClick();
        TestTrue(FString::Printf(TEXT("%s: the host's target is the enemy"), Case.Name), Click.bUnit && Click.bAlive);
        TestEqual(FString::Printf(TEXT("%s: the host's pad verb hostility"), Case.Name), Click.bHostile, Case.bHostile);
        TestEqual(FString::Printf(TEXT("%s: the host's world label is red"), Case.Name), LabelRed(), Case.bHostile);
        TArray<AEIPlayerController::FPadSoftTarget> Candidates;
        Host->UpdatePadTarget(FVector::ZeroVector, true, &Candidates);
        const bool bCandidate = Candidates.ContainsByPredicate([Enemy](const AEIPlayerController::FPadSoftTarget& T) { return T.Unit.Get() == Enemy; });
        TestEqual(FString::Printf(TEXT("%s: the host's candidates hold the enemy"), Case.Name), bCandidate, Case.bHostile);
        // A guest's seat: the same leader's answer from the authority's view (UpdateGuestPadTarget, SeatPadClick,
        // GuestRingEntries and its world labels read PartyHostileTo for GuestPadLeader).
        TestEqual(FString::Printf(TEXT("%s: a guest's, from the authority's view"), Case.Name),
            View.PartyHostileTo(Case.LeadId, EnemyId), Case.bHostile);
    }
    TestTrue(TEXT("the hero's list alone (the old guest's read) holds the enemy whoever leads"), View.Hostile.Contains(EnemyId));
    TestFalse(TEXT("nobody leading: no hostility"), AEICampaignViewController::FieldEnemyOf(nullptr, Enemy) || View.PartyHostileTo(0, EnemyId));
    return !HasAnyErrors();
}
#endif
