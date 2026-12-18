// LAN discovery, the optional internet directory and router port forwarding.
#include "EICoopNetServices.h"
#include "EILmp.h"
#include "EIArenaOnline.h"
#include "EICoopFrontend.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Common/UdpSocketBuilder.h"
#include "Dom/JsonObject.h"
#include "HttpModule.h"
#include "Interfaces/IHttpResponse.h"
#include "IPAddress.h"
#include "Misc/CommandLine.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "EIFormats_upnp.h"
#include "Misc/FileHelper.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <winsock2.h>
#include <iphlpapi.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

namespace
{
int64 NowMs() {return int64(FPlatformTime::Seconds() * 1000.0);}
ISocketSubsystem* Net() {return ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);}
std::string Narrow(const FString& S) {return TCHAR_TO_UTF8(*S);}
FString Wide(const std::string& S) {return UTF8_TO_TCHAR(S.c_str());}
// The IPv4 routing table (UpnpPort.default_gateway): GetIpForwardTable on Windows, /proc/net/route on Linux.
std::vector<ei::upnp::Route> RoutingTable()
{
	std::vector<ei::upnp::Route> Out;
#if PLATFORM_WINDOWS
	ULONG Size = 0;
	if (::GetIpForwardTable(nullptr, &Size, 0) == ERROR_INSUFFICIENT_BUFFER && Size > 0)
	{
		TArray<uint8> Buffer;
		Buffer.SetNumZeroed(int32(Size));
		PMIB_IPFORWARDTABLE Table = reinterpret_cast<PMIB_IPFORWARDTABLE>(Buffer.GetData());
		if (::GetIpForwardTable(Table, &Size, 0) == NO_ERROR)
		{
			const auto Host = [](DWORD Net) { return uint32(ntohl(Net)); };
			for (DWORD I = 0; I < Table->dwNumEntries; ++I)
			{
				const MIB_IPFORWARDROW& R = Table->table[I];
				ei::upnp::Route Row;
				Row.destination = Host(R.dwForwardDest);
				Row.mask = Host(R.dwForwardMask);
				Row.gateway = Host(R.dwForwardNextHop);
				Row.metric = uint32(R.dwForwardMetric1);
				Row.viaGateway = R.dwForwardType == MIB_IPROUTE_TYPE_INDIRECT;
				Out.push_back(Row);
			}
		}
	}
#elif PLATFORM_LINUX || PLATFORM_ANDROID
	FString Text;
	if (FFileHelper::LoadFileToString(Text, TEXT("/proc/net/route"))) Out = ei::upnp::procRoutes(Narrow(Text));
#endif
	return Out;
}

TArray<FString> LocalIpv4()
{
	TArray<FString> Out;
	TArray<TSharedPtr<FInternetAddr>> Addresses;
	if (auto* Sockets = Net(); Sockets && Sockets->GetLocalAdapterAddresses(Addresses))
		for (const auto& A : Addresses)
		{
			const FString Ip = A->ToString(false);
			if (A->GetProtocolType() == FNetworkProtocolTypes::IPv4 && !Ip.StartsWith(TEXT("127."))) Out.AddUnique(Ip);
		}
	return Out;
}
}  // namespace

