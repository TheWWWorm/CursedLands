// Sound data (ei/ei_audio.gd) and the acknowledgement voices (ei/acks.gd).
#include "../EIFormats_audio.h"
#include "../EIFormats_audio_sectors.h"
#include "../EIFormats_mp3.h"
#include "ei_test.h"

#include <cstring>
#include <string>

using namespace ei;

namespace {
void put16(Bytes& b, uint16_t v) { b.push_back(uint8_t(v)); b.push_back(uint8_t(v >> 8)); }
void put32(Bytes& b, uint32_t v) { for (int k = 0; k < 4; ++k) b.push_back(uint8_t(v >> (8 * k))); }

Bytes wav(int fmt, int channels, int rate, int align, int bits, const Bytes& data) {
	Bytes b;
	for (char c : std::string("RIFF")) b.push_back(uint8_t(c));
	put32(b, uint32_t(36 + data.size()));
	for (char c : std::string("WAVEfmt ")) b.push_back(uint8_t(c));
	put32(b, 16);
	put16(b, uint16_t(fmt));
	put16(b, uint16_t(channels));
	put32(b, uint32_t(rate));
	put32(b, uint32_t(rate * channels * bits / 8));
	put16(b, uint16_t(align));
	put16(b, uint16_t(bits));
	for (char c : std::string("data")) b.push_back(uint8_t(c));
	put32(b, uint32_t(data.size()));
	b.insert(b.end(), data.begin(), data.end());
	return b;
}

// An EIDatabase node: id, then the length x 2 (a byte, or odd: a u32).
Bytes dbNode(int id, const Bytes& body) {
	Bytes b{uint8_t(id)};
	if (body.size() < 64) {
		b.push_back(uint8_t(body.size() * 2));
	} else {
		put32(b, uint32_t(body.size() * 2 + 1));
	}
	b.insert(b.end(), body.begin(), body.end());
	return b;
}
Bytes cat(std::initializer_list<Bytes> parts) {
	Bytes b;
	for (const Bytes& p : parts) b.insert(b.end(), p.begin(), p.end());
	return b;
}
Bytes cstr(const char* s) { return Bytes(s, s + std::strlen(s) + 1); }
Bytes num(uint32_t v) { Bytes b; put32(b, v); return b; }
Bytes line(const char* path, int chance, const char* sub) {
	return dbNode(0, cat({dbNode(1, cstr(path)), dbNode(2, num(uint32_t(chance))), dbNode(3, cstr(sub))}));
}

// A res archive of empty files with these names.
Bytes sfxRes(const std::vector<std::string>& names) {
	Bytes b;
	put32(b, ResArchive::MAGIC);
	put32(b, uint32_t(names.size()));
	put32(b, 16);
	put32(b, 0);
	std::string all;
	for (const std::string& n : names) {
		put32(b, 0);
		put32(b, 0);
		put32(b, 16);
		put32(b, 0);
		put16(b, uint16_t(n.size()));
		put32(b, uint32_t(all.size()));
		all += n;
	}
	b.insert(b.end(), all.begin(), all.end());
	const uint32_t len = uint32_t(all.size());
	std::memcpy(&b[12], &len, 4);
	return b;
}
}  // namespace

EI_TEST_CASE(testPcmPlayback, "a one-shot ends with its samples, a loop wraps") {
	const int16_t s[3] = {16384, -32768, 0};
	float out[5] = {};
	int64_t at = 0;
	CHECK(audio::renderPcm(s, 3, false, at, out, 2) == 2 && near(out[0], 0.5f) && near(out[1], -1.0f) && at == 2);
	CHECK(!audio::pcmFinished(3, false, at));
	CHECK(audio::renderPcm(s, 3, false, at, out, 5) == 5 && near(out[0], 0.0f) && near(out[4], 0.0f) && at == 3);
	CHECK(audio::pcmFinished(3, false, at));
	int64_t loop = 2;
	CHECK(audio::renderPcm(s, 3, true, loop, out, 3) == 3 && near(out[0], 0.0f) && near(out[1], 0.5f) && near(out[2], -1.0f) && loop == 2);
	CHECK(!audio::pcmFinished(3, true, loop) && audio::pcmFinished(0, true, 0));
}

EI_TEST_CASE(testWavPcm, "wav pcm 8 and 16 bit") {
	const audio::Pcm p16 = audio::decodeWav(wav(1, 1, 22050, 2, 16, Bytes{0x34, 0x12, 0xff, 0xff}));
	CHECK(p16.valid() && p16.rate == 22050 && p16.channels == 1 && p16.samples.size() == 2);
	CHECK(p16.samples[0] == 0x1234 && p16.samples[1] == -1);
	const audio::Pcm p8 = audio::decodeWav(wav(1, 2, 11025, 2, 8, Bytes{128, 255, 0, 128}));
	CHECK(p8.channels == 2 && p8.samples.size() == 4 && p8.samples[0] == 0 && p8.samples[1] == 127 * 256 && p8.samples[2] == -128 * 256);
	CHECK(near(p8.seconds(), 2.0f / 11025.0f, 1e-7f));
	CHECK(!audio::decodeWav(wav(85, 1, 22050, 1, 0, Bytes{1, 2, 3, 4})).valid());  // MP3 in WAV: not sfx.res
	CHECK(!audio::decodeWav(Bytes(10, 0)).valid());
}

