#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-327: an online autochess guest rebuilt the host's effects with its own copy of the spawn construction
// (AEIParticles::OnlineReplay): it never knew a spell's effect (GH-268 fog), lost SpawnOnOwn's prewarm and shake
// drop and SpawnFollow's owner fit. Every spawn now fills a recipe and the one SpawnRecipe builds the effect; the host
// sends that recipe, so the guest's SpawnRecipe makes the same effect. Each case spawns on a host particle actor, hands
// its LastRecipe to a guest actor (the same seed, so the same random draws) and compares the two effects.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOneFxRecipeTest, "CursedLands.Coop.Architecture.OneFxRecipe",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIOneFxRecipeTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    auto* Host = World->SpawnActor<AEIParticles>();
    auto* Guest = World->SpawnActor<AEIParticles>();
    if (!TestTrue(TEXT("a fighter and two seats' particles"), Unit && Host && Guest && Unit->Figure)) return false;
    Unit->Prototype = TEXT("Human Hero");Unit->ApplyStats(Stats);
    FEIUnitSpawn Body;Body.Prototype = Unit->Prototype;Body.Template = Stats.Figure;Body.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the fighter's figure"), Unit->SetupGear(Body))) return false;

    // The guest makes the host's last effect from its recipe, on the same body; both effects must be the same.
    const auto Same = [&](const TCHAR* Case, AActor* Carrier, USceneComponent* Follow)
    {
        const int32 Id = Guest->SpawnRecipe(Host->LastRecipe, Carrier, Follow);
        if (!TestTrue(FString::Printf(TEXT("%s: the guest makes it"), Case), Id != 0 && Host->Effects.Num() == Guest->Effects.Num())) return;
        const AEIParticles::FEffect& A = Host->Effects.Last();
        const AEIParticles::FEffect& B = Guest->Effects.Last();
        TestEqual(FString::Printf(TEXT("%s: a spell on both"), Case), B.bSpell, A.bSpell);
        TestEqual(FString::Printf(TEXT("%s: script source on both"), Case), B.bPersistentScript, A.bPersistentScript);
        TestEqual(FString::Printf(TEXT("%s: its stop"), Case), B.StopTick - Guest->Ticks, A.StopTick - Host->Ticks);
        TestEqual(FString::Printf(TEXT("%s: its particles"), Case), int32(B.Emitter.parts.size()), int32(A.Emitter.parts.size()));
        TestEqual(FString::Printf(TEXT("%s: its shakes"), Case), int32(B.Emitter.shakes.size()), int32(A.Emitter.shakes.size()));
        TestEqual(FString::Printf(TEXT("%s: k118"), Case), B.Emitter.k118, A.Emitter.k118);
        TestEqual(FString::Printf(TEXT("%s: k11c"), Case), B.Emitter.k11c, A.Emitter.k11c);
        TestEqual(FString::Printf(TEXT("%s: the body's radius"), Case), B.Emitter.carrierRadius, A.Emitter.carrierRadius);
        TestEqual(FString::Printf(TEXT("%s: the body's height"), Case), B.Emitter.carrierHeight, A.Emitter.carrierHeight);
        TestTrue(FString::Printf(TEXT("%s: its place"), Case), FVector(B.At.x - A.At.x, B.At.y - A.At.y, B.At.z - A.At.z).IsNearlyZero(1e-4));
        TestTrue(FString::Printf(TEXT("%s: its wall"), Case), FVector(B.Emitter.v130.x - A.Emitter.v130.x, B.Emitter.v130.y - A.Emitter.v130.y,
            B.Emitter.v130.z - A.Emitter.v130.z).IsNearlyZero(1e-4));
    };

    if (TestTrue(TEXT("a spell blast"), Host->SpawnSpell(0x2002, {5.0f, 0.0f, 0.0f}, 2.5f, 0.8f, 20)))
    {
        TestTrue(TEXT("the recipe knows a spell"), Host->LastRecipe.bSpell);
        Same(TEXT("spell blast"), nullptr, nullptr);
    }
    if (TestTrue(TEXT("a fire wall"), Host->SpawnWall({6.0f, 1.0f, 0.0f}, 1.5f, 0.7f, {2.0f, 0.5f, 0.0f}, 40)))
        Same(TEXT("fire wall"), nullptr, nullptr);
    if (TestTrue(TEXT("a spell's flight"), Host->SpawnScript(0x2011, {4.0f, 0.0f, 1.0f}, 1.0f, true) != 0))
    {
        TestTrue(TEXT("a flight's recipe knows a spell"), Host->LastRecipe.bSpell && Host->LastRecipe.bPersistent);
        Same(TEXT("spell flight"), nullptr, nullptr);
    }
    const int32 Before = Host->PrewarmUpdates;
    if (TestTrue(TEXT("a prewarmed heal on the fighter"), Host->SpawnOnOwn(0x2006, Unit, 1.0f, 60, 4)))
    {
        TestEqual(TEXT("the recipe carries the prewarm"), Host->LastRecipe.Prewarm, 4);
        TestTrue(TEXT("and the shake drop"), Host->LastRecipe.bClearShakes);
        TestEqual(TEXT("the host prewarmed it"), Host->PrewarmUpdates - Before, 4);
        const int32 GuestBefore = Guest->PrewarmUpdates;
        Same(TEXT("prewarmed heal"), Unit, nullptr);
        TestEqual(TEXT("the guest prewarmed it the same"), Guest->PrewarmUpdates - GuestBefore, 4);
    }
    if (TestTrue(TEXT("a heal fitted to the followed body"), Host->SpawnFollow(0x2006, Unit->GetRootComponent(), 1.0f, 30, true) != 0))
    {
        TestTrue(TEXT("the recipe carries the fit"), Host->LastRecipe.bFitOwner);
        Same(TEXT("fitted follow"), nullptr, Unit->GetRootComponent());
    }
    if (TestTrue(TEXT("a spark on the body's bone"), Host->SpawnOn(0x2043, Unit, 7, {0.0f, 0.0f, 0.0f}, 1.0f, 10.0f, 0.0f, 7)))
        Same(TEXT("bone spark"), Unit, nullptr);
    return !HasAnyErrors();
}
#endif
