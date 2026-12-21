#if WITH_DEV_AUTOMATION_TESTS
// CL-386, CL-389: the field's input install and the ground group move are one implementation for the host and every
// guest seat, as Godot's (GameData.free_mouse_mode / apply_mouse_mode and GameHUD's TouchActions for every peer;
// Session.apply_command's "move" for every player's command).
#include "Components/InputComponent.h"
#include "InputMappingContext.h"
#include "InputAction.h"
#include "EICoopSessionIdentity.h"
#include "EICampaignViewController.h"
#include "EICoopTestSeat.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_coop.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* OneFieldOrderGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}
UWorld* OneFieldOrderWorld(UGameInstance* GI)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!World) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    EICoopTestSeat::Set(World, NM_Standalone);
    return World;
}
}

// CL-386: the host's BeginPlay and a guest's EnableGameplayPresentation set the field's input mode through one
// FieldInputMode, and the confine_mouse lock follows the option on both seats; a guest's options refresh applies it
// as the host's ApplyKeyBindings does. The old guest always set DoNotLock and its options refresh applied nothing.
// The option is set in memory only (EIOptions::Set, not saved) and restored.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFieldInputTest, "CursedLands.Coop.Architecture.OneFieldInput",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFieldInputTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneFieldOrderGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OneFieldOrderWorld(GI);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    const int32 WasConfine = EIOptions::Preference("confine_mouse");
    ON_SCOPE_EXIT {EIOptions::Set("confine_mouse", WasConfine);World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    auto* Host = World->SpawnActor<AEIPlayerController>();
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestTrue(TEXT("host and guest controllers"), Host && Guest)) return false;
    // A controller left behind without a player or net driver must never take input.
    for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
    {
        Seat->FieldActivateInput(true);
        TestEqual(TEXT("a remote controller leaves local input alone"), Seat->FieldInputModes, 0);
    }
    Host->Player = NewObject<ULocalPlayer>(GEngine);
    Guest->Player = NewObject<ULocalPlayer>(GEngine);
    if (!TestTrue(TEXT("each simulated seat owns a local player"), Host->IsLocalController() && Guest->IsLocalController())) return false;
    for (const int32 Confine : {1, 0})
    {
        EIOptions::Set("confine_mouse", Confine);
        if (!TestEqual(TEXT("confine_mouse reads the value set"), EIOptions::Get("confine_mouse"), Confine)) return false;
        const EMouseLockMode Want = Confine ? EMouseLockMode::LockAlways : EMouseLockMode::DoNotLock;
        TestTrue(TEXT("the shared lock rule follows confine_mouse"), AEICampaignViewController::FieldMouseLock() == Want);
        for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
        {
            const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
            const int32 Before = Seat->FieldInputModes;
            Seat->FieldInputLock = Confine ? EMouseLockMode::DoNotLock : EMouseLockMode::LockAlways;
            Seat->FieldActivateInput(true);
            TestEqual(FString::Printf(TEXT("the %s sets the field's input mode"), Name), Seat->FieldInputModes, Before + 1);
            TestTrue(FString::Printf(TEXT("the %s's field input mode locks the pointer per confine_mouse=%d"), Name, Confine),
                Seat->FieldInputLock == Want);
        }
        const int32 GuestApplies = Guest->FieldMouseApplies;
        Guest->ApplyKeyBindings();
        TestEqual(TEXT("a guest's options refresh applies the confine_mouse lock, as the host's ApplyKeyBindings"),
            Guest->FieldMouseApplies, GuestApplies + 1);
    }
    return !HasAnyErrors();
}

