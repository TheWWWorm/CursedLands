#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGuestTypes.h"
#include "EIFormats_unit_view.h"
#include "EITutorial.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-370: tutorial_context.gd sample() is one function on both seats (EITutorial::FillSample over the authority's
// EITutorial::AuthorityFacts). The host's HUD built its sample from its units and the guest's field by field from its
// views: an opponent gone from the world was state 2 (gone, no victory) on the host and left out on the guest, and only
// the guest dropped a row whose unit lay dead. Godot runs one TutorialContext.sample on every peer
// (tutorial_context.gd: my_units() keeps the living; an enemy no longer is_instance_valid is erased without a victory).
// Here each seat resolves the same facts to its own bodies: the host its units, the guest its views of them.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTutorialSampleTest, "CursedLands.Coop.Architecture.OneTutorialSample",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTutorialSampleTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Hero = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Fallen = World->SpawnActor<AEIUnit>(FVector(1400, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Foe = World->SpawnActor<AEIUnit>(FVector(1800, -2600, 100), FRotator::ZeroRotator, Spawn);
    auto* Slain = World->SpawnActor<AEIUnit>(FVector(1900, -2700, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("the hero, a fallen companion and two opponents"), Hero && Fallen && Foe && Slain)) return false;
    Hero->bPlayerUnit = true;Hero->Stats.MaxHP = 30;Hero->HP = 12;Hero->Stance = 0;Hero->bGaitRun = true;Hero->bAggressive = false;
    Fallen->bPlayerUnit = true;Fallen->Stats.MaxHP = 20;
    Fallen->Kill();Slain->Kill();
    if (!TestTrue(TEXT("the companion and one opponent lie dead"), !Fallen->IsAlive() && !Slain->IsAlive())) return false;
    const auto IdOf = [](const AEIUnit& U) { return int64(U.GetUniqueID()); };
    const int64 HeroId = IdOf(*Hero), FallenId = IdOf(*Fallen), FoeId = IdOf(*Foe), SlainId = IdOf(*Slain);
    const int64 GoneId = FMath::Max(FMath::Max(HeroId, FallenId), FMath::Max(FoeId, SlainId)) + 1000;  // no longer in the world

    // The authority's facts for this player: a row for each unit it lists (the companion fell since it was listed).
    TSet<const AEIUnit*> Mine{Hero, Fallen};
    TArray<FEICoopTutorialRow> Rows;
    TArray<int64> Opponents;
    EITutorial::AuthorityFacts(*World, Mine, nullptr, nullptr, nullptr, IdOf, Rows, Opponents);
    TestEqual(TEXT("the authority lists a row for each of the player's units"), Rows.Num(), 2);
    TestTrue(TEXT("no unit fights here: no opponent yet"), Opponents.IsEmpty());
    for (FEICoopTutorialRow& Row : Rows)
    {
        Row.Actions = 3;
        if (Row.Entity == HeroId) Row.ReadyHeal = TEXT("healing");
    }
    Opponents = {FoeId};  // the fight the authority found

    // Each seat's bodies: the host's units; the guest's views of the same units (feet in cm, health, stance, mode).
    TMap<int64, const AEIUnit*> Units;
    for (const AEIUnit* U : {Hero, Fallen, Foe, Slain}) Units.Add(IdOf(*U), U);
    TMap<int64, ei::unitview::Record> Views;
    for (const auto& Pair : Units)
    {
        const AEIUnit* U = Pair.Value;
        ei::unitview::Record R;
        R.alive = U->IsAlive();
        const FVector At = U->GetActorLocation();
        R.feet = {At.X, At.Y, At.Z};
        R.health = U->HP;R.maxHealth = U->Stats.MaxHP;
        R.stance = uint8(U->Stance);R.run = U->bGaitRun;R.aggressive = U->bAggressive;
        Views.Add(Pair.Key, R);
    }
    const auto HostBody = [&](int64 Id) { return EITutorial::BodyOf(Units.FindRef(Id)); };
    const auto GuestBody = [&](int64 Id) { return EITutorial::BodyOf(static_cast<const ei::unitview::Record*>(Views.Find(Id))); };
    const std::vector<int64_t> Tracked{FoeId, SlainId, GoneId};
    const auto Sample = [&](TFunctionRef<EITutorial::FBody(int64)> Body, int64 First)
    {
        ei::tutorial::Sample S;
        EITutorial::FillSample(S, Rows, Opponents, Tracked, First, Body);
        return S;
    };
    const ei::tutorial::Sample HostSample = Sample(HostBody, HeroId), GuestSample = Sample(GuestBody, HeroId);
    for (const ei::tutorial::Sample* S : {&HostSample, &GuestSample})
    {
        const TCHAR* Seat = S == &HostSample ? TEXT("host") : TEXT("guest");
        const auto State = [S](int64 Id) { const auto It = S->opponentState.find(Id); return It == S->opponentState.end() ? -1 : It->second; };
        TestTrue(*FString::Printf(TEXT("%s: the authority's fight is on"), Seat), S->combat && S->opponents == std::vector<int64_t>{FoeId});
        TestEqual(*FString::Printf(TEXT("%s: a fighting opponent is alive (0)"), Seat), State(FoeId), 0);
        TestEqual(*FString::Printf(TEXT("%s: a slain opponent is dead (1)"), Seat), State(SlainId), 1);
        TestEqual(*FString::Printf(TEXT("%s: an opponent gone from the world is gone (2; before: the guest left it out)"), Seat), State(GoneId), 2);
        if (!TestEqual(*FString::Printf(TEXT("%s: the fallen companion's row is dropped, the hero's kept"), Seat), int32(S->heroes.size()), 1)) continue;
        const ei::tutorial::HeroSample& H = S->heroes[0];
        TestEqual(*FString::Printf(TEXT("%s: the hero's row"), Seat), H.uid, HeroId);
        TestTrue(*FString::Printf(TEXT("%s: the place in metres with Y flipped"), Seat), FMath::IsNearlyEqual(H.x, 12.0f) && FMath::IsNearlyEqual(H.y, 23.0f));
        TestTrue(*FString::Printf(TEXT("%s: the health"), Seat), FMath::IsNearlyEqual(H.hp, 12.0f) && FMath::IsNearlyEqual(H.maxHp, 30.0f));
        TestEqual(*FString::Printf(TEXT("%s: the gait"), Seat), H.gait, Hero->Gait());
        TestFalse(*FString::Printf(TEXT("%s: the mode"), Seat), H.aggressive);
        TestEqual(*FString::Printf(TEXT("%s: the attacks the authority counted"), Seat), H.actions, 3);
        TestTrue(*FString::Printf(TEXT("%s: the first selected unit offers its heal"), Seat), H.healSpell == "healing");
    }
    // The heal is the first selected unit's only, on both seats alike.
    for (const ei::tutorial::Sample& S : {Sample(HostBody, 0), Sample(GuestBody, 0)})
        TestTrue(TEXT("nobody selected: no heal offered"), S.heroes.size() == 1 && S.heroes[0].healSpell.empty());

    // The observer reads both seats' samples alike: the slain opponent ends the fight in a victory on each, the gone one
    // leaves without one.
    ei::tutorial::Context HostContext, GuestContext;
    HostContext.sample(HostSample);GuestContext.sample(GuestSample);
    TestTrue(TEXT("both observers keep the same opponents"), HostContext.tracked() == GuestContext.tracked());
    return !HasAnyErrors();
}
#endif
