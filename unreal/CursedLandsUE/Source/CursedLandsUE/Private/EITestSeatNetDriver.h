#pragma once

#include "CoreMinimal.h"
#include "Engine/NetDriver.h"
#include "EITestSeatNetDriver.generated.h"

// CL-661: the net driver a co-op test world carries to play a guest's seat (EICoopTestSeat). UWorld::GetNetMode asks the
// world's driver first in every build, and a driver that is not a server is a client's. It has no connections and is
// never initialised, listed in a world context or ticked, so the engine's own teardown has nothing to close: a demo
// driver with a stub server connection crashed the collector (pkg-amd-49d479cca). Only tests create it.
UCLASS(Transient, NotBlueprintable)
class UEITestSeatNetDriver : public UNetDriver
{
	GENERATED_BODY()
public:
	UEITestSeatNetDriver(const FObjectInitializer& ObjectInitializer = FObjectInitializer::Get()) : Super(ObjectInitializer) {}
	virtual bool IsServer() const override { return false; }
	virtual bool IsAvailable() const override { return true; }
	virtual bool IsNetResourceValid() override { return false; }
};
