#include "../EIFormats_coop_roster.h"
#include "ei_test.h"
#include <type_traits>

namespace {
using namespace ei::cooprost;
Name rosterName(const char* display,const char* key){return {display,key,key};}
Document rosterHistory(int count=8) {
    Document doc;doc.characters.push_back({Host,rosterName("Host","host"),"Human Hero",true});
    for(int i=1;i<=count;++i) {
        const auto name="old"+std::to_string(i);
        doc.characters.push_back({Owner{i},{name,name,name},"Mercenary",true});
    }
    return doc;
}
Unit rosterUnit(uint64_t id,uint64_t epoch,Owner owner,Role role=Role::Hero,uint32_t ordinal=0) {
    Unit unit;unit.entity=id;unit.epoch=epoch;unit.durable=owner;unit.role=role;unit.ordinal=ordinal;return unit;
}
}

EI_TEST_CASE(coopRosterDurableOwnerNine,"Coop roster eight reserved names allocate owner9 into connected seat1") {
    Kernel kernel(rosterHistory(),Connection{1},6,Scope{11});CHECK(kernel.valid());
    auto plan=kernel.plan(rosterName("New","new"));CHECK(plan.valid() && plan.owner()==Owner{9});
    const auto joined=kernel.admit(Connection{42},plan);
    CHECK(joined.status==Admission::Accepted && joined.owner==Owner{9} && joined.seat.value==1);
    CHECK(kernel.authenticatedOwner(Connection{1})==std::optional<Owner>{Host});
    CHECK(kernel.authenticatedOwner(Connection{42})==std::optional<Owner>{Owner{9}});
    CHECK(!kernel.authenticatedOwner(Connection{9})); // Owner9 is not transport peer9.
    struct LocalController {int id=0;};const LocalController hostUI{},guestUI{};
    CHECK(hostUI.id==0 && guestUI.id==0);CHECK(Host!=Owner{9});
    static_assert(!std::is_convertible<LocalController,Owner>::value,"local input identity must not become authority");
    static_assert(!std::is_convertible<Connection,Owner>::value,"transport handle must not become owner");
    CHECK(!kernel.authenticatedOwner(Connection{0}));
    CHECK(kernel.admit(Connection{0},kernel.plan(rosterName("Other","other"))).status==Admission::InvalidConnection);
}
EI_TEST_CASE(coopRosterCapacity,"Coop roster six connected including host refuses seventh without losing reserved owners") {
    Kernel kernel(rosterHistory(),Connection{1},6,Scope{12});
    for(int i=0;i<5;++i) {
        const auto key="new"+std::to_string(i);const auto joined=kernel.admit(Connection{uint64_t(20+i)},kernel.plan({key,key,key}));
        CHECK(joined.status==Admission::Accepted);CHECK(joined.owner==Owner{9+i});CHECK(joined.seat.value==1+i);
        CHECK(kernel.captureCharacter({joined.owner,{key,key,key},"Mercenary",true}));
    }
    CHECK(kernel.peers().size()==6);
    const auto revision=kernel.revision();const auto denied=kernel.admit(Connection{99},kernel.plan(rosterName("Seventh","seventh")));
    CHECK(denied.status==Admission::Capacity && kernel.revision()==revision && kernel.peers().size()==6);
    CHECK(kernel.disconnect(Connection{21}));
    const auto replacement=kernel.admit(Connection{99},kernel.plan(rosterName("Next","next")));
    CHECK(replacement.status==Admission::Accepted && replacement.seat.value==2 && replacement.owner==Owner{14});
    // A connected seat can be reused. The eight named saved owners are not clamped into it.
    CHECK(character(kernel.document(),Owner{8}) && character(kernel.document(),Owner{8})->name.display=="old8");
    Kernel alone(rosterHistory(),Connection{0},1,Scope{13});CHECK(alone.valid());CHECK(alone.peers().size()==1);
    CHECK(alone.admit(Connection{8},alone.plan(rosterName("Guest","guest"))).status==Admission::Capacity);
}
EI_TEST_CASE(coopRosterSourceSlot,"Coop roster source slot rule preserves insertion order default titles and whitespace") {
    auto doc=rosterHistory(2);std::map<Connection,Binding> peers{{Connection{1},{Host,Seat{0},rosterName("Host","host")}}};
    CHECK(sourceSlot(doc,peers,"new")==std::optional<Owner>{Owner{3}});
    CHECK(sourceSlot(doc,peers,"old2")==std::optional<Owner>{Owner{2}});
    peers.emplace(Connection{70},Binding{Owner{2},Seat{1},rosterName("old2","old2")});
    CHECK(sourceSlot(doc,peers,"old2")==std::optional<Owner>{Owner{3}});
    doc.characters[1].name={"Mercenary","mercenary","mercenary"};
    CHECK(!namedOrphan(doc.characters[1]));CHECK(sourceSlot(doc,peers,"new")==std::optional<Owner>{Owner{1}});
    doc.characters[1].name={"mercenary","mercenary","mercenary"};CHECK(namedOrphan(doc.characters[1]));
    CHECK(sourceSlot(doc,peers,"new")==std::optional<Owner>{Owner{3}});
    doc.characters[1].name={" old "," old ","old"};
    CHECK(sourceSlot(doc,peers,"old")==std::optional<Owner>{Owner{3}});
    doc.characters.insert(doc.characters.begin()+1,{Owner{9},rosterName("old1","old1"),"Mercenary",true});
    doc.characters[2].name=rosterName("old1","old1");
    CHECK(sourceSlot(doc,peers,"old1")==std::optional<Owner>{Owner{9}}); // source Dictionary order, not numeric sort.
}
EI_TEST_CASE(coopRosterBorrowedPlan,"Coop roster stale foreign and fabricated plans cannot grant command ownership") {
    Kernel a(rosterHistory(),Connection{1},6,Scope{101}),b(rosterHistory(),Connection{1},6,Scope{102});
    Kernel::Plan fabricated;CHECK(a.admit(Connection{42},fabricated).status==Admission::InvalidPlan);
    const auto borrowed=b.plan(rosterName("Guest","guest"));CHECK(a.admit(Connection{42},borrowed).status==Admission::InvalidPlan);
    const auto pending=a.plan(rosterName("Pending","pending"));
    CHECK(a.admit(Connection{43},a.plan(rosterName("First","first"))).status==Admission::Accepted);
    CHECK(a.admit(Connection{42},pending).status==Admission::InvalidPlan);
    CHECK(a.admit(Connection{43},a.plan(rosterName("Duplicate","duplicate"))).status==Admission::DuplicateConnection);
}
EI_TEST_CASE(coopRosterWorkerAndSnapshot,"Coop roster worker peer1 is not host and durable snapshot excludes live connections") {
    auto doc=rosterHistory();doc.tallies.push_back({"old8","tally8","old8",Owner{8},4,false});
    Kernel worker(doc,Connection{42},6,Scope{202});
    CHECK(worker.authenticatedOwner(Connection{42})==std::optional<Owner>{Host});
    const auto joined=worker.admit(Connection{1},worker.plan(rosterName("old8","old8")));
    CHECK(joined.status==Admission::Accepted && joined.owner==Owner{8} && joined.seat.value==1);
    CHECK(worker.authenticatedOwner(Connection{1})==std::optional<Owner>{Owner{8}});
    CHECK(worker.document().tallies[0].active);
    auto saved=durableSnapshot(worker.document());
    CHECK(!saved.tallies[0].active && worker.document().tallies[0].active);
    CHECK(saved.tallies[0].sequence==4 && saved.tallies[0].sid=="tally8");
    Kernel resumed(saved,Connection{100},6,Scope{203});
    CHECK(resumed.peers().size()==1 && !resumed.authenticatedOwner(Connection{1}));
    CHECK(resumed.plan(rosterName("Renamed","renamed"),{{"tally8",4}}).owner()==Owner{8});
    CHECK(!Kernel(doc,Connection{1},0,Scope{1}).valid());
    CHECK(!Kernel(doc,Connection{1},7,Scope{1}).valid());
    CHECK(!Kernel(doc,Connection{1},6,Scope{}).valid());
    saved.characters.push_back({Owner{-2},rosterName("Bad","bad"),"Mercenary",true});
    CHECK(!validDocument(saved));
}
EI_TEST_CASE(coopRosterDeathDisconnectRegrant,"Coop roster death keeps owner disconnect revokes commands and reconnect regrants actual identity") {
    auto doc=rosterHistory(8);doc.characters.push_back({Owner{9},rosterName("Guest","guest"),"Mercenary",true});
    Kernel kernel(doc,Connection{1},6,Scope{103});CHECK(kernel.beginWorld(1));
    const auto joined=kernel.admit(Connection{42},kernel.plan(rosterName("Guest","guest")));CHECK(joined.owner==Owner{9});
    CHECK(kernel.attach(rosterUnit(900,1,Owner{9})));CHECK(kernel.ownsLivingUnit(Connection{42},900,1));
    CHECK(!kernel.ownsLivingUnit(Connection{1},900,1));CHECK(!kernel.ownsLivingUnit(Connection{9},900,1));
    CHECK(kernel.setAlive(900,1,false));CHECK(kernel.units().at(900).command==Owner{9});CHECK(!kernel.ownsLivingUnit(Connection{42},900,1));
    CHECK(kernel.disconnect(Connection{42}));
    const auto& orphan=kernel.units().at(900);CHECK(orphan.command==Uncontrolled && orphan.orphan==Owner{9} && orphan.durable==Owner{9} && orphan.control==Control::Follow);
    CHECK(!kernel.ownsLivingUnit(Connection{42},900,1));CHECK(character(kernel.document(),Owner{9}));
    const auto restored=kernel.admit(Connection{77},kernel.plan(rosterName("Guest","guest")));CHECK(restored.owner==Owner{9});
    CHECK(kernel.units().size()==1 && kernel.units().at(900).command==Owner{9} && kernel.units().at(900).orphan==Uncontrolled);
    CHECK(!kernel.ownsLivingUnit(Connection{77},900,1));CHECK(kernel.setAlive(900,1,true));CHECK(kernel.ownsLivingUnit(Connection{77},900,1));
    CHECK(!kernel.ownsLivingUnit(Connection{42},900,1));CHECK(!kernel.disconnect(Connection{1}));
}
EI_TEST_CASE(coopRosterCheckpointRename,"Coop roster checkpoint return proves exactly one inactive reserved character") {
    auto doc=rosterHistory();doc.tallies.push_back({"old8","tally8","old8",Owner{8},4,false});
    Kernel kernel(doc,Connection{1},6,Scope{104});
    const auto plan=kernel.plan(rosterName("Renamed","renamed"),{{"tally8",4}});
    CHECK(plan.returnStatus()==ReturnStatus::Match && plan.owner()==Owner{8});
    const auto result=kernel.admit(Connection{42},plan);CHECK(result.status==Admission::Accepted && result.kind==JoinKind::CheckpointRename && result.owner==Owner{8});
    CHECK(kernel.document().tallies[0].key=="renamed");CHECK(character(kernel.document(),Owner{8})->name.display=="Renamed");
    CHECK(kernel.disconnect(Connection{42}));
    const auto again=kernel.admit(Connection{55},kernel.plan(rosterName("Renamed","renamed")));CHECK(again.owner==Owner{8});
    CHECK(character(kernel.document(),Owner{7})->name.display=="old7");
}
EI_TEST_CASE(coopRosterLentDependent,"Coop roster lent dependents separate durable owner from active command controller") {
    auto doc=rosterHistory();doc.characters.push_back({Owner{9},rosterName("Guest","guest"),"Mercenary",true});
    Kernel kernel(doc,Connection{1},6,Scope{201});CHECK(kernel.beginWorld(1));
    auto lent=rosterUnit(902,1,Owner{9},Role::Mercenary);lent.command=Host;lent.lent=Owner{9};lent.heroTagged=true;
    CHECK(kernel.attach(lent));CHECK(kernel.units().at(902).durable==Owner{9} && kernel.units().at(902).command==Host);
    CHECK(kernel.ownsLivingUnit(Connection{1},902,1));CHECK(!kernel.ownsLivingUnit(Connection{9},902,1));
    const auto guest=kernel.admit(Connection{77},kernel.plan(rosterName("Guest","guest")));CHECK(guest.owner==Owner{9});
    CHECK(kernel.units().at(902).command==Owner{9} && kernel.units().at(902).durable==Owner{9} && kernel.units().at(902).lent==Uncontrolled);
    CHECK(!kernel.ownsLivingUnit(Connection{1},902,1));CHECK(kernel.ownsLivingUnit(Connection{77},902,1));
    auto invalid=rosterUnit(903,1,Owner{8},Role::Story);invalid.command=Host;invalid.lent=Owner{8};CHECK(!kernel.attach(invalid));
}
EI_TEST_CASE(coopRosterBadReturn,"Coop roster ambiguous stale active replaced and missing returns never borrow old character") {
    auto doc=rosterHistory();doc.tallies.push_back({"old8","tally8","old8",Owner{8},4,false});
    const std::map<Connection,Binding> peers{{Connection{1},{Host,Seat{0},rosterName("Host","host")}}};
    CHECK(resolveRenamed(doc,peers,"new",{}).status==ReturnStatus::NoEvidence);
    CHECK(resolveRenamed(doc,peers,"new",{{"tally8",3}}).status==ReturnStatus::StaleReceipt);
    auto changed=doc;changed.tallies[0].active=true;CHECK(resolveRenamed(changed,peers,"new",{{"tally8",4}}).status==ReturnStatus::ActiveOwner);
    auto connected=peers;connected.emplace(Connection{55},Binding{Owner{8},Seat{1},rosterName("old8","old8")});
    CHECK(resolveRenamed(doc,connected,"new",{{"tally8",4}}).status==ReturnStatus::ActiveOwner);
    changed=doc;changed.characters.back().primaryPresent=false;CHECK(resolveRenamed(changed,peers,"new",{{"tally8",4}}).status==ReturnStatus::MissingCharacter);
    changed=doc;changed.characters.back().name.key="replaced";CHECK(resolveRenamed(changed,peers,"new",{{"tally8",4}}).status==ReturnStatus::ReplacedCharacter);
    changed=doc;changed.tallies.push_back({"other","other-tally","other",Owner{8},4,false});
    CHECK(resolveRenamed(changed,peers,"new",{{"tally8",4}}).status==ReturnStatus::AmbiguousOwner);
    changed=doc;changed.tallies.push_back({"old7","tally7","old7",Owner{7},2,false});
    CHECK(resolveRenamed(changed,peers,"new",{{"tally8",4},{"tally7",2}}).status==ReturnStatus::AmbiguousTally);
    Kernel kernel(changed,Connection{1},6,Scope{105});
    const auto plan=kernel.plan(rosterName("New","new"),{{"tally8",4},{"tally7",2}});
    CHECK(plan.returnStatus()==ReturnStatus::AmbiguousTally && plan.owner()==Owner{9});
    CHECK(kernel.admit(Connection{42},plan).owner==Owner{9}); // Source fallback may join fresh; it cannot reclaim7/8.
    CHECK(kernel.document().tallies[0].key=="old8" && kernel.document().tallies[1].key=="old7");
}
EI_TEST_CASE(coopRosterWorldAndRole,"Coop roster world fences preserve durable records and explicit roles/order") {
    Kernel kernel(rosterHistory(),Connection{1},6,Scope{106});const auto joined=kernel.admit(Connection{42},kernel.plan(rosterName("New","new")));CHECK(joined.owner==Owner{9});
    CHECK(kernel.beginWorld(3));
    auto second=rosterUnit(20,3,Owner{9},Role::Mercenary,1);second.inRoster=second.heroTagged=true;
    auto first=rosterUnit(21,3,Owner{9},Role::Hero,0);first.inRoster=first.heroTagged=true;
    auto controlled=rosterUnit(22,3,Owner{9},Role::Npc); // actual controlled non-roster unit, never guessed Hero.
    auto foreign=rosterUnit(10,3,Host,Role::Hero);foreign.heroTagged=true;
    auto npc=rosterUnit(12,3,Host,Role::Npc);
    CHECK(kernel.attach(second));CHECK(kernel.attach(first));CHECK(kernel.attach(controlled));CHECK(kernel.attach(foreign));CHECK(kernel.attach(npc));
    CHECK(kernel.faces(Owner{9})==std::vector<uint64_t>({21,20,22,10}));
    CHECK(kernel.faces(Owner{9},false)==std::vector<uint64_t>({21,20,22}));
    CHECK(!kernel.attach(rosterUnit(99,2,Owner{9})));CHECK(!kernel.ownsLivingUnit(Connection{42},20,2));
    CHECK(!kernel.attach(second));CHECK(!kernel.attach(rosterUnit(99,3,Owner{123})));CHECK(!kernel.beginWorld(3));
    CHECK(kernel.beginWorld(4));CHECK(kernel.units().empty());CHECK(kernel.authenticatedOwner(Connection{42})==std::optional<Owner>{Owner{9}});
    CHECK(character(kernel.document(),Owner{8}));CHECK(!kernel.ownsLivingUnit(Connection{42},20,3));
}
EI_TEST_CASE(coopRosterUnicodeValues,"Coop roster Unicode owner alias values never collapse into prototype or numeric seat") {
    auto doc=rosterHistory(0);doc.characters.push_back({Owner{9000000000LL},{"Гость üЖ","гость üж","гость üж"},"Mercenary",true});
    Kernel kernel(doc,Connection{1},6,Scope{107});CHECK(kernel.valid());
    const auto result=kernel.admit(Connection{42},kernel.plan({"Гость üЖ","гость üж","гость üж"}));
    CHECK(result.owner==Owner{9000000000LL} && result.seat.value==1 && result.kind==JoinKind::SameNameReservation);
}
EI_TEST_CASE(coopRosterLegacyMigration,"Coop roster legacy solo bytes stay unchanged and absent ownership is never inferred") {
    ArchiveInput archive{ArchiveKind::LegacySolo,{'G','V','A','S',0,1,0,255,17,0},{}};const auto before=archive.bytes;
    auto solo=migration(archive,LoadIntent::Solo);CHECK(solo.decision==Migration::PreserveSolo && !solo.roster && !solo.writesSource);
    CHECK(solo.soloPayload==before);if(!solo.soloPayload.empty())solo.soloPayload[0]=0;CHECK(archive.bytes==before);
    const auto resume=migration(ArchiveKind::LegacySolo,LoadIntent::ResumeCoop);CHECK(resume.decision==Migration::NeedsExplicitNewSession && !resume.roster && !resume.writesSource);
    const auto unknown=migration(ArchiveKind::LegacyUnknown,LoadIntent::ResumeCoop);CHECK(unknown.decision==Migration::NeedsExplicitNewSession && !unknown.roster);
    CHECK(archive.bytes==before); // opaque archive data is passed through, never guessed from body count.
    auto doc=rosterHistory();auto current=migration(ArchiveKind::VersionedRoster,LoadIntent::ResumeCoop,doc);CHECK(current.decision==Migration::ReadyRoster && current.roster && !current.writesSource);
    current.roster->characters[1].name.display="copy changed";CHECK(doc.characters[1].name.display=="old1");
    doc.schema=99;const auto future=migration(ArchiveKind::VersionedRoster,LoadIntent::ResumeCoop,doc);CHECK(future.decision==Migration::UnsupportedSchema && !future.roster && !future.writesSource);
    doc=rosterHistory();doc.characters.push_back(doc.characters[1]);const auto duplicate=migration(ArchiveKind::VersionedRoster,LoadIntent::ResumeCoop,doc);CHECK(duplicate.decision==Migration::InvalidRoster && !duplicate.roster);
}

