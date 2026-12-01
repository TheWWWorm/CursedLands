#if WITH_DEV_AUTOMATION_TESTS
// AUD-17b5828: a severed limb's sink moved a full frame's step each tick, the first on the tick the sink began (its
// clock at zero) and the last past its end: from 32.9 s, a 300 ms step and eight of 250 ms sank it 40.25 cm, not the
// configured 35. The depth now follows the sink's clamped progress.
#include "EIFormats.h"
#include "EISeveredLimb.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISeveredLimbSinkTest, "CursedLands.Campaign.Combat.SeveredLimbSinkDepth",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISeveredLimbSinkTest::RunTest(const FString& Parameters)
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
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEISeveredLimb* Limb = World->SpawnActor<AEISeveredLimb>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("a severed limb"), Limb)) return false;

    Limb->Tick(32.9f);  // resting
    const double Rest = Limb->GetActorLocation().Z;
    Limb->Tick(0.3f);   // the sink begins on this tick
    TestEqual(TEXT("nothing sinks on the tick the sink begins (before: 5.25 cm)"), Limb->GetActorLocation().Z, Rest, 0.01);
    double Last = Rest;
    int32 Steps = 0;
    while (IsValid(Limb) && !Limb->IsActorBeingDestroyed() && Steps < 20)
    {
        Last = Limb->GetActorLocation().Z;
        Limb->Tick(0.25f);
        ++Steps;
        if (!Limb->IsActorBeingDestroyed()) Last = Limb->GetActorLocation().Z;
        else Last = Limb->GetActorLocation().Z;
    }
    TestTrue(TEXT("it is removed at the sink's end"), Limb->IsActorBeingDestroyed());
    TestEqual(TEXT("after the configured 2 s (8 steps of 250 ms)"), Steps, 8);
    TestEqual(TEXT("exactly the configured depth (before: 40.25 cm)"), Rest - Last, double(ei::play::LimbSinkDepth * 100.0f), 0.01);
    return !HasAnyErrors();
}
#endif
