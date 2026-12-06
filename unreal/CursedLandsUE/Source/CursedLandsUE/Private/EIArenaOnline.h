#pragma once
// Online autochess's connection (game/arena_online_session.gd): a dedicated stream
// of length-prefixed JSON frames between processes, each with its own standalone
// arena world. Unreal cannot join Godot and has no ENet here, so the wire is TCP.
// The host's authority runs in its visible process, not in a separate worker.
#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIFormats_arena_online.h"
#include "EIArenaOnline.generated.h"

class FSocket;
class AEIArenaGameMode;

UCLASS()
class CURSEDLANDSUE_API UEIArenaOnline : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	static UEIArenaOnline* Get(const UObject* Context);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	FString PlayerName, Password, Commander = TEXT("hero"), AstralRoot, PortText = TEXT("27016");
	int32 ArenaMode = 1;  // 1 autochess, 2 LiA autochess

	bool Host(FString& Error);
	bool Join(const FString& Address, FString& Error);
	void Close();
	bool Active() const {return bHost || Remote != nullptr;}
	bool IsHost() const {return bHost;}
	bool IsGuest() const {return Remote != nullptr;}
	bool Admitted() const {return MySeat >= 0;}
	bool Started() const {return bStarted;}
	int32 Seat() const {return MySeat;}
	int32 HostPort = 0;
	FString Status;
	const TMap<int32, ei::arena::online::Member>& Members() const {return Roster;}
	bool AllReady() const;
	bool OwnReady() const {const auto* M = Roster.Find(MySeat);return M && M->ready;}
	// The lobby's OK: the host starts, a guest says it is ready.
	void Primary();
	// Host's seat 0 and a guest's sends go the same way: intents only.
	void Command(const FString& Action, ei::arena::Value::Array Args);
	void SendView(int32 ServerSeat);
	int32 ViewOf(int32 Peer) const;
	// The running game.
	void Attach(AEIArenaGameMode* Mode);
	void Detach(AEIArenaGameMode* Mode);
	const ei::arena::Value& LastState() const {return Last;}
	bool HasState() const {return Last.isObject();}
	TArray<int32> PeerSeats() const;
	void Deliver(int32 Seat, const FString& Json);
	// A seat's newest room state or board frame: replaced while the peer's wire is busy (AUD-c948f00).
	void DeliverSnapshot(int32 Seat, const std::string& Key, ei::arena::Value Snapshot);
	void Broadcast(const FString& Json);
	void SeatGone(int32 Seat);
	int32 CommandsApplied = 0, StatesHeard = 0, BoardsHeard = 0, BoardsSent = 0, Refused = 0;
private:
	struct FPeer
	{
		FSocket* Socket = nullptr;
		TArray<uint8> In;
		ei::arena::online::Outbox Out;  // AUD-c948f00
		int32 Seat = -1, View = 0;
		double PendingSince = 0;
		bool bEnteredMatch = false;  // CL-579: the guest said it has entered the match (it reads again)
		int64 Sequence = 0;
		ei::arena::online::Budget Commands, Views;
	};
	bool Tick(float DeltaSeconds);
	void Pump(FPeer& Peer, bool bHostSide);
	void FromClient(FPeer& Peer, const FString& Json);
	void FromHost(const FString& Json);
	void Queue(FPeer& Peer, const FString& Json);
	bool StartGame();
	void SendLobby();
	void Fail(const FString& Reason);
	FString WorldHash() const;
	FString ContentHash() const;
	void EnterArena();
	FSocket* Listener = nullptr;
	TUniquePtr<FPeer> Remote;
	TArray<TUniquePtr<FPeer>> Peers;
	TMap<int32, ei::arena::online::Member> Roster;
	FTSTicker::FDelegateHandle Ticker;
	TWeakObjectPtr<AEIArenaGameMode> Game;
	ei::arena::Value Last;
	TArray<FString> HeldFrames;
	int32 MySeat = -1;
	int64 NextSequence = 1;
	double LastFrameAt = 0, AttachedAt = 0;  // CL-579: when this seat entered the match
	ei::arena::online::StallClock Stalls;      // CL-579
	bool bHost = false, bStarted = false, bConnected = false, bEntered = false;
};