EI_TEST_CASE(testWavIma, "wav ima adpcm") {
	// Mono block: header predictor 0, index 0, then 0x87: nibble 7 (+11,
	// index 8), nibble 8 (-2 at step 16, index 7).
	const Bytes mono{0, 0, 0, 0, 0x87};
	const audio::Pcm m = audio::decodeWav(wav(17, 1, 22050, 5, 4, mono));
	CHECK(m.valid() && m.samples.size() == 3 && m.samples[0] == 0 && m.samples[1] == 11 && m.samples[2] == 9);
	// Two blocks: the second restarts from its own header (predictor 100).
	const Bytes two{0, 0, 0, 0, 0x87, 100, 0, 0, 0, 0x00};
	const auto s = audio::imaDecode(two.data(), two.size(), 5, 1);
	CHECK(s.size() == 6 && s[3] == 100 && s[4] == 100 && s[5] == 100);
	// Stereo: 4 header bytes per channel, then 4 bytes per channel in turn,
	// interleaved on output (L R L R ...).
	Bytes st{0, 0, 0, 0, 0x10, 0, 0, 0};
	st.insert(st.end(), {0x07, 0, 0, 0, 0, 0, 0, 0});
	const auto ss = audio::imaDecode(st.data(), st.size(), 16, 2);
	CHECK(ss.size() == 2 + 16 && ss[0] == 0 && ss[1] == 16 && ss[2] == 11 && ss[3] == 16 && ss[4] == 13);
	CHECK(audio::imaDecode(st.data(), st.size(), 4, 2).empty());  // align too small
}

EI_TEST_CASE(testAcksTable, "acks table and pick") {
	// Section 1 (hero acks): "Human Hero" with move (field 11) and the defence
	// line (field 39); a second record of the same name is ignored.
	const Bytes hero = dbNode(0, cat({dbNode(1, cstr("Human Hero")),
		dbNode(11, cat({line("zak\\move1.wav", 100, "Go"), line("zak\\move2.wav", 30, "Going")})),
		dbNode(39, line("zak\\defence.wav", 100, "\xc7\xe0\xf9\xe8\xf2\xe0"))}));
	const Bytes dup = dbNode(0, cat({dbNode(1, cstr("HUMAN HERO")), dbNode(11, line("other.wav", 100, "x"))}));
	const Bytes db = dbNode(0, dbNode(1, cat({hero, dup})));
	const acks::Table t = acks::parse(db);
	CHECK(!t.empty());
	const auto* move = acks::lines(t, {"Nobody", "human hero"}, acks::MOVE);
	CHECK(move && move->size() == 2 && (*move)[0].wav == "zak\\move1.wav" && (*move)[1].chance == 30);
	const auto* def = acks::lines(t, {"Human Hero"}, acks::ATTACKED_IN_DEFENCE);
	CHECK(def && def->size() == 1 && (*def)[0].text == "\xd0\x97\xd0\xb0\xd1\x89\xd0\xb8\xd1\x82\xd0\xb0");  // cp1251 -> UTF-8
	CHECK(!acks::lines(t, {"Human Hero"}, acks::WAIT_FOLLOW) && !acks::lines(t, {"Human Hero"}, 0x16));
	// pick: a roll of 50 leaves only the 100 % line; 10 both.
	CHECK(acks::pick(*move, 50, 1)->wav == "zak\\move1.wav" && acks::pick(*move, 10, 1)->wav == "zak\\move2.wav");
	CHECK(!acks::pick(std::vector<acks::Line>{}, 0, 0));
	// A named unit not standing answers with the yes / no lines.
	CHECK(acks::quietCode(acks::MOVE, true, false) == acks::SHOP_YES && acks::quietCode(acks::NO_PATH, true, false) == acks::SHOP_NO);
	CHECK(acks::quietCode(acks::MOVE, true, true) == acks::MOVE && acks::quietCode(acks::MOVE, false, false) == acks::MOVE);
	CHECK(acks::quietCode(acks::ATTACKED_IN_DEFENCE, true, false) == acks::ATTACKED_IN_DEFENCE);
	// CL-373: the one ack line rule both seats use; any player unit is named, a scripted NPC by its id.
	CHECK(acks::ackSaid(acks::MOVE, 0, true, false) == acks::SHOP_YES && acks::ackSaid(acks::MOVE, 0, false, false) == acks::MOVE);
	CHECK(acks::ackSaid(acks::MOVE, 1000000005, false, false) == acks::SHOP_YES && acks::ackSaid(acks::MOVE, 0, true, true) == acks::MOVE);
	// The NPC reactions are section 2, fields 10..14; the chatter roll.
	CHECK(acks::codeField(acks::NPC_AGGRESSION) == std::make_pair(2, 10) && acks::codeField(acks::NPC_IN_AGGRESSION) == std::make_pair(2, 14));
	CHECK(acks::codeField(acks::NPC_KILL) == std::make_pair(2, 12) && acks::codeField(0x16) == std::make_pair(0, 0));
	CHECK(acks::chatterRoll(1) && acks::chatterRoll(1002) && !acks::chatterRoll(0) && !acks::chatterRoll(1001));
	// ACC-9bf084d: guard, patrol and sentry say the rest line; any fight the aggression line; follow and the
	// models with no calm motivation say nothing (before: every calm NPC said the rest line).
	for (int model : {1, 2, 3, 5}) CHECK(acks::chatterAck(model, false) == acks::NPC_REST);
	for (int model : {0, 4, 6}) CHECK(acks::chatterAck(model, false) == 0);
	for (int model : {0, 1, 2, 3, 4, 5, 6}) CHECK(acks::chatterAck(model, true) == acks::NPC_IN_AGGRESSION);
	const Bytes wolf = dbNode(0, cat({dbNode(1, cstr("Wolf")), dbNode(10, line("animals\\wolf\\howl.wav", 100, ""))}));
	const acks::Table npc = acks::parse(dbNode(0, dbNode(2, wolf)));
	CHECK(acks::lines(npc, {"wolf"}, acks::NPC_AGGRESSION) && !acks::lines(npc, {"wolf"}, acks::MOVE));
}

