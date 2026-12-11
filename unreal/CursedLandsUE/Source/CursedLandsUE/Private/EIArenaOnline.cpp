#include "EIArenaOnline.h"
#include "EIArenaGameMode.h"
#include "EIArenaSave.h"
#include "EIArenaText.h"
#include "EIDiagnostics.h"
#include "EICoopFrontend.h"
#include "EICoopInternal.h"
#include "EICoopNetServices.h"
#include "EICoopTypes.h"
#include "EIFormats_netmenu.h"
#include "EIFormats_transitions.h"
#include "EIGameData.h"
#include "EINetworkPanel.h"
#include "EIOptions.h"
#include "EIText.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "IPAddress.h"
#include "Kismet/GameplayStatics.h"
#include "EILoadingScreen.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Sockets.h"
#include "SocketSubsystem.h"

using ei::arena::Value;
namespace
{
ISocketSubsystem* ChessNet() {return ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);}
FString ChessWide(const std::string& S) {return UTF8_TO_TCHAR(S.c_str());}
std::string ChessNarrow(const FString& S) {return TCHAR_TO_UTF8(*S);}
// ArenaOnlineSession's hello and admission: application/config/version, the build's own version on both sides
// (AUD-fc8ee5e: both used the constant "1", so builds that differ in behaviour admitted each other).
std::string ChessVersion() {return ChessNarrow(EIFooter::Version());}
Value ChessParse(const FString& Json)
{
	Value V;
	EIArenaSave::Decode(Json, V);
	return V;
}
FString ChessText(const Value& V)
{
	FString Out;
	EIArenaSave::Encode(V, Out);
	return Out;
}
// The rule errors the wire carries as English keys, for the text table.
const TCHAR* const ChessWireTexts[] = {
	TEXT("Online autochess requires the same game version and original game data."), TEXT("This online game has already started."), TEXT("This online game is full."),
	TEXT("Incorrect password."), TEXT("Connection to the host was lost."), TEXT("Could not connect to the host."), TEXT("Invalid online action."),
	TEXT("You have been eliminated. You can keep watching."), TEXT("The round changed. Try the action again."), TEXT("Wait for every player to be ready."),
	TEXT("Too many actions. Try again in a moment."), TEXT("The shop changed. Choose an offer again."), TEXT("The sale value changed. Select the creature again."),
	TEXT("Choose the same autochess mode. LiA autochess requires matching Lost in Astral data on every player."), TEXT("Change equipment between battles."), TEXT("Choose equipment between battles.")};
// A stream closed by the other side reads nothing and reports no pending data.
bool ChessClosed(FSocket* Socket)
{
	uint8 Byte = 0;
	int32 Read = 0;
	if (Socket->Recv(&Byte, 1, Read, ESocketReceiveFlags::Peek)) return false;
	const ESocketErrors Why = ChessNet()->GetLastErrorCode();
	return Why != SE_EWOULDBLOCK && Why != SE_EINPROGRESS && Why != SE_EINTR;
}
FString ChessShaFile(const FString& Path)
{
	// Load audit LDP: asked for each hello the host receives and each connect; the hash is kept while the file has
	// the size and write time it had when hashed.
	struct FKnownSha { int64 Size = -1; int64 Ticks = 0; FString Sha; };
	static TMap<FString, FKnownSha> Known;
	IFileManager& Files = IFileManager::Get();
	const int64 Size = Files.FileSize(*Path);
	const int64 Ticks = Files.GetTimeStamp(*Path).GetTicks();
	if (const FKnownSha* Seen = Known.Find(Path); Seen && Size >= 0 && Seen->Size == Size && Seen->Ticks == Ticks) return Seen->Sha;
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path)) return FString();
	const auto Hash = ei::transitions::sha256(Bytes.GetData(), size_t(Bytes.Num()));
	FString Out;
	for (uint8 B : Hash) Out += FString::Printf(TEXT("%02x"), B);
	Known.Add(Path, FKnownSha{Size, Ticks, Out});
	return Out;
}
}

