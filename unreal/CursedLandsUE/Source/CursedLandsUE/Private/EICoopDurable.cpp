#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopGuest.h"
#include "Engine/NetConnection.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

namespace {
enum : uint8 { ViewDocument=1, EventDocument=2, VarsDocument=3, MetadataDocument=4, EntitiesDocument=5, ReceiptDocument=6, ProgressDocument=7, DatabaseDocument=8 };
void RefuseDurable(AEICoopSessionPlayerController& PC,const TCHAR* Reason)
{
    UE_LOG(LogTemp,Warning,TEXT("Coop durable transport refused: %s"),Reason);
    // Never silently discard a transaction or pretend its state was delivered.
    if(auto* Connection=PC.GetNetConnection())Connection->Close();
}
}

bool AEICoopSessionPlayerController::QueueDurable(uint8 Kind,const TArray<uint8>& Payload,bool bReplaceable,bool bBulk)
{
    if(!HasAuthority() || !GetNetConnection())return false;
    auto* Session=UEICoopSessionSubsystem::Get(this);
    const int64 Epoch=Session?Session->WorldEpoch():0;
    if(Epoch<=0 || Payload.IsEmpty()) {RefuseDurable(*this,TEXT("invalid document"));return false;}
    if(DurableOut.epoch()!=uint64(Epoch)){DurableBytes.reset();ProgressOutNext=0;DbOutNext=0;}
    if(!DurableOut.begin(uint64(Epoch)) || !DurableCredit.begin(uint64(Epoch)) ||
        !BulkOut.begin(uint64(Epoch)) || !BulkCredit.begin(uint64(Epoch)))return false;
    const auto Result=(bBulk?BulkOut:DurableOut).enqueue(Kind,Kind,
        std::vector<uint8_t>(Payload.GetData(),Payload.GetData()+Payload.Num()),bReplaceable);
    if(Result==ei::coop::OutboundQueue::Result::Queued || Result==ei::coop::OutboundQueue::Result::Replaced)return true;
    RefuseDurable(*this,TEXT("document/backlog limit"));return false;
}

void AEICoopSessionPlayerController::ClientGuestView(int64 Epoch,int64 Serial,const TArray<uint8>& Payload)
{
    const auto* Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || Epoch!=Session->WorldEpoch())return;
    QueueDurable(ViewDocument,EICoopGuest::FrameView(Serial,Payload),true);
}
void AEICoopSessionPlayerController::ClientGuestEvent(const FEICoopGuestEvent& Event)
{
    QueueDurable(EventDocument,EICoopGuest::Pack(Event),false);
}
void AEICoopSessionPlayerController::ClientGuestVars(const TArray<FString>& Keys,const TArray<float>& Values)
{
    FEICoopDurableState State;State.Keys=Keys;State.Values=Values;
    // These are patches, so replacing an earlier patch would lose unrelated keys.
    QueueDurable(VarsDocument,EICoopGuest::Pack(State),false);
}

void AEICoopSessionPlayerController::ClientSessionGameplayMetadata(int64 Epoch,const TArray<FEICoopSessionView>& Rows)
{
    const auto* Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || Epoch!=Session->WorldEpoch())return;
    FEICoopDurableState State;State.Metadata=Rows;
    QueueDurable(MetadataDocument,EICoopGuest::Pack(State),false);
}
void AEICoopSessionPlayerController::ClientSessionGameplayEntities(int64 Epoch,int64 Baseline,int64 Serial,const TArray<FEICoopSessionSpawn>& Added,const TArray<int64>& Removed)
{
    const auto* Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || Epoch!=Session->WorldEpoch())return;
    FEICoopDurableState State;State.Baseline=Baseline;State.Serial=Serial;State.Added=Added;State.Removed=Removed;
    QueueDurable(EntitiesDocument,EICoopGuest::Pack(State),false);
}
void AEICoopSessionPlayerController::QueueIntentReceipt(int64 Sequence,int32 Applied,const TArray<uint8>& Rejected)
{
    FEICoopDurableState State;State.Serial=Sequence;State.Count=Applied;State.Payload=Rejected;
    QueueDurable(ReceiptDocument,EICoopGuest::Pack(State),false);
}
bool AEICoopSessionPlayerController::QueueGuestProgressPart(int32 Index,int32 Count,const TArray<uint8>& Part)
{
    if(!CanQueueBulk())return false;
    FEICoopDurableState State;State.Index=Index;State.Count=Count;State.Payload=Part;
    return QueueDurable(ProgressDocument,EICoopGuest::Pack(State),false,true);
}
bool AEICoopSessionPlayerController::ClientSessionDbRows(int32 Index,int32 Count,const TArray<uint8>& Part)
{
    if(!CanQueueBulk())return false;
    FEICoopDurableState State;State.Index=Index;State.Count=Count;State.Payload=Part;
    return QueueDurable(DatabaseDocument,EICoopGuest::Pack(State),false,true);
}

