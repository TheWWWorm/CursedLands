#pragma once
#include "EIFormats_camera.h"
#include <cmath>
namespace ei::controls {
// Physical input time is independent of simulation speed. A flush/focus loss
// does not synthesize a tap: only a real release may complete the short hold.
inline int postureInput(float& started,double now,bool pressed,bool held,bool released,int gait,bool blocked=false) {
    // Existing controller storage is float; compare samples at that same precision.
    now=double(float(now));
    if(blocked || !std::isfinite(now)){started=-1;return -1;}
    if(pressed)started=float(now);
    if(started<0)return -1;
    if(now<started){started=-1;return -1;}
    if(!held){started=-1;return released?ei::camera::postureTap(gait):-1;}
    if(now-double(started)>=double(ei::camera::ProneHold)){started=-1;return 0;}
    return -1;
}
}
