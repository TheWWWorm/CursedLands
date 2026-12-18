#include "../EIFormats_script_world_fx.h"
#include "ei_test.h"
namespace {
ei::scriptworldfx::Command ScriptWorldFxCommand(const char* name,int32_t id,float x=0) {
 using V=ei::script::Value;const auto number=[](float n){return V::number(n);};
 ei::scriptworldfx::Command out{name,{number(float(id))},id};
 const std::string key=name;
 // Independent actual FEIScriptHost argument shapes; do not size fixtures
 // from requiredArgs(), which would hide an incorrect production arity.
 if(key=="CreateParticleSource")out.args={number(float(id)),number(x),number(2),number(3),number(1),V::string("campfire")};
 else if(key=="CreateFXSource")out.args={number(float(id)),number(x),number(2),number(3),number(10),number(50),V::string("sample.wav")};
 else if(key=="CreatePointLight"||key=="CreateLightning")out.args={number(float(id)),number(x),number(2),number(3),number(4),number(5),number(6),number(7)};
 else if(key=="MovePointLight")out.args={number(float(id)),number(x),number(2),number(3)};
 else if(key=="MoveParticleSource")out.args={number(float(id)),number(x),number(2),number(3),number(8)};
 else if(key=="SetParticleSourceSize")out.args.push_back(number(x));
 else if(key=="AttachParticles"||key=="AttachParticleSource")out.args.push_back(V());
 return out;
}
}
EI_TEST_CASE(testScriptUnitViewOverride,"the draw override is a single zone setting independent of source handles") {
 using namespace ei::scriptworldfx;
 Journal host,guest;
 CHECK(host.track(ScriptWorldFxCommand("CreatePointLight",0)));
 guest=host;
 CHECK(!host.track(ScriptWorldFxCommand("CreateUnitViewOverride",1)));
 CHECK(host.track(ScriptWorldFxCommand("CreateUnitViewOverride",0)));
 CHECK(host.track(ScriptWorldFxCommand("CreateUnitViewOverride",0)));
 auto steps=replicaSteps(guest,host);
 CHECK(steps.size()==1&&steps[0].name=="CreateUnitViewOverride");
 CHECK(guest.track(steps[0])&&replicaSteps(guest,host).empty());
 CHECK(host.track(ScriptWorldFxCommand("DeleteUnitViewOverride",0)));
 steps=replicaSteps(guest,host);
 CHECK(steps.size()==1&&steps[0].name=="DeleteUnitViewOverride");
 CHECK(guest.track(steps[0])&&guest.sources().size()==1&&guest.sources()[0].family=='l');
}

