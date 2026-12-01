#pragma once
#include "EIFormats_arena_terrain.h"
#include "EIFormats_sight.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace ei::arena {
inline Mob sceneryMob(){
    Mob m;
    for(const auto& p:scenery()){
        MobObject o;o.kind="OBJECT";o.name="ArenaScenery";o.templ=p.model;o.texture=p.texture;
        o.complexion={.5f,.5f,.5f};o.position={float(p.x),float(p.y),float(p.z)};
        o.rotation={float(std::cos(p.yaw*.5)),0,0,float(std::sin(p.yaw*.5))};m.objects.push_back(std::move(o));
    }
    return m;
}
// Source _keep_clearing measures the combined authored FIG boxes before
// applying the object's scale. Navigation keeps the original boxes when the
// decoration is smaller than 1, so the clearance uses max(1, scale).
inline void prepareScenery(Mob& mob,const Terrain& terrain,std::vector<PlacedPart>& parts,
        std::vector<std::shared_ptr<FigModel>>& keep){
    auto owned=std::make_shared<FigModel>();owned->parts.reserve(parts.size());
    for(size_t i=0;i<mob.objects.size()&&i<scenery().size();++i){
        auto& o=mob.objects[i];const float scale=float(scenery()[i].scale),extent=std::max(1.f,scale);
        Vec3 lo{INFINITY,INFINITY,INFINITY},hi{-INFINITY,-INFINITY,-INFINITY};bool any=false;
        for(const auto& p:parts)if(p.object==int(i)&&p.fig){auto b=sight::figBox(*p.fig,p.complexion);if(!b.valid)continue;any=true;
            lo={std::min(lo.x,p.partOffset.x+b.centre.x+b.min.x),std::min(lo.y,p.partOffset.y+b.centre.y+b.min.y),std::min(lo.z,p.partOffset.z+b.centre.z+b.min.z)};
            hi={std::max(hi.x,p.partOffset.x+b.centre.x+b.max.x),std::max(hi.y,p.partOffset.y+b.centre.y+b.max.y),std::max(hi.z,p.partOffset.z+b.centre.z+b.max.z)};
        }
        float minx=INFINITY,miny=INFINITY,maxx=-INFINITY,maxy=-INFINITY;
        if(any)for(int k=0;k<8;++k){auto v=rotate(o.rotation,{(k&1?hi.x:lo.x)*extent,(k&2?hi.y:lo.y)*extent,(k&4?hi.z:lo.z)*extent});minx=std::min(minx,o.position.x+v.x);miny=std::min(miny,o.position.y+v.y);maxx=std::max(maxx,o.position.x+v.x);maxy=std::max(maxy,o.position.y+v.y);}
        Point shift{0,0};
        if(any&&minx<47.5f&&maxx>16.5f&&miny<47.5f&&maxy>16.5f){
            const std::array<Point,4> shifts{{{16.5-maxx,0},{47.5-minx,0},{0,16.5-maxy},{0,47.5-miny}}};shift=shifts[0];
            for(auto p:shifts)if(p.x*p.x+p.y*p.y<shift.x*shift.x+shift.y*shift.y)shift=p;
        }
        o.position.x+=float(shift.x);o.position.y+=float(shift.y);
        Vec3 origin{o.position.x,o.position.y,terrain.heightAt(o.position.x,o.position.y)+o.position.z};
        for(auto& p:parts)if(p.object==int(i)&&p.fig){
            // Own the scaled figures in the map's existing model lifetime.
            // Both collision/sight headers and visible vertices are scaled;
            // no installed figure or another map's cache is mutated.
            FigModel::Part copy;copy.fig=*p.fig;copy.hasFig=true;
            auto multiply=[&](size_t begin,size_t end){for(size_t at=begin;at+4<=end;at+=4){float f;std::memcpy(&f,copy.fig.data.data()+at,4);f*=scale;std::memcpy(copy.fig.data.data()+at,&f,4);}};
            multiply(40,40+size_t(copy.fig.n)*40);multiply(copy.fig.vOff,copy.fig.nOff);
            owned->parts.push_back(std::move(copy));p.fig=&owned->parts.back().fig;
            p.partOffset={p.partOffset.x*scale,p.partOffset.y*scale,p.partOffset.z*scale};p.objectPosition=origin;
            auto offset=rotate(p.rotation,p.partOffset);p.position={origin.x+offset.x,origin.y+offset.y,origin.z+offset.z};
        }
    }
    keep.push_back(std::move(owned));
}
} // namespace ei::arena
