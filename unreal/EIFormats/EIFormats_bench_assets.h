#pragma once
#include "EIFormats_asset_readiness.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ei::bench_assets {
enum class Phase {Disabled,Route,Clean,Armed,Measuring,Complete,Invalid};
enum class Event {Disabled,Hold,Route,ArmTrace,ResetWarmup,ObserveMeasure,Abort};
// Values only: no camera, engine/world/animation clock, trace, rendering or waits.
struct Gate {
 Phase phase=Phase::Disabled;
 double configuredWall=0,lastWall=0,timeout=180,routeSeconds=0,routeTime=0,routeStepMax=0;
 double routeStartWall=0,routeEndWall=0,cleanSince=0,cleanSeconds=2,armedWall=0,startWall=0,endWall=0;
 std::uint64_t routeStartFrame=0,routeEndFrame=0,armedFrame=0,startFrame=0,endFrame=0;
 unsigned routeSamples=0,streamingUpdates=0,cleanResets=0,measureActivity=0;
 std::uint64_t streamEpoch=0,streamDigest=0,streamFrame=0;
 bool streamEmpty=false;
 bool routeStarted=false,cleanStarted=false,streamingEnabled=false,streamingObserved=false,traceArmedEver=false,valid=false;
 int streamingGeneration=-1;
 const char* reason="disabled";
 const char* lastBlockReason="none";double lastBlockWall=0;std::uint64_t lastBlockFrame=0;
 bool enabled()const{return phase!=Phase::Disabled;}
 void fail(const char* why){phase=Phase::Invalid;valid=false;reason=why;}
 void configure(double now,double orbit,double clean=2,double deadline=180){
  *this=Gate{};configuredWall=lastWall=now;routeSeconds=orbit;cleanSeconds=clean;timeout=deadline;phase=Phase::Route;reason="untimed_route";
  if(!std::isfinite(now)||!std::isfinite(orbit)||orbit<=0||!std::isfinite(clean)||clean<2||!std::isfinite(deadline)||deadline<=orbit+clean)fail("invalid_configuration");
 }
 bool cleanInput(const ei::asset_readiness::Snapshot& queues,bool worldReady,double frameSeconds)const{return worldReady && queues.observedQueuesIdle() && std::isfinite(frameSeconds) && frameSeconds>=0 && frameSeconds<=0.25;}
 Event observe(double now,std::uint64_t frame,const ei::asset_readiness::Snapshot& queues,bool worldReady,const ei::asset_readiness::StreamSnapshot& stream){
  if(!enabled())return Event::Disabled;
  if(phase==Phase::Invalid||phase==Phase::Complete)return Event::Abort;
  if(!std::isfinite(now)||now<lastWall){fail("non_monotonic_clock");return Event::Abort;}
  const double delta=now-lastWall;lastWall=now;
  if(phase==Phase::Measuring){
   // A genuine slow measured frame stays sampled. Only observed work/world loss invalidates.
   if(!worldReady||!queues.observedQueuesIdle()||!stream.idle()||stream.frame!=frame||stream.epoch!=streamEpoch||stream.digest!=streamDigest){++measureActivity;valid=false;reason=!worldReady?"world_lost_during_measurement":"observable_work_during_measurement";}
   return Event::ObserveMeasure;
  }
  if(!traceArmedEver && now-configuredWall>=timeout){fail("asset_qualification_timeout");return Event::Abort;}
  if(phase==Phase::Route){
   if(!worldReady){reason="waiting_for_play_world";lastBlockReason=reason;lastBlockWall=now;lastBlockFrame=frame;return Event::Hold;}
   if(!routeStarted){routeStarted=true;routeStartWall=now;routeStartFrame=frame;routeSamples=1;return Event::Route;}
   const double step=std::min(delta,0.25);routeStepMax=std::max(routeStepMax,step);routeTime=std::min(routeSeconds,routeTime+step);++routeSamples;
   if(routeTime>=routeSeconds){routeEndWall=now;routeEndFrame=frame;phase=Phase::Clean;streamingObserved=true;streamingUpdates=0;reason="waiting_for_observed_clean";}
   return Event::Route; // caller renders exact endpoint (same Place(Seconds) -> camera0)
  }
  const bool clean=cleanInput(queues,worldReady,delta) && stream.idle() && stream.frame==frame;
  const bool Changed=cleanStarted && (stream.epoch!=streamEpoch || stream.digest!=streamDigest);
  if(!clean || Changed){
   const bool reset=phase==Phase::Armed;
   if(cleanStarted||reset)++cleanResets;
   cleanStarted=false;streamingUpdates=0;
   phase=Phase::Clean;reason=!worldReady?"play_world_not_ready":!queues.known()?"unknown_observable_queue":!queues.observedQueuesIdle()?"observable_queues_busy":!stream.known()?"stream_membership_or_state_unknown":!stream.idle()?"stream_resource_pending":stream.frame!=frame?"stale_stream_observation":Changed?"stream_resource_state_changed":"unclean_frame";
   lastBlockReason=reason;lastBlockWall=now;lastBlockFrame=frame;
   return reset?Event::ResetWarmup:Event::Hold;
  }
  if(phase==Phase::Armed)return Event::Hold;
  if(!cleanStarted){cleanStarted=true;cleanSince=now;streamEpoch=stream.epoch;streamDigest=stream.digest;streamFrame=frame;streamEmpty=stream.certifiedEmpty();streamingUpdates=1;reason="observed_clean_interval";return Event::Hold;}
  if(frame!=streamFrame){++streamingUpdates;streamFrame=frame;}
  if(now-cleanSince>=cleanSeconds && streamingUpdates>=2){
   phase=Phase::Armed;traceArmedEver=true;armedWall=now;armedFrame=frame;reason="asset_phase_ready";return Event::ArmTrace;
  }
  if(now-cleanSince>=cleanSeconds && streamingUpdates<2){reason="waiting_for_distinct_public_observation_frames";lastBlockReason=reason;lastBlockWall=now;lastBlockFrame=frame;}
  return Event::Hold;
 }
 void beginMeasurement(double now,std::uint64_t frame){
  if(phase!=Phase::Armed||!std::isfinite(now)||now!=lastWall){fail("measurement_before_asset_ready");return;}
  phase=Phase::Measuring;startWall=now;startFrame=frame;valid=true;reason="measuring";
 }
 void finish(double now,std::uint64_t frame){
  endWall=now;endFrame=frame;
  if(phase!=Phase::Measuring)return;
  if(!std::isfinite(now)||now<lastWall||frame<=startFrame){fail("incomplete_measurement");return;}
  if(measureActivity){fail("observable_work_during_measurement");return;}
  phase=Phase::Complete;valid=true;reason="complete_observable_scope_only";
 }
};
}
