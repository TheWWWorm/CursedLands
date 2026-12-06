#pragma once
// Game.revive_target and Revive.order's helper on every seat (CL-330). game.gd:370-377 asks revive_target on every peer
// for the use cursor, the "Help %s up" label, the pad's targets and the click; revive.gd:35-39 judges the body,
// revive.gd:53-54 a helper and revive.gd:59-65 picks the nearest. The host's ReviveTarget / SelectedReviver and the
// authority's ReviverFor (EIRevive.cpp) and a guest's GuestCanRevive (EICoopGuestClient.cpp) restated it with
// different checks (Obeys "loot" against canRequest Move, the party lists against the PartyHero trait, a shown body on
// the guest alone). Each seat now reads its own units into these facts and runs helper().

#include "EIFormats_progression.h"

#include <cstdint>
#include <vector>

namespace ei::revive {

// A unit as a seat knows it: a host AEIUnit, or a guest's record of the host's row.
struct Unit {
	uint64_t id = 0;          // the seat's key: a body does not help itself up
	bool alive = false;
	bool visible = false;     // shown to the seat (not script-hidden, not fogged): game.gd pick_hover holds no hidden unit
	bool heroRecord = false;  // a hero or hired companion (Revive: has_meta("hero")); a tamed animal has none
	bool party = false;       // a body: a player's party member (Revive.revivable: t.controller >= 0)
	bool obeys = false;       // a helper: this player may order it now (no script block; a guest's own unit)
	double x = 0, y = 0;      // ground position, for the nearest helper
};

// Revive.revivable on a seat: a fallen party hero or companion the seat is shown, with the option on (the host's
// setting; a guest follows the host's, revive.gd:26-31).
inline bool revivable(const Unit& body, bool option) {
	return body.visible && body.party && progression::revivable(!body.alive, option, body.heroRecord);
}

// Revive.can_help over the seat's selection and Revive.order's choice: the index of the nearest selected unit that
// may help the body up (the first of equals), -1 for none. A seat may offer the revive when it is not -1.
inline int helper(const Unit& body, bool option, const std::vector<Unit>& selection) {
	if (!revivable(body, option)) return -1;
	int best = -1;
	double bestDistance = 0;
	for (size_t i = 0; i < selection.size(); ++i) {
		const Unit& u = selection[i];
		if (!u.obeys || !progression::canHelp(u.alive, u.visible, u.heroRecord, u.id == body.id)) continue;
		const double dx = u.x - body.x, dy = u.y - body.y, d = dx * dx + dy * dy;
		if (best < 0 || d < bestDistance) {
			best = int(i);
			bestDistance = d;
		}
	}
	return best;
}

// unit.gd _do_use for the revive (a use other than looting): a helper that is not kneeling crosses from the pose it
// shows into the kneeling pose (ST_WARRY) before the held clip starts its hold, and back to that pose once the work is
// done, when its model has the held clip (AUD-343a34e).
inline bool kneelCross(bool kneeling, bool hasClip) {
	return hasClip && !kneeling;
}

// unit.gd _do_use for a lever use, a theft or a loot: a use kneels unless the unit kneels already; a loot only from
// a crawl (a standing looter bends down in its own clip). The crossing plays when the model has the use clip
// (AUD-59ddebe).
inline bool useKneels(bool loot, bool kneeling, bool crawling, bool hasClip) {
	return hasClip && (loot ? crawling : !kneeling);
}

}  // namespace ei::revive
