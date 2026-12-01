#if WITH_DEV_AUTOMATION_TESTS
// GitHub #288: Clairvoyance cast on a distant area showed nothing with the unit fog on. Its units stayed fogged (the
// spell's group reached only the scripts' PlayerSee) and its ring and light were not drawn there (GH-268 draws a
// spell's free effects only on seen ground). The fog pass now shows the units within the party's running
// Clairvoyance and counts its circle as seen ground; a stranger's Clairvoyance does neither.
#include "EIGameData.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogClairvoyanceTest, "CursedLands.Campaign.Fog.ClairvoyanceShows",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFogClairvoyanceTest::RunTest(const FString& Parameters)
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
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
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
    UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("fog and spells"), Fog && Spells)) return false;
    if (!TestTrue(TEXT("the unit fog is on"), Fog->IsActive())) return false;
    auto Spawn = [World](const FVector& At, bool bParty)
    {
        const FTransform T(FRotator::ZeroRotator, At);
        AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!U) return U;
        U->AutoPossessAI = EAutoPossessAI::Disabled;
        U->bPlayerUnit = bParty;
        U->FinishSpawning(T);
        U->HP = 100;
        return U;
    };
    // The hero at the origin; a creature 150 m away, far beyond any eye's range; a stranger to cast the other one.
    AEIUnit* Hero = Spawn(FVector(0.0, 0.0, 100.0), true);
    AEIUnit* Far = Spawn(FVector(15000.0, 0.0, 100.0), false);
    AEIUnit* Stranger = Spawn(FVector(-15000.0, 0.0, 100.0), false);
    if (!TestTrue(TEXT("units"), Hero && Far && Stranger)) return false;
    const FVector Point(15200.0, 0.0, 0.0);
    auto Pass = [Fog, World]()
    {
        Fog->Countdown = 0.0f;
        Fog->TickAuthority(0.1f);
    };

    Pass();
    TestTrue(TEXT("the far creature is fogged without the spell"), Far->bFogged);
    TestFalse(TEXT("the spell's point is not seen ground"), Fog->PointSeen(Point));

    // A stranger's Clairvoyance there shows the party nothing.
    UEISpellSubsystem::FTimedSpell Theirs;
    Theirs.Code = TEXT("clairvoyence");
    Theirs.Caster = Stranger;
    Theirs.At = Point;
    Theirs.Radius = 6.0f;
    Theirs.Counter = Theirs.Duration = 100;
    Spells->Timed.Add(Theirs);
    Pass();
    TestTrue(TEXT("a stranger's Clairvoyance leaves the creature fogged"), Far->bFogged);
    TestFalse(TEXT("nor is its point seen ground"), Fog->PointSeen(Point));

    // The hero's: the creature 2 m from its point shows, and the circle is seen ground for the ring and the light.
    UEISpellSubsystem::FTimedSpell Ours = Theirs;
    Ours.Caster = Hero;
    Spells->Timed.Add(Ours);
    Pass();
    TestFalse(TEXT("the party's Clairvoyance shows the creature within its radius"), Far->bFogged);
    TestEqual(TEXT("shown by the spell"), Fog->ByClairvoyance, 1);
    TestEqual(TEXT("one area of the party's"), Fog->ClairvoyanceAreas, 1);
    TestTrue(TEXT("its point is seen ground"), Fog->PointSeen(Point));
    TestTrue(TEXT("and the circle's edge"), Fog->PointSeen(Point + FVector(550.0, 0.0, 0.0)));
    TestFalse(TEXT("beyond its radius is not"), Fog->PointSeen(Point + FVector(700.0, 0.0, 0.0)));

    // A creature outside the radius stays fogged; the spell's end hides the one inside again.
    Far->SetActorLocation(FVector(16000.0, 0.0, 100.0));
    Pass();
    TestTrue(TEXT("a creature 8 m from the point stays fogged"), Far->bFogged);
    Far->SetActorLocation(FVector(15000.0, 0.0, 100.0));
    Spells->Timed.Last().Counter = -1;
    Pass();
    TestTrue(TEXT("once the spell ends the creature is fogged again"), Far->bFogged);
    TestFalse(TEXT("and its point is not seen ground"), Fog->PointSeen(Point));
    return !HasAnyErrors();
}
#endif
