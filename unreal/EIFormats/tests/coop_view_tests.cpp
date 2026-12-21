#include "../EIFormats_coop_views.h"
#include "ei_test.h"
#include <limits>

namespace {
ei::coopview::Metadata viewMetadata(uint64_t epoch=1,uint64_t version=1) {
    ei::coopview::Metadata meta;meta.entity=49;meta.epoch=epoch;meta.version=version;meta.owner=1;
    meta.name={ei::unitview::NameKind::PrototypeTitle,""};meta.party=true;meta.hasBody=true;
    meta.maxHealth=200;meta.maxStamina=100;meta.radius=65;meta.enabledActions=15;
    for(auto& part:meta.body){part.maximum=100;part.type=2;}
    meta.spells={{"healing",true}};meta.appearance.prototype="human_hero";return meta;
}
ei::coopview::Motion viewMotion(uint64_t epoch=1,uint64_t metadata=1,uint64_t serial=1) {
    ei::coopview::Motion value;value.entity=49;value.epoch=epoch;value.metadata=metadata;value.serial=serial;
    value.alive=value.visible=value.hasBody=true;value.health=150;value.stamina=75;value.feet={100,200,300};
    value.bodyHealth.fill(90);return value;
}
}
EI_TEST_CASE(coopViewIndependentStreams,"Coop reliable metadata version independent from later unreliable motion serial") {
    using namespace ei::coopview;
    Stream stream;CHECK(stream.prepare(1));CHECK(stream.baseline(viewMetadata(),viewMotion()));
    auto motion=viewMotion(1,1,900);motion.feet[0]=900;motion.health=140;motion.bodyHealth[2]=-12;
    CHECK(stream.motion(motion)==Decision::Accepted);
    auto meta=viewMetadata(1,2);meta.maxHealth=250;meta.name={ei::unitview::NameKind::Literal,"Alice"};
    meta.appearance.ownArmors=true;meta.appearance.armors.clear();
    CHECK(stream.metadata(meta)==Decision::Accepted);CHECK(stream.metadataVersion()==2);CHECK(stream.motionSerial()==900);
    const auto* record=stream.read();CHECK(record && ei::unitview::valid(*record));
    CHECK(stream.read(1,49)==record);
    CHECK(!stream.read(2,49) && !stream.read(1,50) && !stream.read(1,49+(uint64_t(1)<<40)));
    CHECK(record->feet[0]==900 && record->health==140 && record->body[2].current==-12);
    CHECK(record->maxHealth==250 && record->name.value=="Alice" && record->appearance.ownArmors);
    CHECK(stream.motion(viewMotion(1,1,901))==Decision::StaleMetadata);
}
EI_TEST_CASE(coopViewFutureBounded,"Coop one future metadata pose coalesces without consuming current motion fence") {
    using namespace ei::coopview;
    Stream stream;stream.prepare(1);CHECK(stream.baseline(viewMetadata(),viewMotion()));
    auto future=viewMotion(1,3,20);future.feet[0]=200;
    CHECK(stream.motion(future)==Decision::QueuedFutureMetadata);CHECK(stream.pending()==1);CHECK(stream.motionSerial()==1);
    future.serial=25;future.feet[0]=250;CHECK(stream.motion(future)==Decision::QueuedFutureMetadata);CHECK(stream.pending()==1);
    CHECK(stream.metadata(viewMetadata(1,2))==Decision::Accepted);CHECK(stream.read()->feet[0]==100);CHECK(stream.pending()==1);
    CHECK(stream.metadata(viewMetadata(1,3))==Decision::Accepted);CHECK(stream.read()->feet[0]==250);
    CHECK(stream.motionSerial()==25 && stream.pending()==0);
    CHECK(stream.motion(viewMotion(1,3,24))==Decision::StaleMotion);
}
EI_TEST_CASE(coopViewInvalidDoesNotPoison,"Coop invalid future fields and stale identity cannot poison presentation or fences") {
    using namespace ei::coopview;
    Stream stream;stream.prepare(1);stream.baseline(viewMetadata(),viewMotion());
    auto bad=viewMotion(1,9,9999);bad.health=std::numeric_limits<float>::quiet_NaN();
    CHECK(stream.motion(bad)==Decision::Invalid);CHECK(stream.pending()==0 && stream.motionSerial()==1);
    bad=viewMotion();bad.entity=48;CHECK(stream.motion(bad)==Decision::WrongWorld);
    auto meta=viewMetadata(1,2);meta.maxStamina=-1;CHECK(stream.metadata(meta)==Decision::Invalid);
    CHECK(stream.metadataVersion()==1 && stream.read()->maxStamina==100);
    CHECK(stream.motion(viewMotion(2,2,9999))==Decision::WrongWorld);CHECK(stream.pending()==0);
    auto valid=viewMotion(1,1,2);valid.health=145;CHECK(stream.motion(valid)==Decision::Accepted);CHECK(stream.read()->health==145);
}
EI_TEST_CASE(coopViewLateJoinEpoch,"Coop late join current metadata baseline and same-entity new-world fence") {
    using namespace ei::coopview;
    Stream stream;stream.prepare(1);stream.baseline(viewMetadata(),viewMotion());
    CHECK(stream.motion(viewMotion(1,2,4))==Decision::QueuedFutureMetadata);
    CHECK(stream.prepare(2));CHECK(!stream.read() && !stream.pending());
    CHECK(!stream.baseline(viewMetadata(1,9),viewMotion(1,9,900)));
    CHECK(stream.baseline(viewMetadata(2,9),viewMotion(2,9,900)));
    CHECK(stream.read()->identity.owner==1 && stream.metadataVersion()==9 && stream.motionSerial()==900);
    CHECK(stream.metadata(viewMetadata(1,10))==Decision::WrongWorld);
    CHECK(stream.motion(viewMotion(1,10,901))==Decision::WrongWorld);
    CHECK(!stream.prepare(2));CHECK(Protocol==3);
}
EI_TEST_CASE(coopViewExplicitNameOwner,"Coop replicated owner and localized name stay explicit values rather than flags or host text") {
    using namespace ei::coopview;
    Stream stream;stream.prepare(1);auto meta=viewMetadata();meta.owner=0;stream.baseline(meta,viewMotion());
    CHECK(!ei::unitview::canSelectOwned(*stream.read(),1,1));
    meta.version=2;meta.owner=1;meta.name={ei::unitview::NameKind::TextKey,"unit zak"};
    CHECK(stream.metadata(meta)==Decision::Accepted);CHECK(ei::unitview::canSelectOwned(*stream.read(),1,1));
    auto text=[](const std::string& key){return key=="unit zak"?std::string("Зак"):std::string();};
    auto prototype=[](const std::string&){return std::string();};
    CHECK(ei::unitview::localizedName(*stream.read(),text,prototype,"Unknown")=="Зак");
    meta.version=3;meta.name={ei::unitview::NameKind::Literal,"Alice"};stream.metadata(meta);
    CHECK(ei::unitview::localizedName(*stream.read(),text,prototype,"Unknown")=="Alice");
    meta.version=4;meta.name={ei::unitview::NameKind::PrototypeTitle,"source_hero"};
    meta.appearance.prototype="different_target_look";stream.metadata(meta);
    auto sourceTitle=[](const std::string& key){return key=="source_hero"?std::string("Зак"):std::string();};
    CHECK(ei::unitview::localizedName(*stream.read(),text,sourceTitle,"Unknown")=="Зак");
    meta.version=5;meta.name={ei::unitview::NameKind::PrototypeTitle,"secret_internal_id"};stream.metadata(meta);
    CHECK(ei::unitview::localizedName(*stream.read(),text,prototype,"Unknown")=="Unknown");
}

