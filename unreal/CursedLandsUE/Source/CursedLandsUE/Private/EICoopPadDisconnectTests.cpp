#if WITH_DEV_AUTOMATION_TESTS
// PAR-9c5613f: pad_field.gd _on_connection logs "Controller disconnected" on every peer with a world (game.hud.log_msg)
// and pauses only a single-player game. UEIGamepadSubsystem::OnConnection needed the host's AEIPlayerController and
// AEIPlayGameMode, so a co-op guest's seat never said it. It now writes through the seat's FieldSeatMessage.
#include "EICoopSessionPlayerController.h"
#include "EIGamepadSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopPadDisconnectNoticeTest, "CursedLands.Coop.Architecture.PadDisconnectNotice",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopPadDisconnectNoticeTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    const FString Line = EIText::T(TEXT("Controller disconnected"));
    const auto Seat = [&](bool bHost) -> bool
    {
        const TCHAR* Name = bHost ? TEXT("host") : TEXT("guest");
        const auto Say = [Name](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Name, What); };
        UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!TestNotNull(*Say(TEXT("isolated world")), World)) return false;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(GI);
        ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
        // The host's world runs the campaign mode; a guest's has none, only the field's game state and its seat.
        const FURL URL(nullptr, bHost ? TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode") : TEXT("/Engine/Maps/Entry"), TRAVEL_Absolute);
        if (bHost && !TestTrue(*Say(TEXT("campaign mode installed")), World->SetGameMode(URL))) return false;
        World->InitializeActorsForPlay(URL);
        AEIPlayGameState* GS = World->GetGameState<AEIPlayGameState>();
        if (!GS) GS = World->SpawnActor<AEIPlayGameState>();
        if (!TestTrue(*Say(TEXT("the field's game state")), GS && World->GetGameState<AEIPlayGameState>() == GS)) return false;
        AEICampaignViewController* PC = bHost ? static_cast<AEICampaignViewController*>(World->SpawnActor<AEIPlayerController>())
            : static_cast<AEICampaignViewController*>(World->SpawnActor<AEICoopSessionPlayerController>());
        if (!TestTrue(*Say(TEXT("the seat is the world's player")), PC && World->GetFirstPlayerController() == PC)) return false;
        TestEqual(*Say(TEXT("only the host's world has the mode")), World->GetAuthGameMode<AEIPlayGameMode>() != nullptr, bHost);
        UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(World);
        if (!TestNotNull(*Say(TEXT("the seat's pad")), Pad)) return false;
        const auto Count = [&] { int32 N = 0; for (const FEIMessage& M : GS->Messages) N += M.Text == Line ? 1 : 0; return N; };
        const auto Unplug = [&](bool bConnected)
        {
            Pad->OnConnection(bConnected ? EInputDeviceConnectionState::Connected : EInputDeviceConnectionState::Disconnected,
                FPlatformUserId::CreateFromInternalId(0), FInputDeviceId::CreateFromInternalId(5));
        };
        Pad->State.device = 5;
        Pad->State.config.enabled = true;
        Pad->State.driving = false;
        Unplug(false);
        TestEqual(*Say(TEXT("not while the mouse drives")), Pad->DisconnectNotices, 0);
        Pad->State.driving = true;
        Unplug(true);
        TestEqual(*Say(TEXT("not when a pad connects")), Pad->DisconnectNotices, 0);
        Unplug(false);
        TestEqual(*Say(TEXT("the driving pad's loss is told")), Pad->DisconnectNotices, 1);
        TestEqual(*Say(TEXT("in the seat's own log, once")), Count(), 1);
        return true;
    };
    return Seat(true) && Seat(false);
}
#endif
