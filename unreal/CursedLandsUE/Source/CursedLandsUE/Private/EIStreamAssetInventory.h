#pragma once
#include "CoreMinimal.h"
#include "EIFormats_asset_readiness.h"
#include "EIFormats_stream_events.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureCube.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StreamableRenderAsset.h"
#include "HAL/PlatformTime.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectIterator.h"
#include "UObject/GarbageCollection.h"
#include "UObject/UObjectGlobals.h"
#include <atomic>

// Opt-in bounded GT cache. Callbacks inspect metadata only, never resource state.
class FEIStreamAssetInventory final : private FUObjectArray::FUObjectCreateListener, private FUObjectArray::FUObjectDeleteListener {
 const UClass* const AssetClass;
 const int32 SlotCap,CandidateCap;
 const double RescanPeriod;
 std::atomic<uint64> Epoch{1};std::atomic<bool> Registered{false};
 inline static std::atomic<int32> ActiveScopes{0};
 TArray<TWeakObjectPtr<UStreamableRenderAsset>> Candidates;
 uint64 CacheEpoch=0;double LastScan=-1.e30,LastScanUs=0,MaxScanUs=0,SampleTotalUs=0,SampleMaxUs=0;
 int32 LastSlots=-1;unsigned Scans=0,Samples=0;bool CacheKnown=false,Dirty=true,Capped=false;
 const char* CacheReason="unscanned";
 const UClass* EventClasses[5]{};
 TUniquePtr<ei::stream_events::Ledger<>> EventLedger;
 uint64 EventStartEpoch=0,EventEndEpoch=0,EventStartFrame=0,EventEndFrame=0;
 ei::stream_events::Type EventType(const UClass* Class)const{
  if(!Class)return ei::stream_events::Type::Unknown;
  constexpr ei::stream_events::Type Types[]{ei::stream_events::Type::Texture2D,ei::stream_events::Type::TextureCube,ei::stream_events::Type::RenderTarget2D,ei::stream_events::Type::StaticMesh,ei::stream_events::Type::SkeletalMesh};
  for(int I=0;I<5;++I)if(EventClasses[I]&&Class->IsChildOf(EventClasses[I]))return Types[I];
  return ei::stream_events::Type::Other;
 }
 void Changed(const UObjectBase* Object,int32 Index,ei::stream_events::Kind Kind){
  const auto Class=Object?Object->GetClass():nullptr;
  if(!Class||Class->IsChildOf(AssetClass)){
   const uint64 Sequence=Epoch.fetch_add(1,std::memory_order_relaxed)+1;
   if(EventLedger)EventLedger->append({Sequence,reinterpret_cast<std::uintptr_t>(Object),Index,Kind,EventType(Class)});
  }
 }
 void NotifyUObjectCreated(const UObjectBase* Object,int32 Index)override{Changed(Object,Index,ei::stream_events::Kind::Create);}
 void NotifyUObjectDeleted(const UObjectBase* Object,int32 Index)override{Changed(Object,Index,ei::stream_events::Kind::Delete);}
 void OnUObjectArrayShutdown()override{Stop();}
 void Scan(double Now){
  const double Began=FPlatformTime::Seconds();LastScan=Now;++Scans;CacheKnown=false;Capped=false;Candidates.Reset();
  GUObjectArray.LockInternalArray();ON_SCOPE_EXIT{GUObjectArray.UnlockInternalArray();};
  LastSlots=GUObjectArray.GetObjectArrayNum();const uint64 Before=Epoch.load(std::memory_order_relaxed);
  if(LastSlots>SlotCap){Capped=true;CacheReason="object_slot_cap";}
  else if(IsGarbageCollecting()||IsAsyncLoading())CacheReason="gc_or_async_loading";
  else{
   bool Complete=true;
   // Public iterator/accessors; raw entries are examined only for class/flags until fully constructed/live.
   for(FRawObjectIterator It;It;++It){
    const auto Base=It->GetObject();if(!Base)continue;const auto Class=Base->GetClass();
    if(!Class){Complete=false;CacheReason="unknown_class";continue;}
    if(!Class->IsChildOf(AssetClass))continue;
    const auto Object=static_cast<const UObject*>(Base);
    if(Object->IsTemplate())continue; // Engine LinkStreaming explicitly excludes templates.
    if(Object->HasAnyInternalFlags(EInternalObjectFlags::PendingConstruction|EInternalObjectFlags::Unreachable|EInternalObjectFlags::Garbage)||Object->HasAnyFlags(RF_BeginDestroyed|RF_FinishDestroyed|RF_NeedInitialization|RF_NeedLoad|RF_NeedPostLoad)){
     Complete=false;CacheReason="candidate_lifetime_unresolved";continue;
    }
    if(Candidates.Num()>=CandidateCap){Complete=false;Capped=true;CacheReason="candidate_cap";break;}
    Candidates.Add(const_cast<UStreamableRenderAsset*>(static_cast<const UStreamableRenderAsset*>(Object)));
   }
   if(Before!=Epoch.load(std::memory_order_relaxed)||IsGarbageCollecting()||IsAsyncLoading()){Complete=false;CacheReason="membership_changed_during_scan";}
   CacheKnown=Complete;if(Complete){CacheEpoch=Before;CacheReason="known";}
  }
  Dirty=!CacheKnown;LastScanUs=(FPlatformTime::Seconds()-Began)*1.e6;MaxScanUs=FMath::Max(MaxScanUs,LastScanUs);
 }
public:
 explicit FEIStreamAssetInventory(int32 MaxSlots=250000,int32 MaxCandidates=8192,double MinRescanSeconds=.5,bool CollectEvents=false)
 :AssetClass(UStreamableRenderAsset::StaticClass()),SlotCap(MaxSlots),CandidateCap(MaxCandidates),RescanPeriod(MinRescanSeconds){
  check(IsInGameThread()); // Cache StaticClass before installing callbacks.
  if(CollectEvents){EventClasses[0]=UTexture2D::StaticClass();EventClasses[1]=UTextureCube::StaticClass();EventClasses[2]=UTextureRenderTarget2D::StaticClass();EventClasses[3]=UStaticMesh::StaticClass();EventClasses[4]=USkeletalMesh::StaticClass();EventLedger=MakeUnique<ei::stream_events::Ledger<>>();}
  GUObjectArray.AddUObjectCreateListener(this);GUObjectArray.AddUObjectDeleteListener(this);Registered.store(true);++ActiveScopes;
 }
 ~FEIStreamAssetInventory(){Stop();}
 FEIStreamAssetInventory(const FEIStreamAssetInventory&)=delete;FEIStreamAssetInventory& operator=(const FEIStreamAssetInventory&)=delete;
 static int32 LiveScopes(){return ActiveScopes.load();}
 void Stop(){
  EndEvents();
  if(Registered.exchange(false)){GUObjectArray.RemoveUObjectCreateListener(this);GUObjectArray.RemoveUObjectDeleteListener(this);--ActiveScopes;}
  Candidates.Reset();CacheKnown=false;Dirty=true;CacheReason="stopped";
 }
 uint64 MembershipEpoch()const{return Epoch.load(std::memory_order_relaxed);}
 bool BeginEvents(){check(IsInGameThread());if(!EventLedger||!Registered.load())return false;EventStartEpoch=MembershipEpoch();EventStartFrame=GFrameCounter;return EventLedger->begin();}
 void EndEvents(){if(EventLedger&&EventLedger->enabled()){EventLedger->end();EventEndEpoch=MembershipEpoch();EventEndFrame=GFrameCounter;}}
 bool EventHistoryComplete()const{return EventLedger&&EventLedger->coversEpochs(EventStartEpoch,EventEndEpoch);}
 const ei::stream_events::Ledger<>* Events()const{return EventLedger.Get();}
 uint64 EventsStartEpoch()const{return EventStartEpoch;}uint64 EventsEndEpoch()const{return EventEndEpoch;}
 uint64 EventsStartFrame()const{return EventStartFrame;}uint64 EventsEndFrame()const{return EventEndFrame;}
 struct EventResolution {bool resolved=false,linked=false,supports=false,pending=false,templateObject=false;int requested=-1,resident=-1,maxLods=-1;FString name,className,outer;const char* reason="unobserved";};
 EventResolution ResolveEvent(std::size_t Position)const{
  check(IsInGameThread());EventResolution Out;ei::stream_events::Record Event;
  if(!EventHistoryComplete()||!EventLedger->read(Position,Event)||!EventLedger->currentCreate(Position)){Out.reason="deleted_reused_or_incomplete_history";return Out;}
  if(MembershipEpoch()!=EventEndEpoch){Out.reason="membership_changed_after_window";return Out;}
  if(IsGarbageCollecting()||IsAsyncLoading()){Out.reason="gc_or_async_loading";return Out;}
  TWeakObjectPtr<UStreamableRenderAsset> Weak;
  {GUObjectArray.LockInternalArray();ON_SCOPE_EXIT{GUObjectArray.UnlockInternalArray();};
   const auto Item=GUObjectArray.IndexToObject(Event.index);const auto Base=Item?Item->GetObject():nullptr;
   if(!Base||reinterpret_cast<std::uintptr_t>(Base)!=Event.identity||!Base->GetClass()||!Base->GetClass()->IsChildOf(AssetClass)){Out.reason="object_identity_gone_or_changed";return Out;}
   const auto Asset=static_cast<UStreamableRenderAsset*>(static_cast<UObject*>(Base));
   if(Asset->HasAnyInternalFlags(EInternalObjectFlags::PendingConstruction|EInternalObjectFlags::Unreachable|EInternalObjectFlags::Garbage)||Asset->HasAnyFlags(RF_BeginDestroyed|RF_FinishDestroyed|RF_NeedInitialization|RF_NeedLoad|RF_NeedPostLoad)){Out.reason="construction_or_lifetime_unresolved";return Out;}
   Weak=Asset;
  }
  const auto Asset=Weak.Get();if(!Asset||EventType(Asset->GetClass())!=Event.type){Out.reason="resolved_identity_or_class_changed";return Out;}
  Out.name=Asset->GetPathName();Out.className=Asset->GetClass()->GetPathName();Out.outer=Asset->GetOuter()?Asset->GetOuter()->GetPathName():FString();Out.templateObject=Asset->IsTemplate();
  Out.linked=Asset->IsStreamable();Out.supports=Asset->RenderResourceSupportsStreaming();
  if(Out.linked||Out.supports){Out.pending=Asset->HasPendingInitOrStreaming();const auto State=Asset->GetStreamableResourceState();if(!State.IsValid()){Out.reason="public_resource_state_unknown";return Out;}Out.requested=int(State.NumRequestedLODs);Out.resident=int(State.NumResidentLODs);Out.maxLods=int(State.MaxNumLODs);}
  if(IsGarbageCollecting()||IsAsyncLoading()){Out.reason="gc_or_async_changed_during_resolution";return Out;}
  Out.resolved=true;Out.reason="after_measurement_public_state_not_callback_state";return Out;
 }
 ei::asset_readiness::StreamSnapshot Sample(double Now,bool AllowScan){
  check(IsInGameThread());const double Began=FPlatformTime::Seconds();ei::asset_readiness::StreamSnapshot Out;Out.frame=GFrameCounter;
  const uint64 Before=MembershipEpoch();if(Before!=CacheEpoch){Dirty=true;CacheReason="membership_changed_requires_scan";}
  if(!Registered.load()){Out.reason="stopped";return Out;}
  if(AllowScan && (Dirty||!CacheKnown) && Now-LastScan>=RescanPeriod)Scan(Now);
  Out.epoch=MembershipEpoch();Out.slots=LastSlots;Out.slotCap=SlotCap;Out.candidateCap=CandidateCap;Out.scanUs=LastScanUs;Out.scans=Scans;Out.capped=Capped;
  Out.membershipKnown=CacheKnown && !Dirty && CacheEpoch==Out.epoch && !IsGarbageCollecting() && !IsAsyncLoading();
  Out.statesKnown=Out.membershipKnown;Out.reason=Out.membershipKnown?"observed_public_resource_states":(IsGarbageCollecting()||IsAsyncLoading()?"gc_or_async_loading":CacheReason);
  if(Out.membershipKnown){
   Out.candidates=Out.streamable=Out.pending=0;
   for(const auto& Weak:Candidates){
    const auto Asset=Weak.Get();if(!Asset){Out.membershipKnown=Out.statesKnown=false;Dirty=true;Out.reason="cached_candidate_lifetime_changed";break;}
    const bool Linked=Asset->IsStreamable(),Supports=Asset->RenderResourceSupportsStreaming();
    if(!Linked&&!Supports){Out.add(Asset->GetUniqueID(),false,false,false,false,0,0,0);continue;}
    // Const public query; it may clear a stale internal pending-init hint, but never forces streaming.
    const bool Pending=Asset->HasPendingInitOrStreaming();const auto State=Asset->GetStreamableResourceState();
    const bool StateKnown=State.IsValid() && State.NumNonStreamingLODs<=State.NumNonOptionalLODs && State.NumNonOptionalLODs<=State.MaxNumLODs && State.MaxNumLODs<=FStreamableRenderResourceState::MAX_LOD_COUNT && State.NumRequestedLODs>=State.NumNonStreamingLODs && State.NumResidentLODs>=State.NumNonStreamingLODs;
    Out.add(Asset->GetUniqueID(),Linked,Supports,StateKnown,Pending,int(State.NumRequestedLODs),int(State.NumResidentLODs),int(State.MaxNumLODs));
   }
  }
  if(Out.epoch!=MembershipEpoch()||IsGarbageCollecting()||IsAsyncLoading()){Out.membershipKnown=false;Dirty=true;Out.reason="membership_or_gc_changed_during_sample";}
  Out.sampleUs=(FPlatformTime::Seconds()-Began)*1.e6;SampleTotalUs+=Out.sampleUs;SampleMaxUs=FMath::Max(SampleMaxUs,Out.sampleUs);++Samples;Out.sampleTotalUs=SampleTotalUs;Out.sampleMaxUs=SampleMaxUs;Out.scanMaxUs=MaxScanUs;Out.samples=Samples;return Out;
 }
};
