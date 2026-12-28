#pragma once

#include "CoreMinimal.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"

// A panel's pause (the Esc menu, the wiki, the objectives page, the exit box, the end notice, the route map, the aim
// wheel): released only when this panel's own request paused the world.
// Godot restores a solo pause snapshot it actually took. Restoring "was it running when I opened" instead let a
// panel whose pause the co-op mode refused unpause a shared pause a permitted guest took while it was open
// (AUD-97148e7, AUD-0153238): UE routes SetPause(false) to ClearPause past the pause admission.
struct FEIPauseClaim
{
	bool bClaimed = false;

	// Pauses the world for the panel; claims it only when the world was running and is now paused.
	void Acquire(const UObject* WorldContext)
	{
		APlayerController* PC = Seat(WorldContext);
		const bool bRunning = PC && !PC->IsPaused();
		if (bRunning) PC->SetPause(true);
		bClaimed = (bRunning || bClaimed) && PC && PC->IsPaused();  // asked again under its own pause: still its own
	}
	// Ends the panel's pause if it holds one; another seat's or an earlier pause stays.
	void Release(const UObject* WorldContext)
	{
		APlayerController* PC = bClaimed ? Seat(WorldContext) : nullptr;
		if (PC) PC->SetPause(false);
		bClaimed = false;
	}
	// A player worked the clock while the panel is up: the pause, or the running world, is that player's from here.
	void Yield() { bClaimed = false; }
	// This seat's player controller (the one the panels always paused through).
	static APlayerController* Seat(const UObject* WorldContext)
	{
		const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
		return World ? World->GetFirstPlayerController() : nullptr;
	}
};
