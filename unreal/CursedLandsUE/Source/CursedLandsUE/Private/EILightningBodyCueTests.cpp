#if WITH_DEV_AUTOMATION_TESTS
#include "EIAudioSubsystem.h"
#include "EIFigureComponent.h"
#include "EIFormats_audio.h"
#include "EIFormats_spells.h"
#include "EIFormats_shops.h"
#include "EITestRolls.h"
#include "EIPlayGameMode.h"
#include "EIUnitAI.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "EIGameplaySettings.h"
#include "EIOptions.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"

namespace
{
// The armour formula as the game reads it (ArmorFormulaNow): the project default and,
// when the player's options file stores armor_formula, that row too, restored on exit.
struct FArmourFormulaScope
{
    int32& Default = GetMutableDefault<UEIGameplaySettings>()->ArmorFormula;
    const int32 WasDefault = Default;
    const int32 WasOption = EIOptions::Preference("armor_formula");
    explicit FArmourFormulaScope(int32 Value) { Set(Value); }
    ~FArmourFormulaScope() { Default = WasDefault; EIOptions::Set("armor_formula", WasOption); }
    void Set(int32 Value) { Default = Value; EIOptions::Set("armor_formula", Value); }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignLightningBodyCueTest, "CursedLands.Campaign.Combat.LightningBodyCue",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignLightningBodyCueTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    const ei::Database* Db = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Db = Data->Game().db.get();
                break;
            }
    if (!TestTrue(TEXT("base campaign and original spell database are available"), Game && Db)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated spell contact world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    auto* Spells = UEISpellSubsystem::Get(World);
    auto* Fx = World->SpawnActor<AEIParticles>();
    const FTransform At(FRotator::ZeroRotator, FVector(0.0, 0.0, 200.0));
    auto* Target = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr,
        ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
    if (!TestTrue(TEXT("real spell and particle subsystems and native target"), Spells && Fx && Target)) return false;
    Target->AutoPossessAI = EAutoPossessAI::Disabled;
    Target->FinishSpawning(At);
    Target->bPlayerUnit = false;
    Target->Body.empty = true;  // Keep the fully absorbed control on the natural-armour path.

    auto Lightning = ei::spells::parse(*Db, "lightning");
    auto Fire = ei::spells::parse(*Db, "arrow");
    const auto Wall = ei::spells::parse(*Db, "litnwall");
    if (!TestTrue(TEXT("the database supplies an electrical bolt, an electrical wall and a fire spell"),
        Lightning.proto && Fire.proto && Wall.proto && Wall.radius > 0.0
        && ei::spells::damageType(Lightning.code) == 5 && ei::spells::damageType(Wall.code) == 5
        && ei::spells::damageType(Fire.code) == 3)) return false;
    Lightning.effect = Fire.effect = 12.0;
    Lightning.duration = Fire.duration = 1;

    FArmourFormulaScope OriginalArmour(0);
    if (!TestEqual(TEXT("the original armour rule allows a positive spell to be fully absorbed"),
        UEIGameplaySettings::ArmorMinimumFraction(), 0.0f)) return false;

    constexpr float StartingHP = 1000.0f;
    const auto Reset = [&]
    {
        Target->HP = Target->Stats.MaxHP = StartingHP;
        Target->Stats.Armour.Init(0.0f, 7);
        Target->FlyingNumbers.Reset();
    };
    const auto Check = [&](const TCHAR* Label, bool bExpectSpark, auto&& Deliver)
    {
        const int32 PreviousHits = Target->ElectricalHits;
        const int32 PreviousSpawns = Fx->Spawned;
        Deliver();
        TestEqual(FString(Label) + TEXT(" electrical hit count"), Target->ElectricalHits - PreviousHits, bExpectSpark ? 1 : 0);
        TestEqual(FString(Label) + TEXT(" body particle spawned"), Fx->Spawned - PreviousSpawns, bExpectSpark ? 1 : 0);
        TestEqual(FString(Label) + TEXT(" hit number count"), Target->FlyingNumbers.Num(), 1);
    };

    Reset();
    Check(TEXT("ordinary electrical creature hit, absorbed"), true, [&]
    {
        FEIHitDamageEvent Hit;
        Hit.HitFlags = 4;
        Target->TakeDamage(0.0f, Hit, nullptr, nullptr);
    });
    TestEqual(TEXT("physical blank does not change health"), Target->HP, StartingHP);

    Reset();
    Check(TEXT("direct Lightning spell impact"), true, [&] { Spells->SpellDamage(nullptr, Lightning, Target); });
    TestTrue(TEXT("direct Lightning does damage independently of the cue"), Target->HP < StartingHP);

    Reset();
    Target->Stats.Armour[5] = 10000.0f;
    const int32 BeforeBlank = Spells->BlankHits;
    Check(TEXT("fully absorbed Lightning spell impact"), true, [&] { Spells->SpellDamage(nullptr, Lightning, Target); });
    TestEqual(TEXT("real spell absorption took the blank-hit path"), Spells->BlankHits - BeforeBlank, 1);
    TestEqual(TEXT("fully absorbed Lightning does not change health"), Target->HP, StartingHP);
    if (Target->FlyingNumbers.Num() == 1)
        TestEqual(TEXT("fully absorbed Lightning keeps the zero indicator"), Target->FlyingNumbers[0].Number, 0);

    Reset();
    Check(TEXT("ordinary fire spell impact"), false, [&] { Spells->SpellDamage(nullptr, Fire, Target); });
    TestTrue(TEXT("fire damages the same target without the electrical cue"), Target->HP < StartingHP);

    Reset();
    FEISavedSpell Pulse;
    Pulse.Spell = TEXT("litnwall");
    Pulse.Point = Target->GetActorLocation();
    Pulse.Dir = FVector2D(1.0, 0.0);
    Pulse.Counter = 0;
    Pulse.bHit = true;  // A later wall pulse uses the owner-only damage path.
    Spells->RestoreRunning(TArray<FEISavedSpell>{Pulse},
        [](int32) -> AEIUnit* {return nullptr;}, [](const FGuid&) -> AEIUnit* {return nullptr;});
    const int32 BeforePulse = Spells->LastingStruck, BeforeOwnerOnly = Spells->LastingOwnerOnly;
    Check(TEXT("restored lightning wall pulse"), true, [&] { Spells->Tick(ei::play::LogicTick); });
    TestEqual(TEXT("the scheduled wall hit this real target once"), Spells->LastingStruck - BeforePulse, 1);
    TestEqual(TEXT("the scheduled pulse uses the owner-only path"), Spells->LastingOwnerOnly - BeforeOwnerOnly, 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignAbsorbedContactTest, "CursedLands.Campaign.Combat.AbsorbedContact",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignAbsorbedContactTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const auto& Context : GEngine->GetWorldContexts())
            if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World());
                Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Data = Candidate;
                break;
            }
    if (!TestTrue(TEXT("stock campaign database and game instance"), Game && Data)) return false;
    if (!TestFalse(TEXT("dedicated test owns the authored roll table"), EITestRolls::On())) return false;
    auto Rolls = MakeShared<FJsonObject>();
    auto Defaults = MakeShared<FJsonObject>();
    Defaults->SetArrayField(TEXT("flinch"), {MakeShared<FJsonValueNumber>(1.0)});
    Rolls->SetObjectField(TEXT("default"), Defaults);
    EITestRolls::Configure(Rolls);
    ON_SCOPE_EXIT { EITestRolls::Configure(nullptr); };

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Spells = UEISpellSubsystem::Get(World);
    auto* Fx = World->SpawnActor<AEIParticles>();
    if (!TestTrue(TEXT("native spell and body cue systems"), Spells && Fx)) return false;

    const auto& Db = *Data->Game().db;
    const std::string Healing = "uniquegipathadagan plate.steel|healing{it}";
    const std::string Protection = "uniquegipathadagan helm.iron|prot_fire{it}";
    const std::string HealSpell = ei::shops::chargedSpell(Db, Healing);
    const std::string ProtectSpell = ei::shops::chargedSpell(Db, Protection);
    const float HealCost = float(ei::spells::parse(Db, HealSpell).mana);
    const float ProtectCost = float(ei::spells::parse(Db, ProtectSpell).mana);
    const float HealCharge = ei::shops::charge(Db, Healing);
    const float ProtectCharge = ei::shops::charge(Db, Protection);
    if (!TestTrue(TEXT("two stock armour pieces can afford the distinct phases"),
        !HealSpell.empty() && !ei::shops::firesWhenStruck(Db, HealSpell) && HealCost > 0.0f && HealCharge >= HealCost
        && !ProtectSpell.empty() && ei::shops::firesWhenStruck(Db, ProtectSpell) && ProtectCost > 0.0f && ProtectCharge >= ProtectCost))
        return false;

    FArmourFormulaScope OriginalArmour(0);
    if (!TestEqual(TEXT("stock armour formula allows a full absorb"), UEIGameplaySettings::ArmorMinimumFraction(), 0.0f)) return false;
    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    const auto Stats = Data->UnitStats(Row.Prototype);
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Texture = TEXT("default0");
    Row.bHasArmors = true;
    Row.bHasWeapons = true;
    Row.Weapons = {TEXT("unique sword.steel")};
    Row.Side = 1;
    auto* Attacker = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    auto* AI = Attacker ? Cast<AEIUnitAI>(Attacker->GetController()) : nullptr;
    if (!AI && Attacker)
    {
        AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(Attacker);
    }
    if (Attacker)
    {
        Attacker->Weapons = Row.Weapons;
        Attacker->WeaponWear.Init(0.0f, Attacker->Weapons.Num());
    }
    if (!TestTrue(TEXT("native weapon controller and a durable stock weapon"), AI && Attacker && Attacker->Weapons.Num() == 1
        && ei::play::itemMaxDurability(Db, TCHAR_TO_UTF8(*Attacker->Weapons[0])) > 6.0f)) return false;
    Attacker->Stats.ToHit = 1.0f;
    Attacker->Stats.HitRandom = 0.0f;

    const auto Defender = [&](bool bAbsorbs) -> AEIUnit*
    {
        Row.Location.X += 150.0;
        Row.Armors = {UTF8_TO_TCHAR(Healing.c_str()), UTF8_TO_TCHAR(Protection.c_str())};
        auto* Target = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
        if (Target)
        {
            Target->Armors = Row.Armors;
            Target->ArmorWear.Init(0.0f, Target->Armors.Num());
        }
        if (!TestTrue(TEXT("real wounded defender and its authored hit clip"), Target && !Target->Body.empty
            && Target->Armors.Num() == 2 && !Target->InAction())) return nullptr;
        ei::play::hurtPart(Target->Body, 1, Target->Body.parts[1].max * 0.25f);
        Target->HP = ei::play::bodyHp(Target->Body);
        Target->Stats.Armour.Init(0.0f, 7);
        if (bAbsorbs) Target->Stats.Armour[5] = 10000.0f;
        return Target;
    };
    const auto Charge = [&](const AEIUnit& Target, const std::string& Spell)
    {
        for (const FString& Item : Target.Armors)
            if (ei::shops::chargedSpell(Db, TCHAR_TO_UTF8(*Item)) == Spell)
                return ei::shops::charge(Db, TCHAR_TO_UTF8(*Item));
        return -1.0f;
    };
    const auto Wear = [&]() { return Attacker->WeaponWear.IsEmpty() ? 0.0f : Attacker->WeaponWear[0]; };

    ei::direct::Shot Electrical;
    Electrical.raw = 6.0f;
    Electrical.types[5] = 1.0f;
    Electrical.aim = 1;
    auto* Blank = Defender(true);
    if (!Blank) return false;
    const float BeforeBlank = Blank->HP;
    const float BeforeWear = Wear();
    const int32 BeforeFx = Fx->Spawned;
    AI->DirectMissileContact(Blank, Electrical, {});
    TestEqual(TEXT("full weapon absorption keeps the old wound"), Blank->HP, BeforeBlank);
    TestEqual(TEXT("full weapon absorption leaves Healing charged"), Charge(*Blank, HealSpell), HealCharge, 0.001f);
    TestFalse(TEXT("absorbed weapon does not take the forced flinch"), Blank->InAction());
    TestTrue(TEXT("landed blank keeps zero and electrical body cue"),
        Blank->FlyingNumbers.Num() == 1 && Blank->FlyingNumbers[0].Number == 0
        && Blank->ElectricalHits == 1 && Fx->Spawned > BeforeFx);
    TestEqual(TEXT("on-struck protection still spends a charge"), Charge(*Blank, ProtectSpell), ProtectCharge - ProtectCost, 0.001f);
    TestTrue(TEXT("absorbed landed contact still wears the attacker weapon"), Wear() > BeforeWear);

    auto* Hurt = Defender(false);
    if (!Hurt) return false;
    ei::direct::Shot Damaging = Electrical;
    Damaging.aim = 4;  // The Healing plate does not cover the legs.
    AI->DirectMissileContact(Hurt, Damaging, {});
    TestTrue(TEXT("damaging landed contact still flinches"), Hurt->InAction());
    TestEqual(TEXT("surviving damage still spends Healing"), Charge(*Hurt, HealSpell), HealCharge - HealCost, 0.001f);

    auto* Miss = Defender(true);
    if (!Miss) return false;
    Miss->Stats.Parry = 10000.0f;
    Miss->Stats.WeaponTypeId = 8;
    ei::direct::Shot Inaccurate = Electrical;
    Inaccurate.types = {};
    Inaccurate.types[2] = 1.0f;
    const float WearAtMiss = Wear();
    AI->DirectMissileContact(Miss, Inaccurate, {});
    TestTrue(TEXT("accuracy miss has no hit number, weapon wear or armour phase"),
        Miss->FlyingNumbers.IsEmpty() && Wear() == WearAtMiss && Miss->ArmorSpellCasts == 0);

    auto Lightning = ei::spells::parse(Db, "lightning");
    if (!TestTrue(TEXT("stock Lightning is available"), Lightning.proto && ei::spells::damageType(Lightning.code) == 5)) return false;
    Lightning.effect = 6.0f;
    Lightning.duration = 1;
    auto* SpellBlank = Defender(true);
    if (!SpellBlank) return false;
    const float BeforeSpell = SpellBlank->HP;
    const int32 PriorBlankHits = Spells->BlankHits;
    Spells->SpellDamage(Attacker, Lightning, SpellBlank);
    TestEqual(TEXT("real spell reaches the fully absorbed path"), Spells->BlankHits, PriorBlankHits + 1);
    TestFalse(TEXT("fully absorbed Lightning cannot lock the target"), SpellBlank->InAction());
    TestTrue(TEXT("blank Lightning keeps health, number, electrical cue and Healing charge"),
        SpellBlank->HP == BeforeSpell && SpellBlank->ElectricalHits == 1
        && SpellBlank->FlyingNumbers.Num() == 1 && SpellBlank->FlyingNumbers[0].Number == 0
        && FMath::IsNearlyEqual(Charge(*SpellBlank, HealSpell), HealCharge));
    TestEqual(TEXT("blank Lightning retains pre-hit protection"), Charge(*SpellBlank, ProtectSpell), ProtectCharge - ProtectCost, 0.001f);
    return !HasAnyErrors();
}