EI_TEST_CASE(testScriptWind,"wind is a validated zone snapshot and does not restart guest sources") {
 using namespace ei::scriptworldfx;
 using V=ei::script::Value;
 Journal host,guest;
 CHECK(host.track(ScriptWorldFxCommand("CreateParticleSource",0)));
 Command wind{"CreateWorldWind",{V::number(0),V::number(-2),V::number(1),V::number(3),V::number(.5f)},0};
 CHECK(host.track(wind));
 CHECK(host.commands().size()==2&&sameCommand(host.commands().front(),wind));
 CHECK(guest.restore(host.commands()));
 CHECK(replicaSteps(guest,host).empty());
 wind.args[4]=V::number(0);
 CHECK(host.track(wind));
 auto steps=replicaSteps(guest,host);
 CHECK(steps.size()==2&&steps.front().name=="DeleteWorldWind"&&sameCommand(steps.back(),wind));
 for(const auto& step:steps)CHECK(guest.track(step));
 CHECK(replicaSteps(guest,host).empty());
 CHECK(host.track(steps.front()));
 CHECK(replicaSteps(guest,host).size()==1&&host.commands().size()==1);
 wind.args[4]=V::number(2);
 CHECK(!host.track(wind));
 wind.args[4]=V::string("0");
 CHECK(!host.track(wind));
 wind.args[4]=V::number(1);
 wind.id=1;wind.args[0]=V::number(1);
 CHECK(!host.track(wind));
 wind.id=0;wind.args[0]=V::number(0);
 wind.args.pop_back();
 CHECK(!host.track(wind));
}
EI_TEST_CASE(testScriptParticleInputs,"particle input and event snapshots compact by name without restarting the guest source") {
 using namespace ei::scriptworldfx;
 using V=ei::script::Value;
 Journal host,guest;
 CHECK(host.track(ScriptWorldFxCommand("CreateParticleSource",7)));
 auto value=[](const char* command,const char* key,float n) {
  return Command{command,{V::number(7),V::string(key),V::number(n)},7};
 };
 CHECK(host.track(value("SetParticleInput","gain",1)));
 CHECK(host.track(value("SetParticleInput","mode",1)));
 CHECK(host.track(value("FireParticleEvent","pulse",1)));
 CHECK(guest.restore(host.commands()));
 for(int i=2;i<=100;++i){
  CHECK(host.track(value("SetParticleInput","gain",float(i))));
  CHECK(host.track(value("FireParticleEvent","pulse",float(i))));
 }
 const auto delta=replicaSteps(guest,host);
 CHECK(host.commands().size()==4 && delta.size()==2);
 for(auto c:delta)CHECK(guest.track(c));
 CHECK(replicaSteps(guest,host).empty());
 CHECK(!guest.track(value("FireParticleEvent","pulse",0.5f)));
 auto vector=value("SetParticleInput","point",1);
 vector.args.push_back(V::number(2));
 CHECK(!guest.track(vector));
 vector.args.push_back(V::number(3));
 CHECK(guest.track(vector));
 CHECK(guest.track(ScriptWorldFxCommand("CreateParticleSource",7)) && guest.commands().size()==1);
}

