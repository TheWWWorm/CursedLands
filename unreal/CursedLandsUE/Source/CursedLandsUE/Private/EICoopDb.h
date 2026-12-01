#pragma once
// CoopDb (game/coop_db.gd, net_status.gd _rpc_db_digests / _rpc_db_rows): a
// co-op joiner plays with the host's database numbers. The joiner sends its
// table digests once admitted (and again after switching to the multiplayer
// database); the host answers with the differing tables' rows in parts; the
// joiner copies their non-text fields over its own rows and puts its own
// values back when it leaves the session (the next world that is not a
// client's).
#include "CoreMinimal.h"

class AEICoopSessionPlayerController;

namespace EICoopDb
{
// The largest part of the host's rows in one RPC (UE splits bunches above 64 KiB).
constexpr int32 PartBytes = 32 * 1024;
// Parts the host sends a joiner per tick (the reliable buffer holds 256 bunches).
constexpr int32 PartsPerTick = 4;

// Joiner: the digests when the database in use is not the one they were last sent for.
void GuestTick(AEICoopSessionPlayerController* PC);
// Host: a joiner's digests; the rows of the differing tables are queued in parts.
void HostDigests(AEICoopSessionPlayerController* PC, bool bLmp, const TArray<uint8>& Digests);
void HostTick(AEICoopSessionPlayerController* PC);
// Joiner: one part of the host's rows; the last one applies them.
void GuestRows(AEICoopSessionPlayerController* PC, int32 Index, int32 Count, const TArray<uint8>& Part);
// The joiner's own numbers back (a no-op when none were replaced).
void Restore();
bool Applied();

// Diagnostics for the automation test.
struct FCounters
{
	int32 DigestsSent = 0, TablesSent = 0, PartsSent = 0, FieldsApplied = 0, Restores = 0, Refused = 0;
};
FCounters& Counters();
}
