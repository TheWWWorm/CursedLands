#if WITH_DEV_AUTOMATION_TESTS
// GitHub #287: Celestial lightning sometimes showed its blast with no bolt. Its two strikes are bolts for one tick,
// and the bolt actor ticks (removing what expired) before it draws: a bolt made in a frame whose time crossed a tick
// was removed before any frame drew it. A bolt now leaves only once drawn (ei::lightning::removable).
#include "EIGameData.h"
#include "EILightning.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILightningOneTickTest, "CursedLands.Campaign.Spells.OneTickBoltDrawn",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILightningOneTickTest::RunTest(const FString& Parameters)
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
    AEILightning* Bolts = AEILightning::Get(World);
    if (!TestNotNull(TEXT("bolts"), Bolts)) return false;
    const float Tick = AEILightning::TickSeconds;

    // EISpellFx inv_lit: a bolt from 30 m up for one tick, then the frame's time crosses a tick before it draws.
    const int32 Strike = Bolts->Add({10.0f, 10.0f, 31.0f}, {10.0f, 10.0f, 1.0f}, -7.0, Tick, false, true);
    if (!TestTrue(TEXT("a strike"), Strike != 0)) return false;
    Bolts->Tick(Tick * 1.1f);
    TestTrue(TEXT("the strike survives the frame that made it (removed undrawn before)"), Bolts->Has(Strike));
    Bolts->Tick(Tick * 1.1f);
    TestFalse(TEXT("its next tick ends it"), Bolts->Has(Strike));

    // A frame with no tick in it draws the bolt, and the tick after ends it, as before.
    const int32 Second = Bolts->Add({10.0f, 10.0f, 31.0f}, {10.0f, 10.0f, 1.0f}, -7.0, Tick, false, true);
    Bolts->Tick(Tick * 0.2f);
    TestTrue(TEXT("drawn in a frame without a tick"), Bolts->Has(Second));
    Bolts->Tick(Tick);
    TestFalse(TEXT("and gone at its tick"), Bolts->Has(Second));

    // A bolt until Remove (the weather's) stays.
    const int32 Lasting = Bolts->Add({0.0f, 0.0f, 31.0f}, {0.0f, 0.0f, 1.0f}, -7.0, -1.0f);
    Bolts->Tick(Tick * 3.0f);
    TestTrue(TEXT("a lasting bolt stays"), Bolts->Has(Lasting));
    Bolts->Remove(Lasting);
    return !HasAnyErrors();
}
#endif