// ---------------------------------------------------------------- LAN
FEICoopLan::~FEICoopLan() {Close(Answering);Close(Asking);}
int32 FEICoopLan::Port()
{
	int32 Value = ei::netmenu::LanPort;
	FParse::Value(FCommandLine::Get(), TEXT("EILanPort="), Value);
	return Value;
}
void FEICoopLan::Close(FSocket*& Socket)
{
	if (Socket)
	{
		Socket->Close();
		if (auto* Sockets = Net()) Sockets->DestroySocket(Socket);
	}
	Socket = nullptr;
}
bool FEICoopLan::Listen()
{
	Close(Answering);
	// A second host on this computer: that game is joined by address only.
	Answering = FUdpSocketBuilder(TEXT("EICoopLanHost")).AsNonBlocking().BoundToAddress(FIPv4Address::Any).BoundToPort(Port()).Build();
	Token = FString::Printf(TEXT("%08x"), FMath::Rand() & 0x7fffffff);
	if (!Answering) UE_LOG(LogTemp, Warning, TEXT("LanDiscovery: port %d is in use; this game is not listed on the local network."), Port());
	return Answering != nullptr;
}
void FEICoopLan::Stop() {Close(Answering);}
void FEICoopLan::Scan(bool bOn)
{
	if (bOn == (Asking != nullptr)) return;
	Close(Asking);
	List.clear();
	Sent.clear();
	if (bOn)
	{
		Asking = FUdpSocketBuilder(TEXT("EICoopLanClient")).AsNonBlocking().AsReusable().WithBroadcast().BoundToAddress(FIPv4Address::Any).BoundToPort(0).Build();
		Clock = 0;
	}
}
void FEICoopLan::Tick(float DeltaSeconds)
{
	auto* Sockets = Net();
	if (!Sockets) return;
	uint8 Buffer[2048];
	TSharedRef<FInternetAddr> From = Sockets->CreateInternetAddr();
	if (Answering)
	{
		uint32 Pending = 0;
		while (Answering->HasPendingData(Pending))
		{
			int32 Read = 0;
			if (!Answering->RecvFrom(Buffer, sizeof(Buffer), Read, *From)) break;
			int64_t T = 0;int N = 0;
			if (!ei::netmenu::decodeQuery(std::vector<uint8_t>(Buffer, Buffer + Read), T, N)) continue;
			auto* Fe = Frontend.Get();
			const auto* Chess = Fe ? Fe->GetGameInstance()->GetSubsystem<UEIArenaOnline>() : nullptr;
			if (!Fe || (!Fe->IsHosting() && !(Chess && Chess->IsHost()))) continue;
			const auto Bytes = ei::netmenu::encodeAnswer(Fe->HostInfo(), T, N, Narrow(Token));
			int32 Written = 0;
			Answering->SendTo(Bytes.data(), int32(Bytes.size()), Written, *From);
			++Answers;
		}
	}
	if (!Asking) return;
	Clock -= DeltaSeconds;
	if (Clock <= 0)
	{
		Clock = float(ei::netmenu::LanEveryMs) / 1000.0f;
		const int N = FMath::Rand() & 0xffff;
		const int64 Now = NowMs();
		Sent[N] = Now;
		while (Sent.size() > 64) Sent.erase(Sent.begin());
		const auto Packet = ei::netmenu::encodeQuery(Now, N);
		std::vector<std::string> Locals, Direct;
		for (const FString& Ip : LocalIpv4()) Locals.push_back(Narrow(Ip));
		if (const auto* Fe = Frontend.Get())
			for (const FString& A : Fe->Book)
				if (const auto Parsed = ei::netmenu::parseAddress(Narrow(A)); Parsed.valid) Direct.push_back(Parsed.host);
		for (const std::string& Target : ei::netmenu::lanTargets(Locals, Direct))
		{
			TSharedRef<FInternetAddr> To = Sockets->CreateInternetAddr();
			bool bValid = false;
			To->SetIp(*Wide(Target), bValid);
			if (!bValid) continue;
			To->SetPort(Port());
			int32 Written = 0;
			Asking->SendTo(Packet.data(), int32(Packet.size()), Written, *To);
		}
	}
	uint32 Pending = 0;
	const int64 Now = NowMs();
	while (Asking->HasPendingData(Pending))
	{
		int32 Read = 0;
		if (!Asking->RecvFrom(Buffer, sizeof(Buffer), Read, *From)) break;
		if (const auto Game = ei::netmenu::decodeAnswer(std::vector<uint8_t>(Buffer, Buffer + Read), Narrow(From->ToString(false)), Now, Sent))
		{
			List.hear(*Game, Now);
			++Heard;
		}
	}
	List.forget(Now);
}
TArray<ei::netmenu::Game> FEICoopLan::Games(int32 Column, bool bDescending) const
{
	TArray<ei::netmenu::Game> Out;
	std::vector<std::string> Bases;
	if (Column == 2)
		if (const auto* Lmp = UEILmpSubsystem::Get(Frontend.Get()))
			for (const auto& Base : Lmp->Bases()) Bases.push_back(Narrow(Base));
	for (const auto& G : List.list(Column, bDescending, Bases)) Out.Add(G);
	return Out;
}
TOptional<ei::netmenu::Game> FEICoopLan::GameAt(const FString& Address) const
{
	const auto Parsed = ei::netmenu::parseAddress(Narrow(Address));
	if (!Parsed.valid) return {};
	if (const auto* G = List.at(Parsed.host, Parsed.port)) return *G;
	return {};
}

