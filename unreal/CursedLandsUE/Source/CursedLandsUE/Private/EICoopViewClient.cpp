#include "EICoopPlayerController.h"
#include "EICoopReplica.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

const ei::unitview::Record* AEICoopPlayerController::ReadView(int64 Entity) const
{
    const auto& S=*CoopClient;if(!S.Baseline)return nullptr;
    const auto Actor=Replicas.FindRef(Entity);const auto View=Actor?Actor->ReadView():nullptr;
    return View && View->identity.epoch==uint64(S.Epoch)?View:nullptr;
}
int32 AEICoopPlayerController::LocalPlayerSlot() const {const auto CommandOwner=CoopClient->LocalPlayer;return CommandOwner>=0 && CommandOwner<=5?int32(CommandOwner):-1;}
int64 AEICoopPlayerController::LocalCommandOwner() const {return CoopClient->LocalPlayer;}
int64 AEICoopPlayerController::ReplicaEpoch() const { return CoopClient->Epoch; }
AActor* AEICoopPlayerController::PresentationActor(int64 Entity) const { return ReadView(Entity)?Replicas.FindRef(Entity).Get():nullptr; }
TArray<int64> AEICoopPlayerController::PartyViews() const
{
    TArray<int64> Result;
    for(const auto& Pair:Replicas)
        if(const auto View=ReadView(Pair.Key);View && ei::unitview::canSelectOwned(*View,LocalCommandOwner(),uint64(ReplicaEpoch())))Result.Add(Pair.Key);
    Result.Sort();return Result;
}
bool AEICoopPlayerController::InstallViewActors(int64 Epoch,int64 Serial,int32 LocalPlayer,int64 Owned,int64 Host,const TArray<FEICoopSpawn>& Units)
{
    auto& S=*CoopClient;
    if(Epoch<=S.Epoch || !EICoopViewWire::ValidBaseline(Units,Epoch,Serial,LocalPlayer,Owned,Host))return false;
    TMap<int64,TObjectPtr<AEICoopReplica>> Next;
    TArray<TWeakObjectPtr<AEICoopReplica>> Created;
    bool Committed=false;
    ON_SCOPE_EXIT { if(!Committed)for(auto Weak:Created)if(auto Actor=Weak.Get())Actor->Destroy(); };
    for(const auto& Row:Units)
    {
        auto Actor=GetWorld()->SpawnActor<AEICoopReplica>();
        if(!Actor)return false;
        Created.Add(Actor);
        if(!Actor->Initialize(Row,Epoch,Serial))return false;
        Next.Add(Row.Motion.Entity,Actor);
    }
    // No prior actor, read model, owner or epoch changes before every row and
    // real local figure succeeds. This also atomically clears old future poses.
    for(const auto& Pair:Replicas)if(Pair.Value)Pair.Value->Destroy();
    Replicas=MoveTemp(Next);S.Fences.clear();
    for(const auto& Row:Units)
    {
        auto& Fence=S.Fences[Row.Motion.Entity];Fence.prepare(uint64(Epoch));Fence.baseline(uint64(Epoch),uint64(Serial));
        if(Row.Motion.Entity==Owned)S.BaselineOwnedWireFeet=S.LastOwnedWireFeet=S.LastOwnedPresentedFeet=Row.Motion.Feet;
    }
    S.Epoch=Epoch;S.BaselineSerial=Serial;S.LocalPlayer=LocalPlayer;S.Owned=Owned;S.Host=Host;
    S.Baseline=true;S.InitPhase=EEICoopClientPhase::BaselineReady;Committed=true;return true;
}
void AEICoopPlayerController::ClientViewMetadata_Implementation(int64 Epoch,const TArray<FEICoopViewMetadata>& Units)
{
    if(GetNetMode()==NM_Client)ReceiveViewMetadata(Epoch,Units);
}
void AEICoopPlayerController::ReceiveViewMetadata(int64 Epoch,const TArray<FEICoopViewMetadata>& Units)
{
    auto& S=*CoopClient;
    if(!S.Baseline || Epoch!=S.Epoch || Units.Num()>8)return;
    ++S.MetadataRPCs;
    for(const auto& Row:Units)
    {
        const auto Actor=Replicas.FindRef(Row.Entity);if(!Actor)continue;
        const auto Before=Actor->GetActorLocation();const float HP=Actor->HP,Mana=Actor->Mana;
        const auto Serial=Actor->MotionSerial();
        const auto Decision=Actor->ApplyViewMetadata(Epoch,Row);
        if(Decision==ei::coopview::Decision::Invalid){S.Error=TEXT("invalid_host_view_metadata");return;}
        if(Decision!=ei::coopview::Decision::Accepted)continue;
        ++S.MetadataRows;
        if(Actor->MotionSerial()==Serial)
        {
            if(Actor->GetActorLocation()!=Before || Actor->HP!=HP || Actor->Mana!=Mana)++S.MetadataPoseViolations;
        }
        else
        {
            // A queued future-version pose is accepted now, once, after its
            // reliable metadata. Keep existing counters/fence receipts truthful.
            S.Fences[Row.Entity].snapshot(uint64(Epoch),Actor->MotionSerial());++S.ReceivedSnapshots;
            if(Row.Entity==S.Owned)
            {
                ++S.OwnedMotionFrames;
                const auto& Feet=Actor->ReadView()->feet;
                S.LastOwnedWireFeet=FVector(Feet[0],Feet[1],Feet[2]);
                S.OwnedWireMove=FMath::Max(S.OwnedWireMove,float(FVector::Dist2D(S.BaselineOwnedWireFeet,S.LastOwnedWireFeet)));
            }
        }
    }
}
