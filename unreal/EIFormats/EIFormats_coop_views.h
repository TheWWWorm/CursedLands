#pragma once
#include "EIFormats_unit_view.h"
#include <optional>

namespace ei::coopview {
constexpr uint32_t Protocol=3;
constexpr const char* Rules="native-coop-views-v3-hud-scale1-ground2-target1-body1-level1-sight1-feedback1-exit1;move-stop-attack-cast;campaign-coop;authoritative;zone1;max2";
// Both the original co-op mode and the campaign session carry the same packed motion row.
constexpr const char* MotionRules=";direct-look1;formation-follow1;direct-gait1;group-move1;cast-stage1";
struct Metadata {
    uint64_t entity=0,epoch=0,version=0;
    unitview::HumanOwner owner=-1;
    unitview::Name name;
    bool party=false,hasBody=false;
    uint8_t enabledActions=0;
    uint8_t targetTraits=0;
    unitview::HumanOwner bodyOwner=-1;  // an LMP body's player (AUD-2f31b03)
    int32_t level=0;  // Game.unit_level (PAR-740417a)
    float sight=0;    // a party unit's sight reach in metres, the footprint reveal's eyes (CL-660)
    float maxHealth=0,maxStamina=0,radius=0;
    bool hasPanelScale=false;
    float infoScale=1,altitude=0;
    unitview::GroundStyle ground;
    float weaponRange=0,weaponReach=0;
    bool ranged=false;
    std::array<unitview::Part,6> body{}; // maximum/type/lethal/sever; current/state arrive with motion
    std::vector<unitview::KnownSpell> spells;
    std::vector<std::string> belt;
    unitview::Appearance appearance;
};
struct Motion {
    uint64_t entity=0,epoch=0,serial=0,metadata=0;
    std::array<double,3> feet{};
    float yaw=0,health=0,stamina=0;
    uint8_t stance=0;
    unitview::CastStage castStage=unitview::CastStage::Idle;
    bool alive=false,visible=false,hasBody=false;
    bool run=false,aggressive=true;
    bool attackReady=false;
    uint32_t directContacts=0;
    std::array<float,6> bodyHealth{};
    std::array<int,6> bodyState{};
};
inline bool valid(const Motion& motion) {
    if(!motion.entity || !motion.epoch || !motion.serial || !motion.metadata ||
       !std::isfinite(motion.yaw) || !std::isfinite(motion.health) || !std::isfinite(motion.stamina) ||
       motion.stance>2 || !unitview::valid(motion.castStage) || motion.health<0 || motion.stamina<0)return false;
    for(double coordinate:motion.feet)if(!std::isfinite(coordinate))return false;
    if(motion.hasBody)for(size_t i=0;i<motion.bodyHealth.size();++i)
        if(!std::isfinite(motion.bodyHealth[i]) || motion.bodyState[i]<0 || motion.bodyState[i]>3)return false;
    return true;
}
inline bool bounded(const std::vector<std::string>& values,size_t count,size_t bytes) {
    if(values.size()>count)return false;
    for(const auto& value:values)if(value.size()>bytes)return false;
    return true;
}
inline bool valid(const Metadata& meta) {
    if(!meta.entity || !meta.epoch || !meta.version || meta.owner < -1 ||
       unsigned(meta.name.kind)>unsigned(unitview::NameKind::Literal) || meta.name.value.size()>1024 ||
       !std::isfinite(meta.maxHealth) || meta.maxHealth<=0 || !std::isfinite(meta.maxStamina) || meta.maxStamina<0 ||
       !std::isfinite(meta.radius) || meta.radius<0 || meta.enabledActions>15 || meta.targetTraits>3 || meta.bodyOwner < -1 || meta.level < 0 || !std::isfinite(meta.sight) || meta.sight < 0 || meta.spells.size()>8 ||
       !std::isfinite(meta.weaponRange) || !std::isfinite(meta.weaponReach) || !unitview::valid(meta.ground) || !bounded(meta.belt,8,128))return false;
    for(const auto& spell:meta.spells)if(spell.code.empty() || spell.code.size()>128)return false;
    if(meta.hasPanelScale && (!std::isfinite(meta.infoScale) || meta.infoScale<=0 || !std::isfinite(meta.altitude)))return false;
    const auto& look=meta.appearance;
    for(const auto* value:{&look.prototype,&look.model,&look.texture,&look.portraitModel,&look.portraitTexture,&look.voice})
        if(value->size()>256)return false;
    if(!bounded(look.parts,64,256) || !bounded(look.armors,16,256) || !bounded(look.weapons,16,256))return false;
    if(look.skin<-2 || look.skin>99)return false;  // gear::PlainSkin .. a redress skin index (GitHub #311)
    for(float value:look.complexion)if(!std::isfinite(value))return false;
    for(float value:look.portraitComplexion)if(!std::isfinite(value))return false;
    if(meta.hasBody)for(const auto& part:meta.body)
        if(!std::isfinite(part.maximum) || part.maximum<0 || !std::isfinite(part.lethal) || part.type < -1 || part.type>3)return false;
    return true;
}
enum class Decision { Accepted, QueuedFutureMetadata, NotReady, WrongWorld, StaleMotion, StaleMetadata, Invalid };
// One entity's non-owning UI state. Metadata versions and motion serials are
// independent streams. A late reliable metadata update cannot be rejected just
// because an unrelated unreliable pose arrived later. Only one future pose is
// retained; receiving it never consumes a serial or rolls presentation forward.
class Stream {
    uint64_t epoch_=0,entity_=0,metadata_=0,motion_=0,published_=0;
    bool ready_=false;
    unitview::Record value_;
    std::optional<Motion> future_;
    void staticFields(Metadata value) {
        value_.identity.owner=value.owner;value_.name=std::move(value.name);
        value_.party=value.party;value_.hasBody=value.hasBody;value_.enabledActions=value.enabledActions;value_.targetTraits=value.targetTraits;
        value_.bodyOwner=value.bodyOwner;value_.level=value.level;value_.sight=value.sight;
        value_.maxHealth=value.maxHealth;value_.maxStamina=value.maxStamina;value_.radius=value.radius;
        value_.ground=value.ground;
        value_.combat.range=value.weaponRange;value_.combat.reach=value.weaponReach;value_.combat.ranged=value.ranged;
        value_.hasPanelScale=value.hasPanelScale;value_.infoScale=value.infoScale;value_.altitude=value.altitude;
        for(size_t i=0;i<value_.body.size();++i) {
            value_.body[i].maximum=value.body[i].maximum;value_.body[i].lethal=value.body[i].lethal;
            value_.body[i].type=value.body[i].type;value_.body[i].sever=value.body[i].sever;
        }
        value_.spells=std::move(value.spells);value_.belt=std::move(value.belt);value_.appearance=std::move(value.appearance);
    }
    void dynamicFields(const Motion& value) {
        value_.feet=value.feet;value_.yaw=value.yaw;value_.health=value.health;value_.stamina=value.stamina;
        value_.castStage=value.castStage;
        value_.stance=value.stance;value_.combat.ready=value.attackReady;value_.combat.contacts=value.directContacts;
        value_.alive=value.alive;value_.visible=value.visible;value_.run=value.run;value_.aggressive=value.aggressive;
        if(value.hasBody)for(size_t i=0;i<value_.body.size();++i){value_.body[i].current=value.bodyHealth[i];value_.body[i].state=value.bodyState[i];}
        motion_=value.serial;
    }
    void publish(){value_.identity={entity_,epoch_,++published_,value_.identity.owner};}
public:
    bool prepare(uint64_t epoch) {
        if(!epoch || epoch<=epoch_)return false;
        epoch_=epoch;entity_=metadata_=motion_=published_=0;ready_=false;future_.reset();return true;
    }
    bool baseline(Metadata meta,const Motion& motion) {
        if(ready_ || meta.epoch!=epoch_ || !valid(meta) || !valid(motion) || meta.entity!=motion.entity ||
           meta.epoch!=motion.epoch || meta.version!=motion.metadata || meta.hasBody!=motion.hasBody)return false;
        entity_=meta.entity;metadata_=meta.version;staticFields(std::move(meta));dynamicFields(motion);publish();ready_=true;return true;
    }
    Decision metadata(Metadata meta) {
        if(!ready_)return Decision::NotReady;
        if(!valid(meta))return Decision::Invalid;
        if(meta.epoch!=epoch_ || meta.entity!=entity_)return Decision::WrongWorld;
        if(meta.version<=metadata_)return Decision::StaleMetadata;
        metadata_=meta.version;staticFields(std::move(meta));
        if(future_ && future_->metadata==metadata_ && future_->serial>motion_ && future_->hasBody==value_.hasBody)dynamicFields(*future_);
        if(future_ && (future_->metadata<=metadata_ || future_->serial<=motion_))future_.reset();
        publish();return Decision::Accepted;
    }
    Decision motion(const Motion& value) {
        if(!ready_)return Decision::NotReady;
        if(!valid(value))return Decision::Invalid;
        if(value.epoch!=epoch_ || value.entity!=entity_)return Decision::WrongWorld;
        if(value.serial<=motion_)return Decision::StaleMotion;
        if(value.metadata<metadata_)return Decision::StaleMetadata;
        if(value.metadata>metadata_) {
            if(!future_ || value.serial>future_->serial)future_=value;
            return Decision::QueuedFutureMetadata;
        }
        if(value.hasBody!=value_.hasBody)return Decision::Invalid;
        dynamicFields(value);if(future_ && future_->serial<=motion_)future_.reset();publish();return Decision::Accepted;
    }
    const unitview::Record* read()const{return ready_?&value_:nullptr;}
    // Reading by a roster key requires the same world and actor as the motion stream.
    const unitview::Record* read(uint64_t epoch,uint64_t entity)const{
        return epoch==epoch_ && entity==entity_ ? read() : nullptr;
    }
    uint64_t metadataVersion()const{return metadata_;}
    uint64_t motionSerial()const{return motion_;}
    size_t pending()const{return future_?1:0;}
};
} // namespace ei::coopview
