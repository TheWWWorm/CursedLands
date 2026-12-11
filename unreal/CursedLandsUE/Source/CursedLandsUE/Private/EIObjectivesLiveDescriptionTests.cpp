#if WITH_DEV_AUTOMATION_TESTS
// AUD-d866fb5: with the objectives page open on a co-op guest, the host's quest updates reached the parent row at once
// but the selected description only on reselection: q0g's row read completed while its description had no completed
// label. The description now follows its objectives' states while the page is open.
#include "Algo/Reverse.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EIZoneObjectives.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectivesLiveDescriptionTest, "CursedLands.UI.ObjectivesDescriptionFollowsQuestStates",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIObjectivesLiveDescriptionTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen()) { GI = Context.World()->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance with an open campaign"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	// No level script here: the variables are a guest's, as the host sends them.
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	if (!TestNotNull(TEXT("the seat's script state"), Script)) return false;
	Script->SetGuestVar("q.gz1g.q0g", 1.0f);
	const TSharedRef<SEIZoneObjectives> Page = SNew(SEIZoneObjectives);
	Page->Setup(World);
	Page->Open(SEIZoneObjectives::EMode::Field, TEXT("gz1g"), {}, {}, nullptr);
	ON_SCOPE_EXIT { Page->Close(); };
	const int32 Row = Page->Quests.IndexOfByKey(TEXT("q0g"));
	if (!TestTrue(TEXT("Gipat's first quest is listed"), Row >= 0)) return false;
	Page->SelectRow(Row);
	const auto& Doc = Script->QuestDoc("q0g");
	if (!TestTrue(TEXT("with objectives"), !Doc.objectives.empty())) return false;
	const FString DoneText = FString(UTF8_TO_TCHAR(UEIGameDataSubsystem::Get(World)->Game().text("string obj_completed").c_str())).TrimStartAndEnd();
	const std::string Done = TCHAR_TO_UTF8(*DoneText);
	if (!TestFalse(TEXT("the completed label has a text"), Done.empty())) return false;
	const auto Says = [&Page](const std::string& Label)
	{
		for (const ei::objectives::Line& L : Page->Desc)
			for (const ei::objectives::Run& R : L)
				if (R.text.find(Label) != std::string::npos) return true;
		return false;
	};
	TestFalse(TEXT("nothing completed yet"), Says(Done));
	// The host completes an objective and the quest; the page stays open.
	const int N = Doc.objectives.rbegin()->first;
	Script->SetGuestVar("q.gz1g.q0g." + std::to_string(N), 2.0f);
	Script->SetGuestVar("q.gz1g.q0g", 2.0f);
	Page->Tick(FGeometry(), 0.0, 0.05f);
	TestTrue(TEXT("the description shows the completion at once (before: only after reselecting)"), Says(Done));
	TestEqual(TEXT("the same row stays selected"), Page->Sel, Row);
	return !HasAnyErrors();
}

// PAR-0648c19: a zone's quests are listed by the quest record's order, the latest first (before: by their ids).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectivesStoryOrderTest, "CursedLands.UI.ObjectivesQuestsInStoryOrder",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIObjectivesStoryOrderTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen()) { GI = Context.World()->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance with an open campaign"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	// No level script here: the variables are a guest's, as the host sends them.
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	if (!TestNotNull(TEXT("the seat's script state"), Script)) return false;
	const auto& Db = *UEIGameDataSubsystem::Get(World)->Game().db;
	TArray<FString> Wanted = {TEXT("q0g"), TEXT("q1g"), TEXT("q2g")};
	const auto Order = [&Db](const FString& Quest)
	{
		const ei::DbRow* Row = Db.find("quests", TCHAR_TO_UTF8(*Quest));
		return Row ? ei::Database::number(*Row, "record", 0.0f) : -1.0f;
	};
	if (!TestTrue(TEXT("the story's order is the ids'"), Order(TEXT("q0g")) >= 0.0f && Order(TEXT("q0g")) < Order(TEXT("q1g")) && Order(TEXT("q1g")) < Order(TEXT("q2g")))) return false;
	for (const FString& Quest : Wanted) Script->SetGuestVar("q.gz1g." + std::string(TCHAR_TO_UTF8(*Quest)), 1.0f);
	const TSharedRef<SEIZoneObjectives> Page = SNew(SEIZoneObjectives);
	Page->Setup(World);
	Page->Open(SEIZoneObjectives::EMode::Field, TEXT("gz1g"), {}, {}, nullptr);
	ON_SCOPE_EXIT { Page->Close(); };
	Algo::Reverse(Wanted);
	TestEqual(TEXT("the latest quest first (before: q0g)"), FString::Join(Page->Quests, TEXT(" ")), FString::Join(Wanted, TEXT(" ")));
	return !HasAnyErrors();
}
#endif
