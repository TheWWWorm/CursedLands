// Lost in Astral paid offers (AUD-0e355d3, AUD-e71d935): the buyer's purse picks the authored row at list and
// selection time. Cases from tools/tests/astral_paid_topics.gd and astral_market.gd (the Godot fixtures).
#include "../EIFormats_talkoffers.h"
#include "ei_test.h"

#include <cstdio>
#include <cstdlib>
#include <map>

using namespace ei;

namespace {

const char* const SuslangerQuests[5] = {"q.gz1h.q4h", "q.gz1h.fq2", "q.gz2h.fq3", "q.gz1h.fq4", "q.gz2h.fq5"};
const char* const GipatQuests[5] = {"q.gz9g.fq8", "q.gz11g.fq9", "q.gz16g.fq10", "q.gz7g.fq11", "q.gz16g.fq12"};

// The shipped offer script for n, as bz5h / bz11g author it; the arguments make the modified variants.
std::string offerScript(int n, bool gipat, int price = 0, const std::string& extra = "", const char* guardValue = "2") {
	const int first = gipat ? 9 : 2;
	price = price ? price : gipat ? 500 : 50;
	const std::string source = gipat ? "b.Spletnica.fq" + std::to_string(n) : "b.skelet.skelet_fq" + std::to_string(n);
	const std::string target = gipat ? "b.shava.fq" + std::to_string(n) : "b.skelet.fq" + std::to_string(n);
	std::string guards = std::string(" IsEqual(GSGetVar(0, \"") + (gipat ? GipatQuests : SuslangerQuests)[n - first] + "\"), " + guardValue + ")";
	if (!gipat && n == 2) guards += " IsEqual(GSGetVar(0, \"b.skelet.skelet_about\"), 2)";
	guards += " IsEqual(GSGetVar(0, \"" + target + "\"), 0)";
	const std::string poor = "IsLess(GetMoney(0), " + std::to_string(price) + ")";
	const std::string name = (gipat ? "Spletnica#" : "Skelet#") + std::to_string(n - first + 1);
	return "Script " + name + " (\n if (Not(" + poor + ")" + guards + ") then (\n  KillScript()\n  GSSetVar(0, \"" + source +
		"\", 1)\n" + extra + " )\n if (" + poor + guards + ") then (\n  KillScript()\n  GSSetVar(0, \"" + source +
		"f\", 1)\n  GSSetVar(0, \"" + source + "\", 3)\n )\n)\n";
}

std::string zoneScript(bool gipat, int changed = 0, int price = 0, const std::string& extra = "", const char* guardValue = "2") {
	const int first = gipat ? 9 : 2;
	std::string declare, body;
	for (int n = first; n < first + 5; ++n) {
		declare += std::string("DeclareScript ") + (gipat ? "Spletnica#" : "Skelet#") + std::to_string(n - first + 1) + " (this : object)\n";
		body += n == changed ? offerScript(n, gipat, price, extra, guardValue) : offerScript(n, gipat);
	}
	return declare + body;
}

std::optional<double> money(const std::string& id) {
	static const std::map<std::string, double> rows = {
		{"skelet_fq2", -50}, {"skelet_fq3", -50}, {"skelet_fq4", -50}, {"skelet_fq5", -50}, {"skelet_fq6", -50},
		{"fq9", -500}, {"fq10", -500}, {"fq11", -500}, {"fq12", -500}, {"fq13", -500}, {"buy_sw_01", -170}};
	const auto it = rows.find(id);
	return it == rows.end() ? std::nullopt : std::optional<double>(it->second);
}

std::string key(const talk::Topic& t) { return "b." + t.owner + "." + t.id; }

}  // namespace

