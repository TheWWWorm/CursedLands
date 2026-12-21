#include "../EIFormats_field_input.h"
#include "ei_test.h"
#include "../EIFormats_input_time.h"

EI_TEST_CASE(testSharedFieldGesture, "field input releases once and cancels across overlays and worlds") {
    using namespace ei::controls;
    FieldGesture g;
    CHECK(!g.release(0,0,10,1,false).valid);
    g.begin(20,30,1);
    CHECK(g.active && !g.frame(30,40,10));
    auto r=g.release(25,35,10,1,false);
    CHECK(r.valid && !r.frame && !g.active && r.x==20 && r.toX==25);
    CHECK(!g.release(25,35,10,1,false).valid);
    g.begin(20,30,1);g.validate(1,true);g.validate(1,false);
    CHECK(!g.release(20,30,10,1,false).valid);
    g.begin(20,30,1);CHECK(!g.release(20,30,10,2,false).valid);
    g.begin(20,30,1);g.cancel();CHECK(!g.release(20,30,10,1,false).valid);
    for(const double width:{1280.,2560.,3840.}) {
        g.begin(width/2,200,3);
        CHECK(g.frame(width/2+11,200,10));
        CHECK(g.frame(width/2,200,10)); // crossing the threshold latches the frame
        CHECK(g.release(width/2,200,10,3,false).frame);
        g.begin(width/2,200,3);CHECK(!g.release(width,400,0,3,false).frame);
    }
    g.begin(10,10,4);CHECK(!g.doubleClick(1));
    g.begin(10,10,4);CHECK(g.doubleClick(1.4));
    g.begin(10,10,4);CHECK(!g.doubleClick(1.5));
    g.begin(10,10,5);CHECK(!g.doubleClick(1.6));
    g.begin(30,10,5);CHECK(!g.doubleClick(1.7));
}
EI_TEST_CASE(testSharedFrameSelection, "frame selection preserves empty frames and adds without toggling") {
    using namespace ei::controls;
    CHECK(frameSelection<int>({1,2},{},false)==std::vector<int>({1,2}));
    CHECK(frameSelection<int>({1,2},{2,3,3},true)==std::vector<int>({1,2,3}));
    CHECK(frameSelection<int>({1,2},{3,2},false)==std::vector<int>({3,2}));
}

EI_TEST_CASE(testSharedCastAdmission,"field cast admission preserves target precedence and in-place range") {
 using namespace ei::controls;
 CHECK(castTarget(true,false,true,false,true,10,10)==CastTarget::Unit);
 CHECK(castTarget(true,false,true,false,true,10.01,10)==CastTarget::None);
 CHECK(castTarget(true,false,true,false,false,100,10)==CastTarget::Unit);
 CHECK(castTarget(true,true,false,true,false,0,10)==CastTarget::None);
 CHECK(castTarget(true,true,true,true,false,0,10)==CastTarget::Unit);
 CHECK(castTarget(false,true,false,true,true,0,10)==CastTarget::Point);
 CHECK(castTarget(false,true,true,false,true,2,10)==CastTarget::Point);
 CHECK(castTarget(false,false,true,true,false,0,10)==CastTarget::None);
 CHECK(castTarget(false,true,false,false,true,0,10)==CastTarget::None);
 CHECK(castTarget(true,false,true,false,true,std::nan(""),10)==CastTarget::None);
}

EI_TEST_CASE(testSharedPostureClock,"posture input uses wall time and never turns flush or blocked input into a tap") {
 using ei::controls::postureInput;
 for(double speed:{.5,1.,55./27.,4.}) {
  float start=-1;
  CHECK(postureInput(start,100,true,true,false,2)==-1);
  // Simulation can run arbitrarily faster; the physical deadline is unchanged.
  const double simulated=.3*speed;(void)simulated;
  CHECK(postureInput(start,100.3,false,true,false,2)==-1);
  CHECK(postureInput(start,100.46,false,true,false,2)==0);
  CHECK(postureInput(start,101,false,false,true,2)==-1);
 }
 float start=-1;
 CHECK(postureInput(start,100.1,true,true,false,2)==-1 && start>=0);
 CHECK(postureInput(start,100.2,false,true,false,2)==-1 && start>=0);
 CHECK(postureInput(start,100.57,false,true,false,2)==0);
 CHECK(postureInput(start,1,true,true,false,2)==-1);
 CHECK(postureInput(start,1.1,false,false,true,2)==1);
 CHECK(postureInput(start,2,true,false,true,1)==2);
 postureInput(start,3,true,true,false,2);
 CHECK(postureInput(start,3.1,false,false,false,2)==-1 && start<0);
 postureInput(start,4,true,true,false,2);
 CHECK(postureInput(start,4.1,false,true,false,2,true)==-1 && start<0);
 CHECK(postureInput(start,8,false,true,false,2)==-1);
 postureInput(start,9,true,true,false,2);
 CHECK(postureInput(start,8,false,true,false,2)==-1 && start<0);
}

