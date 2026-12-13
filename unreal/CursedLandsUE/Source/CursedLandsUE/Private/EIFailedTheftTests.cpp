#if WITH_DEV_AUTOMATION_TESTS
// GPA-spells-10: a failed theft marks the victim's side against the thief's; the victim does not fight at once, and a
// victim of the thief's own side is not marked (Session.steal -> _hate only).
#include "EIMapActor.h"
#include "EIFormats_arena_terrain.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFailedTheftMarksOnlyTest, "CursedLands.Campaign.Interaction.FailedTheftOnlyMarks",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFailedTheftMarksOnlyTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("state and hostility"), GS && Hostility)) return false;
    World->SetGameState(GS);

    const auto Spawn = [&](const FVector& At, int32 Side, bool bParty, float Steal) -> AEIUnit*
    {
        const FTransform Transform(FRotator::ZeroRotator, At);
        auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return nullptr;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bParty;
        U->Side = Side;
        U->FinishSpawning(Transform);
        U->Stats.MaxHP = U->HP = 100.0f;
        U->Body.empty = true;
        U->Stats.StealValue = Steal;
        if (!bParty)
        {
            AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
            if (!AI) return nullptr;
            AI->Possess(U);
            AI->SetMotivations(1, 0, false);   // a standard NPC: it fights what it hates
            Hostility->Register(U);            // no mask: it hates nobody yet
        }
        return U;
    };
    AEIUnit* Thief = Spawn(FVector(0, 0, 200), 0, true, 1.0f);
    AEIUnit* Stranger = Spawn(FVector(100, 0, 200), 1, false, 50.0f);    // another side: relation 1
    AEIUnit* Kin = Spawn(FVector(200, 0, 200), 0, false, 50.0f);         // the thief's own side
    if (!TestTrue(TEXT("a thief and two victims"), Thief && Stranger && Kin)) return false;
    AEIUnitAI* StrangerAI = Cast<AEIUnitAI>(Stranger->GetController());
    AEIUnitAI* KinAI = Cast<AEIUnitAI>(Kin->GetController());
    if (!TestTrue(TEXT("their minds"), StrangerAI && KinAI)) return false;
    TestFalse(TEXT("the stranger hates nobody yet"), Hostility->Hates(Stranger, 0));

    const int32 Failed = GS->TheftsFailed;
    GS->TakeTheft(Thief, Stranger);
    TestEqual(TEXT("the theft failed (1 against 50)"), GS->TheftsFailed, Failed + 1);
    TestTrue(TEXT("the victim's side now hates the thief's"), Hostility->Hates(Stranger, 0));
    TestTrue(TEXT("but it does not fight yet; its own look answers (before: Hate also set it fighting)"),
        StrangerAI->IsIdle() && StrangerAI->CurrentTarget() == nullptr);

    GS->TakeTheft(Thief, Kin);
    TestEqual(TEXT("a theft from the thief's own side fails too"), GS->TheftsFailed, Failed + 2);
    TestFalse(TEXT("and marks nothing (the victim counts the thief's side as its own)"), Hostility->Hates(Kin, 0));
    TestTrue(TEXT("nor does it fight"), KinAI->IsIdle());
    return !HasAnyErrors();
}
// PAR-2fd638e (game.exe 0x455680, Diplomacy::OnAttack): a failed theft marks the victim's side against the thief's unless the
// victim's side counts the thief's side as allied (relation 0, the thief's own side included). The neighbour test spares only
// the thief's own side; this one gives a different side id the map's relation 0.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFailedTheftAlliedTest, "CursedLands.Campaign.Interaction.FailedTheftSparesAnAlliedSide",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFailedTheftAlliedTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("state and hostility"), GS && Hostility)) return false;
    World->SetGameState(GS);
    // The map's diplomacy on a flat fixture (as FEICampaignAggressionPickTest builds it).
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map"), Map)) return false;
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Map->SetRelation(1, 0, 1);  // side 1: neutral to the thief's side 0
    Map->SetRelation(2, 0, 0);  // side 2: counts side 0 as allied (a different side id)

    const auto Spawn = [&](const FVector& At, int32 Side, bool bParty, float Steal) -> AEIUnit*
    {
        const FTransform Transform(FRotator::ZeroRotator, At);
        auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return nullptr;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bParty;
        U->Side = Side;
        U->FinishSpawning(Transform);
        U->Stats.MaxHP = U->HP = 100.0f;
        U->Body.empty = true;
        U->Stats.StealValue = Steal;
        if (!bParty)
        {
            AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
            if (!AI) return nullptr;
            AI->Possess(U);
            AI->SetMotivations(1, 0, false);
            Hostility->Register(U);
        }
        return U;
    };
    AEIUnit* Thief = Spawn(FVector(0, 0, 200), 0, true, 1.0f);
    AEIUnit* Neutral = Spawn(FVector(100, 0, 200), 1, false, 50.0f);
    AEIUnit* Ally = Spawn(FVector(200, 0, 200), 2, false, 50.0f);
    if (!TestTrue(TEXT("a thief and two victims"), Thief && Neutral && Ally)) return false;
    if (!TestTrue(TEXT("the fixture's relations: neutral 1, allied 0 for a different side"),
        Neutral->RelationToSide(Thief->Side) == 1 && Ally->RelationToSide(Thief->Side) == 0 && Ally->Side != Thief->Side)) return false;

    const int32 Failed = GS->TheftsFailed;
    GS->TakeTheft(Thief, Neutral);
    TestEqual(TEXT("the first theft failed (1 against 50)"), GS->TheftsFailed, Failed + 1);
    TestTrue(TEXT("control: a neutral victim's side now hates the thief's"), Hostility->Hates(Neutral, 0));
    GS->TakeTheft(Thief, Ally);
    TestEqual(TEXT("the second theft failed too"), GS->TheftsFailed, Failed + 2);
    TestFalse(TEXT("an allied victim's side is not marked (before: it was)"), Hostility->Hates(Ally, 0));
    return !HasAnyErrors();
}

#endif
