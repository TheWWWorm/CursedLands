#if WITH_DEV_AUTOMATION_TESTS
// CL-580: when an Autochess board's fight ended, its surviving fighters kept their run clip looping, because
// AEIArenaGameMode::FinishBoard only stopped their movement and ticks. arena_pve_match.gd _stop_locomotion sets every
// living unit's action to idle; FinishBoard now does the same, for a runner and a striker, and leaves a corpse alone.
#include "EIArenaGameMode.h"
#include "EIArenaProfile.h"
#include "EIArenaSave.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "EIArenaState.h"
#include "EIFormats_arena_content.h"
#include "EIFormats_arena_ui.h"
#include "EIAudioSubsystem.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/DamageEvents.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Kismet/GameplayStatics.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaFinishIdleTest, "CursedLands.Arena.Board.FinishedFightersStandIdle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaFinishIdleTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) return false;
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    Mode->Arena.Reset(new FEIArenaState());

    const FEIUnitStats Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("the fighter's figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Fighter = [&](const FVector& At)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
        if (!U) return U;
        U->Prototype = TEXT("Human Hero");
        U->ApplyStats(Stats);
        U->HP = Stats.MaxHP;
        U->Side = 1;
        FEIUnitSpawn Body;
        Body.Prototype = U->Prototype;
        Body.Template = Stats.Figure;
        Body.Complexion = Stats.Complexion;
        return U->SetupGear(Body) ? U : nullptr;
    };
    AEIUnit* Runner = Fighter(FVector(0, 0, 100));
    AEIUnit* Striker = Fighter(FVector(300, 0, 100));
    AEIUnit* Fallen = Fighter(FVector(600, 0, 100));
    if (!TestTrue(TEXT("three fighters"), Runner && Striker && Fallen && Runner->Figure && Striker->Figure && Fallen->Figure)) return false;

    // A board of the second player (no run, no tournament): FinishBoard's own stop, nothing of the result.
    auto& Board = Mode->Arena->Boards[2];
    Board = std::make_unique<FEIArenaBoard>();
    Board->Player = 2;
    Board->bFighting = true;
    for (AEIUnit* U : {Runner, Striker, Fallen})
    {
        auto Actor = std::make_unique<FEIArenaActor>();
        Actor->Unit = U;
        Actor->Placement.Core.family = 0;
        Board->Actors.push_back(std::move(Actor));
        Mode->Arena->Membership.Add(U, Board.get());
    }
    const FString RunClip = Runner->StandingWalkClip();  // its locomotion clip (the run clip is not public)
    if (!TestFalse(TEXT("the fighter has a move clip"), RunClip.IsEmpty())) return false;
    Runner->Figure->Play(RunClip, 1.0f, 0.0f);
    TestEqual(TEXT("the runner runs"), Runner->Figure->CurrentClip(), RunClip);
    const float StrikeTime = Striker->PlayAction(TEXT("attack"));
    TestTrue(TEXT("the striker swings"), StrikeTime > 0.0f && Striker->InAction());
    const FString StrikeClip = Striker->Figure->CurrentClip();
    Fallen->Kill();
    const FString DeathClip = Fallen->Figure->CurrentClip();
    TestFalse(TEXT("the fallen fighter is dead"), Fallen->IsAlive());

    // PAR-f2edecc: the shown battle's end plays the round cue (Godot's subcomplete.wav for the home side's win) through the
    // presentation both seats run; before, a battle ended in silence.
    Mode->Arena->Watched = 2;
    Mode->Arena->bLanding = false;
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    const int32 CuesBefore = Audio ? Audio->UiSounds : 0;
    Mode->FinishBoard(*Board, 0);
    TestTrue(TEXT("the board is finished"), Board->bFinished && !Board->bFighting);
    if (TestNotNull(TEXT("the seat's audio"), Audio))
    {
        TestEqual(TEXT("the shown battle's end plays one cue (before: none)"), Audio->UiSounds - CuesBefore, 1);
        TestTrue(FString::Printf(TEXT("the home side's win is subcomplete (%s)"), *Audio->LastUi), Audio->LastUi.Contains(TEXT("subcomplete")));
        Mode->PresentBoardEnd(3, 1);
        TestEqual(TEXT("a battle this seat does not show plays none"), Audio->UiSounds - CuesBefore, 1);
        Mode->PresentBoardEnd(2, 1);
        TestTrue(TEXT("its loss is gameover"), Audio->LastUi.Contains(TEXT("gameover")));
    }
    // Before: the runner's move clip and the striker's swing went on looping on the stopped units. Now each plays a
    // standing idle (the standing state may pick another idle than the one it held).
    const auto Idle = [](const AEIUnit* U) { return U->Figure->CurrentClip().Contains(TEXT("idle")); };
    TestTrue(FString::Printf(TEXT("the runner stands idle (%s)"), *Runner->Figure->CurrentClip()), Idle(Runner));
    TestTrue(FString::Printf(TEXT("the striker stands idle (%s)"), *Striker->Figure->CurrentClip()), Idle(Striker));
    TestNotEqual(TEXT("the runner's move clip is over"), Runner->Figure->CurrentClip(), RunClip);
    TestNotEqual(TEXT("the striker's swing clip is over"), Striker->Figure->CurrentClip(), StrikeClip);
    TestFalse(TEXT("the striker's swing is over"), Striker->InAction());
    TestEqual(TEXT("a corpse keeps its death"), Fallen->Figure->CurrentClip(), DeathClip);

    // AUD-fcc56dc: a walking unit sent to the spot it stands on has arrived there. Before, the old walk stayed
    // registered, so it went on to the slot it was first sent to.
    if (!Runner->GetController()) Runner->SpawnDefaultController();
    if (!TestNotNull(TEXT("the runner's AI"), Cast<AEIUnitAI>(Runner->GetController()))) return false;
    Board->PreparationMoves.Add(Runner, Runner->FeetLocation() + FVector(900, 0, 0));
    Runner->CustomTimeDilation = 7.0f;  // a preparation walk's haste
    TestTrue(TEXT("the runner walks to a slot"), Mode->PreparationWalking(Runner));
    Mode->PrepareMove(*Board, Runner, Runner->FeetLocation(), false);
    TestFalse(TEXT("sent to where it stands, its old walk is over (before: it walked on)"), Mode->PreparationWalking(Runner));
    TestEqual(TEXT("and it is back to its own pace (before: still hurrying)"), Runner->CustomTimeDilation, 1.0f);
    return !HasAnyErrors();
}

