#if WITH_DEV_AUTOMATION_TESTS
// CL-434: Game.order_on in a village (game.gd:1102-1124): a revive first, then a living unit's talk (can_talk_to) or
// nothing, else the leader's ground walk. The host's OrderOn decides its own click through UnitClick and orderOn, the
// authority's GuestClick a guest's the same way; the guest's HUDClickUnit kept its own copy of the decision, judging the
// talk from its view's Talkable (a list with topics) and eating every other living unit's click, so the authority never
// saw a click on a talk-ready villager with nothing to say and the guest never heard its GH-274 click (talkClickSounds).
// Now the guest acts only on the walk (VillageClickWalks, its pointer's ground goes in its own move request) and sends
// every other village click to the authority, whose UnitClick decides the talk, the click or nothing for both seats.
#include "EICoopCommandFacade.h"
#include "EIFormats_controls.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneVillageClickTest, "CursedLands.Coop.Architecture.OneVillageClick",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneVillageClickTest::RunTest(const FString& Parameters)
{
    using ei::controls::Order;
    // Every village click on a unit as the authority's UnitClick judges it (the host's own, or for a guest): the guest's
    // seat walks exactly when that rule walks, whatever the talk's facts, which only the authority knows.
    for (int32 Bits = 0; Bits < 64; ++Bits)
    {
        const bool bAlive = (Bits & 1) != 0;
        const bool bRevivable = (Bits & 2) != 0 && !bAlive;
        const bool bAdd = (Bits & 4) != 0;
        const bool bTalkable = (Bits & 8) != 0 && bAlive;
        const bool bTalkReady = ((Bits & 16) != 0 && bAlive) || bTalkable;
        ei::controls::Click C;
        C.village = C.unit = true;
        C.selection = (Bits & 32) != 0;
        C.alive = bAlive;
        C.add = bAdd;
        C.revivable = bRevivable;
        C.talkable = bTalkable;
        C.talkReady = bTalkReady;
        const Order Authority = ei::controls::orderOn(C);
        const FString Case = FString::Printf(TEXT("alive %d, revivable %d, add %d, talkable %d, ready %d, selection %d"),
            bAlive, bRevivable, bAdd, bTalkable, bTalkReady, C.selection);
        TestEqual(*(Case + TEXT(": the guest walks exactly when the authority's rule does")),
            EICoopCommand::VillageClickWalks(bAlive, bRevivable, bAdd), Authority == Order::VillageMove);
        // A living unit is never the walk: its click goes to the authority on both seats, talk or not.
        if (bAlive) TestFalse(*(Case + TEXT(": a living unit's click is the authority's")),
            EICoopCommand::VillageClickWalks(bAlive, bRevivable, bAdd));
    }

    // The reported case: a talk-ready villager with nothing to say (not in the guest's Talkable). The authority's rule
    // plays the click (GuestClick's TalkClick sends it to that guest); the guest's seat no longer keeps it to itself.
    ei::controls::Click Quiet;
    Quiet.village = Quiet.unit = Quiet.alive = Quiet.selection = Quiet.talkReady = true;
    const Order QuietOrder = ei::controls::orderOn(Quiet);
    TestTrue(TEXT("a villager with nothing to say is no talk"), QuietOrder == Order::None);
    TestTrue(TEXT("its click sounds (GH-274)"), ei::controls::talkClickSounds(Quiet, QuietOrder));
    TestFalse(TEXT("the guest sends that click to the authority"), EICoopCommand::VillageClickWalks(true, false, false));
    // A fallen body: the revive with a helper (no walk), Shift held or no helper the leader's walk, on both seats.
    TestFalse(TEXT("a fallen body a helper takes is the revive"), EICoopCommand::VillageClickWalks(false, true, false));
    TestTrue(TEXT("a Shift-click on that body is the walk"), EICoopCommand::VillageClickWalks(false, true, true));
    TestTrue(TEXT("a fallen body no helper takes is the walk"), EICoopCommand::VillageClickWalks(false, false, false));
    return !HasAnyErrors();
}
#endif
