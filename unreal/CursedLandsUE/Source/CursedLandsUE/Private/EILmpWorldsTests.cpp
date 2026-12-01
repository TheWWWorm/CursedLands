#if WITH_DEV_AUTOMATION_TESTS
// AUD-039769e: LmpTravel holds the base and the quest at once. A second zone is built headless beside the
// player's world, steps on its own (its units' logic advances), never takes the player's screen, controller,
// travel or world, and is released cleanly.
#include "EIGameData.h"
#include "EILmpWorlds.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpSubWorldLifecycleTest, "CursedLands.Coop.Lmp.SubWorldLifecycle",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpSubWorldLifecycleTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	UWorld* Player = Game->GetWorld();
	const int32 Contexts = GEngine->GetWorldContexts().Num();
	const AEIPlayGameMode* PlayerMode = Player ? Player->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	const FString PlayerZone = PlayerMode ? PlayerMode->CurrentZone : FString();
	const int32 PlayerUnits = PlayerMode ? PlayerMode->Units.Num() : 0;

	FString Error;
	UWorld* Sub = EILmpWorlds::Create(*Game, TEXT("gz1g"), Error);
	if (!TestNotNull(*FString::Printf(TEXT("held zone built (%s)"), *Error), Sub)) return false;
	TWeakObjectPtr<UWorld> Weak(Sub);
	ON_SCOPE_EXIT { EILmpWorlds::Release(Sub); };
	AEIPlayGameMode* Mode = EILmpWorlds::ModeOf(Sub);
	TestTrue(TEXT("a held world"), EILmpWorlds::IsSubWorld(Sub) && !EILmpWorlds::IsSubWorld(Player));
	TestTrue(TEXT("its own context, after the player's"), GEngine->GetWorldContexts().Num() == Contexts + 1
		&& GEngine->GetWorldContexts().Last().World() == Sub);
	TestTrue(TEXT("the player's world is still the game's"), Game->GetWorld() == Player);
	TestTrue(TEXT("the engine does not tick it"), !Sub->ShouldTick());
	TestTrue(TEXT("no local player, viewport or audio"), !Sub->GetFirstPlayerController() && !Sub->GetGameViewport()
		&& !Sub->bAllowAudioPlayback);
	if (!TestNotNull(TEXT("its campaign authority"), Mode)) return false;
	TestEqual(TEXT("its zone"), Mode->CurrentZone, FString(TEXT("gz1g")));
	TestNotNull(TEXT("its map"), Mode->Map.Get());
	TestTrue(*FString::Printf(TEXT("its units (%d)"), Mode->Units.Num()), Mode->Units.Num() > 0);
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Mode);
	const ei::Mob* Mob = Mode->Map ? Mode->Map->MobData() : nullptr;
	TestTrue(*FString::Printf(TEXT("its level script (%d bytes)"), Mob ? int32(Mob->scriptText.size()) : -1), Mob && !Mob->scriptText.empty());
	if (!Mode->Map || Mode->Units.IsEmpty()) return false;
	TestFalse(TEXT("the mode itself never began play (no autosave, travel or screens)"), Mode->HasActorBegunPlay());

	int64 Before = -1;
	for (const AEIUnit* U : Mode->Units)
		if (U) Before = FMath::Max(Before, U->LastNotedStep());
	for (int32 I = 0; I < 120; ++I) EILmpWorlds::Step(*Sub, ei::play::LogicTick);
	int64 After = -1;
	for (const AEIUnit* U : Mode->Units)
		if (U) After = FMath::Max(After, U->LastNotedStep());
	TestTrue(*FString::Printf(TEXT("its units' logic steps (%lld -> %lld)"), Before, After), After > Before && After > 0);
	TestTrue(TEXT("its clock advanced"), Sub->GetTimeSeconds() > 1.0);
	TestTrue(TEXT("its script started on its own ticks"), Script && Script->HasStarted());
	TestTrue(TEXT("no travel on it"), GEngine->GetWorldContextFromWorld(Sub) && GEngine->GetWorldContextFromWorld(Sub)->TravelURL.IsEmpty());

	// The player's world is as it was.
	TestTrue(TEXT("the player's zone and units"), !PlayerMode || (PlayerMode->CurrentZone == PlayerZone && PlayerMode->Units.Num() == PlayerUnits));
	TestTrue(TEXT("no unit of the held zone in the player's"), !PlayerMode || !PlayerMode->Units.ContainsByPredicate(
		[Sub](const AEIUnit* U) { return U && U->GetWorld() == Sub; }));

	EILmpWorlds::Release(Sub);
	TestTrue(TEXT("released"), Sub == nullptr && GEngine->GetWorldContexts().Num() == Contexts);
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("collected"), Weak.IsValid());
	TestTrue(TEXT("the player's world is still the game's"), Game->GetWorld() == Player);
	return true;
}
#endif
