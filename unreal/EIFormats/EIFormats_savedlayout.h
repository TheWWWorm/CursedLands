#pragma once
// A saved zone's unit rows are keyed by the map's spawn index: the zone's own records, then each saved AddMob
// file's records in order. When a saved extra MOB is unavailable now (or the layout otherwise shifted), the later
// files' actors take its indices and restore binds the old rows to the wrong actors (port audit AUD-907ca12: the
// second file's NPC loaded with the first one's id and HP). Godot keys NPC state by object id; the port refuses
// such a save instead of guessing.
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace ei::savedlayout {

struct Row {
	bool present = false;
	bool hasIdentity = false;
	int64_t identity = 0;
};

// Every saved AddMob file was added again (a missing one shifts every later file's records).
inline bool addedMobsRestored(size_t savedMobs, size_t restoredMobs) { return restoredMobs == savedMobs; }

// The rows still describe this map: every saved AddMob file was added again, the row count matches the spawn
// records (an empty zone record, as a first arrival's, describes nothing), and a present row whose saved identity
// is an authored id here sits at that id's record (restored dynamic ids have no authored record).
inline bool matches(const std::vector<Row>& rows, size_t savedMobs, size_t restoredMobs, const std::vector<int64_t>& spawnNids) {
	if (!addedMobsRestored(savedMobs, restoredMobs)) return false;
	if (rows.empty()) return true;
	if (rows.size() != spawnNids.size()) return false;
	std::map<int64_t, size_t> slots;
	for (size_t i = 0; i < spawnNids.size(); ++i)
		if (spawnNids[i]) slots[spawnNids[i]] = i;  // the last record of an id, as the credited opening check took it
	for (size_t i = 0; i < rows.size(); ++i) {
		if (!rows[i].present || !rows[i].hasIdentity) continue;
		const auto it = slots.find(rows[i].identity);
		if (it != slots.end() && it->second != i) return false;
	}
	return true;
}

// CL-322 / CL-324 / CL-730: the side quest overlays whose unit records a zone's spawns hold, in spawn order. A
// zone's rows are keyed by spawn index, so a restored zone (an explicit load, a revisit) places the units of every
// overlay its rows were numbered with, each after the saved AddMob files it followed (0: right after the zone's own
// records). Only the campaign's active quest for the map (SideQuests.active_in) plays: a recorded quest that is not
// it is retired (its records keep their places and spawn nothing, as Godot, which keys its rows by uid, drops a
// finished quest's units), and the active quest's script alone merges. An active quest the rows do not hold yet (taken
// since the save) follows every saved AddMob file. A save before the list (CL-730) recorded one overlay, the VM's
// quest world "q:<id>" with its place, and numbered its units as the quest map has them (moved false: CL-729's fresh
// ids are not applied to those rows).
struct QuestOverlay {
	std::string id;
	int after = 0;         // saved AddMob files whose unit records come before this overlay's
	bool retired = false;  // not the active quest: places its records, spawns none, merges no script
	bool moved = true;     // CL-729: its units that share a NID with the zone's AddMob files moved to fresh ids
};

inline std::vector<QuestOverlay> questOverlays(std::vector<QuestOverlay> saved, const std::string& savedQuestSource,
	int savedAfter, int savedMobs, const std::string& active) {
	const auto clampAfter = [savedMobs](int after) { return after < 0 ? 0 : after > savedMobs ? savedMobs : after; };
	if (saved.empty() && savedQuestSource.size() > 2 && savedQuestSource.compare(0, 2, "q:") == 0)
		saved.push_back({savedQuestSource.substr(2), savedAfter, false, false});
	std::vector<QuestOverlay> out;
	bool haveActive = false;
	for (QuestOverlay o : saved) {
		if (o.id.empty()) continue;
		bool seen = false;
		for (const QuestOverlay& k : out) seen = seen || k.id == o.id;
		if (seen) continue;
		o.after = clampAfter(o.after);
		o.retired = o.id != active;
		haveActive = haveActive || !o.retired;
		out.push_back(o);
	}
	if (!active.empty() && !haveActive) out.push_back({active, savedMobs < 0 ? 0 : savedMobs, false, true});
	return out;
}

}  // namespace ei::savedlayout
