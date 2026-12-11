#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/DamageEvents.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-650 / PAR-320ca30, owner Q-178 (B): game.exe's UnitStats::Recompute (0x524560) sizes a keyed unit's maximum health
// and stamina from its experience after each landed hit and each regeneration tick that changed a pool. A named map
// unit with an npcs row (Merc1 "Human Mercenary Warrior", the Hadagan mercs, Nalo) holds the row's experience, so its
// 20 HP grow to the curve (about 49) at the first hit; the port kept the prototype's 20 until it was hired. Named
// units without a row keep the prototype's health (a deliberate difference: game.exe drops them to 1).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINamedNpcPoolsTest, "CursedLands.Campaign.Units.NamedNpcRowSizedFromExperience",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINamedNpcPoolsTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				auto* Candidate = UEIGameDataSubsystem::Get(Existing);
				if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
				{
					Game = Existing->GetGameInstance();
					Data = Candidate;
					break;
				}
			}
	if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
	const ei::Database& Db = *Data->Game().db;

	// Merc1's prototype (an npcs row), and a prototype without one.
	const FString Merc = TEXT("Human Mercenary Warrior");
	const FEIUnitStats MercStats = Data->UnitStats(Merc, false);
	if (!TestTrue(TEXT("Merc1's prototype has an npcs row"), MercStats.bFound && MercStats.bNpcRow)) return false;
	const ei::DbRow* MercRow = Db.find("npcs", TCHAR_TO_UTF8(*Merc));
	if (!TestNotNull(TEXT("its row"), MercRow)) return false;
	TestEqual(TEXT("its strength is the row's (before: HP / 3)"), MercStats.Str, ei::Database::number(*MercRow, "str", 25.0f));
	TestEqual(TEXT("its intelligence is the row's (before: 25)"), MercStats.Intel, ei::Database::number(*MercRow, "int", 20.0f));
	TestTrue(TEXT("it holds the row's experience"), MercStats.TotalExperience > 0.0f);
	FString Rowless;
	for (const ei::DbRow& Proto : Db.table("monster_prototypes"))
	{
		const std::string Name = ei::Database::text(Proto, "name");
		if (!Name.empty() && !Db.find("npcs", Name) && Data->UnitStats(UTF8_TO_TCHAR(Name.c_str()), false).MaxHP > 5.0f)
		{
			Rowless = UTF8_TO_TCHAR(Name.c_str());
			break;
		}
	}
	if (!TestFalse(TEXT("a prototype without an npcs row"), Rowless.IsEmpty())) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	int32 Slot = 0;
	const auto Spawn = [&](const FString& Prototype, int32 Nid)
	{
		const FEIUnitStats S = Data->UnitStats(Prototype, false);
		FEIUnitSpawn Row;
		Row.Prototype = Prototype;
		Row.Name = TEXT("named");
		Row.Template = S.Figure;
		Row.Texture = TEXT("default0");
		Row.Complexion = S.Complexion;
		Row.Side = 1;
		Row.Nid = Nid;
		Row.Location.X += 2000.0f * float(Slot++);
		return AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	};
	AEIUnit* Named = Spawn(Merc, 1000059184);  // Merc1's text key
	AEIUnit* Plain = Spawn(Merc, 4242);
	AEIUnit* NamedRowless = Spawn(Rowless, 1000054752);
	AEIUnit* Resting = Spawn(Merc, 1000059185);
	if (!TestTrue(TEXT("the units"), Named && Plain && NamedRowless && Resting)) return false;
	const float ProtoHp = MercStats.MaxHP;
	const float Curve = ei::play::experiencePool(Named->TotalExperience, Named->Stats.Str, Named->Stats.HealthPerk);
	const float ManaCurve = ei::play::experiencePool(Named->TotalExperience, Named->Stats.Dex, Named->Stats.ManaPerk, true);
	TestTrue(FString::Printf(TEXT("the curve (%.2f) is above the prototype's %.0f"), Curve, ProtoHp), Curve > ProtoHp + 1.0f);
	TestTrue(TEXT("only the named unit with a row is sized from experience"),
		Named->bKeyedPools && !Plain->bKeyedPools && !NamedRowless->bKeyedPools);
	TestEqual(TEXT("it starts with the prototype's health (0x5136d0)"), Named->Stats.MaxHP, ProtoHp);

	// AUD-f0e3349: a named unit holding a weapon strikes with it, not with its prototype's damage.
	for (AEIUnit* U : {Named, Plain})
	{
		U->Stats.DamageMin = 0.25f;
		U->Stats.DamageMax = 0.3f;
	}
	FString Held;
	for (const ei::DbRow& Row : Db.table("weapons"))
		if (ei::Database::text(Row, "type") == "sword" && ei::Database::number(Row, "min_damage", 0.0f) > 1.0f)
		{
			Held = FString(UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str())) + TEXT(".steel");
			break;
		}
	for (AEIUnit* U : {Named, Plain}) U->SpawnRecord.Weapons = {Held};
	float SwordMin = 0.0f, SwordMax = 0.0f, SwordTypes[7];
	if (!TestTrue(TEXT("a steel sword's damage"), ei::play::heldItemDamage(Db, TCHAR_TO_UTF8(*Held), SwordMin, SwordMax, SwordTypes) && SwordMin > 1.0f)) return false;
	float Low = 0.0f, High = 0.0f;
	TArray<float> Types;
	Named->BlowDamageRange(Low, High, Types);
	TestEqual(TEXT("a named unit strikes with its sword (before: 0.25)"), Low, SwordMin);
	TestEqual(TEXT("up to its maximum"), High, SwordMax);
	Plain->BlowDamageRange(Low, High, Types);
	TestEqual(TEXT("an unnamed one with its prototype's damage"), Low, 0.25f);

	// A landed hit: the maximum grows to the curve; the unit keeps its health's fraction (each part its own).
	Named->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
	const float Hurt = Named->HP;
	TestTrue(FString::Printf(TEXT("after a hit the maximum is the curve (%.2f, before: %.0f)"), Named->Stats.MaxHP, ProtoHp),
		FMath::IsNearlyEqual(Named->Stats.MaxHP, Curve, 0.05f));
	TestTrue(FString::Printf(TEXT("it lives, wounded (%.2f of %.2f)"), Hurt, Named->Stats.MaxHP), Hurt > 0.0f && Hurt < Named->Stats.MaxHP && Named->IsAlive());
	TestTrue(TEXT("its stamina maximum follows its curve"), FMath::IsNearlyEqual(Named->Stats.MaxMana, ManaCurve, 0.05f));
	// It regenerates toward the new maximum.
	for (int32 I = 0; I < 400; ++I) Named->RegenPulse(ei::play::RegenSeconds);
	TestTrue(FString::Printf(TEXT("it regenerates past the prototype's health (%.2f)"), Named->HP), Named->HP > ProtoHp);

	// The others keep the prototype's health.
	Plain->TakeDamage(5.0f, FDamageEvent(), nullptr, nullptr);
	TestEqual(TEXT("an unnamed unit keeps the prototype's maximum"), Plain->Stats.MaxHP, ProtoHp);
	const float RowlessMax = NamedRowless->Stats.MaxHP;
	NamedRowless->TakeDamage(1.0f, FDamageEvent(), nullptr, nullptr);
	TestEqual(TEXT("a named unit without a row keeps its prototype's maximum (owner Q-178 B: not 1)"), NamedRowless->Stats.MaxHP, RowlessMax);
	TestEqual(TEXT("neither was resized"), Plain->KeyedResizes + NamedRowless->KeyedResizes, 0);

	// An untouched named unit at full pools: a regeneration tick changes nothing, so nothing is resized.
	Resting->RegenPulse(ei::play::RegenSeconds);
	TestEqual(TEXT("a full unit's tick resizes nothing"), Resting->KeyedResizes, 0);
	TestEqual(TEXT("it keeps the prototype's health"), Resting->Stats.MaxHP, ProtoHp);
	if (Resting->Stats.MaxMana > 1.0f)
	{
		// Stamina spent: the tick that regenerates it recomputes the pools.
		Resting->Mana = 0.0f;
		Resting->RegenPulse(ei::play::RegenSeconds);
		TestEqual(TEXT("a tick that regenerated resizes"), Resting->KeyedResizes, 1);
		TestTrue(TEXT("and the maximum is the curve"), FMath::IsNearlyEqual(Resting->Stats.MaxHP, Curve, 0.05f));
	}
	return !HasAnyErrors();
}
#endif
