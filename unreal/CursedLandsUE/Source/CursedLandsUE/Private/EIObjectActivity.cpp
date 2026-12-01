#include "EIObjectActivity.h"

#include "EIArenaHooks.h"
#include "EIBriefings.h"
#include "EIArenaGameMode.h"
#include "EICoopGameMode.h"
#include "EICoopSessionPlayGameMode.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_activity.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EngineUtils.h"
#include "EIPlayGameMode.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"


UEIObjectActivity* UEIObjectActivity::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIObjectActivity>() : nullptr;
}

bool UEIObjectActivity::IsFrozen(const AEIUnit* Unit) const
{
	return Unit && Unit->bActivityFrozen;
}

void UEIObjectActivity::SetFrozen(AEIUnit* Unit, bool bFreeze)
{
	if (!Unit || Unit->bActivityFrozen == bFreeze)
	{
		return;
	}
	Unit->bActivityFrozen = bFreeze;
	Frozen += bFreeze ? 1 : -1;
	Freezes += bFreeze ? 1 : 0;
	Wakes += bFreeze ? 0 : 1;
	Unit->SetActorTickEnabled(!bFreeze);
	if (bFreeze)
	{
		Unit->SnapFogFade();  // a fade left halfway would hold while frozen
	}
	if (UCharacterMovementComponent* Move = Unit->GetCharacterMovement())
	{
		Move->SetComponentTickEnabled(!bFreeze && !Unit->bGridMotored);
		if (bFreeze)
		{
			Move->StopMovementKeepPathing();
		}
	}
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController()))
	{
		AI->SetActorTickEnabled(!bFreeze);
		if (UPathFollowingComponent* Path = AI->GetPathFollowingComponent())
		{
			Path->SetComponentTickEnabled(!bFreeze);
		}
		if (UAIPerceptionComponent* Senses = AI->GetPerceptionComponent(); Senses && Unit->IsAlive())
		{
			Senses->SetSenseEnabled(UAISense_Sight::StaticClass(), !bFreeze);
		}
	}
	// A unit frozen mid-step stands instead of walking in place; its order and
	// path remain, and the next step walks again.
	if (bFreeze)
	{
		Unit->StandWhileFrozen();
	}
}

void UEIObjectActivity::WakeUnit(AEIUnit* Unit)
{
	if (Enabled == 1 && Unit && !Unit->bPlayerUnit && Unit->IsAlive())
	{
		Counters.Add(Unit, ei::activity::rearm(uint32(Unit->ScriptId)));
		SetFrozen(Unit, false);
	}
}

void UEIObjectActivity::WakeAt(const FVector& At, float RadiusMetres)
{
	if (Enabled != 1)
	{
		return;
	}
	const auto Centre = ei::activity::cellOf(float(At.X / 100.0), float(-At.Y / 100.0));
	TSet<FIntPoint> Cells;
	for (const auto& O : ei::activity::wakeOffsets(RadiusMetres))
	{
		Cells.Add(FIntPoint(Centre.first + O.first, Centre.second + O.second));
	}
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		const FVector L = EILogicAt(*It);
		const auto C = ei::activity::cellOf(float(L.X / 100.0), float(-L.Y / 100.0));
		if (Cells.Contains(FIntPoint(C.first, C.second)))
		{
			WakeUnit(*It);
		}
	}
}

void UEIObjectActivity::WakePassNow()
{
	if (Enabled < 0)
	{
		Arm();
	}
	if (Enabled == 1)
	{
		WakePass();
	}
}

bool UEIObjectActivity::Stays(const AEIUnit* Unit)
{
	const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController());
	return AI && (AI->IsAlert() || AI->AlwaysActive() || AI->HasNoticedHostile());
}

bool UEIObjectActivity::ModeKeepsActiveSet(const AGameModeBase* Mode)
{
	// object_activity.gd applies(): world.authority. The campaign authority keeps an active set, the menu-backed co-op
	// campaign host too (Port audit AUD-d7b0275: it was excluded, so its revisits skipped the absence catch-up). The
	// arena and the opt-in LAN co-op prototype update everything.
	return Cast<AEIPlayGameMode>(Mode) && !Cast<AEICoopGameMode>(Mode) && !Cast<AEIArenaGameMode>(Mode);
}

void UEIObjectActivity::Arm()
{
	UWorld* World = GetWorld();
	// A zone of map.txt type "game" on the authority (Session world mode 1): edge
	// and brief zones, the arena and the menu's island update everything.
	const AGameModeBase* Mode = World ? World->GetAuthGameMode() : nullptr;
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	const bool bApplies = World && World->IsGameWorld() && ModeKeepsActiveSet(Mode)
		&& Daylight && Daylight->IsRunning() && Daylight->Zone.type == "game" && !FParse::Param(FCommandLine::Get(), TEXT("EINoActivity"));
	Enabled = bApplies ? 1 : 0;
	if (!bApplies)
	{
		return;
	}
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		AEIUnit* U = *It;
		if (U->bPlayerUnit || !U->IsAlive())
		{
			continue;
		}
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		if (AI && AI->AlwaysActive())
		{
			Counters.Add(U, ei::activity::rearm(uint32(U->ScriptId)));
		}
		else
		{
			SetFrozen(U, true);
		}
	}
}

