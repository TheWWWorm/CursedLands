// Campaign-flow decisions ported from the Godot remake's session.gd and
// script/story_compat.gd, and the Lost in Astral repairs' script contracts.
#include "../EIFormats.h"
#include "../EIScript.h"
#include "ei_test.h"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <vector>

using namespace ei::script;

namespace {
const char* const ShelterWatch = R"(DeclareScript HellManAlive (this : object)
Script HellManAlive (
 if (Not(IsAlive(GetObjectByName("merc2")))) then (
  KillScript()
  KillUnit(GetUnitOfPlayer(0, 0))
 )
)
)";

const char* const WormfaceScripts = R"(DeclareScript Start (this : object)
DeclareScript VLever1#0#0 (this : object)
DeclareScript VLever1#0#1 (this : object)
DeclareScript VLever2#0#1 (this : object)
DeclareScript VLever3#0#1 (this : object)
Script Start (
 if (IsEqual(GSGetVar(0, "q.gz4h.q19h.1"), 0)) then (
  KillScript()
  GSSetVar(0, "CaveLever", 0)
  EnableLever(Lever1, 0)
  EnableLever(Lever2, 0)
  EnableLever(Lever3, 0)
 )
)
Script VLever1#0#0 (
 if (IsEqual(GSGetVar(0, "b.skelet.fq6"), 2) IsEqual(GSGetVar(0, "q.gz4h.fq6"), 0)) then (
  KillScript()
  EnableLever(Lever1, 1)
  EnableLever(Lever2, 1)
  EnableLever(Lever3, 1)
  SwitchLeverState(Lever1, 0)
  SwitchLeverState(Lever2, 0)
  SwitchLeverState(Lever3, 0)
  GSSetVar(0, "CaveLever", 0)
 )
)
Script VLever1#0#1 (
 if (IsEqual(GetLeverState(Lever1), 1)) then (
  KillScript()
  GSSetVar(0, "CaveLever", Add(GSGetVar(0, "CaveLever"), 1))
  GSSetVar(0, "CaveLever", Mul(GSGetVar(0, "CaveLever"), 10))
 )
)
Script VLever2#0#1 (
 if (IsEqual(GetLeverState(Lever2), 1)) then (
  KillScript()
  GSSetVar(0, "CaveLever", Add(GSGetVar(0, "CaveLever"), 2))
  GSSetVar(0, "CaveLever", Mul(GSGetVar(0, "CaveLever"), 10))
 )
)
Script VLever3#0#1 (
 if (IsEqual(GetLeverState(Lever3), 1)) then (
  KillScript()
  GSSetVar(0, "CaveLever", Add(GSGetVar(0, "CaveLever"), 3))
  GSSetVar(0, "CaveLever", Mul(GSGetVar(0, "CaveLever"), 10))
 )
)
)";

const char* const WormfaceWorld = R"(WorldScript (
 Lever1 = GetObjectByID("16426")
 Lever2 = GetObjectByID("1047355")
 Lever3 = GetObjectByID("1088298")
 Start(NULL)
 VLever1#0#0(NULL)
 VLever1#0#1(NULL)
 VLever2#0#1(NULL)
 VLever3#0#1(NULL)
)
)";

struct StoryHost : Host {
	bool valid(int64_t) const override { return true; }
	Value call(const std::string&, const std::vector<Value>&, bool& known) override { known = true; return Value(); }
};
}  // namespace

EI_TEST_CASE(testStoryArrivalHour, "an arrival takes its hour from the campaign clock") {
	// A zone that fixed its hour at 12 is left at campaign hour 30: the next
	// zone shows 6:00, not the old zone's scene hour.
	CHECK(near(arrivalHour(30.0, 12.0f), 6.0f));
	CHECK(near(arrivalHour(6.5, 0.0f), 6.5f));
	// A save from before the clock was kept has only its hour.
	CHECK(near(arrivalHour(NoGameHours, 17.0f), 17.0f));
	// Port audit AUD-36bfd34: a scripted negative clock is passed on (the original's fixture: gtime -1.25 gives
	// the zone hour -1.25), not taken for a missing one (before: the scene hour 11.75).
	CHECK(near(arrivalHour(-1.25, 11.75f), -1.25f) && near(arrivalHour(-1.0, 17.0f), -1.0f));
}

EI_TEST_CASE(testStoryAbsenceSteps, "a revisited zone catches up 100 steps an hour up to 1000") {
	CHECK(absenceSteps(10.5, 10.0) == 50);
	CHECK(absenceSteps(10.0, 10.0) == 0);
	CHECK(absenceSteps(100.0, 10.0) == 1000);
	CHECK(absenceSteps(5.0, 10.0) == 0);   // a scripted clock can run backwards
	CHECK(absenceSteps(100.0, NoGameHours) == 0);  // no record of leaving
	CHECK(absenceSteps(1.0, -1.0) == 200);  // left at a scripted negative hour (AUD-36bfd34)
}

