#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-0353595 (unit.gd talk_ready: _talk_command Stop or Rest with nothing posted): a village NPC standing
// still in a fight or a loot passed the talk admission, which ruled out only orders, casts and flight. The field cursor,
// the host's click and a guest's click all ask UEIBriefingSubsystem::VillageTalkReady.
#include "EIBriefings.h"
#include "EISideQuestsPanel.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVillageTalkReadyTest, "CursedLands.Campaign.Village.TalkReadyStates",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVillageTalkReadyTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    AEIUnit* Npc = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("NPC"), Npc)) return false;
    Npc->HP = Npc->Stats.MaxHP = 50.0f;
    AEIUnitAI* AI = Cast<AEIUnitAI>(Npc->GetController());
    if (!AI)
    {
        AI = World->SpawnActor<AEIUnitAI>();
        if (AI) AI->Possess(Npc);
    }
    if (!TestTrue(TEXT("the NPC has its AI"), AI && Npc->GetController() == AI)) return false;
    using S = AEIUnitAI::EState;
    const auto Ready = [&](S State, bool bBlow = false)
    {
        AI->State = State;
        AI->bBlowCommitted = bBlow;
        return UEIBriefingSubsystem::VillageTalkReady(Npc);
    };
    TestTrue(TEXT("Stop: an idle NPC talks"), Ready(S::Idle));
    TestTrue(TEXT("a glance round is no command"), Ready(S::Glancing));
    TestFalse(TEXT("a standing fighter does not talk"), Ready(S::Fighting));
    TestFalse(TEXT("a standing looter does not talk"), Ready(S::Looting));
    TestFalse(TEXT("an order under way"), Ready(S::Ordered));
    TestFalse(TEXT("a cast under way"), Ready(S::Casting));
    TestFalse(TEXT("a flight under way"), Ready(S::Fleeing));
    TestFalse(TEXT("a blow on its way (posted action)"), Ready(S::Idle, true));
    AI->State = S::Idle;
    AI->bBlowCommitted = false;
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISideQuestAcceptClipTest, "CursedLands.Campaign.Village.SideQuestAcceptClip",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISideQuestAcceptClipTest::RunTest(const FString& Parameters)
{
    // AUD-507290d: the village quest list at 1280x720 runs from y=90 to y=621.6. An Accept button scrolled below or
    // above it takes no click; one cut by an edge takes clicks only on its drawn part.
    const FBox2f List(FVector2f(100.0f, 90.0f), FVector2f(900.0f, 621.6f));
    const FBox2f Below(FVector2f(100.0f, 660.0f), FVector2f(900.0f, 694.0f));
    const FBox2f Above(FVector2f(100.0f, 50.0f), FVector2f(900.0f, 84.0f));
    const FBox2f CutBottom(FVector2f(100.0f, 600.0f), FVector2f(900.0f, 634.0f));
    const FBox2f CutTop(FVector2f(100.0f, 75.0f), FVector2f(900.0f, 109.0f));
    const FBox2f Inside(FVector2f(100.0f, 300.0f), FVector2f(900.0f, 334.0f));
    TestFalse(TEXT("a button scrolled below the list takes no click"), SEISideQuests::VisibleButton(Below, List).bIsValid);
    TestFalse(TEXT("a button scrolled above the list takes no click"), SEISideQuests::VisibleButton(Above, List).bIsValid);
    const FBox2f Bottom = SEISideQuests::VisibleButton(CutBottom, List);
    TestTrue(TEXT("the drawn part of a button at the bottom edge takes a click"), Bottom.bIsValid && Bottom.IsInside(FVector2f(500.0f, 610.0f)));
    TestFalse(TEXT("its part below the list does not"), Bottom.IsInside(FVector2f(500.0f, 628.0f)));
    const FBox2f Top = SEISideQuests::VisibleButton(CutTop, List);
    TestTrue(TEXT("the drawn part of a button at the top edge takes a click"), Top.bIsValid && Top.IsInside(FVector2f(500.0f, 100.0f)));
    TestFalse(TEXT("its part above the list does not (y=89.4)"), Top.IsInside(FVector2f(500.0f, 89.4f)));
    const FBox2f Whole = SEISideQuests::VisibleButton(Inside, List);
    TestTrue(TEXT("a button inside the list keeps its whole rectangle"), Whole.bIsValid && Whole.Min == Inside.Min && Whole.Max == Inside.Max);
    return !HasAnyErrors();
}

#endif
