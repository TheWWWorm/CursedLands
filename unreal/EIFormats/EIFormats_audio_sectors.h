#pragma once
#include "EIFormats_audio.h"
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ei {
namespace ambient {
// AUD-7f154e5: the ambient tick votes every 55 ms over the nine sectors round the listener, and each vote scanned
// every sector's 32 x 32 ground and liquid cells again. A map's ground types never change after it loads, so each
// sector is counted once per terrain (Godot's ambient_sound.gd keeps the same histogram cache); the distances and
// directions are still worked out at every vote.
class SectorCountCache {
public:
	std::vector<float> operator()(const Terrain& t, int sx, int sy) {
		// Another terrain clears it: its address, buffers or map name differ (a new zone's terrain may reuse a freed
		// one's memory, but then its name tells it apart; the same map loaded again has the same ground).
		if (&t != terrain_ || t.ground.data() != ground_ || t.liquidGround.data() != liquid_ || t.prefix != prefix_
			|| t.sectorsX != sectorsX_ || t.sectorsY != sectorsY_) {
			counts_.clear();
			terrain_ = &t;
			ground_ = t.ground.data();
			liquid_ = t.liquidGround.data();
			prefix_ = t.prefix;
			sectorsX_ = t.sectorsX;
			sectorsY_ = t.sectorsY;
		}
		const auto key = std::make_pair(sx, sy);
		auto found = counts_.find(key);
		if (found == counts_.end()) {
			++scans;
			found = counts_.emplace(key, sectorCounts(t, sx, sy)).first;
		}
		return found->second;
	}
	void clear() {
		counts_.clear();
		terrain_ = nullptr;
		ground_ = liquid_ = nullptr;
		prefix_.clear();
	}
	int scans = 0;  // sectors counted from the ground

private:
	const Terrain* terrain_ = nullptr;
	const uint8_t* ground_ = nullptr;
	const uint8_t* liquid_ = nullptr;
	std::string prefix_;
	int sectorsX_ = 0, sectorsY_ = 0;
	std::map<std::pair<int, int>, std::vector<float>> counts_;
};
}  // namespace ambient
}  // namespace ei
