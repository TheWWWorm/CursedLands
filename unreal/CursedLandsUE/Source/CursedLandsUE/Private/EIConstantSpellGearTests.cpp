#if WITH_DEV_AUTOMATION_TESTS
// AUD-2f8aba7: every hero converted all its armour and its weapon in hand into a UTF-8 list each 55 ms tick and walked
// it for constant ("ic") enchantments, also with plain gear. Plain gear with no countdown now skips the walk; an
// enchanted item, and a countdown left after an enchanted item was taken off, still walk (the walk clears it).
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

int32 EIUnitConstantGearWalks();

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIConstantSpellGearTest, "CursedLands.Campaign.Spells.PlainGearSkipsConstantSpells",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIConstantSpellGearTest::RunTest(const FString& Parameters)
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
	const FTransform T(FRotator::ZeroRotator, FVector(0.0, 0.0, 100.0));
	AEIUnit* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	Hero->AutoPossessAI = EAutoPossessAI::Disabled;
	Hero->bPlayerUnit = true;
	Hero->FinishSpawning(T);
	Hero->HP = 100;
	Hero->Armors = {TEXT("helm.iron"), TEXT("cuirass.iron")};
	Hero->Weapons = {TEXT("sword.iron"), TEXT("bow.oak|p3{ic}")};  // an enchanted weapon not in hand
	Hero->ConstantCountdowns.clear();

	int32 Walks = EIUnitConstantGearWalks();
	for (int32 I = 0; I < 20; ++I) Hero->ConstantSpells();
	TestEqual(TEXT("plain gear in hand: no walk (before: one a tick)"), EIUnitConstantGearWalks(), Walks);
	TestTrue(TEXT("and no countdowns"), Hero->ConstantCountdowns.empty());

	// An enchanted helm walks each tick.
	Hero->Armors[0] = TEXT("helm.iron|p3{ic}");
	Walks = EIUnitConstantGearWalks();
	for (int32 I = 0; I < 3; ++I) Hero->ConstantSpells();
	TestEqual(TEXT("an enchanted item walks"), EIUnitConstantGearWalks(), Walks + 3);

	// Taken off with a countdown left: one more walk clears it, then plain gear skips again.
	Hero->Armors[0] = TEXT("helm.iron");
	Hero->ConstantCountdowns["helm.iron|p3{ic}#0"] = 5;
	Walks = EIUnitConstantGearWalks();
	Hero->ConstantSpells();
	TestEqual(TEXT("a countdown left walks once"), EIUnitConstantGearWalks(), Walks + 1);
	TestTrue(TEXT("which clears it"), Hero->ConstantCountdowns.empty());
	Hero->ConstantSpells();
	TestEqual(TEXT("then plain gear skips"), EIUnitConstantGearWalks(), Walks + 1);

	// The weapon in hand counts.
	Hero->Weapons.Swap(0, 1);
	Hero->ConstantSpells();
	TestEqual(TEXT("an enchanted weapon in hand walks"), EIUnitConstantGearWalks(), Walks + 2);
	return !HasAnyErrors();
}

// PAR-6aabdf2: a belt item with a constant ("ic") spell casts it on its countdown while it has charge, as armour does
// (CUnit::CollectItems 0x5316f0 lists the 4 quick items for RefreshItemSpells 0x5528f0). Before, the belt was never
// walked: a constant healing wand on a hurt hero's belt did nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBeltConstantSpellTest, "CursedLands.Campaign.Spells.BeltConstantSpellCasts",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBeltConstantSpellTest::RunTest(const FString& Parameters)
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
	const FTransform T(FRotator::ZeroRotator, FVector(0.0, 0.0, 100.0));
	AEIUnit* Hero = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("hero"), Hero)) return false;
	Hero->AutoPossessAI = EAutoPossessAI::Disabled;
	Hero->bPlayerUnit = true;
	Hero->FinishSpawning(T);
	Hero->Stats.MaxHP = 200.0f;
	Hero->HP = 100.0f;  // hurt: a healing constant spell fires
	Hero->Armors = {TEXT("helm.iron")};
	Hero->Weapons = {TEXT("sword.iron")};
	const FString Wand = TEXT("wand 1.malachite|healing{ic}");
	Hero->QuickItems = {TEXT("tiny potion 1"), Wand};
	Hero->ConstantCountdowns.clear();
	const int32 Before = Hero->ConstantSpellCasts;
	Hero->ConstantSpells();
	TestEqual(TEXT("the belt wand's constant healing is cast (before: never)"), Hero->ConstantSpellCasts, Before + 1);
	TestTrue(FString::Printf(TEXT("its charge is paid from the belt slot (%s)"), *Hero->QuickItems[1]), Hero->QuickItems[1] != Wand && Hero->QuickItems[1].StartsWith(Wand));
	TestEqual(TEXT("the potion beside it is untouched"), Hero->QuickItems[0], FString(TEXT("tiny potion 1")));
	TestTrue(TEXT("a countdown runs for the wand"), Hero->ConstantCountdowns.size() == 1);
	// On its countdown: the next tick casts nothing.
	Hero->HP = 100.0f;
	Hero->ConstantSpells();
	TestEqual(TEXT("not again until its countdown ends"), Hero->ConstantSpellCasts, Before + 1);

	// AUD-2e2809b: taking off the armour before it keeps the wand's countdown. Before, the countdown went by the item's
	// place in the gear, so the wand paid for another cast.
	Hero->Armors.Reset();
	Hero->ConstantSpells();
	TestEqual(TEXT("not for a helm taken off either"), Hero->ConstantSpellCasts, Before + 1);

	// AUD-497e4c3: a wound smaller than the point the panel shows does not spend the heal.
	Hero->ConstantCountdowns.clear();
	Hero->QuickItems = {TEXT("tiny potion 1"), Wand};
	Hero->Stats.MaxHP = 100.4f;
	Hero->HP = 100.1f;
	Hero->ConstantSpells();
	TestEqual(TEXT("100.1 of 100.4 is shown as full: no heal (before: cast)"), Hero->ConstantSpellCasts, Before + 1);
	TestEqual(TEXT("and its charge is kept"), Hero->QuickItems[1], Wand);
	Hero->HP = 98.9f;
	Hero->ConstantSpells();
	TestEqual(TEXT("98.9 of 100.4 is hurt"), Hero->ConstantSpellCasts, Before + 2);

	// ACC-4c60a5c: a unit that is no party member casts its gear's spells too.
	AEIUnit* Npc = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), T, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!TestNotNull(TEXT("another unit"), Npc)) return false;
	Npc->AutoPossessAI = EAutoPossessAI::Disabled;
	Npc->bPlayerUnit = false;
	Npc->FinishSpawning(T);
	Npc->Stats.MaxHP = 200.0f;
	Npc->HP = 100.0f;
	Npc->Armors = {TEXT("helm.iron")};
	Npc->Weapons = {TEXT("sword.iron")};
	Npc->QuickItems = {TEXT("tiny potion 1"), Wand};
	Npc->ConstantCountdowns.clear();
	Npc->ConstantSpells();
	TestEqual(TEXT("its belt wand heals it (before: only the party's)"), Npc->ConstantSpellCasts, 1);
	TestTrue(TEXT("and pays for it"), Npc->QuickItems[1] != Wand && Npc->QuickItems[1].StartsWith(Wand));
	return !HasAnyErrors();
}
#endif
