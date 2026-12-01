#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-39f892e: a party hero's charged gear stopped recharging while the hero was dead, because the unit's
// tick returned before its recharge. session.gd _recharge_items recharges every party hero's gear, dead or alive (the
// original keeps depleted items in a world list by the item itself), while _ic_spells skips the dead.
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDeadHeroRechargeTest, "CursedLands.Campaign.Combat.DeadHeroRecharge",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDeadHeroRechargeTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("open campaign item database"), Game && Data)) return false;
    const ei::Database& Db = *Data->Game().db;
    const FString FullBlade = TEXT("unique sword.steel|weak{it}");
    const auto Charge = [&](const FString& Item) { return ei::shops::charge(Db, TCHAR_TO_UTF8(*Item)); };
    const float FullCharge = Charge(FullBlade);
    if (!TestTrue(TEXT("a charged original weapon"), FullCharge > 0.0f)) return false;
    const FString Drained = UTF8_TO_TCHAR(ei::shops::withCharge(Db, TCHAR_TO_UTF8(*FullBlade), FullCharge * .25f).c_str());

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    World->InitializeActorsForPlay(FURL());
    FEIUnitSpawn Spawn;
    Spawn.Prototype = TEXT("Human Hero");
    Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
    Spawn.Texture = TEXT("default0");
    const auto Hero = [&](bool bDead, bool bPlayer) -> float
    {
        Spawn.Location.X += 1000.0;
        AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
        if (!Unit) return -1.0f;
        Unit->bPlayerUnit = bPlayer;
        Unit->QuickItems = {Drained};
        Unit->bDead = bDead;
        for (int32 I = 0; I < 10; ++I) Unit->Tick(0.055f);
        return Charge(Unit->QuickItems[0]);
    };
    const float Start = Charge(Drained);
    const float Living = Hero(false, true), Dead = Hero(true, true), Npc = Hero(true, false);
    TestTrue(TEXT("a living hero's belt item recharges"), Living > Start);
    TestTrue(TEXT("a dead hero's belt item recharges as well (before: frozen)"), Dead > Start);
    TestTrue(TEXT("at the same rate"), FMath::IsNearlyEqual(Dead, Living, 1e-3f));
    TestEqual(TEXT("a dead NPC's charge stays"), Npc, Start);
    return !HasAnyErrors();
}
#endif
