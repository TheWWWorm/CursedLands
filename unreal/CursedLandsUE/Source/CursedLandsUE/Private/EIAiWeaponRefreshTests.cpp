#if WITH_DEV_AUTOMATION_TESTS
// AUD-c872bfe: each combat choice copied the controller's option list and built the whole list again (its prototype
// spells parsed) to refresh the weapon option, and a caster with support spells built every candidate's whole list
// for its heal power. The choice now refreshes the weapon of its built list alone (ei::aiopts::refreshWeapon), and a
// candidate whose controller has a built list gives its power from it. The options and the power stay those of a
// full build, also under a damage buff.
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFormats_spells.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

extern int32 GEIAiOptionBuilds, GEIAiWeaponRefreshes;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAiWeaponRefreshTest, "CursedLands.Campaign.AI.ChoiceRefreshesTheWeaponOnly",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAiWeaponRefreshTest::RunTest(const FString& Parameters)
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
		.CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const ei::Database* Db = UEIGameDataSubsystem::Db(World);
	if (!TestNotNull(TEXT("database"), Db)) return false;
	auto Spawn = [World](const FVector& At, const TArray<FString>& Spells)
	{
		const FTransform T(FRotator::ZeroRotator, At);
		AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
		if (!U || !AI) return (AEIUnitAI*)nullptr;
		U->AutoPossessAI = EAutoPossessAI::Disabled;
		U->FinishSpawning(T);
		U->HP = 50;
		U->Stats.MaxHP = 100;
		U->Stats.DamageMax = 8.0f;
		U->Stats.WeaponTypeId = 8;
		U->Stats.ProtoSpells = Spells;
		AI->Possess(U);
		return AI;
	};
	AEIUnitAI* Healer = Spawn(FVector(0, 0, 100), {TEXT("healing"), TEXT("lightning")});
	AEIUnitAI* Friend = Spawn(FVector(300, 0, 100), {TEXT("lightning")});
	AEIUnitAI* Plain = Spawn(FVector(-300, 0, 100), {});
	if (!TestTrue(TEXT("units"), Healer && Friend && Plain)) return false;

	int32 Builds = GEIAiOptionBuilds;
	TestTrue(TEXT("the healer has spells"), Healer->HasAiSpells());
	TestFalse(TEXT("the healer has a support option"), Healer->AiOpts.b.empty());
	TestTrue(TEXT("the friend has a spell"), Friend->HasAiSpells());
	TestEqual(TEXT("each builds its list once"), GEIAiOptionBuilds, Builds + 2);
	Healer->HasAiSpells();
	Friend->HasAiSpells();
	TestEqual(TEXT("and keeps it"), GEIAiOptionBuilds, Builds + 2);

	// A candidate with a built list: its power from it, no build (before: a full build for every candidate).
	AEIUnit* FriendU = Friend->GetPawn<AEIUnit>();
	AEIUnit* PlainU = Plain->GetPawn<AEIUnit>();
	Builds = GEIAiOptionBuilds;
	int32 Refreshes = GEIAiWeaponRefreshes;
	ei::aiopts::UnitInfo Info;
	Info.weaponTypeId = 8;
	Info.weaponDamage = 8.0f;
	Info.spells = {"lightning"};
	const float Full = ei::aiopts::options(*Db, Info).power;
	for (int32 I = 0; I < 10; ++I) TestEqual(TEXT("the friend's power"), Healer->AiCandidate(FriendU, 0).power, Full);
	TestEqual(TEXT("no full build for a candidate with a list"), GEIAiOptionBuilds, Builds);
	TestEqual(TEXT("ten weapon refreshes"), GEIAiWeaponRefreshes, Refreshes + 10);
	// A Strength-like damage factor: the weapon follows it, as a full build.
	ei::spells::Buff Strong;
	Strong.ticks = 100;
	Strong.dmgMul = 4.0f;
	FriendU->AddBuff("strength", Strong);
	Info.weaponDamage = FMath::Max(1.0f, FriendU->Stats.DamageMax * FriendU->BuffDamageMul());
	TestTrue(TEXT("a buffed weapon"), Info.weaponDamage > 8.0f);
	TestEqual(TEXT("the buffed power, as a full build"), Healer->AiCandidate(FriendU, 0).power, ei::aiopts::options(*Db, Info).power);
	// A candidate with no built list is built in full.
	Builds = GEIAiOptionBuilds;
	Healer->AiCandidate(PlainU, 1);
	TestEqual(TEXT("a candidate without a list builds"), GEIAiOptionBuilds, Builds + 1);
	return !HasAnyErrors();
}
#endif
