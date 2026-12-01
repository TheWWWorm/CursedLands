#pragma once
#include <cmath>
#include <cstdint>

namespace ei::bench_trace {
enum class Event {Disabled,Wait,NeedStatus,Ready,Reset,Begin,Measure,Abort};
enum class Phase {Disabled,Waiting,Warming,Measuring,Complete,Invalid};

// Pure monotonic clock/channel gate. It never enables tracing or touches CVars.
// The caller performs the read-only status query before confirming readiness.
struct Gate {
 Phase phase=Phase::Disabled;
 int expected=-1;
 double configuredWarmup=0,duration=0,timeout=0,configuredWall=0,lastWall=0;
 double readyWall=0,startWall=0,endWall=0,completedWarmup=0;
 std::uint64_t readyFrame=0,startFrame=0,endFrame=0,lastFrame=0;
 bool readyCpu=false,startCpu=false,endCpu=false,lastCpu=false,statusSucceeded=false;
 bool readyObserved=false,measurementStarted=false,valid=false;
 unsigned resets=0,mismatches=0;
 const char* reason="disabled";

 bool enabled()const{return phase!=Phase::Disabled;}
 bool matches(bool cpu)const{return expected==int(cpu);}
 void invalidate(const char* why){phase=Phase::Invalid;valid=false;reason=why;}
 void configure(int cpu,double warmup,double seconds,double wait,double now) {
  *this=Gate{};expected=cpu;configuredWarmup=warmup;duration=seconds;timeout=wait;configuredWall=lastWall=now;phase=Phase::Waiting;reason="waiting";
  if((cpu!=0 && cpu!=1) || !std::isfinite(now) || !std::isfinite(warmup) || warmup<15 || !std::isfinite(seconds) || seconds<=0 || !std::isfinite(wait) || wait<=warmup)invalidate("invalid_configuration");
 }
 Event observe(double now,std::uint64_t frame,bool cpu,bool safeWarmup) {
  if(!enabled())return Event::Disabled;
  if(phase==Phase::Invalid || phase==Phase::Complete)return Event::Abort;
  if(!std::isfinite(now) || now<lastWall){invalidate("non_monotonic_clock");return Event::Abort;}
  lastWall=now;lastFrame=frame;lastCpu=cpu;
  if(phase==Phase::Measuring){if(!matches(cpu)){++mismatches;valid=false;reason="trace_changed_during_measurement";}return Event::Measure;}
  if(now-configuredWall>=timeout){invalidate("readiness_timeout");return Event::Abort;}
  if(phase==Phase::Warming){
   if(!matches(cpu) || !safeWarmup){++resets;phase=Phase::Waiting;readyObserved=false;statusSucceeded=false;reason=!matches(cpu)?"trace_changed_during_warmup":"warmup_not_clean";return Event::Reset;}
   if(now-readyWall>=configuredWarmup){measurementStarted=true;valid=true;phase=Phase::Measuring;startWall=now;startFrame=frame;startCpu=cpu;completedWarmup=now-readyWall;reason="measuring";return Event::Begin;}
   return Event::Wait;
  }
  return matches(cpu) && safeWarmup?Event::NeedStatus:Event::Wait;
 }
 Event confirmReady(double now,std::uint64_t frame,bool cpu,bool querySucceeded) {
  if(phase!=Phase::Waiting){invalidate("unexpected_status_confirmation");return Event::Abort;}
  if(!std::isfinite(now) || now<lastWall){invalidate("non_monotonic_clock");return Event::Abort;}
  lastWall=now;lastFrame=frame;lastCpu=cpu;
  if(!querySucceeded){invalidate("trace_status_query_failed");return Event::Abort;}
  if(!matches(cpu)){++resets;reason="trace_changed_before_ready";return Event::Reset;}
  statusSucceeded=true;readyObserved=true;phase=Phase::Warming;readyWall=now;readyFrame=frame;readyCpu=cpu;reason="warming";return Event::Ready;
 }
 void finish(double now,std::uint64_t frame,bool cpu) {
  endWall=now;endFrame=frame;endCpu=cpu;
  if(phase!=Phase::Measuring)return;
  if(!matches(cpu) && (lastFrame!=frame || matches(lastCpu)))++mismatches;
  if(!std::isfinite(now) || now<lastWall || now<startWall || now-startWall+0.000001<duration || frame<=startFrame){invalidate("incomplete_measurement");return;}
  if(mismatches){invalidate("trace_changed_during_measurement");return;}
  phase=Phase::Complete;valid=true;reason="complete";
 }
};
}
