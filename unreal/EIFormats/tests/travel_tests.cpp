// The global travel map (ui/travel_map.gd TravelMap; campaign_map.gd routes,
// session.gd _route_options / _edge_options / _travel_zone_states).
#include "../EIFormats.h"
#include "../EIFormats_hud.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testExitWithOnlyDeployIsMarked, "an exit authored with only #deploy is its own mark") {
	// map.txt's gz17h: three exits, none with a #remove. campaign_map.gd gives each its #deploy rectangle as the
	// trigger and the mark; a one-way entrance keeps none; an authored #remove is kept.
	const daylight::Campaign c = daylight::parseCampaign(
		"#zone gz17h suslanger game\n#res\nzone17 zone17\n"
		"#exit 1\ngz17h_gz18h 1\n#deploy\n371 60 381 75\n#view\n83.5508\n#passtime\n15\n"
		"#exit 2\nnone 0\n#deploy\n73 174 90 187.5\n"
		"#exit 3\nbz15h 1\n#deploy\n300 287 306 295\n#remove\n310 290 314 296\n");
	const daylight::Zone* z = c.zone("gz17h");
	CHECK(z && z->exits.size() == 3);
	const daylight::ZoneExit& only = z->exits[0];
	CHECK(only.hasDeployRect && only.hasRemove);
	CHECK(only.removeRect[0] == 371.f && only.removeRect[1] == 60.f && only.removeRect[2] == 381.f && only.removeRect[3] == 75.f);
	CHECK(only.deploy[0] == 376.f && only.deploy[1] == 67.5f);
	CHECK(z->exits[1].hasDeployRect && !z->exits[1].hasRemove);
	const daylight::ZoneExit& both = z->exits[2];
	CHECK(both.hasRemove && both.removeRect[0] == 310.f && both.removeRect[3] == 296.f && both.deployRect[0] == 300.f);
}

namespace {
const char* const TravelMapTxt =
	"#allod gipat\n"
	"ingm2arrow\n"
	"ingm2pointball\n"
	"ingm2scull\n"
	"ingm1down\n"
	"## Base\n"
	"#zone bz1g gipat brief\n"
	"#figure\n"
	"ingm2base\n"
	"#position\n"
	"-2.749 -0.186 0.261\n"
	"#exit 1\n"
	"e1 1\n"
	"#zone e1 gipat edge\n"
	"#position\n"
	"-2.749 -0.277 0.235\n"
	"#exit 1\n"
	"gz1g 2\n"
	"#exit 2\n"
	"gz3g 1\n"
	"#passtime\n"
	"13\n"
	"#exit 3\n"
	"e2 1\n"
	"#passtime\n"
	"5\n"
	"#zone e2 gipat edge\n"
	"#exit 1\n"
	"gz2g 1\n"
	"#passtime\n"
	"20\n"
	"#exit 2\n"
	"e1 3\n"
	"#zone gz1g gipat game\n"
	"#res\n"
	"zone1 zone1\n"
	"#figure\n"
	"ingm101\n"
	"#position\n"
	"-2.370 0.120 0.805\n"
	"#exit 1\n"
	"none 0\n"
	"#deploy\n"
	"10 10 20 20\n"
	"#exit 2\n"
	"e1 1\n"
	"#deploy\n"
	"30 30 40 40\n"
	"#zone gz2g gipat game\n"
	"#res\n"
	"zone2\n"
	"#exit 1\n"
	"e2 1\n"
	"#deploy\n"
	"10 10 20 20\n"
	"#zone gz3g gipat game\n"
	"#res\n"
	"zone3\n"
	"#exit 1\n"
	"e1 2\n"
	"#deploy\n"
	"10 10 20 20\n"
	"## quests coordinates\n"
	"#quest q1g\n"
	"-2.391  0.335  0.222\n"
	"44 250\n";
}  // namespace

EI_TEST_CASE(testRouteNeedsDeployment, "AUD-926b2b6: a route to an entrance without a deployment record is no offer") {
	std::string txt = TravelMapTxt;
	// e1's exit to gz3g edited to entrance 9 (gz3g has one exit): before, offered as gz3g:9.
	const std::string from = "gz3g 1\n", to = "gz3g 9\n";
	txt.replace(txt.find(from), from.size(), to);
	const daylight::Campaign c = daylight::parseCampaign(txt);
	auto varOf = [](const std::string&) { return 0.0f; };
	auto exists = [](const std::string&) { return true; };
	const auto opts = daylight::routeOptions(c, "e1", varOf, exists);
	bool gz3 = false, gz1 = false;
	for (const auto& o : opts) {
		gz3 |= o.zone == "gz3g";
		gz1 |= o.zone == "gz1g" && o.entrance == 2;
	}
	CHECK(!gz3);
	CHECK(gz1);  // the valid route stays
	// The fallback walk over open zones drops it too.
	std::set<std::string> seen = {"e1"};
	const auto edge = daylight::edgeOptions(c, "e1", seen, [](const std::string&) { return true; });
	bool edge3 = false, edge1 = false;
	for (const auto& o : edge) {
		edge3 |= o.zone == "gz3g";
		edge1 |= o.zone == "gz1g";
	}
	CHECK(!edge3 && edge1);
}

