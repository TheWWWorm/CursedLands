// platform/discord_presence.gd: optional local Discord Rich Presence over the desktop client's IPC endpoint. No
// library, token or account access; the public application ID matches game/project.godot. EI_DISCORD_APP_ID can
// override it. CL-534: the protocol is ei::discord::Client, one piece of code for every platform; each platform here
// supplies only its transport (Windows: the named pipe; Linux and other Unix: the socket, as Godot's ipc_paths).
#include "Containers/Ticker.h"
#include "Async/Async.h"
#include "EIArenaGameMode.h"
#include "EIArenaText.h"
#include "EICoopFrontend.h"
#include "EIFormats_arena.h"
#include "EIFormats_discord.h"
#include "EILmp.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EISideQuests.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Misc/App.h"
#include "Misc/CoreDelegates.h"
#include "Misc/DateTime.h"

#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#if PLATFORM_WINDOWS || PLATFORM_UNIX
namespace
{
#if PLATFORM_WINDOWS
// The desktop client's named pipe, non-blocking.
struct FPipeTransport : ei::discord::Transport
{
	HANDLE Pipe = INVALID_HANDLE_VALUE;
	bool open(const std::string& Path) override
	{
		close();
		Pipe = CreateFileW(*FString(UTF8_TO_TCHAR(Path.c_str())), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
		if (Pipe == INVALID_HANDLE_VALUE) return false;
		DWORD Mode = PIPE_READMODE_BYTE | PIPE_NOWAIT;
		if (!SetNamedPipeHandleState(Pipe, &Mode, nullptr, nullptr)) { close(); return false; }
		return true;
	}
	bool isOpen() const override { return Pipe != INVALID_HANDLE_VALUE; }
	long write(const uint8_t* Data, size_t Size) override
	{
		// A non-blocking pipe takes a write whole or not at all: small pieces, so that a queue longer than the peer's
		// buffer still drains (AUD-ae84b49).
		size_t Sent = 0;
		while (Sent < Size)
		{
			DWORD Written = 0;
			if (!WriteFile(Pipe, Data + Sent, DWORD(FMath::Min<size_t>(Size - Sent, 512)), &Written, nullptr)) return -1;
			if (Written == 0) break;
			Sent += Written;
		}
		return long(Sent);
	}
	long read(std::vector<uint8_t>& Into, size_t Limit) override
	{
		DWORD Available = 0;
		if (!PeekNamedPipe(Pipe, nullptr, 0, nullptr, &Available, nullptr)) return -1;
		if (Available == 0 || Limit == 0) return 0;
		// More than the client takes in one frame: the caller closes it.
		const DWORD Want = DWORD(FMath::Min<uint64>(Available, Limit));
		const size_t At = Into.size();
		Into.resize(At + Want);
		DWORD Read = 0;
		if (!ReadFile(Pipe, Into.data() + At, Want, &Read, nullptr)) { Into.resize(At); return -1; }
		Into.resize(At + Read);
		return long(Read);
	}
	void close() override
	{
		if (Pipe != INVALID_HANDLE_VALUE) CloseHandle(Pipe);
		Pipe = INVALID_HANDLE_VALUE;
	}
};
using FPlatformTransport = FPipeTransport;
#else
using FPlatformTransport = ei::discord::UnixSocketTransport;
#endif

struct FPresence
{
	FPlatformTransport Transport;
	ei::discord::Client Client;
	int64 Started = FDateTime::UtcNow().ToUnixTimestamp();
};
FPresence GDiscord;

const std::vector<std::string>& Endpoints()
{
	static const std::vector<std::string> Paths = ei::discord::ipcPaths(PLATFORM_WINDOWS != 0,
		[](const char* Key) { return std::string(TCHAR_TO_UTF8(*FPlatformMisc::GetEnvironmentVariable(UTF8_TO_TCHAR(Key)))); });
	return Paths;
}

std::string Utf8(const FString& Text) { return std::string(TCHAR_TO_UTF8(*Text)); }

// What this seat is doing (current_activity's facts); ei::discord::activityFor says it (AUD-5aa164d). The host's
// campaign reads its game mode, a guest's the zone its host sent; Trials reads the run on either seat.
ei::discord::Activity ActivityOf(UWorld* World)
{
	ei::discord::Scene S;
	const UEICoopFrontend* Fe = World ? UEICoopFrontend::Get(World) : nullptr;
	const bool bNetwork = Fe && Fe->InGame();
	if (const AEIArenaGameMode* Arena = World ? World->GetAuthGameMode<AEIArenaGameMode>() : nullptr)
	{
		if (const ei::arena::Run* Run = Arena->Run())
		{
			S.kind = ei::discord::Scene::Kind::Trials;
			S.round = Run->wave;
			S.stage = Run->stage;
			S.online = Arena->OnlineSession();
		}
	}
	else if (const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr; Mode && !Mode->CurrentZone.IsEmpty())
	{
		S.kind = ei::discord::Scene::Kind::Campaign;
		S.zone = Utf8(EISideQuests::ZoneTitle(World, Mode->CurrentZone));
	}
	else if (Fe && Fe->IsJoining() && !Fe->CurrentGuestZone().IsEmpty())
	{
		S.kind = ei::discord::Scene::Kind::Campaign;  // a guest: no campaign game mode of its own
		S.zone = Utf8(EISideQuests::ZoneTitle(World, Fe->CurrentGuestZone()));
	}
	if (S.kind == ei::discord::Scene::Kind::Campaign)
	{
		S.coop = bNetwork;
		S.lmp = EILmp::Active(World);
		S.paused = World->IsPaused();
	}
	return ei::discord::activityFor(S, [](const char* Key) { return Utf8(EIText::T(UTF8_TO_TCHAR(Key))); },
		[](const char* Key) { return Utf8(EIArenaText::T(UTF8_TO_TCHAR(Key))); });
}

void TickPresence(UWorld* World)
{
	// DiscordPresence._ready: the packaged ID unless EI_DISCORD_APP_ID overrides it (AUD-b10ecb0); the client checks it.
	static const std::string AppId = ei::discord::applicationId(TCHAR_TO_UTF8(*FPlatformMisc::GetEnvironmentVariable(TEXT("EI_DISCORD_APP_ID"))));
	const bool bOn = EIOptions::Get("discord_presence") == 1;
	GDiscord.Client.tick(GDiscord.Transport, Endpoints(), FPlatformTime::Seconds(), bOn, AppId, bOn ? ActivityOf(World) : ei::discord::Activity(),
		GDiscord.Started, int64(FPlatformProcess::GetCurrentProcessId()));
}

struct FPresenceLifecycle
{
	FPresenceLifecycle()
	{
		FCoreDelegates::GetOnPostEngineInit().AddLambda([]
		{
			if (IsRunningCommandlet() || FApp::IsUnattended()) return;
			FTSTicker::GetCoreTicker().AddTicker(TEXT("EIDiscordPresence"), 1.0f, [](float)
			{
				if (GEngine && GEngine->GameViewport) TickPresence(GEngine->GameViewport->GetWorld());
				return true;
			});
		});
		// DiscordPresence._exit_tree: the activity is cleared before the endpoint closes.
		FCoreDelegates::OnPreExit.AddLambda([] { GDiscord.Client.stop(GDiscord.Transport, int64(FPlatformProcess::GetCurrentProcessId())); });
	}
} GPresenceLifecycle;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS && PLATFORM_WINDOWS
#include "Misc/AutomationTest.h"

// CL-534: the Windows transport under the shared client, against a real named pipe playing the Discord client (the
// Linux one runs against a real socket in tools/tests/test_discord_unix_socket.py).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDiscordPipeTest, "CursedLands.Platform.Discord.PipeTransportSharesClient",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDiscordPipeTest::RunTest(const FString& Parameters)
{
	const std::string Path = "\\\\.\\pipe\\ei-discord-test-" + std::to_string(FPlatformProcess::GetCurrentProcessId());
	HANDLE Server = CreateNamedPipeW(*FString(UTF8_TO_TCHAR(Path.c_str())), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,
		1, 65536, 65536, 0, nullptr);
	if (!TestTrue(TEXT("a pipe to listen on"), Server != INVALID_HANDLE_VALUE)) return false;
	ConnectNamedPipe(Server, nullptr);  // non-blocking: the client's open completes it
	const auto ReadFrame = [Server](uint32& Op, std::string& Text)
	{
		uint8 Buffer[4096];
		DWORD Got = 0;
		if (!ReadFile(Server, Buffer, sizeof Buffer, &Got, nullptr) || Got < 8) return false;
		uint32 Header[2];
		FMemory::Memcpy(Header, Buffer, 8);
		Op = Header[0];
		Text.assign(reinterpret_cast<const char*>(Buffer + 8), FMath::Min<size_t>(Header[1], Got - 8));
		return true;
	};
	const auto WriteFrame = [Server](uint32 Op, const std::string& Text)
	{
		const uint32 Header[2] = {Op, uint32(Text.size())};
		std::string Bytes(reinterpret_cast<const char*>(Header), 8);
		Bytes += Text;
		DWORD Written = 0;
		WriteFile(Server, Bytes.data(), DWORD(Bytes.size()), &Written, nullptr);
	};
	FPipeTransport Transport;
	ei::discord::Client Client;
	const std::vector<std::string> Paths{Path};
	const std::string Id = ei::discord::PackagedApplicationId;
	Client.tick(Transport, Paths, 0.0, true, Id, "Ruins", 100, 42);
	TestTrue(TEXT("the game opens the pipe"), Transport.isOpen());
	uint32 Op = 99;
	std::string Text;
	TestTrue(TEXT("the handshake arrives"), ReadFrame(Op, Text) && Op == 0 && Text == "{\"v\":1,\"client_id\":\"" + Id + "\"}");
	WriteFrame(1, "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}");
	Client.tick(Transport, Paths, 1.0, true, Id, "Ruins", 100, 42);
	TestTrue(TEXT("READY is taken"), Client.ready);
	TestTrue(TEXT("SET_ACTIVITY arrives"), ReadFrame(Op, Text) && Op == 1 && Text.find("\"details\":\"Ruins\"") != std::string::npos);
	WriteFrame(3, "{\"n\":7}");
	Client.tick(Transport, Paths, 2.0, true, Id, "Ruins", 100, 42);
	TestTrue(TEXT("PING is answered with PONG"), ReadFrame(Op, Text) && Op == 4 && Text == "{\"n\":7}");
	Client.tick(Transport, Paths, 3.0, false, Id, "Ruins", 100, 42);
	TestTrue(TEXT("off clears the activity and closes"), !Transport.isOpen() && ReadFrame(Op, Text) && Text.find("\"activity\":null") != std::string::npos);
	CloseHandle(Server);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDiscordStalledPeerTest, "CursedLands.Platform.Discord.StalledPeerDoesNotBlock",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDiscordStalledPeerTest::RunTest(const FString& Parameters)
{
	const std::string Path = "\\\\.\\pipe\\ei-discord-stall-" + std::to_string(FPlatformProcess::GetCurrentProcessId());
	HANDLE Server = CreateNamedPipeW(*FString(UTF8_TO_TCHAR(Path.c_str())), PIPE_ACCESS_DUPLEX, PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_NOWAIT,
		1, 1024, 1024, 0, nullptr);
	if (!TestTrue(TEXT("a pipe to listen on"), Server != INVALID_HANDLE_VALUE)) return false;
	ConnectNamedPipe(Server, nullptr);
	const auto Drain = [Server](std::string& Into)
	{
		uint8 Buffer[4096];
		DWORD Got = 0;
		while (ReadFile(Server, Buffer, sizeof Buffer, &Got, nullptr) && Got > 0) Into.append(reinterpret_cast<const char*>(Buffer), Got);
	};
	FPipeTransport Transport;
	ei::discord::Client Client;
	const std::vector<std::string> Paths{Path};
	const std::string Id = ei::discord::PackagedApplicationId;
	Client.tick(Transport, Paths, 0.0, true, Id, "Ruins", 100, 42);
	std::string Stream;
	Drain(Stream);  // the handshake
	const std::string Ready = "{\"cmd\":\"DISPATCH\",\"evt\":\"READY\",\"data\":{}}";
	const uint32 Header[2] = {1, uint32(Ready.size())};
	std::string Frame(reinterpret_cast<const char*>(Header), 8);
	Frame += Ready;
	DWORD Written = 0;
	WriteFile(Server, Frame.data(), DWORD(Frame.size()), &Written, nullptr);
	Client.tick(Transport, Paths, 1.0, true, Id, "Ruins", 100, 42);
	TestTrue(TEXT("READY taken"), Client.ready);
	Drain(Stream);
	Stream.clear();

	// The peer now reads nothing. Twelve changed activities of 400 bytes each, 16 s apart (the client's update spacing).
	const auto Details = [](int32 I) { return std::string(400, char('a' + I % 26)) + std::to_string(I); };
	TFuture<bool> Ticks = Async(EAsyncExecution::ThreadPool, [&]
	{
		for (int32 I = 0; I < 12; ++I) Client.tick(Transport, Paths, 20.0 + 16.0 * I, true, Id, Details(I), 100, 42);
		return true;
	});
	const bool bReturned = Ticks.WaitFor(FTimespan::FromSeconds(5.0));
	TestTrue(TEXT("the game's writes return while the client reads nothing (before: the third write blocked)"), bReturned);
	if (!bReturned)
	{
		CloseHandle(Server);  // releases the blocked writer
		Ticks.Wait();
		return false;
	}
	TestTrue(TEXT("the pipe is still open"), Transport.isOpen());
	TestFalse(TEXT("what the pipe could not take waits in the client's queue"), Client.outgoing.empty());

	// The client reads again: every activity arrives, whole and in order, the last one included.
	for (int32 Round = 0; Round < 60 && (!Client.outgoing.empty() || Round < 3); ++Round)
	{
		Drain(Stream);
		Client.tick(Transport, Paths, 400.0 + Round, true, Id, Details(11), 100, 42);
	}
	Drain(Stream);
	TestTrue(TEXT("the queue is empty"), Client.outgoing.empty());
	int32 Frames = 0;
	size_t At = 0;
	bool bWhole = true;
	while (At + 8 <= Stream.size())
	{
		uint32 Op = 0, Size = 0;
		FMemory::Memcpy(&Op, Stream.data() + At, 4);
		FMemory::Memcpy(&Size, Stream.data() + At + 4, 4);
		if (Op != 1 || At + 8 + Size > Stream.size()) { bWhole = false; break; }
		++Frames;
		At += 8 + Size;
	}
	TestTrue(TEXT("the bytes are whole SET_ACTIVITY frames"), bWhole && At == Stream.size());
	TestEqual(TEXT("one frame per changed activity"), Frames, 12);
	TestTrue(TEXT("the last activity arrived"), Stream.find(Details(11)) != std::string::npos);
	CloseHandle(Server);
	return !HasAnyErrors();
}

#endif
