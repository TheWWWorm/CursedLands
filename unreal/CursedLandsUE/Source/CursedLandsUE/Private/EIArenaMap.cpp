#include "EIArenaHooks.h"
#include "EIMapActor.h"
#include "Components/BoxComponent.h"
#include "NavAreas/NavArea_Null.h"
#include "Engine/CollisionProfile.h"

void EIArenaHooks::BoundMap(AEIMapActor* Map)
{
    if (!Map || !Map->bArenaCoordinates) return;
    // The source NavGrid belongs to a single 64m terrain. Recast sees all nine
    // neighbouring native receivers, so give it the same four map edges.
    // Pawn-only walls also preserve that boundary for native avoidance; they
    // never occlude selection, spells or sight traces.
    for (int32 Edge=0;Edge<4;++Edge)
    {
        auto Box=NewObject<UBoxComponent>(Map);
        Box->SetupAttachment(Map->GetRootComponent());
        Box->SetMobility(EComponentMobility::Static);
        Box->SetBoxExtent(Edge<2?FVector(1,3201,2000):FVector(3201,1,2000));
        Box->SetRelativeLocation(Edge<2?FVector(Edge?6400:0,-3200,1000):FVector(3200,Edge==2?0:-6400,1000));
        Box->SetCollisionEnabled(ECollisionEnabled::QueryAndPhysics);
        Box->SetCollisionResponseToAllChannels(ECR_Ignore);
        Box->SetCollisionResponseToChannel(ECC_Pawn,ECR_Block);
        Box->SetCanEverAffectNavigation(true);
        Box->bDynamicObstacle=true;
        Box->SetAreaClassOverride(UNavArea_Null::StaticClass());
        Box->SetHiddenInGame(true);
        Box->RegisterComponent();Map->AddInstanceComponent(Box);
    }
}
