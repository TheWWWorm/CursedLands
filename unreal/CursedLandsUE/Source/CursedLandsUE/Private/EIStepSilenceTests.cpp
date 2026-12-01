#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIFormats_audio.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// AUD-a9542e1: a unit under Silence makes no footsteps (game.exe 0x534b60 checks the effect before it picks the
// step sample; unit_sounds.gd _frame skips it). Both seats read it through one presentation adapter: the host from
// the unit's effects, a guest from the host's effect ledger on the replica, and both ask the same step rule.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStepSilenceTest, "CursedLands.Coop.Architecture.StepSilence",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIStepSilenceTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const auto& C : GEngine->GetWorldContexts())
            if (auto* W = C.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("native instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original game data"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto* Host = World->SpawnActor<AEIUnit>();
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("real actors"), Host && Replica)) return false;
    Host->Stats = Data->UnitStats(TEXT("Human Hero"));
    Host->HP = Host->Stats.MaxHP;
    Host->Prototype = TEXT("Human Hero");
    FEICoopSpawn Spawn;
    Spawn.View = EICoopViewWire::Capture(*Host, 77, 1);
    Spawn.View.Look.Template = Host->Stats.Figure;
    Spawn.Motion = EICoopViewWire::CaptureMotion(*Host, 77, 1);
    if (!TestTrue(TEXT("replica of the host's unit"), Replica->Initialize(Spawn))) return false;

    // Walk steps on frames 4 and 12; the clip crosses frame 4.
    const std::array<int32_t, 4> Steps{5, 13, 1, 0};
    const auto Heard = [&](AActor* Actor)
    {
        EIUnitView::Presentation View;
        return EIUnitView::ReadPresentation(Actor, View) && ei::unitsound::stepHeard(Steps, 3.5f, 4.0f, View.Silenced);
    };
    TestTrue(TEXT("host: a step is heard without Silence"), Heard(Host));
    TestTrue(TEXT("guest: a step is heard without Silence"), Heard(Replica));

    // The host casts Silence: its buff, and the ledger row the host sends for it (EICoopSessionGameplay EffectRows).
    std::string Name;
    ei::spells::Buff Silence;
    if (!TestTrue(TEXT("silence buff"), ei::spells::buffOf("silence", 20.0f, 40, false, Name, Silence))) return false;
    ei::spells::addBuff(Host->Buffs, Name, Silence);
    TArray<AEICoopReplica::FEffect> Ledger;
    for (const auto& [Key, Buff] : Host->Buffs) Ledger.Add({UTF8_TO_TCHAR(Key.c_str()), FString(), Buff.ticks, 0.f, false});
    Replica->ApplyEffects(Ledger);
    TestFalse(TEXT("host: no step under Silence"), Heard(Host));
    TestFalse(TEXT("guest: no step under Silence"), Heard(Replica));

    // Another detection effect does not silence the steps.
    Host->Buffs.clear();
    ei::spells::Buff Stench;
    ei::spells::buffOf("stench", 5.0f, 40, false, Name, Stench);
    ei::spells::addBuff(Host->Buffs, Name, Stench);
    Replica->ApplyEffects({{TEXT("stench"), FString(), 40}});
    TestTrue(TEXT("host: steps return when Silence ends"), Heard(Host));
    TestTrue(TEXT("guest: steps return when Silence ends"), Heard(Replica));
    return true;
}
#endif
