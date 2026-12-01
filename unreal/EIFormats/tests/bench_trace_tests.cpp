#include "../EIFormats_bench_trace.h"
#include "ei_test.h"
using ei::bench_trace::Event;
using ei::bench_trace::Gate;
using ei::bench_trace::Phase;

EI_TEST_CASE(testBenchTraceDisabled,"benchmark trace gate leaves no-optin path disabled") {
 Gate gate;CHECK(!gate.enabled());CHECK(gate.observe(1,1,true,true)==Event::Disabled);CHECK(gate.phase==Phase::Disabled);
}
EI_TEST_CASE(testBenchTraceWholeFrames,"benchmark trace gate waits actual off then full warmup and whole measured frames") {
 Gate gate;gate.configure(0,15,20,90,0);
 CHECK(gate.observe(1,1,true,true)==Event::Wait);CHECK(!gate.readyObserved && !gate.measurementStarted);
 CHECK(gate.observe(2,2,false,true)==Event::NeedStatus);CHECK(!gate.readyObserved);
 CHECK(gate.confirmReady(2.1,2,false,true)==Event::Ready);
 CHECK(gate.observe(17.0,100,false,true)==Event::Wait);
 CHECK(gate.observe(17.2,101,false,true)==Event::Begin);CHECK(gate.startWall==17.2 && gate.completedWarmup>=15);
 CHECK(gate.observe(17.3,102,false,true)==Event::Measure);CHECK(gate.startFrame==101);
 CHECK(gate.observe(37.3,300,false,true)==Event::Measure);gate.finish(37.3,300,false);
 CHECK(gate.valid && gate.phase==Phase::Complete && gate.mismatches==0);CHECK(gate.endWall-gate.startWall>=20);
}
EI_TEST_CASE(testBenchTraceCpuOn,"benchmark trace gate distinguishes actual CPU on from requested channels") {
 Gate gate;gate.configure(1,15,20,90,0);CHECK(gate.observe(1,1,false,true)==Event::Wait);
 CHECK(gate.observe(2,2,true,true)==Event::NeedStatus);CHECK(gate.confirmReady(2,2,true,true)==Event::Ready);
 CHECK(gate.observe(17,20,true,true)==Event::Begin);gate.observe(37,40,true,true);gate.finish(37,40,true);CHECK(gate.valid && gate.startCpu && gate.endCpu);
}
EI_TEST_CASE(testBenchTraceWarmupReset,"benchmark trace gate rearms after late trace change or dirty warmup") {
 for(bool traceMismatch:{false,true}){
  Gate gate;gate.configure(0,15,20,90,0);gate.observe(0,1,false,true);gate.confirmReady(0,1,false,true);
  CHECK(gate.observe(14,10,traceMismatch,!traceMismatch?false:true)==Event::Reset);CHECK(gate.resets==1 && !gate.readyObserved && !gate.measurementStarted);
  CHECK(gate.observe(15,11,false,true)==Event::NeedStatus);gate.confirmReady(15,11,false,true);
  CHECK(gate.observe(29,20,false,true)==Event::Wait);CHECK(gate.observe(30,21,false,true)==Event::Begin);CHECK(gate.completedWarmup==15 && gate.readyWall==15);
 }
}
EI_TEST_CASE(testBenchTraceMismatchInvalid,"benchmark trace gate preserves and invalidates midmeasurement channel changes") {
 Gate gate;gate.configure(0,15,20,90,0);gate.observe(0,1,false,true);gate.confirmReady(0,1,false,true);gate.observe(15,10,false,true);
 CHECK(gate.observe(16,11,true,true)==Event::Measure);CHECK(!gate.valid && gate.mismatches==1);
 gate.observe(17,12,false,true);gate.observe(35,30,false,true);gate.finish(35,30,false);
 CHECK(!gate.valid && gate.phase==Phase::Invalid && gate.resets==0 && gate.mismatches==1);
}
EI_TEST_CASE(testBenchTraceFailureReceipts,"benchmark trace gate bounds status failure timeout invalid config and clock regression") {
 {Gate gate;gate.configure(0,15,20,90,0);gate.observe(0,1,false,true);CHECK(gate.confirmReady(0,1,false,false)==Event::Abort);CHECK(!gate.valid && gate.phase==Phase::Invalid);}
 {Gate gate;gate.configure(0,15,20,90,0);CHECK(gate.observe(90,1,true,true)==Event::Abort);CHECK(!gate.measurementStarted);}
 {Gate gate;gate.configure(0,5,20,90,0);CHECK(gate.phase==Phase::Invalid);}
 {Gate gate;gate.configure(-2,15,20,90,0);CHECK(gate.phase==Phase::Invalid);}
 {Gate gate;gate.configure(0,15,20,90,2);CHECK(gate.observe(1,1,false,true)==Event::Abort);}
 {Gate gate;gate.configure(0,15,20,90,0);gate.observe(0,1,false,true);CHECK(gate.confirmReady(1,2,true,true)==Event::Reset);CHECK(!gate.readyObserved && gate.resets==1);}
 {Gate gate;gate.configure(0,15,20,90,0);gate.observe(0,1,false,true);gate.confirmReady(0,1,false,true);gate.observe(15,10,false,true);gate.finish(34,20,false);CHECK(!gate.valid && gate.phase==Phase::Invalid);}
 {Gate gate;gate.configure(0,15,20,90,0);gate.observe(0,1,false,true);gate.confirmReady(0,1,false,true);gate.observe(15,10,false,true);gate.observe(35,20,false,true);gate.finish(35,20,true);CHECK(!gate.valid && gate.mismatches==1);}
}
