#pragma once
#include <string>
// Taming (spells.gd Spells.tame, the original 551ae0): the charm spell
// (case 0x24) works when its power exceeds the target's current stage x 10
// plus its prototype's "tame skills", so the three stages need tame, tame + 10
// and tame + 20 whatever the creature's level. At stage 1 the target stops
// being hostile to the tamer's side, at 2 it takes that side, and at 3 it
// joins the tamer's party. Only a player-owned caster can complete stage 3.
// A unit a player owns is never tamed. A failure undoes a taming the
// tamer's side had begun (552280) and counts as an attack between non-friends.
// A player's charm tries until the target has the caster's player (6818aa).
// An NPC caster makes one attempt.

namespace ei {
namespace spells {
constexpr int PetStage = 3;
inline bool tameSucceeds(int stage, float power, float tameSkills, bool owned) {
	return !owned && power > float(stage) * 10.0f + tameSkills;
}
inline int nextTameStage(int stage, bool playerCaster) {
	if (stage < PetStage - 1) return stage + 1;
	return playerCaster ? PetStage : stage;
}
// Native snapshots now keep ownership independently of the taming threshold.
// Older standalone records retain their stage fallback until the archive can
// compare them with its explicit travelling-pet roster.
inline bool savedPet(int stage, bool hasPetState, bool pet, bool petRecord) {
	return hasPetState ? pet : petRecord || stage >= PetStage;
}
// The stage a charm of `power` leaves from `stage`: tried once, and for a
// player's caster again while it succeeds until the pet stage; a failed try
// undoes a taming the same tamer's side had begun (stage 0). So a player's
// charm too weak for the pet stage ends at 0 with "Can't charm". ok: the
// last try succeeded. sameTamer: the stage was reached by this caster's side.
inline int charmStages(int stage, float power, float tameSkills, bool owned, bool playerCaster, bool sameTamer, bool& ok) {
	for (bool first = true; first || (ok && playerCaster && stage < PetStage); first = false) {
		ok = tameSucceeds(stage, power, tameSkills, owned);
		if (!ok) return stage != 0 && (sameTamer || !first) ? 0 : stage;
		stage = nextTameStage(stage, playerCaster);
	}
	return stage;
}
// campaign_state.gd pet_party: the party key a pet belongs to. Lost in Astral's temporary parties share the main
// party's animals; only Shaina's party keeps its own (Port audit AUD-934b5a2: a pet was parked under a temporary name).
inline std::string petParty(const std::string& campaign, const std::string& currentParty) {
	return campaign != "lost_in_astral" || currentParty == "Shaina" ? currentParty : std::string();
}
}  // namespace spells
}  // namespace ei