EI_TEST_CASE(testPaidOfferRecognition, "LiA paid offers recognised only unchanged") {
	const auto suslanger = talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false)), "bz5h", money);
	CHECK(suslanger.size() == 5);
	CHECK(!suslanger.empty() && suslanger[0].source == "b.skelet.skelet_fq2" && suslanger[0].price == 50 && suslanger[0].guards.size() == 3);
	CHECK(suslanger.size() == 5 && suslanger[1].guards.size() == 2);
	const auto gipat = talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(true)), "BZ11G", money);
	CHECK(gipat.size() == 5 && gipat[0].source == "b.Spletnica.fq9" && gipat[0].price == 500);
	CHECK(talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false)), "bz11g", money).empty());
	CHECK(talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false)), "gz1h", money).empty());
	// A mod's changed price, side effect or prerequisite keeps its own logic: that offer is not recognised.
	CHECK(talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false, 3, 51)), "bz5h", money).size() == 4);
	CHECK(talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false, 3, 0, "  Nop()\n")), "bz5h", money).size() == 4);
	CHECK(talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false, 3, 0, "", "1")), "bz5h", money).size() == 4);
	// The reward row must charge the price.
	const auto cheap = [](const std::string& id) { return id == "skelet_fq2" ? std::optional<double>(-49) : money(id); };
	CHECK(talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false)), "bz5h", cheap).size() == 4);
}

EI_TEST_CASE(testPaidOfferWallet, "LiA paid offers follow the buyer's purse") {
	const auto offers = talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(false)), "bz5h", money);
	const auto gipat = talkoffers::recognizePaidOffers(script::Program::parse(zoneScript(true)), "bz11g", money);
	const auto vars = [](const std::string& k) -> float {
		return k == "b.skelet.fq2" || k == "b.shava.fq9" ? 0.0f : 2.0f;  // the quests open, not yet bought
	};
	struct Case { const std::vector<talkoffers::PaidOffer>* offers; std::string owner, id; int price; };
	for (const Case& c : {Case{&offers, "skelet", "skelet_fq2", 50}, Case{&gipat, "Spletnica", "fq9", 500}}) {
		for (const std::string& shown : {c.id, c.id + "f"}) {
			for (const int64_t purse : {int64_t(0), int64_t(c.price - 1), int64_t(c.price), int64_t(c.price + 1)}) {
				const auto rows = talkoffers::paidEntries({{c.owner, shown}}, *c.offers, vars, purse);
				CHECK(rows.size() == 1 && rows[0].id == (purse >= c.price ? c.id : c.id + "f"));
			}
		}
		// The list was built at one balance and the click comes at another: the click-time row plays.
		for (const auto& [listed, clicked] : std::vector<std::pair<int64_t, int64_t>>{
				{c.price, c.price - 1}, {0, c.price}, {c.price, c.price}, {c.price - 1, c.price - 1}}) {
			const auto atList = talkoffers::paidEntries({{c.owner, c.id}}, *c.offers, vars, listed);
			const auto atClick = talkoffers::paidEntries({{c.owner, c.id}}, *c.offers, vars, clicked);
			CHECK(atList.size() == 1 && atClick.size() == 1);
			if (atList.size() == 1 && atClick.size() == 1)
				CHECK(talkoffers::selectedPaidTopic(atClick, *c.offers, key(atList[0])) == key(atClick[0]));
		}
	}
	// A success and its refusal both pending: one row, at the first one's place.
	const auto both = talkoffers::paidEntries({{"skelet", "hello"}, {"skelet", "skelet_fq2f"}, {"skelet", "skelet_fq2"}}, offers, vars, 60);
	CHECK(both.size() == 2 && both[0].id == "hello" && both[1].id == "skelet_fq2");
	// Bought (target 1, 2 or 3) or the quest moved on: the stale row is gone and its click finds nothing.
	for (const float bought : {1.0f, 2.0f, 3.0f}) {
		const auto stale = [bought](const std::string& k) { return k == "b.skelet.fq2" ? bought : 2.0f; };
		const auto rows = talkoffers::paidEntries({{"skelet", "skelet_fq2"}}, offers, stale, 100);
		CHECK(rows.empty());
		CHECK(talkoffers::selectedPaidTopic(rows, offers, "b.skelet.skelet_fq2") == "b.skelet.skelet_fq2");
	}
	const auto quest = [](const std::string& k) { return k == "q.gz1h.q4h" ? 1.0f : k == "b.skelet.fq2" ? 0.0f : 2.0f; };
	CHECK(talkoffers::paidEntries({{"skelet", "skelet_fq2"}}, offers, quest, 100).empty());
	// A generic topic is kept; outside Lost in Astral nothing changes.
	CHECK(talkoffers::paidEntries({{"skelet", "fq2"}}, offers, vars, 0).size() == 1);
	talkoffers::Buyer base;
	base.offers = &offers;
	base.gsVar = vars;
	base.money = 0;
	base.zone = "bz5h";
	CHECK(talkoffers::buyerTopics({{"skelet", "skelet_fq2"}}, base)[0].id == "skelet_fq2");
	base.astral = true;
	CHECK(talkoffers::buyerTopics({{"skelet", "skelet_fq2"}}, base)[0].id == "skelet_fq2f");
}

