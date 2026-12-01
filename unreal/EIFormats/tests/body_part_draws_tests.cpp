// Port audit AUD-30c4cb3: the struck part's random draws. The port drew both location values before every hit and
// so advanced the gameplay generator (and the checks' authored roll streams) for draws the hit never used. The
// original strike setup (0x54f970) draws nothing for a valid aimed part, and its fallback (0x525b20) draws once for
// the hit table and a second time only to pick among the intact parts; unit.gd hit_part does the same.
#include "../EIFormats.h"
#include "ei_test.h"

#include <array>
#include <cstdint>
#include <vector>

using namespace ei;

namespace {
struct Draws {
	std::vector<int> asked;  // which draw (0 the table's, 1 the pick's), in order
	std::vector<uint32_t> values;
	play::PartDraw fn() {
		return [this](int which) {
			asked.push_back(which);
			return values.empty() ? 0u : values[(asked.size() - 1) % values.size()];
		};
	}
};

play::Body body() {
	std::array<play::PartSpec, 6> specs{};
	for (size_t i = 0; i < 6; ++i) specs[i] = {int(i), 0u, i == 1 ? 1.0f : 0.5f, 0.2f};
	return play::makeBody(specs, 40);
}
}  // namespace

EI_TEST_CASE(testBodyPartDraws, "body parts: a hit draws its location only when it uses it") {
	uint32_t armRoll = 0;  // the hit table's left arm (2)
	while (play::hitPart(armRoll) != 2 && armRoll < 1000) ++armRoll;
	CHECK(play::hitPart(armRoll) == 2);

	// A valid aimed part: no draw, at the blow (aimedPart) or at a shot's launch (strikePart).
	play::Body b = body();
	Draws d;
	CHECK(play::aimedPart(b, 4, d.fn()) == 4 && play::strikePart(b, 0, d.fn()) == 0 && d.asked.empty());
	b.parts[3].state = 1;  // an aimed part that is gone refuses the blow, still without a draw
	CHECK(play::aimedPart(b, 3, d.fn()) == -1 && d.asked.empty());

	// Unaimed on an intact part: the table's draw only.
	b = body();
	d = Draws{{}, {armRoll, 1}};
	CHECK(play::aimedPart(b, -1, d.fn()) == 2 && d.asked == std::vector<int>({0}));

	// The table's part gone, a fixed neighbour intact: still one draw.
	b.parts[2].state = 1;
	d = Draws{{}, {armRoll, 1}};
	CHECK(play::strikePart(b, -1, d.fn()) == 3 && d.asked == std::vector<int>({0}));

	// The part and its neighbours gone: the second draw picks among the intact ones (0, 4, 5).
	b.parts[3].state = 1;
	b.parts[1].state = 1;
	d = Draws{{}, {armRoll, 1}};
	CHECK(play::aimedPart(b, -1, d.fn()) == 4 && d.asked == std::vector<int>({0, 1}));

	// Nothing intact: the body, no pick.
	for (auto& p : b.parts) p.state = 1;
	d = Draws{{}, {armRoll, 1}};
	CHECK(play::aimedPart(b, -1, d.fn()) == 1 && d.asked == std::vector<int>({0}));

	// No body table at all: the body, no draw.
	d = Draws{{}, {armRoll, 1}};
	CHECK(play::aimedPart(play::makeBody({}, 10), -1, d.fn()) == 1 && d.asked.empty());

	// The two-value forms keep their answers.
	b = body();
	CHECK(play::aimedPart(b, -1, armRoll, 1) == 2 && play::bodyHitPart(b, armRoll) == 2);
}
