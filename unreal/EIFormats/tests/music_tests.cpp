// Music (game/music_system.gd MusicSystem) against a fake stream deck.
#include "../EIFormats_music.h"
#include "../EIFormats_musicfeed.h"
#include "ei_test.h"

#include <string>
#include <vector>

using namespace ei;

namespace {
struct FakeDeck : music::Deck {
	std::string track;
	bool on = false;
	int64_t at = 0;
	float volume = 1.0f;
	int starts = 0, seeks = 0;
	std::vector<std::string> missing;
	bool playing() const override { return on; }
	int64_t position() const override { return at; }
	bool start(const std::string& t, float& rate) override {
		for (const std::string& m : missing)
			if (m == t) return false;
		track = t;
		on = true;
		at = 0;
		rate = 44100.0f;
		++starts;
		return true;
	}
	void stop() override {
		on = false;
		track.clear();
	}
	void seekStart() override {
		at = 0;
		++seeks;
	}
	void seek(int64_t s) override { at = s; ++jumps; }
	int jumps = 0;
	void setVolume(float v) override { volume = v; }
};

reg::Value list(std::initializer_list<const char*> s) {
	reg::Value v;
	v.list = true;
	for (const char* x : s) v.strings.push_back(x);
	return v;
}
reg::Value num(double n) {
	reg::Value v;
	v.numbers.push_back(n);
	return v;
}

struct Rig {
	FakeDeck deck;
	music::System m;
	int roll = 0;
	Rig() {
		m.deck = &deck;
		m.table["Gipat"]["CalmOpen"] = list({"calm1", "calm2"});
		m.table["Gipat"]["CalmDungeon"] = list({"cave"});
		m.table["Gipat"]["Combat"] = list({"battle"});
		m.table["Gipat"]["Briefing"] = list({"briefing"});
		reg::Value marks;
		marks.list = true;
		marks.numbers = {30000, 10000};  // sorted on load
		m.streams["calm1.mp3"]["Markers1"] = marks;
		m.streams["BATTLE.MP3"]["Markers2"] = num(50000);
		m.random = [this] { return roll; };
		m.exists = [](const std::string& t) { return t != "nothing"; };
	}
};
}  // namespace

EI_TEST_CASE(testMusicTables, "music tables and mp3 rate") {
	Rig r;
	CHECK((music::tracks(r.m.table, "GIPAT", "CalmOpen") == std::vector<std::string>{"calm1", "calm2"}));
	CHECK(music::tracks(r.m.table, "ingos", "CalmOpen").empty() && music::tracks(r.m.table, "gipat", "Nope").empty());
	const music::Markers c = music::markers(r.m.streams, "Calm1");
	CHECK((c.points == std::vector<int64_t>{10000, 30000}) && c.loop == -1);
	CHECK(music::markers(r.m.streams, "battle").loop == 50000 && music::markers(r.m.streams, "x").points.empty());
	// MPEG-1 44.1 kHz, MPEG-2 24 kHz (48 / 2), MPEG-2.5 8 kHz (32 / 4), after a 4-byte ID3 body.
	CHECK(music::mp3Rate(Bytes{0, 0xff, 0xfb, 0x90, 0x00, 0}) == 44100.0f);
	CHECK(music::mp3Rate(Bytes{0xff, 0xf3, 0x84, 0x00, 0}) == 24000.0f && music::mp3Rate(Bytes{0xff, 0xe3, 0x88, 0x00, 0}) == 8000.0f);
	CHECK(music::mp3Rate(Bytes{'I', 'D', '3', 3, 0, 0, 0, 0, 0, 4, 0xff, 0xfb, 0, 0, 0xff, 0xf3, 0x84, 0, 0}) == 24000.0f);
	CHECK(music::mp3Rate(Bytes{1, 2, 3}) == 44100.0f);
}

