#pragma once
// Lost in Astral paid offers: the buyer's own purse picks the authored success or refusal row, when the topic list
// is built and again when a topic is chosen (port audits AUD-0e355d3 and AUD-e71d935).
//
// The shipped bz5h (Suslanger) and bz11g (Gipath) fortune scripts poll GetMoney(0) once and set the success
// (b.<owner>.<id>) or refusal (<id>f) variable; Godot story_astral_fortunes.gd _qualify_offers recognises the exact
// shipped scripts (a mod's changed price, condition or side effect keeps its own logic) and paid_entries /
// selected_topic re-decide the row from the buyer's balance. The bz5h smith (NSheriff, buy_* rows with a priced
// reward row and a "briefing <id>f" refusal text) follows briefings.gd _smith_assortment / _smith_entries.
// Completion still applies the chosen row's own money delta in the buyer's purse scope.
#include "EIFormats_talk.h"
#include "EIScript.h"
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ei::talkoffers {

// GSGetVar(0, key) == value.
struct Guard {
	std::string key;
	float value = 0.0f;
};
struct PaidOffer {
	std::string source;  // the success variable, as authored: b.skelet.skelet_fq2, b.Spletnica.fq9
	int price = 0;
	std::vector<Guard> guards;
};

// The shipped fortune offers of `zone` (bz5h or bz11g, any case) that `program` holds unchanged and whose reward row
// briefings.<id>.money is -price (rewardMoney: nullopt without a row). Empty for any other zone.
std::vector<PaidOffer> recognizePaidOffers(const script::Program& program, const std::string& zone,
	const std::function<std::optional<double>(const std::string& id)>& rewardMoney);

// lower("b.<owner>.<id>") without one trailing 'f': a success row and its refusal share it.
std::string offerKey(const std::string& owner, const std::string& id);
std::string offerKey(const std::string& key);

// paid_entries: each recognised offer once (at its first row's place), only while its guards hold, as the success
// row when money >= price, else the refusal row. Other rows unchanged.
std::vector<talk::Topic> paidEntries(const std::vector<talk::Topic>& entries, const std::vector<PaidOffer>& offers,
	const std::function<float(const std::string&)>& gsVar, int64_t money);
// selected_topic: a request for an offer resolves to the current row of that offer ("b.<owner>.<id>"); a request
// with no current row, or for anything else, is returned unchanged.
std::string selectedPaidTopic(const std::vector<talk::Topic>& entries, const std::vector<PaidOffer>& offers,
	const std::string& requested);

// _smith_assortment: the bz5h smith (unit id nameId("NSheriff") or name NSheriff) with a buy_* row besides buy_1.
bool smithAssortment(const std::string& zone, int64_t unitId, const std::string& unitName, const std::vector<talk::Topic>& entries);
// _smith_entries: a buy_* row with a priced reward row and a refusal text appears once, lower-case, as the success
// row when money >= price, else the refusal row. Other rows unchanged.
std::vector<talk::Topic> smithEntries(const std::vector<talk::Topic>& entries,
	const std::function<std::optional<double>(const std::string& id)>& rewardMoney,
	const std::function<bool(const std::string& key)>& hasText, int64_t money);
// briefings.gd topic: a buy_* request resolves to the current smith row of the same item.
std::string selectedSmithTopic(const std::vector<talk::Topic>& entries, const std::string& requested);

// The buyer: what both seats supply for one talk.
struct Buyer {
	bool astral = false;
	std::string zone;
	int64_t unitId = 0;
	std::string unitName;
	const std::vector<PaidOffer>* offers = nullptr;
	std::function<std::optional<double>(const std::string&)> rewardMoney;
	std::function<bool(const std::string&)> hasText;
	std::function<float(const std::string&)> gsVar;
	int64_t money = 0;
};
// The one pipeline for the topic list (available_for + interact): paidEntries, then smithEntries for the smith.
// Unchanged outside Lost in Astral.
std::vector<talk::Topic> buyerTopics(const std::vector<talk::Topic>& visible, const Buyer& buyer);
// The chosen topic's key for `requested` against buyerTopics' result `topics` (briefings.gd topic).
std::string buyerSelection(const std::vector<talk::Topic>& topics, const Buyer& buyer, const std::string& requested);

// GitHub #315: a co-op campaign's story belongs to its main hero, whom the host plays; a guest's hero speaking the
// story (Zak's voiced lines in Naya's mouth) and holding every seat for it was the report. A guest seat takes the
// trader (constr*), a companion's hire and farewell rows (b.merc<i>.n<k>_<i>), the smith's buy_* rows and the paid
// offers `buyer` recognises; every other topic is the host's. The owner chose this (the issue's option 1).
bool guestMayTake(const talk::Topic& topic, const Buyer& buyer);
// The rows a seat may take: all of them for the host and outside the co-op campaign (`guestOfCampaign` false),
// guestMayTake's for a guest in it. Both the guest's list and the host's check of its pick read this.
std::vector<talk::Topic> seatTopics(const std::vector<talk::Topic>& topics, const Buyer& buyer, bool guestOfCampaign,
	bool storyFrozen = false);
// GitHub #314 stage 2 (owner Q-93): in a base whose story scripts are frozen (a guest there alone) only the trader's
// rows (constr*) play; a hire, a paid offer or a story row ends in a script handler that would not run (Q-97 default).
bool frozenBaseMayTake(const talk::Topic& topic);

}  // namespace ei::talkoffers
