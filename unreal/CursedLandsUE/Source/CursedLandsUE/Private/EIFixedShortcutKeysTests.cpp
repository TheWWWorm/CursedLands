#if WITH_DEV_AUTOMATION_TESTS
// AUD-63000ed: Inventory on B, Journal on J and Side Quests on G are fixed shortcuts outside the remappable actions,
// so a remapped action on one of those keys ran together with the shortcut. As game.gd, a key a remapped action
// took is that action's alone, on both seats: FieldFixedKeys (the guest's bindings) leaves it out and the host's
// mapping context drops the shortcut's mapping.
#include "EICamp.h"
#include "EICampScreen.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EnhancedActionKeyMapping.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFixedShortcutKeysTest, "CursedLands.Campaign.Keys.RemappedKeyLeavesFixedShortcut",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFixedShortcutKeysTest::RunTest(const FString& Parameters)
{
	AEIPlayerController* PC = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* World = Context.World(); World && World->IsGameWorld())
				if ((PC = Cast<AEIPlayerController>(World->GetFirstPlayerController())) != nullptr) break;
	if (!TestNotNull(TEXT("the host's player controller"), PC)) return false;
	const ei::options::KeyMap Before = EIOptions::Keys();
	ON_SCOPE_EXIT {EIOptions::Commit(EIOptions::Values(), &Before); PC->ApplyKeyBindings();};
	const auto MappedTo = [PC](const FKey& Key)
	{
		TArray<FString> Out;
		if (const UInputMappingContext* Context = PC->MappingContext())
			for (const FEnhancedActionKeyMapping& M : Context->GetMappings())
				if (M.Key == Key && M.Action) Out.Add(M.Action->GetName());
		return Out;
	};
	TestEqual(TEXT("B opens the inventory by default"), AEIPlayerController::FieldFixedKeys(TEXT("inventory")), TArray<FKey>{EKeys::B});
	TestTrue(TEXT("and the host maps it"), MappedTo(EKeys::B).Contains(TEXT("IA_Inventory")));
	TestTrue(TEXT("B closes the camp by default"), SEICampScreen::ClosesOn(EKeys::B));

	ei::options::KeyMap Map = EIOptions::Keys();
	const bool bClassic = AEIPlayerController::ClassicKeyLayout();
	Map[ei::options::layoutAction("spell1", bClassic)] = {"B"};
	Map[ei::options::layoutAction("w_text1", bClassic)] = {"J"};
	Map[ei::options::layoutAction("w_text2", bClassic)] = {"G"};
	if (!TestTrue(TEXT("remap three actions onto B, J and G"), EIOptions::Commit(EIOptions::Values(), &Map))) return false;
	PC->ApplyKeyBindings();
	TestTrue(TEXT("a guest binds no shortcut on B (before: B)"), AEIPlayerController::FieldFixedKeys(TEXT("inventory")).IsEmpty());
	TestTrue(TEXT("nor on J"), AEIPlayerController::FieldFixedKeys(TEXT("journal")).IsEmpty());
	TestTrue(TEXT("nor on G"), AEIPlayerController::FieldFixedKeys(TEXT("side_quests")).IsEmpty());
	// PAR-429098b: the camp screen applies the same rule to its B.
	TestFalse(TEXT("B given to a spell leaves the camp open (before: it closed it)"), SEICampScreen::ClosesOn(EKeys::B));
	TestTrue(TEXT("Esc still closes it"), SEICampScreen::ClosesOn(EKeys::Escape));
	TestEqual(TEXT("the host's B is the spell's alone (before: the inventory too)"), MappedTo(EKeys::B), TArray<FString>{TEXT("IA_Spell1")});
	TestFalse(TEXT("the host's J opens no journal"), MappedTo(EKeys::J).Contains(TEXT("IA_Journal")));
	TestFalse(TEXT("the host's G opens no side quests"), MappedTo(EKeys::G).Contains(TEXT("IA_SideQuests")));
	TestEqual(TEXT("PgUp still turns the journal's pages"), AEIPlayerController::FieldFixedKeys(TEXT("journal_up")), TArray<FKey>{EKeys::PageUp});

	EIOptions::Commit(EIOptions::Values(), &Before);
	PC->ApplyKeyBindings();
	TestEqual(TEXT("restored, B is the inventory's again"), AEIPlayerController::FieldFixedKeys(TEXT("inventory")), TArray<FKey>{EKeys::B});
	TestTrue(TEXT("on the host too"), MappedTo(EKeys::B).Contains(TEXT("IA_Inventory")));
	TestTrue(TEXT("and B closes the camp again"), SEICampScreen::ClosesOn(EKeys::B));
	return !HasAnyErrors();
}
#endif