EI_TEST_CASE(testStoryAbsenceReach, "an absence wakes what lies round the entrance, and no farther") {
	CHECK(AbsenceWakeMetres == 70.0f);
	CHECK(absenceReaches(10.0f, 10.0f, 0.0f, 0.0f));
	CHECK(absenceReaches(166.0f, 0.0f, 0.0f, 0.0f));
	CHECK(!absenceReaches(167.0f, 0.0f, 0.0f, 0.0f));
	CHECK(!absenceReaches(100.0f, 140.0f, 0.0f, 0.0f));
}

EI_TEST_CASE(testStoryAbsenceNeedsDeploy, "an entrance without a deploy area catches up nothing") {
	ei::daylight::Zone zone;
	zone.exits.resize(2);
	zone.exits[1].hasDeploy = true;
	CHECK(!ei::daylight::hasDeploy(zone, 0));   // no such entrance
	CHECK(!ei::daylight::hasDeploy(zone, 1));
	CHECK(ei::daylight::hasDeploy(zone, 2));
	CHECK(!ei::daylight::hasDeploy(zone, 3));
}

EI_TEST_CASE(testStoryWakeUp, "Zak wakes only at the ruins' deployment on map zone1") {
	CHECK(wakesUp("zone1", 54.0f, 138.0f));
	CHECK(wakesUp("ZONE1", 60.0f, 140.0f));
	// sqrt(300) m is the bound, measured from the deploy centre.
	CHECK(!wakesUp("zone1", 54.0f + 18.0f, 138.0f));
	CHECK(wakesUp("zone1", 54.0f + 17.0f, 138.0f));
	CHECK(!wakesUp("zone10", 54.0f, 138.0f));
	CHECK(!wakesUp("zone2", 54.0f, 138.0f));
}

EI_TEST_CASE(testStoryShelterWatch, "Kel's dismissal is no death once the Shelter briefing is done, on the exact LiA contract only") {
	const Program lia = Program::parse(ShelterWatch, "gz1h", true);
	const auto& conds = lia.scripts.at("HellManAlive").blocks[0].conds;
	CHECK(conds.size() == 3);
	CHECK(conds[0].text == "IsLess" && conds[0].args[0].text == "GSGetVar" && conds[0].args[0].args[1].text == "b.bz2h.brief_6");
	CHECK(conds[1].text == "Not");
	// CL-562: and only while the co-op party cannot recover (always solo).
	CHECK(conds[2].text == "RemakeStoryFailureDue" && conds[2].args.empty());
	// The original campaign, another zone or a changed body stay as authored.
	CHECK(Program::parse(ShelterWatch, "gz1h", false).scripts.at("HellManAlive").blocks[0].conds.size() == 1);
	CHECK(Program::parse(ShelterWatch, "gz2h", true).scripts.at("HellManAlive").blocks[0].conds.size() == 1);
	std::string changed = ShelterWatch;
	changed.replace(changed.find("merc2"), 5, "merc3");
	CHECK(Program::parse(changed, "gz1h", true).scripts.at("HellManAlive").blocks[0].conds.size() == 1);
}

// bz1h.mob, Lost in Astral's slave camp, as authored.
const char* const CampEscape = R"(DeclareScript VCheck#1#1 ( this : object )
DeclareScript VCheck#1#1a ( this : object )
Script VCheck#1#1
(
  if
  (
    Not( IsAlive( GetObject( 1001009 ) ) )
  )
  then
  (
    KillScript(  )
    RemoveUnitFromServer( GetObject( 1001009 ) )
    Sleep( 10 )
    VCheck#1#1a( this )
    MoveToPoint( GetObjectByName( "merc2" ) , 407 , 82 )
    MoveToPoint( GetUnitOfPlayer( 0 , 0 ) , 407 , 82 )
  )
)
Script VCheck#1#1a
(
  if
  (
    IsLess( GetY( GetObjectByName( "merc2" ) ) , 84 )
    IsLess( GetY( GetUnitOfPlayer( 0 , 0 ) ) , 84 )
  )
  then
  (
    KillScript(  )
    KillUnit( GetObject( 1002004 ) )
    KillUnit( GetObject( 1002005 ) )
    AddMob( "zone1evil.mob" )
    VTriger#1#1( this )
  )
)
)";

