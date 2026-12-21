#pragma once

#if WITH_DEV_AUTOMATION_TESTS
#include "CoreMinimal.h"
#include "EITestSeatNetDriver.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

class AEIMapActor;
class AEICoopSessionPlayerController;
class UEICoopSessionSubsystem;
struct FEICoopSessionAuthority;
class AEIUnit;
struct FEICoopSessionBaseline;
struct FEICoopSessionSpawn;
namespace ei { class Mob; }

// CL-661: the seat an isolated co-op test world plays, the host (standalone) or a guest (client). The tests used the
// editor's PIE net mode (SetPlayInEditorInitialNetMode), which a package does not have, so none of them ran there.
// UWorld::GetNetMode asks the world's net driver first, in every build: a guest's world carries a driver that is not a
// server (UEITestSeatNetDriver), a host's none. Production code is unchanged: it reads GetNetMode as in a real session.
namespace EICoopTestSeat
{
// Receive the current roster and field through the authority's real acknowledgement path.
bool ActivateGuest(UEICoopSessionSubsystem& Session, FEICoopSessionAuthority& Authority, AEICoopSessionPlayerController* Guest);
bool PickGuestPotion(FAutomationTestBase& Test, AEICoopSessionPlayerController& Guest, AEIUnit& Hero);
AEIMapActor* LoadGuestMap(UWorld* World, FAutomationTestBase& Test, const ei::Mob* Scenery = nullptr);
FEICoopSessionSpawn HeroRow(const AEIUnit& Hero, const FEICoopSessionBaseline& Header);

inline void Set(UWorld* World, ENetMode Mode)
{
	if (!World) return;
	if (Mode != NM_Client)
	{
		World->SetNetDriver(nullptr);
		return;
	}
	if (Cast<UEITestSeatNetDriver>(World->GetNetDriver())) return;
	World->SetNetDriver(NewObject<UEITestSeatNetDriver>(World));
}
}
#endif
