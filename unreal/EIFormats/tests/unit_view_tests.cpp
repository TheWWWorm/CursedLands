#include "../EIFormats_unit_view.h"
#include "ei_test.h"
#include <limits>

namespace {
ei::unitview::Record unitViewFixture() {
    ei::unitview::Record view;view.identity={40,1,1,1};view.party=view.alive=view.visible=true;
    view.health=30;view.maxHealth=60;view.stamina=12;view.maxStamina=24;view.radius=.45f;
    view.appearance.prototype="Human Hero";view.enabledActions=15;return view;
}
}
EI_TEST_CASE(unitViewOwnership,"Unit view owned selection and advisory action availability") {
    using namespace ei::unitview;auto view=unitViewFixture();
    CHECK(controlledBy(0,0));CHECK(controlledBy(7,7));CHECK(!controlledBy(0,7));
    CHECK(!controlledBy(-1,-1));CHECK(!controlledBy(-1,0));CHECK(!controlledBy(0,-1));
    CHECK(canSelectOwned(view,1,1));CHECK(!canSelectOwned(view,0,1));CHECK(canInspect(view,1));
    CHECK(!canSelectOwned(view,1,2));CHECK(!canInspect(view,2));
    CHECK(canRequest(view,1,1,Action::Cast));view.enabledActions &= uint8_t(~bit(Action::Cast));
    CHECK(!canRequest(view,1,1,Action::Cast));CHECK(canRequest(view,1,1,Action::Stop));
    view.alive=false;CHECK(!canSelectOwned(view,1,1));CHECK(canInspect(view,1));
    view.visible=false;CHECK(!canInspect(view,1));view.visible=view.alive=true;
    view.party=false;CHECK(!canSelectOwned(view,1,1));view.identity.owner=-1;CHECK(!canSelectOwned(view,1,1));
    CHECK(fraction(30,60)==.5f && fraction(12,24)==.5f && fraction(1,0)==0);
    CHECK(fraction(std::numeric_limits<float>::infinity(),10)==0);CHECK(fraction(100,10)==1);
    view.hasBody=true;view.body[2]={-6,5,.1f,2,2,7};CHECK(valid(view));
    CHECK(fraction(view.body[2].current,view.body[2].maximum)==0);
}
EI_TEST_CASE(unitViewPublication,"Unit view atomic world baseline and per-entity revision fencing") {
    using namespace ei::unitview;Store store;auto view=unitViewFixture();CHECK(!store.read());
    CHECK(!store.snapshot(view));CHECK(store.prepare(1));CHECK(!store.read());CHECK(store.baseline(view));
    view.health=0;CHECK(store.read()->health==30);CHECK(!store.snapshot(view));
    view.identity.revision=2;CHECK(store.snapshot(view));CHECK(store.read()->health==0);
    view.health=std::numeric_limits<float>::quiet_NaN();view.identity.revision=3;CHECK(!store.snapshot(view));CHECK(store.read()->identity.revision==2);
    view.health=30;view.identity.entity=41;CHECK(!store.snapshot(view));
    view.identity.entity=40;view.appearance.complexion[0]=std::numeric_limits<float>::quiet_NaN();
    CHECK(!store.snapshot(view));view.appearance.complexion[0]=.5f;
    CHECK(store.prepare(2));CHECK(!store.read());view.identity.entity=40;CHECK(!store.baseline(view));
    view.identity.epoch=2;view.identity.revision=1;CHECK(store.baseline(view));CHECK(store.read()->health==30);
    view.identity.epoch=1;view.identity.revision=999;CHECK(!store.snapshot(view));CHECK(store.read()->identity.epoch==2);
}
EI_TEST_CASE(unitViewNames,"Unit view names localize locally without exposing raw identifiers") {
    using namespace ei::unitview;auto view=unitViewFixture();
    auto text=[](const std::string& key){return key=="hero title"?std::string("Held"):std::string();};
    auto title=[](const std::string& key){return key=="Human Hero"?std::string("Zak"):std::string();};
    CHECK(localizedName(view,text,title,"Unbekannt")=="Zak");
    view.name={NameKind::TextKey,"hero title"};CHECK(localizedName(view,text,title,"Unbekannt")=="Held");
    view.name={NameKind::Literal,"Guest üЖ"};CHECK(localizedName(view,text,title,"Unbekannt")=="Guest üЖ");
    view.name={NameKind::TextKey,"private.internal.key"};CHECK(localizedName(view,text,title,"Unbekannt")=="Unbekannt");
}

EI_TEST_CASE(testUnitViewHalfHeight, "unit view: a figure's half height from its height factor, shared by units and replicas") {
    // CL-345: AEIUnit::FinishFigure and AEICoopReplica::VisualHalfHeight both use it.
    CHECK(ei::unitview::halfHeight(1.0f)==90.0f);
    CHECK(ei::unitview::halfHeight(.2f)==30.0f && ei::unitview::halfHeight(.5f)==45.0f);
    CHECK(ei::unitview::halfHeight(2.0f)==160.0f && ei::unitview::halfHeight(1.5f)==135.0f);
}

EI_TEST_CASE(testUnitViewNearestQuickCast, "unit view: the quick cast's nearest candidate, the first of equals, for both seats") {
    // CL-344: AEIPlayerController::NearestEnemy and the guest's HUDQuickCastTarget both pick with it.
    using ei::unitview::nearest;
    CHECK(nearest({0,0},{})==-1);
    CHECK(nearest({0,0},{{5,0},{0,3},{-4,0}})==1);
    CHECK(nearest({10,10},{{13,14},{7,6},{10,15}})==0);  // 5, 5, 5: the first
    CHECK(nearest({0,0},{{100,0},{0,-2}})==1);
}