EI_TEST_CASE(testUnitSounds, "unit sounds from adb records") {
	using namespace unitsound;
	CHECK(sounding(WALK) && sounding(HIT) && sounding(SPECIAL) && !sounding(0) && !sounding(3) && !sounding(9));
	// Steps (frame + 1): frames 4 and 12; a 1 ends the list.
	const std::array<int32_t, 4> steps{5, 13, 1, 30};
	CHECK(stepSounds(steps, 3.5f, 4.0f) && !stepSounds(steps, 4.0f, 4.5f) && stepSounds(steps, 11.0f, 12.5f));
	CHECK(!stepSounds(steps, 20.0f, 29.5f));  // after the end marker
	CHECK(!stepSounds({0, 0, 0, 0}, 0.0f, 10.0f));  // no steps: f = -1 is never crossed
	// AUD-a9542e1: Silence holds the crossed step back; the clip runs on, so the step crossed under it never comes
	// later and the next one after the effect is heard.
	CHECK(stepHeard(steps, 3.5f, 4.0f, false) && !stepHeard(steps, 3.5f, 4.0f, true));
	CHECK(!stepHeard(steps, 4.0f, 11.0f, false) && stepHeard(steps, 11.0f, 12.5f, false));
	// The voice frame: prev <= f < cur; 0 is none.
	CHECK(voiceFrame(6, 6.0f, 6.5f) && !voiceFrame(6, 5.0f, 6.0f) && !voiceFrame(0, 0.0f, 3.0f));
	// CL-150: the Horror's idle (25 frames at 55 ms, its laugh on frame 1) with 2.1 s laughs, 11 s at 60 fps: a laugh
	// starts every other loop (0, 2.75, 5.5, 8.25 s) and none starts over the last one.
	{
		double until = 0.0, lastStart = -10.0, shortestGap = 100.0;
		int laughs = 0;
		float frame = 0.0f;
		for (int tick = 0; tick < 660; ++tick) {
			const double now = tick / 60.0;
			const float prev = frame;
			frame += (1.0f / 60.0f) / 0.055f;
			float cur = frame;
			if (frame >= 25.0f) { frame -= 25.0f; cur = frame; }
			const bool crossed = cur >= prev ? voiceFrame(1, prev, cur) : voiceFrame(1, prev, 25.0f) || voiceFrame(1, 0.0f, cur);
			if (!crossed || voiceWaits(now, until)) continue;
			++laughs;
			shortestGap = std::min(shortestGap, now - lastStart);
			lastStart = now;
			until = now + 2.1;
		}
		CHECK(laughs == 4);
		CHECK(shortestGap > 2.1 && shortestGap < 2.9);
		CHECK(voiceWaits(1.0, 2.1) && !voiceWaits(2.1, 2.1));
	}
	CHECK(soundCount({3, 1, 0, 4}) == 2 && soundCount({0, 2, 0, 0}) == 0 && soundCount({1, 2, 3, 4}) == 4);
	CHECK(voicePath(IDLE, 0, "monsters", 2, false) == "monsters" "\x5c" "idle" "\x5c" "2.wav");
	CHECK(voicePath(ATTACK, 0, "m", 3, false) == "m" "\x5c" "attack" "\x5c" "3.wav");
	CHECK(voicePath(ATTACK, 0, "m", 3, true) == "weapons" "\x5c" "3.wav");
	CHECK(voicePath(DEATH, 0, "m", 1, false) == "m" "\x5c" "death" "\x5c" "1.wav" && voicePath(HIT, 0, "m", 4, true) == "m" "\x5c" "hit" "\x5c" "4.wav");
	CHECK(voicePath(SPECIAL, 0x14u << 22, "m", 1, false).find("steal.wav") != std::string::npos);
	CHECK(voicePath(SPECIAL, 0x35u << 22, "m", 1, false).find("loot.wav") != std::string::npos);
	CHECK(voicePath(SPECIAL, 0x01u << 22, "m", 1, false).empty() && voicePath(WALK, 0, "m", 1, false).empty());
	// Step files: grass (0) has 3, sand (1) 0, stone (2) 2.
	const std::vector<std::string> paths{"steps" "\x5c" "grass", "steps" "\x5c" "sand", "steps" "\x5c" "stone"};
	auto count = [](const std::string& p) { return p.find("grass") != std::string::npos ? 3 : p.find("stone") != std::string::npos ? 2 : 0; };
	CHECK(stepPath(paths, 0, false, false, count, 4) == "steps" "\x5c" "grass" "\x5c" "2.wav");
	CHECK(stepPath(paths, 0, true, false, count, 4) == "steps" "\x5c" "stone" "\x5c" "1.wav");  // a bridge: stone
	CHECK(stepPath(paths, 1, true, false, count, 4).empty());  // the ground's own folder is empty: nothing
	CHECK(stepPath(paths, 0, false, true, count, 7) == "steps" "\x5c" "human" "\x5c" "crawl" "\x5c" "2.wav");
	CHECK(stepPath(paths, 9, false, false, count, 0).empty());
	// Crawling in water (6) or swamp (14) steps normally.
	std::vector<std::string> wet(15, "steps" "\x5c" "grass");
	CHECK(stepPath(wet, 6, false, true, count, 0) == "steps" "\x5c" "grass" "\x5c" "1.wav" && stepPath(wet, 14, false, true, count, 1) == "steps" "\x5c" "grass" "\x5c" "2.wav");
	// Volume: 100 within 8 m, linear to 0 at 40, silent beyond.
	CHECK(volume(0.0f) == 100 && volume(8.0f) == 100 && volume(24.0f) == 50 && volume(40.0f) == 0 && volume(40.5f) == 0);
	CHECK(volume(16.0f) == 75 && volume(39.0f) == 3);
	// The step folder's WAVs directly under it.
	const auto sfx = ResArchive::fromBytes(sfxRes({"Steps" "\x5c" "Grass" "\x5c" "1.wav", "steps" "\x5c" "grass" "\x5c" "2.wav",
		"steps" "\x5c" "grass" "\x5c" "deep" "\x5c" "1.wav", "steps" "\x5c" "grassy" "\x5c" "1.wav"}));
	CHECK(sfx && audio::dirCount(*sfx, "steps" "\x5c" "grass") == 2 && audio::dirCount(*sfx, "STEPS/GRASS/") == 2);
	CHECK(sfx && audio::dirCount(*sfx, "steps" "\x5c" "sand") == 0 && audio::dirCount(*sfx, "") == 0);
	// GH-308: a mod's added step files are more variants; a replaced one is not counted twice, a deeper one not at all.
	auto modded = ResArchive::fromBytes(sfxRes({"Steps" "\x5c" "Grass" "\x5c" "1.wav", "steps" "\x5c" "grass" "\x5c" "2.wav",
		"steps" "\x5c" "grass" "\x5c" "deep" "\x5c" "1.wav", "steps" "\x5c" "grassy" "\x5c" "1.wav"}));
	CHECK(sfx && modded);
	if (sfx && modded) {
		modded->overrides = std::make_shared<std::map<std::string, std::string>>(std::map<std::string, std::string>{
			{"steps/grass/3.wav", "m/3.wav"}, {"steps/grass/1.wav", "m/1.wav"}, {"steps/grass/deep/2.wav", "m/d2.wav"},
			{"steps/sand/1.wav", "m/s1.wav"}});
		CHECK(audio::dirCount(*modded, "steps" "\x5c" "grass") == 3);
		CHECK(audio::dirCount(*modded, "steps/sand") == 1);
		CHECK(audio::dirCount(*sfx, "steps" "\x5c" "grass") == 2);  // the game's own archive is unchanged
	}
}

