#if WITH_DEV_AUTOMATION_TESTS
// AUD-8de60b6: AttachParticleSource reads its carrier as a number and AttachParticles as an object, and both give the
// unit's id to the same attachment (game.exe 0x4b6760). The port resolved both as objects only and journaled a
// numeric carrier as null, so AttachParticleSource(id, <unit id>) left the source where it was, and so did a load.
// The numeric carrier is now the unit's object id, for the attachment and its journal.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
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
#endif