void AEICoopSessionPlayerController::FlushDurable()
{
    auto* Connection=GetNetConnection();auto* Session=UEICoopSessionSubsystem::Get(this);
    if(GetNetMode()==NM_Client) {
        // Travel may temporarily detach Player. Retain cumulative acceptance
        // independently for each lane until the owning connection returns.
        for(uint8 Lane=0;Lane<2;++Lane) {
            int64& Packet=Lane?BulkInPacket:DurableInPacket;
            int64& Ack=Lane?BulkAckSent:DurableAckSent;
            if(Connection && DurableInEpoch>0 && Packet>Ack) {
                ServerDurableAck(DurableInEpoch,Lane,Packet);Ack=Packet;
            }
        }
        return;
    }
    if(!HasAuthority() || !Connection || !Session || Session->WorldEpoch()<=0)return;
    const uint64 Epoch=uint64(Session->WorldEpoch());
    if(DurableOut.epoch()!=Epoch){DurableBytes.reset();ProgressOutNext=0;DbOutNext=0;}
    if(!DurableOut.begin(Epoch) || !DurableCredit.begin(Epoch) || !BulkOut.begin(Epoch) || !BulkCredit.begin(Epoch))return;
    const double Now=FPlatformTime::Seconds();
    // Motion/visuals:60%, interactive:32%, bulk:8%. Independent documents may
    // interleave chunks, while state-before-event ordering stays in lane zero.
    for(uint8 Lane=0;Lane<2;++Lane)for(int32 I=0;I<2;++I) {
        auto& Queue=Lane?BulkOut:DurableOut;auto& Credit=Lane?BulkCredit:DurableCredit;
        const bool Sent=Queue.step([&](size_t Count) {
            return Credit.ready() && Connection->IsNetReady() &&
                DurableBytes.ready(Lane!=0,Now,Count+ei::coop::MotionBudget::Header,Connection->CurrentNetSpeed);
        },[&](uint64 World,uint8 Kind,uint64 Serial,size_t Total,size_t Offset,const uint8_t* Data,size_t Count) {
            TArray<uint8> Chunk;Chunk.Append(Data,int32(Count));
            ClientDurableChunk(int64(World),Lane,int64(Credit.next()),Kind,int64(Serial),int32(Total),int32(Offset),Chunk);
            Credit.sent();DurableBytes.sent(Lane!=0,Count+ei::coop::MotionBudget::Header);return true;
        });
        if(!Sent)break;
    }
}

