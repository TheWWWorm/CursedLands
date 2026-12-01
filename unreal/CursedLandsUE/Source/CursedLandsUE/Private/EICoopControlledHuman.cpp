#include "EICoopSessionSubsystem.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopInternal.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/World.h"

bool UEICoopSessionSubsystem::ReadControlledHuman(const AEIUnit* Unit,int64& HumanOwner,uint64& WorldEpoch,bool* IsHumanHero) const
{
    HumanOwner=-1;WorldEpoch=0;if(IsHumanHero)*IsHumanHero=false;
    if(!IsInGameThread() || !IsValid(Unit) || Unit->IsActorBeingDestroyed() || !GameplayReady() || !Authority || !Authority->Gameplay || !Authority->Roster)return false;
    const auto& Game=*Authority->Gameplay;const auto Mode=Game.Mode.Get();const auto World=Authority->World.Get();
    if(!World || World->bIsTearingDown || !Mode || !Mode->HasAuthority() || Mode->GetWorld()!=World || Unit->GetWorld()!=World || !Unit->HasAuthority() ||
        World->GetNetMode()==NM_Client || !Game.Core || !Authority->Epoch || Game.Core->epoch()!=Authority->Epoch)return false;
    if(ei::coop::compatible(EICoopBridge::Portable(Authority->Manifest),Game.Core->expected_manifest())!=ei::coop::Compatibility::Match)return false;
    const int64* Entity=nullptr;
    for(const auto& Entry:Game.EntityForUnit)if(Entry.Key.Get()==Unit){Entity=&Entry.Value;break;}
    if(!Entity || *Entity<=0)return false;
    const auto Actual=Game.Entities.Find(*Entity);
    if(!Actual || Actual->Get()!=Unit)return false;
    ei::coop::Player Granted=-1;
    if(!Game.Core->owner(uint64(*Entity),Granted) || Granted<0)return false;
    bool Connected=false;int64 Authenticated=-1;ei::coop::Player Observed=-1;
    if(Granted==0)
    {
        const auto Host=Authority->Host.Get();
        Connected=Host && ReadOwner(Host,Authenticated) && Authenticated==0 &&
            Game.Core->controlledOwner(uint64(*Entity),0,Authenticated,Authority->Epoch,Observed);
    }
    else
    {
        for(const auto& Peer:Authority->Peers)
        {
            if(!Peer || !Peer->Admitted || Peer->Closing || Peer->Owner.value!=Granted)continue;
            const auto Controller=Peer->Controller.Get();
            // ReadOwner verifies current reciprocal controller/transport/world
            // and authenticated roster binding; a retained owner grant alone
            // must not make a disconnected AI orphan a controlled participant.
            if(Controller && ReadOwner(Controller,Authenticated) && Authenticated==Granted &&
                Game.Core->controlledOwner(uint64(*Entity),Peer->Handle.value,Authenticated,Authority->Epoch,Observed))
            {Connected=true;break;}
        }
    }
    if(!Connected || Observed!=Granted)return false;
    HumanOwner=Observed;WorldEpoch=Authority->Epoch;
    if(IsHumanHero)
    {
        const auto Hero=Game.OwnerEntity.Find(HumanOwner);
        *IsHumanHero=Hero && *Hero==*Entity;
    }
    return true;
}
