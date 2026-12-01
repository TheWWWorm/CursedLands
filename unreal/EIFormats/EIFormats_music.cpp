#include "EIFormats_music.h"

#include <algorithm>

namespace ei {
namespace music {
std::vector<std::string> tracks(const reg::File& table, const std::string& section, const std::string& key) {
	std::vector<std::string> out;
	for (const auto& [name, sec] : table) {
		if (lower(name) != lower(section)) continue;
		const auto it = sec.find(key);
		if (it == sec.end()) break;
		for (const std::string& s : it->second.strings)
			if (!s.empty()) out.push_back(s);
		break;
	}
	return out;
}

Markers markers(const reg::File& streams, const std::string& track) {
	Markers m;
	const std::string want = lower(track) + ".mp3";
	for (const auto& [name, sec] : streams) {
		if (lower(name) != want) continue;
		if (const auto it = sec.find("Markers1"); it != sec.end())
			for (double v : it->second.numbers) m.points.push_back(int64_t(v));
		std::sort(m.points.begin(), m.points.end());
		if (const auto it = sec.find("Markers2"); it != sec.end() && !it->second.list && !it->second.numbers.empty())
			m.loop = int64_t(it->second.numbers[0]);
		break;
	}
	return m;
}

float mp3Rate(const Bytes& d) {
	size_t i = 0;
	if (d.size() > 10 && d[0] == 'I' && d[1] == 'D' && d[2] == '3')
		i = 10 + (size_t(d[6] & 0x7f) << 21 | size_t(d[7] & 0x7f) << 14 | size_t(d[8] & 0x7f) << 7 | size_t(d[9] & 0x7f));
	for (; i + 4 < d.size(); ++i) {
		if (d[i] == 0xff && (d[i + 1] & 0xe0) == 0xe0) {
			const int ver = (d[i + 1] >> 3) & 3, ri = (d[i + 2] >> 2) & 3;
			static const float base[4] = {44100.0f, 48000.0f, 32000.0f, 44100.0f};
			return ver == 3 ? base[ri] : ver == 2 ? base[ri] / 2.0f : base[ri] / 4.0f;
		}
	}
	return 44100.0f;
}

std::string System::pick(const std::string& key) {
	if (key == "Combat" && !combatTracks.empty()) return combatTracks[size_t(std::max(0, random ? random() : 0)) % combatTracks.size()];
	const std::vector<std::string> l = tracks(table, allod, key);
	return l.empty() ? std::string() : l[size_t(std::max(0, random ? random() : 0)) % l.size()];
}

ZoneMusic zoneMusic(const daylight::Zone& zone) {
	ZoneMusic m;
	m.allod = lower(zone.allod);
	if (lower(zone.id) == "gz20g" || lower(zone.mpr) == "gz20g") m.allod = "final";
	if (m.allod.empty()) m.allod = "gipat";
	m.briefing = zone.type == "brief";
	m.dungeon = zone.sky == "cave";
	return m;
}

void System::setZone(const std::string& a, bool dun) {
	cut();
	mode = Mode::Zone;
	allod = a;
	dungeon = dun;
	hold = true;
	combat = false;
	forcedOn_ = false;
	nextCalm_ = 1;
	if (!earlyForced_.empty()) {
		const std::string track = std::move(earlyForced_);
		earlyForced_.clear();
		playForced(track);
	}
}

void System::setNone() {
	cut();
	mode = Mode::None;
	hold = false;
	combat = false;
	forcedOn_ = false;
	nextCalm_ = 0;
	earlyForced_.clear();
}

void System::setBriefing() {
	cut();
	mode = Mode::Briefing;
	request(pick("Briefing"), NOW);
}

void System::setConstructor() {
	cut();
	mode = Mode::Constructor;
	request(pick("Constructor"), NOW);
}

bool System::travelMap(bool open) {
	if (open == onMap_) return false;
	onMap_ = open;
	if (open) setNone();
	return !open;
}

void System::backToZone() {
	if (onMap_) {
		setNone();
		return;
	}
	if (mode == Mode::Zone) return;
	cut();
	mode = Mode::Zone;
	combat = false;
	nextCalm_ = 0;
}

void System::playForced(const std::string& track, int64_t at) {
	if (!(exists && exists(track))) return;
	if (mode != Mode::Zone) {
		earlyForced_ = track;  // played once the zone music starts
		return;
	}
	forced_ = track;
	forcedOn_ = true;
	request(track, NOW);
	if (at > 0 && deck && cur_ == track) deck->seek(at);
	request("", AT_END);
}

std::string System::forcedPlaying() const {
	return mode == Mode::Zone && forcedOn_ && !forced_.empty() && cur_ == forced_ && deck && deck->playing() ? forced_ : std::string();
}

void System::fadeOut() {
	if (!cur_.empty()) fading_ = 2;
}

void System::fadeIn() {
	if (fading_ == 2 || fade_ < 1.0f) fading_ = 1;
}

void System::tick(int combatFlag, int64_t now) {
	if (mode != Mode::Zone || hold) return;
	auto pause = [&] { return now + 120000 + (random ? random() : 0) % 60001; };
	if (forcedOn_) {
		if (cur_ == forced_) return;
		forcedOn_ = false;
		combat = false;
		nextCalm_ = pause();
	}
	const bool c = combatFlag == 2;
	if (!combat) {
		if (c) {
			if (cur_ != lastCombat_ || lastCombat_.empty()) lastCombat_ = pick("Combat");
			request(lastCombat_, combatTracks.empty() ? AT_MARKER : NOW);
		} else if (cur_.empty()) {
			if (nextCalm_ == 0) nextCalm_ = pause();
			if (now >= nextCalm_) {
				nextCalm_ = 0;
				const std::string t = pick(dungeon ? "CalmDungeon" : "CalmOpen");
				if (!t.empty()) {
					request(t, NOW);
					request("", AT_END);
				}
			}
		}
	} else if (!c) {
		request("", FADE);
		nextCalm_ = pause();
	}
	combat = c;
}

void System::request(const std::string& track, int how) {
	if (cur_.empty()) {
		how = NOW;
	} else if (cur_ == track && !track.empty()) {
		hasPending_ = false;  // keep playing; a fade-out turns back into a fade-in
		if (pendingMode_ == FADE || fading_ == 2) fading_ = 1;
		return;
	}
	if (hasPending_ && pending_ == track && how <= pendingMode_) return;
	int64_t at = -1;
	switch (how) {
	case FADE:
		fading_ = 2;
		at = END;
		break;
	case AT_MARKER:
		if (markers_.points.empty()) {
			how = AT_END;
			at = END;
		} else {
			const int64_t p = pos();
			for (int64_t m : markers_.points)
				if (m >= p) {
					at = m;
					break;
				}
			wrap_ = at < 0;
			if (at < 0) at = markers_.points[0];  // past the last point: the first one, next time round
		}
		break;
	case NOW: at = pos(); break;
	default: at = END; break;
	}
	if (how != AT_MARKER) wrap_ = false;
	hasPending_ = true;
	pending_ = track;
	pendingMode_ = how;
	switchAt_ = at;
	if (how == NOW) doSwitch();
}

void System::cut() {
	if (deck) deck->stop();
	cur_.clear();
	hasPending_ = false;
	fading_ = 0;
	fade_ = 1.0f;
	applyVolume();
}

int64_t System::pos() const {
	return deck && deck->playing() ? deck->position() : 0;
}

void System::doSwitch() {
	hasPending_ = false;
	const std::string track = pending_;
	++switches;
	cur_ = track;
	fading_ = 0;
	fade_ = 1.0f;
	applyVolume();
	if (track.empty() || !deck) {
		if (deck) deck->stop();
		return;
	}
	if (!deck->start(track, rate_)) {
		cur_.clear();
		deck->stop();
		return;
	}
	markers_ = markers(streams, track);
}

void System::deckFailed(const std::string& track) {
	if (track.empty() || cur_ != track) return;  // replaced meanwhile
	cur_.clear();
	if (deck) deck->stop();
}

void System::onEnd() {
	// The end of the data: a pending "at the end" switch happens, else the track starts over.
	if (hasPending_ && switchAt_ == END && pendingMode_ != FADE) {
		doSwitch();
	} else if (!cur_.empty() && deck) {
		wrap_ = false;
		deck->seekStart();
	}
}

void System::process(float dt) {
	if (!deck || !deck->playing()) return;
	const int64_t p = pos();
	if (hasPending_ && !wrap_ && pendingMode_ != FADE && switchAt_ != END && p >= switchAt_) {
		doSwitch();
		return;
	}
	if (markers_.loop > 0 && p >= markers_.loop) {  // Markers2: back to the start
		if (hasPending_ && switchAt_ == END && pendingMode_ != FADE) {
			doSwitch();
			return;
		}
		wrap_ = false;
		deck->seekStart();
	}
	if (fading_ != 0) {
		fadeAcc_ += dt;
		while (fadeAcc_ >= FADE_TICK) {
			fadeAcc_ -= FADE_TICK;
			if (fading_ == 2) {
				fade_ = std::max(fade_ - FADE_STEP, 0.0f);
				if (fade_ <= 0.0f) {
					fading_ = 0;
					if (hasPending_ && pendingMode_ == FADE) doSwitch();
					else applyVolume();  // the silent end of the fade reaches the deck (AUD-d19b400)
					return;
				}
			} else {
				fade_ = std::min(fade_ + FADE_STEP, 1.0f);
				if (fade_ >= 1.0f) fading_ = 0;
			}
		}
		applyVolume();
	}
}

void System::applyVolume() {
	if (deck) deck->setVolume(fade_);
}
}  // namespace music
}  // namespace ei
