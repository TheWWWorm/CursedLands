#include "../EIFormats_follow.h"
#include "ei_test.h"
#include <limits>
using namespace ei;
using namespace ei::partyfollow;

namespace {
Prediction incoming() {
    Prediction p;
    p.fill({3,0}); p[5]={.3f,0}; p[6]={.4f,0}; p[7]={1,0};
    return p;
}
}

EI_TEST_CASE(testFollowNativeSegmentSampling,"follow prediction respects native path corners and route end") {
    const Vec2 route[]={{0,0},{1,0},{1,0},{1,1},{2,1}};
    const Prediction p=sampleSegments({0,0},route,5,1,1);
    CHECK(near(p[1].x,1) && near(p[1].y,0));
    CHECK(near(p[2].x,1) && near(p[2].y,1));
    CHECK(near(p[3].x,2) && near(p[3].y,1));
    CHECK(near(p[40].x,2) && near(p[99].y,1));
    const auto quarter=sampleSegments({0,0},route,5,2,.25f);
    CHECK(near(quarter[1].x,.5f) && near(quarter[1].y,0));
    CHECK(near(quarter[3].x,1) && near(quarter[3].y,.5f));
    CHECK(squared(sampleSegments({4,5},nullptr,0,1,.055f)[40],{4,5})==0);
    CHECK(squared(sampleSegments({4,5},route,5,0,.055f)[40],{4,5})==0);
    CHECK(squared(sampleSegments({4,5},route,5,std::numeric_limits<float>::infinity(),.055f)[40],{4,5})==0);
}

EI_TEST_CASE(testFollowSourceSidestepGeometry,"approaching follow source geometry chooses follower side at P40") {
    const auto p=incoming();
    const Decision a=walking({1.9f,.2f},{0,0},{1.9f,.2f},2,2,4,p);
    CHECK(a.kind==Kind::Aside && near(a.goal.x,3) && near(a.goal.y,1.365f));
    CHECK(a.limit==10 && a.fallbackLimit==20 && a.allowFallback);
    CHECK(squared(a.fallback,{3,0})==0);
    const Decision b=walking({1.9f,-.2f},{0,0},{1.9f,-.2f},2,2,4,p);
    CHECK(b.kind==Kind::Aside && near(b.goal.y,-1.365f));
    const Decision centre=walking({1.9f,0},{0,0},{1.9f,0},2,2,4,p);
    CHECK(centre.kind==Kind::Aside && near(centre.goal.y,1.365f));
    const Decision held=walking({1.9f,.2f},{0,0},{3,0},2,2,4,p);
    CHECK(held.kind==Kind::Aside && !held.allowFallback);
    auto zero=p;zero[40]={0,0};
    CHECK(walking({1.9f,.2f},{0,0},{1.9f,.2f},2,2,4,zero).kind==Kind::Hold);
}

EI_TEST_CASE(testFollowClosestApproach,"follow sidestep stops at first increasing predicted distance") {
    auto p=incoming();p[6]={.25f,0};
    CHECK(walking({1.9f,.2f},{0,0},{1.9f,.2f},2,2,4,p).kind==Kind::Hold);
    // Equal distance is allowed; a later strictly closer position triggers.
    p=incoming();p[6]=p[5];
    CHECK(walking({1.9f,.2f},{0,0},{1.9f,.2f},2,2,4,p).kind==Kind::Aside);
    // Source uses squared distance <1.3, not <=1.3 or a radius of1.3m.
    const Vec2 edge{1,std::sqrt(.3f)};
    CHECK(squared({0,0},edge)==1.3f);
    p.fill(edge);p[5]={0,-1.9f};
    CHECK(walking({0,0},{-2,0},{0,0},2,2,4,p).kind==Kind::Hold);
}

EI_TEST_CASE(testFollowLeadThresholds,"follow lead keeps source minimum maximum and fallback gates") {
    Prediction p;p.fill({5,0});
    const Decision a=walking({0,0},{3,0},{0,0},3,2,4,p);
    CHECK(a.kind==Kind::Lead && a.limit==19 && squared(a.goal,{5,0})==0);
    CHECK(walking({0,0},{3,0},{1,0},3,2,4,p).kind==Kind::Hold);
    p=incoming();
    CHECK(walking({1.9f,.2f},{0,0},{3.5f,0},2,2,4,p).allowFallback==false);
    CHECK(walking({1.9f,.2f},{0,0},{4,0},2,2,4,p).allowFallback==true);
}