bool UEIObjectActivity::ArmForAbsence()
{
	if (Enabled < 0)
	{
		Arm();
	}
	return Enabled == 1;
}

float UEIObjectActivity::WakeRadiusOf(const AEIUnit& U)
{
	// 58dff0's sight and life-sense terms, with the unit's effects (Detect Life, Eagle Eye), as the trap wake pass
	// and Godot's object_activity.gd read them. Port audit AUD-459a381: the base life sense left a Detect Life
	// party's newly reached cells frozen.
	const AEIUnitAI* AI = Cast<AEIUnitAI>(U.GetController());
	const float Sight = (AI ? AI->SightRadius() / 100.0f : U.SightCm() / 100.0f) * U.SightFactor();
	return ei::activity::wakeRadius(Sight, U.LifeSense());
}

// The wake pass opens the server tick (world.gd _tick_body, 58dff0): what it wakes acts in this tick.
void UEIObjectActivity::WakePass()
{
	UWorld* World = GetWorld();
	TSet<FIntPoint> Cells;
	TArray<AEIUnit*> Others;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		AEIUnit* U = *It;
		if (U->bAbsent)
		{
			continue;  // not deployed yet: it wakes nothing
		}
		if (U->bPlayerUnit)
		{
			const float Radius = WakeRadiusOf(*U);
			const FVector L = EILogicAt(U);
			const auto Centre = ei::activity::cellOf(float(L.X / 100.0), float(-L.Y / 100.0));
			for (const auto& O : ei::activity::wakeOffsets(Radius))
			{
				Cells.Add(FIntPoint(Centre.first + O.first, Centre.second + O.second));
			}
		}
		else if (U->IsAlive())
		{
			Others.Add(U);
		}
	}
	for (AEIUnit* U : Others)
	{
		const FVector L = EILogicAt(U);
		const auto C = ei::activity::cellOf(float(L.X / 100.0), float(-L.Y / 100.0));
		// Conversation actors keep updating; a unit spawned during play starts awake.
		if (Cells.Contains(FIntPoint(C.first, C.second)) || UEIBriefingSubsystem::IsCast(U) || (!U->bActivityFrozen && !Counters.Contains(U)))
		{
			Counters.Add(U, ei::activity::rearm(uint32(U->ScriptId)));
			SetFrozen(U, false);
		}
	}
}

void UEIObjectActivity::ExpirePass()
{
	for (auto It = Counters.CreateIterator(); It; ++It)
	{
		AEIUnit* U = It.Key().Get();
		if (!U || !U->IsAlive())
		{
			It.RemoveCurrent();
			continue;
		}
		It.Value() = ei::activity::expire(It.Value(), uint32(U->ScriptId), Stays(U));
		if (It.Value() <= 0)
		{
			SetFrozen(U, true);
			It.RemoveCurrent();
		}
	}
}

void UEIObjectActivity::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	TickStartHandle = FWorldDelegates::OnWorldTickStart.AddUObject(this, &UEIObjectActivity::TickStart);
}

void UEIObjectActivity::Deinitialize()
{
	FWorldDelegates::OnWorldTickStart.Remove(TickStartHandle);
	Super::Deinitialize();
}

void UEIObjectActivity::TickStart(UWorld* InWorld, ELevelTick TickType, float DeltaSeconds)
{
	if (!HasSimulationAuthority(this)) return;
	UWorld* World = GetWorld();
	if (InWorld != World || !World || !World->HasBegunPlay() || World->IsPaused() || TickType == LEVELTICK_TimeOnly || TickType == LEVELTICK_PauseTick)
	{
		return;
	}
	// The zone's clock starts with its setup: wait for it, a moment at most.
	if (Enabled < 0 && ((Armed += DeltaSeconds) >= 3.0f || (UEIDaylightSubsystem::Get(this) && UEIDaylightSubsystem::Get(this)->IsRunning())))
	{
		Arm();
	}
	if (Enabled != 1)
	{
		return;
	}
	for (Accumulated += DeltaSeconds; Accumulated >= ei::play::LogicTick; Accumulated -= ei::play::LogicTick)
	{
		WakePass();
		++ExpiresDue;
	}
}

void UEIObjectActivity::TickAuthority(float DeltaTime)
{
	// After the objects updated (ObjectActivity.expire).
	for (; ExpiresDue > 0; --ExpiresDue)
	{
		ExpirePass();
	}
}