EI_TEST_CASE(testScriptWorldFxFamilies,"script world FX preserve family identity replacement deletion and source order") {
 using namespace ei::scriptworldfx;Journal fx;
 CHECK(fx.track(ScriptWorldFxCommand("CreateParticleSource",7)));
 CHECK(fx.track(ScriptWorldFxCommand("CreatePointLight",7)));
 CHECK(fx.track(ScriptWorldFxCommand("SetParticleSourceSize",7,2)));
 CHECK(fx.track(ScriptWorldFxCommand("CreateFXSource",-1)));
 CHECK(fx.sources().size()==3&&fx.sources()[0].commands.size()==2);
 fx.track(ScriptWorldFxCommand("CreateParticleSource",7,9));
 CHECK(fx.sources().size()==3&&fx.sources()[0].family=='l'&&fx.sources().back().family=='p');
 CHECK(fx.sources().back().commands.size()==1&&fx.sources().back().commands[0].args[1].num==9);
 fx.track(ScriptWorldFxCommand("DeletePointLight",7));
 CHECK(fx.sources().size()==2&&fx.sources()[0].family=='s');
 fx.track(ScriptWorldFxCommand("MoveParticleSource",99));
 CHECK(fx.sources().size()==2);
 CHECK(!fx.track(ScriptWorldFxCommand("CreateFX",3)));
}
EI_TEST_CASE(testScriptWorldFxSave,"script world FX restore ordered owner references without aging moves, and replay the sound loops") {
 using namespace ei::scriptworldfx;Journal before;
 before.track(ScriptWorldFxCommand("CreateParticleSource",11));
 auto attach=ScriptWorldFxCommand("AttachParticleSource",11);attach.args[1]=ei::script::Value::object(INT64_C(4294967303));before.track(attach);
 before.track(ScriptWorldFxCommand("MoveParticleSource",11,42));
 before.track(ScriptWorldFxCommand("CreateLightning",12));
 before.track(ScriptWorldFxCommand("CreateFXSource",-8));
 Journal after;CHECK(after.restore(before.commands()));
 auto saved=after.commands();CHECK(saved.size()==5);
 if(saved.size()==5){
  CHECK(saved[1].args[1].kind==ei::script::Value::Obj&&saved[1].args[1].obj==INT64_C(4294967303));
  CHECK(saved[2].name=="MoveParticleSource"&&saved[2].args[1].num==42);
  CHECK(localReplay(saved.back())&&localReplay(saved.front()));
 }
 CHECK(restoredAuto(-1,-9)==-9&&restoredAuto(-20,-9)==-20&&restoredAuto(-1,9)==-1);
 CHECK(after.restore(saved)&&after.commands().size()==saved.size());
 auto bad=ScriptWorldFxCommand("Kill",11);saved.push_back(bad);
 CHECK(!after.restore(saved)&&after.commands().size()==5);
 bad=ScriptWorldFxCommand("CreateParticleSource",11);bad.args[1].num=NAN;
 CHECK(!after.track(bad)&&after.commands().size()==5);
}
EI_TEST_CASE(testScriptWorldFxAdmission,"script world FX validate actual host shapes and commit allocator only after complete validation") {
 using namespace ei::scriptworldfx;using V=ei::script::Value;
 PreparedRestore active;active.next=-17;active.journal.track(ScriptWorldFxCommand("CreateParticleSource",8,123));
 const auto unchanged=[&]{CHECK(active.next==-17);const auto commands=active.journal.commands();CHECK(commands.size()==1);if(commands.size()==1){CHECK(commands[0].args.size()>1);if(commands[0].args.size()>1)CHECK(commands[0].args[1].num==123);}};
 const std::vector<std::pair<const char*,size_t>> shapes{{"CreateFXSource",7},{"DeleteFXSource",1},{"CreatePointLight",8},{"MovePointLight",4},{"DeletePointLight",1},{"CreateParticleSource",6},{"SetParticleSourceSize",2},{"MoveParticleSource",5},{"DeleteParticleSource",1},{"AttachParticles",2},{"AttachParticleSource",2},{"CreateLightning",8},{"DeleteLightning",1}};
 for(const auto& shape:shapes){
  const auto full=ScriptWorldFxCommand(shape.first,4);CHECK(full.args.size()==shape.second&&finite(full));
  auto extra=full;extra.args.push_back(V::string("ignored extra"));CHECK(finite(extra));
  for(size_t size=0;size<shape.second;++size){auto bad=full;bad.args.resize(size);
   CHECK(!prepareRestore(-17,-500,{bad},active));unchanged(); // invalid shape preserves allocator AND old journal
  }
 }
 auto bad=ScriptWorldFxCommand("CreatePointLight",1);bad.args[2]=V::object(44);
 CHECK(!prepareRestore(-17,-500,{bad},active));unchanged();
 bad=ScriptWorldFxCommand("CreateParticleSource",1);bad.args[5]=V::groupOf({11,12});
 CHECK(!prepareRestore(-17,-500,{bad},active));unchanged();
 bad=ScriptWorldFxCommand("CreateFXSource",1);bad.args[6]=V::number(3);
 CHECK(!prepareRestore(-17,-500,{bad},active));unchanged();
 bad=ScriptWorldFxCommand("MoveParticleSource",1);bad.args[4]=V::string("nan"); // numeric string nan, VM::num -> NaN
 CHECK(!prepareRestore(-17,-500,{bad},active));unchanged();
 bad.args[4]=V::string("2.5");CHECK(finite(bad)); // legitimate numeric string stays supported
 auto nullAttach=ScriptWorldFxCommand("AttachParticles",1);CHECK(finite(nullAttach));
 nullAttach.args[1]=V::object(INT64_C(4294967303));CHECK(finite(nullAttach));
 CHECK(!prepareRestore(-17,0,{},active));unchanged();
 CHECK(!prepareRestore(-17,12,{},active));unchanged();
 CHECK(!prepareRestore(0,-9,{},active));unchanged();
 const int32_t exhausted=std::numeric_limits<int32_t>::min(); // negative exhausted allocator is valid, never decremented
 CHECK(validAuto(exhausted)&&!canAllocate(exhausted)&&canAllocate(exhausted+1));
 CHECK(prepareRestore(-17,exhausted,{ScriptWorldFxCommand("CreatePointLight",1)},active));
 CHECK(active.next==exhausted&&active.journal.commands().size()==1&&active.journal.sources()[0].family=='l');
}

