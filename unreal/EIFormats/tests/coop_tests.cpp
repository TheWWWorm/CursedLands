#include "../EIFormats_coop.h"
#include "../EIFormats_lmp.h"
#include "ei_test.h"
#include <limits>

EI_TEST_CASE(coopInputOrdering,"Coop input ordered exact-once bounded window") {
    ei::coop::OrderedInput<int> input;
    CHECK(input.receive(2,20).empty()); CHECK(input.pending()==1);
    CHECK(input.receive(2,999).empty()); // reliable/fast duplicate cannot replace
    auto ready=input.receive(1,10); CHECK(ready.size()==2 && ready[0]==10 && ready[1]==20);
    CHECK(input.last()==2 && input.pending()==0);
    CHECK(input.receive(1,10).empty()); CHECK(input.receive(0,0).empty());
    CHECK(input.receive(131,0).empty()); // last2 +129 exceeds128-window
    CHECK(input.receive(std::numeric_limits<uint64_t>::max(),0).empty());
    ei::coop::OrderedInput<int> full;
    for (uint64_t seq=128;seq>1;--seq) CHECK(full.receive(seq,int(seq)).empty());
    CHECK(full.pending()==127); CHECK(full.receive(129,0).empty());
    CHECK(full.receive(1,1).size()==128); CHECK(full.pending()==0);
}

EI_TEST_CASE(coopAuthorityBoundary,"Coop authenticated owner world and loading command boundary") {
    using namespace ei::coop;
    Manifest manifest{1,"cursed_lands","content-sha256","rules-sha256"};
    Authority host(manifest);
    CHECK(host.admit(41,1,manifest)); CHECK(!host.admit(42,1,manifest));
    CHECK(!host.admit(0,2,manifest)); CHECK(!host.admit(42,0,manifest));
    CHECK(host.begin_world(1,"gz1g",{0,0,200,200})); host.grant(101,1); host.grant(102,0);
    size_t calls=0; std::vector<double> values;
    auto allowed=[](Player,const Command&){return true;};
    auto apply=[&](Player player,const Command& command){CHECK(player==1);++calls;values.push_back(command.x);};
    Envelope e{1,1,"gz1g",{Action::Move,101,12,13,false}};
    auto received=host.receive(900,e,allowed,apply); CHECK(!received.authenticated && !calls);
    received=host.receive(41,e,allowed,apply); CHECK(received.acknowledged==1 && received.rejected.size()==1 && received.rejected[0]==Reject::Loading && !calls);
    host.allow_world_commands(); CHECK(host.baseline_ready(41,1)); e.sequence=2; e.command.actor=102;
    received=host.receive(41,e,allowed,apply); CHECK(received.rejected.size()==1 && received.rejected[0]==Reject::Ownership && !calls);
    e.sequence=3;e.command.actor=101;e.command.x=std::numeric_limits<double>::quiet_NaN();
    received=host.receive(41,e,allowed,apply); CHECK(received.rejected.size()==1 && received.rejected[0]==Reject::Position && !calls);
    e.sequence=4;e.command.x=201;received=host.receive(41,e,allowed,apply);CHECK(received.rejected.size()==1 && received.rejected[0]==Reject::Position);
    e.sequence=5;e.command.x=12;received=host.receive(41,e,allowed,apply);CHECK(received.applied==1 && calls==1);
    CHECK(host.receive(41,e,allowed,apply).applied==0 && calls==1);
    e.sequence=7;e.command.x=17;CHECK(host.receive(41,e,allowed,apply).applied==0);
    e.sequence=6;e.command.x=16;received=host.receive(41,e,allowed,apply);CHECK(received.applied==2 && values.size()==3 && values[1]==16 && values[2]==17);
    e.sequence=8;e.command.action=Action(99);received=host.receive(41,e,allowed,apply);CHECK(received.rejected.size()==1 && received.rejected[0]==Reject::Unsupported);
    e.sequence=9;e.command.action=Action::Stop;received=host.receive(41,e,[](Player,const Command&){return false;},apply);CHECK(received.rejected.size()==1 && received.rejected[0]==Reject::Gameplay);
}

