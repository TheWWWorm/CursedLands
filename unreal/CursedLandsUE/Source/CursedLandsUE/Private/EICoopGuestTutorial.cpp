#include "EICoopSessionPlayerController.h"
#include "EIHUD.h"
#include "HAL/PlatformTime.h"

void AEICoopSessionPlayerController::ReceiveGuestTutorial(const FString& Id, int64 Epoch)
{
	// Older hosts omitted the epoch. Their live field events can still be used.
	if (Epoch == 0 && HasGameplayBaseline())
	{
		Epoch = PendingGameplay.Epoch;
	}
	StageGuestTutorial(Id, Epoch, FPlatformTime::Seconds());
	FlushGuestTutorials();
}

void AEICoopSessionPlayerController::StageGuestTutorial(const FString& Id, int64 Epoch, double Now)
{
	constexpr int32 MaxPending = 16;
	if (Epoch <= 0 || Epoch < PendingGameplay.Epoch || Id.IsEmpty() || Id.Len() > 128)
	{
		return;
	}
	PendingTutorials.RemoveAll([&](const FGuestTutorialRequest& Request)
	{
		return Now - Request.Received > ei::tutorial::Stale
			|| (Request.Epoch == Epoch && Request.Id.Equals(Id, ESearchCase::IgnoreCase));
	});
	if (PendingTutorials.Num() >= MaxPending)
	{
		PendingTutorials.RemoveAt(0);
	}
	PendingTutorials.Add({Epoch, Id, Now});
}

TArray<FString> AEICoopSessionPlayerController::TakeGuestTutorials(int64 Epoch, double Now)
{
	TArray<FString> Ready;
	for (const auto& Request : PendingTutorials)
	{
		if (Request.Epoch == Epoch && Now - Request.Received <= ei::tutorial::Stale)
		{
			Ready.Add(Request.Id);
		}
	}
	PendingTutorials.RemoveAll([&](const FGuestTutorialRequest& Request)
	{
		return Request.Epoch <= Epoch || Now - Request.Received > ei::tutorial::Stale;
	});
	return Ready;
}

void AEICoopSessionPlayerController::FlushGuestTutorials()
{
	auto* Hud = Cast<AEIHUD>(GetHUD());
	if (!Hud || !HasGameplayBaseline() || PendingTutorials.IsEmpty())
	{
		return;
	}
	for (const FString& Id : TakeGuestTutorials(PendingGameplay.Epoch, FPlatformTime::Seconds()))
	{
		Hud->RequestTutorial(Id);
	}
}
