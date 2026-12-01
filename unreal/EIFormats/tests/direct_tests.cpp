#include "../EIFormats_direct.h"
#include "../EIFormats_directpose.h"
#include "ei_test.h"

EI_TEST_CASE(testDirectTapBuffer, "direct tap survives recovery once and latest tap replaces it") {
    ei::direct::TapBuffer buffer;
    ei::direct::MeleeInput result;
    buffer.post({1, 0, 0, 2});
    CHECK(!buffer.take(false, result));
    CHECK(buffer.pending);
    buffer.post({0, 1, -.25f, 4});
    CHECK(buffer.take(true, result));
    CHECK(result.x == 0 && result.y == 1 && result.z == -.25f && result.aim == 4);
    CHECK(!buffer.take(true, result));
    buffer.post({-1, 0, 0, -1});
    buffer.cancel();
    CHECK(!buffer.take(true, result));
    buffer.post({1, 0, 0, -1});
    CHECK(buffer.take(true, result));
}

EI_TEST_CASE(testDirectionalMelee, "direct melee reach, arc, low bodies and storeys") {
    using ei::direct::meleeContact;
    CHECK(meleeContact(1, 0, 1, 0, 0, .2f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(!meleeContact(1.11f, 0, 1, 0, 0, .2f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(!meleeContact(-1, 0, 1, 0, 0, .2f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(!meleeContact(.2f, 1, 1, 0, 0, .2f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(!meleeContact(1, 0, 1, 0, 0, .2f, 1.1f, 0, 1.8f, 4, 1.8f));
    CHECK(!meleeContact(1, 0, 1, 0, 8, .2f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(!meleeContact(1, 0, 0, 0, 1, .2f, 1.1f, 0, 1.8f, 0, .3f));
    // The camera is forward of the hands and looking down at the near body.
    // Applying that view vector at hand height misses. Converging to the
    // visible point first produces contact without extending weapon reach.
    CHECK(!meleeContact(.6f, 0, .25f, 0, -1.6f, .18f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(meleeContact(.6f, 0, .6f, 0, -1.11f, .18f, 1.1f, 0, 1.8f, 0, .3f));
    CHECK(!meleeContact(.6f, 0, .6f, 0, -1.11f, .18f, .55f, 0, 1.8f, 0, .3f));
}

EI_TEST_CASE(testDirectCylinder, "direct projectile cylinder sweep, caps, wall ordering and range") {
    using namespace ei::direct;
    CHECK(near(bodyFraction({0,0,1},{10,0,1},{5,0,0},.5f,2),.45f));
    CHECK(!std::isfinite(bodyFraction({0,0,3},{10,0,3},{5,0,0},.5f,2)));
    CHECK(near(bodyFraction({0,0,3},{0,0,-1},{0,0,0},.5f,2),.25f));
    CHECK(bodyFraction({0,0,1},{10,0,1},{5,0,0},.5f,2) > .4f); // earlier wall wins
    CHECK(!std::isfinite(bodyFraction({0,0,1},{10,0,1},{5,2,0},.5f,2))); // moved victim
    CHECK(!std::isfinite(bodyFraction({0,0,1},{2,0,1},{5,0,0},.5f,2))); // range expired
    CHECK(validView({0,-.55f,0},{1,0,0}));
    CHECK(!validView({13,0,0},{1,0,0}));
    CHECK(!validView({0,0,0},{0,0,0}));
    CHECK(!validView({0,0,0},{std::numeric_limits<float>::infinity(),0,0}));
    CHECK(inPlaceOutOfRange(true,30.01f,30));
    CHECK(!inPlaceOutOfRange(true,30,30));
    CHECK(!inPlaceOutOfRange(false,31,30));
    Shot launch; launch.raw=7; launch.types[2]=1; launch.aim=4;
    const Shot carried=launch; launch.raw=99; launch.types[2]=0; launch.aim=0;
    CHECK(carried.raw==7 && carried.types[2]==1 && carried.aim==4);
}

EI_TEST_CASE(testDirectSettleIsNoStep, "a direct unit's capsule settling without input does not move its logic spot") {
    using ei::direct::steeredShift;
    CHECK(!steeredShift(0, -.0001f, false));    // direct_bow_orc: the idle hero's 0.1 mm into the next cell row
    CHECK(!steeredShift(.0007f, .0007f, false));
    CHECK(steeredShift(.0011f, 0, false));
    CHECK(steeredShift(0, -.0001f, true));      // a slow analog step is a step
    CHECK(steeredShift(.02f, 0, false));        // a crawl's tick
    CHECK(!steeredShift(0, 0, false));
}

EI_TEST_CASE(testDirectMotionClock, "direct combat movement reduction, reverse gait and retained phase") {
    using namespace ei::directpose;
    CHECK(steeringFactor(true,false,false)==1);
    CHECK(steeringFactor(true,true,true)==.65f);
    CHECK(steeringFactor(true,true,false)==0);
    CHECK(steeringFactor(false,true,true)==0);
    State s;
    s.step(true,true,0,1,2,.1f);
    CHECK(near(s.weight,.6f) && near(s.phase,.1f));
    s.step(true,true,110*Pi/180,1,2,.1f);
    CHECK(s.reverse && near(s.playbackDirection,.2f));
    s.step(true,true,90*Pi/180,1,2,.1f);
    CHECK(s.reverse && s.playbackDirection<0);
    s.step(true,true,79*Pi/180,1,2,.1f);
    CHECK(!s.reverse && s.playbackDirection>0);
    const float fraction=s.phase/2;
    s.changeLength(2,3);
    CHECK(near(s.phase, fraction*3));
    s.phase=.02f; s.playbackDirection=-1; s.reverse=true;
    s.step(true,true,Pi,1,3,.1f);
    CHECK(near(s.phase,2.92f) && near(s.playbackDirection,-1));
    const float retained=s.phase;
    s.step(true,false,0,0,3,.1f);
    CHECK(near(s.phase,retained) && s.weight>0);
    s.stride(true,true,.1f);
    CHECK(near(s.strideWeight,.6f));
    s.stride(true,false,.1f);
    CHECK(near(s.strideWeight,1));
    s.step(false,false,0,0,3,.1f);
    CHECK(s.weight==0 && s.strideWeight==0 && s.phase==retained);
}

EI_TEST_CASE(testDirectRunCost, "slowed direct running keeps stamina use and ordinary speed gate") {
    using ei::directpose::runningMotion;
    CHECK(runningMotion(true,130)); // direct, 0.65 x run
    CHECK(runningMotion(true,130)); // AUD-aebd986: an ordered run slowed below the old walk/run midpoint still runs
    CHECK(runningMotion(true,170));
    CHECK(!runningMotion(true,0));  // standing (a turn hold) spends nothing
    CHECK(!runningMotion(false,170)); // walking at any speed is not running
    CHECK(runningMotion(true,25)); // partial analog running still travels
}

EI_TEST_CASE(testDirectPoseComposition, "direct legs preserve authored torso and attached weapon pose") {
    using namespace ei;
    using namespace ei::directpose;
    const std::vector<int> parent {-1,0,1,2,0,4}; // hp,bd,rh,weapon,ll1,ll2
    const std::vector<Vec3> bone {{0,0,0},{0,0,1},{1,0,0},{.5f,0,0},{0,0,-1},{0,0,-1}};
    const std::vector<bool> upper {false,true,true,true,false,false};
    std::vector<Vec3> pos(6),lowerPos(6);
    std::vector<Quat> rot(6),lowerRot(6);
    rot[1]={.70710678f,.70710678f,0,0};
    rot[2]=rot[3]=rot[1];
    lowerRot[4]={.70710678f,0,.70710678f,0};
    lowerRot[5]=lowerRot[4];
    lowerPos[0]={2,3,4};
    const Quat chest=rot[1];
    State state;state.weight=1;state.legYaw=1;
    compose(parent,bone,upper,state,lowerPos,lowerRot,pos,rot);
    CHECK(near(rot[1].w,chest.w) && near(rot[1].x,chest.x));
    CHECK(near(rot[2].w,chest.w) && near(rot[3].x,chest.x));
    CHECK(near(pos[0].x,2) && near(pos[0].y,3) && near(pos[0].z,4));
    CHECK(near(rot[0].w,std::cos(.25f)) && near(rot[0].z,std::sin(.25f)));
    const Vec3 held=rotate(chest,bone[3]);
    CHECK(near(pos[3].x-pos[2].x,held.x) && near(pos[3].z-pos[2].z,held.z));
    CHECK(!near(rot[4].w,lowerRot[4].w)); // lower-body twist actually applied
    const Vec3 foot=rotate(rot[4],bone[5]);
    CHECK(near(pos[5].x-pos[4].x,foot.x) && near(pos[5].z-pos[4].z,foot.z));
    std::vector<Quat> stride(6);
    state.strideWeight=1;
    compose(parent,bone,upper,state,lowerPos,lowerRot,pos,rot,&stride);
    CHECK(near(rot[1].w,1) && near(rot[1].x,0)); // upper gait rejoins lower clock
    const auto original=pos;
    const std::vector<int> incomplete {-1};
    compose(incomplete,bone,upper,state,lowerPos,lowerRot,pos,rot);
    CHECK(near(pos[3].x,original[3].x)); // invalid figure input is untouched
    auto invalid=parent;invalid[3]=99;
    compose(invalid,bone,upper,state,lowerPos,lowerRot,pos,rot);
    CHECK(near(pos[3].x,original[3].x)); // malformed hierarchy cannot index outside a pose
}
