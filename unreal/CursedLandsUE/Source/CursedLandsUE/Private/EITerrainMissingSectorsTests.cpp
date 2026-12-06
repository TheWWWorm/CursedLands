#if WITH_DEV_AUTOMATION_TESTS
// AUD-87ffd75: a play map whose terrain lost sectors loaded silently. Godot (terrain.gd) warns for each missing or
// short sector and keeps loading; the port now loads the map the same way, reports the count and logs a warning.
// Stock zone1 terrain with two sectors marked missing, no scenery.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITerrainMissingSectorsTest, "CursedLands.Campaign.Terrain.MissingSectorsWarn",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITerrainMissingSectorsTest::RunTest(const FString& Parameters)
{
    FString Root;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
            {
                Root = Data->CampaignRoot();
                break;
            }
    if (!TestFalse(TEXT("the base game is open"), Root.IsEmpty())) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("map actor"), Map)) return false;
    Map->bWind = false;
    Map->SceneryFactory = [] { return ei::Mob{}; };
    Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
    {
        auto Terrain = ei::Terrain::load(Archive, Name);
        if (Terrain) Terrain->missingSectors = 2;
        return Terrain;
    };
    AddExpectedMessage(TEXT(": 2 of "), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 1);
    FString Failure;
    if (!Map->LoadMap(Root, TEXT("zone1"), TEXT("zone1"), false, false, Failure))
    {
        AddError(Failure);
        return false;
    }
    TestEqual(TEXT("the map loads and reports its missing sectors"), Map->Stats.FindRef(TEXT("terrain_missing_sectors")), 2.0);
    return !HasAnyErrors();
}
#endif