void AEICoopSessionPlayerController::BeginDurableReceive(int64 Epoch)
{
    if(Epoch<=0 || Epoch<DurableInEpoch || !DurableIn.begin(uint64(Epoch)) || !BulkIn.begin(uint64(Epoch)))return;
    if(Epoch!=DurableInEpoch){
        DurableInEpoch=Epoch;DurableInPacket=0;DurableAckSent=0;BulkInPacket=0;BulkAckSent=0;
        ProgressIn.Reset();ProgressInNext=0;DbIn.Reset();DbInNext=0;
    }
}
void AEICoopSessionPlayerController::ServerDurableAck_Implementation(int64 Epoch,uint8 Lane,int64 Packet)
{
    if(Epoch>0 && Packet>0 && Lane<2)(Lane?BulkCredit:DurableCredit).acknowledge(uint64(Epoch),uint64(Packet));
}
void AEICoopSessionPlayerController::ClientDurableChunk_Implementation(int64 Epoch,uint8 Lane,int64 Packet,uint8 Kind,int64 Serial,int32 Total,int32 Offset,const TArray<uint8>& Chunk)
{
    if(GetNetMode()!=NM_Client || Epoch<DurableInEpoch)return;
    if(Lane>1){RefuseDurable(*this,TEXT("lane"));return;}
    auto& LastPacket=Lane?BulkInPacket:DurableInPacket;
    auto& Receiver=Lane?BulkIn:DurableIn;
    if(Epoch==DurableInEpoch && Packet>0 && Packet<=LastPacket){FlushDurable();return;}
    if(Epoch!=DurableInEpoch || Packet<=0 || Packet!=LastPacket+1 || (Lane?(Kind<ProgressDocument || Kind>DatabaseDocument):(Kind<ViewDocument || Kind>ReceiptDocument)) || Serial<=0 || Total<=0 || Offset<0) {
        RefuseDurable(*this,TEXT("packet identity"));return;
    }
    std::vector<uint8_t> Bytes;uint8 CompleteKind=0;
    const auto Result=Receiver.accept(uint64(Epoch),Kind,uint64(Serial),size_t(Total),size_t(Offset),
        Chunk.GetData(),size_t(Chunk.Num()),CompleteKind,Bytes);
    if(Result!=ei::coop::OutboundReceive::Result::Pending && Result!=ei::coop::OutboundReceive::Result::Complete) {
        RefuseDurable(*this,TEXT("document sequence"));return;
    }
    LastPacket=Packet;
    if(Result!=ei::coop::OutboundReceive::Result::Complete){FlushDurable();return;}
    if(FParse::Param(FCommandLine::Get(),TEXT("EICoopVisualTrace")))
        UE_LOG(LogTemp,Display,TEXT("Coop durable receive endpoint=%u epoch=%lld lane=%u kind=%u serial=%lld bytes=%d"),GetUniqueID(),Epoch,unsigned(Lane),unsigned(CompleteKind),Serial,int32(Bytes.size()));
    TArray<uint8> Payload;Payload.Append(Bytes.data(),int32(Bytes.size()));
    if(CompleteKind==ViewDocument) {
        int64 ViewSerial=0;TArray<uint8> View;
        if(!EICoopGuest::UnframeView(Payload,ViewSerial,View)){RefuseDurable(*this,TEXT("view frame"));return;}
        ClientGuestView_Implementation(Epoch,ViewSerial,View);
    } else if(CompleteKind==EventDocument) {
        FEICoopGuestEvent Event;
        if(!EICoopGuest::Unpack(Event,Payload)){RefuseDurable(*this,TEXT("event decode"));return;}
        ClientGuestEvent_Implementation(Event);
    } else {
        FEICoopDurableState State;
        if(!EICoopGuest::Unpack(State,Payload)){RefuseDurable(*this,TEXT("state decode"));return;}
        if(CompleteKind==VarsDocument) {
            if(State.Keys.Num()==State.Values.Num() && State.Keys.Num()<=256)ClientGuestVars_Implementation(State.Keys,State.Values);
            else RefuseDurable(*this,TEXT("variable bounds"));
        } else if(CompleteKind==MetadataDocument)ClientSessionGameplayMetadata_Implementation(Epoch,State.Metadata);
        else if(CompleteKind==EntitiesDocument)ClientSessionGameplayEntities_Implementation(Epoch,State.Baseline,State.Serial,State.Added,State.Removed);
        else if(CompleteKind==ReceiptDocument)ClientIntentReceipt_Implementation(State.Serial,State.Count,State.Payload);
        else if(CompleteKind==ProgressDocument)ClientGuestProgressPart_Implementation(State.Index,State.Count,State.Payload);
        else if(CompleteKind==DatabaseDocument)ClientSessionDbRows_Implementation(State.Index,State.Count,State.Payload);
    }
    FlushDurable();
}