UEIArenaOnline* UEIArenaOnline::Get(const UObject* Context)
{
	const UWorld* World = Context ? Context->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEIArenaOnline>() : nullptr;
}
void UEIArenaOnline::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Nothing set the online folder, so the LiA mode stayed greyed out: the installed Lost in Astral, as offline.
	AstralRoot = AEIArenaGameMode::AstralDefault(this, FString());
	Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEIArenaOnline::Tick));
}
void UEIArenaOnline::Deinitialize()
{
	FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
	Close();
	Super::Deinitialize();
}
FString UEIArenaOnline::WorldHash() const
{
	// NetStatus.world_hash's purpose: the same game data on every computer.
	FString Error;
	const UGameInstance* Instance = GetGameInstance();
	return Instance && Instance->GetWorld() ? EICoopBridge::Manifest(Instance->GetWorld(), Error).Content : FString();
}
FString UEIArenaOnline::ContentHash() const
{
	return ArenaMode == 2 && !AstralRoot.IsEmpty() ? ChessShaFile(FPaths::Combine(AstralRoot, TEXT("res/database.res"))) : FString();
}
bool UEIArenaOnline::Host(FString& Error)
{
	if (Active()) {Error = TEXT("busy"); return false;}
	const int32 Port = FCString::Atoi(*PortText);
	auto* Net = ChessNet();
	if (Port < 1 || Port > 65535 || !Net) {Error = EIText::T(TEXT("Could not host the game. Check the port and try again.")); return false;}
	Listener = Net->CreateSocket(NAME_Stream, TEXT("EIArenaOnline"), FNetworkProtocolTypes::IPv4);
	bool bAny = false;
	TSharedRef<FInternetAddr> Addr = Net->GetLocalBindAddr(*GLog);
	Addr->SetPort(Port);
	(void)bAny;
	if (!Listener || !Listener->SetReuseAddr(true) || !Listener->SetNonBlocking(true) || !Listener->Bind(*Addr) || !Listener->Listen(12))
	{
		if (Listener) Net->DestroySocket(Listener);
		Listener = nullptr;
		Error = EIText::T(TEXT("Could not host the game. Check the port and try again."));
		return false;
	}
	bHost = true;
	HostPort = Port;
	MySeat = 0;
	ei::arena::online::Member Me;
	Me.seat = 0;
	Me.name = ei::netmenu::cleanName(ChessNarrow(PlayerName));
	Me.ready = true;
	Me.commander = ei::arena::validCommander(ChessNarrow(Commander), ArenaMode == 2);
	Roster.Add(0, Me);
	Status.Reset();
	return true;
}
bool UEIArenaOnline::Join(const FString& Address, FString& Error)
{
	if (Active()) {Error = TEXT("busy"); return false;}
	const auto Parsed = ei::arena::online::joinAddress(ChessNarrow(Address));
	auto* Net = ChessNet();
	if (!Parsed.valid || !Net) {Error = EIText::T(TEXT("Could not connect to the host.")); return false;}
	const int32 Port = Parsed.port;
	TSharedRef<FInternetAddr> To = Net->CreateInternetAddr();
	bool bValid = false;
	To->SetIp(*ChessWide(Parsed.host), bValid);
	if (!bValid)
	{
		const FAddressInfoResult Found = Net->GetAddressInfo(*ChessWide(Parsed.host), nullptr, EAddressInfoFlags::Default, NAME_None, SOCKTYPE_Streaming);
		if (Found.Results.IsEmpty()) {Error = EIText::T(TEXT("Could not connect to the host.")); return false;}
		To = Found.Results[0].Address;
	}
	To->SetPort(Port);
	auto Peer = MakeUnique<FPeer>();
	Peer->Socket = Net->CreateSocket(NAME_Stream, TEXT("EIArenaOnline"), To->GetProtocolType());
	if (!Peer->Socket) {Error = EIText::T(TEXT("Could not connect to the host.")); return false;}
	Peer->Socket->SetNonBlocking(true);
	Peer->Socket->Connect(*To);
	Peer->PendingSince = FPlatformTime::Seconds();
	Remote = MoveTemp(Peer);
	bConnected = false;
	MySeat = -1;
	Status = EIText::T(TEXT("Connecting…"));
	return true;
}
void UEIArenaOnline::Close()
{
	auto* Net = ChessNet();
	if (Net)
	{
		if (Listener) Net->DestroySocket(Listener);
		if (Remote && Remote->Socket) Net->DestroySocket(Remote->Socket);
		for (const auto& Peer : Peers) if (Peer->Socket) Net->DestroySocket(Peer->Socket);
	}
	Listener = nullptr;
	Remote.Reset();
	Peers.Reset();
	Roster.Reset();
	Last = Value();
	HeldFrames.Reset();
	MySeat = -1;
	HostPort = 0;
	bHost = bStarted = bConnected = bEntered = false;
}
void UEIArenaOnline::Fail(const FString& Reason)
{
	// ArenaOnlineSession.fail: the reason on this computer's screen.
	(void)ChessWireTexts;
	UE_LOG(LogTemp, Display, TEXT("EIArenaOnline: session closed: %s"), *Reason);
	Status = EIArenaText::T(*Reason);
	const bool bPlaying = Game.IsValid();
	Close();
	if (auto* Mode = Game.Get()) Mode->OnlineClosed(Status);
	(void)bPlaying;
}
bool UEIArenaOnline::AllReady() const
{
	for (const auto& Pair : Roster) if (!Pair.Value.ready) return false;
	return true;
}
void UEIArenaOnline::Primary()
{
	if (bHost) {StartGame();return;}
	if (Remote && Admitted()) Command(TEXT("ready"), {});
}
void UEIArenaOnline::Queue(FPeer& Peer, const FString& Json)
{
	const FTCHARToUTF8 Bytes(*Json);
	Peer.Out.message(std::string(Bytes.Get(), size_t(Bytes.Length())));
}
void UEIArenaOnline::DeliverSnapshot(int32 Seat, const std::string& Key, Value Snapshot)
{
	for (const auto& Peer : Peers) if (Peer->Seat == Seat) Peer->Out.snapshot(Key, Snapshot);
}
void UEIArenaOnline::Deliver(int32 Seat, const FString& Json)
{
	for (const auto& Peer : Peers) if (Peer->Seat == Seat) Queue(*Peer, Json);
}
void UEIArenaOnline::Broadcast(const FString& Json)
{
	for (const auto& Peer : Peers) if (Peer->Seat >= 0) Queue(*Peer, Json);
}
TArray<int32> UEIArenaOnline::PeerSeats() const
{
	TArray<int32> Out;
	for (const auto& Peer : Peers) if (Peer->Seat >= 0) Out.Add(Peer->Seat);
	return Out;
}
int32 UEIArenaOnline::ViewOf(int32 Seat) const
{
	for (const auto& Peer : Peers) if (Peer->Seat == Seat) return Peer->View;
	return Seat;
}
void UEIArenaOnline::SendView(int32 ServerSeat)
{
	if (!Remote) return;
	Queue(*Remote, ChessText(Value::Object{{"t", "view"}, {"seat", ServerSeat}}));
}
void UEIArenaOnline::Command(const FString& Action, Value::Array Args)
{
	if (bHost)
	{
		if (bStarted) {if (auto* Mode = Game.Get()) Mode->OnlineCommand(0, Action, Args);}
		return;
	}
	if (!Remote) return;
	const int64 Round = Last.get("project").get("wave").integer();
	Value Row = Value::Object{{"t", "command"}, {"action", ChessNarrow(Action)}, {"args", Args}, {"seq", NextSequence++}, {"round", Round}};
	if (Action == TEXT("buy") || Action == TEXT("lock"))
	{
		// The offer the player saw (ArenaOnlineSession.request): the shop may have changed since.
		const Value& Shop = Last.get("project").get("shop");
		const int64 I = Args.empty() ? -1 : Args[0].integer();
		if (Shop.isArray() && I >= 0 && I < int64(Shop.array().size())) Row["offer"] = Value::Array{Shop.array()[size_t(I)].get("family"), Shop.array()[size_t(I)].get("rank")};
	}
	Queue(*Remote, ChessText(Row));
}
void UEIArenaOnline::SendLobby()
{
	Value::Array Rows;
	for (const auto& Pair : Roster)
		Rows.push_back(Value::Object{{"seat", Pair.Value.seat}, {"name", Pair.Value.name}, {"ready", Pair.Value.ready}, {"commander", Pair.Value.commander}});
	for (const auto& Peer : Peers)
		if (Peer->Seat >= 0) Queue(*Peer, ChessText(Value::Object{{"t", "lobby"}, {"members", Rows}, {"seat", Peer->Seat}, {"started", bStarted}, {"expansion", ArenaMode == 2}}));
}
bool UEIArenaOnline::StartGame()
{
	if (!bHost || bStarted || !AllReady()) return false;
	bStarted = true;
	SendLobby();
	EnterArena();
	return true;
}
void UEIArenaOnline::EnterArena()
{
	if (bEntered) return;
	bEntered = true;
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	if (!World) return;
	if (auto* Frontend = Instance->GetSubsystem<UEICoopFrontend>())
	{
		if (Frontend->Screen().IsValid()) Frontend->Screen()->Close();
		if (Frontend->Lan()) Frontend->Lan()->Scan(false);
	}
	// Host and guests alike: the covered switch into the match.
	UEILoadingScreen::OpenModeLevel(World, FString::Printf(TEXT("game=arena?EIArenaMode=%d?EIArenaOnline=1"), ArenaMode));
}
void UEIArenaOnline::Attach(AEIArenaGameMode* Mode)
{
	Game = Mode;
	// CL-579: the silence limit stays at the load's until the host speaks after this; the host learns the guest reads.
	AttachedAt = FPlatformTime::Seconds();
	if (Mode && Remote) Queue(*Remote, ChessText(Value::Object{{"t", "entered"}}));
	for (const FString& Json : HeldFrames) if (Mode) Mode->OnlineFrame(ChessParse(Json));
	HeldFrames.Reset();
}
void UEIArenaOnline::Detach(AEIArenaGameMode* Mode)
{
	if (Game.Get() == Mode) Game.Reset();
}
void UEIArenaOnline::SeatGone(int32 Seat)
{
	Roster.Remove(Seat);
	if (auto* Mode = Game.Get()) Mode->OnlineSeatGone(Seat);
	SendLobby();
}
void UEIArenaOnline::FromClient(FPeer& Peer, const FString& Json)
{
	const Value Row = ChessParse(Json);
	if (!Row.isObject() || !Row.get("t").isString()) return;
	const std::string Kind = Row.get("t").text();
	using namespace ei::arena::online;
	if (Kind == "hello")
	{
		if (Peer.Seat >= 0) return;
		Hello H;
		H.protocol = int(Row.get("protocol").integer());
		H.version = Row.get("version").text();
		H.hash = Row.get("hash").text();
		H.name = Row.get("name").text();
		H.commander = Row.get("commander").text();
		H.content = Row.get("content").text();
		H.password = Row.get("password").text();
		H.expansion = Row.get("expansion").boolean();
		Room R;
		R.version = ChessVersion();
		R.hash = ChessNarrow(WorldHash());
		R.content = ChessNarrow(ContentHash());
		R.password = ChessNarrow(Password);
		R.expansion = ArenaMode == 2;
		R.started = bStarted;
		R.members = Roster.Num();
		const std::string Why = refusal(H, R);
		if (!Why.empty())
		{
			++Refused;
			UE_LOG(LogTemp, Display, TEXT("EIArenaOnline: a join refused: %s"), *ChessWide(Why));
			Queue(Peer, ChessText(Value::Object{{"t", "reject"}, {"error", Why}}));
			return;
		}
		std::vector<int> Taken;
		for (const auto& Pair : Roster) Taken.push_back(Pair.Key);
		Member M;
		M.seat = nextSeat(Taken);
		M.name = ei::netmenu::cleanName(H.name);
		M.ready = false;
		M.commander = ei::arena::validCommander(H.commander, H.expansion);
		Peer.Seat = M.seat;
		Peer.View = M.seat;
		Roster.Add(M.seat, M);
		SendLobby();
		return;
	}
	if (Peer.Seat < 0) return;
	const double Now = FPlatformTime::Seconds();
	if (Kind == "entered")
	{
		Peer.bEnteredMatch = true;
		return;
	}
	if (Kind == "view")
	{
		const int64 Seat = Row.get("seat").integer();
		if (Seat >= -1 && Seat < Seats && Peer.Views.take(Now, ViewBudget)) Peer.View = int32(Seat);
		return;
	}
	if (Kind != "command" || !Row.get("action").isString() || !Row.get("args").isArray() || Row.get("args").array().size() > 3) return;
	const int64 Seq = Row.get("seq").integer();
	if (Seq <= Peer.Sequence) return;
	Peer.Sequence = Seq;
	if (!Peer.Commands.take(Now, CommandBudget))
	{
		Queue(Peer, ChessText(Value::Object{{"t", "error"}, {"error", "Too many actions. Try again in a moment."}}));
		return;
	}
	const FString Action = ChessWide(Row.get("action").text());
	if (!bStarted)
	{
		if (Action == TEXT("ready"))
		{
			if (auto* M = Roster.Find(Peer.Seat)) M->ready = !M->ready;
			SendLobby();
		}
		return;
	}
	if (auto* Mode = Game.Get()) Mode->OnlinePeerCommand(Peer.Seat, Row);
}
void UEIArenaOnline::FromHost(const FString& Json)
{
	const Value Row = ChessParse(Json);
	if (!Row.isObject() || !Row.get("t").isString()) return;
	LastFrameAt = FPlatformTime::Seconds();
	const std::string Kind = Row.get("t").text();
	if (Kind == "lobby")
	{
		MySeat = int32(Row.get("seat").integer());
		Roster.Reset();
		for (const Value& M : Row.get("members").array())
		{
			ei::arena::online::Member Member;
			Member.seat = int(M.get("seat").integer());
			Member.name = M.get("name").text();
			Member.ready = M.get("ready").boolean();
			Member.commander = M.get("commander").text();
			Roster.Add(Member.seat, Member);
		}
		Status.Reset();
		if (Row.get("started").boolean() && !bStarted)
		{
			bStarted = true;
			EnterArena();
		}
		return;
	}
	if (Kind == "reject") {Fail(ChessWide(Row.get("error").text()));return;}
	if (Kind == "error")
	{
		if (auto* Mode = Game.Get()) Mode->OnlineNotice(ChessWide(Row.get("error").text()));
		return;
	}
	if (Kind == "state")
	{
		++StatesHeard;
		Last = Row;
		if (!bStarted) {bStarted = true;EnterArena();}
	}
	else if (Kind == "board") ++BoardsHeard;
	if (auto* Mode = Game.Get()) Mode->OnlineFrame(Row);
	else if (HeldFrames.Num() < 4) HeldFrames.Add(Json);
}
void UEIArenaOnline::Pump(FPeer& Peer, bool bHostSide)
{
	if (!Peer.Socket) return;
	// The waiting snapshots join once the wire has taken everything before them (AUD-c948f00).
	Peer.Out.refill([](const Value& V) {const FTCHARToUTF8 Bytes(*ChessText(V));return std::string(Bytes.Get(), size_t(Bytes.Length()));});
	if (!Peer.Out.wire.empty())
	{
		int32 Sent = 0;
		if (!Peer.Socket->Send(Peer.Out.wire.data(), int32(Peer.Out.wire.size()), Sent)) Sent = 0;
		Peer.Out.took(size_t(FMath::Max(Sent, 0)), FPlatformTime::Seconds());
	}
	uint8 Chunk[65536];
	uint32 Pending = 0;
	while (Peer.Socket->HasPendingData(Pending))
	{
		int32 Read = 0;
		if (!Peer.Socket->Recv(Chunk, sizeof(Chunk), Read) || Read <= 0) break;
		Peer.In.Append(Chunk, Read);
		// A guest's frames are small; only the host's may be large.
		if (Peer.In.Num() > (bHostSide ? 65536 : int32(ei::arena::online::MaxToClient * 4))) {Peer.In.Reset();break;}
	}
	while (Peer.In.Num() >= 4)
	{
		const uint32 Length = uint32(Peer.In[0]) | uint32(Peer.In[1]) << 8 | uint32(Peer.In[2]) << 16 | uint32(Peer.In[3]) << 24;
		if (Length > (bHostSide ? ei::arena::online::MaxToHost : ei::arena::online::MaxToClient)) {Peer.In.Reset();return;}
		if (Peer.In.Num() < int32(Length) + 4) break;
		const FUTF8ToTCHAR Text(reinterpret_cast<const ANSICHAR*>(Peer.In.GetData() + 4), int32(Length));
		const FString Json(Text.Length(), Text.Get());
		Peer.In.RemoveAt(0, int32(Length) + 4, EAllowShrinking::No);
		if (bHostSide) FromClient(Peer, Json);
		else
		{
			FromHost(Json);
			if (!Remote) return;
		}
	}
}
bool UEIArenaOnline::Tick(float DeltaSeconds)
{
	const double Now = FPlatformTime::Seconds();
	// CL-579: time this seat could not run (a load) counts against nobody.
	if (const double Held = Stalls.held(Now); Held > 0)
	{
		if (LastFrameAt > 0) LastFrameAt += Held;
		if (Remote) Remote->PendingSince += Held;
		for (const auto& Peer : Peers)
		{
			Peer->PendingSince += Held;
			Peer->Out.hold(Held);
		}
	}
	if (Listener)
	{
		bool bPending = false;
		while (Listener->HasPendingConnection(bPending) && bPending)
		{
			FSocket* Accepted = Listener->Accept(TEXT("EIArenaOnlinePeer"));
			if (!Accepted) break;
			Accepted->SetNonBlocking(true);
			auto Peer = MakeUnique<FPeer>();
			Peer->Socket = Accepted;
			Peer->PendingSince = Now;
			Peers.Add(MoveTemp(Peer));
		}
	}
	for (int32 I = Peers.Num() - 1; I >= 0; --I)
	{
		FPeer& Peer = *Peers[I];
		Pump(Peer, true);
		const bool bLost = Peer.Socket->GetConnectionState() == SCS_ConnectionError || ChessClosed(Peer.Socket);
		// An admitted peer that takes nothing for the silence timeout, or past the message limit, is let go (AUD-c948f00).
		// CL-579: a guest still loading the match reads nothing; it has the load's limit until it says it entered.
		const double Limit = ei::arena::online::silenceLimit(!bStarted || Peer.bEnteredMatch);
		const bool bStalled = Peer.Out.stalled(Now, Limit);
		if (bLost || bStalled || (Peer.Seat < 0 && Now - Peer.PendingSince > ei::arena::online::HelloTimeout))
		{
			const int32 Seat = Peer.Seat;
			// CL-574 (hosted CL-545): which limit let the seat go, so a report shows why a session ended.
			UE_LOG(LogTemp, Display, TEXT("EIArenaOnline: seat %d let go: %s (entered %d, %d bytes waiting %.1f s, limit %.0f s, overflow %d)"),
				Seat, bLost ? TEXT("its connection closed") : bStalled ? TEXT("it took no data") : TEXT("no hello"), Peer.bEnteredMatch ? 1 : 0,
				int32(Peer.Out.wire.size()), Peer.Out.since >= 0 ? Now - Peer.Out.since : 0.0, Limit, Peer.Out.overflow ? 1 : 0);
			if (auto* Net = ChessNet()) Net->DestroySocket(Peer.Socket);
			Peers.RemoveAt(I);
			if (Seat >= 0) SeatGone(Seat);
		}
	}
	if (Remote)
	{
		const ESocketConnectionState State = Remote->Socket->GetConnectionState();
		if (!bConnected && State == SCS_Connected)
		{
			bConnected = true;
			Value Hello = Value::Object{{"t", "hello"}, {"protocol", ei::arena::online::Protocol}, {"version", ChessVersion()}, {"hash", ChessNarrow(WorldHash())},
				{"name", ei::netmenu::cleanName(ChessNarrow(PlayerName))}, {"commander", ChessNarrow(Commander)}, {"expansion", ArenaMode == 2},
				{"content", ChessNarrow(ContentHash())}, {"password", ChessNarrow(Password.Left(64))}};
			Queue(*Remote, ChessText(Hello));
		}
		Pump(*Remote, false);
		if (!Remote) return true;
		if (bConnected && (Remote->Socket->GetConnectionState() == SCS_ConnectionError || ChessClosed(Remote->Socket)))
		{
			UE_LOG(LogTemp, Display, TEXT("EIArenaOnline: the host's connection closed"));
			Fail(TEXT("Connection to the host was lost."));
			return true;
		}
		if (!bConnected && Now - Remote->PendingSince > ei::arena::online::HelloTimeout) Fail(TEXT("Could not connect to the host."));
		else if (MySeat < 0 && Now - Remote->PendingSince > ei::arena::online::HelloTimeout) Fail(TEXT("Could not connect to the host."));
		else if (bStarted && LastFrameAt > 0 && Game.IsValid() && Now - LastFrameAt > ei::arena::online::silenceLimit(LastFrameAt >= AttachedAt))
		{
			UE_LOG(LogTemp, Display, TEXT("EIArenaOnline: nothing from the host for %.1f s (limit %.0f s)"), Now - LastFrameAt,
				ei::arena::online::silenceLimit(LastFrameAt >= AttachedAt));
			Fail(TEXT("Connection to the host was lost."));
		}
	}
	return true;
}
