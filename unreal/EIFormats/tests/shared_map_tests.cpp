// Lost in Astral's villages and caves share a field's terrain: a zone is found by its id.
#include "../EIFormats.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testSharedMapZones, "zones sharing a terrain keep their own records") {
	const std::string text = "#zone gz1h suslanger game\n#res\nzone1 zone1\n#zone bz1h suslanger brief\n#res\nzone1 bz1h\n";
	const auto field = daylight::zoneById(text, "gz1h");
	const auto camp = daylight::zoneById(text, "bz1h");
	CHECK(field.found && camp.found);
	CHECK(field.type == "game" && camp.type == "brief");
	CHECK(camp.mpr == "zone1" && camp.mob == "bz1h");
	// A map name alone finds only the first record, the reason the play mode passes the id.
	CHECK(daylight::zoneOfMap(text, "zone1").id == "gz1h");
	CHECK(!daylight::zoneById(text, "nowhere").found);
}
