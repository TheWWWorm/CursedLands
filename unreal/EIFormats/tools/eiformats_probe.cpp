// Loads one original map with EIFormats and reports counts, checksums and
// CPU decode timings. Usage:
//   eiformats_probe <game root> <map> [mob name] [--repeat N]
// The game root is the folder holding res/ and maps/ (an owned installation
// or the remake's imported copy). Nothing is written.
#include "../EIFormats.h"

#include <cmath>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <set>
#include <string>

using namespace ei;
using Clock = std::chrono::steady_clock;

static double ms(Clock::time_point a, Clock::time_point b) { return std::chrono::duration<double, std::milli>(b - a).count(); }

int main(int argc, char** argv) {
	if (argc < 3) {
		std::fprintf(stderr, "usage: eiformats_probe <game root> <map> [mob] [--repeat N]\n");
		return 2;
	}
	std::string root = argv[1], map = argv[2], mobName = map;
	int repeat = 1;
	for (int i = 3; i < argc; ++i) {
		if (!std::strcmp(argv[i], "--repeat") && i + 1 < argc) repeat = std::atoi(argv[++i]);
		else mobName = argv[i];
	}
	GameData data;
	std::string error;
	auto t0 = Clock::now();
	if (!data.open(root, &error)) {
		std::fprintf(stderr, "%s\n", error.c_str());
		return 1;
	}
	auto t1 = Clock::now();
	std::printf("archives_ms %.1f\n", ms(t0, t1));
	for (int run = 0; run < repeat; ++run) {
		auto a = Clock::now();
		auto mpr = ResArchive::open(data.findFile("maps/" + map + ".mpr"));
		if (!mpr) { std::fprintf(stderr, "cannot open maps/%s.mpr\n", map.c_str()); return 1; }
		auto terrain = Terrain::load(*mpr, map);
		if (!terrain) { std::fprintf(stderr, "bad terrain %s\n", map.c_str()); return 1; }
		auto b = Clock::now();
		size_t landVerts = 0, landTris = 0, waterVerts = 0;
		for (auto& s : terrain->sectors) {
			landVerts += s.land.positions.size();
			landTris += s.land.indices.size() / 3;
			waterVerts += s.water.positions.size();
		}
		double heightSum = 0;
		for (float h : terrain->heights) heightSum += h;
		std::vector<Image> atlases;
		for (int i = 0; i < terrain->texturesCount; ++i) {
			char name[64];
			std::snprintf(name, sizeof name, "%s%03d", terrain->prefix.c_str(), i);
			atlases.push_back(data.loadImage(name));
			mmp::generateMips(atlases.back());
		}
		auto c = Clock::now();
		Mob mob = Mob::load(data.readFile("maps/" + mobName + ".mob"));
		auto d = Clock::now();
		std::vector<std::shared_ptr<FigModel>> models;
		int missing = 0;
		std::vector<PlacedUnit> units;
		auto parts = placeObjects(data, *terrain, mob, models, &missing, &units);
		auto e = Clock::now();
		if (run == 0) {
			// Units per template: idle clip, its tracks and the height factor.
			std::map<std::string, int> count, drawn;
			std::map<std::string, const PlacedUnit*> first;
			for (auto& u : units) { ++count[u.templ]; first.emplace(u.templ, &u); }
			for (auto& p : parts) if (p.isUnit) ++drawn[p.templ];
			for (auto& [templ, n] : count) {
				const PlacedUnit& u = *first[templ];
				std::printf("  unit %s x%d parts_drawn %d idle %s tracks %zu length %.2fs height_k %.3f at %.1f %.1f\n", templ.c_str(), n,
					drawn[templ] / n, u.idle.name.empty() ? "-" : u.idle.name.c_str(), u.idle.tracks.size(), u.idle.length, u.heightK, u.origin.x, u.origin.y);
			}
			// Database values per prototype (units.udb), and the clips the ADB picks.
			if (data.db) {
				std::set<std::string> seen;
				for (const MobObject& o : mob.objects) {
					if (o.kind != "UNIT" || !seen.insert(o.prototype).second) continue;
					play::UnitStats st = play::unitStats(*data.db, o.prototype);
					{
						// The movement class from the gear plan's drawn parts.
						const FigModel model = data.model(o.templ);
						gear::Unit gu;
						gu.parts = o.parts;
						gu.texture = o.texture;
						const gear::Plan plan = gear::plan(data.db.get(), data.redress.get(), model, o.templ, o.prototype, gu);
						const UnitRig rig = buildUnitRig(data, model, o.templ, o.complexion, plan);
						std::printf("  class \"%s\" %s %d (head_height %.2f, %zu parts drawn)\n", o.prototype.c_str(), o.templ.c_str(),
							play::standingClass(model, rig, o.complexion, st, o.templ), st.headHeight, rig.drawn.size());
					}
					std::vector<anim::AdbClip> adb = data.database ? anim::parseAdb(data.database->read(o.templ + ".adb")) : std::vector<anim::AdbClip>{};
					uint32_t n = 0;
					auto rng = [&n]() { return n++ * 2654435761u; };
					auto has = [](const std::string&) { return true; };
					std::printf("  proto \"%s\" side %d found %d race \"%s\" loco %d figure %s hp %.0f to_hit %.0f parry %.0f dmg %.1f-%.1f walk %.3f run %.3f sight %.1f arc %.0f reach %.2f actions %.0f attack_clip %s death_clip %s\n",
						o.prototype.c_str(), o.player, st.found, st.race.c_str(), st.locomotion, st.figure.c_str(), st.hp, st.toHit, st.parry, st.damageMin, st.damageMax,
						st.walk, st.run, st.sight, st.visionArc, st.reach, st.tuningActions,
						anim::adbPick(adb, anim::adbCode("attack"), true, true, has, rng).c_str(), anim::adbPick(adb, anim::adbCode("death"), true, true, has, rng).c_str());
				}
				// Loot per prototype (Items.roll_loot inputs) and the first item's log name.
				std::set<std::string> lootSeen;
				for (const MobObject& o : mob.objects) {
					if (o.kind != "UNIT" || !lootSeen.insert(o.prototype).second) continue;
					play::UnitStats st = play::unitStats(*data.db, o.prototype);
					std::string items;
					for (const std::string& it : st.items) items += (items.empty() ? "" : "; ") + it;
					const std::string first = st.items.empty() ? std::string() : play::itemLogText(data, play::parseStack(st.items[0]).id);
					std::printf("  loot \"%s\" items [%s] loot %.0f%% %.0f-%.0f rare %.0f%% %.0f-%.0f quick %zu quest %zu first \"%s\"\n", o.prototype.c_str(), items.c_str(),
						st.loot[0], st.loot[2], st.loot[3], st.rareLoot[0], st.rareLoot[2], st.rareLoot[3], o.quickItems.size(), o.questItems.size(), first.c_str());
				}
				std::printf("  diplomacy entries %zu\n", mob.diplomacy.size());
				for (const MobObject& o : mob.objects) {
					if (o.kind != "UNIT" || o.logicModel != 2) continue;
					const auto route = play::patrolRoute(o);
					float length = 0;
					size_t glances = 0;
					for (size_t i = 0; i < route.size(); ++i) {
						const Vec2 p0 = route[i].at, p1 = route[(i + 1) % route.size()].at;
						length += std::hypot(p1.x - p0.x, p1.y - p0.y);
						glances += route[i].glances.size();
					}
					std::printf("  patrol \"%s\" points %zu (cyclic %d) loop %.1f m glances %zu at %.1f %.1f\n", o.prototype.c_str(),
						o.guardPoints.size(), int(o.cyclic), length, glances, o.position.x, o.position.y);
				}
				play::UnitStats h = play::heroStats(*data.db, "Human Hero");
				std::printf("  hero found %d str %.0f dex %.0f melee %d hp %.1f weapon \"%s\" armed %d dmg %.1f-%.1f to_hit %.0f parry %.0f actions %.1f weapon_actions %.0f reach %.2f\n",
					h.found, h.str, h.dex, h.melee, h.hp, h.weapon.c_str(), h.armed, h.damageMin, h.damageMax, h.toHit, h.parry, h.actions, h.weaponActions, h.reach);
			}
		}
		size_t figVerts = 0, figTris = 0;
		std::set<std::pair<const Fig*, std::string>> unique;
		for (auto& p : parts) {
			char key[96];
			std::snprintf(key, sizeof key, "%g|%g|%g", p.complexion.x, p.complexion.y, p.complexion.z);
			if (!unique.insert({p.fig, key}).second) continue;
			FigMesh m = fig::build(*p.fig, p.complexion);
			figVerts += m.positions.size();
			figTris += m.indices.size() / 3;
		}
		auto f = Clock::now();
		// Parity figures against the GDScript map loader (non-unit objects,
		// remake/Godot space: x, height, -y).
		size_t objectParts = 0, objectVertices = 0;
		double sx = 0, sy = 0, sz = 0;
		size_t unitParts = 0;

		for (auto& p : parts) {
			if (p.isUnit) { ++unitParts; continue; }
			++objectParts;
			objectVertices += p.fig->comps;
			sx += p.position.x;
			sy += p.position.z;
			sz += -p.position.y;
		}
		std::printf("  parity object_parts %zu unit_parts %zu object_vertices %zu position_sum %.2f %.2f %.2f\n",
			objectParts, unitParts, objectVertices, sx, sy, sz);
		std::set<std::string> textures;
		for (auto& p : parts) textures.insert(p.texture);
		size_t texPixels = 0, masked = 0;
		for (auto& name : textures) {
			Image img = data.loadImage(name);
			if (!img.valid()) continue;
			mmp::generateMips(img);
			texPixels += size_t(img.width) * img.height;
			masked += img.hasTransparency();
		}
		auto g = Clock::now();
		std::printf("run %d map %s prefix %s sectors %dx%d missing_sectors %d atlases %d tex_size %d tile %d materials %zu\n",
			run, map.c_str(), terrain->prefix.c_str(), terrain->sectorsX, terrain->sectorsY, terrain->missingSectors,
			terrain->texturesCount, terrain->textureSize, terrain->tileSize, terrain->materials.size());
		std::printf("  land_vertices %zu land_triangles %zu water_vertices %zu height_sum %.3f\n", landVerts, landTris, waterVerts, heightSum);
		std::printf("  mob_objects %zu lights %zu placed_parts %zu unique_meshes %zu models %zu missing_models %d\n",
			mob.objects.size(), mob.lights.size(), parts.size(), unique.size(), models.size(), missing);
		std::printf("  figure_vertices %zu figure_triangles %zu textures %zu masked %zu texture_pixels %zu\n",
			figVerts, figTris, textures.size(), masked, texPixels);
		std::printf("  terrain_ms %.1f atlases_ms %.1f mob_ms %.1f models_ms %.1f meshes_ms %.1f textures_ms %.1f total_ms %.1f\n",
			ms(a, b), ms(b, c), ms(c, d), ms(d, e), ms(e, f), ms(f, g), ms(a, g));
	}
	return 0;
}