EI_TEST_CASE(testStoryCampEscapeGuests, "the slave-camp escape runs every guest hero and waits for them, on the exact LiA camp only (CL-152)") {
	const Program lia = Program::parse(CampEscape, "bz1h", true);
	CHECK(lia.escapeParty);
	const auto& body = lia.scripts.at("VCheck#1#1").blocks[0].body;
	CHECK(body.size() == 6);
	CHECK(body[4].name == "MoveToPoint");  // Kel's order stays as authored
	CHECK(body[5].name == "RemakeEscapeMove" && body[5].args.size() == 3);
	const auto& conds = lia.scripts.at("VCheck#1#1a").blocks[0].conds;
	CHECK(conds.size() == 3);
	CHECK(conds[2].text == "RemakeEscapeReady" && conds[2].args.empty());
	// The original campaign, another zone or a changed camp stay as authored.
	CHECK(!Program::parse(CampEscape, "bz1h", false).escapeParty);
	CHECK(Program::parse(CampEscape, "bz1h", false).scripts.at("VCheck#1#1").blocks[0].body[5].name == "MoveToPoint");
	CHECK(!Program::parse(CampEscape, "gz1h", true).escapeParty);
	std::string changed = CampEscape;
	changed.replace(changed.rfind("407"), 3, "408");
	const Program modded = Program::parse(changed, "bz1h", true);
	CHECK(!modded.escapeParty);
	CHECK(modded.scripts.at("VCheck#1#1a").blocks[0].conds.size() == 2);
}

EI_TEST_CASE(testStoryWormfaceRiddle, "the Wormfaces' levers return only for an unanswered riddle whose first-visit checks are gone") {
	const std::string text = std::string(WormfaceScripts) + WormfaceWorld;
	CHECK(Program::parse(text, "gz4h", true).wormfaceRiddle);
	CHECK(!Program::parse(text, "gz4h", false).wormfaceRiddle);
	CHECK(!Program::parse(text, "gz3h", true).wormfaceRiddle);
	std::string changed = text;
	changed.replace(changed.find("1047355"), 7, "1047356");
	CHECK(!Program::parse(changed, "gz4h", true).wormfaceRiddle);

	StoryHost host;
	VM vm(Program::parse(text, "gz4h", true), &host);
	LeverView off[3];
	for (LeverView& l : off) { l.present = true; l.enabled = false; l.state = 0; }
	// Not started: no watcher waits.
	CHECK(!vm.wormfaceReleases(off));
	vm.vars["b.skelet.fq6"] = 2.0f;
	vm.vars["q.gz4h.q19h.1"] = 0.0f;
	vm.start();
	// The first tick runs WorldScript; a later one leaves Start and the check gone.
	CHECK(!vm.wormfaceReleases(off));
	for (int i = 0; i < 400; ++i) vm.tick(0.055f);
	// Both one-shot checks ran in the native order, the levers stayed disabled.
	CHECK(vm.wormfaceReleases(off));
	LeverView pulled[3] = {off[0], off[1], off[2]};
	pulled[1].state = 1;
	CHECK(!vm.wormfaceReleases(pulled));
	LeverView on[3] = {off[0], off[1], off[2]};
	on[2].enabled = true;
	CHECK(!vm.wormfaceReleases(on));
	vm.vars["CaveLever"] = 10.0f;
	CHECK(!vm.wormfaceReleases(off));
	vm.vars["CaveLever"] = 0.0f;
	vm.vars["q.gz4h.fq6"] = 2.0f;
	CHECK(!vm.wormfaceReleases(off));
}

EI_TEST_CASE(testStoryAuthoredTalk, "only the verified topic of a disconnected village conversation is staged") {
	std::map<std::string, float> vars;
	CHECK(authoredTalk(true, "bz23k", "", false, "Haburu", vars).topic == "b.Haburu.fq15");
	CHECK(authoredTalk(false, "bz23k", "", false, "Haburu", vars).name.empty());
	CHECK(authoredTalk(true, "bz23k", "", false, "Nalo", vars).name.empty());
	// Nalo: the cage, the lone hero and the quest phase's topic.
	CHECK(authoredTalk(false, "bz13h", "HeroAlone", true, "Nalo", vars).name.empty());
	vars["q.gz15h.q60h"] = 2.0f;
	CHECK(authoredTalk(false, "bz13h", "HeroAlone", true, "Nalo", vars).topic == "b.Nalo.Kr60");
	vars["q.gz15h.q61h"] = 2.0f;
	CHECK(authoredTalk(false, "bz13h", "HeroAlone", true, "Nalo", vars).topic == "b.Nalo.Kr61");
	CHECK(authoredTalk(false, "bz13h", "", true, "Nalo", vars).name.empty());
	CHECK(authoredTalk(false, "bz13h", "HeroAlone", false, "Nalo", vars).name.empty());
	// The captive route.
	CHECK(authoredTalk(false, "bz4g", "", true, "OLiz", vars).name.empty());
	vars["b.bz4g.Ha29"] = 2.0f;
	const AuthoredTalk leader = authoredTalk(false, "bz4g", "", true, "HWLeader", vars);
	CHECK(leader.topic == "b.HWLeader.Ha29_1" && leader.captive && near(leader.tolerance, 0.05f));
	CHECK(authoredTalk(false, "bz4g", "", true, "OLiz", vars).topic == "b.OLiz.Ha29_2");
	vars["b.OLiz.Ha29_2"] = 2.0f;
	CHECK(authoredTalk(false, "bz4g", "", true, "OLiz", vars).topic == "b.OLiz.Ha29_3");
	CHECK(authoredTalk(false, "bz4g", "", true, "Clerk", vars).name.empty());
}

