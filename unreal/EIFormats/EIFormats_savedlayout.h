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

// CL-322: the side quest overlay a zone merges. A restored zone (an explicit load, a revisit) merges the overlay
// its rows were numbered with: the VM's recorded quest world "q:<id>" (VM::saveState questSource), even when that
// quest has been finished since, else every later row binds to another actor. Without a recorded overlay, the
// campaign's active quest for the map (SideQuests.active_in).
inline std::string overlayToMerge(const std::string& savedQuestSource, const std::string& active) {
	if (savedQuestSource.size() > 2 && savedQuestSource.compare(0, 2, "q:") == 0) return savedQuestSource.substr(2);
	return active;
}

// CL-324: how many of a restored zone's saved AddMob files have their unit records before the side quest's. A zone
// that merged its overlay when its rows were saved keeps the place it recorded (0, the zone's own records, for a
// quest merged at arrival); one saved without an overlay (the quest taken since) has every saved file's units first,
// so the saved rows keep their actors and the quest's units follow them. Godot keys its rows by uid and simply adds
// the quest's units.
inline int questUnitsAfterMobs(const std::string& savedQuestSource, int savedAfter, int savedMobs) {
	if (savedQuestSource.size() > 2 && savedQuestSource.compare(0, 2, "q:") == 0)
		return savedAfter < 0 ? 0 : savedAfter > savedMobs ? savedMobs : savedAfter;
	return savedMobs;
}

}  // namespace ei::savedlayout