EI_TEST_CASE(coopGroundFormation,"Coop ground formation follows admitted selection order and consumes one sequence") {
    using namespace ei::coop;
    Manifest manifest{1,"campaign","content","rules"};
    Authority host(manifest);
    CHECK(host.admit(7,1,manifest));
    CHECK(host.begin_world(1,"zone",{0,0,100,100}));
    for (Entity actor : {1,2,3,4}) host.grant(actor,actor==2 ? 0 : 1);
    host.allow_world_commands();
    CHECK(host.baseline_ready(7,1));
    Envelope e{2,1,"zone",{Action::Swarm,4,10,20,true}};
    e.command.additionalActors={2,1,4,3,3};
    auto allowed=[](Player,const Command& c){return c.actor!=1;};
    std::vector<Entity> members;
    auto apply=[&](Player,const Command& c){
        CHECK(c.formationSlot==int(members.size()));
        CHECK(c.x==10 && c.y==20 && c.run && c.additionalActors.empty());
        members.push_back(c.actor);
    };
    CHECK(host.receive(7,e,allowed,apply).applied==0);
    Envelope first{1,1,"zone",{Action::Stop,2}};
    auto r=host.receive(7,first,allowed,apply);
    CHECK(r.acknowledged==2 && r.applied==2 && r.rejected.size()==5);
    CHECK((members==std::vector<Entity>{4,3}));
    CHECK(host.receive(7,e,allowed,apply).applied==0);
    e.sequence=3;
    e.command.action=Action::Move;
    e.command.actor=1;
    e.command.additionalActors={3};
    members.clear();
    CHECK(host.receive(7,e,allowed,apply).applied==1 && members.front()==3);
    e.sequence=4;
    e.command.action=Action::Attack;
    e.command.target=3;
    CHECK(host.receive(7,e,allowed,apply).rejected==std::vector<Reject>{Reject::Unsupported});
    e.command.additionalActors.resize(MaxMoveMembers);
    CHECK(host.receive(7,e,allowed,apply).malformed);
    e.sequence=5;
    e.command.action=Action::Move;
    e.command.actor=4;
    e.command.additionalActors={1,2,3,3};
    members.clear();
    r=host.receive(7,e,allowed,[&](Player,const Command& c){
        CHECK((c.moveMembers==std::vector<Entity>{4,3}));
        members.push_back(c.actor);
        if(c.actor==4) host.grant(3,0);
    });
    CHECK((members==std::vector<Entity>{4}));
    CHECK(r.applied==1 && r.rejected.size()==4 && r.rejected.back()==Reject::Ownership);
}

EI_TEST_CASE(coopTravelSequence,"Coop consumes old world inputs before fencing so travel cannot strand stream") {
    using namespace ei::coop;
    Manifest manifest{1,"cursed_lands","content","rules"};Authority host(manifest);CHECK(host.admit(8,1,manifest));
    CHECK(host.begin_world(1,"gz1g",{0,0,100,100}));host.grant(3,1);host.allow_world_commands();CHECK(host.baseline_ready(8,1));
    int calls=0;auto allowed=[](Player,const Command&){return true;};auto apply=[&](Player,const Command&){++calls;};
    Envelope old{1,1,"gz1g",{Action::Move,3,1,1,false}};
    CHECK(host.receive(8,old,allowed,apply).applied==1);
    CHECK(host.begin_world(2,"gz2g",{0,0,100,100}));host.grant(4,1);host.allow_world_commands();CHECK(host.baseline_ready(8,2));
    old.sequence=2;auto rejected=host.receive(8,old,allowed,apply);CHECK(rejected.acknowledged==2 && rejected.rejected.size()==1 && rejected.rejected[0]==Reject::World);
    Envelope fresh{3,2,"gz2g",{Action::Move,4,2,2,false}};
    CHECK(host.receive(8,fresh,allowed,apply).applied==1 && calls==2);
    CHECK(!host.begin_world(2,"gz2g",{0,0,100,100}));
    CHECK(!host.begin_world(3,"",{0,0,100,100}));
    host.disconnect(8);fresh.sequence=4;CHECK(!host.receive(8,fresh,allowed,apply).authenticated);
}

