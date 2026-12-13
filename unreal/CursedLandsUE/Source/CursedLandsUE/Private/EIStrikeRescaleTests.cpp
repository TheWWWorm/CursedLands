#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Engine.h"
#include "EIGameData.h"
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-71015af: the original keeps a unit's next attack time apart from the swing and rescales it when the unit's
// rate changes (UnitServer::RefreshVitals: remaining x old / new, rounded), so a haste or slow cast while a strike
// is pending applies to that strike, not one swing late.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStrikeRescaleTest, "CursedLands.Campaign.Combat.StrikeRescale",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIStrikeRescaleTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("rescale rounds the remaining ticks"), ei::play::rescaledStrikeTicks(40.0f, 15.0f, 30.0f), 20.0f);
    TestEqual(TEXT("rescale rounds half to even"), ei::play::rescaledStrikeTicks(5.0f, 15.0f, 30.0f), 2.0f);
    TestEqual(TEXT("a slow lengthens the wait"), ei::play::rescaledStrikeTicks(10.0f, 20.0f, 10.0f), 20.0f);

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated strike world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Attacker = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnit* Defender = World->SpawnActor<AEIUnit>(FVector(60, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("combat actors"), Attacker && Defender && AI)) return false;
    AI->Possess(Attacker);
    for (AEIUnit* U : {Attacker, Defender})
    {
        U->HP = U->Stats.MaxHP = 1000.0f;
        U->Body.empty = true;
    }
    Attacker->Side = 0;
    Defender->Side = 1;
    Attacker->Stats.Actions = 15.0f;
    Attacker->Stats.TuningActions = 50.0f;  // 50 x 15 / 15 = 50 ticks between strikes
    Attacker->Stats.bArmed = false;

    AI->OrderAttack(Defender);
    constexpr float Step = ei::play::LogicTick;
    for (int32 Tick = 0; Tick < 40 && AI->StrikeCooldown() <= 0.0f; ++Tick)
    {
        static_cast<AActor*>(AI)->Tick(Step);
    }
    const float Before = AI->StrikeCooldown();
    if (!TestTrue(TEXT("a strike started with its 50-tick wait"), Before > 40.0f * Step)) return false;
    for (int32 Tick = 0; Tick < 10; ++Tick) static_cast<AActor*>(AI)->Tick(Step);
    const float Left = AI->StrikeCooldown();
    Attacker->Stats.Actions = 30.0f;  // twice the rate: haste
    static_cast<AActor*>(AI)->Tick(Step);
    TestEqual(TEXT("the pending strike was rescheduled once"), AI->StrikeRescales, 1);
    const float Expected = ei::play::rescaledStrikeTicks(Left / Step, 15.0f, 30.0f) * Step - Step;
    TestTrue(FString::Printf(TEXT("the wait halves (%.3f s left, %.3f s expected)"), AI->StrikeCooldown(), Expected),
        FMath::Abs(AI->StrikeCooldown() - Expected) < 0.5f * Step);
    static_cast<AActor*>(AI)->Tick(Step);
    TestEqual(TEXT("an unchanged rate rescales nothing more"), AI->StrikeRescales, 1);
    return true;
}

// PAR-be8bb69: an imported record's damage factors are copied as 7 bytes over the race's, not as seven floats.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMobImportDamageBytesTest, "CursedLands.Campaign.Combat.ImportedUnitKeepsRaceDamageFactors",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIMobImportDamageBytesTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db) {Data = Open; break;}
	if (!TestNotNull(TEXT("open campaign database"), Data)) return false;
	const ei::Database& Db = *Data->Game().db;
	TArray<int32> Block;
	Block.Init(0, 43);   // every factor 0, as zone4's DragonBlueM14 and the briefing humans have
	Block[1] = 100;      // max HP: a non-empty block (mobImports)
	Block[3] = 100;
	FString Human, Dragon;
	for (const ei::DbRow& Row : Db.table("monster_prototypes"))
	{
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
		const FEIUnitStats Base = Data->UnitStats(Name);
		if (!Base.bFound || Base.DamageTypes.Num() < 7) continue;
		if (Human.IsEmpty() && Base.DamageTypes[2] > 0.99f && Base.DamageTypes[0] == 0.0f) Human = Name;   // crushing 1.0 from the race
		if (Dragon.IsEmpty() && Name.Contains(TEXT("Dragon")) && Base.DamageTypes[0] == 0.0f && FMath::IsNearlyEqual(Base.DamageTypes[1], 1.0f)) Dragon = Name;
	}
	if (!TestFalse(TEXT("a prototype whose race strikes crushing 1.0"), Human.IsEmpty())) return false;
	const FEIUnitStats HumanBase = Data->UnitStats(Human);
	const FEIUnitStats HumanImported = Data->UnitStats(Human, false, nullptr, nullptr, nullptr, nullptr, &Block);
	TestEqual(TEXT("factor 0 is the record's"), HumanImported.DamageTypes[0], 0.0f);
	for (int32 I = 2; I < 7; ++I)
		TestEqual(*FString::Printf(TEXT("%s: factor %d stays the race's (before: the record's 0)"), *Human, I), HumanImported.DamageTypes[I], HumanBase.DamageTypes[I]);
	if (!Dragon.IsEmpty())
	{
		const FEIUnitStats DragonImported = Data->UnitStats(Dragon, false, nullptr, nullptr, nullptr, nullptr, &Block);
		TestEqual(*FString::Printf(TEXT("%s keeps slashing 0.5 (0x3F000000: the race's top byte under three zero bytes; before: 0)"), *Dragon),
			DragonImported.DamageTypes[1], 0.5f);
	}
	else AddInfo(TEXT("no Dragon prototype with race factors [0, 1, 0...] here: the dragon half is not exercised"));
	return !HasAnyErrors();
}