EI_TEST_CASE(testScriptWorldFxHandleRange,"script world FX handles roundtrip int32 without narrowing int64 attachment owners") {
 using namespace ei::scriptworldfx;using V=ei::script::Value;
 PreparedRestore active;active.next=-17;active.journal.track(ScriptWorldFxCommand("CreateParticleSource",8,123));
 const auto unchanged=[&]{CHECK(active.next==-17);const auto commands=active.journal.commands();CHECK(commands.size()==1);if(commands.size()==1){CHECK(commands[0].id==8&&commands[0].args.size()>1);if(commands[0].args.size()>1)CHECK(commands[0].args[1].num==123);}};
 const int32_t maximum=std::numeric_limits<int32_t>::max(),minimum=std::numeric_limits<int32_t>::min();
 for(const char* family:{"CreateParticleSource","CreatePointLight","CreateLightning"}){
  auto narrowed=ScriptWorldFxCommand(family,16777217); // float argument rounds DOWN, metadata must not survive as another handle
  CHECK(narrowed.args[0].num==16777216.0f);
  CHECK(!prepareRestore(-17,-500,{narrowed},active));unchanged();
  auto overflow=ScriptWorldFxCommand(family,maximum); // float argument rounds UP to 2^31 before host int32 cast
  CHECK(double(overflow.args[0].num)>double(maximum));
  CHECK(!prepareRestore(-17,-500,{overflow},active));unchanged();
  auto underflow=ScriptWorldFxCommand(family,minimum);underflow.args[0]=V::number(-2147483904.0f);
  CHECK(!prepareRestore(-17,-500,{underflow},active));unchanged();
  auto objectHandle=ScriptWorldFxCommand(family,0);objectHandle.args[0]=V::object(INT64_C(4294967303));
  CHECK(!prepareRestore(-17,-500,{objectHandle},active));unchanged();
  for(int32_t exact:{minimum,int32_t(-16777216),int32_t(0),int32_t(16777216),int32_t(2147483520)}){
   auto valid=ScriptWorldFxCommand(family,exact);CHECK(handleId(valid)&&finite(valid));
  }
 }
 auto sound=ScriptWorldFxCommand("CreateFXSource",-16777217);
 CHECK(handleId(sound)&&localReplay(sound)); // exact metadata retained; the loop plays on after a load (AUD-78ae33b)
 auto overflowSound=ScriptWorldFxCommand("CreateFXSource",maximum);
 CHECK(!prepareRestore(-17,-500,{overflowSound},active));unchanged();
 auto attach=ScriptWorldFxCommand("AttachParticleSource",8);attach.args[1]=V::object(INT64_C(4294967303));
 CHECK(finite(attach)&&attach.args[1].obj==INT64_C(4294967303));
 attach.args[1]=V();CHECK(finite(attach)); // existing Null attachment no-op
}

