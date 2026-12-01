#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Dom/JsonObject.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopMotionReceiveTest, "CursedLands.Coop.Replica.FullAndTailReceive",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopMotionReceiveTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("actual original data"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated actual world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto PC = World->SpawnActor<AEICoopPlayerController>();
    if (!TestNotNull(TEXT("actual receiver controller"), PC)) return false;
    auto& S = *PC->CoopClient;
    S.Probe = S.Baseline = S.ManifestReady = true;
    S.InitPhase = EEICoopClientPhase::BaselineReady;
    S.Epoch = 1;
    S.Owned = 49;
    S.Host = 48;
    for (int64 Entity : {int64(48), int64(49)})
    {
        auto Replica = World->SpawnActor<AEICoopReplica>();
        if (!TestNotNull(TEXT("actual plain actor"), Replica)) return false;
        FEICoopSpawn Spawn;
        Spawn.Motion.Entity = Entity;
        Spawn.Motion.MetadataVersion = 1;
        Spawn.Motion.Feet = FVector(100, 200, 300);
        Spawn.Motion.HP = 30;
        Spawn.Motion.Mana = 12;
        Spawn.Template = Stats.Figure;
        Spawn.Prototype = TEXT("Human Hero");
        Spawn.Complexion = Stats.Complexion;
        Spawn.Armors = Stats.Wears;
        if (!Stats.Weapon.IsEmpty()) Spawn.Weapons.Add(Stats.Weapon);
        Spawn.View.Entity = Entity;
        Spawn.View.Version = 1;
        Spawn.View.Owner = Entity == 49 ? 1 : 0;
        Spawn.View.Party = true;
        Spawn.View.MaxHealth = 30;
        Spawn.View.MaxStamina = 12;
        Spawn.View.Look.Prototype = Spawn.Prototype;
        Spawn.View.Look.Template = Spawn.Template;
        Spawn.View.Look.Complexion = Spawn.Complexion;
        Spawn.View.Look.OwnArmors = Spawn.View.Look.OwnWeapons = true;
        Spawn.View.Look.Armors = Spawn.Armors;
        Spawn.View.Look.Weapons = Spawn.Weapons;
        if (!TestTrue(TEXT("actual original model initialization"), Replica->Initialize(Spawn))) return false;
        TestTrue(TEXT("current protocol supplies an actual read model"), Replica->ReadView() != nullptr);
        PC->Replicas.Add(Entity, Replica);
        S.Fences[Entity].prepare(1);
        S.Fences[Entity].baseline(1, 1);
    }
    S.Start = S.BaselineOwnedWireFeet = PC->Replicas.FindRef(49)->GetActorLocation();
    TArray<FEICoopMotion> Full;
    for (int64 Entity = 41; Entity <= 48; ++Entity)
    {
        FEICoopMotion Motion;
        Motion.Entity = Entity;
        Motion.MetadataVersion = 1;
        Motion.Feet = FVector(400, 500, 300);
        Motion.HP = 20;
        Full.Add(Motion);
    }
    // Exercise the actual receiver implementation and real actors directly;
    // this is a component regression, never a fake socket/transport proof.
    PC->ClientMotion_Implementation(1, 2, Full);
    TArray<FEICoopMotion> Tail;
    auto Last = Full.Last();
    Last.Entity = 49;
    Last.Mana = 4;
    Tail.Add(Last);
    PC->ClientMotion_Implementation(1, 3, Tail);
    TestEqual(TEXT("full batch received once"), S.SnapshotSizes.FindRef(8), 1);
    TestEqual(TEXT("one-row tail received once"), S.SnapshotSizes.FindRef(1), 1);
    TestEqual(TEXT("host updates from full batch"), PC->Replicas.FindRef(48)->HP, 20.f);
    const auto Guest=PC->Replicas.FindRef(49);
    const auto& Feet=Guest->ReadView()->feet;
    TestEqual(TEXT("tail moves the accepted read view immediately"), FVector(Feet[0],Feet[1],Feet[2]), Last.Feet);
    if (Guest->IsActorTickEnabled()) Guest->Tick(.4f);
    TestEqual(TEXT("guest presentation converges to tail"), Guest->GetActorLocation(), Last.Feet);
    TestEqual(TEXT("guest stamina updates from tail"), PC->Replicas.FindRef(49)->Mana, 4.f);
    TestEqual(TEXT("one accepted owned frame"), S.OwnedMotionFrames, 1);
    TestEqual(TEXT("unknown entities are counted and ignored"), S.UnknownMotionRows, 7);
    TestTrue(TEXT("wire displacement sees tail movement"), S.OwnedWireMove > 180);
    PC->ClientMotion_Implementation(1, 3, Tail);
    PC->ClientMotion_Implementation(0, 99999, Tail);
    TestEqual(TEXT("duplicates and old world are not applied"), S.OwnedMotionFrames, 1);
    TestEqual(TEXT("raw reception still records refused rows"), S.OwnedWireRowsSeen, 3);
    TestEqual(TEXT("owned refused rows counted"), S.OwnedRefusedMotionRows, 2);
    TestEqual(TEXT("stale high serial does not poison current fence"), S.Fences[49].serial(), uint64_t(3));
    auto Report = MakeShared<FJsonObject>();
    PC->AppendClientLiveDiagnostics(Report);
    TestEqual(TEXT("live report retains full-size count"), Report->GetObjectField(TEXT("snapshot_batch_sizes"))->GetNumberField(TEXT("8")), 1.0);
    TestEqual(TEXT("live report retains actual raw owned count"), Report->GetObjectField(TEXT("received_entity_rows"))->GetNumberField(TEXT("49")), 3.0);
    TestEqual(TEXT("live report cannot mark lifecycle finished"), S.InitPhase, EEICoopClientPhase::BaselineReady);
    TestFalse(TEXT("live diagnostic never finishes client"), S.Finished);
    return true;
}
#endif
