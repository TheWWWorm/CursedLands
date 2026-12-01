#if WITH_DEV_AUTOMATION_TESTS
// AUD-6f14bd8: a quest map's hand-in (z7q1_3, Orc Delta) has no briefings.db row, so the dialog's reward footer stayed
// empty. The original builds the briefing row from the quest map's quest.reg, and so does DialogPanel._reward_lines
// (SideQuests.briefing_row); RewardLines now falls back to it.
#include "EIBriefings.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuestBriefingRewardTest, "CursedLands.Campaign.Briefings.QuestMapRewardLines",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIQuestBriefingRewardTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	UGameInstance* Game = nullptr;
	for (const auto& Context : GEngine->GetWorldContexts())
		if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->Game().db)
		{
			Game = Context.World()->GetGameInstance();
			break;
		}
	if (!TestNotNull(TEXT("open game data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEIBriefingSubsystem* Briefings = World->GetSubsystem<UEIBriefingSubsystem>();
	if (!TestNotNull(TEXT("briefing subsystem"), Briefings)) return false;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	const FString ExpLabel = Data->TextLine(TEXT("string brief_get_exp"));
	const TArray<FString> Lines = Briefings->RewardLines(TEXT("z7q1_3"));
	TestTrue(FString::Printf(TEXT("the Orc Delta hand-in shows its 700 XP (%s; before: no lines)"), *FString::Join(Lines, TEXT(" | "))),
		Lines.Contains(ExpLabel + TEXT(" 700")));
	TestEqual(TEXT("a briefing that exists nowhere shows nothing"), Briefings->RewardLines(TEXT("z7q1_9")).Num(), 0);
	return !HasAnyErrors();
}
#endif
