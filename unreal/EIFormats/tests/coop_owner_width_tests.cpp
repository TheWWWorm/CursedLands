#include "../EIFormats_coop.h"
#include "../EIFormats_coop_hud.h"
#include "../EIFormats_coop_views.h"
#include "ei_test.h"
#include <limits>
#include <type_traits>

namespace {
constexpr int64_t durableOwner=9000000000LL;
ei::unitview::Record durableView(int64_t owner) {
    ei::unitview::Record view;view.identity={49,7,1,0};view.identity.owner=static_cast<decltype(view.identity.owner)>(owner);
    view.alive=view.visible=view.party=true;view.maxHealth=40;view.health=30;
    view.maxStamina=50;view.stamina=25;view.enabledActions=15;view.spells={{"heal",true}};return view;
}
ei::coophud::Context durableContext(int64_t owner) {
    ei::coophud::Context context;context.epoch=7;context.player=static_cast<decltype(context.player)>(owner);context.ready=true;return context;
}
}
EI_TEST_CASE(coopDurableOwnerCommand,"Coop signed64 durable owner survives authority dispatch without seat or connection narrowing") {
    using namespace ei::coop;
    CHECK(sizeof(Player)==8 && std::is_signed<Player>::value);
    Manifest manifest{4,"campaign","content","rules"};Authority core(manifest);
    const Player owner=static_cast<Player>(durableOwner);
    CHECK(core.admit(42,owner,manifest));CHECK(!core.admit(43,static_cast<Player>(-1),manifest));
    CHECK(core.begin_world(7,"zone",{0,0,100,100}));core.grant(49,owner);core.grant(1,0);
    core.allow_world_commands();CHECK(core.baseline_ready(42,7));
    Player observed=-1;CHECK(core.owner(49,observed));CHECK(observed==durableOwner);
    int calls=0;auto allowed=[&](Player player,const Command&){CHECK(player==durableOwner);return true;};
    auto apply=[&](Player player,const Command&){CHECK(player==durableOwner);++calls;};
    Envelope value{1,7,"zone",{Action::Move,49,12,13,false}};
    CHECK(core.receive(42,value,allowed,apply).applied==1);CHECK(calls==1);
    CHECK(core.receive(42,value,allowed,apply).applied==0);CHECK(calls==1);
    value.sequence=2;value.command.actor=1;
    auto foreign=core.receive(42,value,allowed,apply);CHECK(foreign.rejected==std::vector<Reject>{Reject::Ownership});
    value.sequence=3;value.command.actor=49;value.epoch=6;
    CHECK(core.receive(42,value,allowed,apply).rejected==std::vector<Reject>{Reject::World});CHECK(calls==1);
    CHECK(core.begin_world(8,"zone",{0,0,100,100}));core.grant(49,owner);core.allow_world_commands();
    value.sequence=4;value.epoch=8;CHECK(core.receive(42,value,allowed,apply).rejected==std::vector<Reject>{Reject::Loading});
    CHECK(core.baseline_ready(42,8));value.sequence=5;CHECK(core.receive(42,value,allowed,apply).applied==1);CHECK(calls==2);
    core.disconnect(42);value.sequence=6;CHECK(!core.receive(42,value,allowed,apply).authenticated);CHECK(calls==2);
}
EI_TEST_CASE(coopDurableOwnerLimits,"Coop signed64 owner limits and six connected capacity are independent") {
    using namespace ei::coop;Manifest manifest{4,"campaign","content","rules"};Authority core(manifest);
    for(Connection c=1;c<=5;++c)CHECK(core.admit(c,static_cast<Player>(durableOwner+c),manifest));
    CHECK(core.peers()==6);CHECK(!core.admit(6,std::numeric_limits<int64_t>::max(),manifest));
    core.disconnect(5);CHECK(core.admit(6,std::numeric_limits<int64_t>::max(),manifest));
    core.grant(49,std::numeric_limits<int64_t>::max());Player owner=-1;CHECK(core.owner(49,owner));CHECK(owner==std::numeric_limits<int64_t>::max());
    core.grant(1,-1);CHECK(!core.owner(1,owner));core.grant(2,0);CHECK(core.owner(2,owner) && owner==0);
}
EI_TEST_CASE(coopDurableOwnerHud,"Coop owned HUD selection and requests retain signed64 identity without owning foreign views") {
    using namespace ei::unitview;
    for(int64_t owner:{int64_t(9),durableOwner,std::numeric_limits<int64_t>::max()}) {
        auto own=durableView(owner),host=durableView(0);host.identity.entity=1;
        CHECK(valid(own));CHECK(canSelectOwned(own,owner,7));CHECK(!canSelectOwned(own,0,7));
        ei::coophud::Selection selection;selection.prepare(durableContext(owner));
        CHECK(selection.select(own));CHECK(!selection.select(host));CHECK(selection.inspect(host));
        CHECK(selection.request(own,ei::coop::Action::Move,nullptr,12,13).has_value());
        CHECK(selection.request(own,ei::coop::Action::Stop).has_value());
        CHECK(selection.request(own,ei::coop::Action::Attack,&host).has_value());
        CHECK(selection.arm(own,"heal"));CHECK(selection.request(own,ei::coop::Action::Cast,&host).has_value());
        selection.prepare(durableContext(owner==9?10:9));CHECK(selection.selected().empty());CHECK(selection.pendingSpell().empty());
    }
    auto none=durableView(-1);CHECK(valid(none));CHECK(!canSelectOwned(none,-1,7));
    none.identity.owner=-2;CHECK(!valid(none));
}
EI_TEST_CASE(coopDurableOwnerMetadata,"Coop durable metadata changes ownership without rewinding independent pose") {
    using namespace ei::coopview;
    Metadata metadata;metadata.entity=49;metadata.epoch=7;metadata.version=1;metadata.owner=durableOwner;
    metadata.maxHealth=40;metadata.maxStamina=50;metadata.party=true;metadata.enabledActions=15;
    Motion motion;motion.entity=49;motion.epoch=7;motion.serial=100;motion.metadata=1;motion.health=30;motion.stamina=25;motion.alive=motion.visible=true;
    Stream stream;CHECK(stream.prepare(7));CHECK(stream.baseline(metadata,motion));if(!stream.read())return;
    motion.serial=101;motion.feet={12,13,14};CHECK(stream.motion(motion)==Decision::Accepted);
    metadata.version=2;metadata.owner=std::numeric_limits<int64_t>::max();CHECK(stream.metadata(metadata)==Decision::Accepted);
    CHECK(stream.read()->identity.owner==std::numeric_limits<int64_t>::max());CHECK(stream.read()->feet==motion.feet);CHECK(stream.motionSerial()==101);
    CHECK(!ei::unitview::canSelectOwned(*stream.read(),durableOwner,7));
    CHECK(ei::unitview::canSelectOwned(*stream.read(),std::numeric_limits<int64_t>::max(),7));
    CHECK(stream.prepare(8));CHECK(!stream.read());CHECK(stream.metadata(metadata)==Decision::NotReady);
    auto next=metadata;next.epoch=8;auto pose=motion;pose.epoch=8;pose.metadata=2;
    CHECK(stream.baseline(next,pose));CHECK(stream.metadata(metadata)==Decision::WrongWorld);
}

