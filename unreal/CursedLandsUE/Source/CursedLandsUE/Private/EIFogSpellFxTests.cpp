#if WITH_DEV_AUTOMATION_TESTS
// GH-268: with the unit fog on, spell effects were drawn across the whole map, where the party sees nothing. An effect
// on a fogged unit now goes with that unit, and a spell's free effect (a blast, a wall, a flight) is drawn only within
// some party eye's range; scenery effects are not spells and stay.
#include "EIGameData.h"
#include "EILightning.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EIUnitFog.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogSpellFxTest, "CursedLands.Campaign.Fog.SpellEffects",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFogSpellFxTest::RunTest(const FString& Parameters)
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
    AEIParticles* Fx = World->SpawnActor<AEIParticles>();
    UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
    if (!TestTrue(TEXT("particles and fog"), Fx && Fog)) return false;
    const auto Last = [Fx]() -> const AEIParticles::FEffect& { return Fx->Effects.Last(); };

    // One party eye at the origin with a 20 m range.
    Fog->bFogging = true;
    Fog->SightCircles = {FVector(0.0, 0.0, 2000.0)};
    TestTrue(TEXT("a point in range is seen"), Fog->PointSeen(FVector(1500.0, 0.0, 0.0)));
    TestFalse(TEXT("a point beyond every eye is not"), Fog->PointSeen(FVector(9000.0, 0.0, 0.0)));

    if (!TestTrue(TEXT("a spell blast near the party"), Fx->SpawnSpell(0x2002, {10.0f, 0.0f, 0.0f}, 2.5f, 0.0f, 20))) return false;
    TestFalse(TEXT("a spell's blast where the party sees is drawn"), Fx->FogHides(Last()));
    if (!TestTrue(TEXT("a spell blast across the map"), Fx->SpawnSpell(0x2002, {90.0f, 0.0f, 0.0f}, 2.5f, 0.0f, 20))) return false;
    TestTrue(TEXT("a spell's blast beyond the party's sight is not drawn"), Fx->FogHides(Last()));
    const int32 Flight = Fx->SpawnScript(0x2011, {90.0f, 0.0f, 1.0f}, 1.0f);
    if (!TestTrue(TEXT("a far flight"), Flight != 0)) return false;
    TestFalse(TEXT("a script's effect (scenery) is not fogged"), Fx->FogHides(Last()));
    Fx->MarkSpell(Flight);
    TestTrue(TEXT("a spell's flight beyond the party's sight is not drawn"), Fx->FogHides(Last()));

    // CL-220: a spell's bolt (the Horror's curse_magic) by its midpoint; the weather's bolt always shows.
    if (AEILightning* Bolts = AEILightning::Get(World); TestNotNull(TEXT("bolts"), Bolts))
    {
        const int32 Near = Bolts->Add({0.0f, 0.0f, 1.0f}, {12.0f, 0.0f, 1.0f}, 5.0, 1.0f, true, true);
        TestFalse(TEXT("a spell's bolt where the party sees is drawn"), Bolts->FogHides(Near));
        const int32 Far = Bolts->Add({80.0f, 0.0f, 1.0f}, {95.0f, 0.0f, 1.0f}, 5.0, 1.0f, true, true);
        TestTrue(TEXT("a spell's bolt beyond the party's sight is not drawn"), Bolts->FogHides(Far));
        const int32 Into = Bolts->Add({28.0f, 0.0f, 1.0f}, {8.0f, 0.0f, 1.0f}, 5.0, 1.0f, true, true);
        TestFalse(TEXT("a bolt from the fog onto the party shows by its midpoint"), Bolts->FogHides(Into));
        const int32 Weather = Bolts->Add({90.0f, 0.0f, 31.0f}, {90.0f, 0.0f, 1.0f}, -7.0, 1.0f);
        TestFalse(TEXT("the weather's bolt is not fogged"), Bolts->FogHides(Weather));
        Fog->bFogging = false;
        TestFalse(TEXT("with no fog every spell bolt shows"), Bolts->FogHides(Far));
        Fog->bFogging = true;
    }

    // An effect carried by a unit goes with that unit's fog.
    const FTransform At(FRotator::ZeroRotator, FVector(500.0, 0.0, 100.0));
    AEIUnit* Carrier = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestNotNull(TEXT("carrier unit"), Carrier)) return false;
    Carrier->AutoPossessAI = EAutoPossessAI::Disabled;
    Carrier->FinishSpawning(At);
    Carrier->HP = 100;
    if (!TestTrue(TEXT("an aura on the unit"), Fx->SpawnOnOwn(0x2000, Carrier, 0.45f, 30))) return false;
    TestFalse(TEXT("a seen unit's effect is drawn"), Fx->FogHides(Last()));
    // AUD-dcf2a6d: a carrier hidden otherwise (a script's HideObject) takes its sprites too, as its lights; shown
    // again, the same effect draws on (not restarted).
    const int32 Aura = Last().Id;
    Carrier->SetActorHiddenInGame(true);
    TestTrue(TEXT("a hidden carrier's sprites are not drawn (before: they followed the unseen unit)"), Fx->FogHides(Last()));
    Carrier->SetActorHiddenInGame(false);
    TestTrue(TEXT("shown again, the same effect draws on"), Fx->HasEffect(Aura) && !Fx->FogHides(Last()));
    Carrier->SetFogged(true);
    Carrier->SnapFogFade();
    TestTrue(TEXT("a fogged unit's effect is not drawn, even inside the party's range"), Fx->FogHides(Last()));

    // Fog off (or a village, a conversation): everything shows.
    Fog->bFogging = false;
    TestTrue(TEXT("nothing fogged sees every point"), Fog->PointSeen(FVector(9000.0, 0.0, 0.0)));
    return !HasAnyErrors();
}
#endif
