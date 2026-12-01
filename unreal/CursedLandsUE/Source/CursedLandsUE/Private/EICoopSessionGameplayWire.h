#pragma once
#include "EICoopSessionGameplayTypes.h"
#include "EIFormats_coop_gameplay.h"
#include "EICoopViewWire.h"
namespace EICoopSessionWire {
inline ei::coopgame::Header Header(const FEICoopSessionBaseline& In) {
    // The wire's signs only; ei::coopgame::valid decides the rest (host 0: a zone held without the host's hero, AUD-039769e).
    if(In.Epoch<=0 || In.Baseline<=0 || In.Roster<=0 || In.Serial<=0 || In.Owned<=0 || In.Host<0 || In.Count<=0)return {};
    return {uint64(In.Epoch),uint64(In.Baseline),uint64(In.Roster),uint64(In.Serial),uint64(In.Owned),uint64(In.Host),In.LocalOwner,size_t(In.Count),TCHAR_TO_UTF8(*In.Zone),TCHAR_TO_UTF8(*In.Map),TCHAR_TO_UTF8(*In.Mob)};
}
inline ei::coopview::Metadata Metadata(const FEICoopSessionView& In,int64 Epoch) {
    auto Out=EICoopViewWire::Decode(In.Shape,Epoch);
    Out.owner=In.Shape.Owner==-1?In.CommandOwner:-2;return Out;
}
inline ei::coopgame::Row Row(const FEICoopSessionSpawn& In,int64 Epoch,int64 Serial) {
    return {Metadata(In.View,Epoch),EICoopViewWire::Decode(In.Motion,Epoch,Serial)};
}
}
