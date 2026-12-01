#if WITH_DEV_AUTOMATION_TESTS
// AUD-800d169: Play wrote the requested rate before looking the clip up; a clip the bundle lacks was refused but the
// clip still playing took the new rate (1.5 became 0.25 on the next tick). A refused request now changes nothing.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureRefusedClipTest, "CursedLands.Figure.RefusedClipKeepsRate",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFigureRefusedClipTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a human prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("a hero"), Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("its figure"), Unit->SetupGear(Look) && Unit->Figure)) return false;
    UEIFigureComponent* F = Unit->Figure;

    const FString Known = Unit->PickActionClip(TEXT("death"));
    if (!TestTrue(TEXT("a clip of the figure"), !Known.IsEmpty() && F->HasClip(Known))) return false;
    if (!TestTrue(TEXT("it plays at 1.5"), F->Play(Known, 1.5f, 0.0f, true))) return false;
    F->Resume(F->CurrentClip(), 1.5f, 0.1f);
    const FString Playing = F->CurrentClip();
    const float At = F->ClipTime();

    TestFalse(TEXT("a clip the bundle lacks is refused"), F->Play(TEXT("ei_no_such_clip"), 0.25f, 0.0f, true));
    TestEqual(TEXT("the clip playing stays"), F->CurrentClip(), Playing);
    TestEqual(TEXT("its rate stays 1.5 (before: 0.25)"), F->ClipRate(), 1.5f);
    TestEqual(TEXT("and its time"), F->ClipTime(), At);
    // The control: the same clip at a new rate takes it.
    TestTrue(TEXT("the same clip at 0.5"), F->Play(Playing, 0.5f));
    TestEqual(TEXT("takes the new rate"), F->ClipRate(), 0.5f);
    return !HasAnyErrors();
}
#endif
