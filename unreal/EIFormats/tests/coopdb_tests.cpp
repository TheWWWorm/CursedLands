#include "../EIFormats_coopdb.h"
#include "ei_test.h"
using namespace ei;

namespace {
DbValue num(double n) { DbValue v; v.kind = DbValue::Kind::Number; v.n = n; return v; }
DbValue txt(const std::string& s) { DbValue v; v.kind = DbValue::Kind::String; v.s = s; return v; }
DbRow weapon(const std::string& name, double attack, const std::string& type) {
	return {{"name", txt(name)}, {"attack", num(attack)}, {"type", txt(type)}};
}
}  // namespace

EI_TEST_CASE(testCoopDbHostNumbers, "coop_db.gd: digests, the host's rows, numbers over own rows and restore") {
	Database host, joiner;
	host.appendMissing("weapons", {weapon("Mace", 14, "mace"), weapon("Spear", 0, "spear"), weapon("Host Axe", 9, "axe")});
	host.appendMissing("armors", {weapon("Mail", 3, "body")});
	joiner.appendMissing("weapons", {weapon("mace", 5, "Keule"), weapon("Spear", 20, "Speer")});
	joiner.appendMissing("armors", {weapon("Mail", 3, "body")});

	// Only the differing tables travel.
	coopdb::Digests theirs;
	CHECK(coopdb::decodeDigests(coopdb::encodeDigests(coopdb::digests(joiner)), theirs));
	CHECK(theirs.size() == 2 && theirs["armors"] == coopdb::digest(host.table("armors")));
	coopdb::Tables rows;
	CHECK(coopdb::decodeTables(coopdb::encodeTables(coopdb::rowsFor(host, theirs)), rows));
	CHECK(rows.size() == 1 && rows.count("weapons") && rows["weapons"].size() == 3);

	// Numbers by name; texts keep the joiner's language; a missing row is added.
	coopdb::Overlay overlay;
	CHECK(coopdb::apply(joiner, overlay, rows) == 3);
	CHECK(Database::number(*joiner.find("weapons", "Mace"), "attack") == 14 && Database::number(*joiner.find("weapons", "spear"), "attack") == 0);
	CHECK(Database::text(*joiner.find("weapons", "mace"), "type") == "Keule" && Database::text(*joiner.find("weapons", "mace"), "name") == "mace");
	CHECK(joiner.find("weapons", "host axe") && joiner.table("weapons").size() == 3);
	CHECK(coopdb::apply(joiner, overlay, rows) == 0);  // already the host's

	// Leaving: the joiner's own values back, the host's extra row gone.
	coopdb::restore(joiner, overlay);
	CHECK(overlay.empty());
	CHECK(Database::number(*joiner.find("weapons", "mace"), "attack") == 5 && Database::number(*joiner.find("weapons", "spear"), "attack") == 20);
	CHECK(!joiner.find("weapons", "host axe") && joiner.table("weapons").size() == 2 && joiner.find("weapons", "spear"));
	CHECK(coopdb::digest(joiner.table("weapons")) == theirs["weapons"]);

	// A cut or oversized frame is refused.
	Bytes cut = coopdb::encodeTables(rows);
	cut.pop_back();
	coopdb::Tables bad;
	CHECK(!coopdb::decodeTables(cut, bad));
	Bytes huge{0xff, 0xff, 0xff, 0xff};
	CHECK(!coopdb::decodeDigests(huge, theirs));
}