// ---------------------------------------------------------------- directory
void FEICoopDirectory::Drop(TSharedPtr<IHttpRequest, ESPMode::ThreadSafe>& Request)
{
	if (Request.IsValid())
	{
		Request->OnProcessRequestComplete().Unbind();
		Request->CancelRequest();
		Request.Reset();
	}
}
void FEICoopDirectory::Refresh(const FString& Url)
{
	const std::string Clean = ei::netmenu::cleanUrl(Narrow(Url));
	// InternetDirectory.browse: the outstanding request goes; its reply can no longer replace these rows.
	Drop(BrowseRequest);
	BrowseSlot.cancel();
	Games.Reset();
	bBusy = false;
	if (Clean.empty())
	{
		Status = EIText::T(TEXT("Enter a directory URL first."));
		return;
	}
	Status = EIText::T(TEXT("Looking for internet games…"));
	bBusy = true;
	auto Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Wide(Clean) + TEXT("/v1/games"));
	Request->SetVerb(TEXT("GET"));
	Request->SetTimeout(8.0f);
	TWeakPtr<FEICoopDirectory> Weak = AsShared();
	const uint64 Ticket = BrowseSlot.begin();
	BrowseRequest = Request;
	Request->OnProcessRequestComplete().BindLambda([Weak, Ticket](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		auto Self = Weak.Pin();
		if (!Self || !Self->BrowseSlot.current(Ticket)) return;  // a later refresh replaced it
		Self->BrowseRequest.Reset();
		Self->bBusy = false;
		Self->Games.Reset();
		TSharedPtr<FJsonObject> Json;
		const bool bGood = bOk && Response.IsValid() && Response->GetResponseCode() == 200 && Response->GetContentLength() <= 524288 &&
			FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Json) && Json.IsValid();
		double Version = 0;
		const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
		if (!bGood || !Json->TryGetNumberField(TEXT("version"), Version) || Version != 1 || !Json->TryGetArrayField(TEXT("games"), Rows))
		{
			Self->Status = EIText::T(TEXT("Could not reach the game directory."));
			return;
		}
		for (int32 I = 0; I < Rows->Num() && I < 512; ++I)
		{
			const TSharedPtr<FJsonObject>* Row = nullptr;
			if (!(*Rows)[I]->TryGetObject(Row)) continue;
			ei::netmenu::DirectoryRecord R;
			FString A, N, M, B, Q;
			bool bAll = (*Row)->TryGetStringField(TEXT("address"), A);
			(*Row)->TryGetStringField(TEXT("name"), N);(*Row)->TryGetStringField(TEXT("mode"), M);(*Row)->TryGetStringField(TEXT("base"), B);(*Row)->TryGetStringField(TEXT("quest"), Q);
			(*Row)->TryGetNumberField(TEXT("players"), R.players);(*Row)->TryGetNumberField(TEXT("max"), R.max);(*Row)->TryGetNumberField(TEXT("protocol"), R.protocol);(*Row)->TryGetBoolField(TEXT("pw"), R.pw);
			if (!bAll) continue;
			R.address = Narrow(A);R.name = Narrow(N);R.mode = Narrow(M);R.base = Narrow(B);R.quest = Narrow(Q);
			if (const auto Game = ei::netmenu::directoryGame(R)) Self->Games.Add(*Game);
		}
		Self->Games.Sort([](const ei::netmenu::Game& X, const ei::netmenu::Game& Y) {return X.name < Y.name;});
		Self->Status = EIText::T(TEXT("Internet games: %d")).Replace(TEXT("%d"), *FString::FromInt(Self->Games.Num()));
	});
	if (!Request->ProcessRequest())
	{
		BrowseRequest.Reset();
		BrowseSlot.cancel();
		bBusy = false;
		Status = EIText::T(TEXT("Could not reach the game directory."));
	}
}
void FEICoopDirectory::Release()
{
	// A publication still on its way can no longer install its lease (InternetDirectory cancels it).
	Drop(PublishRequest);
	PublishSlot.cancel();
	bPublishing = false;
	if (!Id.IsEmpty() && !PublishUrl.IsEmpty())
	{
		// The short server lease expires even if removal cannot be delivered.
		auto Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(PublishUrl + TEXT("/v1/games/") + Id);
		Request->SetVerb(TEXT("DELETE"));
		Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + Token);
		Request->SetTimeout(8.0f);
		Request->ProcessRequest();
	}
	Id.Reset();
	Token.Reset();
}
void FEICoopDirectory::ReloadPublishing()
{
	Release();
	PublishUrl.Reset();
	Next = 0;
	if (const auto* Fe = Frontend.Get(); Fe && Fe->bDirectoryPublic)
		PublishUrl = Wide(ei::netmenu::cleanUrl(Narrow(Fe->DirectoryUrl)));
}
void FEICoopDirectory::Tick(float DeltaSeconds)
{
	auto* Fe = Frontend.Get();
	if (!Fe || PublishUrl.IsEmpty()) return;
	if (!Fe->IsHosting())
	{
		Release();
		PublishUrl.Reset();
		return;
	}
	Next -= DeltaSeconds;
	if (Next > 0 || bPublishing) return;
	Next = 20;  // InternetDirectory.REFRESH_SECONDS
	const ei::netmenu::Game Info = Fe->HostInfo();
	TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
	Json->SetStringField(TEXT("name"), Wide(Info.name));Json->SetStringField(TEXT("mode"), Wide(Info.mode));Json->SetStringField(TEXT("base"), Wide(Info.base));Json->SetStringField(TEXT("quest"), Wide(Info.quest));
	Json->SetNumberField(TEXT("players"), Info.players);Json->SetNumberField(TEXT("max"), Info.max);Json->SetBoolField(TEXT("pw"), Info.pw);Json->SetBoolField(TEXT("ws"), false);
	Json->SetNumberField(TEXT("port"), Info.port);Json->SetBoolField(TEXT("in_game"), Info.inGame);Json->SetNumberField(TEXT("protocol"), ei::netmenu::Protocol);
	Json->SetStringField(TEXT("address"), Fe->DirectoryAddress);
	if (!Id.IsEmpty()) {Json->SetStringField(TEXT("id"), Id);Json->SetStringField(TEXT("token"), Token);}
	FString Body;
	FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Body));
	auto Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(PublishUrl + TEXT("/v1/games"));
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Request->SetContentAsString(Body);
	Request->SetTimeout(8.0f);
	bPublishing = true;
	TWeakPtr<FEICoopDirectory> Weak = AsShared();
	const uint64 Ticket = PublishSlot.begin();
	PublishRequest = Request;
	Request->OnProcessRequestComplete().BindLambda([Weak, Ticket](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		auto Self = Weak.Pin();
		if (!Self || !Self->PublishSlot.current(Ticket)) return;  // publishing stopped or moved to another directory
		Self->PublishRequest.Reset();
		Self->bPublishing = false;
		++Self->Publications;
		TSharedPtr<FJsonObject> Reply;
		FString NewId, NewToken;
		const int32 Code = Response.IsValid() ? Response->GetResponseCode() : 0;
		if (bOk && Code == 200 && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Reply) && Reply.IsValid() &&
			Reply->TryGetStringField(TEXT("id"), NewId) && Reply->TryGetStringField(TEXT("token"), NewToken) &&
			ei::netmenu::hexId(Narrow(NewId), 32) && ei::netmenu::hexId(Narrow(NewToken), 64))
		{
			Self->Id = NewId;
			Self->Token = NewToken;
			Self->Status = EIText::T(TEXT("Your game is listed on the internet."));
		}
		else
		{
			if (Code == 403 || Code == 404) {Self->Id.Reset();Self->Token.Reset();}
			Self->Status = EIText::T(TEXT("Could not list your game. Check the directory and public address."));
		}
	});
	if (!Request->ProcessRequest())
	{
		PublishRequest.Reset();
		PublishSlot.cancel();
		bPublishing = false;
	}
}