EI_TEST_CASE(coopRosterReplaceTransport,"Coop roster reconnect at capacity keeps the original owner, seat and body") {
    Kernel kernel(rosterHistory(0),Connection{0},2,Scope{108});
    const auto guest=kernel.admit(Connection{41},kernel.plan(rosterName("Guest","guest")));
    CHECK(guest.status==Admission::Accepted);
    CHECK(kernel.beginWorld(1));
    CHECK(kernel.attach(rosterUnit(20,1,guest.owner)));
    CHECK(!kernel.replaceTransport(Connection{0},Connection{42}));
    CHECK(!kernel.replaceTransport(Connection{41},Connection{0}));
    CHECK(!kernel.replaceTransport(Connection{42},Connection{43}));
    CHECK(kernel.ownsLivingUnit(Connection{41},20,1));
    CHECK(kernel.replaceTransport(Connection{41},Connection{42}));
    CHECK(kernel.peers().size()==2);
    CHECK(!kernel.authenticatedOwner(Connection{41}));
    CHECK(kernel.authenticatedOwner(Connection{42})==guest.owner);
    CHECK(kernel.peers().at(Connection{42}).seat.value==guest.seat.value);
    CHECK(kernel.ownsLivingUnit(Connection{42},20,1));
    CHECK(kernel.admit(Connection{43},kernel.plan(rosterName("Guest","guest"))).status==Admission::Capacity);
}
