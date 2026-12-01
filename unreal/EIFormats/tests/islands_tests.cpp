// The remake's trips back to other islands (EIFormats_islands.h; session.gd
// island_return_options / suslanger_revisit_options, travel_map.gd _build_extra).
#include "../EIFormats_islands.h"
#include "../EIFormats_campaignprofile.h"
#include "ei_test.h"

#include <set>

using namespace ei;

namespace {
const char* const IslandsMapTxt =
	"#zone bz1g gipat brief\n#exit 1\ngz1g_bz1g 1\n"
	"#zone gz1g_bz1g gipat edge\n#exit 1\nbz1g 1\n"
	"#zone gz3g gipat game\n#exit 1\ngz1g_bz1g 1\n#exit 2\ngz1g_bz1g 1\n"
	"#zone bz8k ingos brief\n#exit 1\ngz11k_bz8k 1\n"
	"#zone gz11k_bz8k ingos edge\n#exit 1\nbz8k 1\n"
	"#zone gz12k ingos game\n#cage\n#exit 1\ngz11k_bz8k 1\n"
	"#zone bz14h suslanger brief\n#exit 1\ngz17h_bz14h 1\n"
	"#zone gz17h_bz14h suslanger edge\n#exit 1\nbz14h 1\n"
	"#zone gz15h suslanger game\n#exit 1\ngz17h_bz14h 1\n"
	"#zone gz16h suslanger game\n#exit 1\ngz17h_bz14h 1\n"
	"#zone gz17h suslanger game\n#exit 1\ngz17h_bz14h 1\n"
	"#zone gz20x astral game\n#exit 1\ngz11k_bz8k 1\n";
}

EI_TEST_CASE(testIslandReturns, "island return trips") {
	const daylight::Campaign c = daylight::parseCampaign(IslandsMapTxt);
	std::set<std::string> stored = {"bz1g", "gz3g", "bz14h"};
	auto isStored = [&](const std::string& id) { return stored.count(id) > 0; };
	const islands::Gates open;
	std::map<std::string, islands::Return> returns;
	// From Ingos: Gipat's village (stored), Suslanger's too; none for Ingos itself.
	auto o = islands::returnOptions(c, "gz11k_bz8k", "ingos", open, returns, isStored);
	CHECK(o.size() == 2 && o[0].zone == "bz1g" && o[0].returnAllod == "gipat" && o[0].entrance == 1 && o[1].zone == "bz14h" && o[1].returnAllod == "suslanger");
	// A saved excursion point replaces the village (its entrance kept).
	returns["gipat"] = {"gz3g", 2};
	o = islands::returnOptions(c, "gz11k_bz8k", "ingos", open, returns, isStored);
	CHECK(o.size() == 2 && o[0].zone == "gz3g" && o[0].entrance == 2);
	// Not stored (never visited), a #cage zone, or another allod's record: none.
	stored.erase("gz3g");
	o = islands::returnOptions(c, "gz11k_bz8k", "ingos", open, returns, isStored);
	CHECK(o.size() == 1 && o[0].zone == "bz14h");
	returns["gipat"] = {"gz12k", 1};
	stored.insert("gz12k");
	CHECK(islands::returnOptions(c, "gz11k_bz8k", "ingos", open, returns, isStored).size() == 1);
	returns.clear();
	// Each gate closes them; a game zone (not an edge), an authored transfer
	// (the world on another allod) or an unknown allod offers none.
	for (int g = 0; g < 7; ++g) {
		islands::Gates closed;
		bool* flags[7] = {&closed.otherCampaign, &closed.storyParty, &closed.noCamp, &closed.movie, &closed.cage, &closed.dialog, &closed.blocked};
		*flags[g] = true;
		CHECK(islands::returnOptions(c, "gz11k_bz8k", "ingos", closed, returns, isStored).empty());
	}
	CHECK(islands::returnOptions(c, "gz12k", "ingos", open, returns, isStored).empty());
	CHECK(islands::returnOptions(c, "gz11k_bz8k", "gipat", open, returns, isStored).empty());
	CHECK(islands::returnOptions(c, "nowhere", "ingos", open, returns, isStored).empty());
	// From Gipat: Ingos' village once stored.
	stored.insert("bz8k");
	o = islands::returnOptions(c, "gz1g_bz1g", "gipat", open, returns, isStored);
	CHECK(o.size() == 2 && o[0].zone == "bz8k" && o[0].returnAllod == "ingos");
	// Suslanger's revisits: after gz17h, the visited stored zones but the one left.
	std::set<std::string> visited = {"gz15h", "gz16h"};
	auto isVisited = [&](const std::string& id) { return visited.count(id) > 0; };
	stored.insert("gz15h");
	stored.insert("gz16h");
	stored.insert("gz17h");
	CHECK(islands::revisitOptions(c, "gz17h_bz14h", "suslanger", "gz17h", open, isVisited, isStored).empty());
	visited.insert("gz17h");
	auto r = islands::revisitOptions(c, "gz17h_bz14h", "suslanger", "gz17h", open, isVisited, isStored);
	CHECK(r.size() == 2 && r[0].zone == "gz15h" && r[1].zone == "gz16h" && r[0].revisit && r[0].returnAllod.empty());
	r = islands::revisitOptions(c, "gz17h_bz14h", "suslanger", "gz15h", open, isVisited, isStored);
	CHECK(r.size() == 2 && r[0].zone == "gz16h" && r[1].zone == "gz17h");
	CHECK(islands::revisitOptions(c, "gz11k_bz8k", "ingos", "gz17h", open, isVisited, isStored).empty());
	islands::Gates movie;
	movie.movie = true;
	CHECK(islands::revisitOptions(c, "gz17h_bz14h", "suslanger", "gz17h", movie, isVisited, isStored).empty());
	// The cross-island buttons: an offered zone of another allod than the map's.
	CHECK(islands::crossIsland(c, "gz20x", "ingos") && !islands::crossIsland(c, "gz12k", "Ingos") && !islands::crossIsland(c, "unknown", "ingos"));
}

EI_TEST_CASE(testIslandProfileGate, "island return options belong to original story only") {
    const auto campaign = daylight::parseCampaign(IslandsMapTxt);
    const std::map<std::string, islands::Return> returns;
    const auto stored = [](const std::string&) { return true; };
    const auto visited = [](const std::string&) { return true; };
    for (const std::string id : {"cursed_lands", "lost_in_astral", "unknown", ""}) {
        islands::Gates gates;
        gates.otherCampaign = !campaignprofile::matches(id, campaignprofile::Id::Original);
        const bool original = id == "cursed_lands";
        const auto trips = islands::returnOptions(campaign, "gz11k_bz8k", "ingos", gates, returns, stored);
        const auto revisits = islands::revisitOptions(campaign, "gz17h_bz14h", "suslanger", "gz17h", gates, visited, stored);
        CHECK(trips.size() == (original ? 2u : 0u));
        CHECK(revisits.size() == (original ? 2u : 0u));
        gates.movie = true;
        CHECK(islands::returnOptions(campaign, "gz11k_bz8k", "ingos", gates, returns, stored).empty());
        CHECK(islands::revisitOptions(campaign, "gz17h_bz14h", "suslanger", "gz17h", gates, visited, stored).empty());
    }
}
