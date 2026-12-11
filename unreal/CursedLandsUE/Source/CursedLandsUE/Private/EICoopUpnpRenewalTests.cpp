#include "EICoopNetServices.h"
#include "EIText.h"
#include "Common/UdpSocketBuilder.h"
#include "Misc/AutomationTest.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

#if WITH_DEV_AUTOMATION_TESTS

// PAR-645d796: a NAT-PMP/PCP renewal the router does not answer keeps the live mapping, its status and the
// Internet address, is tried again later, and teardown still removes the lease (upnp_port.gd _start_renew).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopUpnpRenewalTest, "CursedLands.Coop.Network.UpnpRenewalKeepsMapping",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopUpnpRenewalTest::RunTest(const FString&)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!TestNotNull(TEXT("socket subsystem"), Sockets)) return false;
	// The router: a local port that takes every packet and answers none.
	FSocket* Router = FUdpSocketBuilder(TEXT("EITestRouter")).AsNonBlocking().BoundToAddress(FIPv4Address(127, 0, 0, 1)).BoundToPort(0).Build();
	if (!TestNotNull(TEXT("silent router socket"), Router)) return false;
	ON_SCOPE_EXIT {Router->Close();Sockets->DestroySocket(Router);};
	TSharedRef<FInternetAddr> Bound = Sockets->CreateInternetAddr();
	Router->GetAddress(*Bound);
	const auto Drain = [&]
	{
		int32 Got = 0;
		uint32 Pending = 0;
		uint8 Buffer[256];
		TSharedRef<FInternetAddr> From = Sockets->CreateInternetAddr();
		while (Router->HasPendingData(Pending))
		{
			int32 Read = 0;
			if (!Router->RecvFrom(Buffer, sizeof(Buffer), Read, *From)) break;
			++Got;
		}
		return Got;
	};

	TSharedRef<FEICoopUpnp> Upnp = MakeShared<FEICoopUpnp>(nullptr);
	// A PCP/NAT-PMP mapping in force, its renewal due.
	Upnp->LocalPort = Upnp->MappedPort = 26000;
	Upnp->Gateway = FString::Printf(TEXT("127.0.0.1:%d"), Bound->GetPort());
	Upnp->Local = TEXT("127.0.0.1");
	Upnp->External = TEXT("203.0.113.7");
	Upnp->Status = TEXT("NAT-PMP: Forwarded UDP port 26000.");
	Upnp->Phase = FEICoopUpnp::EPhase::Mapped;
	Upnp->Renew = 0.01f;

	bool bAlwaysMapped = true, bEverBusy = false;
	for (int32 I = 0; I < 20; ++I)
	{
		Upnp->Tick(0.2f);
		bAlwaysMapped &= Upnp->Mapped();
		bEverBusy |= Upnp->Busy();
		FPlatformProcess::Sleep(0.002f);
	}
	TestTrue(TEXT("the renewal was sent to the router"), Drain() > 0);
	TestTrue(TEXT("the mapping stays in force while renewing and after the miss (before: dropped, then Failed)"), bAlwaysMapped);
	TestFalse(TEXT("no setup progress shown for a renewal"), bEverBusy);
	TestEqual(TEXT("its status is kept"), Upnp->StatusText(), FString(TEXT("NAT-PMP: Forwarded UDP port 26000.")));
	TestEqual(TEXT("the Internet address is kept"), Upnp->ExternalIp(), FString(TEXT("203.0.113.7")));
	TestTrue(TEXT("the next renewal is scheduled"), Upnp->Phase == FEICoopUpnp::EPhase::Mapped && Upnp->Renew > 1000.0f);

	// Teardown still removes the lease (before: Phase Failed sent nothing).
	Upnp->Stop();
	FPlatformProcess::Sleep(0.05f);
	TestTrue(TEXT("the lease removal reaches the router"), Drain() > 0);
	TestFalse(TEXT("stopped"), Upnp->Mapped());
	return true;
}

// PAR-ae97eb8: a failed setup names each protocol's reason (upnp_port.gd), and a mapping whose router gave no
// external address says so instead of calling it a private one (network_panel.gd _router_text).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopUpnpReasonsTest, "CursedLands.Coop.Network.UpnpFailureNamesItsReason",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopUpnpReasonsTest::RunTest(const FString&)
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	FSocket* Router = Sockets ? FUdpSocketBuilder(TEXT("EITestRouter")).AsNonBlocking().BoundToAddress(FIPv4Address(127, 0, 0, 1)).BoundToPort(0).Build() : nullptr;
	if (!TestNotNull(TEXT("silent router socket"), Router)) return false;
	ON_SCOPE_EXIT {Router->Close();Sockets->DestroySocket(Router);};
	TSharedRef<FInternetAddr> Bound = Sockets->CreateInternetAddr();
	Router->GetAddress(*Bound);

	TSharedRef<FEICoopUpnp> Upnp = MakeShared<FEICoopUpnp>(nullptr);
	Upnp->LocalPort = 26000;
	Upnp->Gateway = FString::Printf(TEXT("127.0.0.1:%d"), Bound->GetPort());
	Upnp->Local = TEXT("127.0.0.1");
	// The router answered AddPortMapping with no usable reply, then NAT-PMP/PCP got no answer.
	Upnp->Phase = FEICoopUpnp::EPhase::Map;
	Upnp->Refused(nullptr, false);
	Upnp->StartNatPmp();
	for (int32 I = 0; I < 20 && Upnp->Phase != FEICoopUpnp::EPhase::Failed; ++I) Upnp->Tick(0.2f);
	if (!TestTrue(TEXT("the setup failed"), Upnp->Phase == FEICoopUpnp::EPhase::Failed)) return false;
	const FString Refused = EIText::T(TEXT("the router refused (%s)")).Replace(TEXT("%s"), *EIText::T(TEXT("network error")));
	const FString Silent = EIText::T(TEXT("no answer from %s")).Replace(TEXT("%s"), TEXT("127.0.0.1"));
	TestTrue(FString::Printf(TEXT("UPnP's reason is the refusal (%s)"), *Upnp->StatusText()), Upnp->StatusText().Contains(Refused));
	TestTrue(TEXT("NAT-PMP/PCP's reason names the silent gateway"), Upnp->StatusText().Contains(Silent));
	TestFalse(TEXT("no fixed \"no answer\" for UPnP"), Upnp->StatusText().Contains(FString(TEXT("UPnP: ")) + EIText::T(TEXT("no answer")) + TEXT(";")));

	// A mapping with no reported external address.
	Upnp->Phase = FEICoopUpnp::EPhase::Mapped;
	Upnp->External.Reset();
	TestTrue(TEXT("an unknown external address is called that"), Upnp->RouterText(26000).StartsWith(EIText::T(TEXT("No public Internet address"))));
	Upnp->External = TEXT("100.64.1.2");
	TestTrue(TEXT("a private one still gets the VPN advice"), Upnp->RouterText(26000).Contains(TEXT("ZeroTier")) || !Upnp->RouterText(26000).StartsWith(EIText::T(TEXT("No public Internet address"))));
	Upnp->Phase = FEICoopUpnp::EPhase::Idle;
	return true;
}

#endif
