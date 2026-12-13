#if WITH_DEV_AUTOMATION_TESTS
// AUD-ee8940c: the torch sound asked IsObjectHidden, and RemoveObject takes the object's row, which then answered "not
// hidden": a removed torch went on sounding (and one removed while hidden came back on). The tick now keeps a torch
// sounding only while its row is there and not hidden (UEIScriptSubsystem::ShowsObject). Hide and Show on a torch
// that stays is the control; a load's removals drop the rows the same way (EIScriptSave), so they stop it too.
#include "EIAudioSubsystem.h"
#include "EIPlayGameMode.h"
#include "Components/AudioComponent.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITorchRemovedTest, "CursedLands.Campaign.Audio.RemovedTorchSilent",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITorchRemovedTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    if (!TestTrue(TEXT("the script and the audio"), Script && Audio)) return false;

    // Two torches of the map, both with their object rows.
    Script->Objects.Add(501).Name = TEXT("torch a");
    Script->Objects.Add(502).Name = TEXT("torch b");
    Audio->Torches.Reset();
    for (const int64 Id : {501, 502})
    {
        UEIAudioSubsystem::FTorch& T = Audio->Torches.AddDefaulted_GetRef();
        T.Id = Id;
        T.Wav = TEXT("ambient\\fire.wav");
    }
    const auto Shown = [&](int64 Id) { const auto* T = Audio->Torches.FindByPredicate([Id](const auto& R) { return R.Id == Id; }); return T && T->bShown; };
    Audio->TickTorches();
    TestTrue(TEXT("both torches sound"), Shown(501) && Shown(502));

    // RemoveObject takes 501's row: its sound stops (before: it went on).
    const int32 Stops = Audio->TorchStops;
    Script->Objects.Remove(501);
    Audio->TickTorches();
    TestFalse(TEXT("a removed torch is silent"), Shown(501));
    TestEqual(TEXT("its loop stopped once"), Audio->TorchStops, Stops + 1);
    TestTrue(TEXT("the other one sounds on"), Shown(502));

    // Control: Hide and Show on the torch that stays.
    Script->Objects[502].bHidden = true;
    Audio->TickTorches();
    TestFalse(TEXT("a hidden torch is silent"), Shown(502));
    Script->Objects[502].bHidden = false;
    Audio->TickTorches();
    TestTrue(TEXT("shown again it sounds"), Shown(502));
    TestFalse(TEXT("the removed one stays silent"), Shown(501));

    // A map with no script rows keeps every torch (no script to remove one).
    Script->Objects.Reset();
    TestTrue(TEXT("no object rows: shown"), Script->ShowsObject(501));
    return !HasAnyErrors();
}
// PAR-14f779f: the game-over box left the zone's ambience loops playing and its terrain ambience and random sources
// firing behind it (the paused world still ticks them for GH-222). ei-rebuild BattleScreen::GameOver stops them all.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGameOverSilenceTest, "CursedLands.Campaign.Audio.GameOverSilence",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGameOverSilenceTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("the audio"), Audio)) return false;
    // Two of the zone's loops (an ambience voice, a torch), and the ambience clocks running.
    for (int32 I = 0; I < 2; ++I) Audio->ZoneLoops.Add(NewObject<UAudioComponent>(World));
    Audio->AmbientAcc = Audio->RandomAcc = 0.0;
    Audio->TickZoneAmbience(0.03, 0.03);
    TestTrue(TEXT("before: the terrain and random clocks run"), Audio->AmbientAcc > 0.0 && Audio->RandomAcc > 0.0);
    Audio->AmbientAcc = Audio->RandomAcc = 0.0;
    // The single-player party wipe's box (AEIPlayGameMode::GameOver, not a co-op session) silences the zone first.
    AEIPlayGameMode* Mode = World->SpawnActor<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("a single-player play mode"), Mode)) return false;
    Mode->GameOver(TEXT("game_over"), TEXT("game_over_msg"), false);
    TestTrue(TEXT("the game-over box silences the zone"), Mode->IsGameOver() && Audio->bGameOverSilent);
    TestEqual(TEXT("the game-over box stops every zone loop (before: they played on)"), Audio->GameOverLoopsStopped, 2);
    TestEqual(TEXT("and holds none"), Audio->ZoneLoops.Num(), 0);
    Audio->TickZoneAmbience(0.03, 0.03);
    TestTrue(TEXT("the terrain ambience and random sources stay silent (before: ticked on through the pause)"),
        Audio->AmbientAcc == 0.0 && Audio->RandomAcc == 0.0);
    return !HasAnyErrors();
}
// AUD-324fc65: 0x6b9ad0 keeps a source within 1 mm of its outer radius silent (the original's cap); at the exact radius
// the port fired with the unscaled intervals.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRandomSourceMarginTest, "CursedLands.Campaign.Audio.RandomSourceSilentAtItsOuterRadius",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRandomSourceMarginTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("the audio subsystem"), Audio)) return false;
    Audio->ListenerAt = FVector::ZeroVector;
    const double Now = World->GetRealTimeSeconds();
    // One source 100-300 ms apart, silent beyond 20 m and at full rate inside 10 m, last heard 400 ms ago: due at once
    // inside its inner radius, never at or past its outer one. Returns how many times it played in one tick.
    const auto Plays = [&](float DistanceM) -> int32
    {
        Audio->RandomSources.Reset();
        UEIAudioSubsystem::FRandomSource& R = Audio->RandomSources.AddDefaulted_GetRef();
        R.Waves.Add(TEXT("ambient\\fire.wav"));
        R.At = FVector(double(DistanceM) * 100.0, 0.0, 0.0);
        R.Inner = 10.0f;
        R.Outer = 20.0f;
        R.MinMs = 100.0f;
        R.MaxMs = 300.0f;
        R.Last = Now - 0.4;
        const int32 Before = Audio->MobRandomPlays;
        Audio->TickRandomSources();
        return Audio->MobRandomPlays - Before;
    };
    TestEqual(TEXT("control: a source 5 m away with 400 ms elapsed plays"), Plays(5.0f), 1);
    TestEqual(TEXT("19.99 m: slowed past 255 times, silent"), Plays(19.99f), 0);
    TestEqual(TEXT("exactly 20 m is silent (before: it played with the unscaled intervals)"), Plays(20.0f), 0);
    TestEqual(TEXT("20.01 m is silent"), Plays(20.01f), 0);
    Audio->RandomSources.Reset();
    return !HasAnyErrors();
}

#endif
