#pragma once
// The field log's wrapped message lines, kept up to date by appending (AUD-d318e9e). Each new message used to rewrap
// the whole retained history (up to AEIPlayGameState::MaxMessages records, a font measure per word). The log only
// ever appends at the end and drops from the front at its cap, so only the new messages are wrapped and the dropped
// ones' lines removed. A reset (a restored or a guest's new log) shows as more drops or adds than the counts allow
// and falls back to a full rewrap, as does a new font or width.
#include "CoreMinimal.h"
#include "EIPlayGameState.h"

namespace EIFieldLogWrap
{
// Wrapped: the lines; PerMessage: how many lines each retained message wrapped to; WrappedAdded: Added at the last
// update. Wrap(Out, Message) appends a message's lines to Out. Returns how many messages were wrapped.
template <typename LineT, typename WrapT>
int32 Update(TArray<LineT>& Wrapped, TArray<int32>& PerMessage, int32& WrappedAdded, const TArray<FEIMessage>& Messages,
	int32 Added, bool bFull, WrapT&& Wrap)
{
	const int32 New = Added - WrappedAdded;
	const int32 Dropped = PerMessage.Num() + New - Messages.Num();
	if (!bFull && New == 0 && Dropped == 0)
	{
		return 0;
	}
	if (bFull || New < 0 || New > Messages.Num() || Dropped < 0 || Dropped > PerMessage.Num())
	{
		Wrapped.Reset();
		PerMessage.Reset();
		for (const FEIMessage& M : Messages)
		{
			const int32 Before = Wrapped.Num();
			Wrap(Wrapped, M);
			PerMessage.Add(Wrapped.Num() - Before);
		}
		WrappedAdded = Added;
		return Messages.Num();
	}
	int32 Lines = 0;
	for (int32 I = 0; I < Dropped; ++I)
	{
		Lines += PerMessage[I];
	}
	Wrapped.RemoveAt(0, FMath::Min(Lines, Wrapped.Num()), EAllowShrinking::No);
	PerMessage.RemoveAt(0, Dropped, EAllowShrinking::No);
	for (int32 I = Messages.Num() - New; I < Messages.Num(); ++I)
	{
		const int32 Before = Wrapped.Num();
		Wrap(Wrapped, Messages[I]);
		PerMessage.Add(Wrapped.Num() - Before);
	}
	WrappedAdded = Added;
	return New;
}
}
