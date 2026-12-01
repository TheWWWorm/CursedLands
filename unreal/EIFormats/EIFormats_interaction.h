#pragma once
#include <cmath>
#include <limits>
namespace ei::controls {
// Godot DirectControl interaction order. Queries are lazy: nearby loot and exit
// scans must not run when a crosshair/nearby object already resolves the action.
enum class Interaction { None, Unit, Lever, NearbyLever, NearbyLoot, Exit };
enum class ExitInteraction { Refuse, Arm, Approach };
inline ExitInteraction exitInteraction(int requested,int openTarget,int current) {
    if(requested<0 || requested!=openTarget)return ExitInteraction::Refuse;
    return current==requested?ExitInteraction::Arm:ExitInteraction::Approach;
}
template<class Query>
Interaction interactionTarget(bool nearby,bool hasUnit,double unitDistance,bool unitUsable,Query&& query) {
    const bool hasNearbyLever=nearby && query(Interaction::NearbyLever);
    if(hasNearbyLever && (!hasUnit || unitDistance>4.0))return Interaction::NearbyLever;
    if(hasUnit && unitUsable)return Interaction::Unit;
    if(query(Interaction::Lever))return Interaction::Lever;
    if(hasNearbyLever)return Interaction::NearbyLever;
    if(nearby && query(Interaction::NearbyLoot))return Interaction::NearbyLoot;
    return query(Interaction::Exit)?Interaction::Exit:Interaction::None;
}
// Distances are metres; forwardDot is the planar offset dot unit heading.
inline double nearbyLeverScore(double distance,double forwardDot,double cameraDot,
                               double height,double occludedDistance) {
    if(!std::isfinite(distance) || !std::isfinite(forwardDot) || !std::isfinite(cameraDot)
       || !std::isfinite(height) || !std::isfinite(occludedDistance) || distance<0
       || distance>4 || forwardDot<distance*.5 || cameraDot<=0 || std::abs(height)>2
       || occludedDistance>.65)return std::numeric_limits<double>::infinity();
    return distance+(1-(distance>0?forwardDot/distance:0))*2;
}
inline bool nearbyLoot(double distanceSquared,double height,double sceneFraction) {
    return std::isfinite(distanceSquared) && std::isfinite(height) && std::isfinite(sceneFraction)
        && distanceSquared>=0 && distanceSquared<=9 && std::abs(height)<=1.5 && sceneFraction>=1;
}
}