// CL-389: a guest's ground click runs the host's ground order. Four selected units: a mover, a dead one, one a script
// holds (BlockUnit) and a mover. The host's ApplyGroundSelection and a guest's command through the real authority core
// (Authority::receive -> CanExecute -> MoveGroup -> Execute, as ApplyQueuedGameplay runs it) order the same two movers
// to the same formation points, and the click's group is the same two members on both seats. The old MoveGroup kept
// every wire member, so a dead or script-held unit stood in a guest's group (Godot's apply_command builds
// group.members from `mine`, the movers, for every player's command).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneGroupMoveTest, "CursedLands.Coop.Architecture.OneGroupMove",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneGroupMoveTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneFieldOrderGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OneFieldOrderWorld(GI);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    auto* Mode = World->SpawnActor<AEIPlayGameMode>();
    auto* State = World->SpawnActor<AEIPlayGameState>();
    if (!TestTrue(TEXT("play mode and state"), Mode && State)) return false;
    World->SetGameState(State);
    Mode->Map = World->SpawnActor<AEIMapActor>();
    auto* HostPC = World->SpawnActor<AEIPlayerController>();
    if (!TestTrue(TEXT("terrain actor and host controller"), Mode->Map && HostPC)) return false;
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TArray<AEIUnit*> Units;
    TArray<TWeakObjectPtr<AEIUnit>> Selection;
    TMap<int64, TWeakObjectPtr<AEIUnit>> Entities;
    for (int32 I = 0; I < 4; ++I)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(1000 + 150 * I, -1000, 0), FRotator::ZeroRotator, Spawn);
        // The isolated world never begins play, so nothing auto-possesses the unit: give it its AI as play would.
        if (U && !U->GetController()) U->SpawnDefaultController();
        if (!TestNotNull(TEXT("unit"), U) || !TestNotNull(TEXT("the unit's AI"), Cast<AEIUnitAI>(U->GetController()))) return false;
        U->bPlayerUnit = true;U->Prototype = TEXT("Human Hero");U->Stats.MaxHP = 50;U->HP = 50;
        Units.Add(U);Selection.Add(U);Entities.Add(I + 1, U);
    }
    const auto AIOf = [](AEIUnit* U) { return Cast<AEIUnitAI>(U->GetController()); };
    Units[1]->Kill();
    Units[2]->bScriptBlocked = true;
    if (!TestTrue(TEXT("one member is dead and one is held by a script"),
        !Units[1]->IsAlive() && !AEIPlayerController::Obeys(Units[2], "move"))) return false;
    const TArray<TWeakObjectPtr<AEIUnit>> Movers{Units[0], Units[3]};
    const FVector Goal(3000, -3000, 0);

    // The host's own click.
    const int32 Checks = AEIPlayerController::FormationChecks;
    TestEqual(TEXT("the host orders its two movers"), HostPC->ApplyGroundSelection(Selection, Goal, false, -1, {}, 0), 2);
    // PAR-db92669: each mover's point is tested from the movers' centre (game.exe FormationOffsets 0x66fd30); this world
    // has no navigation, so no path from the click reaches the shifted points and both go to the click itself
    // (before: the second mover to Godot's ring slot 1.6 m away).
    TestEqual(TEXT("PAR-db92669: both movers' formation points are tested"), AEIPlayerController::FormationChecks, Checks + 2);
    TArray<FVector> HostGoals;
    TArray<bool> HostOrdered;
    for (AEIUnit* U : Units)
    {
        HostOrdered.Add(AIOf(U)->IsOrdered());
        HostGoals.Add(AIOf(U)->ScriptMoveGoal());
    }
    TestTrue(TEXT("the host's click moves the movers only"), HostOrdered == TArray<bool>{true, false, false, true});
    TestTrue(TEXT("PAR-db92669: with no route to a shifted point each mover goes to the click (before: a 1.6 m ring slot)"),
        FVector::Dist2D(HostGoals[0], Goal) < 1.0 && FVector::Dist2D(HostGoals[3], Goal) < 1.0);
    const TSharedPtr<FEIGroupMove> HostGroup = EICoopCommand::GroundGroup(Selection);
    TestTrue(TEXT("the host's click is one group of its two movers"), HostGroup.IsValid() && HostGroup->Members == Movers);
    for (AEIUnit* U : {Units[0], Units[3]}) AIOf(U)->ScriptStop();
    if (!TestFalse(TEXT("the host's orders are stopped before the guest's click"), AIOf(Units[0])->IsOrdered() || AIOf(Units[3])->IsOrdered())) return false;

    // The same selection as a guest's click: its whole list on the wire (SubmitGroundOrder), the authority's core.
    const ei::coop::Manifest Manifest{1, "campaign", "content", "rules"};
    ei::coop::Authority Core(Manifest);
    constexpr ei::coop::Connection Peer = 7;
    if (!TestTrue(TEXT("the authority admits the guest and starts the world"),
        Core.admit(Peer, 1, Manifest) && Core.begin_world(1, "zone", {0, 0, 100, 100}))) return false;
    for (uint64 Id = 1; Id <= 4; ++Id) Core.grant(Id, 1);
    Core.allow_world_commands();
    if (!TestTrue(TEXT("the guest's baseline is acknowledged"), Core.baseline_ready(Peer, 1))) return false;
    ei::coop::Envelope Click{1, 1, "zone", {ei::coop::Action::Move, 1, Goal.X / 100., -Goal.Y / 100., false}};
    Click.command.additionalActors = {2, 3, 4};
    TSharedPtr<FEIGroupMove> Group;
    TArray<TSharedPtr<FEIGroupMove>> Given;
    const auto Receipt = Core.receive(Peer, Click,
        [&](ei::coop::Player, const ei::coop::Command& C)
        {
            return EICoopCommand::CanExecute(*Mode, Entities.FindRef(int64(C.actor)).Get(), Entities.FindRef(int64(C.target)).Get(), C);
        },
        [&](ei::coop::Player, const ei::coop::Command& C)
        {
            Given.Add(EICoopCommand::MoveGroup(C, Entities, Group));
            EICoopCommand::Execute(*Mode, *Entities.FindRef(int64(C.actor)).Get(), Entities.FindRef(int64(C.target)).Get(), C,
                false, nullptr, 0, Given.Last());
        });
    TestEqual(TEXT("the authority applies the guest's click to its two movers"), int32(Receipt.applied), 2);
    for (int32 I = 0; I < 4; ++I)
    {
        AEIUnitAI* AI = AIOf(Units[I]);
        TestEqual(FString::Printf(TEXT("unit %d is ordered on the guest's click as on the host's"), I), AI->IsOrdered(), HostOrdered[I]);
        if (HostOrdered[I])
            TestTrue(FString::Printf(TEXT("unit %d takes the host's formation point"), I), FVector::Dist2D(AI->ScriptMoveGoal(), HostGoals[I]) < 1.0);
    }
    TestTrue(TEXT("the guest's click is the host's group of the two movers"),
        Given.Num() == 2 && Given[0].IsValid() && Given[0] == Given[1] && Given[0]->Members == Movers);

    // The wire's member list itself, the dead and the held unit in it: the group is the movers only (the old copy
    // kept all four).
    ei::coop::Command Wire;
    Wire.moveMembers = {1, 2, 3, 4};
    TSharedPtr<FEIGroupMove> Fresh;
    const TSharedPtr<FEIGroupMove> WireGroup = EICoopCommand::MoveGroup(Wire, Entities, Fresh);
    TestTrue(TEXT("a dead or script-held member never stands in a guest's group"), WireGroup.IsValid() && WireGroup->Members == Movers);

    // PAR-db92669: a guest's swarm click is collected as a move's, so its members have the click's group for their
    // formation points, as the host's swarm (ApplyGroundSelection builds GroundGroup for a swarm too).
    for (AEIUnit* U : {Units[0], Units[3]}) AIOf(U)->ScriptStop();
    ei::coop::Envelope SwarmClick{2, 1, "zone", {ei::coop::Action::Swarm, 1, Goal.X / 100., -Goal.Y / 100., false}};
    SwarmClick.command.additionalActors = {2, 3, 4};
    SwarmClick.command.aim = -1;
    TSharedPtr<FEIGroupMove> SwarmGroup;
    TArray<TSharedPtr<FEIGroupMove>> SwarmGiven;
    Core.receive(Peer, SwarmClick,
        [&](ei::coop::Player, const ei::coop::Command& C)
        {
            return EICoopCommand::CanExecute(*Mode, Entities.FindRef(int64(C.actor)).Get(), Entities.FindRef(int64(C.target)).Get(), C);
        },
        [&](ei::coop::Player, const ei::coop::Command& C)
        {
            SwarmGiven.Add(EICoopCommand::MoveGroup(C, Entities, SwarmGroup));
        });
    TestTrue(TEXT("PAR-db92669: a guest's swarm members share the click's group of the movers (before: none, the ring)"),
        SwarmGiven.Num() == 2 && SwarmGiven[0].IsValid() && SwarmGiven[0] == SwarmGiven[1] && SwarmGiven[0]->Members == Movers);
    for (AEIUnit* U : {Units[0], Units[3]}) AIOf(U)->ScriptStop();
    return !HasAnyErrors();
}
// AUD-bab39f1 / AUD-4758e0b (game.gd _key_action; EIKeymap.set_bindings): the guest binds the layout's keys for quick load, a
// weapon slot and a spell, and a refresh after Options moves them at once; the old fixed keys stop answering.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestKeyLayoutTest, "CursedLands.Coop.Guest.KeysFollowTheLayout",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGuestKeyLayoutTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneFieldOrderGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OneFieldOrderWorld(GI);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    const ei::options::KeyMap Before = EIOptions::Keys();
    const bool bMenuWas = EICoopSessionIdentity::MenuSession();
    EICoopSessionIdentity::SetMenuSession(true);
    ON_SCOPE_EXIT
    {
        EIOptions::Commit(EIOptions::Values(), &Before);
        EICoopSessionIdentity::SetMenuSession(bMenuWas);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestNotNull(TEXT("the guest's controller"), Guest)) return false;
    Guest->SetupInputComponent();  // install the same Enhanced Input context as the host
    if (!TestNotNull(TEXT("its input component"), Guest->InputComponent.Get())) return false;
    const auto Bound = [Guest](const FKey& Key)
    {
        if (const auto* Context = Guest->MappingContext())
            for (const auto& Binding : Context->GetMappings())
                if (Binding.Key == Key) return true;
        return false;
    };
    const bool bClassic = AEIPlayerController::ClassicKeyLayout();
    const TCHAR* Names[3] = {TEXT("quickload"), TEXT("weapon1"), TEXT("spell1")};
    const char* Moved[3] = {"Insert", "Delete", "End"};  // keys no default layout uses
    TArray<FKey> Old[3];
    for (int32 I = 0; I < 3; ++I)
    {
        Old[I] = AEIPlayerController::OptionKeysNow(Names[I]);
        if (!TestFalse(*FString::Printf(TEXT("%s has a key in this layout"), Names[I]), Old[I].IsEmpty())) return false;
        for (const FKey& K : Old[I]) TestTrue(*FString::Printf(TEXT("the guest binds the layout's %s key %s"), Names[I], *K.ToString()), Bound(K));
    }
    ei::options::KeyMap Map = Before;
    for (int32 I = 0; I < 3; ++I) Map[ei::options::layoutAction(TCHAR_TO_UTF8(Names[I]), bClassic)] = {Moved[I]};
    if (!TestTrue(TEXT("the three actions are remapped"), EIOptions::Commit(EIOptions::Values(), &Map))) return false;
    for (int32 I = 0; I < 3; ++I)  // the port's own keys take the player's map (OptionKeysIn); an action with no compiled key would not
        if (!TestEqual(*FString::Printf(TEXT("%s takes the player's key"), Names[I]), AEIPlayerController::OptionKeysNow(Names[I]),
            TArray<FKey>{FKey(FName(UTF8_TO_TCHAR(Moved[I])))})) return false;

    // The keys the other field actions still own: an old key one of them uses stays bound, whoever moved.
    TSet<FKey> OthersOwn;
    for (const auto& Entry : AEICampaignViewController::FieldKeyActions())
        if (Entry.Key != Names[0] && Entry.Key != Names[1] && Entry.Key != Names[2])
            for (const FKey& K : AEICampaignViewController::FieldKeysFor(Entry.Key)) OthersOwn.Add(K);
    const int32 Applied = Guest->KeyBindingsApplied;
    Guest->ApplyKeyBindings();  // what Options does for a connected guest (AUD-4758e0b)
    TestEqual(TEXT("the refresh ran"), Guest->KeyBindingsApplied, Applied + 1);
    for (int32 I = 0; I < 3; ++I)
    {
        TestTrue(*FString::Printf(TEXT("the guest answers %s on its new key %s (before: the fixed key only)"), Names[I], UTF8_TO_TCHAR(Moved[I])),
            Bound(FKey(FName(UTF8_TO_TCHAR(Moved[I])))));
        for (const FKey& K : Old[I])
            if (!OthersOwn.Contains(K))
                TestFalse(*FString::Printf(TEXT("and no longer on the old %s key %s (before: F5 / F8, the WASD slots)"), Names[I], *K.ToString()), Bound(K));
    }
    return !HasAnyErrors();
}

#endif
