// The port's own leaves on the original flora (no remake or original counterpart; the owner's request of 2026-11-12).
// A crown of the original is a few large flat cards showing a branch sprite of about a hundred texels. Under summed
// light such a card is one sheet: lit or dark as a whole, and solid to the sun. Here every leaf texel of a card grows
// a small leaf of its own: an ovate outline of four triangles folded along the midrib, standing off the card, facing
// up and out of the crown, in the colour of a leaf texel beside the one it grew from (its texture coordinate is that
// texel's centre, so the cut-out and the leaf mask follow without a material of their own).
#pragma once

#include "EIFormats.h"

#include <cstdint>
#include <string_view>
#include <vector>

namespace ei::leaves {
struct Shape {
	float perSquareMetre = 36.0f;  // places tried on a card; a place grows a leaf where its texel is a leaf
	float length = 0.26f;          // m, varied by 0.7 to 1.3
	float width = 0.6f;            // of the length
	float lift = 0.3f;             // m off the place, at most, sideways and up
	float fold = 0.14f;            // of the length: how far the sides rise over the midrib
	float lit = 0.75f;             // the leaf's colour: this quantile and up of the leaf texels round its place, by brightness
	float droop = 0.0f;            // 0 a leaf lies any way round; 1 it points out of the crown and down (needles)
};
// The crown's art: the figure's atlas, the pigment source (the donor of a recolour with the same cut-out, else null
// for the atlas itself), its layout name (ei::lights::foliageLayout) and whether it is a recolour without its donor.
struct Art {
	const Image* albedo = nullptr;
	const std::vector<uint8_t>* pigment = nullptr;
	std::string_view layout;
	bool warm = false;
};
// The winter atlas: its trees stay as painted. Its conifer keeps green needles between the snow; grown as leaves
// they were a million a map (zone11) for a darker crown and stray green tips over the snow.
inline bool winterAtlas(std::string_view layout) { return layout == "tree03"; }
// The broad-leaved trees and bushes only (template, the maps' object names): naflbu6 bush, naflbu9 unwalkable bush,
// nafltr56 / 57 leaf trees, nafltr68 / 69 dry leaf trees, nafltr75 / 76 big trees, nafltr82 the Hadagan tree.
// GitHub #203: the conifer (nafltr59) keeps its painted needles. GitHub #271: reeds (naflbu7 / 8), grass and flower
// tufts (naflbu16 .. 21), desert dry bushes (naflbu13 / 14), the palm (nafltr73), cacti, mushrooms, logs and stumps
// share the leaf atlases but are no leafy crowns, so they grow none. The template's case is ignored.
bool growsOn(std::string_view templ);
// A texel a leaf grows from: opaque, in the layout's leaf regions, and leaf coloured (not a twig, not snow), of an
// atlas that is not the winter one.
bool leafTexel(const Art& art, float u, float v);
// The leaves of one part, in the part's space. Deterministic in (part, art, shape, seed). Each leaf is
// VerticesPerLeaf vertices (base, left, left, tip, right, right) and four triangles whose front (ei::gfx::alignNormals'
// outward side) is the leaf's upper side.
constexpr int VerticesPerLeaf = 6;
FigMesh grow(const FigMesh& part, const Art& art, const Shape& shape, uint32_t seed);
// A share of the leaves, each kept one larger by 1 / sqrt(keep) (1.25 at most: at 1.6 they read as shards)
// so that the crown stays nearly as full: a map of very many trees has fewer, larger leaves. keep >= 1 returns them all, unchanged.
FigMesh thin(const FigMesh& leaves, float keep, uint32_t seed);
// The leaves a map keeps, and the share kept of `grown` leaves under a budget (0 or less: no limit). A million
// leaves are 1.4 s of load and some 90 MB of ray tracing geometry (zone7, 1,075,237 leaves, has them all).
constexpr int MapBudget = 1200000;
inline float keepFor(long long grown, int budget) { return budget > 0 && grown > budget ? float(double(budget) / double(grown)) : 1.0f; }
// A figure template's leaves: the conifer (nafltr59) has narrow needles that hang out of the crown and down.
Shape shapeFor(std::string_view templ, const Shape& base = Shape());
// grow's seed for a part of a template (the template's case does not matter): every tree of a kind has its leaves
// in the same places, as it has its cards.
uint32_t seedFor(std::string_view templ, std::string_view part);
// source's triangles after into's.
void add(FigMesh& into, const FigMesh& source);
// FNV-1a 32 of a name, for grow's seed.
uint32_t seedOf(std::string_view name);
}  // namespace ei::leaves