EI_TEST_CASE(coopIndependentInput,"Coop independent travel keeps a guest input stream without its old grants") {
    using namespace ei::coop;
    const Manifest manifest{1,"cursed_lands","content","rules"};
    Authority base(manifest), quest(manifest);
    CHECK(base.begin_world(7,"base",{0,0,100,100}));
    CHECK(quest.begin_world(7,"quest",{0,0,100,100}));
    base.allow_world_commands();
    quest.allow_world_commands();
    CHECK(base.admit(8,1,manifest));
    CHECK(base.baseline_ready(8,7));
    base.grant(3,1);
    quest.grant(4,1);
    std::vector<uint64_t> actors;
    auto send=[&](Authority& world,uint64_t serial,const char* zone,Entity actor) {
        return world.receive(8,{serial,7,zone,{Action::Move,actor,12,10,true}},
            [](Player,const Command&){return true;},
            [&](Player owner,const Command& order){CHECK(owner==1);actors.push_back(order.actor);});
    };
    CHECK(send(base,1,"base",3).applied==1);
    Authority::TravelInput travel;
    base.disconnect(8,&travel);
    CHECK(!base.currentPeer(8,1));
    CHECK(!quest.admit(9,1,manifest,&travel));
    CHECK(!quest.admit(8,2,manifest,&travel));
    CHECK(quest.admit(8,1,manifest,&travel));
    auto loading=send(quest,2,"base",3);
    CHECK(loading.acknowledged==2 && loading.applied==0 && loading.rejected.size()==1 && loading.rejected[0]==Reject::Loading);
    CHECK(quest.baseline_ready(8,7));
    auto stale=send(quest,3,"base",3);
    CHECK(stale.acknowledged==3 && stale.rejected.size()==1 && stale.rejected[0]==Reject::World);
    CHECK(send(quest,4,"quest",4).applied==1);
    CHECK(send(quest,4,"quest",4).applied==0);
    CHECK(quest.baseline_wait(8) && quest.baseline_ready(8,7));
    CHECK(send(quest,5,"quest",4).applied==1);
    quest.disconnect(8,&travel);
    CHECK(base.admit(8,1,manifest,&travel));
    CHECK(base.baseline_ready(8,7));
    CHECK(send(base,1,"base",3).applied==0);
    CHECK(send(base,6,"base",3).applied==1);
    CHECK(actors==std::vector<uint64_t>({3,4,4,3}));
    // A fast copy waits behind a gap. Two orders are still queued when the guest leaves.
    CHECK(send(base,10,"base",3).applied==0 && base.pending(8)==1);
    base.disconnect(8,&travel);
    travel.retire(7);
    travel.retire(8);
    CHECK(quest.admit(8,1,manifest,&travel) && quest.baseline_ready(8,7));
    quest.disconnect(8,&travel);
    CHECK(base.admit(8,1,manifest,&travel) && base.baseline_ready(8,7));
    auto returned=send(base,9,"base",3);
    CHECK(returned.acknowledged==10 && returned.applied==1 && returned.rejected.size()==1);
    CHECK(send(base,11,"base",3).applied==1);
    CHECK(actors.size()==6);
    // A long session can leave the destination's initial receive window far behind.
    for (uint64_t i=12;i<=InputWindow+20;++i) CHECK(send(base,i,"base",3).applied==1);
    base.disconnect(8,&travel);
    CHECK(quest.admit(8,1,manifest,&travel) && quest.baseline_ready(8,7));
    quest.grant(3,2);
    auto other=send(quest,InputWindow+21,"quest",3);
    CHECK(other.applied==0 && other.rejected.size()==1 && other.rejected[0]==Reject::Ownership);
    CHECK(send(quest,InputWindow+22,"quest",4).applied==1);
    // A real disconnect ends the stream, even if a slot is reused.
    quest.disconnect(8);
    CHECK(quest.admit(8,1,manifest) && quest.baseline_ready(8,7));
    CHECK(send(quest,1,"quest",4).applied==1);
}

