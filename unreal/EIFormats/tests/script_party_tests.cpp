// Exact lazy special-form semantics from story_coop_effects/predicates.gd.
#include "../EIScript.h"
#include "ei_test.h"

namespace {
using namespace ei::script;
struct PartyFormHost : Host {
	std::vector<int64_t> extra{3,4};
	mutable int queries = 0;
	std::map<int64_t, Point2> points{{1,{0,0}},{2,{5,0}},{3,{0,5}},{4,{4,0}}};
	std::vector<std::vector<Value>> casts;
	bool valid(int64_t id) const override { return points.count(id) != 0; }
	std::vector<int64_t> additionalParty() const override { ++queries; return extra; }
	bool position(int64_t id,float& x,float& y) const override {
		auto it=points.find(id); if(it==points.end())return false;
		x=it->second.x;y=it->second.y;return true;
	}
	Value call(const std::string& name,const std::vector<Value>& a,bool& known) override {
		if(name=="GetUnitOfPlayer")return Value::object(int64_t(VM::num(a[1]))+1);
		if(name=="GetX")return Value::number(points.at(a[0].obj).x);
		if(name=="GetY")return Value::number(points.at(a[0].obj).y);
		if(name=="CastSpellUnit"||name=="CastSpellPoint"){casts.push_back(a);return {};}
		known=false;return {};
	}
};
Node partyFormNumber(float n){return {Node::Num,n,{},{}};}
Node partyFormVar(const char* s){return {Node::Var,0,s,{}};}
Node partyFormCall(const char* s,std::vector<Node> args){return {Node::Call,0,s,std::move(args)};}
Node partyFormRole(int slot){return partyFormCall("GetUnitOfPlayer",{partyFormNumber(0),partyFormNumber(float(slot))});}
constexpr const char* PartyFormTarget="Remake#EffectTarget";
}

EI_TEST_CASE(testPartyFormsLazyBinding,"script extra party lazy predicates and local binding") {
	PartyFormHost host; VM vm(Program{},&host); VM::Instance inst;
	const Node target=partyFormVar(PartyFormTarget);
	const Node wanted=partyFormCall("IsEqual",{target,partyFormVar("wanted")});
	inst.locals["wanted"]=Value::object(4);
	Node match=partyFormCall("RemakeMatchExtra",{wanted,partyFormNumber(1)});
	CHECK(VM::num(vm.eval(match,inst))==1);
	CHECK(inst.locals[PartyFormTarget].obj==4);
	inst.locals["wanted"]=Value::object(9);
	CHECK(VM::num(vm.eval(match,inst))==0);
	CHECK(!inst.locals.count(PartyFormTarget));
	inst.locals[PartyFormTarget]=Value::number(123);
	const int before=host.queries;
	Node any=partyFormCall("RemakePartyAny",{partyFormNumber(1),partyFormCall("MustNotRun",{})});
	CHECK(VM::num(vm.eval(any,inst))==1&&host.queries==before&&vm.unknownCalls.empty());
	CHECK(inst.locals[PartyFormTarget].num==123);
	inst.locals["wanted"]=Value::object(3);
	any.args={partyFormNumber(0),wanted};
	CHECK(VM::num(vm.eval(any,inst))==1&&inst.locals[PartyFormTarget].num==123);
	inst.locals.erase(PartyFormTarget);
	CHECK(VM::num(vm.eval(any,inst))==1&&!inst.locals.count(PartyFormTarget));
	inst.locals["wanted"]=Value::object(9);
	CHECK(VM::num(vm.eval(any,inst))==0&&!inst.locals.count(PartyFormTarget));
	// Conditions short-circuit per participant: no eager evaluation of side effects.
	match.args={partyFormNumber(0),partyFormCall("MustNotRun",{})};
	CHECK(VM::num(vm.eval(match,inst))==0&&vm.unknownCalls.empty());
	match.args.clear();
	CHECK(VM::num(vm.eval(match,inst))==1&&inst.locals[PartyFormTarget].obj==3);
	host.extra.clear();
	CHECK(VM::num(vm.eval(match,inst))==0&&!inst.locals.count(PartyFormTarget));
}

EI_TEST_CASE(testPartyNearestStrict,"script extra party strict nearest and authored tie") {
	PartyFormHost host; VM vm(Program{},&host); VM::Instance inst;
	Node nearest=partyFormCall("RemakeNearestParty",{partyFormRole(0),partyFormRole(1)});
	host.extra={3}; // equal distance: preserve the native branch's target
	CHECK(vm.eval(nearest,inst).obj==2);
	host.extra={3,4};
	CHECK(vm.eval(nearest,inst).obj==4);
	host.points[3]={-4,0}; // two closer extras tied: first registry entry wins
	CHECK(vm.eval(nearest,inst).obj==3);
	nearest.args[0]=partyFormVar("NULL");
	const int before=host.queries;
	CHECK(vm.eval(nearest,inst).obj==2&&host.queries==before);
	nearest.args[0]=partyFormRole(0);nearest.args[1]=partyFormVar("NULL");
	CHECK(vm.eval(nearest,inst).obj==3);
}

EI_TEST_CASE(testPartyCastExpansion,"script extra party authored cast and recursive role replacement") {
	PartyFormHost host; VM vm(Program{},&host); VM::Instance inst;
	Node cast=partyFormCall("RemakePartyCast",{{Node::Str,0,"CastSpellUnit",{}},partyFormRole(0),
		{Node::Str,0,"fire",{}},partyFormRole(1)});
	inst.locals[PartyFormTarget]=Value::number(321);
	vm.eval(cast,inst);
	CHECK(host.casts.size()==3);
	if(host.casts.size()!=3)return;
	CHECK(host.casts[0][2].obj==2&&host.casts[1][2].obj==3&&host.casts[2][2].obj==4);
	CHECK(host.casts[0][0].obj==1&&host.casts[1][0].obj==1&&host.casts[2][0].obj==1);
	CHECK(!inst.locals.count(PartyFormTarget)&&vm.unknownCalls.empty());
	host.casts.clear();cast.args={{Node::Str,0,"CastSpellPoint",{}},partyFormRole(0),
		partyFormCall("GetX",{partyFormRole(1)}),partyFormCall("GetY",{partyFormRole(1)}),{Node::Str,0,"fire",{}}};
	vm.eval(cast,inst);
	CHECK(host.casts.size()==3);
	CHECK(VM::num(host.casts[0][1])==5&&VM::num(host.casts[0][2])==0);
	CHECK(VM::num(host.casts[1][1])==0&&VM::num(host.casts[1][2])==5);
	CHECK(VM::num(host.casts[2][1])==4&&VM::num(host.casts[2][2])==0);
	host.casts.clear();cast.args[0].text="Kill";
	vm.eval(cast,inst);CHECK(host.casts.empty()&&vm.unknownCalls.empty());
	host.extra.clear();cast.args[0].text="CastSpellPoint";
	vm.eval(cast,inst);CHECK(host.casts.size()==1);
}
