#pragma once

#include "EIFormats_missionlua.h"
#include "EIFormats_activity.h"
#include "EIFormats_nav.h"
#include "EIFormats_spells.h"
#include <algorithm>
#include <cmath>

namespace ei::spells {

// ScriptSpellHost::IntField truncates after float conversion. SplitHit
// leaves both amount and armour multiplier alone for counts <= 1.
inline int scriptSplit(float value) {
	return value>=2.f && value<2147483648.f ? int(value) : 1;
}

// WorldServer::CreateMissile aims above AIMap::TopHeightAt, including
// the six-bit water depth even when the target is a flying unit.
inline float scriptGround(const nav::Grid* grid, float x, float y, bool surface) {
	if (!grid || !(x>=-1 && y>=-1 && x<=grid->width() && y<=grid->height())) return 0;
	const auto cell=nav::cellOf({x,y});
	if (!grid->in(cell)) return 0;
	const auto i=size_t(grid->indexOf(cell));
	const float scale=float(grid->altitude());
	const float water=surface ? std::clamp(std::nearbyint(grid->depth()[i]*scale),0.f,63.f) : 0.f;
	return (float(grid->heightSteps()[i])+water)/scale;
}

inline float scriptAimHeight(const nav::Grid* grid, float x, float y) {
	return scriptGround(grid,x,y,true)+.3f;
}

// UnitVitals::Pack stores the low 16 bits of the nearest-even integer.
inline bool scriptHurt(float hp,float maximum) {
	auto packed=[](float v) {
		return v>=-2147483648.f && v<2147483648.f ? uint16_t(int32_t(std::nearbyint(v))) : uint16_t(0);
	};
	return packed(hp)!=packed(maximum);
}

// EI-Rebuild Unit::StandPoint and ScriptSpellHost::HitPoint differ for flyers.
inline float scriptUnitHeight(const nav::Grid* grid, Vec3 at, float halfZ, int stance, bool dead, bool flyingEye) {
	const float base=scriptGround(grid,at.x,at.y,flyingEye)+(flyingEye ? at.z : 0.f);
	return base+play::eyeOffset(halfZ,stance,dead);
}

// Adapted from DoctorGester/ei-rebuild c3ea939bd, sector_map.cpp and lib/crt.h.
// MIT license in CursedLandsUE/Resources/Licenses/MISSION-LUA-LICENSE.txt.
// Equal sector distances must retain the game's particular quicksort permutation.
struct SearchSectors {
	static constexpr int reach = activity::Reach, width = 2*reach+1, count = width*width;
	std::array<int,count> rank{};
	std::array<float,count> gaps{};

