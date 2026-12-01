#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGameMode.h"
#include "EICoopState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopAuthorityFacadeTest, "CursedLands.Coop.Player.AuthorityFacade",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopAuthorityFacadeTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("real native instance"), GI))
        return false;
    auto Viewport = GI->GetGameViewportClient();
    if (!TestTrue(TEXT("actual loaded viewport is paired to the real game instance"), Viewport && Viewport->GetGameInstance() == GI))
        return false;
    TestTrue(TEXT("ULocalPlayer ClassWithin requires an engine outer"), ULocalPlayer::StaticClass()->ClassWithin == UEngine::StaticClass());
    const int32 ExistingPlayers = GI->GetNumLocalPlayers();
    TArray<ULocalPlayer*> OwnedPlayers;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    UWorld* Other = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    ON_SCOPE_EXIT
    {
        for (auto FixtureWorld : {World, Other})
            if (FixtureWorld)
                for (auto It = FixtureWorld->GetPlayerControllerIterator(); It; ++It)
                    if (auto Controller = It->Get(); Controller && OwnedPlayers.Contains(Controller->GetLocalPlayer())) Controller->Player = nullptr;
        for (auto Player : OwnedPlayers)
        {
            if (Player->PlayerController) Player->PlayerController->Player = nullptr;
            Player->PlayerRemoved();
            Player->PlayerController = nullptr;
            Player->ViewportClient = nullptr;
        }
        for (auto FixtureWorld : {World, Other})
            if (FixtureWorld)
            {
                const bool Begun = FixtureWorld->HasBegunPlay();
                TestEqual(TEXT("fixture routes actual EndPlay before world destruction"), FixtureWorld->EndPlay(EEndPlayReason::Quit), Begun);
                TestFalse(TEXT("fixture no longer begun before destruction"), FixtureWorld->HasBegunPlay());
                FixtureWorld->DestroyWorld(false);
                if (GEngine->GetWorldContextFromWorld(FixtureWorld)) GEngine->DestroyWorldContext(FixtureWorld);
            }
        TestEqual(TEXT("fixture never adds/removes real player slots"), GI->GetNumLocalPlayers(), ExistingPlayers);
    };
    if (!TestTrue(TEXT("actual independent native worlds"), World && Other))
        return false;
    for (auto FixtureWorld : {World, Other})
    {
        auto& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
        Context.SetCurrentWorld(FixtureWorld);
        FixtureWorld->SetGameInstance(GI);
        // Initialize actor registration without starting the opt-in co-op harness.
        // Merely setting BegunPlay skips Controller::PostInitializeComponents.
        FixtureWorld->InitializeActorsForPlay(FURL());
        TestTrue(TEXT("native world initializes actors before controller spawning"), FixtureWorld->AreActorsInitialized());
        TestTrue(TEXT("each fixture world has its own actual engine context"), GEngine->GetWorldContextFromWorld(FixtureWorld) != nullptr);
    }
    auto Mode = World->SpawnActor<AEICoopGameMode>();
    auto Host = World->SpawnActor<APlayerController>();
    auto Foreign = Other->SpawnActor<APlayerController>();
    auto Unbound = World->SpawnActor<APlayerController>();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Hero = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto GuestHero = World->SpawnActor<AEIUnit>(FVector(500, 0, 0), FRotator::ZeroRotator, Spawn);
    auto HostAI = World->SpawnActor<AEIUnitAI>();
    auto GuestAI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("real mode, players and gameplay actors"),
        Mode && Host && Foreign && Unbound && Hero && GuestHero && HostAI && GuestAI))
        return false;
    // Actual UE local-player identity objects, scoped to isolated controllers.
    // No socket/peer is fabricated and this test makes no transport/UI claim.
    auto MakePlayer = [&]()
    {
        auto Player = NewObject<ULocalPlayer>(GEngine);
        TestTrue(TEXT("actual local player outer satisfies its runtime ClassWithin"), Player->GetOuter()->IsA(Player->GetClass()->ClassWithin));
        TestTrue(TEXT("uninitialized local player has no invented game instance"), Player->GetGameInstance() == nullptr);
        Player->PlayerAdded(Viewport, INDEX_NONE);
        OwnedPlayers.Add(Player);
        TestTrue(TEXT("native PlayerAdded provides viewport game-instance identity"), Player->ViewportClient == Viewport && Player->GetGameInstance() == GI);
        return Player;
    };
    auto HostPlayer = MakePlayer();
    Host->Player = HostPlayer;
    auto ForeignPlayer = MakePlayer();
    Foreign->Player = ForeignPlayer;
    ForeignPlayer->PlayerController = Foreign;
    HostAI->Possess(Hero);
    GuestAI->Possess(GuestHero);
    Hero->bPlayerUnit = GuestHero->bPlayerUnit = true;
    auto& S = *Mode->CoopAuthority;
    const ei::coop::Manifest Manifest{2, "cursed_lands", "fixture-content", "fixture-rules"};
    S.Core = MakeUnique<ei::coop::Authority>(Manifest);
    S.Core->begin_world(1, "gz1g", {0, 0, 100, 100});
    S.Core->grant(10, 0);
    S.Core->grant(20, 1);
    S.Core->allow_world_commands();
    S.Entities.Add(10, Hero);
    S.Entities.Add(20, GuestHero);
    S.Loaded = true;
    int32 Owner = 999; uint64 OwnerEpoch = 999;
    TestTrue(TEXT("actual host ledger owner readable"), Mode->TryGetAuthorityOwner(Hero, Owner, OwnerEpoch));
    TestEqual(TEXT("host grant is player0, not missing"), Owner, 0);
    TestEqual(TEXT("ownership qualified by current epoch"), OwnerEpoch, uint64(1));
    TestTrue(TEXT("actual guest ledger owner readable"), Mode->TryGetAuthorityOwner(GuestHero, Owner, OwnerEpoch));
    TestEqual(TEXT("guest grant is player1"), Owner, 1);
    auto Unowned = World->SpawnActor<AEIUnit>(FVector(900, 0, 0), FRotator::ZeroRotator, Spawn);
    Unowned->bPlayerUnit = true; Unowned->Side = GuestHero->Side;
    TestFalse(TEXT("same side/player flag never invents ownership"), Mode->TryGetAuthorityOwner(Unowned, Owner, OwnerEpoch));
    TestEqual(TEXT("unknown ownership output is explicit"), Owner, -1);
    TestEqual(TEXT("unknown ownership has no epoch"), OwnerEpoch, uint64(0));
    TestFalse(TEXT("missing body has no owner"), Mode->TryGetAuthorityOwner(nullptr, Owner, OwnerEpoch));
    auto ForeignUnit = Other->SpawnActor<AEIUnit>();
    TestFalse(TEXT("foreign-world actor cannot borrow grant"), Mode->TryGetAuthorityOwner(ForeignUnit, Owner, OwnerEpoch));
    ei::coop::Command Stop;
    Stop.action = ei::coop::Action::Stop;
    Stop.actor = 10;
    TestFalse(TEXT("foreign-world local player cannot enqueue host input"), Mode->QueueLocalHost(Foreign, Stop));
    TestFalse(TEXT("no native local-player identity means no host privilege"), Mode->QueueLocalHost(Unbound, Stop));
    const bool BorrowedAccepted = Mode->QueueLocalHost(Host, Stop);
    TestFalse(TEXT("borrowed/unpaired local-player identity is refused"), BorrowedAccepted);
    if (BorrowedAccepted)
    {
        AddError(FString::Printf(TEXT("borrowed_identity_actual_before: world_lookup_matches=%d backlink_matches=%d viewport_GI_matches=%d queued=%d sequence=%llu"),
            HostPlayer->GetPlayerController(World) == Host, HostPlayer->PlayerController == Host,
            HostPlayer->GetGameInstance() == GI, S.Pending.Num(), S.LocalSequence));
        return false; // Preserve the first real failure; never cascade into later Stop/replay counts.
    }
    HostPlayer->PlayerController = Host;
    TestTrue(TEXT("real initialized controller is registered in its world"), Host->IsActorInitialized() && HostPlayer->GetPlayerController(World) == Host);
    TestTrue(TEXT("fixture keeps the original game-instance world context"), GI->GetWorld() != World && GI->GetWorld() != Other);
    TestEqual(TEXT("rejected origins consume no sequence"), S.LocalSequence, uint64(0));
    const int32 HostStopsBefore = HostAI->ScriptStops;
    const bool PositiveAccepted = Mode->QueueLocalHost(Host, Stop);
    if (!PositiveAccepted)
        AddError(FString::Printf(TEXT("positive_identity_fixture: mode_authority=%d net_mode=%d same_world=%d sender_authority=%d sender_local=%d no_connection=%d local_player=%d world_lookup=%d backlink=%d same_GI=%d core=%d loaded=%d finished=%d error=%s controllers=%d initialized=%d"),
            Mode->HasAuthority(), int32(Mode->GetNetMode()), Host->GetWorld() == World,
            Host->HasAuthority(), Host->IsLocalController(), Host->GetNetConnection() == nullptr,
            Cast<ULocalPlayer>(Host->Player) != nullptr, HostPlayer->GetPlayerController(World) == Host,
            HostPlayer->PlayerController == Host, HostPlayer->GetGameInstance() == Mode->GetGameInstance(),
            bool(S.Core), S.Loaded, S.Finished, *S.Error, World->GetNumPlayerControllers(), Host->IsActorInitialized()));
    TestTrue(TEXT("actual local host queues"), PositiveAccepted);
    if (!TestEqual(TEXT("one authority input"), S.Pending.Num(), 1))
        return false;
    const auto First = S.Pending[0].Value;
    TestEqual(TEXT("server-generated sequence"), First.sequence, uint64_t(1));
    TestTrue(TEXT("host reaches same authority dispatcher"), Mode->DispatchAuthorityInput(0, First).applied == 1);
    TestEqual(TEXT("real ordinary AI stop executed"), HostAI->ScriptStops, HostStopsBefore + 1);
    TestTrue(TEXT("replay produces no mutation"), Mode->DispatchAuthorityInput(0, First).applied == 0);
    TestEqual(TEXT("no double stop"), HostAI->ScriptStops, HostStopsBefore + 1);
    S.Pending.Reset();
    TestTrue(TEXT("input queued before actual world fence"), Mode->QueueLocalHost(Host, Stop));
    const auto OldWorld = S.Pending[0].Value;
    S.Pending.Reset();
    S.Core->begin_world(2, "gz1g", {0, 0, 100, 100});
    S.Core->grant(10, 0);
    S.Core->grant(20, 1);
    S.Core->allow_world_commands();
    const auto Stale = Mode->DispatchAuthorityInput(0, OldWorld);
    TestTrue(TEXT("host queued epoch is fenced too"), Stale.applied == 0 &&
        Stale.rejected == std::vector<ei::coop::Reject>{ei::coop::Reject::World});
    Stop.actor = 20;
    TestTrue(TEXT("host may submit but cannot own another player's hero"), Mode->QueueLocalHost(Host, Stop));
    const auto Forbidden = Mode->DispatchAuthorityInput(0, S.Pending[0].Value);
    TestTrue(TEXT("core owner refusal preserved"), Forbidden.applied == 0 &&
        Forbidden.rejected == std::vector<ei::coop::Reject>{ei::coop::Reject::Ownership});
    S.Pending.Reset();
    TestTrue(TEXT("remote core readiness configured independently"), S.Core->admit(42, 1, Manifest) && S.Core->baseline_ready(42, 2));
    const int32 GuestStopsBefore = GuestAI->ScriptStops;
    const auto GuestResult = Mode->DispatchAuthorityInput(42, {1, 2, "gz1g", Stop});
    TestTrue(TEXT("remote identity reaches the identical dispatcher"), GuestResult.applied == 1);
    TestEqual(TEXT("remote uses real ordinary AI stop"), GuestAI->ScriptStops, GuestStopsBefore + 1);
    Hero->bScriptBlocked = true;
    ei::coop::Command Move;
    Move.actor = 10;
    Move.x = Move.y = 1;
    TestTrue(TEXT("blocked host command queued through same facade"), Mode->QueueLocalHost(Host, Move));
    const auto Blocked = Mode->DispatchAuthorityInput(0, S.Pending[0].Value);
    TestTrue(TEXT("ordinary script gameplay guard preserved"), Blocked.applied == 0 &&
        Blocked.rejected == std::vector<ei::coop::Reject>{ei::coop::Reject::Gameplay});
    S.Pending.Reset();
    Hero->Kill();
    Stop.actor = 10;
    TestTrue(TEXT("actual dead host body still passes through the command facade"), Mode->QueueLocalHost(Host, Stop));
    const auto Dead = Mode->DispatchAuthorityInput(0, S.Pending[0].Value);
    TestTrue(TEXT("actual public Kill path blocks host mutation"), !Hero->IsAlive() && Dead.applied == 0 &&
        Dead.rejected == std::vector<ei::coop::Reject>{ei::coop::Reject::Gameplay});
    TestEqual(TEXT("only the two admitted actual mutations occurred"), S.Applied, 2);
    return true;
}
#endif
