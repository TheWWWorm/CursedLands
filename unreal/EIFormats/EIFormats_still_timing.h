#pragma once
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace ei::still_timing {
enum class Phase { Dormant, Armed, Measuring, Complete, Invalid };
struct Submission { std::uint64_t frame=0; double wall=0; };
// Fixed-capacity CPU render-submission timestamps, not GPU/present timings.
// The adapter owns synchronization and the actual primary-view filter.
template<std::size_t Capacity=16384> struct Buffer {
 std::array<Submission,Capacity> raw{};
 std::size_t count=0;Phase phase=Phase::Dormant;bool closed=true;
 double duration=20,firstWall=0,lastWall=0;std::uint64_t lastFrame=0;
 std::uint64_t duplicates=0,gaps=0,backwards=0,overflow=0,late=0;
 Submission rejected{};bool rejectedPresent=false;const char* reason="dormant";
 bool running()const{return !closed&&(phase==Phase::Armed||phase==Phase::Measuring);}
 bool complete()const{return phase==Phase::Complete&&count>=2&&lastWall-firstWall>=duration;}
 void fail(const char* why){phase=Phase::Invalid;reason=why;}
 void arm(double seconds=20){count=0;firstWall=lastWall=0;lastFrame=duplicates=gaps=backwards=overflow=late=0;rejected={};rejectedPresent=false;duration=seconds;closed=false;phase=Phase::Armed;reason="armed";if(!std::isfinite(seconds)||seconds<=0||Capacity<2)fail("invalid_configuration");}
 void observe(std::uint64_t frame,double wall){
  if(closed){++late;return;}
  if(!running())return;
  const Submission value{frame,wall};
  if(count==Capacity){++overflow;rejected=value;rejectedPresent=true;fail("buffer_overflow");return;}
  raw[count++]=value;
  if(!std::isfinite(wall)){fail("invalid_clock");return;}
  if(phase==Phase::Armed){firstWall=lastWall=wall;lastFrame=frame;phase=Phase::Measuring;reason="measuring";return;}
  if(frame==lastFrame){++duplicates;fail("duplicate_render_frame");return;}
  if(frame<lastFrame){++backwards;fail("backwards_render_frame");return;}
  if(frame-lastFrame!=1){gaps+=frame-lastFrame-1;fail("missing_render_frame");return;}
  if(wall<=lastWall){fail("non_monotonic_clock");return;}
  lastFrame=frame;lastWall=wall;
  if(lastWall-firstWall>duration+10){fail("submission_window_deadline");return;}
  if(lastWall-firstWall>=duration){phase=Phase::Complete;reason="complete";}
 }
 void stop(){if(running())fail("lifetime_stopped_before_complete");closed=true;}
};
}
