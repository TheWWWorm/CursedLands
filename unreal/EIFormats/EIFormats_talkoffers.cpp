#include "EIFormats_talkoffers.h"
#include "EIFormats_training.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace ei::talkoffers {
namespace {

std::string lower(std::string s) {
	for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
	return s;
}

std::string trimF(std::string s) {
	if (!s.empty() && s.back() == 'f') s.pop_back();
	return s;
}

// "b.<owner>.<id>" -> owner, id (the id may hold further dots).
bool splitKey(const std::string& key, std::string& owner, std::string& id) {
	if (key.size() < 2 || std::tolower(static_cast<unsigned char>(key[0])) != 'b' || key[1] != '.') return false;
	const size_t dot = key.find('.', 2);
	if (dot == std::string::npos) return false;
	owner = key.substr(2, dot - 2);
	id = key.substr(dot + 1);
	return true;
}

const char* const GipatQuests[5] = {"q.gz9g.fq8", "q.gz11g.fq9", "q.gz16g.fq10", "q.gz7g.fq11", "q.gz16g.fq12"};
const char* const SuslangerQuests[5] = {"q.gz1h.q4h", "q.gz1h.fq2", "q.gz2h.fq3", "q.gz1h.fq4", "q.gz2h.fq5"};

std::string num(float v) {
	const int i = int(v);
	return float(i) == v ? std::to_string(i) : std::to_string(v);
}

}  // namespace

std::vector<PaidOffer> recognizePaidOffers(const script::Program& program, const std::string& zone,
		const std::function<std::optional<double>(const std::string& id)>& rewardMoney) {
	std::vector<PaidOffer> out;
	const std::string z = lower(zone);
	if (z != "bz5h" && z != "bz11g") return out;
	const bool gipat = z == "bz11g";
	const int first = gipat ? 9 : 2;
	const int price = gipat ? 500 : 50;
	for (int n = first; n < first + 5; ++n) {
		PaidOffer offer;
		offer.source = gipat ? "b.Spletnica.fq" + std::to_string(n) : "b.skelet.skelet_fq" + std::to_string(n);
		offer.price = price;
		const std::string target = gipat ? "b.shava.fq" + std::to_string(n) : "b.skelet.fq" + std::to_string(n);
		offer.guards.push_back({(gipat ? GipatQuests : SuslangerQuests)[n - first], 2.0f});
		if (!gipat && n == 2) offer.guards.push_back({"b.skelet.skelet_about", 2.0f});
		offer.guards.push_back({target, 0.0f});
		std::string guards;
		for (const Guard& g : offer.guards) guards += " IsEqual(GSGetVar(0, \"" + g.key + "\"), " + num(g.value) + ")";
		const std::string poor = "IsLess(GetMoney(0), " + std::to_string(price) + ")";
		const std::string name = (gipat ? "Spletnica#" : "Skelet#") + std::to_string(n - first + 1);
		// story_astral_fortunes.gd _qualify_offers' expected definition.
		const script::Program expected = script::Program::parse(
			"DeclareScript " + name + " (this : object)\n"
			"Script " + name + " (\n"
			" if (Not(" + poor + ")" + guards + ") then (\n"
			"  KillScript()\n"
			"  GSSetVar(0, \"" + offer.source + "\", 1)\n"
			" )\n"
			" if (" + poor + guards + ") then (\n"
			"  KillScript()\n"
			"  GSSetVar(0, \"" + offer.source + "f\", 1)\n"
			"  GSSetVar(0, \"" + offer.source + "\", 3)\n"
			" )\n"
			")\n");
		const auto want = expected.scripts.find(name);
		const auto have = program.scripts.find(name);
		if (want == expected.scripts.end() || have == program.scripts.end() || !script::sameScript(have->second, want->second)) continue;
		std::string owner, id;
		splitKey(offer.source, owner, id);
		const std::optional<double> money = rewardMoney ? rewardMoney(id) : std::nullopt;
		if (!money || *money != -double(price)) continue;
		out.push_back(std::move(offer));
	}
	return out;
}

std::string offerKey(const std::string& owner, const std::string& id) {
	return trimF(lower("b." + owner + "." + id));
}

std::string offerKey(const std::string& key) {
	return trimF(lower(key));
}

namespace {
const PaidOffer* findOffer(const std::vector<PaidOffer>& offers, const std::string& key) {
	for (const PaidOffer& o : offers)
		if (lower(o.source) == key) return &o;
	return nullptr;
}
}  // namespace

