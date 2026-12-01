#pragma once
// Godot CatacombLift.apply / moved_position: an instance-local authored layout
// adaptation, leaving the original script and installed asset bytes unchanged.
#include "EIFormats.h"
#include <map>

namespace ei::catacomb {
struct Move {Vec3 before,after;};
using Relocations=std::map<int64_t,Move>;
Relocations apply(bool astral,const std::string& mapName,const std::string& mobName,Mob& mob,const Terrain& terrain);
// Source-gated remake recall exception. No gameplay numeric/save changes.
bool recallSource(bool astral,const std::string& zone,const std::string& map,const std::string& mob,
 const std::string& rawScript,const std::string& canonicalProgram,const std::string& liftTemplate);
bool recallAvailable(bool recognized,bool hasOriginalThreads,bool initialCallActive,int upState,int downState,float liftZ);
bool recallUsable(const play::Lever& lever,bool recallSwitch,bool available);
void consumeUse(play::Lever& lever,bool recallSwitch);
Vec3 movedPosition(const Relocations& relocated,int64_t nid,const Vec3& position);
}