EI_TEST_CASE(testCampaignRoutes, "travel map routes") {
	const daylight::Campaign c = daylight::parseCampaign(TravelMapTxt);
	CHECK(c.zones.size() == 6);
	CHECK(c.allods.count("gipat") && c.allods.at("gipat").size() == 4 && c.allods.at("gipat")[3] == "ingm1down");
	CHECK(c.quests.size() == 1 && c.quests[0].first == "q1g" && near(c.quests[0].second.x, -2.391f) && near(c.quests[0].second.z, 0.222f));
	const daylight::Zone* base = c.zone("BZ1G");
	CHECK(base && base->type == "brief" && base->figure == "ingm2base" && base->hasPosition && near(base->position.y, -0.186f));
	const daylight::Zone* e1 = c.zone("e1");
	CHECK(e1 && e1->exits.size() == 3 && near(e1->exits[0].passtime, 0.0f) && near(e1->exits[1].passtime, 13.0f) && near(e1->exits[2].passtime, 5.0f));
	CHECK(c.zone("gz1g")->figure == "ingm101" && c.zone("gz3g")->exits.size() == 1);
	// The quest record's lines do not leak into the last zone.
	CHECK(c.zone("gz3g")->exits[0].to == "e1" && !c.zone("gz3g")->hasPosition);
	// zoneById keeps working over the same parse.
	CHECK(daylight::zoneById(TravelMapTxt, "gz2g").found && daylight::zoneById(TravelMapTxt, "gz2g").mpr == "zone2");

	std::map<std::string, float> vars;
	auto varOf = [&](const std::string& k) { return vars.count(k) ? vars[k] : 0.0f; };
	auto exists = [](const std::string&) { return true; };
	// Next to the edge: -1 (no time); through e2 (open while z.e2 != 1): e1->e2's 5 hours.
	auto r = daylight::routes(c, "e1", "gz1g", varOf);
	CHECK(r.size() == 1 && r[0].first == 2 && near(r[0].second, -1.0f));
	r = daylight::routes(c, "e1", "gz2g", varOf);
	CHECK(r.size() == 1 && r[0].first == 1 && near(r[0].second, 5.0f));
	CHECK(daylight::routes(c, "e1", "bz1g", varOf).empty());
	auto opts = daylight::routeOptions(c, "e1", varOf, exists);
	CHECK(opts.size() == 3);
	if (opts.size() == 3) {
		CHECK(opts[0].zone == "gz1g" && opts[0].entrance == 2 && near(opts[0].hours, 0.0f));
		CHECK(opts[1].zone == "gz2g" && opts[1].entrance == 1 && near(opts[1].hours, 5.0f));
		CHECK(opts[2].zone == "gz3g" && opts[2].entrance == 1 && near(opts[2].hours, 0.0f));
	}
	// A closed edge (z.e2 = 1) cuts gz2g off; a missing map drops a zone.
	vars["z.e2"] = 1.0f;
	CHECK(daylight::routes(c, "e1", "gz2g", varOf).empty());
	opts = daylight::routeOptions(c, "e1", varOf, [](const std::string& id) { return id != "gz3g"; });
	CHECK(opts.size() == 1 && opts[0].zone == "gz1g");
	vars.clear();
	// From the base (a village is entered at its first exit): through e1 when it is open.
	vars["z.gz1g"] = 2.0f;
	r = daylight::routes(c, "gz1g", "bz1g", varOf);
	CHECK(r.empty());
	// The fallback walk over open zones.
	std::set<std::string> seen = {"gz1g", "e1"};
	const auto fallback = daylight::edgeOptions(c, "e1", seen, [](const std::string& id) { return id != "gz1g"; });
	CHECK(fallback.size() == 2 && fallback[0].zone == "gz3g" && near(fallback[0].hours, 13.0f) && fallback[1].zone == "gz2g" && near(fallback[1].hours, 20.0f));
	const auto adj = daylight::adjacentGameZones(c, "e1");
	CHECK((adj == std::vector<std::string>{"gz1g", "gz3g"}) && daylight::adjacentGameZones(c, "gz1g").empty());
}