// AUD-017aa7f: native 553f40 checks the victim player's invulnerability (554139) before its struck routines. A hero
// under script GodMode takes a landed blow and a spell with no health lost, no struck or healing armour charge spent,
// no armour wear and no wear on the attacker's weapon; the same blow with GodMode off is the control.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignInvulnerableNoWearTest, "CursedLands.Campaign.Combat.InvulnerableNoWear",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignInvulnerableNoWearTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const auto& Context : GEngine->GetWorldContexts())
            if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World());
                Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Data = Candidate;
                break;
            }
    if (!TestTrue(TEXT("stock campaign database and game instance"), Game && Data)) return false;
    if (!TestFalse(TEXT("dedicated test owns the authored roll table"), EITestRolls::On())) return false;
    auto Rolls = MakeShared<FJsonObject>();
    auto Defaults = MakeShared<FJsonObject>();
    Defaults->SetArrayField(TEXT("flinch"), {MakeShared<FJsonValueNumber>(1.0)});
    Rolls->SetObjectField(TEXT("default"), Defaults);
    EITestRolls::Configure(Rolls);
    ON_SCOPE_EXIT { EITestRolls::Configure(nullptr); };

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    // The play mode as the world's authority, for script GodMode (GodModeOn reads it).
    World->SetGameMode(FURL(nullptr, TEXT("/Temp/EIInvulnerable?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute));
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Spells = UEISpellSubsystem::Get(World);
    auto* Fx = World->SpawnActor<AEIParticles>();
    if (!TestTrue(TEXT("play mode, spell and body cue systems"), Mode && Spells && Fx)) return false;

    const auto& Db = *Data->Game().db;
    const std::string Healing = "uniquegipathadagan plate.steel|healing{it}";
    const std::string Protection = "uniquegipathadagan helm.iron|prot_fire{it}";
    const std::string HealSpell = ei::shops::chargedSpell(Db, Healing);
    const std::string ProtectSpell = ei::shops::chargedSpell(Db, Protection);
    const float HealCharge = ei::shops::charge(Db, Healing);
    const float ProtectCharge = ei::shops::charge(Db, Protection);
    if (!TestTrue(TEXT("charged stock armour"), !HealSpell.empty() && !ProtectSpell.empty() && HealCharge > 0.0f && ProtectCharge > 0.0f))
        return false;

    FArmourFormulaScope OriginalArmour(0);
    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    const auto Stats = Data->UnitStats(Row.Prototype);
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Texture = TEXT("default0");
    Row.bHasArmors = true;
    Row.bHasWeapons = true;
    Row.Weapons = {TEXT("unique sword.steel")};
    Row.Side = 1;
    auto* Attacker = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
    auto* AI = Attacker ? Cast<AEIUnitAI>(Attacker->GetController()) : nullptr;
    if (!AI && Attacker)
    {
        AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(Attacker);
    }
    if (Attacker)
    {
        Attacker->Weapons = Row.Weapons;
        Attacker->WeaponWear.Init(0.0f, Attacker->Weapons.Num());
    }
    if (!TestTrue(TEXT("native weapon controller"), AI && Attacker && Attacker->Weapons.Num() == 1)) return false;
    Attacker->Stats.ToHit = 1.0f;
    Attacker->Stats.HitRandom = 0.0f;

    const auto Defender = [&]() -> AEIUnit*
    {
        Row.Location.X += 150.0;
        Row.Armors = {UTF8_TO_TCHAR(Healing.c_str()), UTF8_TO_TCHAR(Protection.c_str())};
        auto* Target = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
        if (Target)
        {
            Target->Armors = Row.Armors;
            Target->ArmorWear.Init(0.0f, Target->Armors.Num());
            Target->bPlayerUnit = true;
        }
        if (!TestTrue(TEXT("a wounded party defender"), Target && !Target->Body.empty && Target->Armors.Num() == 2)) return nullptr;
        ei::play::hurtPart(Target->Body, 1, Target->Body.parts[1].max * 0.25f);
        Target->HP = ei::play::bodyHp(Target->Body);
        Target->Stats.Armour.Init(0.0f, 7);
        Target->Stats.Armour[2] = 2.0f;  // some of the blow is absorbed: worn layers and the weapon wear
        return Target;
    };
    const auto Charge = [&](const AEIUnit& Target, const std::string& Spell)
    {
        for (const FString& Item : Target.Armors)
            if (ei::shops::chargedSpell(Db, TCHAR_TO_UTF8(*Item)) == Spell)
                return ei::shops::charge(Db, TCHAR_TO_UTF8(*Item));
        return -1.0f;
    };
    const auto Worn = [](const AEIUnit& Target)
    {
        float Sum = 0.0f;
        for (const float W : Target.ArmorWear) Sum += W;
        return Sum;
    };
    const auto Wear = [&]() { return Attacker->WeaponWear.IsEmpty() ? 0.0f : Attacker->WeaponWear[0]; };

    ei::direct::Shot Blow;
    Blow.raw = 60.0f;  // more than the worn layers absorb
    Blow.types[2] = 1.0f;
    Blow.aim = 1;  // the torso: the Healing plate's layer
    Blow.accuracy = ei::direct::Accuracy{10000, 0.0f};  // a sure hit: the blow lands and is absorbed

    Mode->GodMode = 1;
    auto* Held = Defender();
    if (!Held) return false;
    TestTrue(TEXT("script GodMode makes the party hero invulnerable"), Held->Invulnerable());
    const float HeldHp = Held->HP, HeldWear = Wear();
    AI->DirectMissileContact(Held, Blow, {});
    TestEqual(TEXT("no health lost"), Held->HP, HeldHp);
    TestEqual(TEXT("the attacker's weapon does not wear"), Wear(), HeldWear);
    TestEqual(TEXT("the defender's armour does not wear"), Worn(*Held), 0.0f);
    TestEqual(TEXT("no struck armour charge spent"), Charge(*Held, ProtectSpell), ProtectCharge, 0.001f);
    TestEqual(TEXT("no healing armour charge spent"), Charge(*Held, HealSpell), HealCharge, 0.001f);
    TestEqual(TEXT("no armour spell cast"), Held->ArmorSpellCasts, 0);
    auto Lightning = ei::spells::parse(Db, "lightning");
    if (TestTrue(TEXT("stock Lightning"), Lightning.proto != nullptr))
    {
        Lightning.effect = 6.0f;
        Lightning.duration = 1;
        Spells->SpellDamage(Attacker, Lightning, Held);
        TestEqual(TEXT("the spell takes no health"), Held->HP, HeldHp);
        TestEqual(TEXT("the spell spends no struck armour charge"), Charge(*Held, ProtectSpell), ProtectCharge, 0.001f);
        TestEqual(TEXT("the spell wears no armour"), Worn(*Held), 0.0f);
    }

    Mode->GodMode = 0;
    auto* Mortal = Defender();
    if (!Mortal) return false;
    TestFalse(TEXT("GodMode off: mortal"), Mortal->Invulnerable());
    const float MortalHp = Mortal->HP, MortalWear = Wear();
    AI->DirectMissileContact(Mortal, Blow, {});
    TestTrue(TEXT("control: the blow takes health"), Mortal->HP < MortalHp);
    TestTrue(TEXT("control: the armour spells cast"), Mortal->ArmorSpellCasts > 0);
    TestTrue(TEXT("control: the attacker's weapon wears"), Wear() > MortalWear);
    TestTrue(TEXT("control: the struck armour spends its charge"), Charge(*Mortal, ProtectSpell) < ProtectCharge);
    return !HasAnyErrors();
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSpellArmourScalingTest, "CursedLands.Campaign.Combat.SpellArmourScaling",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSpellArmourScalingTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World());
                Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Data = Candidate;
                break;
            }
    if (!TestTrue(TEXT("base campaign supplies stock armour and weapon data"), Game && Data)) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated spell armour world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Spells = UEISpellSubsystem::Get(World);
    if (!TestNotNull(TEXT("native spell subsystem"), Spells)) return false;

    const auto& Db = *Data->Game().db;
    const std::string Plate = "uniquegipathadagan plate.steel";
    const std::string Sword = "unique sword.steel";
    auto Fire = ei::spells::parse(Db, "fireball");
    const int32 School = ei::spells::damageType(Fire.code);
    if (!TestTrue(TEXT("stock fire spell has a valid damage school"), Fire.proto && School == 3)) return false;
    Fire.duration = 1.0;  // Isolate an actual whole-body damage event from duration and delivery.
    const float TorsoArmour = ei::play::armorLayer(Db, Plate, 0)[School];
    const float ArmArmour = ei::play::armorLayer(Db, Plate, 1)[School];
    const float PlateDurability = ei::play::itemMaxDurability(Db, Plate);
    if (!TestTrue(TEXT("stock plate protects torso and arm and can withstand the scaling cases"),
        TorsoArmour > 0.0f && ArmArmour > 0.0f && PlateDurability > TorsoArmour * 2.0f))
        return false;

    FEIUnitSpawn Spawn;
    Spawn.Prototype = TEXT("Human Hero");
    const auto Stats = Data->UnitStats(Spawn.Prototype);
    Spawn.Template = Stats.Figure;
    Spawn.Complexion = Stats.Complexion;
    Spawn.Texture = TEXT("default0");
    Spawn.bHasArmors = true;
    Spawn.bHasWeapons = true;
    Spawn.Side = 1;
    auto* Monster = AEIPlayGameMode::SpawnUnitIn(World, Spawn, false);
    if (!TestNotNull(TEXT("actual non-party caster"), Monster)) return false;

    const auto Defender = [&](bool bArm) -> AEIUnit*
    {
        Spawn.Location.X += 300.0;
        auto Row = Spawn;
        Row.Armors = {UTF8_TO_TCHAR(Plate.c_str())};
        auto* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
        if (!TestTrue(TEXT("stock equipped defender has an actual body"), Unit && !Unit->Body.empty))
            return nullptr;
        Unit->Armors = Row.Armors;
        Unit->ArmorWear.Init(0.0f, 1);
        Unit->Stats.Armour.Init(0.0f, 7);
        Unit->HP = Unit->Stats.MaxHP = Unit->Body.maxHp = 1024.0f;
        const float Share = bArm ? 0.5f : 1.0f;
        for (int32 I = 0; I < 6; ++I)
        {
            auto& Part = Unit->Body.parts[size_t(I)];
            const bool bLiving = I == 1 || (bArm && I == 2);
            Part.state = bLiving ? 3 : 0;
            Part.lethal = bLiving ? Share : 0.0f;
            Part.cur = Part.max = Unit->HP * Share;
        }
        return Unit;
    };

    FArmourFormulaScope Formula(0);
    struct FCase
    {
        const TCHAR* Label;
        int32 Formula;
        float Scale;
        float Power, Remainder, Result;  // Multiples of the decoded torso layer.
    };
    const FCase Cases[] = {
        {TEXT("multiplier one"), 0, 1.0f, 2.5f, 1.25f, 0.25f},
        {TEXT("scaled with original absorption"), 0, 1.5f, 2.5f, 1.25f, 0.875f},
        {TEXT("scaled with minimum formula"), 1, 1.5f, 2.5f, 1.25f, 0.875f},
        {TEXT("scaled minimum actually clamps the layer"), 1, 1.5f, 5.0f, 1.25f, 1.5f},
        {TEXT("unscaled layer fully absorbs"), 0, 1.0f, 0.8f, 0.8f, 0.0f},
        {TEXT("scaling turns a would-be blank into damage"), 0, 1.5f, 0.8f, 0.8f, 0.2f},
    };
    for (const FCase& Case : Cases)
    {
        const FString Label(Case.Label);
        auto* Target = Defender(false);
        if (!Target) return false;
        Formula.Set(Case.Formula);
        if (!TestEqual(Label + TEXT(" uses the requested armour formula"),
            UEIGameplaySettings::ArmorMinimumFraction(), Case.Formula ? 0.2f : 0.0f)) return false;
        Monster->CoopDamageMul = Case.Scale;
        const float Absorption = ei::play::difficulty(EIDifficultyLevel(), ei::play::DifficultyKey::Absorption,
            ei::play::namedUnit(Target->ScriptId, Target->bPlayerUnit), Target->bPlayerUnit);
        if (!TestTrue(TEXT("positive native natural absorption"), Absorption > 0.0f)) return false;
        Target->Stats.Armour[School] = (Case.Power - Case.Remainder) * TorsoArmour / Absorption;
        Fire.effect = Case.Power * TorsoArmour;
        const float Before = Target->HP;
        const int32 BlanksBefore = Spells->BlankHits;
        Spells->SpellDamage(Monster, Fire, Target);
        const float Expected = Case.Result * TorsoArmour;
        TestEqual(Label + TEXT(" HP loss"), Before - Target->HP, Expected, 0.005f);
        TestTrue(Label + TEXT(" leaves the plate equipped"), Target->ArmorWear.IsValidIndex(0));
        if (Target->ArmorWear.IsValidIndex(0))
            TestEqual(Label + TEXT(" armour wear"), Target->ArmorWear[0], Expected, 0.005f);
        TestEqual(Label + TEXT(" blank hit count"), Spells->BlankHits - BlanksBefore, Case.Result == 0.0f ? 1 : 0);
    }

    Formula.Set(0);
    Spawn.Location.X += 300.0;
    Spawn.Weapons = {UTF8_TO_TCHAR(Sword.c_str())};
    auto* Caster = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
    auto* NearBroken = Defender(true);
    const float WeaponWear = (TorsoArmour + ArmArmour) * 0.5f;
    if (!TestTrue(TEXT("actual hero caster and durable stock weapon"),
        Caster && NearBroken && ei::play::itemMaxDurability(Db, Sword) > WeaponWear + 1.0f))
        return false;
    Caster->Weapons = Spawn.Weapons;
    Caster->WeaponWear.Init(0.0f, 1);
    Caster->CoopDamageMul = 1.0f;
    NearBroken->ArmorWear[0] = PlateDurability - 1.25f;
    Fire.effect = FMath::Max(TorsoArmour, ArmArmour) + 6.0f;
    const float TorsoDamage = (float(Fire.effect) - TorsoArmour) * 0.5f;
    const float ArmDamage = (float(Fire.effect) - ArmArmour) * 0.5f;
    if (!TestTrue(TEXT("plate starts intact and torso wear alone crosses its break threshold"),
        !ei::play::itemBroken(Db, Plate, NearBroken->ArmorWear[0])
        && ei::play::itemBroken(Db, Plate, NearBroken->ArmorWear[0] + TorsoDamage)))
        return false;

    const int32 BrokenBefore = NearBroken->ItemsBroken;
    Spells->SpellDamage(Caster, Fire, NearBroken);
    TestEqual(TEXT("torso receives its protected share"), 512.0f - NearBroken->Body.parts[1].cur, TorsoDamage, 0.005f);
    TestEqual(TEXT("arm still receives its protected share on the breaking hit"),
        512.0f - NearBroken->Body.parts[2].cur, ArmDamage, 0.005f);
    TestTrue(TEXT("plate is actually removed once at the end of the hit"),
        NearBroken->Armors.IsEmpty() && NearBroken->ArmorWear.IsEmpty() && NearBroken->ItemsBroken == BrokenBefore + 1);
    TestTrue(TEXT("caster keeps the stock weapon"), Caster->WeaponWear.IsValidIndex(0));
    if (Caster->WeaponWear.IsValidIndex(0))
        TestEqual(TEXT("caster weapon wears by both absorbed shares"), Caster->WeaponWear[0], WeaponWear, 0.005f);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignHitVoiceTest, "CursedLands.Campaign.Combat.HitVoice",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignHitVoiceTest::RunTest(const FString& Parameters)
{
    UEIGameDataSubsystem* Data = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
        if (auto* Found = UEIGameDataSubsystem::Get(Context.World());
            Found && Found->IsOpen() && Found->CampaignId() == TEXT("cursed_lands"))
        {
            Data = Found;
            break;
        }
    if (!TestNotNull(TEXT("stock campaign data"), Data)
        || !TestFalse(TEXT("test uses the normal gameplay roll path"), EITestRolls::On())) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated combat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Data->GetGameInstance());
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    FEIUnitSpawn Row;
    Row.Prototype = TEXT("Human Hero");
    const auto Stats = Data->UnitStats(Row.Prototype);
    Row.Template = Stats.Figure;
    Row.Complexion = Stats.Complexion;
    Row.Texture = TEXT("default0");
    Row.bHasWeapons = true;
    Row.Weapons = {TEXT("unique sword.steel")};
    auto* Target = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
    auto* Audio = UEIAudioSubsystem::Get(World);
    if (!TestTrue(TEXT("stock party hero, figure and audio subsystem"), Target && Target->Figure && Audio)) return false;
    Target->Body.empty = true;
    Target->HP = 1000.0f;
    const FString Idle = Target->Figure->CurrentClip();
    if (!TestFalse(TEXT("hero has a standing clip"), Idle.IsEmpty())) return false;

    const auto StartIdle = [&]
    {
        Target->HoldActionAtMost(0.0f);
        Target->Figure->Play(Idle, 1.0f, 0.0f, true);
        Audio->Tick(0.0f);
    };
    const FEIHitDamageEvent Hit;
    StartIdle();
    Target->TakeDamage(0.0f, Hit, nullptr, nullptr);
    TestEqual(TEXT("an absorbed strike keeps the standing clip"), Target->Figure->CurrentClip(), Idle);
    Target->HoldActionAtLeast(1.0f);
    Target->TakeDamage(1.0f, Hit, nullptr, nullptr);
    TestEqual(TEXT("a committed action keeps its current clip"), Target->Figure->CurrentClip(), Idle);

    constexpr int32 Impacts = 16;
    const int32 Before = Audio->UnitVoicesByAct.FindRef(ei::unitsound::HIT);
    int32 Reactions = 0;
    for (int32 Index = 0; Index < Impacts; ++Index)
    {
        StartIdle();
        Target->TakeDamage(1.0f, Hit, nullptr, nullptr);
        const auto* Clip = Data->AdbRecord(Row.Template, Target->Figure->CurrentClip());
        if (!Clip || int32(Clip->action()) != ei::unitsound::HIT) continue;
        ++Reactions;
        const int32 MissingBefore = Audio->UnitMissing;
        Target->Figure->TickComponent((Clip->soundFrame + 0.5f) * ei::play::LogicTick, LEVELTICK_All, nullptr);
        Audio->Tick(0.0f);
        TestEqual(TEXT("the authored hit clip resolves its original sample"), Audio->UnitMissing, MissingBefore);
        TestTrue(TEXT("the resolved sample is a hit voice"), Audio->LastUnitSound.Contains(TEXT("\\hit\\")));
    }
    TestEqual(TEXT("every eligible damaging strike starts a hit reaction"), Reactions, Impacts);
    TestEqual(TEXT("every eligible damaging strike reaches a hit voice cue"),
        Audio->UnitVoicesByAct.FindRef(ei::unitsound::HIT) - Before, Impacts);

    // PAR-6cd23eb: 553ac0 has no chance roll for a creature either; a standing spider reacts to every damaging strike
    // outside the arena (before: Godot's 50 % roll, about half of them).
    FEIUnitSpawn Beast;
    FEIUnitStats BeastStats;
    for (const TCHAR* Name : {TEXT("spiderf10"), TEXT("spiderf13"), TEXT("spiderf14"), TEXT("spiderf15")})
    {
        BeastStats = Data->UnitStats(Name);
        if (BeastStats.bFound && BeastStats.Figure.Equals(TEXT("unmosp"), ESearchCase::IgnoreCase)) {Beast.Prototype = Name;break;}
    }
    if (!TestFalse(TEXT("a stock spider prototype"), Beast.Prototype.IsEmpty())) return false;
    Beast.Template = BeastStats.Figure;
    Beast.Complexion = BeastStats.Complexion;
    Beast.Side = 2;
    Beast.Location.X = 600.0;
    auto* Spider = AEIPlayGameMode::SpawnUnitIn(World, Beast, false);
    if (!TestTrue(TEXT("a standing spider with its figure"), Spider && Spider->Figure && !Spider->Stats.bCharacter)) return false;
    Spider->HP = 1000.0f;
    const FString SpiderIdle = Spider->Figure->CurrentClip();
    int32 BeastReactions = 0;
    for (int32 Index = 0; Index < Impacts; ++Index)
    {
        Spider->HoldActionAtMost(0.0f);
        Spider->Figure->Play(SpiderIdle, 1.0f, 0.0f, true);
        Spider->TakeDamage(1.0f, Hit, nullptr, nullptr);
        const auto* Clip = Data->AdbRecord(Beast.Template, Spider->Figure->CurrentClip());
        BeastReactions += Clip && int32(Clip->action()) == ei::unitsound::HIT ? 1 : 0;
    }
    TestEqual(TEXT("a creature reacts to every damaging strike (before: about half)"), BeastReactions, Impacts);
    return !HasAnyErrors();
}

#endif
