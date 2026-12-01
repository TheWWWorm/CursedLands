#include "EICoopSessionSubsystem.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionIdentity.h"
#include "EICoopFrontend.h"
#include "EILmp.h"
#include "EIPlayGameMode.h"
#include "EIText.h"
#include "Engine/World.h"
#include "Engine/NetConnection.h"
#include "HAL/PlatformTime.h"
#include "Kismet/GameplayStatics.h"
#include "Dom/JsonObject.h"

void AEICoopSessionPlayerController::ServerGuestProgressSaved_Implementation(int64 Epoch,int64 Sequence,bool Saved)
{
    const auto* Session=UEICoopSessionSubsystem::Get(this);
    if(!HasAuthority() || !Session || Epoch<=0 || Epoch!=Session->WorldEpoch() || Epoch!=ProgressOutEpoch
        || Sequence<=0 || Sequence!=ProgressOutSequence)return;
    if(ProgressSavedSequence==Sequence || ProgressFailedSequence==Sequence)return;
    if(Saved)ProgressSavedSequence=Sequence;else ProgressFailedSequence=Sequence;
}

void UEICoopSessionSubsystem::CancelHostDeparture()
{
    if(DepartureTicker.IsValid())FTSTicker::GetCoreTicker().RemoveTicker(DepartureTicker);
    DepartureTicker.Reset();Departure.reset();DeparturePeers.Reset();DepartureWorld.Reset();
    if(Authority)for(const auto& Peer:Authority->Peers)if(auto* PC=Peer->Controller.Get())PC->bDurableDeparting=false;
}

bool UEICoopSessionSubsystem::RequestHostLeave(UWorld* World)
{
    if(HostLeavePending())return true;
    if(!Authority || !World || Authority->World.Get()!=World || !EICoopSessionIdentity::MenuSession())return false;
    // GitHub #277: a network game writes the host's character file and sends each guest its party before the leave,
    // not only on the 50-99 s resend (Session._mp_send), so what was done just before the exit is kept.
    if(auto* LeaveMode=Authority->Gameplay?Authority->Gameplay->Mode.Get():nullptr)
        if(auto* Lmp=UEILmpSubsystem::Get(LeaveMode);Lmp && Lmp->Active())Lmp->SendParties(*LeaveMode);
    if(Authority->WorldLease.holdSource(EICoopWorldKey(World)))return true;
    auto* Mode=Authority->Gameplay?Authority->Gameplay->Mode.Get():nullptr;
    if(!Mode || !GameplayReady()){PrepareHostLeave(World);return false;}
    DeparturePeers.Reset();
    for(const auto& Peer:Authority->Peers)
    {
        auto* PC=Peer->Controller.Get();const auto* Guest=Authority->Guests.Find(Peer->Owner.value);
        if(PC && PC->GetNetConnection() && Peer->Admitted && !Peer->Closing && Guest
            && (Guest->RoleParty.IsEmpty()?Guest->bOwnPurse:Guest->bNormalOwnPurse))
            DeparturePeers.Add({PC,uint64(PC->GetUniqueID()),PC->ProgressOutEpoch==WorldEpoch()?PC->ProgressOutSequence:0});
    }
    if(DeparturePeers.IsEmpty()){PrepareHostLeave(World);return false;}
    DepartureExpected=DeparturePeers.Num();DepartureSaved=0;DepartureFinalSequence=0;
    bDepartureWasPaused=World->IsPaused();
    if(!Mode->HoldPause(World->GetFirstPlayerController()))
    {
        DeparturePeers.Reset();
        if(auto* Front=UEICoopFrontend::Get(this))Front->Notice(EIText::T(TEXT("Co-op progress could not be saved (%d).")).Replace(TEXT("%d"),TEXT("2")));
        return true;
    }
    DepartureWorld=World;
    Departure.begin(uint64(WorldEpoch()),FPlatformTime::Seconds());
    PrepareHostLeave(World);
    bool Valid=true;
    for(auto& Peer:DeparturePeers)
    {
        auto* PC=Peer.Controller.Get();const int64 Previous=Peer.Sequence;
        Peer.Sequence=PC?PC->ProgressOutSequence:0;
        DepartureFinalSequence=FMath::Max(DepartureFinalSequence,Peer.Sequence);
        Valid=Valid && PC && PC->ProgressOutEpoch==WorldEpoch() && Peer.Sequence>Previous
            && Departure.expect(Peer.Id,uint64(Peer.Sequence));
    }
    if(!Valid)
    {
        const bool Restore=!bDepartureWasPaused;CancelHostDeparture();
        if(Restore && !Mode->PresentationHoldsWorld())if(auto* Host=World->GetFirstPlayerController())Host->SetPause(false);
        if(auto* Front=UEICoopFrontend::Get(this))Front->Notice(EIText::T(TEXT("Co-op progress could not be saved (%d).")).Replace(TEXT("%d"),TEXT("2")));
        return true;
    }
    DepartureTicker=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this,&UEICoopSessionSubsystem::TickHostDeparture));
    return true;
}

