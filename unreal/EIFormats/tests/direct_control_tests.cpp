#include "../EIFormats_direct.h"
#include "../EIFormats_coop.h"
#include "ei_test.h"

EI_TEST_CASE(testSharedDirectInterpretation, "local and remote direct inputs share pointer neutral and analog rules") {
    using namespace ei::direct;
    ControlInput input;
    bool neutral=false;
    input.forward=.5f;
    auto frame=interpret(input,0,-7,neutral);
    CHECK(frame.moving && near(frame.x,.5f) && near(frame.y,0));
    // The old two paths multiplied an already scaled axis by its length again.
    CHECK(!near(frame.x,.25f));
    frame=interpret(input,90,-7,neutral);
    CHECK(near(frame.x,0) && near(frame.y,.5f));
    input.right=1; input.forward=1;
    frame=interpret(input,0,-7,neutral);
    CHECK(near(std::hypot(frame.x,frame.y),1));
    input.pointer=true; input.mouseX=200;
    frame=interpret(input,42,-7,neutral);
    CHECK(!frame.moving && frame.x==0 && frame.y==0 && frame.heading==42);
    input.pointer=false; neutral=true;
    CHECK(!interpret(input,0,-7,neutral).moving && neutral);
    input.right=0; input.forward=0;
    CHECK(!interpret(input,0,-7,neutral).moving && !neutral);
    input.forward=.5f; input.aimWheel=true;
    frame=interpret(input,0,-7,neutral);
    CHECK(frame.moving && near(frame.x,.5f) && frame.heading==0);
    input.steerable=false;
    CHECK(!interpret(input,0,-7,neutral).moving);
}

EI_TEST_CASE(testSharedDirectLook, "direct look shares sensitivity inversion wrap and first person limits") {
    using namespace ei::direct;
    ControlInput input; bool neutral=false;
    input.mouseX=100; input.mouseY=10000; input.mode=3;
    auto frame=interpret(input,179,0,neutral);
    CHECK(frame.heading < -160 && frame.heading > -180);
    CHECK(near(frame.tilt,77.35f));
    input.invertY=true;
    CHECK(near(interpret(input,0,0,neutral).tilt,-83.1f));
    input.mode=2;
    CHECK(near(interpret(input,0,0,neutral).tilt,-63.f));
    input.mouseY=0; input.invertX=true;
    const float base=interpret(input,0,0,neutral).heading;
    input.sensitivity=75;
    CHECK(near(interpret(input,0,0,neutral).heading,base*2));
    input.pointer=true;
    frame=interpret(input,17,12,neutral);
    CHECK(frame.heading==17 && frame.tilt==12);
}


EI_TEST_CASE(testSharedAttackRepeat, "direct input repeats are bounded but new taps never wait for repeat") {
    using namespace ei::direct;
    AttackRepeat local,remote;
    for(auto* input:{&local,&remote}) {
        CHECK(!input->due(10,false,false));
        CHECK(input->due(10,true,true));input->fired(10);
        CHECK(!input->due(10.05,true,false));
        CHECK(input->due(10.05,false,true)); // released within the same frame, still a tap
        input->fired(10.05);
        CHECK(!input->due(10.2,true,false));
        CHECK(input->due(10.251,true,false));input->fired(10.251);
        CHECK(!input->due(10.3,false,false));
        CHECK(!input->due(std::numeric_limits<double>::quiet_NaN(),true,true));
        input->cancel();CHECK(input->due(10.3,true,false));
    }
    // Both sinks use wall time: 2x simulation cannot double held command traffic.
    int counts[2]={0,0};
    for(int mode=0;mode<2;++mode) {
        AttackRepeat input;
        for(int frame=0;frame<600;++frame) {
            const double wall=frame/60.;
            if(input.due(wall,true,frame==0)){++counts[mode];input.fired(wall);}
        }
    }
    CHECK(counts[0]==counts[1] && counts[0]<=50);
}

EI_TEST_CASE(testDirectCancelWire, "direct cancellation is an authenticated action with finite payload") {
    using namespace ei::coop;
    CHECK(isDirect(Action::DirectCancelAttack));
    CHECK(directVector(Action::DirectCancelAttack,0,0));
    CHECK(directAim(Action::DirectCancelAttack,-1));
    CHECK(!directVector(Action::DirectCancelAttack,std::numeric_limits<double>::infinity(),0));
    CHECK(!isDirect(Action(11)));
    Manifest manifest{1,"cursed_lands","content","rules"};Authority host(manifest);
    CHECK(host.admit(41,1,manifest));CHECK(host.begin_world(1,"gz1g",{0,0,100,100}));
    host.grant(101,1);host.grant(102,2);host.allow_world_commands();CHECK(host.baseline_ready(41,1));
    int calls=0;auto allowed=[](Player,const Command&){return true;};auto apply=[&](Player,const Command&){++calls;};
    Envelope input{1,1,"gz1g",{Action::DirectCancelAttack,101}};
    CHECK(!host.receive(999,input,allowed,apply).authenticated && calls==0);
    CHECK(host.receive(41,input,allowed,apply).applied==1 && calls==1);
    CHECK(host.receive(41,input,allowed,apply).applied==0 && calls==1);
    input.sequence=2;input.command.actor=102;
    auto refused=host.receive(41,input,allowed,apply);
    CHECK(refused.rejected.size()==1 && refused.rejected[0]==Reject::Ownership && calls==1);
    input.sequence=3;input.command.actor=101;input.epoch=2;
    refused=host.receive(41,input,allowed,apply);
    CHECK(refused.rejected.size()==1 && refused.rejected[0]==Reject::World && calls==1);
}