EI_TEST_CASE(testAmbient, "ground ambience vote") {
	using namespace ambient;
	CHECK(setName("Ingos", false) == "Ingos" && setName("SUSLANGER", false) == "Suslanger" && setName("", false) == "Gipat");
	CHECK(setName("ingos", true) == "Dungeon");
	CHECK(daytime(6.0f) == "day" && daytime(18.0f) == "day" && daytime(3.0f) == "morning" && daytime(2.0f) == "night");
	CHECK(daytime(20.0f) == "evening" && daytime(23.0f) == "night" && daytime(-1.0f) == "night" && daytime(30.0f) == "day");
	// Sector counts: a 2 x 1 sector map, sector 0 all grass (0), sector 1
	// half water land (6) under a liquid layer of type 6 on 64 cells.
	Terrain t;
	t.sectorsX = 2;
	t.sectorsY = 1;
	t.ground.assign(64 * 32, 0);
	t.liquidGround.assign(64 * 32, 255);
	for (int y = 0; y < 32; ++y)
		for (int x = 32; x < 64; ++x) t.ground[size_t(y * 64 + x)] = uint8_t(x < 48 ? 6 : 2);
	for (int i = 0; i < 64; ++i) t.liquidGround[size_t(i / 8 * 64 + 32 + i % 8)] = 6;
	const auto c0 = sectorCounts(t, 0, 0), c1 = sectorCounts(t, 1, 0);
	CHECK(c0.size() == 16 && near(c0[0], 256.0f) && near(c0[6], 0.0f));
	CHECK(c1.size() == 16 && near(c1[6], 128.0f + 16.0f) && near(c1[2], 128.0f));
	CHECK(sectorCounts(t, 2, 0).empty() && sectorCounts(t, -1, 0).empty() && sectorCounts(t, 0, 1).empty());
	// The vote at (16, 16): sector 0 under the listener (grass, volume 100 x
	// (2304 - 0) / 2304), sector 1 water (weight 3: 144 x 3 > 128) 32 m east.
	auto counts = [&](int sx, int sy) { return sectorCounts(t, sx, sy); };
	const Vote v = vote(16.0f, 16.0f, 2.0f, counts, [](float, float) { return 0.0f; });
	CHECK(v.cells.size() == 9 && v.cells[4].type == 0 && v.cells[5].type == 6 && v.cells[0].type == -1);
	CHECK(near(v.cells[4].vol, 100.0f) && near(v.cells[5].vol, 55.5556f, 1e-3f) && near(v.cells[4].rel.z, -2.0f));
	// The water sector's centre is 32 m east: (2304 - 1024) / 2304.
	CHECK(v.top.size() == 2 && v.top[0].type == 0 && v.top[0].vol == 100 && v.top[1].type == 6 && v.top[1].vol == 56);
	CHECK(v.top[1].dir.x > 0.0f && near(v.top[1].dir.y, 0.0f));
	const Vote w = vote(40.0f, 16.0f, 0.0f, counts, [](float, float) { return 0.0f; });  // 8 m into sector 1
	CHECK(w.top.size() == 2 && w.top[0].type == 6 && w.top[1].type == 0);
	CHECK(w.top[0].vol == 97 && w.top[1].vol == 75);  // (2304-64)/2304 and (2304-576)/2304
	// Pan: straight ahead 0; full right -100 (the original's sign); behind folds to the front.
	CHECK(screenPan(0, 1, 0, 1, 1, 0) == 0.0f && screenPan(1, 0, 0, 1, 1, 0) == -100.0f && screenPan(-1, 0, 0, 1, 1, 0) == 100.0f);
	CHECK(screenPan(1, -1, 0, 1, 1, 0) == -50.0f && screenPan(0, 0, 0, 1, 1, 0) == 0.0f);
	CHECK(camFade(10.0f) == 1.0f && near(camFade(50.0f), 0.5f) && camFade(70.0f) == 0.0f);
	CHECK(loopPath("Gipat", 6) == "ambient" "\x5c" "Gipat" "\x5c" "water" "\x5c" "circle.wav");
	CHECK(oneShotPath("Ingos", 0, "night", 3) == "ambient" "\x5c" "Ingos" "\x5c" "Grass" "\x5c" "night" "\x5c" "3.wav");
	// Random sources: none beyond the outer radius, none before the minimum,
	// always after the maximum; between, 1 in (max - min) / 100 checks.
	CHECK(!randomSourceDue(16.0f, 10.0f, 15.0f, 1500, 3000, 99999, 0));
	CHECK(!randomSourceDue(5.0f, 10.0f, 15.0f, 1500, 3000, 1400, 0) && randomSourceDue(5.0f, 10.0f, 15.0f, 1500, 3000, 3000, 7));
	CHECK(randomSourceDue(5.0f, 10.0f, 15.0f, 1500, 3000, 2000, 30) && !randomSourceDue(5.0f, 10.0f, 15.0f, 1500, 3000, 2000, 31));
	// 12.5 m: between the radii the intervals double ((15 - 10) / (15 - 12.5)).
	CHECK(!randomSourceDue(12.5f, 10.0f, 15.0f, 1500, 3000, 2900, 0) && randomSourceDue(12.5f, 10.0f, 15.0f, 1500, 3000, 6000, 1));
	CHECK(TYPES[6].weight == 3.0f && TYPES[8].name[0] == 0 && TYPES[14].chance == 7);
}

