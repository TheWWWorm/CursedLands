#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ei::controls {
enum class CastTarget { None, Unit, Point };
inline CastTarget castTarget(bool unitFlag,bool pointFlag,bool living,bool ground,bool inPlace,double distance,double range) {
    if(inPlace && (!std::isfinite(distance) || !std::isfinite(range) || distance>range))return CastTarget::None;
    if(unitFlag)return living?CastTarget::Unit:CastTarget::None;
    return pointFlag && (living || ground)?CastTarget::Point:CastTarget::None;
}

// One field gesture lifecycle for local and network command sinks. Coordinates
// are viewport pixels; time and world identity are supplied by the caller.
struct FieldGesture {
    struct Release { bool valid=false, frame=false; double x=0,y=0,toX=0,toY=0; };
    bool active=false,framing=false;
    double x=0,y=0,lastX=0,lastY=0,lastClick=-1;
    uint64_t world=0;
    void cancel() {active=false;framing=false;}
    void begin(double px,double py,uint64_t epoch) {
        cancel();if(!epoch)return;
        if(world!=epoch)lastClick=-1;
        world=epoch;x=px;y=py;active=true;
    }
    void validate(uint64_t epoch,bool blocked) {if(blocked || world!=epoch)cancel();}
    bool frame(double px,double py,double threshold) {
        if(!active || threshold<1)return false;
        framing=framing || std::abs(px-x)>threshold || std::abs(py-y)>threshold;
        return framing;
    }
    Release release(double px,double py,double threshold,uint64_t epoch,bool blocked) {
        validate(epoch,blocked);
        Release out{active,frame(px,py,threshold),x,y,px,py};cancel();return out;
    }
    bool doubleClick(double now) {
        const bool twice=lastClick>=0 && now>=lastClick && now-lastClick<.5 && std::hypot(x-lastX,y-lastY)<8;
        lastClick=twice?-1:now;lastX=x;lastY=y;return twice;
    }
};
// ToggleMember: Shift on a key, portrait or unit toggles just that member. Only an added member speaks.
template<class T> bool chooseMember(std::vector<T>& selected,T id,bool add) {
    if(!add)selected.clear();
    const auto found=std::find(selected.begin(),selected.end(),id);
    if(found!=selected.end()){selected.erase(found);return false;}
    selected.push_back(id);
    return true;
}
// An empty frame keeps selection. Shift adds without toggling members out.
template<class T> std::vector<T> frameSelection(const std::vector<T>& selected,const std::vector<T>& inside,bool add) {
    if(inside.empty())return selected;
    std::vector<T> out=add?selected:std::vector<T>{};
    for(const auto& id:inside)if(std::find(out.begin(),out.end(),id)==out.end())out.push_back(id);
    return out;
}
}