EI_TEST_CASE(coopAcceptedExitEffects,"Exit state follows accepted command order, never packet arrival") {
    using namespace ei::coop;
    Manifest manifest{1,"campaign","content","rules"};Authority host(manifest);
    CHECK(host.admit(8,1,manifest));CHECK(host.begin_world(2,"zone",{0,0,100,100}));
    host.grant(3,1);host.grant(4,0);host.allow_world_commands();CHECK(host.baseline_ready(8,2));
    ei::lmp::PlayerExit exit;exit.armed=7;
    auto allowed=[](Player,const Command&){return true;};
    auto apply=[&](Player,const Command& c){if(c.action==Action::Move)ei::lmp::armExit(exit,int(c.x),true,true);};
    Envelope e{2,2,"zone",{Action::Move,3,9,1,false}};
    CHECK(host.receive(8,e,allowed,apply).applied==0 && exit.armed==7);
    e.sequence=1;e.command.x=8;
    CHECK(host.receive(8,e,allowed,apply).applied==2 && exit.armed==9);
    e.command.x=6;CHECK(host.receive(8,e,allowed,apply).applied==0 && exit.armed==9);
    e.sequence=3;e.epoch=1;CHECK(host.receive(8,e,allowed,apply).applied==0 && exit.armed==9);
    e.sequence=4;e.epoch=2;e.command.actor=4;
    CHECK(host.receive(8,e,allowed,apply).applied==0 && exit.armed==9);
    e.sequence=5;e.command.actor=3;
    CHECK(host.receive(8,e,[](Player,const Command&){return false;},apply).applied==0 && exit.armed==9);
    e.sequence=6;e.command.action=Action::DirectMove;e.command.x=0;e.command.y=0;
    CHECK(host.receive(8,e,allowed,apply).applied==1 && exit.armed==9);
}

EI_TEST_CASE(coopCompatibilityReplica,"Coop compatibility and current baseline snapshot fences") {
    using namespace ei::coop;
    Manifest host{1,"cursed_lands","content","rules"},guest=host;
    CHECK(compatible(host,guest)==Compatibility::Match);
    guest.protocol=2;CHECK(compatible(host,guest)==Compatibility::Protocol);guest=host;
    guest.campaign="lost_in_astral";CHECK(compatible(host,guest)==Compatibility::Campaign);guest=host;
    guest.content="other";CHECK(compatible(host,guest)==Compatibility::Content);guest=host;
    guest.rules="other";CHECK(compatible(host,guest)==Compatibility::Rules);
    ReplicaFence replica;CHECK(!replica.snapshot(1,1));CHECK(replica.prepare(1));
    CHECK(!replica.snapshot(1,2));CHECK(!replica.baseline(2,1));CHECK(replica.baseline(1,10));
    CHECK(!replica.snapshot(1,9));CHECK(!replica.snapshot(1,10));CHECK(replica.snapshot(1,11));
    CHECK(replica.prepare(2));CHECK(!replica.ready());CHECK(!replica.snapshot(1,999));
    CHECK(!replica.baseline(1,999));CHECK(replica.baseline(2,1));CHECK(!replica.snapshot(1,999));CHECK(replica.snapshot(2,2));
}

EI_TEST_CASE(coopJoinBaseline,"Coop admitted peer still waits current baseline and malformed input is bounded") {
    using namespace ei::coop;
    Manifest manifest{1,"cursed_lands","content","rules"};Authority host(manifest);
    CHECK(host.admit(7,1,manifest));CHECK(host.begin_world(1,"gz1g",{0,0,10,10}));host.grant(5,1);host.allow_world_commands();
    int calls=0;auto allowed=[](Player,const Command&){return true;};auto apply=[&](Player,const Command&){++calls;};
    Envelope e{1,1,"gz1g",{Action::Move,5,1,1,false}};
    auto received=host.receive(7,e,allowed,apply);CHECK(received.acknowledged==1 && received.applied==0 && received.rejected.size()==1 && received.rejected[0]==Reject::Loading);
    CHECK(!host.baseline_ready(7,0));CHECK(!host.baseline_ready(7,2));CHECK(host.baseline_ready(7,1));
    e.sequence=2;CHECK(host.receive(7,e,allowed,apply).applied==1 && calls==1);
    e.sequence=3;e.zone=std::string(129,'x');received=host.receive(7,e,allowed,apply);
    CHECK(received.malformed && received.acknowledged==2 && host.pending(7)==0 && calls==1);
}

