#include "EICoopGameMode.h"
#include "EICoopPlayerController.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "Misc/CommandLine.h"

// Opt-in integration fixture only. It mutates the actual authority unit, then
// uses the same producer and real RPCs as gameplay. Normal sessions never enter.
void AEICoopGameMode::PrepareViewProbe()
{
    auto& S=*CoopAuthority;
    S.ViewProbe=FParse::Param(FCommandLine::Get(),TEXT("EICoopViewProbe"));
    if(!S.ViewProbe)return;
    for(const auto& Pair:S.Entities)if(auto Unit=Pair.Value.Get())MetadataFor(Pair.Key,Unit);
    if(auto Guest=S.Entities.FindRef(S.GuestEntity).Get())
    {
        Guest->SetNameSource(TEXT("Ready üЖ"),{ei::unitview::NameKind::Literal,"Ready üЖ"});
        Guest->Stats.MaxHP+=11;Guest->Stats.MaxMana+=7;
        if(!Guest->Body.empty)Guest->Body.parts[0].max+=1;
        MetadataFor(S.GuestEntity,Guest); // Joining a running host receives version2 atomically.
    }
}
void AEICoopGameMode::BeginViewProbe(AEICoopPlayerController* Sender)
{
    auto& S=*CoopAuthority;
    if(!S.ViewProbe || S.ViewProbeStage || !S.Core || S.Core->epoch()!=1)return;
    auto Guest=S.Entities.FindRef(S.GuestEntity).Get();if(!Guest)return;
    for(auto& Peer:S.Peers)if(Peer.Controller.Get()==Sender && Peer.Ready)
    {
        Guest->SetNameSource(TEXT("Updated üЖ"),{ei::unitview::NameKind::Literal,"Updated üЖ"});
        Guest->Stats.MaxHP+=13;Guest->Stats.MaxMana+=5;
        if(!Guest->Body.empty)Guest->Body.parts[0].max+=1;
        MetadataFor(S.GuestEntity,Guest);
        Peer.HoldProbeMetadataUntil=S.Age+1.5;
        // The ordinary paced motion producer sends the new version meanwhile;
        // no extra unreliable RPC or increased per-frame packet budget.
        S.ViewProbeStage=1;
        return;
    }
}
