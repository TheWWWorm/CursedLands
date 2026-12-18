#pragma once

// Hero training (game/skills.gd Skills, game/perks.gd Perks): skill prices on
// the original's experience curve, ability prices as the cheapest legal order
// of the known ranks, and what can be learnt next.

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace training {

// Skills.curve: Skill Val 1 x 1.61 ^ (level / Skill Val 2) (ai.reg RPG: 50, 5).
double curve(double level);
// Skills.span_cost: curve(to) - curve(from), truncated.
int spanCost(double from, double to);
// Shared by training, the camp widget and auto-spending. A lower cap never erases paid ranks.
constexpr int HighestTrainable = 150;
int skillLimit();
void setSkillLimit(int limit);
// Skills.cost: one point more (at least 1; 0 at the limit).
int skillCost(const play::Training& t, int skill);
// Skills.raise: pays the cost out of the unspent experience.
bool raiseSkill(play::Training& t, float& exp, int skill);
// GiveSkill also writes three bytes outside the six camp skills. They affect
// the price of later grants, but are neither perks nor valid GetSkill names.
struct ScriptProgress {
	std::array<int, 3> hidden{};  // backstab, stealth, awareness
	float debt = 0;
};
play::Training scriptBase(const Database& db, const std::string& prototype, ScriptProgress& progress);
// A reduction leaves the cost pending. Only a positive balance is credited,
// equally to spent and total experience. A plain camp record has no hidden slots.
bool scriptTrain(play::Training& t, float& total, const std::string& skill, int n, ScriptProgress* progress = nullptr);
// GiveStrength / GiveDexterity / GiveIntelligence(unit, n) (vm.gd): the
// attribute grows by n; strength also adds 0.2 muscle (complexion y) and
// dexterity takes 0.2 fat (x, not below 0) once per call. False for another name.
bool scriptAttribute(play::Training& t, Vec3& complexion, const std::string& builtin, int n);
// vm.gd _on_var_changed: "apartyn<N>" (hire / dismiss mercenary N, an
// integer) -> N; -1 for any other variable. mercName(N): its map name "merc<N>".
int mercOfVar(const std::string& key);
std::string mercName(int n);
// Script party references (vm.gd AddUnitToParty / RemoveUnitFromParty,
// CampaignState.party_member): "Party::Unit" names a unit of a named party,
// a bare "Unit" one of the current (main, "") party.
struct PartyRef {
	std::string party, unit;
};
PartyRef partyRef(const std::string& ref);
// vm.gd MERC_HOME: mercenary i's (1..10) home village zone; "" for another i.
std::string mercHome(int i);
// vm.gd recalc_merc_briefings (the original's RecalcMercBriefings, also run at
// a party's deployment and after every conversation): the ten mercenaries'
// engine-managed conversation topics b.merc<i>.n<k>_<i> (n1 hire, n3 hire
// again, n2 dismiss at home, n8 not yet, n9 party full, n10 farewell, n11
// nothing to say) and amerc_<i> (1 may be hired, 2 was hired). Per merc:
// known (recruited by some party), here (in the current party), named (a
// current roster member is named merc<i>); hired: the current party's
// living members besides the hero. Returns the writes in order.
struct MercRoster {
	bool known = false, here = false, named = false;
};
std::vector<std::pair<std::string, float>> mercBriefings(const std::string& zone, const std::function<float(const std::string&)>& get,
	const std::array<MercRoster, 11>& mercs, int hired);
// vm.gd recalc_merc_briefings for one player (_merc_of): a mercenary in the shared world is that player's when it
// hired it (here, and hired while alive), another player's known. Returns the player's hired count.
struct MercHolder {
	int merc = 0;
	long long owner = 0;
	bool alive = true;
};
inline int mercRosterFor(long long player, const std::vector<MercHolder>& held, std::array<MercRoster, 11>& mercs) {
	int hired = 0;
	for (const MercHolder& h : held) {
		if (h.merc < 1 || h.merc > 10) continue;
		MercRoster& m = mercs[size_t(h.merc)];
		m.known = true;
		if (h.owner == player) {
			m.here = true;
			hired += h.alive ? 1 : 0;
		}
	}
	return hired;
}
// session.gd: a new companion joins the player who finished its conversation; LiA's Kel (merc2) stays with the
// host outside a quest map (_story_companion).
inline long long followerOwner(bool storyCompanion, long long speaker) { return storyCompanion || speaker < 0 ? 0 : speaker; }
// merc_briefing_done's key b.merc<i>.n<k>_<i> (any case): {i, k}; {0, 0} otherwise.
std::pair<int, int> mercTopic(const std::string& key);
// The remake option merc_travel (vm.gd _keep_travelling_merc): the story's
// farewell keys keep a hired companion's record for the next region: the
// standard topic b.merc<i>.n10_<i> and the story's own b.merc<i>.n<i>_10
// (bz7g / bz11k). The companion's number, 0 for any other key.
int mercFarewell(const std::string& key);
// _deploy_parties / _spawn_merc: a waiting companion's record deploys at a
// zone entry, but not in the zone where it said farewell (any case).
bool mercTravelDeploys(bool waiting, const std::string& waitingZone, const std::string& zone);
// pet_party_active: a tamed animal is on the field only with the party that tamed it.
bool petPartyActive(bool pet, const std::string& petParty, const std::string& currentParty);
// A party record on the field in this zone: mercTravelDeploys and petPartyActive together. The one rule for the
// host's deploy, the saved script identities and the guest's opening actors (CL-319).
bool partyRecordOnField(bool waiting, const std::string& waitingZone, const std::string& zone, bool pet,
	const std::string& petParty, const std::string& currentParty);
// A party record a zone's arrival deploys: a mercenary who fell stays behind (Godot's travel with revival on or
// off; the destination scripts read the death flag), a same-zone load revives it (Port audit AUD-bcb4ed9).
bool partyRecordArrives(bool arrival, bool merc, bool pet, bool dead);
// AUD-4f0cc02: a zone's own unhired NPC whose map name is merc<N> left with the party when the arriving party
// brings companion N (arrivingMercs): the travelling companion is that NPC. Before, a first visit to its home
// after an away hire kept the authored NPC beside the companion (two actors, the name finding the village one).
bool mercLeftWithParty(const std::string& npcName, bool npcHired, bool npcPet, const std::vector<int>& arrivingMercs);
// CampaignState._bag_name: a script's party name as found: itself when it is
// the current party or a party that exists, else the main party "".
std::string partyName(const std::string& party, const std::string& current, const std::vector<std::string>& existing);
// CampaignState.party_member's match: a record's unit name (any case), else
// "Hero" for a roster's first record (the main hero has no unit name).
bool memberIs(const std::string& unitName, int index, const std::string& name);
// CampaignState.copy_stats on attributes: the remake's record holds str / dex
// / int as sums; the port holds grants over the prototype's npcs row (25 / 25
// / 20 without one). The target's grants are the source's sums minus its own
// row's.
std::array<int, 3> copiedGrants(const Database& db, const std::string& fromProto, const std::array<int, 3>& fromGrants,
	const std::string& toProto);
// CampaignState.move_loot on the port's bags (item -> count) and money:
// AddLoot adds `from`'s items and money to `to`; CopyLoot (copy) empties `to`
// first. `same`: both name one party (one bag): CopyLoot clears its items and
// keeps its money, AddLoot doubles both, as the remake's list code does.
void moveLoot(std::map<std::string, int>& from, int& fromMoney, std::map<std::string, int>& to, int& toMoney, bool copy, bool same);
// The parties' quest items. The live list (HaveItem's) belongs to `owner`, the party last deployed, which
// SetCurrentParty leaves. `held` is the player's store (game.exe player + 0x70): the owner's items the zone did not
// give back (Q-138, ACC-53f4846). `stored` holds each named party's snapshot, written when its items are collected;
// giving items back leaves it whole, and CopyLoot / AddLoot read and write these snapshots (CL-735: LiA 1.02 keeps
// Kel's fragments in Jigran1's snapshot after cz2j gave them back live, and AddLoot carries them to Jigran2;
// docs/validation/lia-party-inventory-2026-10-24.md).
struct QuestBags {
	std::map<std::string, std::map<std::string, int>> stored;
	std::string owner;
	std::map<std::string, int> held;
};
// Leaving a zone (CWorldServer::CollectParty 0x590a40 -> StorePlayerItems 0x590160, also before RedeployParty):
// every live item is added to the player's store (Party::AddItem, counts summed), the live list empties, and the
// owner's snapshot becomes that store. An edge zone stores nothing (zone mode 4); storeQuestBags always stores.
void storeQuestBags(QuestBags& bags, std::map<std::string, int>& live);
bool questItemsStoredOnLeaving(const std::string& zoneType);
// The zone a party deploys in, for RestorePlayerItems 0x590460 / TakeZoneQuestItems 0x5901e0.
struct QuestItemZone {
	std::string zone;          // its map.txt id ("gz3g"), compared without case to an item's zone list
	std::string type;          // its map.txt kind: "game" (a battle zone), "brief" (a base) or "edge"
	bool multiplayer = false;  // a network game (the original's client branch): every stored item comes back
	std::vector<int> keyIds;   // the key ids its usable objects ask for (zoneKeyIds)
};
// The key ids a zone's usable objects ask for (MapObject::IsUsable / KeyId): a lever whose lock mask
// (LEVER_SCIENCE_STATS {mask, id, level}) is set asks for its id when the mask has the by-id bit 8, else for 0.
std::vector<int> zoneKeyIds(const std::vector<std::vector<int32_t>>& leverSciences);
// Whether a stored quest item comes back in the zone: never in an edge zone; every item in a base, in a
// network game or in another zone mode; in a battle zone only an item whose zone list names the zone or whose
// quest id (items.idb script_id) one of the zone's usable objects asks for.
bool questItemReturns(const QuestItemZone& zone, const std::vector<std::string>& itemZones, int scriptId);
// The same for an item id, its zone list and script_id read from items.idb's quest_items.
bool questItemReturns(const Database& db, const QuestItemZone& zone, const std::string& item);
// Deploying (RestorePlayerItems): the player's store becomes the current party's snapshot, less what is live
// already (a network trip gave it back at the departure); the items in it that `returns` accepts move to the live
// list, the rest stay held. The snapshot is kept. The live items now belong to `current`.
void restoreQuestBags(QuestBags& bags, std::map<std::string, int>& live, const std::string& current,
	const std::function<bool(const std::string&)>& returns);
// move_loot's quest items: the target's store (made when missing;
// CopyLoot clears it first, also for one party) takes the source's entries.
// The live items do not move (the original's loot lists are the parties').
// Lua AddLoot uses Party::AddItem for every item, including an existing
// quest stack. Legacy named-party transfers keep Dictionary.merge.
void moveQuestLoot(QuestBags& bags, const std::string& from, const std::string& to, bool copy, bool addCounts = false);
// Skills.LIST index of a skill name, -1 for none.
int skillIndex(const std::string& name);

// A perk code's family: the code without its trailing rank digits.
std::string family(const std::string& code);
// Perks._rounded_price: below 4 x its power of ten the price keeps one more
// digit (prices under 40 are truncated), else it rounds to the power.
double roundedPrice(double p);
// CampView._cost_text: "%d" under 1000, then "%.1fk", "%dk", "%.1fm", "%dm",
// "%.1fg"; a negative cost is the int32 maximum.
std::string costText(int64_t c);

// The hero's Strength, Dexterity and Intelligence as its sheet shows them (heroStats: the npcs row, the script's
// grants and the attribute perks), which a perk's floors are checked against (PAR-8a7f111).
std::array<float, 3> heroAttributes(const Database& db, const std::string& prototype, const play::Training& t);

// Perks over the perks table (rows in table order, lower-case codes).
class Perks {
public:
	explicit Perks(const Database& db);
	const DbRow* row(const std::string& code) const;
	// Perks.available: active rows not known whose prerequisite is "none" or
	// known, in table order. With the hero's Strength, Dexterity and Intelligence (heroAttributes), also only the rows
	// whose floors it meets (PAR-8a7f111: game.exe UnitStats::CanLearn 0x5260a0, record +0x24/+0x28/+0x2c against the
	// unit's +0x10/+0x18/+0x20; Lost in Astral's first ranks need Str 21/30, Dex 30 or Int 30, the base game's none).
	std::vector<std::string> available(const play::Training& t, const std::array<float, 3>* attributes = nullptr) const;
	// Perks.total_price: the cheapest legal order of the known ranks; a rank
	// costs (curve(its cost) - curve(its prerequisite's cost)) x Perk Power
	// Base ^ (ranks bought before it), rounded (roundedPrice).
	double total(const std::vector<std::string>& known);
	// Perks.legacy_total: the remake's older price of the ranks in the order they were learnt, each known rank once,
	// the i-th costing its rank price x Perk Power Base ^ i, rounded (AUD-4ae3f87).
	double legacyTotal(const std::vector<std::string>& known) const;
	// Perks.cost: the total with the rank less the total without it (at least
	// 1); 0 for a known or unknown code.
	int64_t cost(const std::vector<std::string>& known, const std::string& code);
	// Perks.learn: an available rank the unspent experience pays for.
	bool learn(play::Training& t, float& exp, const std::string& code,
		const std::array<float, 3>* attributes = nullptr);
	// CampView._perk_desc: a family's ranks from its first rank's row (up to
	// three), with the group (that row's index / 3) and each modifier.
	struct Rank {
		std::string code;
		int group = 0, modifier = 0;
	};
	std::vector<Rank> ranks(const std::string& fam) const;
	// A rank's required_perk (lower-case), "none" for none.
	std::string required(const std::string& code) const;

private:
	// An owned rank and the owned ranks that require it, by shape: its price and its children's shapes (sorted). A
	// family is a chain; an edited table's shared prerequisite is one node with several children, so it is counted
	// once (AUD-dd94b05: each leaf's own chain counted it again and charged an extra rank).
	struct Shape {
		double price = 0;
		std::vector<int> children;
		std::vector<double> ranks;  // every price in the subtree
	};
	std::vector<std::string> codes_;
	std::vector<const DbRow*> rows_;
	std::map<std::string, size_t> index_;
	std::map<std::string, double> rankPrice_;
	std::vector<Shape> shapes_;
	std::map<std::pair<double, std::vector<int>>, int> shapeIds_;
	// A subtree's ways to lose one leaf rank (the last bought): that leaf's price and the shape left (-1 none).
	std::map<int, std::vector<std::pair<double, int>>> removals_;
	int shapeOf(double price, std::vector<int> children);
	const std::vector<std::pair<double, int>>& removals(int id);
	std::map<std::vector<int>, double> totals_, bounds_;
	std::map<std::vector<std::string>, double> allocations_;
	double bound(const std::vector<int>& state);
	double minimum(const std::vector<int>& state);
};

// CampView._perk_help_effect: a rank's effect line by its group: the
// infoskill key (-1 for none), the value and whether it is a percentage.
struct Effect {
	int key = -1, value = 0;
	bool percent = false;
};
Effect perkEffect(int group, int modifier);

// CampView._skill_desc: the numbers under a skill's title: infoskill_5 and
// the level, then for melee / archery (infoskill_6) and Use/Steal
// (infoskill_9) level + Dex - 25 truncated.
std::vector<std::pair<int, int>> skillNumbers(int skill, int level, float dex);

// TrainingRefund (game/training_refund.gd): the remake's "Reset skills..."
// and right-click unlearning. Heroes trained in the port were always priced
// by the current rules; a hero imported from Godot brings its legacy pricing
// credit (Training::refundCredit, AUD-4ae3f87).
// prepare: a valid version-2 record's credit (finite, at least 0, at most
// 1e9, sanitize's ceiling), else the legacy total less the current total.
double legacyCredit(Perks& p, const std::vector<std::string>& known, const double* stored);
// _skill_value: each skill's levels from 0, a step costing
// max(1, spanCost(n, n + 1)).
double skillValue(const play::Training& t);
// amount: the skill value plus Perks.total_price plus the credit; a partial
// reset (restore the starting allocation, `baseline` = heroTraining) less the
// baseline's skill value and total.
double refundAmount(Perks& p, const play::Training& t, const play::Training& baseline, bool full);
// reason: "" when the reset can run, else its English RemakeText key. A null
// baseline is a hero without an npcs row.
std::string refundReason(Perks& p, const play::Training& t, float exp, const play::Training* baseline, bool full);
// refund: skills and perks to the baseline (partial) or nothing (full), the
// amount added to the unspent experience; the credit is spent (start).
bool refund(Perks& p, play::Training& t, float& exp, const play::Training* baseline, bool full);
// rank_value: a skill's last level (max(1, its step)), a known rank no other
// known rank requires (the total with it less the total without it), else 0.
double rankValue(Perks& p, const play::Training& t, bool perk, const std::string& code);
// unlearn_rank: removes that level or rank and refunds its value.
bool unlearnRank(Perks& p, play::Training& t, float& exp, bool perk, const std::string& code);
// _process_training_hold "unperk": a family's highest learnt rank by code
// order, "" when none is left.
std::string highestRank(const play::Training& t, const std::string& fam);

}  // namespace training
}  // namespace ei
