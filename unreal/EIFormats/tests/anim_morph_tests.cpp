// Vertex morphs (anim.gd EIAnim.morphs, unit_model.gd _apply_morphs, figure.gd build_anim_morph_mesh).
#include "../EIFormats.h"
#include "ei_test.h"

#include <cstring>

using namespace ei;

namespace {
Bytes MorphArchive(const std::vector<std::pair<std::string, Bytes>>& files) {
	Bytes out;
	auto u32 = [&](uint32_t n) { for (int i = 0; i < 4; ++i) out.push_back(uint8_t(n >> (8 * i))); };
	auto u16 = [&](uint16_t n) { out.push_back(uint8_t(n)); out.push_back(uint8_t(n >> 8)); };
	u32(ResArchive::MAGIC); u32(uint32_t(files.size())); u32(0); u32(0);
	std::vector<uint32_t> offsets;
	for (const auto& file : files) { offsets.push_back(uint32_t(out.size())); out.insert(out.end(), file.second.begin(), file.second.end()); }
	const auto table = uint32_t(out.size());
	std::string names;
	for (size_t i = 0; i < files.size(); ++i) {
		u32(0); u32(uint32_t(files[i].second.size())); u32(offsets[i]); u32(0); u16(uint16_t(files[i].first.size())); u32(uint32_t(names.size()));
		names += files[i].first;
	}
	out.insert(out.end(), names.begin(), names.end());
	const auto nameBytes = uint32_t(names.size());
	std::memcpy(out.data() + 8, &table, 4);
	std::memcpy(out.data() + 12, &nameBytes, 4);
	return out;
}

// A track: one rotation key, no translations, then fc frames of vc offsets (frame k, vertex i) = (k, i, 10 k + i).
Bytes MorphTrack(uint32_t fc, uint32_t vc) {
	Bytes d;
	auto u32 = [&](uint32_t n) { for (int i = 0; i < 4; ++i) d.push_back(uint8_t(n >> (8 * i))); };
	auto f32 = [&](float f) { uint32_t n; std::memcpy(&n, &f, 4); u32(n); };
	u32(1); f32(1); f32(0); f32(0); f32(0);
	u32(0);
	if (fc) {
		u32(fc); u32(vc);
		for (uint32_t k = 0; k < fc; ++k)
			for (uint32_t i = 0; i < vc; ++i) { f32(float(k)); f32(float(i)); f32(float(10 * k + i)); }
	}
	return d;
}
}  // namespace

EI_TEST_CASE(testMissingFigureArchive, "an unopened game has no model or death clips") {
	GameData game;
	CHECK(anim::clipNames(game.figureArchive("hero"), "hero").empty());
	CHECK(game.model("hero").empty());
	game.menus = ResArchive::fromBytes(MorphArchive({{"signpost.mod", {}}}));
	CHECK(&game.figureArchive("Signpost") == game.menus.get());
	game.figures = ResArchive::fromBytes(MorphArchive({{"signpost.mod", {}}, {"hero.anm", {}}}));
	CHECK(&game.figureArchive("Signpost") == game.figures.get());
	CHECK(&game.figureArchive("hero") == game.figures.get());
}

EI_TEST_CASE(testSplitFigureArchives, "figure files are looked up one by one in figures.res, then menus.res (AUD-37b8670)") {
	GameData game;
	const Bytes menuAnm = MorphArchive({{"walk", MorphTrack(2, 2)}, {"idle", MorphTrack(2, 2)}});
	const Bytes figAnm = MorphArchive({{"stand", MorphTrack(2, 2)}});
	game.figures = ResArchive::fromBytes(MorphArchive({{"split.mod", Bytes(4, 1)}, {"both.mod", Bytes(4, 2)}, {"both.anm", figAnm},
		{"half.bon", Bytes(3, 7)}}));
	game.menus = ResArchive::fromBytes(MorphArchive({{"split.anm", menuAnm}, {"both.anm", menuAnm}, {"both.mod", Bytes(4, 9)},
		{"half.fig", Bytes(5, 8)}, {"signpost.mod", Bytes(4, 3)}}));
	// A MOD in figures with its ANM in menus: the clips come from menus (before: none).
	const ResArchive& split = game.figureArchive("Split");
	CHECK(split.has("split.mod") && split.read("split.mod") == Bytes(4, 1));
	const auto clips = anim::clipNames(split, "split");
	CHECK(clips.size() == 2);
	// A menu-only FIG beside a BON in figures: both found (before: the FIG was ignored).
	const ResArchive& half = game.figureArchive("half");
	CHECK(half.has("half.fig") && half.read("half.fig") == Bytes(5, 8) && half.read("half.bon") == Bytes(3, 7));
	// Both archives hold the file: figures.res wins, for every file.
	CHECK(&game.figureArchive("both") == game.figures.get());
	CHECK(game.figureArchive("both").read("both.mod") == Bytes(4, 2));
	CHECK(anim::clipNames(game.figureArchive("both"), "both").size() == 1);
	// A single archive is returned as it is.
	CHECK(&game.figureArchive("signpost") == game.menus.get());
	CHECK(&game.figureArchive("hero") == game.figures.get());
	// The same view again, and a fresh one when the archives change.
	CHECK(&game.figureArchive("split") == &split);
	game.menus = ResArchive::fromBytes(MorphArchive({{"split.anm", figAnm}}));
	CHECK(anim::clipNames(game.figureArchive("split"), "split").size() == 1);
}

