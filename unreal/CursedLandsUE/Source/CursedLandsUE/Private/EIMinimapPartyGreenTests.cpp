#if WITH_DEV_AUTOMATION_TESTS
// PAR-9cdabe9: the minimap drew only the selected units green; an unselected companion turned yellow, the neutral
// colour (Godot's `u in selected`). game.exe 643d80 colours every unit of the seat's party list green.
#include "EIHUD.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMinimapPartyGreenTest, "CursedLands.Campaign.Hud.MinimapPartyIsGreen",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMinimapPartyGreenTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 0), FRotator::ZeroRotator, Spawn);
    AEIUnit* Companion = World->SpawnActor<AEIUnit>(FVector(1000, 0, 0), FRotator::ZeroRotator, Spawn);
    AEIUnit* Neutral = World->SpawnActor<AEIUnit>(FVector(2000, 0, 0), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("units"), Hero && Companion && Neutral)) return false;
    Hero->bPlayerUnit = true;
    Companion->bPlayerUnit = true;
    // Only the hero is selected (the seat's selection played no part in the original's colour).
    const auto Selected = [&](const AActor& A) { return &A == Hero; };

    std::vector<ei::hud::MapUnit> Units;
    std::vector<ei::Vec2> Quest, Bodies;
    AEIHUD::MinimapFeed(*World, FVector::ZeroVector, false, [](const AActor&) { return false; },
        [](const AActor& A) { return AEIHUD::MinimapPartyMember(Cast<AEIUnit>(&A), 0); },
        [](const AActor&) { return false; }, 0, Units, Quest, Bodies);
    const auto ColourAt = [&](float X) { for (const auto& U : Units) if (FMath::Abs(U.pos.x - X) < 0.01f) return U.color; return -1; };
    TestEqual(TEXT("three darts"), int32(Units.size()), 3);
    TestTrue(TEXT("the fixture selects only the hero"), Selected(*Hero) && !Selected(*Companion));
    TestEqual(TEXT("the selected hero is green"), ColourAt(0.0f), 0);
    TestEqual(TEXT("an unselected companion is green too (before: yellow)"), ColourAt(10.0f), 0);
    TestEqual(TEXT("a neutral unit is yellow"), ColourAt(20.0f), 1);
    TestFalse(TEXT("a unit the seat does not command is no party member"), AEIHUD::MinimapPartyMember(Neutral, 0));
    TestFalse(TEXT("another seat's party is not this seat's"), AEIHUD::MinimapPartyMember(Companion, 7));
    return !HasAnyErrors();
}
#endif
