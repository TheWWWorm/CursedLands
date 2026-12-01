// GitHub #297: the Hadagan reinforced leggings' groin showed the skin and a black strip. Their hp.armor08 part has a
// flap made of two sheets on the same points with opposite winding: the outer one shows the chain mail, the inner one
// a strip that is transparent at the belt. Godot culls back faces (unit_model.gd cull_back), so only the outer sheet
// shows; the port drew figures two-sided, so the inner sheet, at the same depth, showed through. ei::fig::hasBackSheet
// finds such a part, and the port draws it with back faces culled (EIFigureComponent; before: only lh1/rh1.armor08 by
// name, GitHub #139).
#include "../EIFormats_figsheet.h"
#include "ei_test.h"

using namespace ei;

namespace {
FigMesh Quad() {
	FigMesh m;
	m.positions = {{0, 0, 0}, {1, 0, 0}, {1, 0, -1}, {0, 0, -1}};
	m.indices = {0, 1, 2, 0, 2, 3};
	return m;
}
}  // namespace

EI_TEST_CASE(testFigBackSheetFlap, "GitHub #297: a flap of two sheets on the same points, wound both ways, is found") {
	FigMesh flap = Quad();
	// The inner sheet: the same corners in the other order, and stored as vertices of their own (the fig keeps
	// separate components for the two sides, with their own normals and texture coordinates).
	flap.positions.insert(flap.positions.end(), {{0, 0, 0}, {1, 0, -1}, {1, 0, 0}, {0, 0, -1}});
	flap.indices.insert(flap.indices.end(), {4, 5, 6, 4, 7, 5});
	CHECK(fig::hasBackSheet(flap));
	// Rotated corners of the same triangle still match.
	FigMesh rotated = Quad();
	rotated.indices.insert(rotated.indices.end(), {1, 0, 2});
	CHECK(fig::hasBackSheet(rotated));
}

EI_TEST_CASE(testFigBackSheetNone, "an ordinary sheet, a repeated face and a closed box have no back sheet") {
	CHECK(!fig::hasBackSheet(Quad()));
	FigMesh twice = Quad();
	twice.indices.insert(twice.indices.end(), {0, 1, 2});  // the same winding again: one side, drawn twice
	CHECK(!fig::hasBackSheet(twice));
	FigMesh box;
	box.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
	box.indices = {0, 2, 1, 0, 3, 2, 4, 5, 6, 4, 6, 7, 0, 1, 5, 0, 5, 4, 2, 3, 7, 2, 7, 6, 1, 2, 6, 1, 6, 5, 3, 0, 4, 3, 4, 7};
	CHECK(!fig::hasBackSheet(box));
	FigMesh broken = Quad();
	broken.indices.push_back(99);  // a stray index is ignored
	CHECK(!fig::hasBackSheet(broken));
	FigMesh flat;
	flat.positions = {{0, 0, 0}, {0, 0, 0}, {1, 0, 0}};
	flat.indices = {0, 1, 2, 1, 0, 2};  // degenerate: no side
	CHECK(!fig::hasBackSheet(flat));
}