EI_TEST_CASE(testMusicZone, "zone music rules") {
	Rig r;
	music::System& m = r.m;
	m.setZone("gipat", false);
	m.tick(0, 1000);  // held until world tick 90
	CHECK(m.current().empty() && r.deck.starts == 0);
	m.hold = false;
	// The first calm track starts at once (next calm 1), then silence at its end.
	r.roll = 1;
	m.tick(0, 2000);
	CHECK(m.current() == "calm2" && r.deck.starts == 1 && m.hasPending() && m.pending().empty());
	m.onEnd();
	CHECK(m.current().empty() && !r.deck.on);
	// The next one waits 120..180 s.
	r.roll = 0;
	m.tick(0, 3000);
	CHECK(m.current().empty());
	m.tick(0, 3000 + 119999);
	CHECK(m.current().empty());
	m.tick(0, 3000 + 120000);
	CHECK(m.current() == "calm1");
	// Combat: the combat track at the next Markers1 point of calm1.
	r.deck.at = 12000;
	m.tick(2, 130000);
	CHECK(m.combat && m.current() == "calm1" && m.pending() == "battle");
	m.process(0.016f);
	CHECK(m.current() == "calm1");  // 12000 < 30000
	r.deck.at = 30000;
	m.process(0.016f);
	CHECK(m.current() == "battle" && r.deck.track == "battle");
	// Markers2: battle loops back to 0 at 50000.
	r.deck.at = 50000;
	m.process(0.016f);
	CHECK(r.deck.seeks == 1 && r.deck.at == 0 && m.current() == "battle");
	// Combat ends: fade out over 96 steps of 100 ms, then silence.
	m.tick(0, 140000);
	CHECK(!m.combat && m.fading() && m.pending().empty());
	for (int i = 0; i < 95; ++i) m.process(0.1f);
	CHECK(m.current() == "battle" && r.deck.volume < 0.05f && r.deck.volume > 0.0f);
	m.process(0.1f);
	m.process(0.1f);
	CHECK(m.current().empty() && !r.deck.on && m.fade() == 1.0f);
	// Combat again while fading: the same track turns the fade back into a fade-in.
	m.tick(2, 150000);
	CHECK(m.current() == "battle");
	m.tick(0, 150100);
	CHECK(m.fading());
	m.tick(2, 150200);
	m.process(0.1f);
	CHECK(m.current() == "battle" && m.fade() > r.deck.volume - 1e-6f);
}

EI_TEST_CASE(testMusicTravelMap, "the global map silences the music; staying restarts the zone rules") {
	// AUD-5f52e94: a calm track plays, the map opens.
	Rig r;
	music::System& m = r.m;
	m.setZone("gipat", false);
	m.hold = false;
	m.tick(0, 1000);
	CHECK(r.deck.on && m.mode == music::Mode::Zone);
	CHECK(!m.travelMap(true) && m.onMap() && !r.deck.on && m.mode == music::Mode::None);
	CHECK(!m.travelMap(true));  // every frame while open: nothing new
	m.tick(2, 2000);            // combat over the map changes nothing
	CHECK(!r.deck.on && m.current().empty());
	// The camp over the map plays the Constructor music; closing it returns to the map's silence.
	m.table["Gipat"]["Constructor"] = list({"shop"});
	m.setConstructor();
	CHECK(r.deck.track == "shop");
	m.backToZone();
	CHECK(!r.deck.on && m.mode == music::Mode::None);
	// "Stay here": the caller sets the zone up again, and backToZone works as before.
	CHECK(m.travelMap(false) && !m.onMap());
	CHECK(!m.travelMap(false));
	m.setZone("gipat", false);
	m.hold = false;
	m.tick(0, 3000);
	CHECK(r.deck.on && m.mode == music::Mode::Zone);
}

