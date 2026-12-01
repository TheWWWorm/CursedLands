#include "../EIFormats_coopguest.h"
#include "ei_test.h"

EI_TEST_CASE(testSceneryReplaceableSections, "scenery snapshots recover loss without regressing either complete section") {
    using namespace ei::coopguest;
    CHECK(acceptScenerySnapshot(3,7,3,7,0,0,-1,-1,2,1,1));
    // A lift keeps moving while lever state is unchanged. The old patch
    // receiver rejects this complete document, so it cannot be reused as-is.
    CHECK(!acceptScenery(3,7,3,7,1,4,1,3,2,1,1));
    CHECK(acceptScenerySnapshot(3,7,3,7,1,4,1,3,2,1,1));
    CHECK(acceptScenerySnapshot(3,7,3,7,1,4,1,4,2,1,1));
    CHECK(acceptScenerySnapshot(3,7,3,7,2,4,1,4,0,0,0));
    CHECK(!acceptScenerySnapshot(3,7,3,7,0,5,1,4,2,1,1));
    CHECK(!acceptScenerySnapshot(3,7,3,7,2,3,1,4,2,1,1));
    CHECK(!acceptScenerySnapshot(2,7,3,7,2,5,1,4,2,1,1));
    CHECK(!acceptScenerySnapshot(3,6,3,7,2,5,1,4,2,1,1));
    CHECK(!acceptScenerySnapshot(3,7,3,7,-1,5,1,4,0,1,0));
    CHECK(!acceptScenerySnapshot(3,7,3,7,2,-1,1,4,2,0,1));
    CHECK(!acceptScenerySnapshot(3,7,3,7,2,5,1,4,SceneryMaxLevers+1,1,1));
    CHECK(!acceptScenerySnapshot(3,7,3,7,2,5,1,4,2,SceneryMaxObjects+1,1));
    CHECK(!acceptScenerySnapshot(3,7,3,7,2,5,1,4,2,1,SceneryMaxFiles+1));
}
