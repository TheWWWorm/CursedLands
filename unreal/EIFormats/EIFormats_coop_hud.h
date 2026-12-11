#pragma once
// Non-owning HUD values and local selection. Commands are requests only;
// connection identity, sequence, ownership and gameplay remain authoritative.
#include "EIFormats_unit_view.h"
#include "EIFormats_coop.h"
#include "EIFormats_field_input.h"
#include "EIFormats_hud.h"
#include <optional>

namespace ei::coophud {
struct Context { uint64_t epoch=0; unitview::HumanOwner player=-1; bool ready=false; };
inline bool valid(Context context) {return context.ready && context.epoch && context.player>=0;}
// `hero`: shown though another player's: that player's hero, or (owner < 0) a
// companion of the host's party, which only the host has.
struct Subject {const unitview::Record* view=nullptr;bool hero=false;int order=0;};
struct Rect {float x=0,y=0,w=0,h=0;};
struct Face {uint64_t entity=0;bool own=false;Rect cell;};
// A unit a seat may show in its face strip, by the seat's own facts: `owner` its player (below 0 a companion of
// the host's party, player 0), `shown` another player's unit the strip shows (that player's hero, or a host's
// companion), `present` in this seat's world.
struct StripMember {uint64_t entity=0;unitview::HumanOwner owner=-1;bool party=false,alive=false,shown=false,present=true;int order=0;};
// PartyFaces._units, every seat's choice and order of the strip (CL-515): own living party units, then each other
// player's shown living hero followed by its companions, grouped by player.
inline std::vector<StripMember> stripMembers(std::vector<StripMember> members,unitview::HumanOwner player) {
    members.erase(std::remove_if(members.begin(),members.end(),[&](const StripMember& m){
        return !m.party || !m.alive || !m.present || (m.owner<0 && (!m.shown || player==0)) || (m.owner!=player && !m.shown);
    }),members.end());
    const auto group=[](const StripMember& m){return m.owner<0?unitview::HumanOwner(0):m.owner;};
    std::stable_sort(members.begin(),members.end(),[&](const StripMember& a,const StripMember& b){
        const bool ownA=a.owner==player,ownB=b.owner==player;
        if(ownA!=ownB)return ownA;
        if(!ownA && group(a)!=group(b))return group(a)<group(b);
        const bool companionA=a.owner<0,companionB=b.owner<0;
        return companionA!=companionB?!companionA:a.order<b.order;
    });
    return members;
}
// Strip groups: own units, then each other player's hero followed by its companions
// (an owner below 0 is the host's, player 0). `room` (800-unit width, 0 none) scales a
// wider strip down around its centre, at least to 0.4, bottoms kept on the screen's edge.
inline std::vector<Face> faces(const std::vector<Subject>& subjects,Context context,float room=0) {
    std::vector<Face> result;
    if(!valid(context))return result;
    std::vector<StripMember> members;
    for(const auto& subject:subjects) {
        const auto view=subject.view;
        if(!view || !unitview::valid(*view) || view->identity.epoch!=context.epoch)continue;
        members.push_back({view->identity.entity,view->identity.owner,view->party,view->alive,subject.hero,true,subject.order});
    }
    members=stripMembers(std::move(members),context.player);
    // The cells are hud::faceStrip, the host's strip too.
    std::vector<bool> own;for(const auto& m:members)own.push_back(m.owner==context.player);
    const auto cells=hud::faceStrip(own,room);
    for(size_t i=0;i<members.size();++i)
        result.push_back({members[i].entity,own[i],{cells[i].x,cells[i].y,cells[i].w,cells[i].h}});
    return result;
}
// The strip's room between the weapon bar's end and the belt's start, in 800 units.
inline float faceRoom(float width,float height,float dial,int weaponSlots) {
    if(width<=0 || height<=0 || dial<=0)return 0;
    const float k=height/600.f,left=dial*(1+weaponSlots*.5f)+4,right=width-dial*3.5f-4;
    const float half=std::min(width*.5f-left,right-width*.5f);
    return half>0?half*2/k:0;
}
inline Rect pixels(Rect cell,float width,float height,float fit=1) {
    const float scale=height/600.f*fit;
    return {width*.5f+(cell.x-400)*scale,height-(600-cell.y)*scale,cell.w*scale,cell.h*scale};
}
inline bool contains(Rect rect,float x,float y) {return x>=rect.x && y>=rect.y && x<rect.x+rect.w && y<rect.y+rect.h;}
struct Panel {
    bool present=false,party=false;
    float health=0,stamina=0;
    std::array<int,6> state{};
    std::array<float,6> fraction{};
    std::array<bool,6> lost{};
};
inline Panel panel(const unitview::Record* view,Context context) {
    Panel result;if(!valid(context) || !view || !unitview::canInspect(*view,context.epoch) || !view->alive)return result;
    result.present=true;result.party=view->party;result.health=unitview::fraction(view->health,view->maxHealth);result.stamina=unitview::fraction(view->stamina,view->maxStamina);
    if(view->hasBody)for(size_t i=0;i<6;++i){result.state[i]=view->body[i].state;result.lost[i]=view->body[i].state==1;result.fraction[i]=unitview::fraction(view->body[i].current,view->body[i].maximum);}
    return result;
}
inline bool knownSpell(const unitview::Record& view,const std::string& spell) {
    return std::any_of(view.spells.begin(),view.spells.end(),[&](const unitview::KnownSpell& value){return value.code==spell && value.usable;});
}
class Selection {
    Context context_;
    std::vector<uint64_t> selected_;
    uint64_t inspected_=0,followed_=0,caster_=0;
    std::string spell_;
public:
    void prepare(Context context) {
        if(context.epoch!=context_.epoch || context.player!=context_.player || !valid(context)){
            selected_.clear();inspected_=followed_=caster_=0;spell_.clear();}
        context_=context;
    }
    Context context()const{return context_;}
    const std::vector<uint64_t>& selected()const{return selected_;}
    uint64_t inspected()const{return inspected_;}
    uint64_t followed()const{return followed_;}
    const std::string& pendingSpell()const{return spell_;}
    uint64_t caster()const{return caster_;}
    void cancel(){spell_.clear();caster_=0;}
    void stopFollowing(){followed_=0;}
    void clearInspect(){inspected_=0;}  // UnitPanel.examine = null (B, D-pad down with no target)
    template<class Reader> void refresh(Reader read) {
        selected_.erase(std::remove_if(selected_.begin(),selected_.end(),[&](uint64_t id){
            const auto value=read(id);return !valid(context_) || !value || !unitview::canSelectOwned(*value,context_.player,context_.epoch);
        }),selected_.end());
        const auto caster=read(caster_);
        if(!caster || std::find(selected_.begin(),selected_.end(),caster_)==selected_.end() ||
            !unitview::canRequest(*caster,context_.player,context_.epoch,unitview::Action::Cast) || !knownSpell(*caster,spell_))cancel();
        for(auto target:{&inspected_,&followed_})if(*target){const auto value=read(*target);if(!value || !unitview::canInspect(*value,context_.epoch) || !value->alive)*target=0;}
    }
    bool select(const unitview::Record& view,bool extend=false) {
        if(!valid(context_) || !unitview::canSelectOwned(view,context_.player,context_.epoch))return false;
        if(!extend)selected_.clear();
        auto found=std::find(selected_.begin(),selected_.end(),view.identity.entity);
        if(found==selected_.end())selected_.push_back(view.identity.entity);else if(extend)selected_.erase(found);
        return true;
    }
    template<class Reader> void selectFrame(const std::vector<uint64_t>& inside,bool add,Reader read) {
        std::vector<uint64_t> eligible;
        if(valid(context_))for(auto id:inside)if(const auto* view=read(id);view && unitview::canSelectOwned(*view,context_.player,context_.epoch))eligible.push_back(id);
        selected_=controls::frameSelection(selected_,eligible,add);
    }
    bool inspect(const unitview::Record& view) {
        if(!valid(context_) || !unitview::canInspect(view,context_.epoch) || !view.alive)return false;
        inspected_=view.identity.entity;return true;
    }
    bool follow(const unitview::Record& view) {
        if(!valid(context_) || !unitview::canInspect(view,context_.epoch) || !view.alive)return false;
        followed_=view.identity.entity;return true;
    }
    bool arm(const unitview::Record& view,const std::string& spell) {
        if(!valid(context_) || selected_.empty() || selected_[0]!=view.identity.entity ||
            !unitview::canRequest(view,context_.player,context_.epoch,unitview::Action::Cast) || !knownSpell(view,spell))return false;
        if(caster_==view.identity.entity && spell_==spell){cancel();return true;}
        caster_=view.identity.entity;spell_=spell;return true;
    }
    std::optional<coop::Command> request(const unitview::Record& actor,coop::Action action,
        const unitview::Record* target=nullptr,double x=0,double y=0,bool run=false,int aim=-1,bool inPlace=false)const {
        if(!valid(context_) || selected_.empty() || std::find(selected_.begin(),selected_.end(),actor.identity.entity)==selected_.end())return {};
        if(!unitview::canSelectOwned(actor,context_.player,context_.epoch) || !std::isfinite(x) || !std::isfinite(y))return {};
        // The host's script block exempts Follow for every living, owned follower.
        if(!coop::isFollow(action)) {
            unitview::Action availability;
            switch(action) {
            case coop::Action::Move: case coop::Action::Swarm: availability=unitview::Action::Move; break;
            case coop::Action::Stop: availability=unitview::Action::Stop; break;
            case coop::Action::Attack: availability=unitview::Action::Attack; break;
            case coop::Action::Cast: availability=unitview::Action::Cast; break;
            default: return {};
            }
            if(!(actor.enabledActions & unitview::bit(availability)))return {};
        }
        if(target && (!unitview::canInspect(*target,context_.epoch) || !target->alive))return {};
        if((action==coop::Action::Attack || coop::isFollow(action)) && (!target || (target->identity.entity==actor.identity.entity && action!=coop::Action::Follow)))return {};
        if(action==coop::Action::Cast && (caster_!=actor.identity.entity || spell_.empty() || !knownSpell(actor,spell_)))return {};
        coop::Command result;result.action=action;result.actor=actor.identity.entity;result.target=target?target->identity.entity:0;
        result.x=x;result.y=y;result.run=run;result.aim=aim;result.inPlace=inPlace;
        if(action==coop::Action::Cast)result.spell=spell_;
        return result;
    }
};
}
