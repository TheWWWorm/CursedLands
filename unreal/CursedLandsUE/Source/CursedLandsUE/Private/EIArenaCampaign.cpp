#include "EICampaignSubsystem.h"
#include "EIArenaState.h"
#include "EIFormats_transitions.h"
#include "Serialization/MemoryWriter.h"

FString UEICampaignSubsystem::StateFingerprint()const{
    // Read-only regression evidence. No save slot, travel flag or zone is
    // consumed; hashing the stored bytes retains private pending-party state.
    TArray<uint8> Bytes;FMemoryWriter Out(Bytes);auto Put=[&Out](auto Value){Out<<Value;};
    auto Digest=[](const TArray<uint8>& Value){auto Hash=ei::transitions::sha256(Value.GetData(),size_t(Value.Num()));FString Text;for(auto B:Hash)Text+=FString::Printf(TEXT("%02x"),B);return Text;};
    Put(ActiveCampaign);Put(LocalViewMode);Put(bTrip);Put(TripFrom);Put(TripTo);Put(TripEntrance);Put(Digest(TripParty));
    TArray<FString> Keys;Zones.GetKeys(Keys);Keys.Sort();Put(Keys.Num());for(const auto& Key:Keys){Put(Key);Put(Digest(Zones.FindChecked(Key)));}
    auto Island=[&Put](const FEIIslandReturn& R){Put(R.Allod);Put(R.Zone);Put(R.Entrance);Put(R.Poses.Num());for(const auto& P:R.Poses){Put(P.Unit);Put(P.Pos);Put(P.Facing);}};
    Keys.Reset();IslandReturns.GetKeys(Keys);Keys.Sort();Put(Keys.Num());for(const auto& Key:Keys){Put(Key);Island(IslandReturns.FindChecked(Key));}
    Keys.Reset();SideQuests.GetKeys(Keys);Keys.Sort();Put(Keys.Num());for(const auto& Key:Keys){Put(Key);Put(SideQuests.FindChecked(Key));}
    Put(bPendingResume);Put(bArrivalResume);Island(PendingResume);Island(ArrivalResume);Put(Travels);Put(TravelLog);Put(SmokeLegs);Put(TravelMapLog);Put(IslandTrips);Put(IslandLog);Out.Close();return Digest(Bytes);
}
bool AEIArenaGameMode::CampaignUnchanged()const{if(!Arena||Arena->CampaignBefore.IsEmpty())return true;auto Campaign=UEICampaignSubsystem::Get(this);return Campaign&&Campaign->StateFingerprint()==Arena->CampaignBefore;}