EI_TEST_CASE(testBoredLines, "bored lines") {
	// The context: run outdoors in Ingos by day; crawl in a Gipat cave at night.
	CHECK(acks::boredContext(3, "Ingos", 12.0f, false) == (0x1u | 0x20u | 0x80u | 0x200u | 0x2000u));
	CHECK(acks::boredContext(0, "gipat", 23.0f, true) == (0x8u | 0x10u | 0x100u | 0x400u | 0x2000u));
	CHECK(acks::boredContext(2, "", 22.0f, false) == (0x2u | 0x100u | 0x200u | 0x2000u));
	// GitHub #233 (0x56d9f0): shown rain 0x800, snow 0x1000, none (or a tornado zone's 3) 0x2000.
	CHECK(acks::boredContext(3, "gipat", 12.0f, false, 1) == (0x1u | 0x10u | 0x80u | 0x200u | 0x800u));
	CHECK(acks::boredContext(3, "ingos", 12.0f, false, 2) == (0x1u | 0x20u | 0x80u | 0x200u | 0x1000u));
	CHECK(acks::boredContext(3, "ingos", 12.0f, false, 0) == acks::boredContext(3, "ingos", 12.0f, false));
	CHECK(acks::boredContext(3, "ingos", 12.0f, false, 3) == (0x1u | 0x20u | 0x80u | 0x200u | 0x2000u));
	// GitHub #249 (0x6d83f0): run, walk and idle clips may speak; the village special idle, attacks and casts not.
	CHECK(acks::boredClipAllowed(0x100000u | 0x1234u));
	CHECK(acks::boredClipAllowed(0x140000u));
	CHECK(acks::boredClipAllowed(0x180000u | 0x38000u));
	CHECK(!acks::boredClipAllowed(0x40000u));
	CHECK(!acks::boredClipAllowed(0x80000u));
	CHECK(!acks::boredClipAllowed(0x1c0000u));
	// The masked pick: every context bit must be in the line's mask.
	std::vector<acks::Line> ls(3);
	ls[0].wav = "day";
	ls[0].mask = 0x1u | 0x20u | 0x80u | 0x200u | 0x2000u | 0x2u;
	ls[1].wav = "night";
	ls[1].mask = 0x1u | 0x20u | 0x100u | 0x200u | 0x2000u;
	ls[2].wav = "rare";
	ls[2].mask = 0xffffu;
	ls[2].chance = 10;
	const uint32_t day = acks::boredContext(3, "ingos", 12.0f, false);
	CHECK(acks::pickMasked(ls, day, 50, 0)->wav == "day" && acks::pickMasked(ls, day, 50, 1)->wav == "day");
	CHECK(acks::pickMasked(ls, day, 5, 1)->wav == "rare");
	CHECK(!acks::pickMasked(ls, acks::boredContext(0, "suslanger", 12.0f, true), 50, 0));
	CHECK(acks::codeField(acks::BORED) == std::make_pair(1, 32));
	// The counter: 500 idle ticks first; a gait or weapon change restarts it;
	// acting resets it; in combat the roll only resets it.
	acks::Bored b;
	for (int i = 0; i < 500; ++i) CHECK(!acks::boredStep(b, 2, "sword", true, 0, 0));
	CHECK(b.counter == 500 && !acks::boredStep(b, 2, "sword", true, 1, 0) && b.counter == 501);
	CHECK(acks::boredStep(b, 2, "sword", true, 1001 * 7, 0) && b.counter == 400);
	CHECK(!acks::boredStep(b, 3, "sword", true, 0, 0) && b.counter == 1);  // gait change
	b.counter = 600;
	CHECK(!acks::boredStep(b, 3, "sword", true, 0, 2) && b.counter == 0);  // combat flag
	b.counter = 600;
	CHECK(!acks::boredStep(b, 3, "", true, 0, 0) && b.counter == 1);       // weapon change
	b.counter = 600;
	CHECK(acks::boredStep(b, 3, "", false, 0, 0) && b.counter == 0);       // said, then acting resets
}

