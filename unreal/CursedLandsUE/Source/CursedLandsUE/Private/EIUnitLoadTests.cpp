#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-a21dc30: a unit's load is game.exe's CUnit total (0x5307b0, read by the stat refresh 0x524560 against the
// capacity for running): its 4 weapon, 4 belt, 8 spell and 7 armour slots, each item's weight once. A belt stack's
// count (item +0x48) is never read, and every spell is a spell container in a spell slot. Ours multiplied a belt stack
// by its count and left the spells out, so five potions in one slot weighed five and a caster's scrolls nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnitLoadTest, "CursedLands.Campaign.Items.LoadCountsSlotsOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIUnitLoadTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
			{
				GI = Context.World()->GetGameInstance();
				Db = Data->Game().db.get();
				break;
			}
	if (!TestTrue(TEXT("base campaign data"), GI && Db)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	const float Potion = ei::play::itemWeight(*Db, "tiny potion 2");
	const float Container = ei::play::itemWeight(*Db, "spell container");
	if (!TestTrue(TEXT("stock weights"), Potion > 0.0f && Container > 0.0f)) return false;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
	AEIUnit* Monster = World->SpawnActor<AEIUnit>(FVector(500, 0, 200), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("units"), Hero && Monster)) return false;

	Hero->bPlayerUnit = true;
	Hero->QuickItems = {TEXT("tiny potion 2 [5]")};
	Hero->RefreshLoad();
	TestEqual(TEXT("five potions in one belt slot weigh one potion (before: five)"), Hero->Stats.Load, Potion);
	Hero->Spells = {TEXT("fireball"), TEXT("lightning")};
	Hero->RefreshLoad();
	TestEqual(TEXT("each spell adds its spell container"), Hero->Stats.Load, Potion + 2.0f * Container);
	Hero->Spells.Reset();
	Hero->Stats.ProtoSpells = {TEXT("healing")};
	Hero->RefreshLoad();
	TestEqual(TEXT("a party unit holds its own spells, not its prototype's"), Hero->Stats.Load, Potion);

	Monster->Stats.ProtoSpells = {TEXT("fireball"), TEXT("acid_ray"), TEXT("healing")};
	Monster->RefreshLoad();
	TestEqual(TEXT("a monster holds its prototype's spells"), Monster->Stats.Load, 3.0f * Container);
	return !HasAnyErrors();
}
#endif
