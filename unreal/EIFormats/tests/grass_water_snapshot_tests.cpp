#include "../EIFormats_grass.h"
#include "ei_test.h"

#include <cmath>

// AUD-4490298: grass workers read the map's live water cells through the field's terrain while a scripted level change
// wrote them on the game thread. The field now reads a water snapshot of its own (Godot's grass_chunk copy-on-write
// inputs), and a level change makes a new field over the same land index with the new levels.
EI_TEST_CASE(testGrassFieldWaterSnapshot, "grass field reads a water snapshot, not the live cells") {
	ei::Terrain t;
	t.sectorsX = 1;
	t.sectorsY = 1;
	const int w = ei::Terrain::SECTOR;
	t.water.assign(size_t(w) * w, -INFINITY);
	t.water[size_t(5) * w + 7] = 1.5f;
	const ei::grass::Field field(t);
	CHECK(field.waterAt(7.5f, 5.5f) == 1.5f);
	CHECK(std::isinf(field.waterAt(8.5f, 5.5f)));
	CHECK(std::isinf(field.waterAt(-1.0f, 5.0f)) && std::isinf(field.waterAt(float(w), 5.0f)));
	// The script floods and drains while a worker holds the field: it keeps the levels it was given.
	t.water[size_t(5) * w + 7] = -INFINITY;
	t.water[size_t(5) * w + 8] = 2.0f;
	CHECK(field.waterAt(7.5f, 5.5f) == 1.5f);
	CHECK(std::isinf(field.waterAt(8.5f, 5.5f)));
	// The game thread's new field has the new levels and the same land.
	const ei::grass::Field flooded(field, t.water);
	CHECK(std::isinf(flooded.waterAt(7.5f, 5.5f)));
	CHECK(flooded.waterAt(8.5f, 5.5f) == 2.0f);
	CHECK(&flooded.terrain() == &field.terrain());
	CHECK(field.waterAt(7.5f, 5.5f) == 1.5f);
}