EI_TEST_CASE(testImpactSounds, "weapon impact sounds") {
	CHECK(impact::kind(0) == "slash" && impact::kind(0xd) == "slash" && impact::kind(10) == "pierce" && impact::kind(0xb) == "crash");
	CHECK(impact::kind(9) == "hands1" && impact::kind(0xf) == "hands7" && impact::kind(7).empty() && impact::kind(16).empty());
	CHECK(impact::attackerType(true, 4, 8, 7) == 4 && impact::attackerType(true, -1, 9, 7) == 9 && impact::attackerType(false, 4, 8, 0xc) == 0xc);
	// Armour: a bone cap in slot 0 (the head), iron mail in slot 3 (torso, arms).
	Database db;
	auto row = [](std::initializer_list<Bytes> fields) {
		Bytes r;
		for (const Bytes& f : fields) r.insert(r.end(), f.begin(), f.end());
		return dbNode(0, r);
	};
	const Bytes armors = dbNode(0, cat({row({dbNode(0, cstr("Cap")), dbNode(2, num(0))}), row({dbNode(0, cstr("Mail")), dbNode(2, num(3))})}));
	const Bytes materials = dbNode(0, cat({row({dbNode(0, cstr("Iron")), dbNode(1, cstr("Metal"))}), row({dbNode(0, cstr("Bone")), dbNode(1, cstr("Bone"))})}));
	db.parseFile(dbNode(0, cat({armors, materials})), {{"armors", "SSISIIIFFFFIFIXB     ffBUHH", "name,type,type_id,material_type,unknown,texture1,texture2,price,weight,size,mana,slots,durability,components,shops,deconstructable,absorption,absorption2,apply_wounds,layer_order,unknown2,unknown3"},
		{"materials", "SSSIFFFIFIFfIX", "name,type,code,id,price,weight,mana,slots,durability,skill,damage,resist,unknown,shops"}});
	const auto worn = impact::wornMaterials(db, {"mail.iron@0.5", "CAP.bone", "ring.iron", "mail"});
	CHECK(worn.size() == 2 && worn.at(0) == "Bone" && worn.at(3) == "Metal");
	CHECK(impact::material("Fur", true, worn, 0) == "stone" && impact::material("Fur", true, worn, 1) == "Metal");
	CHECK(impact::material("Fur", true, worn, 4) == "leather" && impact::material("Stone", true, {}, 4) == "stone");
	CHECK(impact::material("Fur", false, worn, 1) == "Fur" && impact::material("", false, {}, 1) == "Leather");
	CHECK(impact::path(0, "Metal") == "weapons" "\x5c" "slash" "\x5c" "Metal" "\x5c" "1.wav" && impact::path(16, "Metal").empty());
}

EI_TEST_CASE(testScenarioLines, "scenario lines, item sounds and blocked orders") {
	// Field 41 (Scenario): lines chosen by their exact id.
	auto idLine = [](const char* path, const char* id) {
		return dbNode(0, cat({dbNode(1, cstr(path)), dbNode(4, cstr(id))}));
	};
	const Bytes hero = dbNode(0, cat({dbNode(1, cstr("Human Hero")), dbNode(41, cat({idLine("r1.wav", "R1"), idLine("s1.wav", "s1")}))}));
	const acks::Table t = acks::parse(dbNode(0, dbNode(1, hero)));
	CHECK(acks::scenarioLine(t, {"human hero"}, "s1") && acks::scenarioLine(t, {"human hero"}, "s1")->wav == "s1.wav");
	CHECK(acks::scenarioLine(t, {"Human Hero"}, "R1")->wav == "r1.wav" && !acks::scenarioLine(t, {"Human Hero"}, "r1"));
	CHECK(!acks::scenarioLine(t, {"Nobody"}, "s1") && acks::codeField(acks::SCENARIO) == std::make_pair(1, 41));
	// Item sounds: crash for a broken piece, timecrash for a critical one.
	CHECK(acks::itemSound(acks::ARMOR_BROKEN) == "weapons" "\x5c" "crash.wav" && acks::itemSound(acks::WEAPON_BROKEN) == acks::itemSound(0x23));
	CHECK(acks::itemSound(acks::ARMOR_CRITICAL) == "weapons" "\x5c" "timecrash.wav" && acks::itemSound(acks::WEAPON_CRITICAL) == acks::itemSound(0x25));
	CHECK(acks::itemSound(acks::MOVE).empty() && acks::codeField(acks::ARMOR_CRITICAL) == std::make_pair(0, 0));
	// The queue: urgent codes wait, say lines wait, say_block lines are dropped.
	CHECK(acks::urgent(0x1d) && acks::urgent(0x26) && acks::urgent(acks::SCENARIO) && !acks::urgent(acks::SCENARIO_BLOCK) && !acks::urgent(acks::MOVE));
	// Blocked units refuse orders but follow; a village still lets them interact.
	CHECK(play::blockRefuses("move", false) && play::blockRefuses("attack", false) && play::blockRefuses("direct_move", false));
	CHECK(!play::blockRefuses("follow", false) && play::blockRefuses("interact", false) && !play::blockRefuses("interact", true));
	CHECK(!play::blockRefuses("talk", false));
}