EI_TEST_CASE(coopControlledHumanOwner,"Coop controlled-human identity is signed64 current-world and independent of B0 input") {
    using namespace ei::coop;
    const Manifest manifest{4,"campaign","content","rules"};
    for(Player human:{Player(9),Player(9000000000LL),std::numeric_limits<Player>::max()}) {
        Authority core(manifest);Player observed=777;
        CHECK(core.admit(42,human,manifest));CHECK(core.begin_world(7,"zone",{0,0,100,100}));
        core.grant(1,0);core.grant(49,human);core.allow_world_commands();
        CHECK(core.currentPeer(42,human));
        CHECK(core.controlledOwner(49,42,human,7,observed) && observed==human);
        // Ownership/control exists before a baseline acknowledgement. No input
        // can execute through this read-only predicate or bypass its own gate.
        const Envelope input{1,7,"zone",{Action::Move,49,12,13,false}};
        int applied=0;auto allow=[](Player,const Command&){return true;};auto apply=[&](Player,const Command&){++applied;};
        CHECK(core.receive(42,input,allow,apply).rejected==std::vector<Reject>{Reject::Loading});CHECK(applied==0);
        CHECK(core.controlledOwner(49,42,human,7,observed));
        CHECK(!core.controlledOwner(1,42,human,7,observed) && observed==-1);
        CHECK(!core.controlledOwner(49,42,0,7,observed) && observed==-1);
        CHECK(!core.controlledOwner(49,43,human,7,observed) && observed==-1);
        CHECK(!core.controlledOwner(49,42,human,6,observed) && observed==-1);
        CHECK(core.baseline_ready(42,7));CHECK(core.baseline_wait(42));
        CHECK(core.controlledOwner(49,42,human,7,observed));
        core.disconnect(42);CHECK(core.owner(49,observed) && observed==human);
        CHECK(!core.currentPeer(42,human));CHECK(!core.controlledOwner(49,42,human,7,observed) && observed==-1);
        CHECK(core.begin_world(8,"zone",{0,0,100,100}));
        CHECK(!core.controlledOwner(49,42,human,8,observed) && observed==-1);
    }
}
