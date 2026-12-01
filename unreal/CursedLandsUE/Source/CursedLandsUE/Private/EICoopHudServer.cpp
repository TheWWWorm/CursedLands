#include "EICoopGameMode.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "EngineGlobals.h"

uint64 AEICoopGameMode::HUDWorldEpoch() const
{
    const auto& S=*CoopAuthority;
    return HasAuthority() && GetNetMode()!=NM_Client && S.Loaded && !S.Finished && S.Core?S.Core->epoch():0;
}
const ei::unitview::Record* AEICoopGameMode::ReadHUDView(int64 Entity)
{
    const auto Epoch=HUDWorldEpoch();if(!Epoch)return nullptr;
    auto& S=*CoopAuthority;const auto Unit=S.Entities.FindRef(Entity).Get();if(!Unit || Unit->GetWorld()!=GetWorld())return nullptr;
    // Reuse the existing sampled metadata. Hot UI poses copy only fixed values;
    // this never rebuilds strings/gear for all entities every presentation frame.
    if(!S.Metadata.Contains(Entity))MetadataFor(Entity,Unit);
    const auto& Metadata=S.Metadata.FindChecked(Entity);auto& View=S.HUDViews[Entity];
    const auto Current=View.read();
    if(!Current || Current->identity.epoch!=Epoch)
    {
        View.prepare(Epoch);
        if(!View.baseline(EICoopViewWire::Decode(Metadata,int64(Epoch)),
            EICoopViewWire::Decode(EICoopViewWire::CaptureMotion(*Unit,Entity,Metadata.Version),int64(Epoch),int64(GFrameCounter+1))))return nullptr;
    }
    else
    {
        if(uint64(Metadata.Version)>View.metadataVersion())View.metadata(EICoopViewWire::Decode(Metadata,int64(Epoch)));
        View.motion(EICoopViewWire::Decode(EICoopViewWire::CaptureMotion(*Unit,Entity,Metadata.Version),int64(Epoch),int64(GFrameCounter+1)));
    }
    return View.read();
}
AActor* AEICoopGameMode::HUDSubject(int64 Entity) const
{
    return HUDWorldEpoch()?CoopAuthority->Entities.FindRef(Entity).Get():nullptr;
}
TArray<int64> AEICoopGameMode::HUDParty() const
{
    TArray<int64> Out;if(!HUDWorldEpoch())return Out;
    for(const auto& Pair:CoopAuthority->Entities)
        if(const auto Unit=Pair.Value.Get();Unit && Unit->bPlayerUnit && Unit->IsAlive())
        {int32 Player=-1;uint64 Epoch=0;if(TryGetAuthorityOwner(Unit,Player,Epoch))Out.Add(Pair.Key);}
    Out.Sort();return Out;
}
bool AEICoopGameMode::HUDHero(int64 Entity) const
{
    // Explicit server-declared hero IDs of this two-party prototype. This is
    // not a faction/player-flag inference or a six-player/mercenary roster.
    return HUDWorldEpoch() && Entity>0 && CoopAuthority->Entities.FindRef(Entity).IsValid() &&
        (Entity==CoopAuthority->HostEntity || Entity==CoopAuthority->GuestEntity);
}
TArray<int64> AEICoopGameMode::HUDSubjects() const
{
    TArray<int64> Out;if(!HUDWorldEpoch())return Out;
    for(const auto& Pair:CoopAuthority->Entities)if(Pair.Value.IsValid())Out.Add(Pair.Key);
    Out.Sort();return Out;
}
