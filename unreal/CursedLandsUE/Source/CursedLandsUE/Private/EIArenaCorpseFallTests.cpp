#if WITH_DEV_AUTOMATION_TESTS
// CL-586: a fallen Horror stayed hovering upright over the Autochess board, playing its airborne death cycle, because
// the port had no ArenaPveMatch._update_corpse_falls. ArenaCorpseFalls (every seat's arena tick) now tips it over about
// its body and drops it to the ground in 0.8 s, then holds the pose; a living Horror and other corpses are untouched.
#include "EIArenaState.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaCorpseFallTest, "CursedLands.Arena.Board.FallenHorrorLandsOnTheGround",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaCorpseFallTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Creature = [&](const TCHAR* Prototype, const FVector& At) -> AEIUnit*
    {
        const FEIUnitStats Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(Prototype);
        if (!Stats.bFound || Stats.Figure.IsEmpty()) return nullptr;
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
        if (!U) return U;
        U->Prototype = Prototype;
        U->ApplyStats(Stats);
        U->HP = Stats.MaxHP;
        FEIUnitSpawn Body;
        Body.Prototype = U->Prototype;
        Body.Template = Stats.Figure;
        Body.Complexion = Stats.Complexion;
        return U->SetupGear(Body) ? U : nullptr;
    };
    // The Horrors family's creature (EIFormats_arena families: ancientcursem25), figure unmocu.
    AEIUnit* Horror = Creature(TEXT("ancientcursem25"), FVector(0, 0, 100));
    AEIUnit* Standing = Creature(TEXT("ancientcursem25"), FVector(600, 0, 100));
    AEIUnit* Hero = Creature(TEXT("Human Hero"), FVector(1200, 0, 100));
    if (!TestTrue(TEXT("two Horrors and a hero"), Horror && Standing && Hero && Horror->Figure && Standing->Figure && Hero->Figure)) return false;
    TestEqual(TEXT("the Horror's figure"), Horror->Figure->Template(), FString(TEXT("unmocu")));
    FEIArenaState Arena;
    auto& Board = Arena.Boards[0];
    Board = std::make_unique<FEIArenaBoard>();
    for (AEIUnit* U : {Horror, Standing, Hero})
    {
        auto Actor = std::make_unique<FEIArenaActor>();
        Actor->Unit = U;
        Board->Actors.push_back(std::move(Actor));
    }
    const auto Lowest = [](const AEIUnit* U)
    {
        float Z = TNumericLimits<float>::Max();
        U->Figure->EachPartVertices([&](const std::vector<ei::Vec3>& Points) { for (const auto& P : Points) Z = FMath::Min(Z, P.z * 100.0f); });
        return Z;
    };
    const FTransform HorrorBase = Horror->Figure->GetRelativeTransform();
    const FTransform StandingBase = Standing->Figure->GetRelativeTransform();
    const FTransform HeroBase = Hero->Figure->GetRelativeTransform();
    Horror->Kill();
    Hero->Kill();
    const float Above = Lowest(Horror) - Horror->FeetLocation().Z;
    AddInfo(FString::Printf(TEXT("the dead Horror's lowest vertex before the fall: %.1f cm above its feet"), Above));
    ArenaCorpseFalls(Arena, 0.4f);
    const float Turned = FMath::RadiansToDegrees(Horror->Figure->GetRelativeRotation().Quaternion().AngularDistance(HorrorBase.GetRotation()));
    TestTrue(FString::Printf(TEXT("half way it is tipping over (%.0f degrees)"), Turned), Turned > 20.0f && Turned < 80.0f);
    for (int32 Step = 0; Step < 10; ++Step) ArenaCorpseFalls(Arena, 0.1f);
    const float Landed = FMath::RadiansToDegrees(Horror->Figure->GetRelativeRotation().Quaternion().AngularDistance(HorrorBase.GetRotation()));
    // Before: the corpse stayed upright with its feet in the air, its death clip cycling.
    TestTrue(FString::Printf(TEXT("the corpse lies on its side (%.0f degrees)"), Landed), FMath::Abs(Landed - 90.0f) < 1.0f);
    const float Gap = Lowest(Horror) - Horror->FeetLocation().Z;
    TestTrue(FString::Printf(TEXT("the corpse lies on the ground (%.1f cm)"), Gap), FMath::Abs(Gap) < 2.0f);
    TestEqual(TEXT("its pose holds"), Horror->Figure->ClipRate(), 0.0f);
    const FTransform Resting = Horror->Figure->GetRelativeTransform();
    ArenaCorpseFalls(Arena, 0.5f);
    TestTrue(TEXT("a landed corpse stays put"), Horror->Figure->GetRelativeTransform().Equals(Resting, 0.01f));
    TestTrue(TEXT("a living Horror is untouched"), Standing->Figure->GetRelativeTransform().Equals(StandingBase, 0.01f));
    TestTrue(TEXT("another creature's corpse is untouched"), Hero->Figure->GetRelativeTransform().Equals(HeroBase, 0.01f));
    TestEqual(TEXT("one fall is kept"), Arena.CorpseFalls.Num(), 1);
    // The board retired (a new round): its falls are dropped.
    Board->Actors.clear();
    ArenaCorpseFalls(Arena, 0.1f);
    TestEqual(TEXT("no fall is kept for a retired board"), Arena.CorpseFalls.Num(), 0);
    return !HasAnyErrors();
}
#endif