EI_TEST_CASE(testOrderRefusals, "gait, run, big attack and reach acknowledgements") {
	// set_gait: an open posture says "change position", also when unchanged;
	// a refused run says nothing until the walk; a closed posture "can't".
	CHECK(acks::gaitAck(true, true, 0, 0) == acks::CHANGE_POSITION && acks::gaitAck(true, true, 3, 0) == acks::CHANGE_POSITION);
	CHECK(acks::gaitAck(true, true, 3, 1) == -1 && acks::gaitAck(true, true, 2, 2) == acks::CHANGE_POSITION);
	CHECK(acks::gaitAck(false, false, 0, 0) == acks::CANT_CHANGE_POSITION && acks::gaitAck(false, false, 3, 2) == acks::CANT_CHANGE_POSITION);
	// AUD-8440791: a change only a neighbour cell admits is silent (set_gait checks the own cell, change_posture succeeds).
	CHECK(acks::gaitAck(false, true, 0, 0) == -1 && acks::gaitAck(false, true, 1, 0) == -1);
	// run_refusal: the load first, then the legs; _walk_action's lines.
	CHECK(play::runRefusal(true, true) == 2 && play::runRefusal(false, true) == 1 && play::runRefusal(false, false) == 0);
	CHECK(acks::runRefusalAck(2) == acks::OVERLOAD && acks::runRefusalAck(1) == acks::INJURED && acks::runRefusalAck(0) == -1);
	CHECK(acks::OVERLOAD == 0x14 && acks::INJURED == 0x15 && acks::STEAL_EMPTY == 0x22 && acks::BIG_ATTACK == 0xa);
	CHECK(acks::codeField(acks::OVERLOAD) == std::make_pair(1, 34) && acks::codeField(acks::STEAL_EMPTY) == std::make_pair(1, 42));
	CHECK(acks::codeField(acks::BIG_ATTACK) == std::make_pair(1, 36) && acks::codeField(acks::TOO_HIGH) == std::make_pair(1, 33));
	// BigAttack: more than 5 levels above.
	CHECK(acks::bigAttack(7, 1) && !acks::bigAttack(6, 1) && !acks::bigAttack(1, 7));
	// PAR-7d9c4ba: a level 9 monster is "too strong" for a fresh hero (level 1) and not once the hero has 10000 (level 8).
	CHECK(acks::bigAttack(9, play::unitLevel(271)) && !acks::bigAttack(9, play::unitLevel(10000)));
	CHECK(!acks::bigAttack(9, std::numeric_limits<int>::min()));
	// cannot_reach_high: a flier at 1.5 m or more, unless a bow or crossbow is held.
	CHECK(play::cannotReachHigh(0, 1.5f, -1) && play::cannotReachHigh(0, 3.0f, 1) && !play::cannotReachHigh(0, 1.4f, -1));
	CHECK(!play::cannotReachHigh(0, 3.0f, 5) && !play::cannotReachHigh(0, 3.0f, 6) && !play::cannotReachHigh(3, 3.0f, -1));
	// _retry_group_move: wait 0.2 s at a time while a member is near, for 2 s from the first failure.
	double until = -1.0, at = 0.0;
	CHECK(play::groupMoveRetry(10.0, until, at, true) && near(float(until), 12.0f) && near(float(at), 10.2f));
	CHECK(play::groupMoveRetry(11.9, until, at, true) && near(float(until), 12.0f) && near(float(at), 12.1f));
	CHECK(!play::groupMoveRetry(12.0, until, at, true) && until < 0.0);
	CHECK(!play::groupMoveRetry(13.0, until, at, false) && until < 0.0);
	// ACK_REPLACES.
	CHECK(acks::replaces(acks::CANT_CHANGE_POSITION, acks::CHANGE_POSITION) && acks::replaces(acks::NO_PATH, acks::MOVE));
	CHECK(acks::replaces(acks::SCIENCE_FAILED, acks::STEAL) && acks::replaces(acks::SCIENCE_FAILED, acks::USE_OBJECT));
	CHECK(acks::replaces(0xf, 3) && !acks::replaces(acks::NO_PATH, acks::ATTACK) && !acks::replaces(acks::MOVE, acks::NO_PATH));
	// A crawling named hero refuses quietly (0x28), its gait line is a quiet yes (0x27).
	CHECK(acks::quietCode(acks::CANT_CHANGE_POSITION, true, false) == acks::SHOP_NO && acks::quietCode(acks::CHANGE_POSITION, true, false) == acks::SHOP_YES);
}

EI_TEST_CASE(testRandomSourceOuterMargin, "AUD-324fc65: 0x6b9ad0 silences a random source within 1 mm of the outer radius") {
	using namespace ambient;
	CHECK(!randomSourceDue(20.0f, 10.0f, 20.0f, 1500, 3000, 1.0e9f, 0));
	CHECK(!randomSourceDue(19.9995f, 10.0f, 20.0f, 1500, 3000, 1.0e9f, 0));
	CHECK(!randomSourceDue(19.99f, 10.0f, 20.0f, 1500, 3000, 1.0e9f, 0));  // slowed 1000 times: past 255
	CHECK(randomSourceDue(19.9f, 10.0f, 20.0f, 1500, 3000, 1.0e9f, 0));    // 100 times
	CHECK(!randomSourceDue(19.9f, 10.0f, 20.0f, 1500, 3000, 149000, 0));   // its minimum is 150 s
}

EI_TEST_CASE(testStepsOffTerrain, "AUD-0d7f95e: a unit steps on stone more than 1 cm off the terrain") {
	using namespace ei::unitsound;
	CHECK(stepsOffTerrain(0.08f, 0.0f));   // a low deck (before: within the 15 cm margin, the land's sound)
	CHECK(stepsOffTerrain(12.0f, 3.0f));   // a bridge
	CHECK(!stepsOffTerrain(3.004f, 3.0f)); // the terrain itself
	CHECK(!stepsOffTerrain(3.0f, 3.0f));
}

