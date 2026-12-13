// The zone loading screen's rules (EIFormats_loading.h, ui/loading_screen.gd).
#include "../EIFormats_loading.h"
#include "ei_test.h"

using namespace ei::loading;

EI_TEST_CASE(testLoadingMovie, "loading screen picks the zone's movie") {
	CHECK(movieFor("gz1g", "Gipat") == "progres1");
	CHECK(movieFor("BZ7G", "ingos") == "progres1");
	CHECK(movieFor("gz2g", "Gipat") == "progres2");
	CHECK(movieFor("lz1", "GIPAT2") == "progres2");
	CHECK(movieFor("iz1", "ingos") == "progres3");
	CHECK(movieFor("sz1", "suslanger") == "progres4");
	CHECK(movieFor("jz1", "jigran") == "progres5");
	CHECK(movieFor("", "") == "progres");
	CHECK(movieFor("x", "astral") == "progres");
}

EI_TEST_CASE(testLoadingStages, "loading screen stages") {
	CHECK(firstFrame(Kind::NewZone) == 0);
	CHECK(firstFrame(Kind::SavedZone) == 0);
	CHECK(firstFrame(Kind::Client) == 8);
	// 20 objects: every 5th, frames 2, 3, 4, 5 (the 20th).
	CHECK(objectFrame(1, 20) == -1);
	CHECK(objectFrame(5, 20) == 2);
	CHECK(objectFrame(10, 20) == 3);
	CHECK(objectFrame(20, 20) == 5);
	// Few objects still step: one object, frame 2.
	CHECK(objectFrame(1, 1) == 2);
	// Forward only, clamped to the last frame.
	CHECK(shownFrame(5, 3, 12) == 5);
	CHECK(shownFrame(5, 6, 12) == 6);
	CHECK(shownFrame(5, 99, 12) == 11);
	CHECK(shownFrame(-1, 0, 12) == 0);
}

EI_TEST_CASE(testLoadingCover, "loading screen keeps its cover over the first frames") {
	CHECK(!coverDone(0, 0));
	CHECK(!coverDone(2, 2));
	CHECK(!coverDone(3, 1));
	CHECK(coverDone(3, 2));
	CHECK(!coverDone(7, 0));
	CHECK(coverDone(8, 0));
}

EI_TEST_CASE(testLoadingDrawStall, "CL-692: stalled loading draws fall back after ten seconds at any tick rate") {
    for (int hz : {30, 120}) {
        for (int firstDraw : {0, 9}) {
            int draws = 0;
            double progress = 0;
            int ticks = 0;
            while (!drawStalled(progress, double(ticks) / hz)) {
                if (++ticks == firstDraw * hz) {
                    ++draws;
                    progress = double(ticks) / hz;
                }
                CHECK(ticks <= (firstDraw + 10) * hz);
            }
            CHECK(ticks == (firstDraw + 10) * hz);
            CHECK(!coverDone(draws, 0));
            CHECK(coverDone(draws + 3, 3));
        }
    }
}