// ---------------------------------------------------------------- router
FEICoopUpnp::~FEICoopUpnp() {CloseSocket();}
void FEICoopUpnp::CloseSocket()
{
	if (Socket)
	{
		Socket->Close();
		if (auto* Sockets = Net()) Sockets->DestroySocket(Socket);
	}
	Socket = nullptr;
}
void FEICoopUpnp::Start(int32 Port)
{
	if (Phase != EPhase::Idle && Phase != EPhase::Failed) return;
	LocalPort = Port;
	MappedPort = 0;
	External.Reset();
	Control.Reset();
	Attempts = 0;
	Clock = 0;
	// UpnpPort.default_gateway: the routing table's default route, else the LAN address with .1; the local address
	// is the one in the gateway's subnet (_local_ip_for). Before, the first adapter's address with .1 (AUD-3fbf6f2).
	std::vector<std::string> Locals;
	for (const FString& Ip : LocalIpv4()) Locals.push_back(Narrow(Ip));
	FParse::Value(FCommandLine::Get(), TEXT("EIUpnpGateway="), Gateway);
	if (Gateway.IsEmpty())
	{
		std::string Routed = ei::upnp::defaultGateway(RoutingTable());
		Gateway = Wide(Routed.empty() ? ei::upnp::fallbackGateway(Locals) : Routed);
	}
	Local = Locals.empty() ? FString() : Wide(ei::upnp::localFor(Narrow(Gateway), Locals));
	UpnpWhy.Reset();
	PmpWhy.Reset();
	Status = EIText::T(TEXT("UPnP: looking for the router…"));
	FString Location;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIUpnpLocation="), Location))
	{
		Phase = EPhase::Describe;
		auto Request = FHttpModule::Get().CreateRequest();
		Request->SetURL(Location);Request->SetVerb(TEXT("GET"));Request->SetTimeout(2.0f);
		TWeakPtr<FEICoopUpnp> Weak = AsShared();
		Request->OnProcessRequestComplete().BindLambda([Weak, Location](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
		{
			auto Self = Weak.Pin();
			if (!Self || Self->Phase != EPhase::Describe) return;
			const auto C = bOk && Response.IsValid() ? ei::upnp::control(Narrow(Response->GetContentAsString()), Narrow(Location)) : ei::upnp::Control{};
			if (!C.valid()) {Self->UpnpWhy = EIText::T(TEXT("no router with port forwarding"));Self->StartNatPmp();return;}
			Self->Control = Wide(C.url);Self->Service = Wide(C.service);
			Self->Phase = EPhase::Map;
			Self->Soap(TEXT("AddPortMapping"), Wide(ei::upnp::mapArguments(Self->LocalPort, Narrow(Self->Local))));
		});
		Request->ProcessRequest();
		return;
	}
	Phase = EPhase::Discover;
	Socket = FUdpSocketBuilder(TEXT("EICoopSsdp")).AsNonBlocking().WithBroadcast().BoundToAddress(FIPv4Address::Any).BoundToPort(0).Build();
	if (!Socket)
	{
		UpnpWhy = EIText::T(TEXT("no router answered (%s)")).Replace(TEXT("%s"), *EIText::T(TEXT("network error")));
		StartNatPmp();
	}
}
void FEICoopUpnp::Soap(const FString& Action, const FString& Arguments)
{
	auto Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(Control);
	Request->SetVerb(TEXT("POST"));
	Request->SetHeader(TEXT("Content-Type"), TEXT("text/xml; charset=\"utf-8\""));
	Request->SetHeader(TEXT("SOAPAction"), FString::Printf(TEXT("\"%s#%s\""), *Service, *Action));
	Request->SetContentAsString(Wide(ei::upnp::soapBody(Narrow(Service), Narrow(Action), Narrow(Arguments))));
	Request->SetTimeout(4.0f);
	TWeakPtr<FEICoopUpnp> Weak = AsShared();
	Request->OnProcessRequestComplete().BindLambda([Weak](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk) {if (auto Self = Weak.Pin()) Self->SoapDone(Response, bOk);});
	if (!Request->ProcessRequest()) {if (Phase == EPhase::Map) Refused(nullptr, false);StartNatPmp();}
}
// upnp_port.gd: "the router refused (%s)" with _why's reason, from the SOAP fault's UPnP error code.
void FEICoopUpnp::Refused(FHttpResponsePtr Response, bool bOk)
{
	FString Reason;
	if (!bOk || !Response.IsValid()) Reason = EIText::T(TEXT("network error"));
	else
	{
		const int Code = ei::upnp::soapErrorCode(Narrow(Response->GetContentAsString()));
		const FString Key = ei::upnp::refusalKey(Code) ? FString(UTF8_TO_TCHAR(ei::upnp::refusalKey(Code))) : FString();
		if (Key == TEXT("the port is mapped to another computer")) Reason = EIText::T(TEXT("the port is mapped to another computer"));
		else if (Key == TEXT("not authorised")) Reason = EIText::T(TEXT("not authorised"));
		else if (Key == TEXT("action failed")) Reason = EIText::T(TEXT("action failed"));
		else if (Key == TEXT("conflict")) Reason = EIText::T(TEXT("conflict"));
		else Reason = EIText::T(TEXT("error %d")).Replace(TEXT("%d"), *FString::FromInt(Code ? Code : Response->GetResponseCode()));
	}
	UpnpWhy = EIText::T(TEXT("the router refused (%s)")).Replace(TEXT("%s"), *Reason);
}
void FEICoopUpnp::SoapDone(FHttpResponsePtr Response, bool bOk)
{
	const bool bGood = bOk && Response.IsValid() && Response->GetResponseCode() == 200;
	if (Phase == EPhase::Map)
	{
		if (!bGood) {Refused(Response, bOk);StartNatPmp();return;}
		MappedPort = LocalPort;
		Phase = EPhase::External;
		Soap(TEXT("GetExternalIPAddress"), FString());
	}
	else if (Phase == EPhase::External)
	{
		if (bGood) External = Wide(ei::upnp::tagged(Narrow(Response->GetContentAsString()), "NewExternalIPAddress"));
		Phase = EPhase::Mapped;
		Status = FString::Printf(TEXT("UPnP: %s. %s"), *EIText::T(TEXT("Forwarded UDP port %d")).Replace(TEXT("%d"), *FString::FromInt(MappedPort)),
			*EIText::T(TEXT("Router forwarding is set; an internet connection has not been verified.")));
		if (auto* Fe = Frontend.Get()) Fe->UpnpText = Status;
	}
}
void FEICoopUpnp::StartNatPmp()
{
	CloseSocket();
	Control.Reset();
	if (Gateway.IsEmpty()) {PmpWhy = EIText::T(TEXT("no gateway"));Fail();return;}
	Socket = FUdpSocketBuilder(TEXT("EICoopPmp")).AsNonBlocking().BoundToAddress(FIPv4Address::Any).BoundToPort(0).Build();
	if (!Socket) {PmpWhy = EIText::T(TEXT("network error"));Fail();return;}
	Phase = EPhase::NatPmp;
	Attempts = 0;
	Clock = 0;
}
// upnp_port.gd _start_renew / _renewed: the lease is sent again with the mapping, its status and the Internet
// address left in force; a renewal that gets no answer is tried again at the next interval (PAR-645d796: before,
// it ran as a fresh setup, so the address dropped out while it waited and a miss became "the router opened no
// port", stopped renewing and left the lease on the router at teardown).
void FEICoopUpnp::StartRenew()
{
	CloseSocket();
	Socket = Gateway.IsEmpty() ? nullptr : FUdpSocketBuilder(TEXT("EICoopPmp")).AsNonBlocking().BoundToAddress(FIPv4Address::Any).BoundToPort(0).Build();
	if (!Socket) {RenewFailed();return;}
	bRenewing = true;
	Phase = EPhase::NatPmp;
	Attempts = 0;
	Clock = 0;
}
void FEICoopUpnp::RenewFailed()
{
	UE_LOG(LogTemp, Warning, TEXT("UPnP: renewing UDP port %d failed"), MappedPort);
	CloseSocket();
	bRenewing = false;
	Phase = EPhase::Mapped;
	Renew = float(ei::upnp::Lifetime) / 2.0f;
}
void FEICoopUpnp::Fail()
{
	CloseSocket();
	Phase = EPhase::Failed;
	// upnp_port.gd: each protocol's own reason (PAR-ae97eb8: before, "no answer" for both whatever happened).
	FString Text = EIText::T(TEXT("The router opened no port (UPnP: %s; NAT-PMP/PCP: %s). Forward UDP port %d by hand to play over the internet."));
	const int32 First = Text.Find(TEXT("%s"), ESearchCase::CaseSensitive);
	const FString Upnp = UpnpWhy.IsEmpty() ? EIText::T(TEXT("no answer")) : UpnpWhy, Pmp = PmpWhy.IsEmpty() ? EIText::T(TEXT("no answer")) : PmpWhy;
	if (First != INDEX_NONE)
	{
		const int32 Second = Text.Find(TEXT("%s"), ESearchCase::CaseSensitive, ESearchDir::FromStart, First + 2);
		if (Second != INDEX_NONE) Text = Text.Left(Second) + Pmp + Text.RightChop(Second + 2);
		Text = Text.Left(First) + Upnp + Text.RightChop(First + 2);
	}
	Status = Text.Replace(TEXT("%d"), *FString::FromInt(LocalPort));
	if (auto* Fe = Frontend.Get()) Fe->UpnpText = Status;
}
void FEICoopUpnp::Stop()
{
	if (Mapped() && !Control.IsEmpty()) Soap(TEXT("DeletePortMapping"), Wide(ei::upnp::removeArguments(MappedPort)));
	else if (Mapped() && !Gateway.IsEmpty() && Net())
	{
		// A mapping with lifetime 0 is removed at once, in the protocol that made it (a PCP lease by PCP, its nonce).
		auto* Sockets = Net();
		FString Host = Gateway;int32 Port = ei::upnp::PmpPort,Colon = INDEX_NONE;
		if (Gateway.FindChar(TEXT(':'), Colon)) {Host = Gateway.Left(Colon);Port = FCString::Atoi(*Gateway.RightChop(Colon + 1));}
		TSharedRef<FInternetAddr> To = Sockets->CreateInternetAddr();
		bool bValid = false;
		To->SetIp(*Host, bValid);To->SetPort(Port);
		if (FSocket* Once = FUdpSocketBuilder(TEXT("EICoopPmpEnd")).AsNonBlocking().BoundToPort(0).Build())
		{
			const auto Packet = ei::upnp::leaseRemoval(Lease, LocalPort);
			int32 Written = 0;
			Once->SendTo(Packet.data(), int32(Packet.size()), Written, *To);
			Once->Close();
			Sockets->DestroySocket(Once);
		}
	}
	CloseSocket();
	bRenewing = false;
	Phase = EPhase::Idle;
	Status.Reset();
}
void FEICoopUpnp::Tick(float DeltaSeconds)
{
	// A PCP / NAT-PMP mapping is renewed at half its lifetime (RFC 6886 3.3).
	if (Phase == EPhase::Mapped && Control.IsEmpty())
	{
		Renew -= DeltaSeconds;
		if (Renew <= 0) StartRenew();
	}
	if (!Socket) return;
	auto* Sockets = Net();
	if (!Sockets) return;
	uint8 Buffer[2048];
	TSharedRef<FInternetAddr> From = Sockets->CreateInternetAddr();
	uint32 Pending = 0;
	if (Phase == EPhase::Discover)
	{
		Clock -= DeltaSeconds;
		if (Clock <= 0)
		{
			if (Attempts >= 3)
			{
				UpnpWhy = EIText::T(TEXT("no router answered (%s)")).Replace(TEXT("%s"), *EIText::T(TEXT("no devices")));
				StartNatPmp();
				return;
			}
			++Attempts;
			Clock = 0.7f;
			const std::string Search = ei::upnp::search();
			TSharedRef<FInternetAddr> To = Sockets->CreateInternetAddr();
			bool bValid = false;
			To->SetIp(TEXT("239.255.255.250"), bValid);To->SetPort(1900);
			int32 Written = 0;
			Socket->SendTo(reinterpret_cast<const uint8*>(Search.data()), int32(Search.size()), Written, *To);
		}
		while (Socket->HasPendingData(Pending))
		{
			int32 Read = 0;
			if (!Socket->RecvFrom(Buffer, sizeof(Buffer), Read, *From)) break;
			const std::string Location = ei::upnp::location(std::string(reinterpret_cast<char*>(Buffer), Read));
			if (Location.empty()) continue;
			CloseSocket();
			Phase = EPhase::Describe;
			const FString Url = Wide(Location);
			auto Request = FHttpModule::Get().CreateRequest();
			Request->SetURL(Url);Request->SetVerb(TEXT("GET"));Request->SetTimeout(2.0f);
			TWeakPtr<FEICoopUpnp> Weak = AsShared();
			Request->OnProcessRequestComplete().BindLambda([Weak, Url](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
			{
				auto Self = Weak.Pin();
				if (!Self || Self->Phase != EPhase::Describe) return;
				const auto C = bOk && Response.IsValid() ? ei::upnp::control(Narrow(Response->GetContentAsString()), Narrow(Url)) : ei::upnp::Control{};
				if (!C.valid()) {Self->UpnpWhy = EIText::T(TEXT("no router with port forwarding"));Self->StartNatPmp();return;}
				Self->Control = Wide(C.url);Self->Service = Wide(C.service);
				Self->Phase = EPhase::Map;
				Self->Soap(TEXT("AddPortMapping"), Wide(ei::upnp::mapArguments(Self->LocalPort, Narrow(Self->Local))));
			});
			if (!Request->ProcessRequest()) {UpnpWhy = EIText::T(TEXT("no router with port forwarding"));StartNatPmp();}
			return;
		}
	}
	else if (Phase == EPhase::NatPmp)
	{
		FString Host = Gateway;int32 Port = ei::upnp::PmpPort,Colon = INDEX_NONE;
		if (Gateway.FindChar(TEXT(':'), Colon)) {Host = Gateway.Left(Colon);Port = FCString::Atoi(*Gateway.RightChop(Colon + 1));}
		Clock -= DeltaSeconds;
		if (Clock <= 0)
		{
			// Retransmits at 250 / 500 / 1000 ms (UpnpPort.PMP_WAITS), PCP and NAT-PMP
			// together: whichever the router speaks answers first.
			if (Attempts >= 3)
			{
				if (bRenewing) {RenewFailed();return;}
				PmpWhy = EIText::T(TEXT("no answer from %s")).Replace(TEXT("%s"), *Host);
				Fail();
				return;
			}
			Clock = 0.25f * float(1 << Attempts);
			++Attempts;
			TSharedRef<FInternetAddr> To = Sockets->CreateInternetAddr();
			bool bValid = false;
			To->SetIp(*Host, bValid);To->SetPort(Port);
			const auto External0 = ei::upnp::pmpExternal();
			const auto Map = ei::upnp::pmpMap(LocalPort, ei::upnp::Lifetime);
			int32 Written = 0;
			int V[4] = {0, 0, 0, 0};
			if (ei::netmenu::ipv4(Narrow(Local), V))
			{
				std::array<uint8_t, 12> Nonce;
				for (int32 I = 0; I < 12; ++I) Nonce[I] = uint8_t(uint32(GetTypeHash(Local)) >> (I % 4 * 8)) ^ uint8_t(I * 37);
				PcpSent.pcp = true;
				PcpSent.client = {uint8_t(V[0]), uint8_t(V[1]), uint8_t(V[2]), uint8_t(V[3])};
				PcpSent.nonce = Nonce;
				const auto Pcp = ei::upnp::pcpMap(LocalPort, ei::upnp::Lifetime, PcpSent.client, Nonce);
				Socket->SendTo(Pcp.data(), int32(Pcp.size()), Written, *To);
			}
			Socket->SendTo(External0.data(), int32(External0.size()), Written, *To);
			Socket->SendTo(Map.data(), int32(Map.size()), Written, *To);
		}
		while (Socket->HasPendingData(Pending))
		{
			int32 Read = 0;
			if (!Socket->RecvFrom(Buffer, sizeof(Buffer), Read, *From)) break;
			const std::vector<uint8_t> Packet(Buffer, Buffer + Read);
			std::string Ip;int Ext = 0;
			if (ei::upnp::pmpExternalAnswer(Packet, Ip)) External = Wide(Ip);
			else if (const bool bPmp = ei::upnp::pmpMapAnswer(Packet, Ext); bPmp || ei::upnp::pcpAnswer(Packet, Ext, Ip))
			{
				Lease = bPmp ? ei::upnp::RouterLease{} : PcpSent;
				if (!Ip.empty()) External = Wide(Ip);
				MappedPort = Ext;
				Renew = float(ei::upnp::Lifetime) / 2.0f;
				CloseSocket();
				bRenewing = false;
				Phase = EPhase::Mapped;
				Status = FString::Printf(TEXT("%s: %s. %s"), Ip.empty() ? TEXT("NAT-PMP") : TEXT("PCP"), *EIText::T(TEXT("Forwarded UDP port %d")).Replace(TEXT("%d"), *FString::FromInt(MappedPort)),
					*EIText::T(TEXT("Router forwarding is set; an internet connection has not been verified.")));
				if (auto* Fe = Frontend.Get()) Fe->UpnpText = Status;
				return;
			}
		}
	}
}
FString FEICoopUpnp::RouterText(int32 Port) const
{
	const FString P = FString::FromInt(Port);
	if (Busy()) return EIText::T(TEXT("Asking your router to open UDP port %d for friends on the internet…")).Replace(TEXT("%d"), *P);
	if (Mapped())
	{
		// network_panel.gd _router_text: a router that gave no external address is not said to give a private one.
		if (External.IsEmpty())
			return EIText::T(TEXT("No public Internet address")) + TEXT(". ") + EIText::T(TEXT("Local addresses work on the same network or VPN. Friends elsewhere need the Internet address."));
		if (!ei::upnp::publicAddress(Narrow(External)))
			return EIText::T(TEXT("The router reports a private external address. Direct internet hosting needs a public address from your provider or a VPN such as ZeroTier."));
		return EIText::T(TEXT("Local addresses work on the same network or VPN. Friends elsewhere need the Internet address."));
	}
	return EIText::T(TEXT("Friends on your home network use the LAN address. For the internet, forward UDP port %d on your router to this device by hand (automatic router setup is off or did not succeed).")).Replace(TEXT("%d"), *P);
}