EI_TEST_CASE(coopViewGroundPresentation,"Coop shared ground style and stance survive independent stream updates") {
    using namespace ei::coopview;
    auto meta=viewMetadata();meta.ground={4,2,true,1.75f};
    auto pose=viewMotion();pose.stance=1;
    Stream stream;CHECK(stream.prepare(1));CHECK(stream.baseline(meta,pose));
    CHECK(stream.read()->ground.legSegment==4 && stream.read()->ground.footprintType==2);
    CHECK(stream.read()->ground.firstStepRight && stream.read()->ground.detonation==1.75f);
    CHECK(stream.read()->stance==1 && ei::unitview::valid(*stream.read()));
    pose.serial=2;pose.metadata=2;pose.stance=2;
    CHECK(stream.motion(pose)==Decision::QueuedFutureMetadata);
    CHECK(stream.read()->stance==1);
    meta.version=2;meta.ground={2,-1,false,0};
    CHECK(stream.metadata(meta)==Decision::Accepted);
    CHECK(stream.read()->stance==2 && stream.read()->ground.legSegment==2);
    CHECK(stream.read()->ground.footprintType==-1 && !stream.read()->ground.firstStepRight);
    pose.serial=3;pose.stance=3;CHECK(stream.motion(pose)==Decision::Invalid);
    CHECK(stream.motionSerial()==2 && stream.read()->stance==2);
    meta.version=3;meta.ground.detonation=std::numeric_limits<float>::infinity();
    CHECK(stream.metadata(meta)==Decision::Invalid);CHECK(stream.metadataVersion()==2);
    meta.ground.detonation=0;meta.ground.legSegment=9;CHECK(stream.metadata(meta)==Decision::Invalid);
    meta.ground.legSegment=0;CHECK(stream.metadata(meta)==Decision::Accepted);
    CHECK(stream.read()->ground.legSegment==0);
}

