#include "../EIFormats_asset_readiness.h"
#include "ei_test.h"
using ei::asset_readiness::Snapshot;using ei::asset_readiness::StreamSnapshot;
static Snapshot CpuIdle(){Snapshot s;s.shaders=s.textures=s.assets=s.staticMeshes=s.psoPrecompile=s.psoPrecache=s.psoCacheRemaining=0;return s;}
EI_TEST_CASE(testAssetReadinessUnknown,"asset readiness unknown real CPU queues never claim observed idle") {Snapshot s;CHECK(!s.known() && !s.observedQueuesIdle());}
EI_TEST_CASE(testAssetReadinessEachQueue,"asset readiness each of seven real queues blocks independently") {
 const auto idle=CpuIdle();CHECK(idle.streamingWanted==-1 && idle.known() && idle.observedQueuesIdle());
 for(int Snapshot::*field:{&Snapshot::shaders,&Snapshot::textures,&Snapshot::assets,&Snapshot::staticMeshes,&Snapshot::psoPrecompile,&Snapshot::psoPrecache,&Snapshot::psoCacheRemaining}){
  Snapshot state=idle;state.*field=6;CHECK(!state.observedQueuesIdle());state.*field=-1;CHECK(!state.known() && !state.observedQueuesIdle());
 }
 Snapshot loading=idle;loading.asyncLoading=true;CHECK(!loading.observedQueuesIdle());Snapshot compiling=idle;compiling.shaderCompiling=true;CHECK(!compiling.observedQueuesIdle());
}
EI_TEST_CASE(testAssetReadinessInheritedCounterIsUnobserved,"inherited counter is not counted among known CPU queues") {auto s=CpuIdle();CHECK(s.streamingWanted==-1 && s.known());s.streamingWanted=0;CHECK(s.observedQueuesIdle());s.streamingWanted=6;CHECK(s.observedQueuesIdle());}
EI_TEST_CASE(testStreamInventoryEmptyRequiresCompleteMembership,"only complete known bounded membership certifies empty") {
 StreamSnapshot s;CHECK(!s.certifiedEmpty());s.membershipKnown=s.statesKnown=true;s.candidates=s.streamable=s.pending=0;CHECK(s.certifiedEmpty());
 s.capped=true;CHECK(!s.certifiedEmpty());s.capped=false;s.membershipKnown=false;CHECK(!s.certifiedEmpty());s.membershipKnown=true;s.statesKnown=false;CHECK(!s.certifiedEmpty());
}
EI_TEST_CASE(testStreamInventoryObservedLodsNotMaximum,"stable requested/resident below max is allowed without forcing maximum mips") {
 StreamSnapshot s;s.membershipKnown=s.statesKnown=true;s.candidates=s.streamable=s.pending=0;
 s.add(12,true,true,true,false,4,4,16);CHECK(s.known() && s.idle() && !s.certifiedEmpty() && s.streamable==1);
 const auto digest=s.digest;s.add(13,false,false,false,true,0,0,0);CHECK(s.idle() && s.streamable==1 && s.candidates==2 && s.digest==digest);
 s.add(14,true,true,true,false,8,4,16);CHECK(!s.idle() && s.pending==1);
}
EI_TEST_CASE(testStreamInventoryUnknownAndPendingReject,"unknown LOD state and actual pending work refuse resource readiness") {
 StreamSnapshot s;s.membershipKnown=s.statesKnown=true;s.candidates=s.streamable=s.pending=0;s.add(1,true,true,false,false,0,0,0);CHECK(!s.known());
 StreamSnapshot p;p.membershipKnown=p.statesKnown=true;p.candidates=p.streamable=p.pending=0;p.add(2,true,true,true,true,4,4,16);CHECK(p.known() && !p.idle());
}