EI_TEST_CASE(coopTacticalPadOrders,"Coop tactical stick controls the owned leader and releases in order") {
    using namespace ei::coop;
    Manifest manifest{2,"cursed_lands","content","pad"};
    Authority host(manifest);
    CHECK(host.admit(7,1,manifest));
    CHECK(host.begin_world(1,"zone",{0,0,10,10}));
    host.grant(3,1);
    host.grant(4,0);
    host.allow_world_commands();
    CHECK(host.baseline_ready(7,1));
    const auto allow=[](Player,const Command&){return true;};
    std::vector<Action> applied;
    const auto apply=[&](Player,const Command& command){applied.push_back(command.action);};
    Envelope input{1,1,"zone",{Action::PadWalk,3,-1,0,false}};
    CHECK(host.receive(7,input,allow,apply).applied==1);
    input.sequence=2;
    input.command.x=3;
    CHECK(host.receive(7,input,allow,apply).rejected==std::vector<Reject>{Reject::Position});
    input.sequence=3;
    input.command.action=Action::PadRelease;
    input.command.actor=4;
    CHECK(host.receive(7,input,allow,apply).rejected==std::vector<Reject>{Reject::Ownership});
    input.sequence=4;
    input.command.actor=3;
    CHECK(host.receive(7,input,allow,apply).applied==1);
    CHECK(applied.size()==2 && applied[0]==Action::PadWalk && applied[1]==Action::PadRelease);
}

EI_TEST_CASE(coopCombatIntents,"Coop typed combat preserves host payload and exact-once payment boundary") {
    using namespace ei::coop;
    Manifest manifest{2,"cursed_lands","content","combat-v2"}; Authority host(manifest);
    CHECK(host.admit(9,1,manifest)); CHECK(host.begin_world(1,"gz1g",{0,0,100,100})); host.grant(10,1);host.grant(20,0);host.allow_world_commands(); CHECK(host.baseline_ready(9,1));
    std::vector<Command> applied; int gameplayCalls=0;
    auto allowed=[&](Player player,const Command&){++gameplayCalls;return player==1;};
    auto apply=[&](Player,const Command& cmd){applied.push_back(cmd);};
    Command attack; attack.action=Action::Attack;attack.actor=10;attack.target=20;attack.aim=4;attack.run=true;
    Envelope e{1,1,"gz1g",attack}; CHECK(host.receive(9,e,allowed,apply).applied==1);
    CHECK(applied.size()==1 && applied[0].target==20 && applied[0].aim==4 && applied[0].run);
    CHECK(host.receive(9,e,allowed,apply).applied==0 && applied.size()==1);
    Command spell;spell.action=Action::Cast;spell.actor=10;spell.target=20;spell.spell="healing";spell.inPlace=true;spell.x=5;spell.y=6;
    e={3,1,"gz1g",spell};CHECK(host.receive(9,e,allowed,apply).applied==0);e.sequence=2;e.command=attack;CHECK(host.receive(9,e,allowed,apply).applied==2);
    CHECK(applied.size()==3 && applied[2].spell=="healing" && applied[2].target==20 && applied[2].inPlace);
    e.sequence=4;e.command.actor=20;auto bad=host.receive(9,e,allowed,apply);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Ownership && applied.size()==3);
    e.sequence=5;e.command=attack;e.command.target=10;bad=host.receive(9,e,allowed,apply);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Target);
    e.sequence=6;e.command=attack;e.command.aim=6;bad=host.receive(9,e,allowed,apply);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Aim);
    e.sequence=7;e.command=spell;e.command.spell.clear();bad=host.receive(9,e,allowed,apply);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Spell);
    e.sequence=8;e.command=spell;e.command.x=std::numeric_limits<double>::infinity();bad=host.receive(9,e,allowed,apply);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Position);
    e.sequence=9;e.command=spell;bad=host.receive(9,e,[](Player,const Command&){return false;},apply);CHECK(bad.acknowledged==9 && bad.rejected.size()==1 && bad.rejected[0]==Reject::Gameplay && applied.size()==3);
    e.sequence=10;e.command=spell;e.command.spell=std::string(129,'s');bad=host.receive(9,e,allowed,apply);CHECK(bad.malformed && bad.acknowledged==9 && host.pending(9)==0);
    CHECK(gameplayCalls==3); // no duplicate/refusal reached host AI or payment
}

