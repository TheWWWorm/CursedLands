#include "EICoopPlayerController.h"
#include "EICoopReplica.h"

uint64 AEICoopPlayerController::SeatUnitKey(const AActor* Body) const
{
    if (!Body) return 0;
    if (const auto* Replica = Cast<AEICoopReplica>(Body)) return uint64(Replica->Entity);
    // A local co-op seat uses the authority's actors with the same HUD entity numbers.
    for (const int64 Entity : HUDSubjects())
        if (HUDSubject(Entity) == Body) return uint64(Entity);
    return 0;
}
