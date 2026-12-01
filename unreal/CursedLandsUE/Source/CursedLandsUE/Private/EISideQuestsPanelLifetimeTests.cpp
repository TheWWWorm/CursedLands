#if WITH_DEV_AUTOMATION_TESTS
// AUD-f0420a9: the village offers' panel was made and attached to the game viewport by the field's first "is it up"
// query in every world, and a new world's panel replaced the old pointer without taking the old widget off the
// viewport, so each trip left one attached. Queries now use Find, and another world's or a gone world's panel leaves
// the viewport.
#include "EISideQuestsPanel.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UWorld* MakeWorld()
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!World) return nullptr;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	if (GI) World->SetGameInstance(GI);
	return World;
}
void EndWorld(UWorld*& World)
{
	if (!World) return;
	World->DestroyWorld(false);
	GEngine->DestroyWorldContext(World);
	World = nullptr;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISideQuestsPanelLifetimeTest, "CursedLands.Campaign.SideQuests.PanelLeavesWithItsWorld",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISideQuestsPanelLifetimeTest::RunTest(const FString& Parameters)
{
	if (!GEngine || !GEngine->GameViewport)
	{
		AddInfo(TEXT("no game viewport here: the panel is never made"));
		return true;
	}
	UWorld* A = MakeWorld();
	UWorld* B = MakeWorld();
	ON_SCOPE_EXIT { EndWorld(A); EndWorld(B); };
	if (!TestTrue(TEXT("two worlds"), A && B)) return false;
	TestNull(TEXT("a query makes no panel"), EISideQuests::Find(A));
	SEISideQuests* InA = EISideQuests::Panel(A);
	if (!TestNotNull(TEXT("world A's panel"), InA)) return false;
	const TWeakPtr<SWidget> Old = InA->AsShared();
	TestTrue(TEXT("on the viewport"), Old.Pin()->GetParentWidget().IsValid());
	TestNull(TEXT("world B has none yet"), EISideQuests::Find(B));
	SEISideQuests* InB = EISideQuests::Panel(B);
	TestTrue(TEXT("world B's own panel"), InB && InB != InA);
	const TSharedPtr<SWidget> Left = Old.Pin();
	TestTrue(TEXT("world A's panel left the viewport (before: still attached)"), !Left.IsValid() || !Left->GetParentWidget().IsValid());
	const TWeakPtr<SWidget> Current = InB->AsShared();
	EndWorld(B);
	const TSharedPtr<SWidget> After = Current.Pin();
	TestTrue(TEXT("a gone world's panel leaves too"), !After.IsValid() || !After->GetParentWidget().IsValid());
	return !HasAnyErrors();
}
#endif
