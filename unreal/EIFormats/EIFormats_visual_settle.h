#pragma once
#include "EIFormats_asset_readiness.h"
#include <algorithm>
#include <cstdint>
namespace ei::visual_settle {
// Observable CPU queue continuity only. Not GPU/RTPSO/BLAS readiness.
inline bool knownCPU(const asset_readiness::Snapshot& q){return q.shaders>=0 && q.textures>=0 && q.assets>=0 && q.staticMeshes>=0 && q.psoPrecompile>=0 && q.psoPrecache>=0 && q.psoCacheRemaining>=0;}
inline bool idleCPU(const asset_readiness::Snapshot& q){return knownCPU(q) && q.shaders==0 && q.textures==0 && q.assets==0 && q.staticMeshes==0 && q.psoPrecompile==0 && q.psoPrecache==0 && q.psoCacheRemaining==0 && !q.asyncLoading && !q.shaderCompiling;}
struct Hold {
 double required=15,cleanSince=-1,lastBusy=-1,lastObserved=-1,restartWall=-1;
 std::uint64_t samples=0,resets=0,busySamples=0,unknownSamples=0;
 bool known=false,idle=false;
 asset_readiness::Snapshot peak;
 explicit Hold(double seconds=15):required(seconds){}
 void observe(double now,const asset_readiness::Snapshot& q) {
  ++samples;lastObserved=now;known=knownCPU(q);idle=idleCPU(q);
  peak.shaders=std::max(peak.shaders,q.shaders);peak.textures=std::max(peak.textures,q.textures);peak.assets=std::max(peak.assets,q.assets);peak.staticMeshes=std::max(peak.staticMeshes,q.staticMeshes);
  peak.streamingWanted=-1;peak.psoPrecompile=std::max(peak.psoPrecompile,q.psoPrecompile);peak.psoPrecache=std::max(peak.psoPrecache,q.psoPrecache);peak.psoCacheRemaining=std::max(peak.psoCacheRemaining,q.psoCacheRemaining);
  peak.asyncLoading|=q.asyncLoading;peak.shaderCompiling|=q.shaderCompiling;
  if(!known)++unknownSamples;
  if(!idle){++busySamples;lastBusy=now;if(cleanSince>=0)++resets;cleanSince=-1;}
  else if(cleanSince<0)cleanSince=now;
 }
 bool ready(double now)const{return known && idle && cleanSince>=0 && now>=lastObserved && now-cleanSince>=required;}
 void rearm(double now){if(cleanSince>=0)++resets;cleanSince=-1;restartWall=now;idle=false;}
 double cleanSeconds(double now)const{return cleanSince>=0?std::max(0.0,now-cleanSince):0;}
};
}