EI_TEST_CASE(testScriptWorldFxReplicaSteps,"script world FX replica steps take a guest from its shown journal to the host's") {
 // AUD-5571885: a guest replays only what changed in the host's journal.
 using namespace ei::scriptworldfx;
 const auto names=[](const std::vector<Command>& steps){std::vector<std::string> out;for(const auto& c:steps)out.push_back(c.name);return out;};
 Journal shown,wanted;
 CHECK(wanted.track(ScriptWorldFxCommand("CreatePointLight",4)));
 // (a) a new source: its create.
 auto steps=replicaSteps(shown,wanted);
 CHECK((names(steps)==std::vector<std::string>{"CreatePointLight"}) && steps[0].id==4);
 // (b) the same journal: nothing.
 shown=wanted;
 CHECK(replicaSteps(shown,wanted).empty());
 // (c) a new modifier: only it.
 CHECK(wanted.track(ScriptWorldFxCommand("MovePointLight",4,9)));
 steps=replicaSteps(shown,wanted);
 CHECK((names(steps)==std::vector<std::string>{"MovePointLight"}));
 shown=wanted;
 // (d) the source made again with other arguments: deleted, then created whole.
 CHECK(wanted.track(ScriptWorldFxCommand("CreatePointLight",4,7)));
 steps=replicaSteps(shown,wanted);
 CHECK((names(steps)==std::vector<std::string>{"DeletePointLight","CreatePointLight"}) && steps[0].args.size()==1 && steps[0].args[0].num==4.0f);
 shown=wanted;
 // (e) a source gone: its delete; (f) a sound source deletes with DeleteFXSource, particles and bolts with theirs.
 Journal sounds;
 CHECK(sounds.track(ScriptWorldFxCommand("CreateFXSource",-1)) && sounds.track(ScriptWorldFxCommand("CreateParticleSource",2))
  && sounds.track(ScriptWorldFxCommand("CreateLightning",3)));
 steps=replicaSteps(sounds,Journal());
 CHECK((names(steps)==std::vector<std::string>{"DeleteFXSource","DeleteParticleSource","DeleteLightning"}) && steps[0].id==-1);
 steps=replicaSteps(shown,Journal());
 CHECK((names(steps)==std::vector<std::string>{"DeletePointLight"}));
 // Every step is a command the journal itself would take.
 Journal check=shown;
 for(const auto& c:replicaSteps(shown,sounds))CHECK(check.track(c));
}
EI_TEST_CASE(testScriptWorldFxSettleMotion,"script world FX save keeps a moving particle source at its point with the move ticks it has left") {
 // AUD-6b7d526: before, a save replayed the creation point and the whole move, so a load started the move again.
 using namespace ei::scriptworldfx;
 std::vector<Command> c={ScriptWorldFxCommand("CreateParticleSource",5,1),ScriptWorldFxCommand("MoveParticleSource",5,20),
  ScriptWorldFxCommand("SetParticleSourceSize",5,3),ScriptWorldFxCommand("MoveParticleSource",5,40)};
 CHECK(settleMotion(c,30,2,3,5));
 CHECK(c.size()==3);
 if(c.size()==3){
  CHECK(c[0].name=="CreateParticleSource"&&c[0].args[1].num==30&&c[0].args[5].str=="campfire");
  CHECK(c[1].name=="SetParticleSourceSize");
  CHECK(c[2].name=="MoveParticleSource"&&c[2].args[1].num==40&&c[2].args[4].num==5);
 }
 // A finished move: the source stays where it got to.
 std::vector<Command> done={ScriptWorldFxCommand("CreateParticleSource",6,1),ScriptWorldFxCommand("MoveParticleSource",6,20)};
 CHECK(settleMotion(done,20,2,3,0));
 CHECK(done.size()==1&&done[0].args[1].num==20);
 // Never moved, or carried: unchanged.
 std::vector<Command> still={ScriptWorldFxCommand("CreateParticleSource",7,1)};
 CHECK(!settleMotion(still,9,9,9,0)&&still[0].args[1].num==1);
 std::vector<Command> held={ScriptWorldFxCommand("CreateParticleSource",8,1),ScriptWorldFxCommand("AttachParticleSource",8),ScriptWorldFxCommand("MoveParticleSource",8,4)};
 CHECK(!settleMotion(held,9,9,9,2)&&held.size()==3&&held[0].args[1].num==1);
 // The settled commands are a valid journal.
 Journal j;CHECK(j.restore(c)&&j.commands().size()==3);
}
EI_TEST_CASE(testWorldFxMotionRemoval,"script world FX keep a pending removal on the arrival tick") {
 using namespace ei::scriptworldfx;
 using V=ei::script::Value;
 for(bool light:{false,true}){
  auto create=ScriptWorldFxCommand(light?"CreatePointLight":"CreateParticleSource",5,1);
  auto move=ScriptWorldFxCommand(light?"MovePointLight":"MoveParticleSource",5,20);
  move.args.resize(6);
  move.args[4]=V::number(10);
  move.args[5]=V::number(1);
  std::vector<Command> cmds={create,move};
  CHECK(settleMotion(cmds,12,2,3,4));
  CHECK(cmds.size()==2&&cmds[0].args[1].num==12&&cmds[1].args[4].num==4);
  CHECK(settleMotion(cmds,20,2,3,0));
  CHECK(cmds.size()==2&&cmds[0].args[1].num==20&&cmds[1].args[4].num==0&&cmds[1].args[5].num==1);
  Journal restored;CHECK(restored.restore(cmds));
  move.args[5]=V::number(0);
  cmds={create,move};
  CHECK(settleMotion(cmds,20,2,3,0));
  CHECK(cmds.size()==1&&cmds[0].args[1].num==20);
 }
}
EI_TEST_CASE(testLuaBoltIds,"Lua lightning stacks bolts and removes the entire group") {
 using namespace ei::scriptworldfx;
 auto bolt=ScriptWorldFxCommand("CreateLightning",2,4);
 bolt.name="CreateLuaLightning";
 Journal first,second,restored;
 CHECK(first.track(bolt));
 second=first;
 CHECK(second.track(bolt));
 CHECK(second.commands().size()==2);
 CHECK(restored.restore(second.commands()));
 CHECK(replicaSteps(first,restored).size()==1);
 CHECK(replicaSteps(restored,restored).empty());
 CHECK(restored.track(ScriptWorldFxCommand("DeleteLightning",2)));
 CHECK(restored.sources().empty());
 auto steps=replicaSteps(second,restored);
 CHECK(steps.size()==1&&steps[0].name=="DeleteLightning");
 CHECK(second.track(ScriptWorldFxCommand("CreateLightning",2,8)));
 CHECK(second.commands().size()==1);
}
EI_TEST_CASE(testScriptWorldFxSupersededModifiers,"script world FX keep one of each modifier a later one sets again, so a long-lived source does not grow") {
 // AUD-ecd7457: before, a source moved 10,000 times kept its creation and every move to save and replay.
 using namespace ei::scriptworldfx;
 Journal fx;
 CHECK(fx.track(ScriptWorldFxCommand("CreatePointLight",1)));
 for(int i=0;i<10000;++i)CHECK(fx.track(ScriptWorldFxCommand("MovePointLight",1,float(i))));
 CHECK(fx.commands().size()==2);
 if(fx.commands().size()==2)CHECK(fx.commands()[1].name=="MovePointLight"&&fx.commands()[1].args[1].num==9999);
 // A particle source: the last size and the last move count; an attachment keeps the moves on each side of it.
 CHECK(fx.track(ScriptWorldFxCommand("CreateParticleSource",2)));
 for(float x:{10.f,20.f})CHECK(fx.track(ScriptWorldFxCommand("MoveParticleSource",2,x)));
 for(float k:{2.f,3.f})CHECK(fx.track(ScriptWorldFxCommand("SetParticleSourceSize",2,k)));
 CHECK(fx.track(ScriptWorldFxCommand("AttachParticleSource",2)));
 for(float x:{30.f,40.f})CHECK(fx.track(ScriptWorldFxCommand("MoveParticleSource",2,x)));
 const auto& p=fx.sources().back().commands;
 CHECK(p.size()==5);
 if(p.size()==5){
  CHECK(p[0].name=="CreateParticleSource");
  CHECK(p[1].name=="MoveParticleSource"&&p[1].args[1].num==20);
  CHECK(p[2].name=="SetParticleSourceSize"&&p[2].args[1].num==3);
  CHECK(p[3].name=="AttachParticleSource");
  CHECK(p[4].name=="MoveParticleSource"&&p[4].args[1].num==40);
 }
 // An old save's long history loads compacted.
 std::vector<Command> history={ScriptWorldFxCommand("CreatePointLight",3)};
 for(int i=0;i<50;++i)history.push_back(ScriptWorldFxCommand("MovePointLight",3,float(i)));
 Journal loaded;CHECK(loaded.restore(history)&&loaded.commands().size()==2);
 // A guest showing the last move gets only the new one, not its source deleted and made again.
 Journal shown=fx;
 CHECK(fx.track(ScriptWorldFxCommand("MovePointLight",1,5)));
 CHECK(fx.track(ScriptWorldFxCommand("MoveParticleSource",2,50)));
 const auto steps=replicaSteps(shown,fx);
 CHECK(steps.size()==2);
 if(steps.size()==2)CHECK(steps[0].name=="MovePointLight"&&steps[0].args[1].num==5&&steps[1].name=="MoveParticleSource"&&steps[1].args[1].num==50);
 Journal replayed=shown;for(const auto& c:steps)CHECK(replayed.track(c));
 CHECK(replayed.commands().size()==fx.commands().size());
 // Nothing new: nothing to do.
 CHECK(replicaSteps(fx,fx).empty());
}
