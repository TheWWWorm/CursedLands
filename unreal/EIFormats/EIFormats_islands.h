// The remake's trips back to other islands (game/session.gd
// island_return_options / suslanger_revisit_options, ui/travel_map.gd
// _build_extra): from an edge of Gipat, Ingos or Suslanger, the other islands'
// villages (or the zone a voluntary excursion left from) are offered once
// visited; on Suslanger, the visited zones cut off by the authored one-way
// transfer are offered again after the desert (gz17h) was reached.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "EIFormats.h"

namespace ei {
namespace islands {

// What closes the trips (all false: they are offered): another campaign
// (Lost in Astral), a temporary story party, GS i.nocamp = 1, a movie, a
// zone with #cage, a conversation, a blocked hero.
struct Gates {
	bool otherCampaign = false, storyParty = false, noCamp = false, movie = false, cage = false, dialog = false, blocked = false;
};
inline bool closed(const Gates& g) {
	return g.otherCampaign || g.storyParty || g.noCamp || g.movie || g.cage || g.dialog || g.blocked;
}

// CampaignState.island_returns[allod] without the poses: where a voluntary
// trip off that island left from.
struct Return {
	std::string zone;
	int entrance = 0;
};

struct Option {
	std::string zone;
	int entrance = 1;
	std::string returnAllod;  // a return trip (its island)
	bool revisit = false;     // a Suslanger revisit
};

// The islands that offer return trips and their villages (the default resume).
inline const std::vector<std::string>& hubs() {
	static const std::vector<std::string> h = {"bz1g", "bz8k", "bz14h"};
	return h;
}

// island_return_options(edge): `worldAllod` is the zone's allod the party is
// in (an authored transfer to a new allod in progress offers none); `stored`
// tells a zone visited, shipped and stored with its scripts.
inline std::vector<Option> returnOptions(const daylight::Campaign& c, const std::string& edge, const std::string& worldAllod, const Gates& g,
	const std::map<std::string, Return>& returns, const std::function<bool(const std::string&)>& stored) {
	std::vector<Option> out;
	const daylight::Zone* from = c.zone(edge);
	if (closed(g) || !from || from->type != "edge") return out;
	const std::string current = lower(from->allod);
	if (current != "gipat" && current != "ingos" && current != "suslanger") return out;
	if (lower(worldAllod) != current) return out;
	for (const std::string& hub : hubs()) {
		const daylight::Zone* h = c.zone(hub);
		if (!h) continue;
		const std::string allod = lower(h->allod);
		if (allod == current) continue;
		const auto r = returns.find(allod);
		const std::string id = r != returns.end() && !r->second.zone.empty() ? r->second.zone : hub;
		const daylight::Zone* z = c.zone(id);
		if (!z || lower(z->allod) != allod || z->cage || !stored(id) || z->exits.empty()) continue;
		// The saved entrance, else the zone's first exit (exits are numbered from 1).
		out.push_back({id, r != returns.end() && r->second.entrance > 0 ? r->second.entrance : 1, allod, false});
	}
	return out;
}

// suslanger_revisit_options(edge): gz15h / gz16h (and gz17h from either)
// once gz17h was visited, each visited and stored, never the zone left.
inline std::vector<Option> revisitOptions(const daylight::Campaign& c, const std::string& edge, const std::string& worldAllod, const std::string& zoneLeft,
	const Gates& g, const std::function<bool(const std::string&)>& visited, const std::function<bool(const std::string&)>& stored) {
	std::vector<Option> out;
	const daylight::Zone* from = c.zone(edge);
	if (closed(g) || !from || from->type != "edge" || lower(from->allod) != "suslanger" || lower(worldAllod) != "suslanger" || !visited("gz17h")) return out;
	std::vector<std::string> destinations = {"gz15h", "gz16h"};
	if (zoneLeft == "gz15h" || zoneLeft == "gz16h") destinations.push_back("gz17h");
	for (const std::string& id : destinations)
		if (id != zoneLeft && visited(id) && stored(id)) out.push_back({id, 1, std::string(), true});
	return out;
}

// _build_extra: an offered route into another allod than the map's is a
// button of its own (its piece is not on this island).
inline bool crossIsland(const daylight::Campaign& c, const std::string& zone, const std::string& mapAllod) {
	const daylight::Zone* z = c.zone(zone);
	return z && lower(z->allod) != lower(mapAllod);
}

}  // namespace islands
}  // namespace ei