EI_TEST_CASE(testSmithOffers, "LiA smith offers follow the buyer's purse") {
	const auto hasText = [](const std::string& k) { return k == "briefing buy_sw_01f"; };
	talkoffers::Buyer b;
	b.astral = true;
	b.zone = "bz5h";
	b.unitName = "NSheriff";
	b.rewardMoney = money;
	b.hasText = hasText;
	const std::vector<talk::Topic> shop = {{"NSheriff", "buy_1"}, {"NSheriff", "buy_sw_01"}};
	for (const auto& [purse, want] : std::vector<std::pair<int64_t, std::string>>{
			{1000, "buy_sw_01"}, {0, "buy_sw_01f"}, {170, "buy_sw_01"}, {169, "buy_sw_01f"}}) {
		b.money = purse;
		const auto rows = talkoffers::buyerTopics(shop, b);
		CHECK(rows.size() == 2 && rows[0].id == "buy_1" && rows[1].id == want);
	}
	// The refusal row was pending, the buyer can now pay: the success row; and a click on either resolves to it.
	b.money = 170;
	const auto now = talkoffers::buyerTopics({{"NSheriff", "buy_1"}, {"NSheriff", "buy_sw_01f"}}, b);
	CHECK(now.size() == 2 && now[1].id == "buy_sw_01");
	CHECK(talkoffers::buyerSelection(now, b, "b.NSheriff.buy_sw_01f") == "b.NSheriff.buy_sw_01");
	b.money = 0;
	const auto poor = talkoffers::buyerTopics(shop, b);
	CHECK(talkoffers::buyerSelection(poor, b, "b.NSheriff.buy_sw_01") == "b.NSheriff.buy_sw_01f");
	CHECK(talkoffers::buyerTopics({{"NSheriff", "buy_1"}, {"NSheriff", "BUY_SW_01"}}, b)[1].id == "buy_sw_01f");
	// Only the buyer's own purse decides (host and guest on opposite sides of 170).
	for (const int64_t other : {int64_t(0), int64_t(1000)}) {
		(void)other;
		b.money = 1000;
		CHECK(talkoffers::buyerTopics(shop, b)[1].id == "buy_sw_01");
		b.money = 0;
		CHECK(talkoffers::buyerTopics(shop, b)[1].id == "buy_sw_01f");
	}
	// Unchanged: no refusal text, a positive money row, only buy_1, another zone, another NPC.
	b.money = 0;
	talkoffers::Buyer noText = b;
	noText.hasText = [](const std::string&) { return false; };
	CHECK(talkoffers::buyerTopics(shop, noText)[1].id == "buy_sw_01");
	talkoffers::Buyer paid = b;
	paid.rewardMoney = [](const std::string&) { return std::optional<double>(170); };
	CHECK(talkoffers::buyerTopics(shop, paid)[1].id == "buy_sw_01");
	CHECK(!talkoffers::smithAssortment("bz5h", 0, "NSheriff", {{"NSheriff", "buy_1"}}));
	talkoffers::Buyer away = b;
	away.zone = "bz11g";
	CHECK(talkoffers::buyerTopics(shop, away)[1].id == "buy_sw_01");
	talkoffers::Buyer other = b;
	other.unitName = "Elder";
	CHECK(talkoffers::buyerTopics(shop, other)[1].id == "buy_sw_01");
	CHECK(talkoffers::smithAssortment("BZ5H", script::nameId("NSheriff"), "", shop));
}