EI_TEST_CASE(testTravelProjection, "travel map projection and picking") {
	// The island's origin lands on (400, 280).
	float x = 0, y = 0;
	CHECK(travel::project(travel::viewPoint({0, 0, 0}, 0.0f), x, y) && near(x, 400.0f, 1e-3f) && near(y, 280.0f, 1e-3f));
	// Up (EI z) is up the screen and toward the camera; north (EI y) up and away.
	const Vec3 up = travel::viewPoint({0, 0, 1}, 0.0f), north = travel::viewPoint({0, 1, 0}, 0.0f);
	CHECK(up.z < 10.0f && north.z > 10.0f);
	CHECK(travel::project(up, x, y) && y < 280.0f && near(x, 400.0f, 1e-3f));
	// A quarter turn takes east (x) to where north was.
	const Vec3 east = travel::viewPoint({1, 0, 0}, 3.14159265f * 0.5f);
	CHECK(near(east.x, north.x, 1e-4f) && near(east.y, north.y, 1e-4f) && near(east.z, north.z, 1e-4f));
	// Picking: the nearer of two pieces under the point; nothing elsewhere.
	const std::vector<Vec3> low = {{-1, -1, 0}, {1, -1, 0}, {0, 1.5f, 0}};
	const std::vector<Vec3> high = {{-1, -1, 0.5f}, {1, -1, 0.5f}, {0, 1.5f, 0.5f}};
	CHECK(travel::pickPiece({low}, 0.0f, 400.0f, 280.0f) == 0);
	CHECK(travel::pickPiece({low, high}, 0.0f, 400.0f, 270.0f) == 1);
	CHECK(travel::pickPiece({low, high}, 0.0f, 50.0f, 50.0f) == -1);
	// The buttons keep to the window's edges (16:9: 1066.67 points wide).
	const float w = 600.0f * 16.0f / 9.0f;
	CHECK(near(travel::anchored({737, 537, 48, 48}, w).x, 400.0f - w * 0.5f + w - 63.0f, 1e-3f));
	CHECK(near(travel::anchored({15, 525, 92, 60}, w).x, 400.0f - w * 0.5f + 15.0f, 1e-3f));
	CHECK(travel::buttonAt(880.0f, 560.0f, w, false) == 0 && travel::buttonAt(840.0f, 560.0f, w, false) == 1);
	CHECK(travel::buttonAt(-100.0f, 550.0f, w, false) == 2 && travel::buttonAt(-100.0f, 550.0f, w, true) == -1);
	CHECK(travel::buttonAt(400.0f, 300.0f, 800.0f, false) == -1 && travel::buttonAt(750.0f, 560.0f, 800.0f, false) == 0);
	// No parts with meshes: no triangles (a real figure: the Unreal smoke's picks).
	FigModel empty;
	empty.parts.push_back({"root", "", false, {}, {}});
	CHECK(travel::figureTriangles(empty, {0.5f, 0.5f, 0.5f}, {1, 2, 3}, 0.3f).empty());
	CHECK(near(travel::arrowLift(0.0f), 0.3f) && travel::dayLine(30.5f, "Day") == "Day  2,  6:30" && travel::dayLine(12.0f, "Day") == "Day  1,  12:00");
}

// AUD-4d90c30: at one screen point a sloped piece in front of a flat one is picked, whichever comes first.
EI_TEST_CASE(travelPickFrontSurface, "AUD-4d90c30: the travel map picks the nearer of overlapping pieces") {
	using namespace ei;
	// View-space corners back to island space for angle 0 (viewPoint: RotX(Tilt), then the pivot).
	const hud::CamPoint o = hud::interfacePoint(travel::CenterX, travel::CenterY, travel::Dist);
	const float cx = std::cos(travel::Tilt), sx = std::sin(travel::Tilt);
	auto world = [&](float x, float y, float z) {
		const float y2 = y - o.y, z2 = z - o.z;
		return Vec3{x - o.x, y2 * cx + z2 * sx, -y2 * sx + z2 * cx};
	};
	// A flat piece at depth 5 and a sloped one (depths 2, 2, 20); at the sloped one's screen centroid its true depth
	// is 2.86, a linear mix of the corners 8.
	const std::vector<Vec3> flat = {world(o.x - 50, o.y - 50, 5), world(o.x + 50, o.y - 50, 5), world(o.x, o.y + 50, 5)};
	const Vec3 v[3] = {{o.x - 1, o.y - 1, 2}, {o.x + 1, o.y - 1, 2}, {o.x, o.y + 10, 20}};
	const std::vector<Vec3> sloped = {world(v[0].x, v[0].y, v[0].z), world(v[1].x, v[1].y, v[1].z), world(v[2].x, v[2].y, v[2].z)};
	float px = 0, py = 0;
	for (const Vec3& c : v) {
		float x = 0, y = 0;
		CHECK(travel::project(travel::viewPoint(world(c.x, c.y, c.z), 0.0f), x, y));
		px += x / 3.0f;
		py += y / 3.0f;
	}
	CHECK(travel::pickPiece({flat, sloped}, 0.0f, px, py) == 1);  // before: 0, the flat one behind
	CHECK(travel::pickPiece({sloped, flat}, 0.0f, px, py) == 0);
	// Off the sloped piece only the flat one is there.
	float fx = 0, fy = 0;
	CHECK(travel::project(travel::viewPoint(world(o.x + 30, o.y - 40, 5), 0.0f), fx, fy));
	CHECK(travel::pickPiece({flat, sloped}, 0.0f, fx, fy) == 0);
}
