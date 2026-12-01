// The remake option smile_faces (game/smile_faces.gd SmileFaces): the party's
// portraits smile (the Kill acknowledgement's "a" face) also after a won
// fight, taking loot, a successful theft, or a quest completion or reward. Every
// Check seconds the hostiles engaged with the party (attacking or casting
// at one of its units, or its units' targets) join the fight's foes; after
// Quiet checks with none the fight ends, won when one of its foes died, was
// removed or flees and no other foe, still hostile, stands within Near
// metres of a living party member.
#pragma once

#include "EIFormats.h"
#include <cmath>
#include <set>
#include <vector>

namespace ei {
namespace smiles {

constexpr float Check = 0.25f;  // s between the fight checks (Session tick)
constexpr int Quiet = 2;        // checks without an engaged hostile that end a fight
constexpr float Near = 15.0f;   // m
constexpr int Code = 0x30;      // the Kill acknowledgement's face (Portrait.acknowledge)

// CampaignState.quests remembers a completed quest by its id, across zones.
// An objective, a failed/withdrawn quest or a repeated completion gives no smile.
inline bool recordCompletion(std::set<std::string>& completed, const play::QuestVar& q, float value) {
	return q.valid && q.objective < 0 && std::abs(value - 2.0f) < 0.00002f && completed.insert(q.quest).second;
}

// A foe of the fight when it ended: beaten (dead, gone or fleeing), else
// whether it stands hostile within Near of a living party member.
struct FoeState {
	bool beaten = false;
	bool nearParty = false;
};

// SmileFaces._won: a foe beaten and none of the others still near.
inline bool won(const std::vector<FoeState>& foes, bool partyAlive = true) {
	if (!partyAlive) return false;
	bool beaten = false;
	for (const FoeState& f : foes) {
		if (f.beaten) {
			beaten = true;
			continue;
		}
		if (f.nearParty) return false;  // the party broke off; the foe is still there
	}
	return beaten;
}

// SmileFaces.battle_tick for the single player's party.
struct Tracker {
	int quiet = 0;
	bool active = false;
	// The caller keeps weak references to the fight's participants until it ends.
	bool tick(bool engaged) {
		if (engaged) {
			quiet = 0;
			active = true;
			return false;
		}
		if (!active || ++quiet < Quiet) return false;
		active = false;
		return true;
	}
};

}  // namespace smiles
}  // namespace ei
