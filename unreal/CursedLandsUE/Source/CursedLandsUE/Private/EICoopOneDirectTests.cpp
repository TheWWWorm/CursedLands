#if WITH_DEV_AUTOMATION_TESTS
#include "EICameraPawn.h"
#include "EICoopSessionPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
// The isolated two-seat field (as CursedLands.Coop.Architecture.OnePadFieldStep): the host's campaign mode for its
// field (CampaignFieldOpen), each seat viewing through its own camera and the host's leader. Nothing else is on it.
struct FEIDirectSeats
{
    AEIPlayerController* Host = nullptr;
    AEICoopSessionPlayerController* Guest = nullptr;
    AEICameraPawn* HostCam = nullptr;
    AEICameraPawn* GuestCam = nullptr;
    AEIUnit* Leader = nullptr;
};
// A state that refuses direct control, set on both seats.
struct FEIDirectRefusal
{
    const TCHAR* What;
    TFunction<void()> Set;
};

UWorld* DirectSeatWorld(FAutomationTestBase& Test)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!Test.TestNotNull(TEXT("loaded native game instance"), GI)) return nullptr;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!Test.TestNotNull(TEXT("isolated two-seat world"), World)) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    return World;
}

bool SpawnDirectSeats(FAutomationTestBase& Test, UWorld& World, FEIDirectSeats& Out)
{
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!Test.TestTrue(TEXT("native campaign mode installed"), World.SetGameMode(URL))) return false;
    World.InitializeActorsForPlay(URL);
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    Out.Host = World.SpawnActor<AEIPlayerController>();
    Out.HostCam = World.SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    Out.Guest = World.SpawnActor<AEICoopSessionPlayerController>();
    Out.GuestCam = World.SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    Out.Leader = World.SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    if (!Test.TestTrue(TEXT("both seats, their cameras and the host's leader"),
        Out.Host && Out.HostCam && Out.Guest && Out.GuestCam && Out.Leader)) return false;
    Out.Host->SetPawn(Out.HostCam);
    Out.Host->SetViewTarget(Out.HostCam);
    Out.Guest->SetViewTarget(Out.GuestCam);
    Out.Leader->bPlayerUnit = true;
    return true;
}
}

