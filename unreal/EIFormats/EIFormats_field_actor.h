#pragma once
#include "EIFormats_coopguest.h"
namespace ei::coopguest {
// Field interactions carry the same acting entity as steering and combat.
// Camp commands retain their separate character selection policy.
inline bool fieldActorOrder(Order kind) {
    return kind==Order::Click || kind==Order::Lever || kind==Order::Steal || kind==Order::Belt || kind==Order::Weapon;
}
// Group orders can outlive a member. Never treat an ownership failure as a casualty.
enum class FieldActor { Invalid, Fallen, Living };
inline FieldActor fieldActor(int64_t requested,int64_t primary,int64_t followerOwner,
                             int64_t owner,bool alive,bool party) {
    if(requested<=0 || primary<=0 || owner<=0 || !party || (requested!=primary && followerOwner!=owner))
        return FieldActor::Invalid;
    return alive ? FieldActor::Living : FieldActor::Fallen;
}
inline bool fieldActorAllowed(int64_t requested,int64_t primary,int64_t followerOwner,
                              int64_t owner,bool alive,bool party) {
    return fieldActor(requested,primary,followerOwner,owner,alive,party)==FieldActor::Living;
}
}