// PAR-131fbc5: a map unit holding a weapon item strikes at that item's own interval, not its prototype's tuning_actions.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHeldWeaponIntervalTest, "CursedLands.Campaign.Combat.HeldWeaponSetsTheStrikeInterval",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIHeldWeaponIntervalTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db) {Data = Open; break;}
	if (!TestNotNull(TEXT("open campaign database"), Data)) return false;
	const ei::Database& Db = *Data->Game().db;
	FString Name; float ItemActions = 0.0f;
	for (const ei::DbRow& Row : Db.table("monster_prototypes"))
	{
		if (int(ei::Database::number(Row, "weapon_type_id", -1)) != 8) continue;
		std::string Item = ei::lower(ei::Database::text(Row, "weapon"));
		if (Item.empty() || Item == "none") continue;
		Item = Item.substr(0, Item.find('@'));
		std::string Base = Item.substr(0, Item.find('|'));
		if (const size_t Dot = Base.rfind('.'); Dot != std::string::npos && Dot > 0) Base = Base.substr(0, Dot);   // heldWeapon's own parse
		const ei::DbRow* Weapon = Db.find("weapons", Base);
		if (!Weapon) continue;
		const float Actions = ei::Database::number(*Weapon, "actions", 30);
		if (FMath::Abs(Actions - ei::Database::number(Row, "tuning_actions", 50)) < 1.0f) continue;
		Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str()); ItemActions = Actions;
		break;
	}
	if (!TestFalse(TEXT("an item-weapon prototype whose weapon has its own interval"), Name.IsEmpty())) return false;
	const FEIUnitStats Stats = Data->UnitStats(Name);
	TestTrue(TEXT("the unit is armed with the item (before: only heroes were)"), Stats.bArmed);
	TestEqual(TEXT("its interval is the item's"), Stats.WeaponActions, ItemActions, 0.001f);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated strike world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Attacker = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
	AEIUnit* Defender = World->SpawnActor<AEIUnit>(FVector(60, 0, 200), FRotator::ZeroRotator, Spawn);
	AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("combat actors"), Attacker && Defender && AI)) return false;
	AI->Possess(Attacker);
	for (AEIUnit* U : {Attacker, Defender}) { U->HP = U->Stats.MaxHP = 1000.0f; U->Body.empty = true; }
	Attacker->Side = 0; Defender->Side = 1;
	Attacker->Stats = Stats;
	Attacker->Stats.Actions = 15.0f;
	Attacker->Stats.TuningActions = 50.0f;     // the old interval would be 50 x 15 / 15 = 50 ticks
	AI->OrderAttack(Defender);
	constexpr float Step = ei::play::LogicTick;
	for (int32 Tick = 0; Tick < 80 && AI->StrikeCooldown() <= 0.0f; ++Tick) static_cast<AActor*>(AI)->Tick(Step);
	if (!TestTrue(TEXT("a strike started"), AI->StrikeCooldown() > 0.0f)) return false;
	const int32 Expected = ei::play::strikeDelayTicks(ItemActions, Attacker->Actions(), true);
	TestTrue(FString::Printf(TEXT("the wait is the item's %d ticks (%.3f s), not the prototype's 50"), Expected, AI->StrikeCooldown()),
		FMath::Abs(AI->StrikeCooldown() - Expected * Step) <= 2.0f * Step);
	return !HasAnyErrors();
}
#endif