static const char* const RevengeTail = R"(
Script VCheck#1#5 ( this : object ) ( if ( IsEqual( 1, 1 ) ) then ( KillScript() ) )
Script VCheck#4#4 ( this : object ) ( if ( IsEqual( 1, 1 ) ) then ( KillScript() ) )
Script VCheck#4#6 ( this : object ) ( if ( IsEqual( 1, 1 ) ) then ( KillScript() ) )
)";

EI_TEST_CASE(testStoryRevengeGuards, "story_revenge.gd: the bridge watchers get stage guards on the exact gz2h contract only") {
	const std::string source = std::string(R"(
DeclareScript VCheck#1#3 ( this : object )
DeclareScript VCheck#1#4 ( this : object )
DeclareScript VCheck#4#1 ( this : object )
DeclareScript VCheck#4#2 ( this : object )
DeclareScript VCheck#4#3 ( this : object )
Script VCheck#1#3
(
  if
  (
    Any( i, Heroes, IsInArea( 2, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q7h.2", 2 )
    GSSetVarMax( 0, "q.gz2h.q7h.3", 3 )
    GSSetVarMax( 0, "q.gz2h.q7h.4", 1 )
    DeleteArea( 2 )
    DeleteArea( 3 )
    VCheck#1#5( this )
  )
)

Script VCheck#1#4
(
  if
  (
    Any( i, Heroes, IsInArea( 3, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q7h.3", 2 )
    GSSetVarMax( 0, "q.gz2h.q7h.2", 3 )
    GSSetVarMax( 0, "q.gz2h.q7h.4", 1 )
    DeleteArea( 2 )
    DeleteArea( 3 )
    VCheck#1#5( this )
  )
)

Script VCheck#4#1
(
  if
  (
    IsEqual( GSGetVar( 0, "q.gz2h.q14h" ) , 1 )
  )
  then
  (
    KillScript(  )
    AddMob("zone2mest.mob")
    SwitchLeverState( GetObject( 150158 ) , 1 )
    AddRoundToArea( 1, 115, 317 , 10 )
    AddRoundToArea( 2, 117, 354 , 10 )
    Sleep( 20 )
//     SetDiplomacy ( 10 , 16 , -1 )  
//     SetDiplomacy ( 16 , 10 , -1 )
    GSSetVarMax( 0, "q.gz2h.q14h.1", 1 )
    GSSetVarMax( 0, "q.gz2h.q14h.5", 1 )
    VCheck#4#2( this )
    VCheck#4#6( this )
  )
)

Script VCheck#4#2
(
  if
  (
    Any( i, Heroes, IsInArea( 1, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q14h.1", 2 )
    GSSetVarMax( 0, "q.gz2h.q14h.2", 1 )
    UMSentry( GetObject( 1014001 ) , 117 , 354 )
    UMSentry( GetObject( 1014002 ) , 117 , 354 )
    UMSentry( GetObject( 1014003 ) , 117 , 354 )
    DeleteArea( 1 )
  )
)

Script VCheck#4#3
(
  if
  (
    Any( i, Heroes, IsInArea( 2, GetX( i ) , GetY( i )  )  )
    IsEqual( GSGetVar( 0, "q.gz2h.q14h" ) , 1 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q14h.2", 2 )
    GSSetVarMax( 0, "q.gz2h.q14h.3", 1 )
    UMSentry( GetObject( 1014002 ) , 104 , 358 )
    UMSentry( GetObject( 1014003 ) , 105 , 348 )
    DeleteArea( 2 )
    VCheck#4#4( this )
  )
)
)");
	const Program lia = Program::parse(source, "gz2h", true);
	CHECK(lia.revengeTrigger);
	const auto& c3 = lia.scripts.at("VCheck#1#3").blocks[0].conds;
	CHECK(c3.size() == 3 && c3[0].text == "IsEqual" && c3[0].args[0].args[1].text == "q.gz2h.q7h.2" && c3[1].args[0].args[1].text == "q.gz2h.q7h");
	CHECK(lia.scripts.at("VCheck#1#4").blocks[0].conds[0].args[0].args[1].text == "q.gz2h.q7h.3");
	CHECK(lia.scripts.at("VCheck#1#3").blocks[0].body.size() == Program::parse(source).scripts.at("VCheck#1#3").blocks[0].body.size());
	CHECK(!Program::parse(source, "gz2h", false).revengeTrigger && !Program::parse(source, "gz3h", true).revengeTrigger);
	std::string changed = source;
	changed.replace(changed.find("AddRoundToArea( 2, 117"), 22, "AddRoundToArea( 2, 118");
	CHECK(!Program::parse(changed, "gz2h", true).revengeTrigger);
}

namespace {
struct VisibilityHost : Host {
	std::vector<std::pair<int64_t, bool>> hides;
	std::set<int64_t> heroes;
	Value call(const std::string& name, const std::vector<Value>& args, bool& known) override {
		known = true;
		if (name == "GetObjectByName") return Value::object(args[0].str == "door" ? 7 : args[0].str == "kel" ? 9 : 0);
		if (name == "HideObject") hides.push_back({args[0].obj, VM::truthy(args[1], this)});
		return Value();
	}
	bool valid(int64_t obj) const override { return obj != 0; }
	bool visibilityTarget(const Value& v) const override { return !heroes.count(v.obj); }
};
}

EI_TEST_CASE(testStorySceneVisibility, "scene_visibility.gd: declarative show / hide families run again after a load") {
	const char* const Source = R"(DeclareScript Look (this : object)
DeclareScript Wait (this : object)
Script Look (
 if (IsEqual(GSGetVar(0, "q.door"), 1)) then ( KillScript() HideObject(GetObjectByName("door"), 1) HideObject(GetObjectByName("kel"), 0) )
 if () then ( KillScript() HideObject(GetObjectByName("door"), 0) )
)
Script Wait (
 if (IsEqual(GSGetVar(0, "q.door"), 2)) then ( KillScript() HideObject(GetObjectByName("door"), 1) )
)
WorldScript ( Look(this) Wait(this) )
)";
	const Program p = Program::parse(Source);
	const auto rules = VM::visibilityRules(p);
	CHECK(rules.size() == 1 && rules[0].names.count("Look"));  // Wait has no default: an ordinary wait
	VisibilityHost host;
	host.heroes.insert(9);
	VM vm(Program::parse(Source), &host);
	vm.vars["q.door"] = 1;
	CHECK(vm.refreshSceneVisibility() == 1);
	CHECK(host.hides.size() == 1 && host.hides[0].first == 7 && host.hides[0].second);  // the recruited hero is left alone
	vm.vars["q.door"] = 0;
	host.hides.clear();
	CHECK(vm.refreshSceneVisibility() == 1 && host.hides.size() == 1 && !host.hides[0].second);
}

EI_TEST_CASE(testStoryRevengeRecovery, "story_revenge.gd recover: a lost mansion trigger comes back for an open objective and idle watcher") {
	const std::string source = std::string(R"(
DeclareScript VCheck#1#3 ( this : object )
DeclareScript VCheck#1#4 ( this : object )
DeclareScript VCheck#4#1 ( this : object )
DeclareScript VCheck#4#2 ( this : object )
DeclareScript VCheck#4#3 ( this : object )
Script VCheck#1#3
(
  if
  (
    Any( i, Heroes, IsInArea( 2, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q7h.2", 2 )
    GSSetVarMax( 0, "q.gz2h.q7h.3", 3 )
    GSSetVarMax( 0, "q.gz2h.q7h.4", 1 )
    DeleteArea( 2 )
    DeleteArea( 3 )
    VCheck#1#5( this )
  )
)

Script VCheck#1#4
(
  if
  (
    Any( i, Heroes, IsInArea( 3, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q7h.3", 2 )
    GSSetVarMax( 0, "q.gz2h.q7h.2", 3 )
    GSSetVarMax( 0, "q.gz2h.q7h.4", 1 )
    DeleteArea( 2 )
    DeleteArea( 3 )
    VCheck#1#5( this )
  )
)

Script VCheck#4#1
(
  if
  (
    IsEqual( GSGetVar( 0, "q.gz2h.q14h" ) , 1 )
  )
  then
  (
    KillScript(  )
    AddMob("zone2mest.mob")
    SwitchLeverState( GetObject( 150158 ) , 1 )
    AddRoundToArea( 1, 115, 317 , 10 )
    AddRoundToArea( 2, 117, 354 , 10 )
    Sleep( 20 )
//     SetDiplomacy ( 10 , 16 , -1 )  
//     SetDiplomacy ( 16 , 10 , -1 )
    GSSetVarMax( 0, "q.gz2h.q14h.1", 1 )
    GSSetVarMax( 0, "q.gz2h.q14h.5", 1 )
    VCheck#4#2( this )
    VCheck#4#6( this )
  )
)

Script VCheck#4#2
(
  if
  (
    Any( i, Heroes, IsInArea( 1, GetX( i ) , GetY( i )  )  )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q14h.1", 2 )
    GSSetVarMax( 0, "q.gz2h.q14h.2", 1 )
    UMSentry( GetObject( 1014001 ) , 117 , 354 )
    UMSentry( GetObject( 1014002 ) , 117 , 354 )
    UMSentry( GetObject( 1014003 ) , 117 , 354 )
    DeleteArea( 1 )
  )
)

Script VCheck#4#3
(
  if
  (
    Any( i, Heroes, IsInArea( 2, GetX( i ) , GetY( i )  )  )
    IsEqual( GSGetVar( 0, "q.gz2h.q14h" ) , 1 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz2h.q14h.2", 2 )
    GSSetVarMax( 0, "q.gz2h.q14h.3", 1 )
    UMSentry( GetObject( 1014002 ) , 104 , 358 )
    UMSentry( GetObject( 1014003 ) , 105 , 348 )
    DeleteArea( 2 )
    VCheck#4#4( this )
  )
)
)") + RevengeTail;
	struct NoHost : Host {
		Value call(const std::string&, const std::vector<Value>&, bool& known) override { known = true; return Value(); }
		bool valid(int64_t) const override { return true; }
	} host;
	VM vm(Program::parse(source, "gz2h", true), &host);
	vm.spawn("VCheck#4#3", {Value()});
	vm.vars["q.gz2h.q14h"] = 1;
	vm.vars["q.gz2h.q14h.2"] = 1;
	CHECK(vm.recoverRevenge() == 1 && vm.areas.count(2) && vm.areas[2][0].round && vm.areas[2][0].a == 117.0f && vm.areas[2][0].c == 10.0f);
	CHECK(vm.recoverRevenge() == 0);  // already there
	vm.areas.clear();
	vm.vars["q.gz2h.q14h"] = 2;
	CHECK(vm.recoverRevenge() == 0);
}

namespace {
// zone1.mob (gz1h), Lost in Astral's town gate, as authored: the two ways on after the guards are posted.
const char* const ShelterGate = R"(DeclareScript VCheck#1#11 ( this : object )
DeclareScript VCheck#1#11a ( this : object )
DeclareScript VCheck#1#13 ( this : object )
Script VCheck#1#11
(
  if
  (
    Every( i, CityGuard, IsInArea( 4, GetX( i ) , GetY( i )  )  )
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 3 ) )
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 2 ) )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz1h.q1h.2", 2 )
    GSSetVarMax( 0, "q.gz1h.q1h.3", 1 )
    DeleteArea( 4 )
    VCheck#1#13( this )
  )
)

Script VCheck#1#11a
(
  if
  (
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 3 ) )
    Not( IsEqual( GSGetVar( 0, "q.gz1h.q1h.2" ) , 2 ) )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz1h.q1h.2", 2 )
    GSSetVarMax( 0, "q.gz1h.q1h.3", 1 )
    DeleteArea( 4 )
    VCheck#1#13( this )
  )
)

Script VCheck#1#13
(
  if
  (
    IsEqual( 1, 1 )
  )
  then
  (
    KillScript(  )
    GSSetVar( 0, "reached", 1 )
  )
)
)";
}  // namespace

EI_TEST_CASE(testStoryShelterFailureGoesOn, "a failed 'avoid the soldiers' still opens the way to the Ukryvatel, on the exact LiA gate only (CL-564)") {
	const auto run = [](const Program& program, float objective) {
		StoryHost world;
		VM vm(program, &world);
		vm.vars["q.gz1h.q1h.2"] = objective;
		vm.spawn("VCheck#1#11a", {Value::object(0)});
		for (int i = 0; i < 4; ++i) vm.tick(Poll);
		return std::make_pair(vm.vars.count("q.gz1h.q1h.3") ? vm.vars.at("q.gz1h.q1h.3") : 0.f,
			std::make_pair(vm.vars.at("q.gz1h.q1h.2"), vm.vars.count("reached") ? vm.vars.at("reached") : 0.f));
	};
	const Program lia = Program::parse(ShelterGate, "gz1h", true);
	CHECK(lia.errors.empty());
	// Failed (a guard saw a hero): before, the timeout never fired and the quest stopped here.
	const auto failed = run(lia, 3);
	CHECK(failed.first == 1);           // "reach the Ukryvatel" opens
	CHECK(failed.second.first == 3);    // the failed objective stays failed
	CHECK(failed.second.second == 1);   // and the arrival check (#13, the quest's completion) runs
	// Evaded: as before.
	const auto evaded = run(lia, 1);
	CHECK(evaded.first == 1 && evaded.second.first == 2 && evaded.second.second == 1);
	// The guards' own way on loses the same condition and keeps its post check.
	const auto& guards = lia.scripts.at("VCheck#1#11").blocks[0].conds;
	CHECK(guards.size() == 2 && guards[0].text == "Every");
	CHECK(lia.scripts.at("VCheck#1#11a").blocks[0].conds.size() == 1);
	// The original campaign, another zone or a changed gate stay as authored.
	const auto original = run(Program::parse(ShelterGate, "gz1h", false), 3);
	CHECK(original.first == 0 && original.second.second == 0);
	CHECK(Program::parse(ShelterGate, "gz2h", true).scripts.at("VCheck#1#11a").blocks[0].conds.size() == 2);
	std::string changed = ShelterGate;
	changed.replace(changed.find("DeleteArea( 4 )") + 12, 1, "5");  // the guards' way on clears another area
	CHECK(Program::parse(changed, "gz1h", true).scripts.at("VCheck#1#11a").blocks[0].conds.size() == 2);
	// The shipped LiA 1.02 zone1.mob is the authored gate: the repair takes there.
	const char* env = std::getenv("EI_UE_ASTRAL");
	ei::GameData game;
	if (!game.open(env ? env : "C:/projects/local/runtime/reference/lia-1.02-native")) {
		std::printf("  SKIP LiA data absent\n");
		return;
	}
	const ei::Bytes bytes = game.readFile("maps/zone1.mob");
	if (bytes.empty()) {
		std::printf("  SKIP maps/zone1.mob absent\n");
		return;
	}
	const Program shipped = Program::parse(ei::Mob::load(bytes).scriptText, "gz1h", true);
	CHECK(shipped.errors.empty());
	CHECK(shipped.scripts.at("VCheck#1#11a").blocks[0].conds.size() == 1);
	CHECK(shipped.scripts.at("VCheck#1#11").blocks[0].conds.size() == 2);
}

namespace {
// LiA 1.02 zone11dun1.mob: the tomb's startup, its needle completion and WorldScript's start of them.
const char* TombScript = R"(GlobalVars (
  NULL : object,
  i : object,
  Heroes : group
)

DeclareScript Start (  this : object )
DeclareScript VCheck#0#5 (  this : object )

Script Start
(
  if
  (
    IsEqual( GSGetVar( 0, "start_zone11dun1" ) , 0 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "start_zone11dun1", 1 )
    AddRectToArea( 1, 84, 44, 98, 50 )
    CreateParticleSource( 10, 85.5, 36.2, 6.2, 0.7, "campfire" )
    Sleep( 30 )
    PlayMusic( 0, "dungeon" )
    CreateFX( GetX( GetUnitOfPlayer( 0 , 0 ) ) , GetY( GetUnitOfPlayer( 0 , 0 ) ) , GetZ( GetUnitOfPlayer( 0 , 0 ) ) , 15, 50, "Acks\Scenario\11.wav" )
  )
  if
  (
    IsEqual( GetLeverState( GetObject( 4523 ) ) , 1 )
  )
  then
  (
    KillScript(  )
    CreateParticleSource( 10, 85.5, 36.2, 6.2, 0.7, "campfire" )
    Sleep( 20 )
    SetWaterLevel( 0, 0.7, 1 )
    GSSetVar( 0 , "z.gz11g" , 0 )
  )
)

Script VCheck#0#5
(
  if
  (
    IsEqual( GetLeverState( GetObject( 2002355 ) ) , 1 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "q.gz11d1.q16ag.5", 2 )
    GSSetVarMax( 0, "q.gz11d1.q16ag", 2 )
    QuestComplete( 0, "q16g" )
    GiveQuestItem( 0, "Awl" )
    GSSetVar( 0 , "z.gz11g" , 0 )
  )
)

WorldScript
(
  Sleep( 2 )
  Start( NULL )
)
)";

struct TombHost : StoryHost {
	float water = 0.0f;
	Value call(const std::string& name, const std::vector<Value>& args, bool& known) override {
		known = true;
		if (name == "GetObject") return Value::object(args.empty() ? 0 : int64_t(args[0].num));
		if (name == "GetLeverState") return Value::number(!args.empty() && args[0].obj == 4523 ? water : 0.0f);
		return Value();
	}
};
}  // namespace

EI_TEST_CASE(testStoryTombExit, "a revisit of the LiA tomb after the needle runs its startup again, which reopens the Rift exit (GH #16)") {
	CHECK(Program::parse(TombScript, "gz11d1", true).tombStart);
	CHECK(!Program::parse(TombScript, "gz11d1", false).tombStart);
	CHECK(!Program::parse(TombScript, "gz11d2", true).tombStart);
	std::string changed = TombScript;
	changed.replace(changed.find("4523"), 4, "4524");
	CHECK(!Program::parse(changed, "gz11d1", true).tombStart);

	TombHost host;
	VM vm(Program::parse(TombScript, "gz11d1", true), &host);
	vm.start();
	for (int i = 0; i < 400; ++i) vm.tick(0.055f);
	// The first visit ran Start's first branch; the water lever was still up.
	CHECK(vm.vars["start_zone11dun1"] == 1.0f);
	// The needle done, the Rift revealed again by island travel: the exit is closed.
	vm.vars["q.gz11d1.q16ag"] = 2.0f;
	vm.vars["z.gz11g"] = 1.0f;
	host.water = 1.0f;
	CHECK(!vm.recoverTombExit(0));  // the water lever up: nothing to reopen
	vm.vars["q.gz11d1.q16ag"] = 1.0f;
	CHECK(!vm.recoverTombExit(1));  // the needle unfinished: a first visit collects it
	vm.vars["q.gz11d1.q16ag"] = 2.0f;
	CHECK(vm.recoverTombExit(1));
	CHECK(!vm.recoverTombExit(1));  // the startup already waits: not doubled
	for (int i = 0; i < 400; ++i) vm.tick(0.055f);
	CHECK(vm.vars["z.gz11g"] == 0.0f);
	// Open again, nothing more to do.
	CHECK(!vm.recoverTombExit(1));
	// A changed tomb is left alone.
	TombHost other;
	VM modded(Program::parse(changed, "gz11d1", true), &other);
	modded.vars["start_zone11dun1"] = 1.0f;
	modded.vars["q.gz11d1.q16ag"] = 2.0f;
	modded.vars["z.gz11g"] = 1.0f;
	CHECK(!modded.recoverTombExit(1));
	// The shipped LiA 1.02 zone11dun1.mob is the recognized tomb.
	const char* env = std::getenv("EI_UE_ASTRAL");
	ei::GameData game;
	if (!game.open(env ? env : "C:/projects/local/runtime/reference/lia-1.02-native")) {
		std::printf("  SKIP LiA data absent\n");
		return;
	}
	const ei::Bytes bytes = game.readFile("maps/zone11dun1.mob");
	if (bytes.empty()) {
		std::printf("  SKIP maps/zone11dun1.mob absent\n");
		return;
	}
	CHECK(Program::parse(ei::Mob::load(bytes).scriptText, "gz11d1", true).tombStart);
}

namespace {
// GH-330's shape (basecam.mob VCheck#0#87): a one-shot check the village's WorldScript starts, deciding the elder's
// topic from q10g once q9g is done; plus a one-shot area and a WorldScript global.
const char* RevisitScript = R"(GlobalVars (
  NULL : object,
  Talker : object
)

DeclareScript VCheck#0#86 (  this : object )
DeclareScript VCheck#0#87 (  this : object )
DeclareScript Made (  this : object )

Script VCheck#0#86
(
  if
  (
    IsEqual( GSGetVar( 0, "q.gz7g.q9g" ) , 2 )
  )
  then
  (
    KillScript(  )
    VCheck#0#87( this )
  )
)

Script VCheck#0#87
(
  if
  (
    IsEqual( GSGetVar( 0, "q.gz7g.q10g" ) , 2 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "b.elder.s8_2", 1 )
  )
  if
  (
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "b.elder.s8_1", 1 )
  )
)

Script Made
(
  if
  (
    IsEqual( GSGetVar( 0, "made" ) , 0 )
  )
  then
  (
    KillScript(  )
    GSSetVarMax( 0, "made", 1 )
    AddRectToArea( 1, 0, 0, 10, 10 )
  )
)

WorldScript
(
  Talker = GetObject( 7 )
  Made( NULL )
  VCheck#0#86( NULL )
)
)";