EI_TEST_CASE(testAmbientSectorCache, "the ambient vote counts each sector once per terrain and votes as before") {
	// AUD-7f154e5: before, every 55 ms vote rescanned the nine sectors' 32 x 32 cells. A path across a 4 x 4 sector
	// map with a lake and sector boundaries gets the same votes from the cache, which counts each sector once.
	using namespace ei::ambient;
	Terrain t;
	t.sectorsX = 4;
	t.sectorsY = 4;
	const int w = 4 * 32;
	t.ground.assign(size_t(w * w), 0);
	t.liquidGround.assign(size_t(w * w), 255);
	for (int y = 0; y < w; ++y)
		for (int x = 0; x < w; ++x) {
			t.ground[size_t(y * w + x)] = uint8_t((x / 20 + y / 27) % 4 == 0 ? 4 : (x * 7 + y * 3) % 5 == 0 ? 2 : 0);
			if ((x - 64) * (x - 64) + (y - 60) * (y - 60) < 400) t.liquidGround[size_t(y * w + x)] = 6;
		}
	SectorCountCache cache;
	int direct = 0;
	const auto ground = [](float x, float y) { return 0.01f * x - 0.02f * y; };
	bool same = true;
	for (int step = 0; step <= 60; ++step) {
		const float x = 4.0f + step * 1.95f, y = 10.0f + step * 1.65f;  // diagonal over the map, through the lake
		const Vote a = vote(x, y, 1.0f, [&](int sx, int sy) { ++direct; return sectorCounts(t, sx, sy); }, ground);
		const Vote b = vote(x, y, 1.0f, [&](int sx, int sy) { return cache(t, sx, sy); }, ground);
		same = same && a.top.size() == b.top.size() && a.cells.size() == b.cells.size();
		for (size_t i = 0; same && i < a.top.size(); ++i)
			same = a.top[i].type == b.top[i].type && a.top[i].vol == b.top[i].vol && a.top[i].dir.x == b.top[i].dir.x && a.top[i].dir.y == b.top[i].dir.y;
		for (size_t i = 0; same && i < a.cells.size(); ++i)
			same = a.cells[i].type == b.cells[i].type && a.cells[i].vol == b.cells[i].vol;
	}
	CHECK(same);
	CHECK(direct == 61 * 9);
	// The 16 sectors and the off-map ones round the edge, each once.
	CHECK(cache.scans > 0 && cache.scans <= 36);
	// Another terrain (a new zone) is counted afresh.
	t.prefix = "zone1";
	Terrain other = t;
	other.ground.assign(size_t(w * w), 2);
	const int before = cache.scans;
	CHECK(cache(other, 1, 1).size() == 16 && near(cache(other, 1, 1)[2], 256.0f) && cache.scans == before + 1);
	// A zone loaded where the last one was freed (same memory, another map) is counted afresh too.
	cache(t, 1, 1);
	const int reused = cache.scans;
	t.prefix = "zone2";
	for (auto& g : t.ground) g = 2;
	CHECK(near(cache(t, 1, 1)[2], 256.0f) && cache.scans == reused + 1);
}

EI_TEST_CASE(testMp3HeaderLength, "an mp3's length from its frame headers, without decoding") {
	// AUD-cabb7c9: a voiced line's length is known at once (every speech.res line gives the decoder's own sample
	// count) while its samples decode on a worker.
	Bytes b = {'I', 'D', '3', 3, 0, 0, 0, 0, 0, 5, 1, 2, 3, 4, 5};  // an ID3v2 tag of 5 bytes
	const auto frame = [&](uint8_t b1, uint8_t b2, uint8_t b3, int bytes) {
		const size_t at = b.size();
		b.resize(at + size_t(bytes), 0);
		b[at] = 0xFF;
		b[at + 1] = b1;
		b[at + 2] = b2;
		b[at + 3] = b3;
	};
	// MPEG-2 layer III, 32 kbps, 22050 Hz, mono: 72 x 32000 / 22050 = 104 bytes, 576 samples.
	frame(0xF3, 0x40, 0xC0, 104);
	b.push_back(0x00);  // a stray byte: passed over
	frame(0xF3, 0x40, 0xC0, 104);
	frame(0xF3, 0x42, 0xC0, 105);  // padded
	ei::mp3::Length l;
	CHECK(ei::mp3::length(b.data(), b.size(), l));
	CHECK(l.frames == 3 && l.samples == 3 * 576 && l.rate == 22050 && l.channels == 1);
	CHECK(near(float(l.seconds()), 1728.0f / 22050.0f));
	// MPEG-1 layer III, 128 kbps, 44100 Hz, stereo: 417 bytes, 1152 samples.
	b.clear();
	frame(0xFB, 0x90, 0x00, 417);
	CHECK(ei::mp3::length(b.data(), b.size(), l) && l.frames == 1 && l.samples == 1152 && l.rate == 44100 && l.channels == 2);
	// A truncated last frame is not counted; free format and no frames at all are not lengths.
	b.resize(b.size() + 10, 0);
	b[417] = 0xFF;
	b[418] = 0xFB;
	b[419] = 0x90;
	CHECK(ei::mp3::length(b.data(), b.size(), l) && l.frames == 1);
	Bytes free = {0xFF, 0xFB, 0x00, 0x00, 0, 0, 0, 0};
	CHECK(!ei::mp3::length(free.data(), free.size(), l));
	Bytes none = {1, 2, 3, 4, 5};
	CHECK(!ei::mp3::length(none.data(), none.size(), l));
}

// PAR-dcfa2e9, game.exe 0x5aea80: of a group raising the same remark together, one speaks; its allies stay muted
// while it is active (20 steps), a higher remark still speaks, and the highest raised since the last step is said.
EI_TEST_CASE(testRemarkOneSpeaksForAllies, "an NPC's remark speaks for its nearby allies") {
	using namespace ei::acks;
	Remarks a, b;
	const auto spread = [](const Remarks& from, Remarks& to) { if (from.active && from.active > to.level) to.level = from.active; };
	raiseRemark(a, remarkLevel(NPC_SUSPICION));
	raiseRemark(a, remarkLevel(NPC_AGGRESSION));
	raiseRemark(b, remarkLevel(NPC_AGGRESSION));
	CHECK(stepRemarks(a) == NPC_AGGRESSION);  // the highest raised
	spread(a, b);
	CHECK(stepRemarks(b) == 0);               // muted: the same remark (before: every unit said it)
	spread(b, a);
	int laterSaid = 0, steps = 0;
	for (; steps < 30 && !laterSaid; ++steps) {
		raiseRemark(b, remarkLevel(NPC_AGGRESSION));
		stepRemarks(a);
		spread(a, b);
		laterSaid = stepRemarks(b);
	}
	CHECK(laterSaid == NPC_AGGRESSION);
	CHECK(steps == 19);                       // muted for the rest of the 20 steps
	Remarks c, d;
	raiseRemark(c, remarkLevel(NPC_AGGRESSION));
	CHECK(stepRemarks(c) == NPC_AGGRESSION);
	spread(c, d);
	raiseRemark(d, remarkLevel(NPC_KILL));
	CHECK(stepRemarks(d) == NPC_KILL);        // a higher remark still speaks
	CHECK(remarkAck(remarkLevel(NPC_REST)) == NPC_REST && remarkAck(4) == 0);
}