EI_TEST_CASE(coopAdmissionReasons,"Coop admission diagnostics preserve every refusal and never admit on query") {
    using namespace ei::coop;Manifest expected{2,"cursed_lands","content","rules"};Authority host(expected);
    CHECK(host.expected_manifest().protocol==2 && host.expected_manifest().rules==expected.rules);
    CHECK(host.admission_status(1,1,expected)==Admission::Accepted && host.peers()==1);
    CHECK(host.admission_status(0,1,expected)==Admission::InvalidConnection);CHECK(!host.admit(0,1,expected));
    CHECK(host.admission_status(1,0,expected)==Admission::InvalidPlayer);CHECK(!host.admit(1,0,expected));
    auto changed=expected;changed.protocol=1;CHECK(host.admission_status(1,1,changed)==Admission::Protocol && !host.admit(1,1,changed));
    changed=expected;changed.campaign="other";CHECK(host.admission_status(1,1,changed)==Admission::Campaign && !host.admit(1,1,changed));
    changed=expected;changed.content="other";CHECK(host.admission_status(1,1,changed)==Admission::Content && !host.admit(1,1,changed));
    changed=expected;changed.rules="other";CHECK(host.admission_status(1,1,changed)==Admission::Rules && !host.admit(1,1,changed));
    CHECK(host.peers()==1 && host.admit(1,1,expected));
    CHECK(host.admission_status(1,2,expected)==Admission::DuplicateConnection && !host.admit(1,2,expected));
    CHECK(host.admission_status(2,1,expected)==Admission::DuplicatePlayer && !host.admit(2,1,expected));
    for(unsigned player=2;player<6;++player)CHECK(host.admit(player,player,expected));
    CHECK(host.peers()==6 && host.admission_status(6,6,expected)==Admission::Capacity && !host.admit(6,6,expected));
    CHECK(std::string(admissionName(Admission::Protocol))=="protocol");
}

EI_TEST_CASE(coopDirectIntents,"Coop direct control: steering, look, strikes and release with their own bounds") {
    using namespace ei::coop;
    Manifest manifest{2,"cursed_lands","content","direct-v1"}; Authority host(manifest);
    CHECK(host.admit(9,1,manifest)); CHECK(host.begin_world(1,"gz1g",{0,0,100,100})); host.grant(10,1);host.grant(20,0);host.allow_world_commands(); CHECK(host.baseline_ready(9,1));
    std::vector<Command> applied;
    auto allowed=[](Player,const Command&){return true;};
    auto apply=[&](Player,const Command& cmd){applied.push_back(cmd);};
    uint64_t seq=0;
    auto send=[&](Command c){Envelope e{++seq,1,"gz1g",c};return host.receive(9,e,allowed,apply);};
    // A steer is a direction, not a place: it is not held to the world's bounds, only to its length.
    Command steer;steer.action=Action::DirectMove;steer.actor=10;steer.x=-0.6;steer.y=0.8;steer.aim=2700;steer.run=true;
    CHECK(send(steer).applied==1 && applied.back().aim==2700 && applied.back().run && applied.back().x==-0.6);
    Command stop=steer;stop.x=stop.y=0;stop.aim=-1;CHECK(send(stop).applied==1);
    Command far=steer;far.x=3;auto bad=send(far);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Position);
    Command turned=steer;turned.aim=3600;bad=send(turned);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Aim);
    Command nan=steer;nan.y=std::numeric_limits<double>::quiet_NaN();bad=send(nan);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Position);
    // A strike needs a direction and a part -1..5; no target.
    Command strike;strike.action=Action::DirectAttack;strike.actor=10;strike.x=0;strike.y=1;strike.aim=3;
    CHECK(send(strike).applied==1 && applied.back().action==Action::DirectAttack && applied.back().aim==3);
    Command weak=strike;weak.y=0.2;bad=send(weak);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Position);
    Command part=strike;part.aim=6;bad=send(part);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Aim);
    Command release;release.action=Action::DirectRelease;release.actor=10;CHECK(send(release).applied==1);
    // Another player's actor stays refused.
    Command other=steer;other.actor=20;bad=send(other);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Ownership);
    CHECK(applied.size()==4);
    Command look;
    look.action=Action::DirectLook; look.actor=10; look.aim=2800;
    CHECK(send(look).rejected==std::vector<Reject>{Reject::Position});
    look.hasView=true; look.viewDirection={0,1,0};
    CHECK(send(look).applied==1 && applied.back().action==Action::DirectLook);
    look.actor=20;
    CHECK(send(look).rejected==std::vector<Reject>{Reject::Ownership});
    look.actor=10; look.aim=-1;
    CHECK(send(look).rejected==std::vector<Reject>{Reject::Aim});
    look.aim=0; look.x=.5;
    CHECK(send(look).rejected==std::vector<Reject>{Reject::Position});
    CHECK(applied.size()==5);
}