// PAR-dbdb73e: an online host kept the battle speed of its offline preference (a player who left Autochess on 2x
// simulated every board at 2x while the room and every guest said 1x). The room's seat takes the room's battle_speed,
// as arena_online_screen.gd:61 does on every seat.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaOnlineRoomSpeedTest, "CursedLands.Arena.Online.HostTakesRoomSpeed",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaOnlineRoomSpeedTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) {Game = Context.World()->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) {World->DestroyWorld(false); GEngine->DestroyWorldContext(World); return false;}
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    ON_SCOPE_EXIT
    {
        if (Mode && Mode->Arena) Mode->EndPlay(EEndPlayReason::Quit);  // releases the arena data, restores the campaign database
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    Mode->Arena.Reset(new FEIArenaState());
    Mode->Arena->Mode = 1;
    // BeginRun's run without its boards (they need the imported arena meshes): the arena's data and a tournament.
    UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
    FString Error;
    Mode->Arena->DataToken = Data ? Data->ActivateArena(Mode, FString(), Error) : 0;
    if (!TestTrue(FString::Printf(TEXT("the arena's data (%s)"), *Error), Mode->Arena->DataToken != 0 && Data->ArenaBaseDatabase())) return false;
    Mode->Arena->Content = std::make_unique<ei::arena::ContentView>(*Data->ArenaBaseDatabase());
    auto League = std::make_unique<ei::arena::Tournament>(Mode->Arena->Content->stateContent());
    League->begin(30303, 0, 0);
    Mode->Arena->Run = std::move(League);
    if (!TestNotNull(TEXT("an Autochess tournament run"), Mode->Run())) return false;
    Mode->Arena->Speed = 2;  // the offline preference read at StartPlay
    Mode->OnlineSeatRoom({});
    if (!TestTrue(TEXT("the host's room"), Mode->Arena->Room.IsValid())) return false;
    TestEqual(TEXT("the room starts at 1x"), Mode->Arena->Room->battleSpeed, 1);
    TestEqual(TEXT("the host fights at the room's speed (before: its own 2x)"), Mode->Arena->Speed, 1.0f);

    // PAR-708d5bb: a person's skin keeps its character off the computer seats. The host plays another character and Ann
    // the hero's jun skin.
    const std::vector<std::string> Others = ei::arena::opponentCommanders("hero", false);
    if (!TestTrue(TEXT("other commanders"), !Others.empty() && Others[0] != "hero")) return false;
    std::vector<ei::arena::online::Member> Humans(2);
    Humans[0].seat = 0; Humans[0].name = "Host"; Humans[0].commander = Others[0];
    Humans[1].seat = 4; Humans[1].name = "Ann"; Humans[1].commander = "hero:jun";
    Mode->OnlineSeatRoom(Humans);
    if (!TestTrue(TEXT("the host's second room"), Mode->Arena->Room.IsValid())) return false;
    for (int32 Seat = 0; Seat < ei::arena::online::Seats; ++Seat)
    {
        const std::string& Commander = Mode->Arena->Room->run.company(Seat).commander;
        TestFalse(FString::Printf(TEXT("seat %d has a commander"), Seat), Commander.empty());
        if (Seat != 4) TestTrue(FString::Printf(TEXT("seat %d is not Ann's character (%hs; before: a computer was the hero too)"), Seat, Commander.c_str()),
            Commander.substr(0, Commander.find(':')) != "hero");
    }
    TestTrue(TEXT("Ann keeps her skin"), Mode->Arena->Room->run.company(4).commander == "hero:jun");
    return !HasAnyErrors();
}