#include "../EIFormats_interaction.h"
EI_TEST_CASE(sharedExitInteraction,"Local and remote exit interaction preserves authored intent") {
    using namespace ei::controls;
    CHECK(exitInteraction(2,2,2)==ExitInteraction::Arm);
    CHECK(exitInteraction(2,2,-1)==ExitInteraction::Approach);
    CHECK(exitInteraction(2,2,1)==ExitInteraction::Approach);
    CHECK(exitInteraction(2,-1,2)==ExitInteraction::Refuse);
    CHECK(exitInteraction(2,1,2)==ExitInteraction::Refuse);
    CHECK(exitInteraction(-1,-1,-1)==ExitInteraction::Refuse);
}

EI_TEST_CASE(testSharedInteractionPriority,"direct interaction preserves nearby object loot and exit fallback lazily") {
 using namespace ei::controls;
 using P=Interaction;
 std::vector<P> queried;
 auto choose=[&](bool nearby,bool unit,double distance,bool usable,std::vector<P> available){
  queried.clear();return interactionTarget(nearby,unit,distance,usable,[&](P p){
   queried.push_back(p);return std::find(available.begin(),available.end(),p)!=available.end();});
 };
 CHECK(choose(true,false,0,false,{P::NearbyLever,P::NearbyLoot,P::Exit})==P::NearbyLever);
 CHECK(queried==std::vector<P>({P::NearbyLever}));
 CHECK(choose(true,true,4,true,{P::NearbyLever})==P::Unit);
 CHECK(choose(true,true,4.01,true,{P::NearbyLever})==P::NearbyLever);
 CHECK(choose(true,true,2,false,{P::Lever,P::NearbyLoot})==P::Lever);
 CHECK(choose(true,false,0,false,{P::NearbyLoot,P::Exit})==P::NearbyLoot);
 CHECK(queried.back()==P::NearbyLoot);
 CHECK(choose(false,false,0,false,{P::NearbyLever,P::NearbyLoot,P::Exit})==P::Exit);
 CHECK(queried==std::vector<P>({P::Lever,P::Exit}));
 CHECK(choose(true,true,2,false,{})==P::None);
 CHECK(std::isfinite(nearbyLeverScore(4,2,1,2,.65)));
 CHECK(!std::isfinite(nearbyLeverScore(4.01,4,1,0,0)));
 CHECK(!std::isfinite(nearbyLeverScore(2,.99,1,0,0)));
 CHECK(!std::isfinite(nearbyLeverScore(2,2,0,0,0)));
 CHECK(!std::isfinite(nearbyLeverScore(2,2,1,2.01,0)));
 CHECK(!std::isfinite(nearbyLeverScore(2,2,1,0,.651)));
 CHECK(!std::isfinite(nearbyLeverScore(2,2,1,0,std::nan(""))));
 CHECK(nearbyLoot(9,1.5,1));
 CHECK(!nearbyLoot(9.01,0,1));CHECK(!nearbyLoot(1,1.51,1));CHECK(!nearbyLoot(1,0,.999));
}

#include "../EIFormats_field_actor.h"
EI_TEST_CASE(testFieldActingIdentity,"field interaction accepts explicit own actor and rejects foreign dead or absent actors") {
 using namespace ei::coopguest;
 for(Order kind:{Order::Click,Order::Lever,Order::Steal,Order::Belt,Order::Weapon})CHECK(fieldActorOrder(kind));
 for(Order kind:{Order::Train,Order::Topic,Order::Clock})CHECK(!fieldActorOrder(kind));
 CHECK(fieldActorAllowed(2,2,-1,1,true,true));
 CHECK(fieldActorAllowed(3,2,1,1,true,true));
 CHECK(!fieldActorAllowed(3,2,2,1,true,true));
 CHECK(!fieldActorAllowed(1,2,0,1,true,true));
 CHECK(!fieldActorAllowed(3,2,1,1,false,true));
 CHECK(!fieldActorAllowed(3,2,1,1,true,false));
 CHECK(!fieldActorAllowed(0,2,1,1,true,true));
 CHECK(!fieldActorAllowed(3,2,-1,1,true,true));
 CHECK(fieldActor(3,2,1,1,true,true)==FieldActor::Living);
 CHECK(fieldActor(3,2,1,1,false,true)==FieldActor::Fallen);
 CHECK(fieldActor(2,2,-1,1,false,true)==FieldActor::Fallen);
 CHECK(fieldActor(3,2,2,1,false,true)==FieldActor::Invalid);
 CHECK(fieldActor(3,2,1,1,false,false)==FieldActor::Invalid);
}
