#if WITH_DEV_AUTOMATION_TESTS
// PAR-78ab684: the mission script's InflictDamage (zone2's magic traps, 30 points) was plain damage shared over every
// body part: lightning protection and armour never reduced it and it was not an electrical hit. game.exe builds an
// electrical hit record on hit location 1 (4b6760 case 0x44), which protection can reduce or stop.
#include "EIGameplaySettings.h"
#include "EIOptions.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptDamageTest, "CursedLands.Campaign.Script.InflictDamageIsElectrical",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptDamageTest::RunTest(const FString& Parameters)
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
    // The original armour formula: protection may stop a hit entirely (the optional formula keeps 20 %, and a
    // package's profile can have it on).
    int32& Formula = GetMutableDefault<UEIGameplaySettings>()->ArmorFormula;
    const int32 WasFormula = Formula, WasOption = EIOptions::Preference("armor_formula");
    Formula = 0;
    EIOptions::Set("armor_formula", 0);
    ON_SCOPE_EXIT { Formula = WasFormula; EIOptions::Set("armor_formula", WasOption); };
    if (!TestEqual(TEXT("the original armour formula has no floor"), UEIGameplaySettings::ArmorMinimumFraction(), 0.0f)) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* U = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("unit"), U)) return false;
    const ei::play::Body Initial = ei::play::makeBody({
        ei::play::PartSpec{0, 0, 0.1f, 1}, {1, 0, 0.4f, 1}, {2, 0, 0.1f, 0}, {2, 0, 0.1f, 0}, {3, 0, 0.15f, 0}, {3, 0, 0.15f, 0}
    }, 400);
    const auto Reset = [&](float Lightning)
    {
        U->Stats.MaxHP = 400;
        U->Body = Initial;
        U->HP = 400;
        U->Stats.Armour.Init(0.0f, 7);
        U->Stats.Armour[5] = Lightning;
    };

    Reset(0.0f);
    const float Bare = U->ScriptDamage(30.0f);
    TestTrue(TEXT("an unprotected unit takes the trap's damage"), Bare > 0.0f && U->HP < 400.0f);
    for (int32 I = 0; I < 6; ++I)
        if (I != 1) TestEqual(*FString::Printf(TEXT("part %d is untouched: the hit lands on location 1 only"), I), U->Body.parts[size_t(I)].cur, Initial.parts[size_t(I)].cur);
    TestTrue(TEXT("the torso takes it"), U->Body.parts[1].cur < Initial.parts[1].cur);

    Reset(10.0f);
    const float Protected = U->ScriptDamage(30.0f);
    TestTrue(TEXT("lightning protection reduces it (before: untyped, never reduced)"), Protected < Bare && Protected > 0.0f);

    Reset(1000.0f);
    TestEqual(TEXT("enough protection stops it"), U->ScriptDamage(30.0f), 0.0f);
    TestEqual(TEXT("and the unit keeps its health"), U->HP, 400.0f);

    // ACC-4694014: an effect's protection counts against a typed hit, as the armour's does.
    const auto Ward = [&](const char* School, float Power)
    {
        U->Buffs.clear();
        Reset(0.0f);
        ei::spells::Buff B;
        B.ticks = 1000;
        B.resist = School;
        B.armor = B.value = Power;
        U->AddBuff("ward", B);
        return U->ScriptDamage(30.0f);
    };
    TestEqual(TEXT("a ward against lightning stops the electrical hit (before: none of it)"), Ward("lightning", 1000.0f), 0.0f);
    TestEqual(TEXT("a ward against fire does not"), Ward("fire", 1000.0f), Bare, 0.001f);
    TestEqual(TEXT("a ward against every school does"), Ward("all", 1000.0f), 0.0f);
    TestEqual(TEXT("a ward of 10 is an armour of 10"), Ward("lightning", 10.0f), Protected, 0.001f);
    U->Buffs.clear();
    return !HasAnyErrors();
}
#endif
