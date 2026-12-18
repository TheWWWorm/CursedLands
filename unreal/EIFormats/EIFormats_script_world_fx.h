#pragma once
#include "EIScript.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <string>
#include <vector>

// Session._track("fxcmd") / CampaignState zone.fx: persistent COMMANDS,
// not emitter ages or current particle positions. Source local zone replay
// starts the source and reapplies its size/move/attach commands immediately.
namespace ei::scriptworldfx {
struct Command {std::string name;std::vector<script::Value> args;int32_t id=0;
 // Sampled progress is not part of command identity. Only a new replay consumes it.
 int32_t left=-1;
 float x=0,y=0,z=0;
};
inline bool particleInput(const std::string& name){
 return name=="SetParticleInput"||name=="FireParticleEvent";
}
inline char family(const std::string& name) {
 if(name=="CreateUnitViewOverride"||name=="DeleteUnitViewOverride")return 'v';
 if(name=="CreateWorldWind"||name=="DeleteWorldWind")return 'w';
 if(name=="CreateFXSource"||name=="CreateRandomizedFXSource"||name=="DeleteFXSource")return 's';
 if(particleInput(name)||name=="CreateParticleSource"||name=="SetParticleSourceSize"||name=="MoveParticleSource"||name=="DeleteParticleSource"||name=="AttachParticles"||name=="AttachParticleSource")return 'p';
 if(name=="CreatePointLight"||name=="MovePointLight"||name=="DeletePointLight")return 'l';
 if(name=="CreateLightning"||name=="CreateLuaLightning"||name=="DeleteLightning")return 'b';
 return 0; // one shots/run points, gameplay spells are not replayed
}
// Actual host minimum arities. Extra arguments remain intact (native >=N contracts).
inline size_t requiredArgs(const std::string& name) {
 if(name=="CreateWorldWind")return 5;
 if(name=="CreateFXSource")return 7;
 if(name=="CreateRandomizedFXSource")return 10;
 if(name=="CreatePointLight"||name=="CreateLightning"||name=="CreateLuaLightning")return 8;
 if(name=="CreateParticleSource")return 6;
 if(particleInput(name))return 3; // event args include the absolute count
 if(name=="MovePointLight")return 4;
 if(name=="MoveParticleSource")return 5;
 if(name=="SetParticleSourceSize"||name=="AttachParticles"||name=="AttachParticleSource")return 2;
 return family(name)?1:0;
}
inline bool finiteNumber(const script::Value& arg) {
 // VM::num accepts numeric strings via strtof; do not reject source-valid scripts.
 return arg.kind==script::Value::Num?std::isfinite(arg.num):arg.kind==script::Value::Str&&std::isfinite(std::strtof(arg.str.c_str(),nullptr));
}
// Replayable handles are native int32 keys, unlike int64 attachment objects.
// Compare in double BEFORE any integer cast: float(INT32_MAX) is 2^31, and
// float(16777217) is 16777216. Projection equality alone cannot prove identity.
inline bool handleId(const Command& command) {
 if(command.args.empty()||command.args[0].kind!=script::Value::Num)return false;
 const double number=command.args[0].num;
 if(!std::isfinite(number)||number<double(std::numeric_limits<int32_t>::min())||number>double(std::numeric_limits<int32_t>::max()))return false;
 // Automatic sounds retain their exact int32 metadata ID. They are not
 // locally host-replayed; their float argument is its canonical projection.
 if(family(command.name)=='s')return command.args[0].num==float(command.id);
 return number==double(command.id);
}
inline bool finite(const Command& command) {
 const size_t required=requiredArgs(command.name);
 if(!required||command.args.size()<required)return false;
 for(const auto& arg:command.args)if(arg.kind==script::Value::Num&&!std::isfinite(arg.num))return false;
 if(!handleId(command))return false;
 if(command.left < -1)return false;
 if(command.left>=0 && ((command.name!="MovePointLight"&&command.name!="MoveParticleSource")||
    command.args.size()<5||!std::isfinite(command.x)||!std::isfinite(command.y)||!std::isfinite(command.z)))return false;
 if(family(command.name)=='v')return command.id==0&&command.args.size()==1;
 if(family(command.name)=='w'){
  // One per zone, independent of all allocated source handles.
  if(command.id!=0||command.args.size()!=required)return false;
  for(const auto& arg:command.args)if(arg.kind!=script::Value::Num)return false;
  return required==1||(command.args[4].num>=0&&command.args[4].num<=1);
 }
 if(particleInput(command.name)){
  const auto& a=command.args;
  if(a[1].kind!=script::Value::Str||a[1].str.empty()||a[1].str.size()>128)return false;
  for(size_t i=2;i<a.size();++i)if(a[i].kind!=script::Value::Num)return false;
  if(command.name=="SetParticleInput")return a.size()==3||a.size()==5;
  return a.size()==3&&a[2].num>=1&&a[2].num<=16777216&&std::floor(a[2].num)==a[2].num;
 }
 const bool attached=command.name=="AttachParticles"||command.name=="AttachParticleSource";
 for(size_t i=1;i<required;++i){
  const auto& arg=command.args[i];
  if(attached){if(arg.kind!=script::Value::Obj&&arg.kind!=script::Value::Null)return false;}
  else if((command.name=="CreateParticleSource"&&i==5)||(command.name=="CreateFXSource"&&i==6)||(command.name=="CreateRandomizedFXSource"&&i==9)){if(arg.kind!=script::Value::Str)return false;}
  else if(!finiteNumber(arg))return false;
 }
 return true;
}
struct Source {char family=0;int32_t id=0;std::vector<Command> commands;};
class Journal {
 std::vector<Source> sources_;
public:
 const std::vector<Source>& sources()const{return sources_;}
 bool track(Command command) {
  if(!finite(command))return false;
  const char type=family(command.name);const auto same=[&](const Source& source){return source.family==type&&source.id==command.id;};
  auto source=std::find_if(sources_.begin(),sources_.end(),same);
  if(command.name.rfind("Delete",0)==0){if(source!=sources_.end())sources_.erase(source);return true;}
  if(command.name.rfind("Create",0)==0){
   if(command.name=="CreateLuaLightning"&&source!=sources_.end()){
    source->commands.push_back(std::move(command));return true;
   }
   if(source!=sources_.end())sources_.erase(source); // recreate goes LAST, drops old modifiers
   // New emitters need the current wind even in their initial callbacks.
   if(type=='w')sources_.insert(sources_.begin(),Source{type,command.id,{std::move(command)}});
   else sources_.push_back({type,command.id,{std::move(command)}});
   return true;
  }
  if(source!=sources_.end()){
   auto& list=source->commands;
   list.erase(std::remove_if(list.begin()+1,list.end(),[&](const Command& old){return supersedes(command,old,list);}),list.end());
   list.push_back(std::move(command));
  }
  return true; // missing source modifier is ignored, never becomes a source
 }
 // AUD-ecd7457: a modifier that sets what an earlier one set drops it, so a long-lived source keeps one of each instead
 // of every update (10,000 moves were 10,001 commands to save and replay). A light's move and a source's size are
 // absolute; a source's move replaces the live step and tick count (game.exe 0x4bdbb0 writes them in place) and a
 // replay applies the moves with no tick between them, so only the last counts, unless an attachment came between
 // (a move then starts from the carrier offset, not the point).
 static bool supersedes(const Command& next,const Command& old,const std::vector<Command>& list){
  if(next.name!=old.name)return false;
  if(particleInput(next.name))return next.args[1].str==old.args[1].str;
  if(next.name=="MovePointLight"||next.name=="SetParticleSourceSize")return true;
  if(next.name!="MoveParticleSource")return false;
  for(auto later=list.begin()+(&old-list.data())+1;later!=list.end();++later)
   if(later->name=="AttachParticles"||later->name=="AttachParticleSource")return false;
  return true;
 }
 std::vector<Command> commands()const {
  std::vector<Command> out;for(const auto& source:sources_)out.insert(out.end(),source.commands.begin(),source.commands.end());return out;
 }
 bool restore(const std::vector<Command>& commands) {
  Journal next;
  for(const auto& command:commands)if(!next.track(command))return false;
  sources_=std::move(next.sources_);return true;
 }
 void clear(){sources_.clear();}
};
// vm.gd _restore takes the lower allocator: new IDs never replace an older
// source when a live allocator has already moved farther than the snapshot.
inline int32_t restoredAuto(int32_t current,int32_t saved){return std::min({current,saved,int32_t(-1)});}
inline bool validAuto(int32_t next){return next<0;}
// INT32_MIN is an exhausted native allocator. Never decrement it (signed overflow).
inline bool canAllocate(int32_t next){return validAuto(next)&&next>std::numeric_limits<int32_t>::min();}
struct PreparedRestore {Journal journal;int32_t next=-1;};
inline bool prepareRestore(int32_t current,int32_t saved,const std::vector<Command>& commands,PreparedRestore& output){
 if(!validAuto(current)||!validAuto(saved))return false;
 PreparedRestore candidate;
 if(!candidate.journal.restore(commands))return false;
 candidate.next=restoredAuto(current,saved);
 output=std::move(candidate);return true; // allocator+journal commit together only after ALL validation
}
// A save's copy of a moving light or particle source (AUD-6b7d526; the original keeps the move's progress on the live
// source): the creation command takes the point the source has reached, the moves made are dropped and the last one
// keeps only the ticks it has left, so a load goes on from where the source was instead of starting the move again
// at its creation point. A source that was never moved or is attached (it moves its carrier offset) stays as it is.
inline bool settleMotion(std::vector<Command>& commands,float x,float y,float z,int ticksLeft){
 if(commands.empty()||commands[0].args.size()<4)return false;
 const bool light=commands[0].name=="CreatePointLight";
 if(!light&&commands[0].name!="CreateParticleSource")return false;
 const char* motion=light?"MovePointLight":"MoveParticleSource";
 int last=-1;
 for(size_t i=0;i<commands.size();++i){
  if(commands[i].name=="AttachParticles"||commands[i].name=="AttachParticleSource")return false;
  if(commands[i].name==motion)last=int(i);
 }
 if(last<0)return false;
 Command move=commands[size_t(last)];
 if(move.args.size()<5)return false;
 move.args[4]=script::Value::number(float(ticksLeft));
 commands[0].args[1]=script::Value::number(x);commands[0].args[2]=script::Value::number(y);commands[0].args[3]=script::Value::number(z);
 std::vector<Command> out;
 for(size_t i=0;i<commands.size();++i){
  if(commands[i].name!=motion)out.push_back(std::move(commands[i]));
  else if(int(i)==last&&(ticksLeft>0||(move.args.size()>5&&move.args[5].num!=0)))out.push_back(move);
 }
 commands=std::move(out);return true;
}
// AUD-78ae33b: a load replays every kept source, the script's sound loops too. game.exe keeps a CreateFXSource loop
// as a class 0x48 world object in the script's list (0x4bd310); the script save writes the object's id with the
// loop's record (0x4c0f90, 0x4b1c50) and the load takes the restored object back by that id (0x4b1b40), so the loop
// plays on after a reload. Godot dropped it (session.gd _replay_local), which is not the original's behaviour.
inline bool localReplay(const Command& command){return family(command.name)!=0;}
inline bool sameCommand(const Command& a,const Command& b){
 if(a.name!=b.name||a.id!=b.id||a.args.size()!=b.args.size())return false;
 for(size_t i=0;i<a.args.size();++i){const auto& x=a.args[i];const auto& y=b.args[i];
  if(x.kind!=y.kind||x.num!=y.num||x.str!=y.str||x.obj!=y.obj)return false;}
 return true;
}
inline Command deleteOf(const Source& s){
 Command c;c.id=s.id;c.args={script::Value::number(float(s.id))};
 c.name=s.family=='v'?"DeleteUnitViewOverride":s.family=='w'?"DeleteWorldWind":s.family=='s'?"DeleteFXSource":s.family=='p'?"DeleteParticleSource":s.family=='l'?"DeletePointLight":"DeleteLightning";
 return c;
}
// A co-op guest's way from the journal it shows to the host's (session.gd's fxcmd replay): a source gone is
// deleted; a source whose shown commands lead the wanted ones gets only the new modifiers; any other changed
// source is deleted and replayed whole (a Create replaces by id, so it starts again as the host's did).
inline std::vector<Command> replicaSteps(const Journal& shown,const Journal& wanted){
 std::vector<Command> out;
 const auto find=[](const Journal& j,const Source& s){return std::find_if(j.sources().begin(),j.sources().end(),
  [&](const Source& o){return o.family==s.family&&o.id==s.id;});};
 for(const auto& old:shown.sources())if(find(wanted,old)==wanted.sources().end())out.push_back(deleteOf(old));
 for(const auto& next:wanted.sources()){
  size_t from=0;const auto old=find(shown,next);
  if(old!=shown.sources().end()){
   // The fewest of the wanted modifiers that take the shown source to the wanted one (a new modifier may have
   // dropped one it supersedes, AUD-ecd7457, so the shown commands need not lead the wanted ones).
   from=0;
   // A bolt group can only grow by appending, or be replaced as a whole.
   if(next.family=='b'){
    if(old->commands.size()<=next.commands.size()&&std::equal(old->commands.begin(),old->commands.end(),next.commands.begin(),sameCommand))
     from=old->commands.size();
   }else for(size_t tail=next.commands.size();tail>=1&&!from;--tail){
    Journal step;
    if(!step.restore(old->commands))break;
    for(size_t i=tail;i<next.commands.size();++i)step.track(next.commands[i]);
    const auto& got=step.sources();
    if(got.size()==1&&got[0].commands.size()==next.commands.size()
     &&std::equal(got[0].commands.begin(),got[0].commands.end(),next.commands.begin(),sameCommand))from=tail;
   }
   if(!from)out.push_back(deleteOf(*old));
  }
  out.insert(out.end(),next.commands.begin()+std::ptrdiff_t(from),next.commands.end());
 }
 return out;
}
} // namespace ei::scriptworldfx
