// Godot ai.gd set_post / _near_post: hand-computed 2D segment and range cases.
#include "../EIFormats_campaignai.h"
#include "ei_test.h"

EI_TEST_CASE(testCampaignFriendCells, "Campaign AI friend list follows the notice cells, not the sight radius") {
    using namespace ei::campaignai;
    // A seer's 9 m: p = 9 x 2 / 32 = 0.5625, the first key at or above it is 1, so D <= 1.
    const double seer = 9.0 * 2.0 / 32.0;
    CHECK(noticeCellListed(seer, 0, 0));
    CHECK(noticeCellListed(seer, 2, 0));    // one whole cell between: the orcs buffed at 21 and 31 m
    CHECK(noticeCellListed(seer, -2, 1));
    CHECK(!noticeCellListed(seer, 2, 2));   // both axes one away: D = sqrt 2 > 1
    CHECK(!noticeCellListed(seer, 3, 0));   // two whole cells between
    CHECK(noticeCellListed(0.0, 1, 1));     // p 0: D 0 still lists the neighbours
    CHECK(!noticeCellListed(0.0, 2, 0));
    CHECK(noticeCellListed(100.0, 10, 10)); // no key reaches it: every cell
    CHECK(!noticeCellListed(100.0, 11, 0));
    // FISTP then truncation: the cell edges of unit.gd's _fistp(x * 2 - 0.5) / 32.
    CHECK(noticeCell(0.0f) == 0);
    CHECK(noticeCell(15.75f) == 0);
    CHECK(noticeCell(16.25f) == 1);
    CHECK(noticeCell(45.6f) == 2);
    CHECK(noticeCell(-20.0f) == -1);
    // AUD-62b310f: the native cell order (ai.gd NOTICE_CELL_ORDER), not the registry order.
    CHECK(noticeCellRank(0, 0) == 0 && noticeCellRank(1, 0) == 1 && noticeCellRank(-1, 1) == 4 && noticeCellRank(-2, 0) == 9);
    CHECK(noticeCellRank(-10, 10) == 440 && noticeCellRank(11, 0) == 441);
    // Registry: a unit one cell east, one at home, one west, a second at home. Read: home, home, east, west,
    // pushed at the head: west, east, second home, first home.
    const std::vector<size_t> order = noticeOrder({{1, 0}, {0, 0}, {-1, 0}, {0, 0}});
    CHECK((order == std::vector<size_t>{2, 0, 3, 1}));
}

EI_TEST_CASE(testCampaignSupportPost, "Campaign AI moving support post and reach fallback") {
    using namespace ei::campaignai;
    SupportPost post;
    CHECK(!nearSupportPost(post, {1, 0}, false)); // no post yet: no walking
    CHECK(nearSupportPost(post, {100, 100}, true)); // already in range
    post.set({0, 0});
    CHECK(post.valid); // world origin is a real post, never a sentinel
    CHECK(nearSupportPost(post, {5, 0}, false));
    CHECK(!nearSupportPost(post, {30, 0}, false)); // strict boundary
    post.set({100, 0});
    CHECK(nearSupportPost(post, {50, 5}, false)); // interior, far from both endpoints
    CHECK(nearSupportPost(post, {105, 0}, false)); // clamp beyond endpoint
    CHECK(!nearSupportPost(post, {50, 30}, false));
    CHECK(!nearSupportPost(post, {131, 0}, false));
    CHECK(nearSupportPost(post, {131, 0}, true)); // in-range cast fallback
    post.set({100, 100});
    CHECK(nearSupportPost(post, {105, 50}, false)); // last two posts, not spawn
    CHECK(!nearSupportPost(post, {0, 0}, false));
    post.set({100, 100}); // repeated stationary tick collapses old segment
    CHECK(post.from.x == 100 && post.from.y == 100);
    CHECK(!nearSupportPost(post, {100, 50}, false));
    post.set({100, 100});
    CHECK(nearSupportPost(post, {100, 129.99f}, false));
    CHECK(!nearSupportPost(post, {100, 130}, false));
    SupportPost saved = post;
    post = {};
    CHECK(!post.valid);
    post = saved;
    CHECK(nearSupportPost(post, {105, 100}, false));
}

EI_TEST_CASE(testCampaignLifeReach, "Campaign AI keeps a noticed unit by the buffed life sense times the target's life detectability (CL-202)") {
    using namespace ei::campaignai;
    // An NPC observer with a base life sense of 10 m and a +2 m buff keeps a non-hostile unit (detectability 1) at
    // 12.4 m, past its base sense; the unbuffed 10 m dropped it.
    const float buffed = lifeReachCm(12.0f, 1.0f, false);
    CHECK(std::fabs(buffed - 1260.0f) < 0.01f);
    CHECK(keepsNoticed(false, false, false, 1240.0f, 0.0f, buffed));
    CHECK(!keepsNoticed(false, false, false, 1240.0f, 0.0f, lifeReachCm(10.0f, 1.0f, false)));
    // The target's detectability scales it; a party observer has no 1.05.
    CHECK(std::fabs(lifeReachCm(10.0f, 0.5f, false) - 525.0f) < 0.01f && std::fabs(lifeReachCm(10.0f, 1.0f, true) - 1000.0f) < 0.01f);
    CHECK(!keepsNoticed(true, false, false, 1000.0f, 0.0f, lifeReachCm(10.0f, 1.0f, true)));
}
