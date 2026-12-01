#pragma once
// WikiCatalog's "preview" of a page (ui/wiki_preview.gd): a map's picture, an item or spell's
// inventory figure, a creature or a cut model's figure in its skin. What the page shows, not how.
#include "EIFormats_wiki.h"
#include "EIFormats_wikicut.h"
#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace ei::wiki::preview {
enum class Kind { None, Map, Item, Figure };
struct Descriptor {
	Kind kind = Kind::None;
	std::string value;    // Map: the texture; Item: the item specification; Figure: the model
	std::string texture;  // Figure: its skin ("" the model's own)
	std::string prototype;  // Figure: the creature record whose wears and weapon it shows (appearance.prototype)
	int width = 1, height = 1;  // Map: the zone's size in sectors
};

// WikiPreview.map_image: the part of the picture the zone covers (its longer side fills the picture),
// from the picture's lower-left corner as stored.
struct MapCrop { int width = 0, height = 0; };
inline MapCrop mapCrop(int imageWidth, int imageHeight, int zoneWidth, int zoneHeight) {
	const float extent = float(std::max(std::max(zoneWidth, zoneHeight), 1));
	const auto clampTo = [](int v, int high) { return v < 1 ? 1 : v > high ? high : v; };
	return {clampTo(int(std::lround(imageWidth * float(zoneWidth) / extent)), imageWidth),
		clampTo(int(std::lround(imageHeight * float(zoneHeight) / extent)), imageHeight)};
}

// WikiPreview._gui_input and zoom_by, WikiPanel's buttons: a figure turns by hand and comes nearer.
constexpr float DragTurnPerPoint = 0.012f;
constexpr float ButtonTurn = 3.14159265358979f / 6.0f;
constexpr float ZoomIn = 0.9f, ZoomOut = 1.1f;
inline float zoomed(float zoom, float factor) { return std::min(std::max(zoom * factor, 0.55f), 1.8f); }

inline Descriptor describe(const GameData& text, const cut::Data& data, const std::string& key) {
	Descriptor out;
	// A quest's page shows the map of its location.
	if (key.rfind("quest/", 0) == 0) {
		const auto zone = data.questZone.find(key.substr(6));
		return zone == data.questZone.end() ? out : describe(text, data, "map/" + zone->second);
	}
	if (key.rfind("map/", 0) == 0) {
		const auto campaign = daylight::parseCampaign(text.text("map.txt"));
		if (const auto* zone = campaign.zone(key.substr(4))) {
			const std::string picture = lower(zone->objtex.empty() ? zone->minimap : zone->objtex);
			if (!picture.empty()) {
				out.kind = Kind::Map;
				out.value = picture;
				out.width = zone->sectorsX;
				out.height = zone->sectorsY;
			}
		}
		return out;
	}
	if (key.rfind("item/", 0) == 0 || key.rfind("material/", 0) == 0) {
		out.kind = Kind::Item;
		out.value = key.substr(key.find('/') + 1);
		if (key.rfind("material/", 0) == 0) out.value = "material." + out.value;
		return out;
	}
	if (key.rfind("spell/", 0) == 0 || key.rfind("rune/", 0) == 0) {
		out.kind = Kind::Item;
		out.value = key.substr(0, key.find('/')) + ":" + key.substr(key.find('/') + 1);
		return out;
	}
	if (key.rfind("creature/", 0) == 0 && text.db) {
		const std::string proto = key.substr(9);
		const DbRow* row = text.db->find("monster_prototypes", proto);
		const DbRow* race = row ? text.db->find("race_models", Database::text(*row, "base_race")) : nullptr;
		if (!race) return out;
		out.kind = Kind::Figure;
		out.prototype = proto;
		// WikiCut.template_for: the figure maps give it when it differs from its race's own.
		const auto figure = data.figureOf.find(proto);
		out.value = figure != data.figureOf.end() ? figure->second : lower(Database::text(*race, "mask"));
		if (const auto skin = data.skinOf.find(proto); skin != data.skinOf.end()) out.texture = skin->second;
		else if (const auto it = race->find("textures"); it != race->end() && it->second.kind == DbValue::Kind::Strings) {
			const int index = int(Database::number(*row, "skin"));
			if (index >= 0 && index < int(it->second.strings.size())) out.texture = lower(it->second.strings[size_t(index)]);
		}
		return out;
	}
	if (key.rfind("cut/figure/", 0) == 0) {
		out.kind = Kind::Figure;
		out.value = key.substr(11);
		if (out.value == "unmoog") out.texture = "ogre00";
		return out;
	}
	if (key.rfind("cut/palette/", 0) == 0) {
		const std::string texture = key.substr(12);
		for (const cut::Palette& palette : data.palettes) {
			if (palette.texture != texture || !text.db) continue;
			if (const DbRow* race = text.db->find("race_models", palette.race)) {
				out.kind = Kind::Figure;
				out.value = lower(Database::text(*race, "mask"));
				out.texture = texture;
			}
		}
		return out;
	}
	return out;
}
}  // namespace ei::wiki::preview