	SearchSectors() {
		std::array<int,count> order{};
		auto gap = [](int v) { return std::max(0, std::abs(v-reach)-1); };
		for (int i=0; i<count; ++i) {
			const int x=gap(i%width), y=gap(i/width);
			order[i]=i;
			gaps[i]=std::sqrt(float(x*x+y*y));
		}
		auto sort = [&](auto&& recurse, int lo, int hi) -> void {
			if (hi-lo<8) {
				for (; hi>lo; --hi) {
					int largest=lo;
					for (int j=lo+1; j<=hi; ++j)
						if (gaps[order[j]]>gaps[order[largest]]) largest=j;
					std::swap(order[largest],order[hi]);
				}
				return;
			}
			std::swap(order[lo],order[lo+(hi-lo+1)/2]);
			const float pivot=gaps[order[lo]];
			int left=lo, right=hi+1;
			for (;;) {
				while (++left<=hi && gaps[order[left]]<=pivot) {}
				while (--right>lo && gaps[order[right]]>=pivot) {}
				if (left>right) break;
				std::swap(order[left],order[right]);
			}
			std::swap(order[lo],order[right]);
			recurse(recurse,lo,right-1);
			recurse(recurse,left,hi);
		};
		sort(sort,0,count-1);
		const auto original=gaps;
		for (int i=0; i<count; ++i) {
			rank[order[i]]=i;
			gaps[i]=original[order[i]];
		}
	}
	int limit(float radius) const {
		const auto at=std::lower_bound(gaps.begin(),gaps.end(),radius*activity::RadiusScale);
		return at==gaps.end() ? count : int(std::upper_bound(at,gaps.end(),*at)-gaps.begin());
	}
};

struct ScriptSearch {
	struct Match { int64_t id; float distance; int sector; uint64_t arrival; };
	std::vector<Match> matches;
	Vec3 center;
	Vec2 normal{};
	float radiusSquared;
	int limit;
	bool unsorted;
	static const SearchSectors& sectors() {
		static const SearchSectors grid;
		return grid;
	}
	ScriptSearch(Vec3 at, float radius, bool mapOrder, Vec3 along={})
		: center(at), radiusSquared(radius*radius), limit(sectors().limit(radius)), unsorted(mapOrder) {
		const float length=std::sqrt(along.x*along.x+along.y*along.y);
		if (length>0) normal={-along.y/length,along.x/length};
	}
	static bool sideAllows(bool caster, bool hostile, bool enemies, bool friends) {
		const bool enemy=!caster || hostile;
		return (!enemies || enemy) && (!friends || !enemy);
	}
	int sectorOf(Vec3 p) const {
		const float x=p.x-center.x, y=p.y-center.y;
		if (!(x*x+y*y<radiusSquared) || !inWallStrip(x,y,normal.x,normal.y)) return -1;
		// Avoid converting an unbounded Lua point to an integer sector.
		if (std::abs(center.x)>1.e8f || std::abs(center.y)>1.e8f) return -1;
		const int dx=activity::sectorOf(p.x)-activity::sectorOf(center.x);
		const int dy=activity::sectorOf(p.y)-activity::sectorOf(center.y);
		const int r=SearchSectors::reach;
		if (std::abs(dx)>r || std::abs(dy)>r) return -1;
		const int rank=sectors().rank[(dy+r)*SearchSectors::width+dx+r];
		return rank<limit ? rank : -1;
	}
	void add(int64_t id, Vec3 p, int sector, uint64_t arrival) {
		const float x=p.x-center.x, y=p.y-center.y, z=p.z-center.z;
		matches.push_back({id,x*x+y*y+z*z,sector,arrival});
	}
	void order() {
		if (unsorted) {
			// Reverse the entire sector walk, including insertion order within each cell.
			std::reverse(matches.begin(),matches.end());
			std::stable_sort(matches.begin(),matches.end(),[](const Match& a,const Match& b) {
				return a.sector!=b.sector ? a.sector>b.sector : a.arrival>b.arrival;
			});
		} else {
			std::sort(matches.begin(),matches.end(),[](const Match& a,const Match& b) {
				return a.distance!=b.distance ? a.distance<b.distance : a.id<b.id;
			});
		}
	}
	std::vector<int64_t> ids() {
		order();
		std::vector<int64_t> result;
		for (const auto& m : matches) result.push_back(m.id);
		return result;
	}
};

// script_addon_units.cpp walks the same sector grid as unsorted spell queries.
// The grid contains units only. Flag 2 (other objects) does not scan scenery.
struct MissionUnitSearch {
	ScriptSearch search;
	float radius;
	int filter;
	MissionUnitSearch(float x, float y, float range, int mask)
		: search({x,y,0},range,true), radius(range), filter(mask) {}
	void add(int64_t id, float x, float y, bool alive, uint64_t arrival) {
		if (!(filter & 1) && !((filter & 4) && id>=1000000000 && alive)) return;
		const Vec3 p{x,y,0};
		const int sector=search.sectorOf(p);
		if (sector>=0) search.add(id,p,sector,arrival);
	}
	int64_t nearest() {
		search.order();
		float best=radius;
		int64_t id=0;
		for (const auto& match : search.matches) {
			const float distance=std::sqrt(match.distance);
			if (distance<best) { best=distance; id=match.id; }
		}
		return id;
	}
};

// Both the native host and Unreal pass the fully built spell (including runes).
// Keep the Lua argument order here beside the conversion to native script values.
inline bool startScript(missionlua::Runtime& runtime, const Spell& spell, int id, int64_t caster, int64_t target,
						Vec3 from, Vec3 point, bool silent = false) {
	if (!spell.proto || Database::text(*spell.proto, "script").empty()) return false;
	const auto& row = *spell.proto;
	auto number = [&](const char* key, float fallback = 0.f) { return Database::number(row, key, fallback); };
	const float radius = float(spell.radius);
	const float power = strength(spell);
	const float areaPower = fireballSize(spell.radius, number("area"), 0.f);
	const float light = number("light_radius"), limit = number("max_ticks", -1);
	using script::Value;
	const auto n = Value::number;
	return runtime.spell("cast", {
		Value::string(spell.code), n(float(id)), Value::object(caster), Value::object(target),
		n(float(spell.effect)), n(float(spell.duration)), n(float(spell.targets)), n(radius), n(power),
		n(float(spell.speed)), limit < 0 ? Value{} : n(limit), n(float(spell.range)), n(float(spell.mana)),
		Value::string(spell.subtype == "enchantments" ? "enchantment" : spell.subtype),
		n(from.x), n(from.y), n(from.z), n(point.x), n(point.y), n(point.z), n(areaPower),
		n(light), n(light / std::max(1.f, number("fadeout"))), n(silent ? 1.f : 0.f)
	});
}
} // namespace ei::spells