EI_TEST_CASE(testMusicRequests, "stream requests") {
	Rig r;
	music::System& m = r.m;
	m.setZone("gipat", true);
	m.hold = false;
	m.tick(0, 10);
	CHECK(m.current() == "cave");  // a dungeon plays CalmDungeon
	// A track without Markers1: "at the marker" becomes "at the end".
	m.request("battle", music::AT_MARKER);
	r.deck.at = 999999;
	m.process(0.016f);
	CHECK(m.current() == "cave");
	m.onEnd();
	CHECK(m.current() == "battle");
	// Past the last marker: the first one, after the track restarts.
	m.request("calm1", music::NOW);
	r.deck.at = 35000;
	m.request("battle", music::AT_MARKER);
	m.process(0.016f);
	CHECK(m.current() == "calm1");  // wrap: 10000 is next time round
	m.onEnd();  // the track restarts from 0
	r.deck.at = 10000;
	m.process(0.016f);
	CHECK(m.current() == "battle");
	// A missing file is silence; script PlayMusic only in the zone mode.
	r.deck.missing = {"calm2"};
	m.request("calm2", music::NOW);
	CHECK(m.current().empty() && !r.deck.on);
	m.playForced("nothing");
	CHECK(m.current().empty());
	m.playForced("calm1");
	CHECK(m.current() == "calm1");
	m.tick(2, 20);  // a forced track is not interrupted by combat
	CHECK(m.current() == "calm1" && m.hasPending());  // still followed by silence
	// AUD-5c5594f: the forced track while it plays is what a late co-op joiner is sent, at the host's position;
	// the joiner's own system starts it there.
	CHECK(m.forcedPlaying() == "calm1");
	r.deck.at = 5000;
	m.playForced("calm1", 5000);
	CHECK(m.current() == "calm1" && r.deck.at == 5000 && m.forcedPlaying() == "calm1");
	const int jumpsBefore = r.deck.jumps;
	m.playForced("calm1");
	CHECK(r.deck.jumps == jumpsBefore);  // an ordinary PlayMusic does not seek
	r.deck.on = false;  // the track ended: a joiner after the cue gets its own zone rules
	CHECK(m.forcedPlaying().empty());
	r.deck.on = true;
	m.setBriefing();
	CHECK(m.mode == music::Mode::Briefing && m.current() == "briefing");
	m.playForced("calm1");
	CHECK(m.current() == "briefing");
	m.setNone();
	CHECK(m.current().empty() && !r.deck.on && m.mode == music::Mode::None);
	// AUD-581ab0d: a PlayMusic before the zone mode is kept and plays when the zone music starts.
	m.playForced("calm1");
	CHECK(m.current().empty());
	m.setZone("gipat", false);
	CHECK(m.current() == "calm1" && m.hasPending());
	m.setNone();
	m.setZone("gipat", false);  // played once only
	CHECK(m.current().empty());
	m.setNone();
	// A conversation fades the music out and back in.
	m.setZone("gipat", false);
	m.hold = false;
	m.tick(0, 30);
	m.fadeOut();
	m.process(0.5f);
	CHECK(m.fade() < 1.0f && !m.current().empty());
	m.fadeIn();
	for (int i = 0; i < 10; ++i) m.process(0.1f);
	CHECK(m.fade() == 1.0f && !m.fading());
}

EI_TEST_CASE(testMusicZoneMode, "zone music mode at load") {
	daylight::Zone z;
	z.id = "bz2g";
	z.allod = "Ingos";
	z.type = "brief";
	music::ZoneMusic m = music::zoneMusic(z);
	CHECK(m.allod == "ingos" && m.briefing && !m.dungeon);
	z.type = "game";
	z.sky = "cave";
	z.allod.clear();
	m = music::zoneMusic(z);
	CHECK(m.allod == "gipat" && !m.briefing && m.dungeon);
	z.id = "zx";
	z.mpr = "GZ20G";
	z.allod = "gipat";
	CHECK(music::zoneMusic(z).allod == "final");
}

// AUD-429492c: a callback that read the cursor before a rewind must not publish its old place after it.
EI_TEST_CASE(testMusicFeedRewind, "music feed keeps a rewind posted during a callback") {
	music::FeedCursor c;
	const int64_t total = 100000;
	auto first = c.take(8192, total);
	CHECK(first.at == 0 && first.frames == 8192);
	c.fed(first);
	auto inFlight = c.take(4096, total);  // the callback has read frame 8192 ...
	CHECK(inFlight.at == 8192);
	c.seek(0, total);                     // ... the game thread rewinds at the loop marker ...
	CHECK(c.fedFrames() == 0);            // the deck reports the rewind at once
	c.fed(inFlight);                      // ... and the callback publishes its block (12288 before the fix)
	CHECK(c.fedFrames() == 0 && c.seekPending());
	auto next = c.take(4096, total);
	CHECK(next.at == 0 && next.frames == 4096 && !c.seekPending());
	c.fed(next);
	CHECK(c.fedFrames() == 4096);
	// A seek is clamped to the track; at the end the block is empty (the deck hears Ended).
	c.seek(total + 50, total);
	auto end = c.take(4096, total);
	CHECK(end.at == total && end.frames == 0);
	c.seek(-5, total);
	CHECK(c.take(10, total).at == 0);
	// A short tail gives only what is left.
	c.seek(total - 3, total);
	CHECK(c.take(4096, total).frames == 3);
}