EI_TEST_CASE(testGuestTakesNoStoryTopic, "GitHub #315: a co-op campaign guest takes trade, hire and paid rows, not the story") {
	using talk::Topic;
	const std::vector<talkoffers::PaidOffer> offers{{"b.Spletnica.fq9", 50, {}}};
	talkoffers::Buyer buyer;
	buyer.offers = &offers;
	const std::vector<Topic> rows{{"Elder", "s1"}, {"Elder", "q1_1"}, {"Trader", "constr_3"}, {"Trader", "CONSTR"},
		{"merc2", "n1_2"}, {"merc3", "n10_3"}, {"NSheriff", "buy_sw_01"}, {"spletnica", "fq9f"}, {"Elder", "intro_2"},
		{"merc2", "n1_3"}};
	// The host, and any seat outside the co-op campaign (a network quest game), keeps every row.
	CHECK(talkoffers::seatTopics(rows, buyer, false).size() == rows.size());
	const auto guest = talkoffers::seatTopics(rows, buyer, true);
	std::vector<std::string> ids;
	for (const Topic& t : guest) ids.push_back(t.owner + "." + t.id);
	// Before: every row (the elder's story conversation s1 played with the guest's hero as the speaker).
	CHECK((ids == std::vector<std::string>{"Trader.constr_3", "Trader.CONSTR", "merc2.n1_2", "merc3.n10_3",
		"NSheriff.buy_sw_01", "spletnica.fq9f"}));
	// No paid offers recognised (outside Lost in Astral): the fortune row is a story row like the others.
	talkoffers::Buyer plain;
	CHECK(!talkoffers::guestMayTake({"spletnica", "fq9f"}, plain));
	CHECK(!talkoffers::guestMayTake({"Elder", "s1"}, plain) && talkoffers::guestMayTake({"Trader", "constr"}, plain));
	// GitHub #314 stage 2 (Q-93): in a frozen base the guest keeps only the trader's rows; the host's list there too.
	std::vector<std::string> frozen;
	for (const Topic& t : talkoffers::seatTopics(rows, buyer, true, true)) frozen.push_back(t.owner + "." + t.id);
	CHECK((frozen == std::vector<std::string>{"Trader.constr_3", "Trader.CONSTR"}));
	CHECK(talkoffers::seatTopics(rows, buyer, false, true).size() == 2);
	CHECK(talkoffers::frozenBaseMayTake({"Trader", "constr"}) && !talkoffers::frozenBaseMayTake({"merc2", "n1_2"}));
}

EI_TEST_CASE(testPaidOffersShippedScripts, "LiA paid offers: the shipped bz5h and bz11g scripts and rows are recognised") {
	// The recognised shape must be the one Lost in Astral 1.02 ships, with its database prices. Skips without data.
	const char* env = std::getenv("EI_TALKOFFERS_ASTRAL");
	const std::string root = env ? env : "C:/projects/local/runtime/reference/lia-1.02-native";
	GameData game;
	if (!game.open(root) || !game.db) {
		std::printf("  SKIP Lost in Astral data absent at %s\n", root.c_str());
		return;
	}
	const auto rows = [&game](const std::string& id) -> std::optional<double> {
		const DbRow* row = game.db->find("briefings", id);
		return row ? std::optional<double>(Database::number(*row, "money")) : std::nullopt;
	};
	for (const auto& [zone, price] : std::vector<std::pair<std::string, int>>{{"bz5h", 50}, {"bz11g", 500}}) {
		const Mob mob = Mob::load(game.readFile("maps/" + zone + ".mob"));
		const auto offers = talkoffers::recognizePaidOffers(script::Program::parse(mob.scriptText, zone, true), zone, rows);
		std::printf("  %s: %zu offers\n", zone.c_str(), offers.size());
		CHECK(offers.size() == 5);
		for (const auto& o : offers) CHECK(o.price == price);
	}
	// The smith's sword: a 170 debit, and a refusal text.
	CHECK(rows("buy_sw_01") && *rows("buy_sw_01") == -170.0);
}
