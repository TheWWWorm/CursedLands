#if WITH_DEV_AUTOMATION_TESTS
// AUD-b1f63f4: a scenery change cleared the camera's see-through fades and marked their boxes for a zone-wide rebuild
// before it dropped unchanged targets or built the replacement meshes. A script setting an object where it already
// stands, or a change whose mesh failed to build, made a faded tree pop back. The fades now start over only when an
// object really moves and its meshes are built. Stock zone1 tree 851 on a flat fixture terrain.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISceneryFadeKeptTest, "CursedLands.Campaign.Scenery.NoOpMoveKeepsFades",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISceneryFadeKeptTest::RunTest(const FString& Parameters)
{
    FString Root;
    ei::MobObject Tree;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
            {
                Root = Data->CampaignRoot();
                const auto Stock = ei::Mob::load(Data->Game().readFile("maps/zone1.mob"));
                for (const auto& Object : Stock.objects)
                    if (Object.nid == 851 && Object.templ == "nafltr56")
                    {
                        Tree = Object;
                        break;
                    }
                break;
            }
    if (!TestTrue(TEXT("stock zone1 tree 851"), !Root.IsEmpty() && Tree.nid == 851)) return false;
    Tree.rotation = {};
    Tree.position = {28, 28, 0};
    ei::Mob Fixture;
    Fixture.objects.push_back(Tree);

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
    Map->bCollision = true;
    Map->bWind = false;
    Map->SceneryFactory = [Fixture] { return Fixture; };
    Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
    {
        auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
        if (Terrain)
        {
            Terrain->texturesCount = 0;
            Terrain->textureSize = Terrain->tileSize = 1;
            std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
            std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), uint16(0));
        }
        return Terrain;
    };
    FString Failure;
    if (!Map->LoadMap(Root, TEXT("zone1"), TEXT("zone1"), false, false, Failure))
    {
        AddError(Failure);
        return false;
    }
    ei::Vec3 Here;
    if (!TestTrue(TEXT("the tree is scenery"), Map->SceneryPositionForTest(851, Here))) return false;

    // The camera has the tree half faded and its boxes built.
    auto Fade = [&]
    {
        Map->SeeThroughCurrent.Add(851, 0.5f);
        Map->SeeThroughWant.Add(851, 0.5f);
        Map->bSeeThroughBuilt = true;
    };
    auto Kept = [&] { return Map->SeeThroughCurrent.Contains(851) && Map->bSeeThroughBuilt; };
    Fade();
    ei::navheight::ObjectChange Same;
    Same.nid = 851;
    Same.position = Here;
    TestTrue(TEXT("setting the tree where it stands succeeds"), Map->ApplySceneryChanges({Same}));
    TestTrue(TEXT("and keeps its fade and the built boxes (before: cleared, a zone-wide rebuild next pass)"), Kept());

    ei::navheight::ObjectChange Move;
    Move.nid = 851;
    Move.position = ei::Vec3{Here.x + 4.0f, Here.y, Here.z};
    Map->RejectSceneryBuildCountdownForTest = 1;
    TestFalse(TEXT("a move whose mesh fails to build is refused"), Map->ApplySceneryChanges({Move}));
    Map->RejectSceneryBuildCountdownForTest = 0;
    TestTrue(TEXT("and keeps the fades too"), Kept());
    ei::Vec3 After;
    TestTrue(TEXT("the refused move left the tree in place"), Map->SceneryPositionForTest(851, After) && After.x == Here.x);

    TestTrue(TEXT("a real move succeeds"), Map->ApplySceneryChanges({Move}));
    TestFalse(TEXT("and starts the fades over"), Map->SeeThroughCurrent.Contains(851));
    TestFalse(TEXT("with the boxes to rebuild"), Map->bSeeThroughBuilt);
    return !HasAnyErrors();
}
#endif
