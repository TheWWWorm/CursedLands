#if WITH_DEV_AUTOMATION_TESTS
// AUD-c20e20c: a typed port, 27015 included, is the port the guest connects to; only a bare host takes Autochess's 27016.
#include "EIArenaOnline.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/PlatformProcess.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaJoinPortTest, "CursedLands.Arena.Online.JoinKeepsAnExplicitPort",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaJoinPortTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance()) {Game = W->GetGameInstance(); break;}
    auto* Online = Game ? Game->GetSubsystem<UEIArenaOnline>() : nullptr;
    ISocketSubsystem* Net = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
    if (!TestTrue(TEXT("the Autochess connection and sockets"), Online && Net && !Online->Active())) return false;
    ON_SCOPE_EXIT { Online->Close(); };

    const auto Listen = [Net](int32 Port) -> FSocket*
    {
        FSocket* S = Net->CreateSocket(NAME_Stream, TEXT("EIJoinPortProbe"), false);
        if (!S) return nullptr;
        TSharedRef<FInternetAddr> At = Net->CreateInternetAddr();
        bool bIp = false;
        At->SetIp(TEXT("127.0.0.1"), bIp);
        At->SetPort(Port);
        S->SetNonBlocking(true);
        if (!bIp || !S->Bind(*At) || !S->Listen(4)) {Net->DestroySocket(S); return nullptr;}
        return S;
    };
    const auto Reached = [](FSocket* S)
    {
        const double End = FPlatformTime::Seconds() + 2.0;
        bool bPending = false;
        while (FPlatformTime::Seconds() < End)
        {
            if (S->HasPendingConnection(bPending) && bPending) return true;
            FPlatformProcess::Sleep(0.01f);
        }
        return false;
    };
    struct FCase {const TCHAR* Address; int32 Port;};
    // The typed 27015 (before: rewritten to 27016), a bare host (Autochess's own 27016), another typed port.
    for (const FCase& Case : {FCase{TEXT("127.0.0.1:27015"), 27015}, FCase{TEXT("127.0.0.1"), 27016}, FCase{TEXT("127.0.0.1:27020"), 27020}})
    {
        FSocket* Host = Listen(Case.Port);
        if (!TestNotNull(FString::Printf(TEXT("a listener on %d (port free)"), Case.Port), Host)) return false;
        FString Error;
        TestTrue(FString::Printf(TEXT("%s joins"), Case.Address), Online->Join(Case.Address, Error));
        TestTrue(FString::Printf(TEXT("%s connects to port %d"), Case.Address, Case.Port), Reached(Host));
        Online->Close();
        Net->DestroySocket(Host);
    }
    return !HasAnyErrors();
}
#endif