EI_TEST_CASE(testAnimMorphs, "anim vertex morphs: the tracks' frames per part and clip, the playing clip's blend") {
	const std::vector<std::vector<Vec3>> f = anim::trackMorphs(MorphTrack(3, 2));
	CHECK(f.size() == 3 && f[2].size() == 2 && f[2][1].x == 2 && f[2][1].y == 1 && f[2][1].z == 21);
	CHECK(anim::trackMorphs(MorphTrack(0, 0)).empty());
	Bytes cut = MorphTrack(3, 2);
	cut.resize(cut.size() - 4);
	CHECK(anim::trackMorphs(cut).empty());  // a short block is no morph
	// Two clips with wing frames, one without: per part every clip's frames in order.
	const Bytes walk = MorphArchive({{"LW", MorphTrack(3, 2)}, {"bd", MorphTrack(0, 0)}});
	const Bytes fly = MorphArchive({{"lw", MorphTrack(2, 2)}});
	const Bytes anm = MorphArchive({{"cwalk", walk}, {"uFly", fly}});
	const Bytes figures = MorphArchive({{"bat.anm", anm}});
	auto arc = ResArchive::fromBytes(figures);
	CHECK(arc != nullptr);
	if (!arc) return;
	const anim::Morphs m = anim::loadMorphs(*arc, "BAT");
	CHECK(m.size() == 1 && m.count("lw") == 1);
	const anim::MorphPart& lw = m.at("lw");
	CHECK(lw.frames.size() == 5 && lw.clips.at("cwalk") == std::make_pair(0, 3) && lw.clips.at("ufly") == std::make_pair(3, 2));
	// _apply_morphs: k = int(f) and k + 1 blend by the fraction; the last frame holds; other clips none.
	int a = -1, b = -1;
	float t = -1;
	CHECK(anim::morphWeights(lw, "cwalk", 1.25f, a, b, t) && a == 1 && b == 2 && near(t, 0.25f));
	CHECK(anim::morphWeights(lw, "cwalk", 7.0f, a, b, t) && a == 2 && b == 2 && near(t, 0.0f));
	CHECK(anim::morphWeights(lw, "ufly", -3.0f, a, b, t) && a == 3 && b == 4 && near(t, 0.0f));
	CHECK(!anim::morphWeights(lw, "cidle", 0.0f, a, b, t));
	// The mesh vertices move by their fig vertex's offsets (several mesh vertices may share one).
	const std::vector<Vec3> rest = {{0, 0, 0}, {1, 1, 1}, {5, 5, 5}};
	const std::vector<uint16_t> vertex = {1, 1, 9};
	std::vector<Vec3> out;
	anim::morphPositions(rest, vertex, lw.frames[1], lw.frames[2], 0.25f, out);
	CHECK(out.size() == 3 && near(out[0].x, 1.25f) && near(out[0].y, 1) && near(out[0].z, 11 + 2.5f));
	CHECK(near(out[1].x, 2.25f) && near(out[2].x, 5) && near(out[2].z, 5));
	// One read of the .anm serves the clip names, clips and morphs the same as a read for each.
	const auto anmArc = anim::anmArchive(*arc, "Bat");
	CHECK(anmArc != nullptr);
	CHECK(anim::clipNamesIn(anmArc.get()) == anim::clipNames(*arc, "bat"));
	CHECK(anim::clipNamesIn(anmArc.get()).size() == 2);
	const anim::Morphs kept = anim::loadMorphsIn(anmArc.get());
	CHECK(kept.size() == m.size() && kept.at("lw").frames.size() == lw.frames.size() && kept.at("lw").clips == lw.clips);
	CHECK(kept.at("lw").frames[4][1].z == lw.frames[4][1].z && kept.at("lw").frames[2][0].x == lw.frames[2][0].x);
	const AnimClip once = anim::loadClipIn(anmArc.get(), "cwalk"), again = anim::loadClip(*arc, "bat", "cwalk");
	CHECK(once.name == again.name && once.loop == again.loop && once.length == again.length && once.tracks.size() == again.tracks.size());
	CHECK(anim::loadClipIn(anmArc.get(), "cidle").empty() && anim::loadClipIn(nullptr, "cwalk").empty());
	CHECK(anim::anmArchive(*arc, "toad") == nullptr && anim::clipNamesIn(nullptr).empty() && anim::loadMorphsIn(nullptr).empty());
}

EI_TEST_CASE(testStoryPoseHold, "anim story pose: a village script's clip keeps its pose between repeats") {
	// GitHub #165 / #230: any script clip keeps its pose while it is the one shown (the original posts no idle command
	// to a unit on Stop); only in a village and not for a player's unit.
	CHECK(anim::holdStoryPose(true, false, true));
	CHECK(!anim::holdStoryPose(false, false, true) && !anim::holdStoryPose(true, true, true) && !anim::holdStoryPose(true, false, false));
}

EI_TEST_CASE(testMoveClipGaitWithEqualSpeeds, "GitHub #289: a unit whose run is no faster than its walk keeps one move clip") {
	// A troll (TrollBlueF9): walk and run both 3.199 m/s. Its speed wobbles round that value on a walk (3.11 to 3.27 in
	// the gameplay check troll_steps_straight); the midpoint rule ran it at every sample above.
	const float troll = 319.876953125f;
	for (float speed : {311.0f, 319.0f, 320.0f, 327.0f, 407.0f}) {
		CHECK(!anim::moveClipRuns(speed, troll, troll, false));
		CHECK(anim::moveClipRuns(speed, troll, troll, true));
	}
	// A hero (1.45 / 4.36 m/s) still shows the gait its speed is nearer, whatever the order asked (GitHub #240).
	CHECK(!anim::moveClipRuns(200.0f, 145.4f, 436.2f, true));
	CHECK(anim::moveClipRuns(400.0f, 145.4f, 436.2f, false));
	// A run slower than the walk has no midpoint either.
	CHECK(!anim::moveClipRuns(300.0f, 300.0f, 250.0f, false) && anim::moveClipRuns(240.0f, 300.0f, 250.0f, true));
}
