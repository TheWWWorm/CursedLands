#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopSessionPlayerController.h"
#include "EICoopGuest.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "EIScriptSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopDurableTest,"CursedLands.Coop.Architecture.DurableTransport",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopDurableTest::RunTest(const FString& Parameters)
{
    UClass* Class=AEICoopSessionPlayerController::StaticClass();
    for(const TCHAR* Name:{TEXT("ClientGuestView"),TEXT("ClientGuestVars"),TEXT("ClientGuestEvent"),TEXT("ClientSessionGameplayMetadata"),TEXT("ClientSessionGameplayEntities"),TEXT("ClientSessionDbRows")})
        TestNull(TEXT("whole-document RPC removed"),Class->FindFunctionByName(Name));
    const auto* Chunk=Class->FindFunctionByName(TEXT("ClientDurableChunk"));
    TestTrue(TEXT("one reliable bounded chunk RPC"),Chunk && Chunk->HasAllFunctionFlags(FUNC_NetClient|FUNC_NetReliable));
    FEICoopDurableState State;State.Serial=19;
    uint32 Random=1234567;
    for(int32 I=0;I<32000;++I){Random=Random*1664525+1013904223;State.Payload.Add(uint8(Random>>24));}
    const auto Encoded=EICoopGuest::Pack(State);
    TestTrue(TEXT("fixture spans the acceptance window"),Encoded.Num()>16*960);
    FEICoopGuestEvent Event;Event.Kind=EEICoopGuestEvent::Message;Event.A=TEXT("ordered result");
    const auto EncodedEvent=EICoopGuest::Pack(Event);
    ei::coop::OutboundQueue Out;ei::coop::OutboundReceive In;ei::coop::DurableWindow Window;
    Out.begin(7);In.begin(7);Window.begin(7);
    Out.enqueue(1,1,{Encoded.GetData(),Encoded.GetData()+Encoded.Num()},true);
    Out.enqueue(2,0,{EncodedEvent.GetData(),EncodedEvent.GetData()+EncodedEvent.Num()},false);
    uint64 Packet=0;int32 Completed=0;bool Release=false;
    const auto Send=[&](uint64 Epoch,uint8 Kind,uint64 Serial,size_t Total,size_t Offset,const uint8_t* Data,size_t Count) {
        Packet=Window.next();Window.sent();
        std::vector<uint8_t> Complete;uint8 CompleteKind=0;
        auto Result=In.accept(Epoch,Kind,Serial,Total,Offset,Data,Count,CompleteKind,Complete);
        if(Release)Window.acknowledge(Epoch,Packet);
        if(Result==ei::coop::OutboundReceive::Result::Complete) {
            ++Completed;TArray<uint8> Bytes;Bytes.Append(Complete.data(),int32(Complete.size()));
            if(CompleteKind==1) {
                FEICoopDurableState Decoded;
                TestTrue(TEXT("real UI document decodes atomically"),EICoopGuest::Unpack(Decoded,Bytes));
                TestEqual(TEXT("view serial preserved"),Decoded.Serial,State.Serial);
                TestTrue(TEXT("view payload preserved"),Decoded.Payload==State.Payload);
                TestEqual(TEXT("state precedes event"),Completed,1);
            } else {
                FEICoopGuestEvent Decoded;
                TestTrue(TEXT("real event decodes"),EICoopGuest::Unpack(Decoded,Bytes));
                TestEqual(TEXT("event contents preserved"),Decoded.A,Event.A);
                TestEqual(TEXT("event follows full state"),Completed,2);
            }
        }
        return true;
    };
    for(int I=0;I<100;++I)Out.step([&](size_t){return Window.ready();},Send);
    TestEqual(TEXT("stalled ACK caps channel occupancy"),Packet,uint64(16));
    TestEqual(TEXT("partial state never publishes"),Completed,0);
    Release=true;Window.acknowledge(7,Packet);
    while(Out.step([&](size_t){return Window.ready();},Send)){}
    TestEqual(TEXT("both ordered documents recover"),Completed,2);
    return true;
}
#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopDurableLanesTest,"CursedLands.Coop.Architecture.DurableLanes",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopDurableLanesTest::RunTest(const FString& Parameters)
{
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).RequiresHitProxies(false).ShouldSimulatePhysics(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::PIE,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated transport world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    World->SetPlayInEditorInitialNetMode(NM_Standalone);
    auto* PC=World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Script=World->GetSubsystem<UEIScriptSubsystem>();
    if(!TestTrue(TEXT("controller and script view exist"),PC && Script))return false;
    World->SetPlayInEditorInitialNetMode(NM_Client);
    PC->BeginDurableReceive(9);
    FEICoopDurableState Bulk;Bulk.Index=0;Bulk.Count=2;
    uint32 Random=839227;
    for(int32 I=0;I<32768;++I){Random=Random*1664525+1013904223;Bulk.Payload.Add(uint8(Random>>24));}
    const auto Encoded=EICoopGuest::Pack(Bulk);
    TestTrue(TEXT("bulk fixture spans acceptance window"),Encoded.Num()>16*960);
    int64 Packet=0;int32 Offset=0;
    const auto Feed=[&] {
        const int32 Count=FMath::Min(960,Encoded.Num()-Offset);
        TArray<uint8> Part;Part.Append(Encoded.GetData()+Offset,Count);
        PC->ClientDurableChunk_Implementation(9,1,++Packet,7,1,Encoded.Num(),Offset,Part);
        Offset+=Count;
    };
    for(int32 I=0;I<16 && Offset<Encoded.Num();++I)Feed();
    TestTrue(TEXT("incomplete bulk never reaches progress consumer"),PC->ProgressIn.IsEmpty());
    FEICoopDurableState Vars;Vars.Keys.Add(TEXT("durable_lane_test"));Vars.Values.Add(7.f);
    const auto Interactive=EICoopGuest::Pack(Vars);
    PC->ClientDurableChunk_Implementation(9,0,1,3,1,Interactive.Num(),0,Interactive);
    const auto Value=Script->GuestVars.find("durable_lane_test");
    TestTrue(TEXT("interactive consumer runs while bulk is partial"),Value!=Script->GuestVars.end() && Value->second==7.f);
    TestEqual(TEXT("no owner retains interactive acceptance"),PC->DurableAckSent,int64(0));
    TestEqual(TEXT("no owner retains bulk acceptance"),PC->BulkAckSent,int64(0));
    while(Offset<Encoded.Num())Feed();
    TestTrue(TEXT("complete bulk reaches existing multipart consumer"),PC->ProgressIn==Bulk.Payload);
    TestEqual(TEXT("progress waits for its remaining part"),PC->ProgressInNext,1);
    auto* Replacement=World->SpawnActor<AEICoopSessionPlayerController>();
    if(!TestNotNull(TEXT("replacement controller endpoint"),Replacement))return false;
    TestTrue(TEXT("RPC endpoints have distinct identities"),Replacement->GetUniqueID()!=PC->GetUniqueID());
    Replacement->BeginDurableReceive(9);
    Vars.Values[0]=8.f;const auto ReplacementState=EICoopGuest::Pack(Vars);
    Replacement->ClientDurableChunk_Implementation(9,0,1,3,1,ReplacementState.Num(),0,ReplacementState);
    TestEqual(TEXT("new endpoint starts at packet one in the same world epoch"),Replacement->DurableInPacket,int64(1));
    TestTrue(TEXT("new endpoint publishes its own document"),Script->GuestVars["durable_lane_test"]==8.f);
    TestEqual(TEXT("old endpoint keeps its independent stream position"),PC->DurableInPacket,int64(1));
    PC->BeginDurableReceive(10);
    TestTrue(TEXT("new world discards incomplete old progress"),PC->ProgressIn.IsEmpty());
    TestEqual(TEXT("new world restarts bulk acceptance"),PC->BulkInPacket,int64(0));
    PC->ClientDurableChunk_Implementation(9,1,Packet+1,7,2,Interactive.Num(),0,Interactive);
    TestEqual(TEXT("old world cannot advance new bulk lane"),PC->BulkInPacket,int64(0));
    return true;
}
#endif
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "EIMods.h"
#include "Engine/LocalPlayer.h"
#include "EIPlayGameState.h"
#if WITH_EDITOR
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestFormulaStopTest,"CursedLands.Coop.Session.GuestFormulaStop",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopGuestFormulaStopTest::RunTest(const FString& Parameters)
{
    // CL-376 / CL-401: the host's FormulaStop event never reached a guest's ReadEvent, and that unreachable case posted
    // a second copy of StopFormulas' line. The guest seat now runs the host's StopFormulas once: its run and saves stop
    // and its own seat shows the line once (FieldSeatMessage), as Session "mod_script_failed" does on every peer.
    UWorld::InitializationValues Init;
    Init.AllowAudioPlayback(false).RequiresHitProxies(false).ShouldSimulatePhysics(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    auto* World=UWorld::CreateWorld(EWorldType::PIE,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated guest world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::PIE).SetCurrentWorld(World);
    EIMods::ClearFormulaStop();
    ON_SCOPE_EXIT {EIMods::ClearFormulaStop();World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    World->SetPlayInEditorInitialNetMode(NM_Standalone);
    auto* PC=World->SpawnActor<AEICoopSessionPlayerController>();
    auto* GS=World->SpawnActor<AEIPlayGameState>();
    if(!TestTrue(TEXT("guest seat and its game state"),PC && GS))return false;
    World->SetGameState(GS);
    World->SetPlayInEditorInitialNetMode(NM_Client);
    // This machine's own guest controller: without a net driver, APlayerController::IsLocalController asks for a
    // ULocalPlayer (a bare one; the seat's screen is not used here).
    PC->Player=NewObject<ULocalPlayer>(GEngine);
    ON_SCOPE_EXIT {PC->Player=nullptr;};
    if(!TestTrue(TEXT("a local guest seat"),PC->GetNetMode()==NM_Client && PC->IsLocalController()))return false;
    TestFalse(TEXT("no formula run stopped yet"),EIMods::FormulaStopped());
    FEICoopGuestEvent Event;Event.Kind=EEICoopGuestEvent::FormulaStop;
    const int32 Before=GS->MessagesAdded;
    PC->ClientGuestEvent_Implementation(Event);
    TestTrue(TEXT("the guest's formulas and saving stop (before: the event fell to default)"),EIMods::FormulaStopped());
    TestEqual(TEXT("its own seat shows the line once"),GS->MessagesAdded-Before,1);
    PC->ClientGuestEvent_Implementation(Event);
    TestEqual(TEXT("a repeated event shows nothing more (StopFormulas runs once)"),GS->MessagesAdded-Before,1);
    return true;
}
#endif
#endif

#if WITH_DEV_AUTOMATION_TESTS
#include "Net/RepLayout.h"
#include "UObject/CoreNet.h"
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopEntityWireContractTest,"CursedLands.Coop.Architecture.EntityWireContract",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopEntityWireContractTest::RunTest(const FString& Parameters)
{
    // Adapter-only tests miss fields accidentally omitted from UHT reflection.
    // Exercise both baseline RPC serialization and nested durable documents.
    auto* Type=FEICoopViewMetadata::StaticStruct();
    for(const TCHAR* Name:{TEXT("WeaponRange"),TEXT("WeaponReach"),TEXT("Ranged"),TEXT("TargetTraits"),TEXT("Altitude"),TEXT("InfoScale"),TEXT("LegSegment"),TEXT("FootprintType"),TEXT("FirstStepRight"),TEXT("Detonation")})
        TestNotNull(FString::Printf(TEXT("reflected wire field %s"),Name),Type->FindPropertyByName(Name));
    for(int32 Style:{-1,0,3})
    {
        FEICoopViewMetadata Before;Before.Entity=9;Before.Version=4;Before.Owner=0;
        Before.MaxHealth=100;Before.InfoScale=1.5f;Before.Altitude=.42f;
        Before.WeaponRange=75;Before.WeaponReach=2400;Before.Ranged=true;
        Before.LegSegment=3;Before.FootprintType=Style;Before.FirstStepRight=true;Before.Detonation=2.5f;
        Before.Body[0].Type=0;Before.TargetTraits=uint8(Style<0?0:Style==0?1:3);
        auto Layout=FRepLayout::CreateFromStruct(Type);
        FNetBitWriter Wire(nullptr,65536);bool Unmapped=false;
        Layout->SerializePropertiesForStruct(Type,Wire,nullptr,FRepObjectDataBuffer(reinterpret_cast<uint8*>(&Before)),Unmapped);
        FEICoopViewMetadata After;FNetBitReader Reader(nullptr,Wire.GetData(),Wire.GetNumBits());
        Layout->SerializePropertiesForStruct(Type,Reader,nullptr,FRepObjectDataBuffer(reinterpret_cast<uint8*>(&After)),Unmapped);
        TestFalse(TEXT("RPC stream is complete"),Wire.IsError() || Reader.IsError() || Unmapped);
        TestEqual(TEXT("RPC retains footprint zero and nonzero styles"),After.FootprintType,Style);
        TestEqual(TEXT("RPC retains display altitude"),After.Altitude,Before.Altitude);
        TestEqual(TEXT("RPC retains zero body type"),After.Body[0].Type,0);
        TestEqual(TEXT("RPC retains interaction target facts"),After.TargetTraits,Before.TargetTraits);
        TestTrue(TEXT("RPC retains computed weapon feedback"),After.WeaponRange==75 && After.WeaponReach==2400 && After.Ranged);
        FEICoopDurableState Document;auto& Row=Document.Added.AddDefaulted_GetRef();
        Row.View.Shape=Before;Row.Motion.Entity=9;Row.Motion.MetadataVersion=4;
        Row.Motion.Stance=2;Row.Motion.Rate=0;Row.Motion.Visible=false;
        Row.Motion.AttackReady=true;Row.Motion.DirectContacts=91;
        FEICoopDurableState Decoded;
        if(!TestTrue(TEXT("real compressed document roundtrip"),EICoopGuest::Unpack(Decoded,EICoopGuest::Pack(Document))) || !TestEqual(TEXT("one nested entity"),Decoded.Added.Num(),1))return false;
        const auto& Got=Decoded.Added[0];
        TestTrue(TEXT("durable feedback contains weapon and action state"),Got.View.Shape.WeaponRange==75 && Got.View.Shape.WeaponReach==2400 && Got.View.Shape.Ranged && Got.Motion.AttackReady && Got.Motion.DirectContacts==91);
        TestEqual(TEXT("durable metadata retains interaction target facts"),Got.View.Shape.TargetTraits,Before.TargetTraits);
        TestEqual(TEXT("durable metadata retains every style including zero"),Got.View.Shape.FootprintType,Style);
        TestEqual(TEXT("durable metadata retains altitude"),Got.View.Shape.Altitude,.42f);
        TestEqual(TEXT("durable state retains zero playback rate"),Got.Motion.Rate,0.f);
        TestFalse(TEXT("durable state retains false visibility"),Got.Motion.Visible);
        TestEqual(TEXT("durable motion retains crawl stance"),Got.Motion.Stance,uint8(2));
    }
    auto* MotionType=FEICoopMotion::StaticStruct();
    for(const TCHAR* Name:{TEXT("AttackReady"),TEXT("DirectContacts")})TestNotNull(TEXT("reflected action feedback"),MotionType->FindPropertyByName(Name));
    FEICoopMotion BeforeMotion;BeforeMotion.AttackReady=true;BeforeMotion.DirectContacts=91;
    auto MotionLayout=FRepLayout::CreateFromStruct(MotionType);FNetBitWriter MotionWire(nullptr,65536);bool UnmappedMotion=false;
    MotionLayout->SerializePropertiesForStruct(MotionType,MotionWire,nullptr,FRepObjectDataBuffer(reinterpret_cast<uint8*>(&BeforeMotion)),UnmappedMotion);
    FEICoopMotion AfterMotion;FNetBitReader MotionReader(nullptr,MotionWire.GetData(),MotionWire.GetNumBits());
    MotionLayout->SerializePropertiesForStruct(MotionType,MotionReader,nullptr,FRepObjectDataBuffer(reinterpret_cast<uint8*>(&AfterMotion)),UnmappedMotion);
    TestFalse(TEXT("action feedback RPC encoding complete"),MotionWire.IsError() || MotionReader.IsError() || UnmappedMotion);
    TestTrue(TEXT("action feedback survives real motion RPC"),AfterMotion.AttackReady && AfterMotion.DirectContacts==91);
    return true;
}
#endif