bool UEICoopSessionSubsystem::TickHostDeparture(float DeltaSeconds)
{
    auto* World=DepartureWorld.Get();
    if(!World || !Authority || Authority->World.Get()!=World || uint64(WorldEpoch())!=Departure.epoch()){DepartureTicker.Reset();CancelHostDeparture();return false;}
    const double Now=FPlatformTime::Seconds();DepartureSaved=0;
    for(const auto& Peer:DeparturePeers)
    {
        auto* PC=Peer.Controller.Get();
        if(!PC){Departure.disconnected(Peer.Id);continue;}
        if(PC->ProgressOutEpoch!=WorldEpoch()){Departure.disconnected(Peer.Id);continue;}
        if(PC->ProgressSavedSequence==Peer.Sequence){++DepartureSaved;Departure.receipt(Peer.Id,uint64(WorldEpoch()),uint64(Peer.Sequence),true);}
        else if(PC->ProgressFailedSequence==Peer.Sequence)Departure.receipt(Peer.Id,uint64(WorldEpoch()),uint64(Peer.Sequence),false);
        if(!PC->GetNetConnection()){Departure.disconnected(Peer.Id);continue;}
        Departure.progress(Peer.Id,PC->BulkCredit.accepted(),Now);
        // Core ticker continues while the held world's actor ticks are stopped.
        // Both calls still use the normal wall-time byte and outstanding-packet budgets.
        SendProgressParts(PC);PC->FlushDurable();
    }
    const auto State=Departure.state(Now);
    if(State==ei::coop::Departure::State::Waiting)return true;
    const bool Restore=!bDepartureWasPaused;
    DepartureTicker.Reset();CancelHostDeparture();
    if(State==ei::coop::Departure::State::Complete)
    {
        ++DeparturesCompleted;
#if WITH_DEV_AUTOMATION_TESTS
        if(WorldTravelOverride){WorldTravelOverride(World,TEXT("game=menu"));return false;}
#endif
        UGameplayStatics::OpenLevel(World,FName(*World->GetOutermost()->GetName()),true,TEXT("game=menu"));
    }
    else
    {
        ++DeparturesFailed;
        auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>();
        if(Restore && Mode && !Mode->PresentationHoldsWorld())if(auto* Host=World->GetFirstPlayerController())Host->SetPause(false);
        if(auto* Front=UEICoopFrontend::Get(this))Front->Notice(EIText::T(TEXT("Co-op progress could not be saved (%d).")).Replace(TEXT("%d"),TEXT("2")));
    }
    return false;
}

void UEICoopSessionSubsystem::DepartureFields(FJsonObject& Out) const
{
    Out.SetNumberField(TEXT("departure_completed"),DeparturesCompleted);
    Out.SetNumberField(TEXT("departure_failed"),DeparturesFailed);
    Out.SetNumberField(TEXT("departure_expected"),DepartureExpected);
    Out.SetNumberField(TEXT("departure_saved"),DepartureSaved);
    Out.SetNumberField(TEXT("departure_sequence"),double(DepartureFinalSequence));
    Out.SetBoolField(TEXT("departure_pending"),HostLeavePending());
}
