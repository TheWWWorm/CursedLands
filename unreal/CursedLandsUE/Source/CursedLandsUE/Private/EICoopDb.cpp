#include "EICoopDb.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EIFormats_coopdb.h"
#include "Engine/World.h"

namespace
{
struct FOverlayState
{
	ei::coopdb::Overlay Overlay;
	std::weak_ptr<ei::Database> Target;
	bool bHooked = false;
};
FOverlayState& State()
{
	static FOverlayState S;
	return S;
}

std::shared_ptr<ei::Database> CurrentDb(const UObject* Context)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	return Data && Data->IsOpen() ? Data->Game().db : nullptr;
}

bool CoopDbLmpData(const UObject* Context)
{
	const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(Context);
	return Lmp && Lmp->DataOn();
}

// The joiner left the session: the next world that is not a client's gets its own numbers back.
void Hook()
{
	FOverlayState& S = State();
	if (S.bHooked) return;
	S.bHooked = true;
	FWorldDelegates::OnWorldInitializedActors.AddLambda([](const FActorsInitializedParams& Params)
	{
		if (Params.World && Params.World->IsGameWorld() && Params.World->GetNetMode() != NM_Client) EICoopDb::Restore();
	});
}
}

namespace EICoopDb
{
FCounters& Counters()
{
	static FCounters C;
	return C;
}

bool Applied()
{
	return !State().Overlay.empty();
}

void Restore()
{
	FOverlayState& S = State();
	if (S.Overlay.empty()) return;
	if (const std::shared_ptr<ei::Database> Db = S.Target.lock()) ei::coopdb::restore(*Db, S.Overlay);
	S.Overlay = {};
	S.Target.reset();
	++Counters().Restores;
	UE_LOG(LogTemp, Display, TEXT("CoopDb: own database values restored"));
}

void GuestTick(AEICoopSessionPlayerController* PC)
{
	const std::shared_ptr<ei::Database> Db = CurrentDb(PC);
	if (!Db || PC->DbDigestsFor.lock() == Db) return;
	// NetStatus.send_db_digests: "#lmp" says which database they are of.
	PC->DbDigestsFor = Db;
	const ei::Bytes Bytes = ei::coopdb::encodeDigests(ei::coopdb::digests(*Db));
	PC->ServerSessionDbDigests(CoopDbLmpData(PC), TArray<uint8>(Bytes.data(), int32(Bytes.size())));
	++Counters().DigestsSent;
}

void HostDigests(AEICoopSessionPlayerController* PC, bool bLmp, const TArray<uint8>& Digests)
{
	// _rpc_db_digests: only an admitted player's, of the database the host plays.
	int64 Owner = 0;
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(PC);
	const std::shared_ptr<ei::Database> Db = CurrentDb(PC);
	ei::coopdb::Digests Theirs;
	if (!PC->HasAuthority() || !Session || !Session->ReadOwner(PC, Owner) || !Db || bLmp != CoopDbLmpData(PC) || Digests.Num() > int32(ei::coopdb::MaxFrame)
		|| !ei::coopdb::decodeDigests(ei::Bytes(Digests.GetData(), Digests.GetData() + Digests.Num()), Theirs))
	{
		++Counters().Refused;
		return;
	}
	const ei::coopdb::Tables Rows = ei::coopdb::rowsFor(*Db, Theirs);
	if (Rows.empty()) return;
	const ei::Bytes Bytes = ei::coopdb::encodeTables(Rows);
	if (Bytes.size() > ei::coopdb::MaxFrame) return;
	PC->DbOut.Reset();
	for (size_t At = 0; At < Bytes.size(); At += PartBytes)
	{
		const size_t N = FMath::Min<size_t>(PartBytes, Bytes.size() - At);
		PC->DbOut.Emplace(Bytes.data() + At, int32(N));
	}
	PC->DbOutNext = 0;
	Counters().TablesSent += int32(Rows.size());
	FString Names;
	for (const auto& T : Rows) Names += (Names.IsEmpty() ? TEXT("") : TEXT(", ")) + FString(UTF8_TO_TCHAR(T.first.c_str()));
	UE_LOG(LogTemp, Display, TEXT("CoopDb: host database tables sent to %lld: %s"), Owner, *Names);
}

void HostTick(AEICoopSessionPlayerController* PC)
{
	if (PC->DbOutNext < PC->DbOut.Num() && PC->ClientSessionDbRows(PC->DbOutNext, PC->DbOut.Num(), PC->DbOut[PC->DbOutNext]))
	{
		++PC->DbOutNext;
		++Counters().PartsSent;
	}
    if (PC->DbOutNext >= PC->DbOut.Num() && PC->DbOut.Num() && PC->BulkAccepted()) PC->DbOut.Reset();
}

void GuestRows(AEICoopSessionPlayerController* PC, int32 Index, int32 Count, const TArray<uint8>& Part)
{
	const int32 MaxParts = int32(ei::coopdb::MaxFrame / PartBytes) + 1;
	if (Index == 0)
	{
		PC->DbIn.Reset();
		PC->DbInNext = 0;
	}
	if (Count <= 0 || Count > MaxParts || Index != PC->DbInNext || Index >= Count || Part.Num() > PartBytes || PC->DbIn.Num() + Part.Num() > int32(ei::coopdb::MaxFrame))
	{
		if (Index != 0 || Count <= 0) ++Counters().Refused;
		PC->DbIn.Reset();
		PC->DbInNext = 0;
		return;
	}
	PC->DbIn.Append(Part);
	PC->DbInNext = Index + 1;
	if (PC->DbInNext < Count) return;
	PC->DbInNext = 0;
	ei::coopdb::Tables Rows;
	const bool bOk = ei::coopdb::decodeTables(ei::Bytes(PC->DbIn.GetData(), PC->DbIn.GetData() + PC->DbIn.Num()), Rows);
	PC->DbIn.Reset();
	const std::shared_ptr<ei::Database> Db = CurrentDb(PC);
	if (!bOk || !Db)
	{
		++Counters().Refused;
		return;
	}
	// Another database than the one the overlay is on (the multiplayer one): that one's own values first.
	FOverlayState& S = State();
	if (!S.Overlay.empty() && S.Target.lock() != Db) Restore();
	Hook();
	S.Target = Db;
	const int Fields = ei::coopdb::apply(*Db, S.Overlay, Rows);
	Counters().FieldsApplied += Fields;
	UE_LOG(LogTemp, Display, TEXT("CoopDb: host database values in %d tables: %d fields"), int32(Rows.size()), Fields);
}
}
