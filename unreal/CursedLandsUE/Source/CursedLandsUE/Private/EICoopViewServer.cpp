#include "EICoopGameMode.h"
#include "EICoopState.h"
#include "EICoopPlayerController.h"
#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "Engine/NetConnection.h"

const FEICoopViewMetadata& AEICoopGameMode::MetadataFor(int64 Entity,AEIUnit* Unit)
{
    auto& S=*CoopAuthority;int32 Player=-1;uint64 Epoch=0;
    TryGetAuthorityOwner(Unit,Player,Epoch);
    auto Value=EICoopViewWire::Capture(*Unit,Entity,Player);
    auto& Cached=S.Metadata.FindOrAdd(Entity);
    if(Cached.Version>0)
    {
        Value.Version=Cached.Version;
        if(!FEICoopViewMetadata::StaticStruct()->CompareScriptStruct(&Cached,&Value,0))++Value.Version;
    }
    Cached=MoveTemp(Value);return Cached;
}
void AEICoopGameMode::TickViewMetadata()
{
    auto& S=*CoopAuthority;
    if(!S.Core || !S.Loaded || S.Finished)return;
    if(S.Age>=S.NextViewMetadata)
    {
        S.NextViewMetadata=S.Age+.25; // Stable data only; hot poses never allocate these strings each frame.
        for(auto& Pair:S.Entities)if(auto Unit=Pair.Value.Get())MetadataFor(Pair.Key,Unit);
    }
    for(auto& Peer:S.Peers)
        if(Peer.Ready && Peer.Controller.IsValid())
        {
            const auto Connection=Peer.Controller->GetNetConnection();
            if(!Connection || !Connection->IsNetReady() || S.Age<Peer.HoldProbeMetadataUntil)continue;
            auto& Chunk=Peer.MetadataChunk;Chunk.Reset(8);
            for(const auto& Pair:S.Metadata)
                if(Peer.SentMetadata.FindRef(Pair.Key)<Pair.Value.Version)
                {Chunk.Add(Pair.Value);if(Chunk.Num()==8)break;}
            if(Chunk.IsEmpty() || !Connection->IsNetReady())continue;
            Peer.Controller->ClientViewMetadata(int64(S.Core->epoch()),Chunk);
            for(const auto& Value:Chunk)Peer.SentMetadata.Add(Value.Entity,Value.Version);
            ++S.MetadataRPCs;S.MetadataRows+=Chunk.Num();
        }
}