EI_TEST_CASE(coopSwarmAndFollowIntents,"Coop swarm move and follow: the guest's forced ground order and follow order (protocol 1010)") {
    using namespace ei::coop;
    Manifest manifest{2,"cursed_lands","content","swarm-v1"}; Authority host(manifest);
    CHECK(host.admit(9,1,manifest)); CHECK(host.begin_world(1,"gz1g",{0,0,100,100})); host.grant(10,1);host.grant(11,1);host.grant(20,0);host.allow_world_commands(); CHECK(host.baseline_ready(9,1));
    std::vector<Command> applied;
    auto allowed=[](Player,const Command&){return true;};
    auto apply=[&](Player,const Command& cmd){applied.push_back(cmd);};
    uint64_t seq=0;
    auto send=[&](Command c){Envelope e{++seq,1,"gz1g",c};return host.receive(9,e,allowed,apply);};
    // Game.forced_on "ctrl" on the ground: a point in the world's bounds and a part -1..5, no target needed.
    Command swarm;swarm.action=Action::Swarm;swarm.actor=10;swarm.x=40;swarm.y=60;swarm.aim=2;swarm.run=true;
    CHECK(send(swarm).applied==1 && applied.back().action==Action::Swarm && applied.back().aim==2 && applied.back().run);
    Command outside=swarm;outside.x=140;auto bad=send(outside);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Position);
    Command part=swarm;part.aim=6;bad=send(part);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Aim);
    // Game.cast_on FOLLOW: another unit to walk after, never none. Follow on the unit itself is game.exe's leader release
    // for the clicked unit of the selection (CommandFollow 0x5d3de0, PAR-f32faf8), so it is admitted.
    Command follow;follow.action=Action::Follow;follow.actor=10;follow.target=20;
    CHECK(send(follow).applied==1 && applied.back().action==Action::Follow && applied.back().target==20);
    Command none=follow;none.target=0;bad=send(none);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Target);
    Command self=follow;self.target=10;CHECK(send(self).applied==1 && applied.back().action==Action::Follow && applied.back().target==10);
    // Another player's unit still cannot be ordered to follow.
    Command other=follow;other.actor=20;other.target=11;bad=send(other);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Ownership);
    follow.action=Action::FormationFollow;
    CHECK(send(follow).applied==1 && applied.back().action==Action::FormationFollow);
    follow.target=follow.actor;bad=send(follow);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Target);
    follow.target=0;bad=send(follow);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Target);
    follow.actor=20;follow.target=11;bad=send(follow);CHECK(bad.rejected.size()==1 && bad.rejected[0]==Reject::Ownership);
    CHECK(applied.size()==4);  // swarm, follow, the self-follow release (PAR-f32faf8), formation follow
}

EI_TEST_CASE(coopDirectCamera,"Coop direct camera: full ray survives ordered admission and invalid views cannot mutate") {
    using namespace ei::coop;
    Manifest m{2,"cursed_lands","content","view"};Authority host(m);
    CHECK(host.admit(9,1,m));CHECK(host.begin_world(1,"gz1g",{0,0,100,100}));host.grant(10,1);host.grant(20,0);host.allow_world_commands();CHECK(host.baseline_ready(9,1));
    std::vector<Command> applied;uint64_t seq=0;
    auto send=[&](Command c){return host.receive(9,{++seq,1,"gz1g",c},[](Player,const Command&){return true;},[&](Player,const Command& c){applied.push_back(c);});};
    Command c;c.action=Action::DirectAttack;c.actor=10;c.x=1;c.hasView=true;c.viewOffset={-3,.2f,1};c.viewDirection={.6f,0,-.8f};
    CHECK(send(c).applied==1);CHECK(applied.back().viewDirection.z==-.8f && applied.back().viewOffset.x==-3);
    c.action=Action::DirectMove;c.x=0;c.aim=0;CHECK(send(c).applied==1); // stationary view renewal
    c.viewOffset.x=13;CHECK(send(c).applied==0);c.viewOffset.x=0;
    c.viewDirection.z=std::numeric_limits<float>::infinity();CHECK(send(c).applied==0);
    c.viewDirection={0,0,0};CHECK(send(c).applied==0);
    c.viewDirection={0,0,1};c.actor=20;CHECK(send(c).applied==0);
    c.actor=10;c.action=Action::Move;CHECK(send(c).applied==0);
    CHECK(applied.size()==2);
}
