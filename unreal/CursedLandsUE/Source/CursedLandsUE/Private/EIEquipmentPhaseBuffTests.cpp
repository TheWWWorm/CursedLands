#if WITH_DEV_AUTOMATION_TESTS
// AUD-044e0d8: Godot runs an item's constant enchantment after the units' effect countdown (world.gd: units, then
// session._ic_spells; unit.gd _tick_effects), so a new automatic copy keeps its full counter through that tick. The
// port casts it in the unit's actor tick, before the spell subsystem's countdown of the same frame, which took a tick
// from it at once. A manual cast is unchanged, and so is a constant cast in a frame whose countdown does not follow.
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEquipmentPhaseBuffTest, "CursedLands.Campaign.Spells.EquipmentPhaseKeepsFullCounter",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIEquipmentPhaseBuffTest::RunTest(const FString& Parameters)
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
	if (!TestTrue(TEXT("open campaign data"), Game && Data)) return false;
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
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestNotNull(TEXT("spell subsystem"), Spells)) return false;
	FEIUnitSpawn Spawn;
	Spawn.Prototype = TEXT("Human Hero");
	Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
	Spawn.Texture = TEXT("default0");
	ei::spells::Spell Haste;
	Haste.code = "speed";
	Haste.effect = 3;
	Haste.duration = 5;
	// One cast and one 55 ms frame of the subsystem, the countdown due in it or not.
	const auto Run = [&](bool bConstant, float Frame) -> int32
	{
		Spawn.Location.X += 1000.0;
		AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
		if (!Unit) return -1;
		Spells->BuffClock = ei::play::LogicTick - Frame + 0.0001f;  // the clock crosses the tick in this frame
		World->DeltaTimeSeconds = Frame;
		{
			TGuardValue<bool> Auto(Spells->bAutoHeal, bConstant);
			Spells->ApplyBuff(Haste, Unit);
		}
		Spells->Tick(Frame);
		const auto It = Unit->Buffs.find("speed");
		return It == Unit->Buffs.end() ? 0 : It->second.ticks;
	};
	TestEqual(TEXT("a manual cast loses its first tick to the frame's countdown, as before"), Run(false, 0.055f), 4);
	TestEqual(TEXT("an item's constant cast keeps its full counter through that countdown (before: 4)"), Run(true, 0.055f), 5);
	TestEqual(TEXT("one copy was given the tick back"), Spells->EquipmentPhaseTicks, 1);
	// A short frame whose countdown is not due: nothing to give back, nothing counted down.
	Spawn.Location.X += 1000.0;
	if (AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true))
	{
		Spells->BuffClock = 0.0f;
		World->DeltaTimeSeconds = 0.016f;
		{
			TGuardValue<bool> Auto(Spells->bAutoHeal, true);
			Spells->ApplyBuff(Haste, Unit);
		}
		Spells->Tick(0.016f);
		const auto It = Unit->Buffs.find("speed");
		TestEqual(TEXT("a constant cast in a frame without the countdown keeps the authored 5"), It == Unit->Buffs.end() ? 0 : It->second.ticks, 5);
	}
	return !HasAnyErrors();
}
#endif
