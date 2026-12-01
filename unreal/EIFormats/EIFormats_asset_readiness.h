#pragma once
#include <cstdint>
namespace ei::asset_readiness {
// Seven actual CPU queues. The inherited streamer count is an unobserved legacy field.
struct Snapshot {
 int shaders=-1,textures=-1,assets=-1,staticMeshes=-1;
 int streamingWanted=-1,psoPrecompile=-1,psoPrecache=-1,psoCacheRemaining=-1;
 bool asyncLoading=false,shaderCompiling=false;
 bool known()const{return shaders>=0 && textures>=0 && assets>=0 && staticMeshes>=0 && psoPrecompile>=0 && psoPrecache>=0 && psoCacheRemaining>=0;}
 bool observedQueuesIdle()const{return known() && shaders==0 && textures==0 && assets==0 && staticMeshes==0 && psoPrecompile==0 && psoPrecache==0 && psoCacheRemaining==0 && !asyncLoading && !shaderCompiling;}
};
// Actual public GT observations, never internal wanted work or GPU completion.
struct StreamSnapshot {
 bool membershipKnown=false,statesKnown=false,capped=false;
 int candidates=-1,streamable=-1,pending=-1,slots=-1,slotCap=-1,candidateCap=-1;
 std::uint64_t epoch=0,frame=0,digest=14695981039346656037ULL;
 double scanUs=0,sampleUs=0,sampleTotalUs=0,sampleMaxUs=0,scanMaxUs=0;unsigned scans=0,samples=0;
 const char* reason="unobserved";
 bool known()const{return membershipKnown && statesKnown && !capped && candidates>=0 && streamable>=0 && pending>=0 && pending<=streamable && streamable<=candidates;}
 bool idle()const{return known() && pending==0;}
 bool certifiedEmpty()const{return idle() && streamable==0;}
 void hash(std::uint64_t value){digest^=value;digest*=1099511628211ULL;}
 void add(std::uint64_t identity,bool registered,bool supports,bool valid,bool inFlight,int requested,int resident,int maxLods){
  ++candidates;if(!registered&&!supports)return;++streamable;
  if(!valid || requested<0 || resident<0 || maxLods<=0 || maxLods>16 || requested>maxLods || resident>maxLods){statesKnown=false;reason="unknown_lod_state";}
  if(inFlight || requested!=resident)++pending;
  hash(identity);hash(registered);hash(supports);hash(valid);hash(inFlight);hash(std::uint64_t(requested));hash(std::uint64_t(resident));hash(std::uint64_t(maxLods));
 }
};
}