// CL-359: direct_control.gd attack()'s gate and _process's direct_cancel had a host copy (DirectAiming, TickDirectView's
// cancel line and its mouse hold) and a guest copy (TickGuestDirect's ControlAllowed, its cancel line and its mouse
// reads); only DirectAttackDue was shared. The host struck before the stick came back to neutral and repeated a held key
// into a picked spell; the guest repeated a held button into it and dropped a buffered strike while it waited for
// neutral. Both seats now run FieldDirectStrikeDue: usable() with no pointer, no wheel and the clock running; the
// buffered strike dropped when control goes or a spell waits (and, the host's own authority check, under a script
// block); a strike only once neutral (attack(): _neutral); a picked spell takes a fresh press (arm_targeting).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectStrikeTest, "CursedLands.Coop.Architecture.OneDirectStrike",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectStrikeTest::RunTest(const FString& Parameters)
{
    UWorld* World = DirectSeatWorld(*this);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    FEIDirectSeats S;
    if (!SpawnDirectSeats(*this, *World, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    AEIUnit* Leader = S.Leader;
    Guest->HUDCamera = S.GuestCam;
    // Each seat in its first-person view: the host's leader driven, the guest's hero entity driven.
    Host->Selected.Reset();Host->Selected.Add(Leader);
    Host->DirectMode = 3;Host->DirectUnit = Leader;
    Guest->GuestDirect.Mode = 3;Guest->GuestDirect.Entity = 41;
    // A fresh frame: no repeat pending, the stick at neutral, nothing picked, no pointer, no wheel, the clock running.
    const auto Fresh = [&]
    {
        Host->DirectRepeat.cancel();Guest->DirectRepeat.cancel();
        Host->bDirectWaitNeutral = false;Guest->GuestDirect.WaitNeutral = false;
        Host->bDirectPointer = false;Guest->GuestDirect.Pointer = false;
        Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;
        Host->PendingSpell.Reset();Host->PendingBelt.Reset();Guest->GuestBelt.Reset();
        Leader->bScriptBlocked = false;
        Guest->GuestState.Clock = 1;
    };
    Fresh();
    // Every seat's direct field gate is the pad's (FieldPadReady, CL-435): a guest's field is the session's only with
    // the host's baseline, which an isolated world never has (it needs the map's terrain), so its strikes are checked
    // here as refusals and its primitives directly (CursedLands.Coop.Architecture.OneDirectFieldGate). The old checks
    // passed only because a guest struck outside the session's world, the CL-435 fault. A guest's strike in the
    // session is the pair game run test_direct_trigger_repeats_once_per_interval_on_both_roles. The host's field needs
    // the window active.
    const bool bGuestReady = Guest->FieldPadReady();
    const bool bHostReady = Host->FieldPadReady();
    if (!bHostReady) AddWarning(TEXT("the window is not active: the host's field refuses direct input; its refusals and the guest's rule are checked"));
    TestEqual(TEXT("host: DirectAiming is the shared gate"), Host->DirectAiming(), Host->FieldDirectControlAllowed());

    // A press strikes on both seats and drops nothing.
    int32 HostCancels = Host->FieldDirectCancels, GuestCancels = Guest->FieldDirectCancels;
    TestEqual(TEXT("guest: a press strikes where its field takes input"), Guest->FieldDirectStrikeDue(*Leader, true, true), bGuestReady);
    TestEqual(TEXT("guest: a strike that may land is not dropped"), Guest->FieldDirectCancels, GuestCancels + (bGuestReady ? 0 : 1));
    TestEqual(TEXT("host: a press strikes as the guest's does"), Host->FieldDirectStrikeDue(*Leader, true, true), bHostReady);
    TestEqual(TEXT("host: nothing dropped while it may strike"), Host->FieldDirectCancels, HostCancels + (bHostReady ? 0 : 1));

    // attack(): no strike before the stick came back to neutral; waiting for it drops no buffered strike (_process
    // cancels only when control goes).
    Fresh();
    Host->bDirectWaitNeutral = true;Guest->GuestDirect.WaitNeutral = true;
    HostCancels = Host->FieldDirectCancels;GuestCancels = Guest->FieldDirectCancels;
    TestTrue(TEXT("guest: its seat waits for neutral"), Guest->SeatDirectWaitNeutral());
    TestFalse(TEXT("guest: no strike before neutral"), Guest->FieldDirectStrikeDue(*Leader, true, true));
    TestEqual(TEXT("guest: waiting for neutral drops no buffered strike (before: the guest dropped it)"), Guest->FieldDirectCancels,
        GuestCancels + (bGuestReady ? 0 : 1));
    TestFalse(TEXT("host: no strike before neutral (before: the host struck)"), Host->FieldDirectStrikeDue(*Leader, true, true));
    TestEqual(TEXT("host: waiting for neutral drops no buffered strike"), Host->FieldDirectCancels, HostCancels + (bHostReady ? 0 : 1));

    // arm_targeting: a picked spell or belt item takes a fresh press; holding casts nothing. The wait drops the
    // buffered strike on both seats.
    Fresh();
    Host->PendingSpell = TEXT("fireball");Guest->GuestBelt = TEXT("potion");
    TestTrue(TEXT("both seats hold a picked choice"), Host->SeatChoiceArmed() && Guest->SeatChoiceArmed());
    HostCancels = Host->FieldDirectCancels;GuestCancels = Guest->FieldDirectCancels;
    TestFalse(TEXT("guest: a held button casts nothing while a choice waits (before: the guest's hold cast it)"), Guest->FieldDirectStrikeDue(*Leader, true, false));
    TestEqual(TEXT("guest: a fresh press casts where its field takes input"), Guest->FieldDirectStrikeDue(*Leader, false, true), bGuestReady);
    TestEqual(TEXT("guest: the waiting choice drops the buffered strike each frame"), Guest->FieldDirectCancels, GuestCancels + 2);
    TestFalse(TEXT("host: a held key casts nothing while a choice waits (before: the host's key hold cast it)"), Host->FieldDirectStrikeDue(*Leader, true, false));
    TestEqual(TEXT("host: a fresh press casts as the guest's does"), Host->FieldDirectStrikeDue(*Leader, false, true), bHostReady);
    TestEqual(TEXT("host: the waiting choice drops the buffered strike each frame"), Host->FieldDirectCancels, HostCancels + 2);

    // usable() and attack()'s pointer: the pointer and the aimed-strike wheel refuse the strike and drop the buffered
    // one on both seats.
    const FEIDirectRefusal Refusals[] = {
        {TEXT("the pointer shown"), [&] {Host->bDirectPointer = true;Guest->GuestDirect.Pointer = true;}},
        {TEXT("the aimed-strike wheel up"), [&] {Host->bAimWheelOpen = true;Guest->bAimWheelOpen = true;}},
    };
    for (const auto& Refusal : Refusals)
    {
        Fresh();
        Refusal.Set();
        HostCancels = Host->FieldDirectCancels;GuestCancels = Guest->FieldDirectCancels;
        TestFalse(*FString::Printf(TEXT("%s: no guest strike"), Refusal.What), Guest->FieldDirectStrikeDue(*Leader, true, true));
        TestFalse(*FString::Printf(TEXT("%s: no host strike"), Refusal.What), Host->FieldDirectStrikeDue(*Leader, true, true));
        TestEqual(*FString::Printf(TEXT("%s: the guest drops its buffered strike"), Refusal.What), Guest->FieldDirectCancels, GuestCancels + 1);
        TestEqual(*FString::Printf(TEXT("%s: the host drops its buffered strike"), Refusal.What), Host->FieldDirectCancels, HostCancels + 1);
        TestFalse(*FString::Printf(TEXT("%s: the host's DirectAiming refuses"), Refusal.What), Host->DirectAiming());
    }
    // The shared clock paused (a guest reads the host's): no strike, the buffered one dropped.
    Fresh();
    Guest->GuestState.Clock = 0;
    GuestCancels = Guest->FieldDirectCancels;
    TestFalse(TEXT("paused: no guest strike"), Guest->FieldDirectStrikeDue(*Leader, true, true));
    TestEqual(TEXT("paused: the guest drops its buffered strike"), Guest->FieldDirectCancels, GuestCancels + 1);
    // A script holding the leader: the host's own check refuses and drops the strike; a guest's order meets the
    // authority's Obeys instead (its seat answers no block).
    Fresh();
    Leader->bScriptBlocked = true;
    HostCancels = Host->FieldDirectCancels;
    TestFalse(TEXT("script block: no host strike"), Host->FieldDirectStrikeDue(*Leader, true, true));
    TestEqual(TEXT("script block: the host drops its buffered strike"), Host->FieldDirectCancels, HostCancels + 1);
    TestFalse(TEXT("script block: the guest seat leaves it to the authority"), Guest->SeatDirectLeaderBlocked());
    Fresh();
    return !HasAnyErrors();
}

// CL-358: direct_control.gd _interaction_target and interact() had a host copy (DirectInteractionTarget, DirectAction(true))
// and a guest copy (GuestDirectInteractionTarget, GuestDirectInteract). The host interacted before the stick came back to
// neutral and kept a picked spell; the guest dropped its pick only when it found a target, used an object with its hero
// alone and filtered the exits itself. Both seats now run FieldDirectInteractionTarget and FieldDirectInteract over their
// primitives: attack()'s gate with the stick at neutral, game.pending_spell = "", the target, stop_move, the ordinary
// order (order_on, use_lever for the selection, a move to the exit the authority arms or approaches).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneDirectInteractTest, "CursedLands.Coop.Architecture.OneDirectInteract",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopOneDirectInteractTest::RunTest(const FString& Parameters)
{
    UWorld* World = DirectSeatWorld(*this);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    FEIDirectSeats S;
    if (!SpawnDirectSeats(*this, *World, S)) return false;
    AEIPlayerController* Host = S.Host;
    AEICoopSessionPlayerController* Guest = S.Guest;
    AEIUnit* Leader = S.Leader;
    Guest->HUDCamera = S.GuestCam;
    Host->Selected.Reset();Host->Selected.Add(Leader);
    Host->DirectMode = 3;Host->DirectUnit = Leader;
    Guest->GuestDirect.Mode = 3;Guest->GuestDirect.Entity = 41;
    const auto Fresh = [&]
    {
        Host->bDirectWaitNeutral = false;Guest->GuestDirect.WaitNeutral = false;
        Host->bDirectPointer = false;Guest->GuestDirect.Pointer = false;
        Host->bAimWheelOpen = false;Guest->bAimWheelOpen = false;
        Leader->bScriptBlocked = false;
        Guest->GuestState.Clock = 1;
        Host->PendingSpell = TEXT("fireball");Guest->GuestBelt = TEXT("potion");
    };
    Fresh();
    // The pad's field gate on every seat (CL-435): none for a guest outside the session's world.
    const bool bGuestReady = Guest->FieldPadReady();
    const bool bHostReady = Host->FieldPadReady();
    if (!bHostReady) AddWarning(TEXT("the window is not active: the host's field refuses direct input; its refusals and the guest's rule are checked"));

    // Nothing on this field to act on: the shared target is empty on both seats (the guest's hero has no body here).
    TestTrue(TEXT("guest: no interact target"), Guest->FieldDirectInteractionTarget(true).IsEmpty());
    TestTrue(TEXT("host: no interact target"), Host->FieldDirectInteractionTarget(true).IsEmpty());

    // interact() drops the picked spell or belt item under its gate, with a target or without (game.pending_spell = "").
    const int32 HostOrders = Host->FieldDirectInteracts, GuestOrders = Guest->FieldDirectInteracts;
    Guest->FieldDirectInteract();
    TestEqual(TEXT("guest: interact drops the picked belt item where its field takes input (before: only once it found a target)"),
        Guest->GuestBelt.IsEmpty(), bGuestReady);
    Host->FieldDirectInteract();
    TestEqual(TEXT("host: interact drops the picked spell as the guest's does (before: the host kept it)"), Host->PendingSpell.IsEmpty(), bHostReady);
    TestEqual(TEXT("no target, no order on either seat"), Host->FieldDirectInteracts + Guest->FieldDirectInteracts, HostOrders + GuestOrders);

    // Its gate is attack()'s with the stick at neutral: while waiting for neutral nothing happens on either seat.
    Fresh();
    Host->bDirectWaitNeutral = true;Guest->GuestDirect.WaitNeutral = true;
    Guest->FieldDirectInteract();
    Host->FieldDirectInteract();
    TestEqual(TEXT("guest: waiting for neutral keeps the pick"), Guest->GuestBelt, FString(TEXT("potion")));
    TestEqual(TEXT("host: waiting for neutral keeps the pick (before: the host interacted)"), Host->PendingSpell, FString(TEXT("fireball")));
    // The pointer, the wheel and the paused clock refuse it on both seats; a script holding the host's leader too.
    const FEIDirectRefusal Refusals[] = {
        {TEXT("the pointer shown"), [&] {Host->bDirectPointer = true;Guest->GuestDirect.Pointer = true;}},
        {TEXT("the aimed-strike wheel up"), [&] {Host->bAimWheelOpen = true;Guest->bAimWheelOpen = true;}},
        {TEXT("the guest's clock paused, the host's leader script-blocked"), [&] {Guest->GuestState.Clock = 0;Leader->bScriptBlocked = true;}},
    };
    for (const auto& Refusal : Refusals)
    {
        Fresh();
        Refusal.Set();
        Guest->FieldDirectInteract();
        Host->FieldDirectInteract();
        TestEqual(*FString::Printf(TEXT("%s: the guest keeps its pick"), Refusal.What), Guest->GuestBelt, FString(TEXT("potion")));
        TestEqual(*FString::Printf(TEXT("%s: the host keeps its pick"), Refusal.What), Host->PendingSpell, FString(TEXT("fireball")));
    }
    Host->PendingSpell.Reset();Guest->GuestBelt.Reset();
    return !HasAnyErrors();
}
#endif
