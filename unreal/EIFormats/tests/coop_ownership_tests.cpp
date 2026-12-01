#include "../EIFormats_coop.h"
#include "ei_test.h"

EI_TEST_CASE(coopOwnershipRead,"Coop ownership read distinguishes host guest missing and epoch-cleared grants") {
    ei::coop::Authority core({2,"cursed_lands","content","rules"});
    CHECK(core.begin_world(1,"gz1g",{0,0,100,100}));
    core.grant(10,0);core.grant(20,1);
    ei::coop::Player owner=999;
    CHECK(core.owner(10,owner));CHECK(owner==0);
    CHECK(core.owner(20,owner));CHECK(owner==1);
    CHECK(!core.owner(30,owner));CHECK(!core.owner(0,owner));
    CHECK(core.begin_world(2,"gz1g",{0,0,100,100}));
    CHECK(!core.owner(10,owner));CHECK(!core.owner(20,owner));
    core.grant(20,0);CHECK(core.owner(20,owner));CHECK(owner==0);
    core.grant(20,1);CHECK(core.owner(20,owner));CHECK(owner==1);
}
