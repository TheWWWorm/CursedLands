#if WITH_DEV_AUTOMATION_TESTS
// AUD-af95e7c: the HUD reads a portrait record for every hero on every draw. That read built the whole native unit
// record: the order checks and a spell usability check (a spell parse and a training test) for each of up to eight
// spells, none of which a portrait shows. The portrait read now carries the look, name and pools only; the full read
// still carries the gameplay fields, and both draw the same face.
#include "EIPortraits.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPortraitReadTest, "CursedLands.Campaign.Hud.PortraitReadSkipsGameplay",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPortraitReadTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign data"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("hero prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Unit = World->SpawnActor<AEIUnit>();
    auto* Portraits = World->SpawnActor<AEIPortraits>();
    if (!TestTrue(TEXT("unit and stage"), Unit && Portraits)) return false;
    Unit->bPlayerUnit = true;
    Unit->Prototype = TEXT("Human Hero");
    Unit->DisplayName = TEXT("Portrait read");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("gear"), Unit->SetupGear(Look))) return false;
    Unit->Spells.Reset();
    for (int32 I = 0; I < 8; ++I) Unit->Spells.Add(TEXT("healing"));
    Unit->QuickItems = {TEXT("apple")};

    const auto Full = EIUnitView::ReadNative(*Unit, {uint64(Unit->GetUniqueID()), 1, 1, -1},
        {ei::unitview::NameKind::Literal, "Portrait read"}, true);
    const auto Face = EIUnitView::ReadLocalPortrait(*Unit);
    TestEqual(TEXT("the full read still carries the spells"), int32(Full.spells.size()), 8);
    TestEqual(TEXT("the full read still carries the belt"), int32(Full.belt.size()), 1);
    TestTrue(TEXT("the portrait record is valid"), ei::unitview::valid(Face));
    TestTrue(TEXT("the portrait read checks no spell (before: eight usability checks per hero per draw)"), Face.spells.empty());
    TestTrue(TEXT("the portrait read copies no belt"), Face.belt.empty());
    TestEqual(TEXT("no order availability in the portrait read"), int32(Face.enabledActions), 0);
    TestTrue(TEXT("the same look"), Face.appearance.model == Full.appearance.model && Face.appearance.texture == Full.appearance.texture
        && Face.appearance.portraitModel == Full.appearance.portraitModel && Face.appearance.armors == Full.appearance.armors
        && Face.appearance.weapons == Full.appearance.weapons && Face.appearance.complexion == Full.appearance.complexion);
    TestEqual(TEXT("the same pools"), Face.health, Full.health);
    TestEqual(TEXT("the same mana"), Face.stamina, Full.stamina);
    TestEqual(TEXT("the same name"), FString(UTF8_TO_TCHAR(Face.name.value.c_str())), FString(TEXT("Portrait read")));
    TestNotNull(TEXT("the portrait still draws"), Portraits->Face(Unit, ei::hud::Rect{0, 0, 32, 32}, 1));

    constexpr int32 Rounds = 2000;
    double T0 = FPlatformTime::Seconds();
    for (int32 I = 0; I < Rounds; ++I) (void)EIUnitView::ReadNative(*Unit, {uint64(Unit->GetUniqueID()), 1, 1, -1}, {ei::unitview::NameKind::Literal, "x"}, true);
    const double FullUs = (FPlatformTime::Seconds() - T0) * 1e6 / Rounds;
    T0 = FPlatformTime::Seconds();
    for (int32 I = 0; I < Rounds; ++I) (void)EIUnitView::ReadLocalPortrait(*Unit);
    const double FaceUs = (FPlatformTime::Seconds() - T0) * 1e6 / Rounds;
    AddInfo(FString::Printf(TEXT("AUD-af95e7c: full record %.2f us, portrait record %.2f us (eight spells)"), FullUs, FaceUs));
    return !HasAnyErrors();
}
#endif
