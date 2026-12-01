#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-5a4765f: a restored tornado kept its age, place and life but its particle funnel started anew, so a
// reload near the emission cut-off showed almost no funnel. particle_system.gd spawns it with its age: min(age, 30) - 1
// updates at once (the original's 67ded0).
#include "EIGameData.h"
#include "EIParticles.h"
#include "EITornadoes.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITornadoFunnelAgeTest, "CursedLands.Campaign.Weather.TornadoFunnelAge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITornadoFunnelAgeTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    AEIParticles* Fx = World->SpawnActor<AEIParticles>();
    AEITornadoes* Tornadoes = World->SpawnActor<AEITornadoes>();
    if (!TestTrue(TEXT("particles and tornadoes"), Fx && Tornadoes)) return false;
    // Restore's record: x, y, vx, vy, life, age.
    const auto Prewarmed = [&](float Age)
    {
        const int32 Before = Fx->PrewarmUpdates;
        Tornadoes->Restore({100.0f, 100.0f, 0.01f, 0.0f, 200.0f, Age});
        return Fx->PrewarmUpdates - Before;
    };
    TestEqual(TEXT("a new tornado's funnel starts fresh"), Prewarmed(0.0f), 0);
    TestEqual(TEXT("one 20 ticks old comes back 19 updates on (before: 0)"), Prewarmed(20.0f), 19);
    TestEqual(TEXT("a mature one at most 29"), Prewarmed(400.0f), 29);
    return !HasAnyErrors();
}
#endif
