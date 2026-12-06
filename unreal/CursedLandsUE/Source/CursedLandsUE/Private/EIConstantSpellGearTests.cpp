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
#endif
