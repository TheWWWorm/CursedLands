#pragma once
// game/player_swap.gd and game/net_status.gd as every player's screens read
// them: the host's own tables, or a guest's copy from the host (Swap / States
// events). The host owns the offers and the purses; a guest's commands go as
// Order::Swap. Owner 0 is the host's player.
#include "CoreMinimal.h"
#include "EIFormats_netstatus.h"
#include "EIFormats_playerswap.h"

class AEIUnit;
class AEICoopSessionPlayerController;
struct FEICoopGuestEvent;

namespace EIPlayerSwap
{
// A co-op session runs here (host or guest).
bool Session(const UObject* Context);
bool Hosting(const UObject* Context);
// This computer's player.
int64 Me(const UObject* Context);
const ei::swap::Table* Offers(const UObject* Context);
// PlayerSwap.separate_bags: the players keep different purses.
bool SeparateBags(const UObject* Context, int64 A, int64 B);
// PlayerSwap.place_ok: a village or the map's camp, for this computer's player.
bool PlaceOk(const UObject* Context);
// can_swap_with.
bool CanSwapWith(const UObject* Context, int64 Owner);
// CL-181 (owner decision 2026-11-21, faces only): the base strip shows another connected player's face at the base
// even when the purses are shared; a press still asks CanSwapWith, so a shared purse never trades.
bool ShowsFace(const UObject* Context, int64 Owner);
// PlayerSwap.send: Sub 0 request (Arg the target), 1 withdraw, 2 set, 3 agree (Arg the partner's revision), 4 disagree.
void Send(const UObject* Context, int32 Sub, int64 Arg = 0, const TArray<FString>& Items = TArray<FString>(), int64 Money = 0);
// AUD-b558b52: a pile as it travels (ei::swap::packPile / unpackPile): a guest's set command and the published offers.
TArray<FString> PackItems(const TArray<FString>& Items);
bool UnpackItems(const TArray<FString>& Stacks, TArray<FString>& Items);
// NetStatus.set_trading for this computer's player.
void SetTrading(const UObject* Context, bool bOn);
// The players in strip order (this computer's first, then by owner) with
// their state and hero (a unit on the host, a replica on a guest).
struct FPlayer
{
	int64 Owner = 0;
	FString Name;
	ei::netstatus::State State = ei::netstatus::State::Connect;
	int64 Entity = 0;
};
TArray<FPlayer> Players(const UObject* Context);
ei::netstatus::State StateOf(const UObject* Context, int64 Owner);
// The round trip a player's row shows, on host and guest (-1 none, or while connecting) (AUD-d2fbbfb).
int32 PingOf(const UObject* Context, int64 Owner);
// NetStatus.lmp_text: textslmp "string <key>" with %s, else the translated fallback.
FString LmpText(const UObject* Context, const FString& Key, const FString& Arg, const TCHAR* Fallback);
FString StateText(const UObject* Context, ei::netstatus::State State);
// The guest's side of the Swap / States events.
void ReadEvent(AEICoopSessionPlayerController& PC, const FEICoopGuestEvent& Event);
// Swap / States events for one guest (owner `To`).
void WriteSwap(const ei::swap::Table& Offers, int64 To, FEICoopGuestEvent& Out);
void WriteStates(const TMap<int64, int64>& Keys, const TMap<int64, uint8>& States, const TMap<int64, int64>& Heroes, const TMap<int64, int32>& Pings, int64 To, FEICoopGuestEvent& Out);
}
