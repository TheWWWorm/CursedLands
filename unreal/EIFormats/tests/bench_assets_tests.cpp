#include "../EIFormats_bench_assets.h"
#include "ei_test.h"
#include <string>
using ei::bench_assets::Gate;using ei::bench_assets::Event;using ei::bench_assets::Phase;
static ei::asset_readiness::Snapshot AssetIdle(){ei::asset_readiness::Snapshot s;s.shaders=s.textures=s.assets=s.staticMeshes=s.psoPrecompile=s.psoPrecache=s.psoCacheRemaining=0;return s;}
static ei::asset_readiness::StreamSnapshot Stream(std::uint64_t frame,bool empty=true){ei::asset_readiness::StreamSnapshot s;s.membershipKnown=s.statesKnown=true;s.candidates=s.streamable=s.pending=0;s.epoch=1;s.frame=frame;if(!empty)s.add(1,true,true,true,false,4,4,16);return s;}
static Event Observe(Gate& g,double now,std::uint64_t frame,bool empty=true){return g.observe(now,frame,AssetIdle(),true,Stream(frame,empty));}
static void AssetRoute(Gate& g,bool empty=true){for(int i=0;i<=80;++i){Observe(g,i*.25,i+1,empty);}}
EI_TEST_CASE(testBenchAssetsDisabled,"asset qualification leaves no-optin disabled") {Gate g;CHECK(Observe(g,0,1)==Event::Disabled);}
EI_TEST_CASE(testBenchAssetsFullCappedRoute,"full requested route cannot skip logical sectors after a hitch") {
 Gate g;g.configure(0,20);Observe(g,0,1);Observe(g,10,2);CHECK(g.routeTime==.25 && g.phase==Phase::Route);
 for(int i=1;i<=79;++i){Observe(g,10+i*.25,i+2);}CHECK(g.routeTime==20 && g.routeSamples==81 && g.routeStepMax==.25 && g.phase==Phase::Clean);
}
EI_TEST_CASE(testBenchAssetsCleanFreshness,"nonempty public state needs stable interval and distinct current observation frames") {
 Gate g;g.configure(0,20);AssetRoute(g,false);Observe(g,20.25,82,false);
 for(int i=1;i<=8;++i){CHECK(g.observe(20.25+i*.25,82,AssetIdle(),true,Stream(82,false))==Event::Hold);}CHECK(g.streamingUpdates==1);
 CHECK(Observe(g,22.5,83,false)==Event::ArmTrace);CHECK(g.streamingUpdates==2 && !g.streamEmpty);
 for(int i=1;i<=60;++i){Observe(g,22.5+i*.25,83+i,false);}g.beginMeasurement(37.5,143);CHECK(g.phase==Phase::Measuring);
 Observe(g,60,200,false);g.finish(60,200);CHECK(g.valid && g.phase==Phase::Complete); // measured slow frame retained
}
EI_TEST_CASE(testBenchAssetsCertifiedEmpty,"empty membership is certified only by actual known inventory not generation0") {
 Gate g;g.configure(0,20);AssetRoute(g);for(int i=1;i<=8;++i){CHECK(Observe(g,20+i*.25,81+i)==Event::Hold);}CHECK(Observe(g,22.25,90)==Event::ArmTrace);CHECK(g.streamEmpty);
}
EI_TEST_CASE(testBenchAssetsUnknownStreamingRefuses,"zero old counters do not qualify unknown or capped membership") {
 for(int kind=0;kind<3;++kind){Gate g;g.configure(0,20);AssetRoute(g);auto s=Stream(90);if(kind==0)s.membershipKnown=false;if(kind==1)s.capped=true;if(kind==2)s.frame=1;
  g.observe(20.25,90,AssetIdle(),true,s);CHECK(g.phase==Phase::Clean && !g.cleanStarted);}
}
EI_TEST_CASE(testBenchAssetsWarmupResetAndMeasuredActivity,"resource digest or epoch changes restart and invalidate retained measured work") {
 Gate g;g.configure(0,20);AssetRoute(g);for(int i=1;i<=9;++i){Observe(g,20+i*.25,81+i);}CHECK(g.phase==Phase::Armed);
 auto s=Stream(91);s.epoch=2;CHECK(g.observe(22.5,91,AssetIdle(),true,s)==Event::ResetWarmup);
 for(int i=1;i<=9;++i){Observe(g,22.5+i*.25,91+i);}CHECK(g.phase==Phase::Armed);
 g.beginMeasurement(24.75,100);auto pending=Stream(101,false);pending.pending=1;CHECK(g.observe(25,101,AssetIdle(),true,pending)==Event::ObserveMeasure);
 Observe(g,45,200);g.finish(45,200);CHECK(!g.valid && g.measureActivity>0 && g.phase==Phase::Invalid);
}
EI_TEST_CASE(testBenchAssetsBoundedAndUnknown,"timeouts retain precise last unknown membership and reject premature or regressing measurement") {
 Gate g;g.configure(0,20);AssetRoute(g);auto s=Stream(90);s.membershipKnown=false;g.observe(20.25,90,AssetIdle(),true,s);g.observe(180,200,AssetIdle(),true,s);CHECK(g.phase==Phase::Invalid);CHECK(std::string(g.lastBlockReason)=="stream_membership_or_state_unknown");
 Gate early;early.configure(0,20);early.beginMeasurement(1,1);CHECK(early.phase==Phase::Invalid);Gate clock;clock.configure(2,20);CHECK(Observe(clock,1,1)==Event::Abort);
}
EI_TEST_CASE(testBenchAssetsIndependentDeadlines,"180s asset deadline cannot consume separately armed trace warmup") {
 Gate g;g.configure(0,20);g.observe(154,1,AssetIdle(),false,Stream(1));for(int i=0;i<=80;++i){Observe(g,155+i*.25,2+i);}for(int i=1;i<=9;++i){Observe(g,175+i*.25,82+i);}CHECK(g.phase==Phase::Armed && g.armedWall==177.25);
 for(int i=1;i<=60;++i){CHECK(Observe(g,177.25+i*.25,91+i)==Event::Hold);}g.beginMeasurement(192.25,151);CHECK(g.phase==Phase::Measuring);
}
EI_TEST_CASE(testBenchAssetsPendingIndependentOfDigest,"pending state refuses even if digest stayed unchanged") {
 Gate g;g.configure(0,20);AssetRoute(g,false);for(int i=1;i<=9;++i){Observe(g,20+i*.25,81+i,false);}g.beginMeasurement(22.25,90);
 auto pending=Stream(91,false);pending.pending=1;g.observe(23,91,AssetIdle(),true,pending);g.finish(43,120);CHECK(!g.valid && g.measureActivity>0);
}