struct RevisitHost : StoryHost {
	Value call(const std::string& name, const std::vector<Value>& args, bool& known) override {
		known = true;
		if (name == "GetObject") return Value::object(args.empty() ? 0 : int64_t(args[0].num));
		return Value();
	}
};
}  // namespace

EI_TEST_CASE(testZoneResetOnRevisit, "a zone entry drops the script's instances, empties its globals and starts WorldScript again; the areas stay (GH-330, CL-736)") {
	RevisitHost host;
	VM vm(Program::parse(RevisitScript), &host);
	vm.start();
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	CHECK(vm.globals["Talker"].obj == 7);
	CHECK(vm.inArea(1, 5.0f, 5.0f));
	// q9g done before q10g: the one-shot check picks the topic without the gold quest.
	vm.vars["q.gz7g.q9g"] = 2.0f;
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	CHECK(vm.vars["b.elder.s8_1"] == 1.0f);
	CHECK(vm.vars["b.elder.s8_2"] == 0.0f);
	// q10g done later: a resumed zone has nothing left to decide again (the remake's dead end).
	vm.vars["q.gz7g.q10g"] = 2.0f;
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	CHECK(vm.vars["b.elder.s8_2"] == 0.0f);
	// The revisit's reset: globals empty until WorldScript sets them again, the area kept although its one-shot
	// setter does not run again, and the check decides afresh: the elder offers the gold quest.
	vm.resetZone();
	CHECK(vm.globals["Talker"].obj == 0);
	CHECK(vm.inArea(1, 5.0f, 5.0f));
	for (int i = 0; i < 40; ++i) vm.tick(0.055f);
	CHECK(vm.globals["Talker"].obj == 7);
	CHECK(vm.vars["b.elder.s8_2"] == 1.0f);
	CHECK(vm.vars["made"] == 1.0f);
	CHECK(vm.inArea(1, 5.0f, 5.0f));
}