EI_TEST_CASE(coopViewTargetFacts,"interaction target facts survive independent metadata and reject invalid updates") {
 using namespace ei::coopview;
 auto meta=viewMetadata();meta.targetTraits=ei::unitview::trait(ei::unitview::TargetTrait::Lootable);
 Stream stream;CHECK(stream.prepare(1));CHECK(stream.baseline(meta,viewMotion()));
 CHECK(stream.read()->targetTraits==1);
 auto motion=viewMotion(1,1,2);motion.alive=false;CHECK(stream.motion(motion)==Decision::Accepted);
 CHECK(stream.read()->targetTraits==1);
 meta.version=2;meta.targetTraits=2;CHECK(stream.metadata(meta)==Decision::Accepted);
 CHECK(stream.read()->targetTraits==2 && !stream.read()->alive);
 CHECK(ei::unitview::hasTrait(stream.read()->targetTraits, ei::unitview::TargetTrait::PartyHero));
 CHECK(!ei::unitview::hasTrait(stream.read()->targetTraits, ei::unitview::TargetTrait::Lootable));
 meta.version=3;meta.targetTraits=4;CHECK(stream.metadata(meta)==Decision::Invalid);
 CHECK(stream.read()->targetTraits==2 && stream.metadataVersion()==2);
 meta.targetTraits=0;CHECK(stream.metadata(meta)==Decision::Accepted);CHECK(stream.read()->targetTraits==0);
}

EI_TEST_CASE(coopViewCastStage,"cast stage follows the pose across delays, cancellation and release") {
    using namespace ei::coopview;
    using ei::unitview::CastStage;
    Stream stream;
    CHECK(stream.prepare(1));
    CHECK(stream.baseline(viewMetadata(),viewMotion()));
    CHECK(stream.read()->castStage==CastStage::Idle);
    auto pose=viewMotion(1,1,2);
    pose.castStage=CastStage::Queued;
    CHECK(stream.motion(pose)==Decision::Accepted && stream.read()->castStage==CastStage::Queued);
    pose.serial=3;pose.castStage=CastStage(3);
    CHECK(stream.motion(pose)==Decision::Invalid && stream.read()->castStage==CastStage::Queued);
    pose.castStage=CastStage::Playing;pose.metadata=2;
    CHECK(stream.motion(pose)==Decision::QueuedFutureMetadata);
    CHECK(stream.read()->castStage==CastStage::Queued);
    CHECK(stream.metadata(viewMetadata(1,2))==Decision::Accepted && stream.read()->castStage==CastStage::Playing);
    pose.serial=4;pose.castStage=CastStage::Idle;
    CHECK(stream.motion(pose)==Decision::Accepted && stream.read()->castStage==CastStage::Idle);
    pose.serial=3;pose.castStage=CastStage::Playing;
    CHECK(stream.motion(pose)==Decision::StaleMotion && stream.read()->castStage==CastStage::Idle);
}
EI_TEST_CASE(coopViewCombatFeedback,"combat feedback preserves independent weapon and action revisions") {
 using namespace ei::coopview;
 auto meta=viewMetadata();meta.weaponRange=75;meta.weaponReach=2400;meta.ranged=true;
 auto motion=viewMotion();motion.attackReady=true;motion.directContacts=41;
 Stream stream;CHECK(stream.prepare(1));CHECK(stream.baseline(meta,motion));
 CHECK(stream.read()->combat.range==75 && stream.read()->combat.reach==2400 && stream.read()->combat.ranged);
 CHECK(stream.read()->combat.ready && stream.read()->combat.contacts==41);
 motion.serial=2;motion.attackReady=false;motion.directContacts=42;
 CHECK(stream.motion(motion)==Decision::Accepted);
 meta.version=2;meta.weaponRange=120;meta.ranged=false;
 CHECK(stream.metadata(meta)==Decision::Accepted);
 CHECK(stream.read()->combat.range==120 && !stream.read()->combat.ranged);
 CHECK(!stream.read()->combat.ready && stream.read()->combat.contacts==42);
 motion.serial=1;CHECK(stream.motion(motion)==Decision::StaleMotion);
 motion.serial=3;CHECK(stream.motion(motion)==Decision::StaleMetadata);
 CHECK(stream.read()->combat.contacts==42 && !stream.read()->combat.ready);
 meta.version=3;meta.weaponReach=std::numeric_limits<float>::infinity();
 CHECK(stream.metadata(meta)==Decision::Invalid && stream.metadataVersion()==2);
}
EI_TEST_CASE(coopViewCarriesHeadFit,"Coop metadata carries the host figure's head fit to the guest's record (CL-394)") {
    using namespace ei::coopview;
    // A party hero whose face and body share one build: a complexion comparison cannot tell its fit.
    auto meta=viewMetadata();meta.appearance.preserveFace=true;meta.appearance.portraitModel="infaunhumame2face";
    meta.appearance.portraitComplexion=meta.appearance.complexion;
    Stream stream;CHECK(stream.prepare(1));CHECK(stream.baseline(meta,viewMotion()));
    CHECK(stream.read() && stream.read()->appearance.preserveFace);
    auto later=viewMetadata(1,2);CHECK(!later.appearance.preserveFace);
    CHECK(stream.metadata(later)==Decision::Accepted);CHECK(stream.read() && !stream.read()->appearance.preserveFace);
}
