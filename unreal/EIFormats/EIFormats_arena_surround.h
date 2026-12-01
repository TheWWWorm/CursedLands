#pragma once
#include "EIFormats_arena_terrain.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ei::arena {
// Exact ArenaSnowSurround mesh in native map coordinates (x,y,height metres).
// Presentation only: never add collision, Recast geometry or ground marks.
struct SnowSurround {
    std::vector<Vec3> vertices;
    std::vector<uint32_t> indices;
};
inline SnowSurround snowSurround(bool overview) {
    constexpr std::array<double,7> margins{0,2,8,24,64,160,512};
    const int extent=overview?192:64, count=4*extent;
    SnowSurround out;out.vertices.reserve(margins.size()*count);
    out.indices.reserve(6*(margins.size()-1)*count);
    for(double margin:margins)for(int side=0;side<4;++side)for(int step=0;step<extent;++step){
        const double t=double(step)/extent;
        const std::array<Point,4> directions{{{-1+2*t,-1},{1,-1+2*t},{1-2*t,1},{-1,1-2*t}}};
        const auto d=directions[side];const Point edge{(d.x+1)*extent*.5,(d.y+1)*extent*.5};
        const Point p{edge.x+d.x*margin,edge.y+d.y*margin};
        auto local=[](double v){double r=std::fmod(v,64.);if(r<0)r+=64.;return r==0&&v>0?64.:r;};
        const double border=std::floor(snowHeight(local(edge.x),local(edge.y))/8*65535)*(8./65535);
        const double drift=3.2+.7*std::sin(p.x*.067+p.y*.041)*std::cos(p.y*.083);
        const double u=std::clamp(margin/24.,0.,1.),blend=u*u*(3-2*u);
        out.vertices.push_back({float(p.x),float(p.y),float(border+(drift-border)*blend)});
    }
    for(uint32_t ring=0;ring+1<margins.size();++ring)for(uint32_t i=0;i<uint32_t(count);++i){
        const uint32_t a=ring*count+i,b=ring*count+(i+1)%count;
        // Same clockwise Godot face. FillDescription converts to UE winding.
        for(uint32_t v:{a,b,a+count,b,b+count,a+count})out.indices.push_back(v);
    }
    return out;
}
}
