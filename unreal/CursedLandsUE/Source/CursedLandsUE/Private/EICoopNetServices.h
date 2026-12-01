#pragma once
// The Multiplayer screen's network helpers (game/lan_discovery.gd,
// game/internet_directory.gd, game/upnp_port.gd). No world is needed: they run
// from the frontend's ticker, under the screen and while a session is hosted.
#include "CoreMinimal.h"
#include "EIFormats_netmenu.h"
#include "EIFormats_upnp.h"
#include "Interfaces/IHttpRequest.h"

class FSocket;
class UEICoopFrontend;

class FEICoopLan
{
public:
	explicit FEICoopLan(UEICoopFrontend* InFrontend) : Frontend(InFrontend) {}
	~FEICoopLan();
	bool Listen();
	void Stop();
	void Scan(bool bOn);
	bool Listening() const {return Answering != nullptr;}
	bool Scanning() const {return Asking != nullptr;}
	void Tick(float DeltaSeconds);
	TArray<ei::netmenu::Game> Games(int32 Column = 0, bool bDescending = false) const;
	TOptional<ei::netmenu::Game> GameAt(const FString& Address) const;
	static int32 Port();
	int32 Answers = 0, Heard = 0;
private:
	void Close(FSocket*& Socket);
	TWeakObjectPtr<UEICoopFrontend> Frontend;
	FSocket* Answering = nullptr;
	FSocket* Asking = nullptr;
	float Clock = 0;
	FString Token;
	ei::netmenu::LanList List;
	std::map<int, int64_t> Sent;
};

class FEICoopDirectory : public TSharedFromThis<FEICoopDirectory>
{
public:
	explicit FEICoopDirectory(UEICoopFrontend* InFrontend) : Frontend(InFrontend) {}
	void Refresh(const FString& Url);
	void Tick(float DeltaSeconds);
	void ReloadPublishing();
	void Release();
	const TArray<ei::netmenu::Game>& Listed() const {return Games;}
	FString StatusText() const {return Status;}
	bool Busy() const {return bBusy;}
	bool IsListed() const {return !Id.IsEmpty();}
	int32 Publications = 0;
private:
	TWeakObjectPtr<UEICoopFrontend> Frontend;
	TArray<ei::netmenu::Game> Games;
	FString Status, PublishUrl, Id, Token;
	bool bBusy = false, bPublishing = false;
	// The current browse and publication (AUD-cde3260): a replaced one is cancelled and its late reply ignored.
	ei::netmenu::RequestSlot BrowseSlot, PublishSlot;
	TSharedPtr<IHttpRequest, ESPMode::ThreadSafe> BrowseRequest, PublishRequest;
	static void Drop(TSharedPtr<IHttpRequest, ESPMode::ThreadSafe>& Request);
	float Next = 0;
};

class FEICoopUpnp : public TSharedFromThis<FEICoopUpnp>
{
public:
	explicit FEICoopUpnp(UEICoopFrontend* InFrontend) : Frontend(InFrontend) {}
	~FEICoopUpnp();
	void Start(int32 Port);
	void Stop();
	void Tick(float DeltaSeconds);
	bool Busy() const {return Phase != EPhase::Idle && Phase != EPhase::Mapped && Phase != EPhase::Failed;}
	bool Mapped() const {return Phase == EPhase::Mapped;}
	FString ExternalIp() const {return External;}
	int32 ExternalPort() const {return MappedPort;}
	FString StatusText() const {return Status;}
	FString RouterText(int32 Port) const;
private:
	enum class EPhase : uint8 {Idle, Discover, Describe, External, Map, NatPmp, Mapped, Failed};
	void Fail();
	void StartNatPmp();
	void Soap(const FString& Action, const FString& Arguments);
	void SoapDone(FHttpResponsePtr Response, bool bOk);
	void CloseSocket();
	TWeakObjectPtr<UEICoopFrontend> Frontend;
	EPhase Phase = EPhase::Idle;
	FSocket* Socket = nullptr;
	float Clock = 0, Renew = 0;
	int32 Attempts = 0, LocalPort = 0, MappedPort = 0;
	FString Control, Service, External, Status, Local, Gateway;
	bool bPublicRoute = false;
	ei::upnp::RouterLease Lease, PcpSent;  // the mapped lease; the PCP identity last sent (AUD-e9453db)
};
