#if WITH_DEV_AUTOMATION_TESTS
// AUD-ee8940c: the torch sound asked IsObjectHidden, and RemoveObject takes the object's row, which then answered "not
// hidden": a removed torch went on sounding (and one removed while hidden came back on). The tick now keeps a torch
// sounding only while its row is there and not hidden (UEIScriptSubsystem::ShowsObject). Hide and Show on a torch
// that stays is the control; a load's removals drop the rows the same way (EIScriptSave), so they stop it too.
#include "EIAudioSubsystem.h"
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
#endif