// PAR-bf91c63: after the host's connection was lost, a guest's ordinary menu Continue closed the menu and the projected
// tournament ran on by itself (offline rounds, or a fight that never ends). arena_online_screen.gd _disconnected offers
// only the main menu; the lost game keeps its menu and refuses every other action.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaOnlineLostTest, "CursedLands.Arena.Online.LostGameOffersOnlyMainMenu",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaOnlineLostTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) {Game = W->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) return false;
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    ON_SCOPE_EXIT {if (Mode->Arena) Mode->Arena.Reset();};
    Mode->Arena.Reset(new FEIArenaState());
    Mode->Arena->bLanding = false;
    // Offline the menu opens and Continue closes it.
    Mode->Action(TEXT("menu"));
    TestTrue(TEXT("offline: the menu opens"), Mode->Arena->bMenu);
    Mode->Action(TEXT("menu"));
    TestFalse(TEXT("offline: Continue closes it"), Mode->Arena->bMenu);
    // The host's connection is lost.
    Mode->OnlineClosed(TEXT("The host left the game."));
    TestTrue(TEXT("the lost game opens its menu"), Mode->Arena->bMenu && Mode->OnlineLost());
    Mode->Action(TEXT("menu"));
    TestTrue(TEXT("Continue does not resume the tournament (before: the menu closed and it ran on offline)"), Mode->Arena->bMenu);
    Mode->Action(TEXT("advance"));
    TestTrue(TEXT("nor does any other action"), Mode->Arena->bMenu);
    Mode->Arena->OnlineClosedText.Reset();
    Mode->OnlineClosed(FString());
    TestTrue(TEXT("a lost game without a reason still says so"), Mode->OnlineLost());
    UGameplayStatics::SetGamePaused(World, false);
    return !HasAnyErrors();
}
// PAR-529d868: the Autochess result countdown started as the board finished, so the result showed about 1.6 s shorter
// than Godot's. arena_pve_match.gd _resolved gives the shown battle settle_remaining = 1.6 s, and arena_pve_screen.gd
// runs the 4 s result timer and shows the won/lost dock only once it is over.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaResultSettleTest, "CursedLands.Arena.Board.ResultWaitsForSettle",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaResultSettleTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) {Game = Context.World()->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) {World->DestroyWorld(false); GEngine->DestroyWorldContext(World); return false;}
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    ON_SCOPE_EXIT
    {
        if (Mode && Mode->Arena) Mode->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    Mode->Arena.Reset(new FEIArenaState());
    Mode->Arena->Mode = 1;
    UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
    FString Error;
    Mode->Arena->DataToken = Data ? Data->ActivateArena(Mode, FString(), Error) : 0;
    if (!TestTrue(FString::Printf(TEXT("the arena's data (%s)"), *Error), Mode->Arena->DataToken != 0 && Data->ArenaBaseDatabase())) return false;
    Mode->Arena->Content = std::make_unique<ei::arena::ContentView>(*Data->ArenaBaseDatabase());
    auto League = std::make_unique<ei::arena::Tournament>(Mode->Arena->Content->stateContent());
    League->begin(30303, 0, 0);
    Mode->Arena->Run = std::move(League);
    if (!TestNotNull(TEXT("an Autochess tournament run"), Mode->Run())) return false;
    Mode->Arena->bLanding = false;
    Mode->Arena->Watched = 0;
    // The shown battle ends (FinishBoard's presentation, as both seats run it), and the run reaches its result.
    Mode->PresentBoardEnd(0, 0);
    TestTrue(FString::Printf(TEXT("the shown battle settles for 1.6 s (%.2f)"), Mode->Arena->SettleLeft), FMath::IsNearlyEqual(Mode->Arena->SettleLeft, 1.6, 1e-6));
    Mode->Run()->stage = "result";
    Mode->Arena->ResultLeft = 4;
    const auto Step = [&]  // a quarter of a second, on the simulation and the real clock alike
    {
        Mode->Arena->LastReal = FPlatformTime::Seconds() - 1.0;
        Mode->Tick(0.25f);
    };
    for (int32 I = 0; I < 6; ++I) Step();  // 1.5 s
    TestEqual(TEXT("the result countdown waits while the battle settles (before: 2.5 s left)"), Mode->Arena->ResultLeft, 4.0f);
    TestTrue(TEXT("the battle is still settling"), Mode->Arena->SettleLeft > 0);
    Step();  // the settle is over
    TestTrue(TEXT("the settle is over"), Mode->Arena->SettleLeft <= 0);
    Step();
    TestTrue(FString::Printf(TEXT("then the result counts down (%.2f)"), Mode->Arena->ResultLeft), Mode->Arena->ResultLeft < 4.0f && Mode->Arena->ResultLeft > 3.0f);
    TestEqual(TEXT("the result is still shown"), Mode->Run()->stage, std::string("result"));
    // A board this seat does not show gives no settle.
    Mode->PresentBoardEnd(3, 0);
    TestTrue(TEXT("an unshown battle does not settle"), Mode->Arena->SettleLeft <= 0);

    // CL-923: the last fight's ledger is still on screen during preparation.
    // Rejecting Start must keep the numbers together with their fighting army.
    auto& State = *Mode->Arena;
    auto& Match = *static_cast<ei::arena::Tournament*>(Mode->Run());
    Match.stage = "prepare";
    Match.army.clear();
    for (auto& Plan : Match.botPlans) Plan.done = true;  // no bot decisions in this fixture
    const int32 Starts = State.RoundStarts;
    State.DamageByPlayer.FindOrAdd(0).Add(42, 19.0);
    State.DamageArmyByPlayer.FindOrAdd(0).emplace_back().uid = 42;
    Mode->StartRound(false);
    TestEqual(TEXT("an empty company stays in preparation"), Match.stage, std::string("prepare"));
    TestFalse(TEXT("the rejected start explains why"), State.Message.IsEmpty());
    TestEqual(TEXT("a rejection starts no fight"), State.RoundStarts, Starts);
    TestEqual(TEXT("a rejected start keeps the previous damage"), State.DamageByPlayer.FindRef(0).FindRef(42), 19.0);
    const auto* Previous = State.DamageArmyByPlayer.Find(0);
    TestTrue(TEXT("the previous fighter is still shown"), Previous && Previous->size() == 1 && Previous->front().uid == 42);

    // Advance the same match without building rendered boards in this isolated world.
    if (!TestTrue(TEXT("a fresh fighter"), Match.buy(0).empty() && !Match.army.empty())) return false;
    Match.arrangeForStart();
    if (!TestTrue(TEXT("the prepared company starts"), Match.startBattle(false).empty())) return false;
    Mode->RoundFightBegins();
    TestEqual(TEXT("one successful start"), State.RoundStarts, Starts + 1);
    TestTrue(TEXT("a real fight clears last round's damage"), State.DamageByPlayer.IsEmpty());
    const auto* Current = State.DamageArmyByPlayer.Find(0);
    TestTrue(TEXT("the ledger now shows the new fighter"), Current && Current->size() == 1 && Current->front().uid == Match.army.front().uid);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaTerminalSpeedTest, "CursedLands.Arena.Expedition.TerminalResultRestoresSpeedAndCountsOnce",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaTerminalSpeedTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen()) {Game = Context.World()->GetGameInstance(); break;}
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    FURL URL;
    URL.AddOption(TEXT("game=/Script/CursedLandsUE.EIArenaGameMode"));
    if (!TestTrue(TEXT("isolated arena game mode"), World->SetGameMode(URL))) {World->DestroyWorld(false); GEngine->DestroyWorldContext(World); return false;}
    AEIArenaGameMode* Mode = World->GetAuthGameMode<AEIArenaGameMode>();
    const FString ProfileFile = FPaths::Combine(FPaths::GetPath(EIArenaSave::Path(0)), TEXT("arena-profile.json"));
    TArray<uint8> KeptProfile;
    const bool bHadProfile = FFileHelper::LoadFileToArray(KeptProfile, *ProfileFile);
    ON_SCOPE_EXIT
    {
        if (bHadProfile) FFileHelper::SaveArrayToFile(KeptProfile, *ProfileFile); else IFileManager::Get().Delete(*ProfileFile);
        if (Mode && Mode->Arena) Mode->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    if (!TestNotNull(TEXT("arena mode"), Mode)) return false;
    Mode->Arena.Reset(new FEIArenaState());
    Mode->Arena->Mode = 0;      // the Expedition
    Mode->Arena->bLanding = true;  // SaveRun writes nothing
    UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
    FString Error;
    Mode->Arena->DataToken = Data ? Data->ActivateArena(Mode, FString(), Error) : 0;
    if (!TestTrue(FString::Printf(TEXT("the arena's data (%s)"), *Error), Mode->Arena->DataToken != 0 && Data->ArenaBaseDatabase())) return false;
    Mode->Arena->Content = std::make_unique<ei::arena::ContentView>(*Data->ArenaBaseDatabase());
    IFileManager::Get().Delete(*ProfileFile);

    // A battle at 2x ends with the player's board resolving the run: wave, lives, who won.
    const auto Resolve = [&](int32 Wave, int32 Lives, int32 Winner, const TCHAR* Case) -> float
    {
        auto Expedition = std::make_unique<ei::arena::Run>(Mode->Arena->Content->stateContent());
        Expedition->begin(4242, 0, 0);
        Expedition->stage = "fight";
        Expedition->wave = Wave;
        Expedition->lives = Lives;
        Mode->Arena->Run = std::move(Expedition);
        auto& Board = Mode->Arena->Boards[0];
        Board = std::make_unique<FEIArenaBoard>();
        Board->Player = 0;
        Board->bFighting = true;
        UGameplayStatics::SetGlobalTimeDilation(World, 2.0f);
        Mode->FinishBoard(*Board, Winner);
        UE_LOG(LogTemp, Display, TEXT("EIArenaTerminalSpeed %s: stage %hs"), Case, Mode->Run()->stage.c_str());
        return UGameplayStatics::GetGlobalTimeDilation(World);
    };
    TestEqual(TEXT("a round that goes on keeps the battle speed until its result timer (control)"), Resolve(7, 3, 0, TEXT("won round")), 2.0f);
    TestTrue(TEXT("wave 7 is on its result screen"), Mode->Run()->stage == "result");
    TestEqual(TEXT("the 2x final wave is won: speed back to 1 (before: stayed 2)"), Resolve(ei::arena::WaveCount, 3, 0, TEXT("final wave")), 1.0f);
    TestTrue(TEXT("the run is won"), Mode->Run()->stage == "won");
    // AUD-c7b6640: that completion is in the profile once ...
    const auto Profile = EIArenaProfile::Read();
    TestEqual(TEXT("one win"), int32(Profile.get("wins").integer()), 1);
    TestEqual(TEXT("best wave 30"), int32(Profile.get("best_wave").integer()), ei::arena::WaveCount);
    // ... and Continue on that finished run (BeginRun's retry: EIArenaProfile::Settled) counts nothing more.
    TestTrue(TEXT("the retry writes"), EIArenaProfile::Settled(*Mode->Run(), nullptr));
    TestEqual(TEXT("still one win (before: two)"), int32(EIArenaProfile::Read().get("wins").integer()), 1);
    TestEqual(TEXT("the 2x last life lost: speed back to 1 (before: stayed 2)"), Resolve(12, 1, 1, TEXT("last life")), 1.0f);
    TestTrue(TEXT("the run is lost"), Mode->Run()->stage == "lost");

    // CL-476: a creature combined during preparation gets a new body at its new rank. The hyenas keep one prototype id
    // at every rank, so before, the standing fighter was kept with its old rank's stats for its home round, while its
    // copy on the opponent's board was spawned at the new rank.
    int32 Hyenas = INDEX_NONE;
    for (size_t F = 0; F < ei::arena::families().size(); ++F)
        if (ei::arena::prototype(int(F), 0) == ei::arena::prototype(int(F), 1) && Hyenas == INDEX_NONE) Hyenas = int32(F);
    if (!TestTrue(TEXT("a family with one prototype for two ranks"), Hyenas != INDEX_NONE)) return false;
    Mode->Arena->Rules = std::make_unique<ei::arena::ContentRules>(*Mode->Arena->Content);
    Mode->Arena->Watched = 5;  // this seat shows another board: its fighters take their slots at once
    {
        auto Expedition = std::make_unique<ei::arena::Run>(Mode->Arena->Content->stateContent());
        Expedition->begin(4242, 0, 0);
        Expedition->army.clear();
        ei::arena::Entry* Entry = Expedition->unit(Expedition->recruit(Hyenas, 0, 1));
        if (!TestNotNull(TEXT("a recruited hyena"), Entry)) return false;
        Entry->deployed = true;
        Entry->point = {25, 32};
        Mode->Arena->Run = std::move(Expedition);
        auto& Board = Mode->Arena->Boards[0];
        Board = std::make_unique<FEIArenaBoard>();
        Board->Player = 0;
        const auto Standing = [&Board]() -> AEIUnit*
        {
            for (const auto& A : Board->Actors) if (A->Placement.Core.team == 0) return A->Unit.Get();
            return nullptr;
        };
        Mode->ReconcileBoard(*Board, false);
        AEIUnit* First = Standing();
        if (!TestNotNull(TEXT("the hyena stands on the board"), First)) return false;
        const TWeakObjectPtr<AEIUnit> Old(First);
        const float OldHealth = First->Stats.MaxHP;
        Mode->ReconcileBoard(*Board, false);
        TestTrue(TEXT("an unchanged hyena keeps its body"), Standing() == First);
        Entry->rank = 1;  // the merge: the same unit and prototype, a rank up
        Mode->ReconcileBoard(*Board, false);
        AEIUnit* Raised = Standing();
        if (!TestNotNull(TEXT("the combined hyena stands there"), Raised)) return false;
        TestTrue(TEXT("with a new body (before: the old one was kept)"), Raised != First && !Old.IsValid());
        TestTrue(FString::Printf(TEXT("and its new rank's health, %.1f after %.1f (before: the old rank's)"), Raised->Stats.MaxHP, OldHealth),
            Raised->Stats.MaxHP > OldHealth);

        // AUD-eb57673: the hit that kills it still shows its number over the corpse, whose marker is gone. Before, the
        // overlay left a dead fighter out altogether (overlayParts is what SEIArenaHealth::OnPaint draws by).
        Board->bFighting = true;
        const int32 Numbers = Raised->FlyingNumbersAdded;
        const auto Before = ei::arena::ui::overlayParts(!Raised->IsHidden(), Raised->IsAlive(), Raised->HP);
        TestTrue(TEXT("alive: the marker and the numbers"), Before.marker && Before.numbers);
        Raised->TakeDamage(Raised->Stats.MaxHP * 100.0f, FDamageEvent(), nullptr, nullptr);
        if (!TestFalse(TEXT("the hit kills it"), Raised->IsAlive())) return false;
        TestTrue(TEXT("its number is added"), Raised->FlyingNumbersAdded > Numbers && !Raised->FlyingNumbers.IsEmpty());
        const auto After = ei::arena::ui::overlayParts(!Raised->IsHidden(), Raised->IsAlive(), Raised->HP);
        TestTrue(TEXT("the shown corpse keeps its numbers (before: none)"), After.numbers);
        TestFalse(TEXT("and has no marker"), After.marker);
        Board->bFighting = false;
        Board->bFinished = true;
    }

    // AUD-5888554: the timed autosave runs only while the run prepares. Before, a fight or a finished run was written
    // again every five seconds.
    const FString SaveFile = EIArenaSave::Path(0);
    TArray<uint8> KeptSave;
    const bool bHadSave = FFileHelper::LoadFileToArray(KeptSave, *SaveFile);
    ON_SCOPE_EXIT
    {
        if (bHadSave) FFileHelper::SaveArrayToFile(KeptSave, *SaveFile); else IFileManager::Get().Delete(*SaveFile);
    };
    Mode->Arena->bLanding = false;
    Mode->Arena->SaveWait = 0;
    const auto Seconds = [&](const char* Stage, int32 Quarters) -> int32
    {
        Mode->Run()->stage = Stage;
        const int32 Saves = Mode->Arena->Saves;
        for (int32 I = 0; I < Quarters; ++I)
        {
            Mode->Arena->LastReal = FPlatformTime::Seconds() - 1.0;  // a quarter of a second, the most a frame counts
            Mode->Tick(0.25f);
        }
        return Mode->Arena->Saves - Saves;
    };
    TestEqual(TEXT("a won run is not saved again in 12 seconds (before: twice)"), Seconds("won", 48), 0);
    TestEqual(TEXT("nor is a fight"), Seconds("fight", 48), 0);
    TestEqual(TEXT("a preparing run is saved once in 6 seconds"), Seconds("prepare", 24), 1);
    Mode->Arena->bLanding = true;
    return !HasAnyErrors();
}

#endif