std::vector<talk::Topic> paidEntries(const std::vector<talk::Topic>& entries, const std::vector<PaidOffer>& offers,
		const std::function<float(const std::string&)>& gsVar, int64_t money) {
	if (offers.empty()) return entries;
	std::vector<talk::Topic> out;
	std::set<std::string> seen;
	for (const talk::Topic& e : entries) {
		const std::string key = offerKey(e.owner, e.id);
		const PaidOffer* offer = findOffer(offers, key);
		if (!offer) {
			out.push_back(e);
			continue;
		}
		if (!seen.insert(key).second) continue;
		const bool live = std::all_of(offer->guards.begin(), offer->guards.end(),
			[&gsVar](const Guard& g) { return gsVar && gsVar(g.key) == g.value; });
		if (!live) continue;  // a stale offer: its quest moved on or it was bought
		std::string owner, id;
		splitKey(offer->source, owner, id);
		out.push_back({owner, id + (money < offer->price ? "f" : "")});
	}
	return out;
}

std::string selectedPaidTopic(const std::vector<talk::Topic>& entries, const std::vector<PaidOffer>& offers,
		const std::string& requested) {
	const std::string key = offerKey(requested);
	if (!findOffer(offers, key)) return requested;
	for (const talk::Topic& e : entries)
		if (offerKey(e.owner, e.id) == key) return "b." + e.owner + "." + e.id;
	return requested;
}

bool smithAssortment(const std::string& zone, int64_t unitId, const std::string& unitName, const std::vector<talk::Topic>& entries) {
	if (lower(zone) != "bz5h" || (unitId != script::nameId("NSheriff") && lower(unitName) != "nsheriff")) return false;
	for (const talk::Topic& e : entries) {
		const std::string id = lower(e.id);
		if (id.rfind("buy_", 0) == 0 && id != "buy_1") return true;
	}
	return false;
}

std::vector<talk::Topic> smithEntries(const std::vector<talk::Topic>& entries,
		const std::function<std::optional<double>(const std::string& id)>& rewardMoney,
		const std::function<bool(const std::string& key)>& hasText, int64_t money) {
	std::vector<talk::Topic> out;
	std::set<std::string> seen;
	for (const talk::Topic& e : entries) {
		const std::string base = trimF(lower(e.id));
		const std::optional<double> row = base.rfind("buy_", 0) == 0 && rewardMoney ? rewardMoney(base) : std::nullopt;
		const int64_t price = row ? -int64_t(*row) : 0;
		if (price > 0 && hasText && hasText("briefing " + base + "f")) {
			if (!seen.insert(base).second) continue;
			out.push_back({e.owner, base + (money < price ? "f" : "")});
		} else {
			out.push_back(e);
		}
	}
	return out;
}

std::string selectedSmithTopic(const std::vector<talk::Topic>& entries, const std::string& requested) {
	const std::string key = offerKey(requested);
	for (const talk::Topic& e : entries)
		if (lower(e.id).rfind("buy_", 0) == 0 && offerKey(e.owner, e.id) == key) return "b." + e.owner + "." + e.id;
	return requested;
}

std::vector<talk::Topic> buyerTopics(const std::vector<talk::Topic>& visible, const Buyer& buyer) {
	if (!buyer.astral) return visible;
	std::vector<talk::Topic> out = buyer.offers ? paidEntries(visible, *buyer.offers, buyer.gsVar, buyer.money) : visible;
	if (smithAssortment(buyer.zone, buyer.unitId, buyer.unitName, out))
		out = smithEntries(out, buyer.rewardMoney, buyer.hasText, buyer.money);
	return out;
}

bool guestMayTake(const talk::Topic& topic, const Buyer& buyer) {
	const std::string id = lower(topic.id);
	if (id.rfind("constr", 0) == 0 || id.rfind("buy_", 0) == 0) return true;
	if (training::mercTopic("b." + topic.owner + "." + topic.id).first > 0) return true;
	return buyer.offers && findOffer(*buyer.offers, offerKey(topic.owner, topic.id)) != nullptr;
}

bool frozenBaseMayTake(const talk::Topic& topic) { return lower(topic.id).rfind("constr", 0) == 0; }

std::vector<talk::Topic> seatTopics(const std::vector<talk::Topic>& topics, const Buyer& buyer, bool guestOfCampaign,
	bool storyFrozen) {
	if (!guestOfCampaign && !storyFrozen) return topics;
	std::vector<talk::Topic> out;
	for (const talk::Topic& t : topics)
		if ((!guestOfCampaign || guestMayTake(t, buyer)) && (!storyFrozen || frozenBaseMayTake(t))) out.push_back(t);
	return out;
}

std::string buyerSelection(const std::vector<talk::Topic>& topics, const Buyer& buyer, const std::string& requested) {
	if (!buyer.astral) return requested;
	std::string chosen = requested;
	if (smithAssortment(buyer.zone, buyer.unitId, buyer.unitName, topics)) chosen = selectedSmithTopic(topics, chosen);
	return buyer.offers ? selectedPaidTopic(topics, *buyer.offers, chosen) : chosen;
}

}  // namespace ei::talkoffers
