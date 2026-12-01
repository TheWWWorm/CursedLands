// WikiPreview.map_image's crop and the page descriptors that need no archives.
#include "../EIFormats_wikipreview.h"
#include "ei_test.h"

using namespace ei;

EI_TEST_CASE(testWikiMapCrop, "wiki map preview keeps the part the zone covers") {
	const auto square = wiki::preview::mapCrop(256, 256, 8, 8);
	CHECK(square.width == 256 && square.height == 256);
	const auto wide = wiki::preview::mapCrop(256, 256, 8, 4);
	CHECK(wide.width == 256 && wide.height == 128);
	const auto empty = wiki::preview::mapCrop(256, 256, 0, 0);
	CHECK(empty.width == 1 && empty.height == 1);
}

EI_TEST_CASE(testWikiFigureControls, "a wiki figure turns by the drag and buttons and zooms within the remake's limits") {
	namespace pv = wiki::preview;
	CHECK(pv::DragTurnPerPoint == 0.012f);
	CHECK(pv::ButtonTurn > 0.5235f && pv::ButtonTurn < 0.5237f);
	CHECK(pv::zoomed(1.0f, pv::ZoomIn) == 0.9f);
	float zoom = 1.0f;
	for (int i = 0; i < 30; ++i) zoom = pv::zoomed(zoom, pv::ZoomIn);
	CHECK(zoom == 0.55f);
	for (int i = 0; i < 30; ++i) zoom = pv::zoomed(zoom, pv::ZoomOut);
	CHECK(zoom == 1.8f);
	// A cut figure has no creature record, so nothing to wear.
	GameData game;
	wiki::cut::Data data;
	CHECK(pv::describe(game, data, "cut/figure/unmoog").prototype.empty());
}

EI_TEST_CASE(testWikiPreviewKinds, "wiki pages name their preview") {
	GameData game;
	wiki::cut::Data data;
	CHECK(wiki::preview::describe(game, data, "item/short sword").kind == wiki::preview::Kind::Item);
	CHECK(wiki::preview::describe(game, data, "item/short sword").value == "short sword");
	CHECK(wiki::preview::describe(game, data, "spell/arrow").value == "spell:arrow");
	CHECK(wiki::preview::describe(game, data, "rune/e1").value == "rune:e1");
	CHECK(wiki::preview::describe(game, data, "material/iron").value == "material.iron");
	const auto figure = wiki::preview::describe(game, data, "cut/figure/unmoog");
	CHECK(figure.kind == wiki::preview::Kind::Figure && figure.value == "unmoog" && figure.texture == "ogre00");
	CHECK(wiki::preview::describe(game, data, "cut/overview").kind == wiki::preview::Kind::None);
	CHECK(wiki::preview::describe(game, data, "quest/q1").kind == wiki::preview::Kind::None);
}
