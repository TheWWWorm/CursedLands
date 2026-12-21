#if WITH_DEV_AUTOMATION_TESTS
// CL-341: the guests' alone-exit check kept its own copy of the party exit and the open-exit test beside the host's
// exit tick. Both now ask EILmp::PartyExit, which runs the host's ExitOpen.
#include "EILmp.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "EISideQuests.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpPartyExitTest, "CursedLands.Coop.Exits.SharedPartyExit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpPartyExitTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

    // Two exits: to "zone2" (x 0..10) and to "zone3" (x 20..30), both y 0..10.
    ei::daylight::Zone Zone;
    for (const char* To : {"zone2", "zone3"})
    {
        ei::daylight::ZoneExit E;
        E.to = To;
        E.hasRemove = true;
        const float X0 = Zone.exits.empty() ? 0.0f : 20.0f;
        E.removeRect[0] = X0; E.removeRect[1] = 0.0f; E.removeRect[2] = X0 + 10.0f; E.removeRect[3] = 10.0f;
        Zone.exits.push_back(E);
    }
    const auto Hero = [&](float X, float Y)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>();
        if (U)
        {
            U->bPlayerUnit = true;
            U->SetActorLocation(FVector(X * 100.0f, -Y * 100.0f, 0.0f));
        }
        return U;
    };
    AEIUnit* A = Hero(5.0f, 5.0f);
    AEIUnit* B = Hero(6.0f, 4.0f);
    if (!TestTrue(TEXT("two heroes"), A && B)) return false;
    TArray<const AEIUnit*> Party = {A, B};
    TestEqual(TEXT("both heroes in the open first exit"), EILmp::PartyExit(World, Zone, Party), 0);
    B->SetActorLocation(FVector(25.0f * 100.0f, -5.0f * 100.0f, 0.0f));
    TestEqual(TEXT("a party split over two exits has none"), EILmp::PartyExit(World, Zone, Party), -1);
    A->SetActorLocation(FVector(26.0f * 100.0f, -6.0f * 100.0f, 0.0f));
    TestEqual(TEXT("both in the second exit"), EILmp::PartyExit(World, Zone, Party), 1);
    UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
    if (TestNotNull(TEXT("zone script"), Script))
    {
        // The host's ExitOpen: the exit's variable closes it, for the guests' check too.
        // An isolated world runs no zone script: Var then reads the mirrored variables, so seed both stores.
        Script->SetVar(EILmp::ExitVar(World, "zone3"), 1.0f);
        Script->SetGuestVar(EILmp::ExitVar(World, "zone3"), 1.0f);
        TestEqual(TEXT("a closed exit is no party exit"), EILmp::PartyExit(World, Zone, Party), -1);
        Script->SetVar(EILmp::ExitVar(World, "zone3"), 0.0f);
        Script->SetGuestVar(EILmp::ExitVar(World, "zone3"), 0.0f);
    }
    B->bPlayerUnit = false;  // not a party hero: the others decide alone
    TestEqual(TEXT("only party heroes count"), EILmp::PartyExit(World, Zone, Party), 1);
    // GH-309: the player leading a dedicated server also commands Zak, who stays where the village placed him.
    B->bPlayerUnit = true;
    A->SetActorLocation(FVector(5.0f * 100.0f, -5.0f * 100.0f, 0.0f));
    B->SetActorLocation(FVector(15.0f * 100.0f, -5.0f * 100.0f, 0.0f));
    TestEqual(TEXT("in the field the leader waits for the companion"), EILmp::PartyExit(World, Zone, Party), -1);
    Zone.type = "brief";
    TestEqual(TEXT("in a village the first member leaves for the party"), EILmp::PartyExit(World, Zone, Party), 0);
    TestEqual(TEXT("a companion alone at the gate does not"), EILmp::PartyExit(World, Zone, {B, A}), -1);
    return !HasAnyErrors();
}

