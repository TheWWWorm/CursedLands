#include "../EIFormats_visual_settle.h"
#if defined(EI_VISUAL_SETTLE_STANDALONE)
#include <cstdio>
#define CHECK(X) do{if(!(X)){std::fprintf(stderr,"visual_settle assertion line%d: %s\n",__LINE__,#X);return 1;}}while(0)
int main(){
#else
#include "ei_test.h"
EI_TEST_CASE(testVisualSettleQueues,"visual settle continuous CPU queue hold") {
#endif
 using ei::visual_settle::Hold;ei::asset_readiness::Snapshot idle;idle.shaders=idle.textures=idle.assets=idle.staticMeshes=idle.psoPrecompile=idle.psoPrecache=idle.psoCacheRemaining=0;
 // Real before-pattern: wall-clock15s was enough even though6textures/assets
 // and asynchronous loading appeared during/after the nominal hold.
 CHECK(idle.streamingWanted==-1 && ei::visual_settle::knownCPU(idle));
 Hold h;h.observe(0,idle);h.observe(13,idle);auto busy=idle;busy.textures=busy.assets=6;busy.asyncLoading=true;h.observe(14,busy);
 CHECK(!h.ready(15));CHECK(h.resets==1 && h.lastBusy==14 && h.peak.textures==6 && h.peak.assets==6 && h.peak.asyncLoading);
 h.observe(15,idle);h.observe(29,idle);CHECK(!h.ready(29));h.observe(30,idle);CHECK(h.ready(30));CHECK(h.cleanSeconds(30)==15);
 // Unknown manager counts never qualify, and must restart a full known hold.
 auto unknown=idle;unknown.shaders=-1;h.observe(35,unknown);CHECK(!h.ready(35));CHECK(h.unknownSamples==1 && h.lastBusy==35);
 h.observe(36,idle);CHECK(!h.ready(50));h.observe(51,idle);CHECK(h.ready(51));
 // Completion activity after a ready request invalidates its qualification.
 auto pso=idle;pso.psoPrecache=1;h.observe(52,pso);CHECK(!h.ready(52));CHECK(h.peak.psoPrecache==1);h.observe(53,idle);CHECK(!h.ready(67));h.observe(68,idle);CHECK(h.ready(68));
 // A retained rejected screenshot rearms without inventing a new busy sample.
 const auto busyWall=h.lastBusy;h.rearm(69);CHECK(!h.ready(69));CHECK(h.lastBusy==busyWall && h.restartWall==69);h.observe(70,idle);CHECK(!h.ready(84));h.observe(85,idle);CHECK(h.ready(85));
 // A compiling boolean is activity even if each observed numeric queue is0.
 auto compiling=idle;compiling.shaderCompiling=true;h.observe(86,compiling);CHECK(!h.ready(86));CHECK(h.peak.shaderCompiling);
 std::puts("visual settle: busy6/unknown/clean15/request-completion/rearm/boolean PASS");
#if defined(EI_VISUAL_SETTLE_STANDALONE)
 return 0;
#endif
}
