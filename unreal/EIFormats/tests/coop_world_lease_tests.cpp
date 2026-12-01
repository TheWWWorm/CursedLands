#include "../EIFormats_coop_world_lease.h"
#include "ei_test.h"
using ei::coopworld::Lease;
using ei::coopworld::Phase;
EI_TEST_CASE(coopWorldLeaseLoad,"Coop world lease commits only the intended replacement world") {
    Lease lease;CHECK(!lease.begin(0,1));CHECK(!lease.begin(10,0));CHECK(lease.begin(10,7));
    CHECK(!lease.begin(10,8));CHECK(!lease.adopt(8,10,20));CHECK(!lease.adopt(7,11,20));CHECK(!lease.adopt(7,10,10));
    CHECK(!lease.complete(20));CHECK(lease.adopt(7,10,20));CHECK(!lease.adopt(7,10,21));
    CHECK(!lease.complete(21));CHECK(lease.complete(20));CHECK(lease.phase()==Phase::Loaded);CHECK(!lease.complete(20));CHECK(!lease.begin(20,8));
}
EI_TEST_CASE(coopWorldLeaseRollback,"Coop world lease rollback is possible only before adoption and while source is active") {
    Lease lease;CHECK(lease.begin(10,7));CHECK(lease.abort(true));CHECK(lease.phase()==Phase::Lobby);CHECK(!lease.holdSource(10));CHECK(lease.begin(10,8));
    CHECK(lease.adopt(8,10,20));CHECK(!lease.abort(true));CHECK(lease.phase()==Phase::Failed);CHECK(!lease.complete(20));
    Lease vanished;CHECK(vanished.begin(30,9));CHECK(!vanished.abort(false));CHECK(vanished.phase()==Phase::Failed);
}
EI_TEST_CASE(coopWorldLeaseEndPlay,"Coop world lease retains only the explicit source during loading") {
    Lease lease;CHECK(!lease.holdSource(10));CHECK(lease.begin(10,7));CHECK(lease.holdSource(10));CHECK(!lease.holdSource(11));
    CHECK(lease.adopt(7,10,20));CHECK(lease.holdSource(10));CHECK(!lease.holdSource(20));CHECK(lease.complete(20));CHECK(!lease.holdSource(10));
}
EI_TEST_CASE(coopWorldLeaseTravelRollback,"Refused travel restores the loaded source lease and permits a retry") {
    Lease lease;
    CHECK(lease.begin(10,1) && lease.adopt(1,10,20) && lease.complete(20));
    CHECK(lease.beginTravel(20,2) && lease.abort(true));
    CHECK(lease.phase()==Phase::Loaded);
    CHECK(!lease.holdSource(20));
    CHECK(!lease.begin(20,3));
    CHECK(lease.beginTravel(20,3));
    CHECK(lease.adopt(3,20,30) && lease.complete(30));
    CHECK(lease.phase()==Phase::Loaded);
}