// CL-391: the LMP leave box's yes had a guest-order copy (GuestLeaveExit re-checked the exit, posted the notice and
// left) beside the host's SeatLeaveAnswered, which left unchecked. Both now take EILmp::LeaveExitAllowed and
// LeaveWithEveryone, the rule session.gd's "leave_exit" runs for every player.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpLeaveExitTest, "CursedLands.Coop.Exits.LeaveExitOneRule",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpLeaveExitTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    UEILmpSubsystem* Lmp = GI->GetSubsystem<UEILmpSubsystem>();
    if (!TestNotNull(TEXT("LMP subsystem"), Lmp)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

    // Two exits: to "zone2" (x 0..10) and to "zone3" (x 20..30), both y 0..10.
    ei::daylight::Zone Zone;
    for (const char* To : {"zone2", "zone3"})
    {
        ei::daylight::ZoneExit E;
        E.to = To;
        E.hasRemove = true;
        const float X0 = Zone.exits.empty() ? 0.0f : 20.0f;
        E.removeRect[0] = X0; E.removeRect[1] = 0.0f; E.removeRect[2] = X0 + 10.0f; E.removeRect[3] = 10.0f;
        Zone.exits.push_back(E);
    }
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    if (!TestTrue(TEXT("mode and hero"), Mode && Hero)) return false;
    Hero->bPlayerUnit = true;
    Hero->SetActorLocation(FVector(5.0f * 100.0f, -5.0f * 100.0f, 0.0f));
    const TArray<const AEIUnit*> Party = {Hero};
    {
        TGuardValue<bool> Off(Lmp->bActive, false);
        // Outside LMP only the host leads (leave_player()), wherever its party stands.
        TestTrue(TEXT("the host's box leaves"), EILmp::LeaveExitAllowed(*Mode, Zone, 1, 0, Party));
        TestFalse(TEXT("a guest's order does not"), EILmp::LeaveExitAllowed(*Mode, Zone, 1, 1, Party));
        // AUD-be56f24: the campaign's archives that stand for a zone.
        TestFalse(TEXT("the campaign maps side quests to its zones"), EISideQuests::CampaignZones(World).empty());
    }
    TGuardValue<bool> On(Lmp->bActive, true);
    TestTrue(TEXT("in the network game an archive is its own zone (before: z3q2 moved to zone3obr's page)"),
        EISideQuests::CampaignZones(World).empty());
    // AUD-8420459: leaving a session forgets the quest this process hosted, so a later guest session loads the host's.
    Lmp->Cycle.quest = "z7q1";
    Lmp->KnownQuest = TEXT("z7q1");
    Lmp->Leave();
    TestTrue(TEXT("left without the quest it hosted (before: kept)"), Lmp->Cycle.quest.empty());
    TestTrue(TEXT("and without a received one"), Lmp->KnownQuest.IsEmpty());
    Lmp->bActive = true;  // the rest of this test is in LMP
    for (const int64 Leader : {int64(0), int64(1)})
    {
        // The host's yes and a guest's order: one rule.
        TestTrue(TEXT("a living party in the open exit leaves"), EILmp::LeaveExitAllowed(*Mode, Zone, 0, Leader, Party));
        TestFalse(TEXT("not through another exit"), EILmp::LeaveExitAllowed(*Mode, Zone, 1, Leader, Party));
        TestFalse(TEXT("not through an exit that does not exist"), EILmp::LeaveExitAllowed(*Mode, Zone, 2, Leader, Party));
    }
    Hero->SetActorLocation(FVector(15.0f * 100.0f, -5.0f * 100.0f, 0.0f));
    TestFalse(TEXT("a party that walked out of the exit stays"), EILmp::LeaveExitAllowed(*Mode, Zone, 0, 0, Party));
    Hero->Kill();
    TestTrue(TEXT("a fallen party finishes the box it got"), EILmp::LeaveExitAllowed(*Mode, Zone, 0, 0, Party));
    TestFalse(TEXT("no travel pending yet"), Mode->HasPendingTravel());
    EILmp::LeaveWithEveryone(*Mode, Zone, 0, 0);
    TestTrue(TEXT("the session goes through the exit"), Mode->HasPendingTravel());
    TestFalse(TEXT("a pending travel holds every other leave"), EILmp::LeaveExitAllowed(*Mode, Zone, 0, 1, Party));
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpRotatedExitTest, "CursedLands.Coop.Exits.RotatedExitAreaFollowsItsAngle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEILmpRotatedExitTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance())
                if (auto* D = W->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>(); D && D->IsOpen()) { GI = W->GetGameInstance(); Data = D; break; }
    if (!TestTrue(TEXT("game instance with open data"), GI && Data)) return false;
    const ei::daylight::Campaign Campaign = ei::daylight::parseCampaign(Data->Game().text("map.txt"));
    ei::daylight::Zone One;                              // one exit only, so no neighbour answers for it
    for (const ei::daylight::Zone& Z : Campaign.zones)
        for (const ei::daylight::ZoneExit& E : Z.exits)
            if (One.exits.empty() && E.hasRemove && E.removeAngle != 0.0f && !E.to.empty() && E.to != "none") One.exits.push_back(E);
    if (!TestFalse(TEXT("the campaign has an exit with an authored angle"), One.exits.empty())) return false;
    const ei::daylight::ZoneExit& E = One.exits[0];
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIUnit* Hero = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("a hero"), Hero)) return false;
    Hero->bPlayerUnit = true;
    const TArray<const AEIUnit*> Party = {Hero};
    const float Cx = (E.removeRect[0] + E.removeRect[2]) * 0.5f, Cy = (E.removeRect[1] + E.removeRect[3]) * 0.5f;
    const float Reach = 0.5f * FMath::Sqrt(FMath::Square(E.removeRect[2] - E.removeRect[0]) + FMath::Square(E.removeRect[3] - E.removeRect[1])) + 1.0f;
    int32 Both = 0, CornerOnly = 0, TipOnly = 0;
    for (float Y = Cy - Reach; Y <= Cy + Reach; Y += 0.25f)
        for (float X = Cx - Reach; X <= Cx + Reach; X += 0.25f)
        {
            const bool bBox = X >= E.removeRect[0] && X < E.removeRect[2] && Y >= E.removeRect[1] && Y < E.removeRect[3];   // the old test, written out
            Hero->SetActorLocation(FVector(X * 100.0f, -Y * 100.0f, 0.0f));
            const bool bExit = EILmp::PartyExit(World, One, Party) == 0;
            Both += bBox && bExit; CornerOnly += bBox && !bExit; TipOnly += !bBox && bExit;
        }
    TestTrue(TEXT("the middle of the area triggers"), Both > 0);
    TestTrue(TEXT("a corner of the unrotated box no longer triggers (before: it did)"), CornerOnly > 0);
    TestTrue(TEXT("a tip of the rotated area outside the box now triggers (before: it did not)"), TipOnly > 0);
    return !HasAnyErrors();
}

#endif
