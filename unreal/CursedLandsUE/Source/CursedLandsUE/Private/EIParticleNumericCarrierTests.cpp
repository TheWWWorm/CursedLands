#if WITH_DEV_AUTOMATION_TESTS
// AUD-8de60b6: AttachParticleSource reads its carrier as a number and AttachParticles as an object, and both give the
// unit's id to the same attachment (game.exe 0x4b6760). The port resolved both as objects only and journaled a
// numeric carrier as null, so AttachParticleSource(id, <unit id>) left the source where it was, and so did a load.
// The numeric carrier is now the unit's object id, for the attachment and its journal.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIParticles.h"
#include "EIParticleUpload.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "InstancedStaticMeshDelegates.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIParticleNumericCarrierTest, "CursedLands.Campaign.Fx.NumericCarrier",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIParticleNumericCarrierTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIParticles* Fx = AEIParticles::Find(World);
    if (!Fx) Fx = World->SpawnActor<AEIParticles>();
    UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(1000.0, -1000.0, 100.0), FRotator::ZeroRotator);
    if (!TestTrue(TEXT("particles, the script and a unit"), Fx && Script && Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("its figure"), Unit->SetupGear(Look) && Unit->Figure)) return false;
    Unit->ScriptId = 77;
    Script->ById.Add(77, Unit);
    Script->EnsureReplicaHost();

    using ei::script::Value;
    const auto Run = [&](const char* Name, std::vector<Value> Args)
    {
        ei::scriptworldfx::Command C;
        C.name = Name;
        C.id = int32(Args[0].num);
        C.args = std::move(Args);
        Script->ReplayWorldFxCommand(C);  // the builtin as the script calls it (journaled: no replay guard)
    };
    const auto Carried = [&](int32 Source)
    {
        const int32* Id = Script->ParticleSources.Find(Source);
        ei::Vec3 At;
        int32 Left = 0;
        return Id && Fx->HasEffect(*Id) && !Fx->EffectMotion(*Id, At, Left);
    };
    Run("CreateParticleSource", {Value::number(5), Value::number(10), Value::number(-10), Value::number(1), Value::number(1), Value::string("fireball")});
    Run("CreateParticleSource", {Value::number(6), Value::number(10), Value::number(-10), Value::number(1), Value::number(1), Value::string("fireball")});
    if (!TestTrue(TEXT("two sources at a point"), !Carried(5) && !Carried(6))) return false;

    // AttachParticleSource with the unit's id as a number (before: refused, the source stayed at its point).
    const int32 Attaches = Script->ParticleAttaches;
    Run("AttachParticleSource", {Value::number(5), Value::number(77)});
    TestEqual(TEXT("the numeric carrier attaches"), Script->ParticleAttaches, Attaches + 1);
    TestTrue(TEXT("the source rides the unit"), Carried(5));
    // Control: AttachParticles with the unit as an object.
    Run("AttachParticles", {Value::number(6), Value::object(77)});
    TestTrue(TEXT("the object carrier attaches"), Carried(6));

    // The journal keeps the carrier (before: null), so a load attaches it again.
    bool bJournaled = false;
    for (const auto& Command : Script->WorldFx.commands())
        bJournaled |= Command.name == "AttachParticleSource" && Command.args.size() > 1 && Command.args[1].kind == Value::Obj && Command.args[1].obj == 77;
    TestTrue(TEXT("the journal keeps the numeric carrier"), bJournaled);
    UEISaveGame* Save = NewObject<UEISaveGame>();
    Script->SaveThreads(*Save);
    if (!TestTrue(TEXT("the restore"), Script->RestoreWorldFx(*Save))) return false;
    TestTrue(TEXT("after a load it rides the unit again"), Carried(5) && Carried(6));
    return !HasAnyErrors();
}
// AUD-2f1aff3: every rendered frame Draw cleared every particle group's instance mesh, and ClearInstances marks the
// render state dirty even on an empty mesh, so each empty group's scene proxy was rebuilt each frame. Quads of
// emitters behind the camera were built and uploaded too (Godot tests the frustum). An empty group that stays empty
// is now left alone, and a quad wholly behind the eye is not drawn.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIParticleUploadTest, "CursedLands.Campaign.Fx.EmptyGroupsStayClean",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIParticleUploadTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AActor* Owner = World->SpawnActor<AActor>();
    if (!TestNotNull(TEXT("an owner"), Owner)) return false;
    UInstancedStaticMeshComponent* Mesh = NewObject<UInstancedStaticMeshComponent>(Owner);
    Owner->SetRootComponent(Mesh);
    Mesh->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Plane.Plane")));
    Mesh->NumCustomDataFloats = 9;
    Mesh->RegisterComponent();
    // ClearInstances drops the mesh's instance data (and with a renderer marks its render state dirty); it reports
    // each clear through the engine's instance index delegate, which needs no renderer to watch.
    int32 Clears = 0;
    const FDelegateHandle Watch = FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.AddLambda(
        [&](UInstancedStaticMeshComponent* Of, TArrayView<const FInstancedStaticMeshDelegates::FInstanceIndexUpdateData> Updates) {
            for (const auto& U : Updates)
                if (Of == Mesh && U.Type == FInstancedStaticMeshDelegates::EInstanceIndexUpdateType::Cleared) ++Clears;
        });
    ON_SCOPE_EXIT { FInstancedStaticMeshDelegates::OnInstanceIndexUpdated.Remove(Watch); };
    const bool bRendered = Mesh->IsRenderStateCreated();
    World->SendAllEndOfFrameUpdates();

    int32 Written = 0;
    const auto Data = [&](int32 I) { const float D[9] = {}; Mesh->SetCustomData(I, TArrayView<const float>(D, 9), false); ++Written; };
    for (int32 Frame = 0; Frame < 3; ++Frame) EIParticleUpload::Write(*Mesh, {}, Data);
    TestEqual(TEXT("an empty group that stays empty is not cleared and rebuilt (before: once a frame)"), Clears, 0);
    if (bRendered) TestFalse(TEXT("nor its render state dirtied"), Mesh->IsRenderStateDirty());
    const TArray<FTransform> Two = {FTransform(FVector(0, 0, 100)), FTransform(FVector(0, 50, 100))};
    EIParticleUpload::Write(*Mesh, Two, Data);
    TestEqual(TEXT("its quads are drawn"), Mesh->GetInstanceCount(), 2);
    TestEqual(TEXT("each with its data"), Written, 2);
    if (bRendered) TestTrue(TEXT("and sent to the renderer"), Mesh->IsRenderStateDirty());
    World->SendAllEndOfFrameUpdates();
    EIParticleUpload::Write(*Mesh, Two, Data);
    TestEqual(TEXT("the next frame's quads replace them"), Mesh->GetInstanceCount(), 2);
    EIParticleUpload::Write(*Mesh, {}, Data);
    TestEqual(TEXT("a group whose quads ended is cleared"), Mesh->GetInstanceCount(), 0);
    TestEqual(TEXT("a clear only where the last frame left quads"), Clears, 2);

    // A 2 m quad (scale 2): its corners reach 141 cm from its centre.
    const FVector Quad(2.0, 2.0, 1.0);
    TestFalse(TEXT("in front of the eye it is drawn"), EIParticleUpload::BehindEye(500.0f, Quad));
    TestFalse(TEXT("its centre just behind the eye, a corner still in view"), EIParticleUpload::BehindEye(-140.0f, Quad));
    TestTrue(TEXT("wholly behind the eye it is not"), EIParticleUpload::BehindEye(-142.0f, Quad));
    TestFalse(TEXT("a tall deploy guide reaches by its longest side"), EIParticleUpload::BehindEye(-300.0f, FVector(1.0, 5.0, 1.0)));
    return !HasAnyErrors();
}
// AUD-957596d: particle_system.gd removes only a deleted effect whose update is done. A script's poison fog (type 0x2007,
// 50 % to emit per update) that was never deleted stays, whether or not its first roll emitted.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPoisonFogStaysTest, "CursedLands.Campaign.Fx.ScriptedPoisonFogStays",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPoisonFogStaysTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIParticles* Fx = AEIParticles::Find(World);
    if (!Fx) Fx = World->SpawnActor<AEIParticles>();
    UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("particles and the script"), Fx && Script)) return false;
    Script->EnsureReplicaHost();
    using ei::script::Value;
    constexpr int32 Count = 24;  // each source rolls its own first update: about half would have been dropped
    for (int32 I = 0; I < Count; ++I)
    {
        ei::scriptworldfx::Command C;
        C.name = "CreateParticleSource";
        C.id = 100 + I;
        C.args = {Value::number(100 + I), Value::number(10 + 3 * I), Value::number(-10), Value::number(1), Value::number(1), Value::string("poisonfog")};
        Script->ReplayWorldFxCommand(C);
    }
    TArray<int32> Ids;
    for (int32 I = 0; I < Count; ++I)
    {
        const int32* Id = Script->ParticleSources.Find(100 + I);
        if (!TestNotNull(*FString::Printf(TEXT("source %d was made"), I), Id)) return false;
        Ids.Add(*Id);
    }
    const int32 TicksBefore = Fx->Ticks;
    for (int32 T = 0; T < 8; ++T) Fx->Tick(0.06f);
    if (!TestTrue(TEXT("the particles ran their updates"), Fx->Ticks >= TicksBefore + 4)) return false;
    int32 Gone = 0;
    for (const int32 Id : Ids) Gone += Fx->HasEffect(Id) ? 0 : 1;
    TestEqual(TEXT("no never-deleted poison fog is gone (before: about half)"), Gone, 0);
    return !HasAnyErrors();
}

#endif
