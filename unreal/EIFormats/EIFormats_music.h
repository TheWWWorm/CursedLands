#pragma once
// Music (game/music_system.gd MusicSystem, the original CMusicSystem over the
// sound manager's stream player). Tracks come from res/music.reg (per allod:
// Briefing, Constructor, CalmOpen, CalmDungeon, Combat) and play from
// stream/<name>.mp3; res/streamsn.reg gives per track Markers2 (the loop
// point in samples: the stream jumps back to 0 there) or Markers1 (the points
// where a "switch at marker" request may cut over).
#include "EIFormats.h"

#include <functional>
#include <string>
#include <vector>

namespace ei {
namespace music {
enum class Mode { None, Zone, Briefing, Constructor };
// Request modes: at the end of the track, fade out first, at the next
// Markers1 point, at once.
enum How : int { AT_END = 1, FADE = 2, AT_MARKER = 3, NOW = 4 };
constexpr int64_t END = 0x7fffffff;
// The fader moves 1/96 per 100 ms stream-thread step.
constexpr float FADE_STEP = 1.0f / 96.0f, FADE_TICK = 0.1f;
// SetZoneMode's hold ends on world tick 90 (or earlier in combat).
constexpr int MUSIC_TICK = 90;

// GameSound.HOSTILE_SPELLS. These orders set combat flag 2, including a ground cast.
inline bool hostileCast(const std::string& code) {
	return code == "arrow" || code == "lightning" || code == "acid_ray" || code == "fireball" ||
		code == "inv_lit" || code == "acid_column" || code == "firewall" || code == "litnwall" || code == "acid_fog";
}

// music.reg: the tracks of a section (case-insensitive) and key.
std::vector<std::string> tracks(const reg::File& table, const std::string& section, const std::string& key);
// streamsn.reg: a track's Markers1 points (sorted) and Markers2 loop point (-1 none).
struct Markers {
	std::vector<int64_t> points;
	int64_t loop = -1;
};
Markers markers(const reg::File& streams, const std::string& track);
// The sample rate of the first MPEG audio frame (after an ID3v2 tag); 44100 when none.
float mp3Rate(const Bytes& head);

// The stream player the system drives.
struct Deck {
	virtual ~Deck() = default;
	virtual bool playing() const = 0;
	virtual int64_t position() const = 0;  // samples per channel
	// Starts the track from 0; false when its file is missing. `rate`: its sample rate.
	virtual bool start(const std::string& track, float& rate) = 0;
	virtual void stop() = 0;
	virtual void seekStart() = 0;
	// To `samples` per channel of the started track (a late co-op joiner's forced track); none by default.
	virtual void seek(int64_t samples) { (void)samples; }
	virtual void setVolume(float linear) = 0;
};

// GameSound._zone_music: a zone's music at its load. The allod lower-cased
// (Gipat when empty, "final" for the ending zone gz20g by id or map); a
// village (type "brief") plays its Briefing track, a cave the CalmDungeon set.
struct ZoneMusic {
	std::string allod;
	bool briefing = false, dungeon = false;
};
ZoneMusic zoneMusic(const daylight::Zone& zone);

class System {
public:
	Deck* deck = nullptr;
	reg::File table, streams;
	std::function<int()> random;                        // non-negative
	std::function<bool(const std::string&)> exists;     // stream/<track>.mp3 is there

	Mode mode = Mode::None;
	std::string allod = "gipat";
	bool dungeon = false, hold = false, combat = false;
	std::vector<std::string> combatTracks; // optional scene playlist; empty keeps campaign registry

	// A zone starts: calm music once the hold ends (its first calm track
	// without the 2-3 minute pause).
	void setZone(const std::string& allod, bool dungeon);
	void setNone();
	void setBriefing();
	void setConstructor();
	// Back to the zone rules after a screen (silence while the global map is open).
	void backToZone();
	// The global map (AUD-5f52e94): opening it silences the music, as the original's CGlobalMap::CreateScreen
	// 0x62d310 calls CMusicSystem::Stop 0x6b4f30 and the map plays only its wind loop. "Stay here" is
	// remake-only (the original loads the zone again, CWorldClient::LoadZone 0x567ab0 -> SetZoneMode 0x6b4df0),
	// so it restarts the zone's music as at a zone load. True when the caller must set the zone music up again.
	bool travelMap(bool open);
	bool onMap() const { return onMap_; }
	// Script PlayMusic: in the zone mode, the track at once, then silence. `at`: start there (samples), as a late
	// co-op joiner resumes the host's track (music_system.gd play_forced(track, at)).
	void playForced(const std::string& track, int64_t at = 0);
	// music_system.gd forced_playing: the script's forced track while it still plays, else empty (AUD-5c5594f).
	std::string forcedPlaying() const;
	// A conversation fades the music out and back.
	void fadeOut();
	void fadeIn();
	// Every world tick in the zone mode; combatFlag 2 is combat.
	void tick(int combatFlag, int64_t nowMs);
	void request(const std::string& track, int how);
	// The deck reached the end of its data.
	void onEnd();
	// The deck could not decode `track` after start() took it (a damaged file read on a worker): it is not the
	// current track any more, as music_system.gd _switch clears one with no file, so a later request starts it
	// again and the zone rules schedule the next one (AUD-697f911).
	void deckFailed(const std::string& track);
	// Every frame: switch points, the Markers2 loop, the fader.
	void process(float dt);

	const std::string& current() const { return cur_; }
	float fade() const { return fade_; }
	bool fading() const { return fading_ != 0; }
	bool hasPending() const { return hasPending_; }
	const std::string& pending() const { return pending_; }
	int switches = 0;

private:
	std::string pick(const std::string& key);
	void cut();
	void doSwitch();
	int64_t pos() const;
	void applyVolume();
	std::string forced_, lastCombat_;
	bool onMap_ = false;
	bool forcedOn_ = false;
	std::string earlyForced_;  // a PlayMusic before the zone mode (AUD-581ab0d)
	int64_t nextCalm_ = 0;  // ms; 0 unset
	std::string cur_, pending_;
	int pendingMode_ = 0;
	int64_t switchAt_ = -1;
	bool hasPending_ = false, wrap_ = false;
	float fade_ = 1.0f, fadeAcc_ = 0.0f;
	int fading_ = 0;  // 1 in, 2 out
	float rate_ = 44100.0f;
	Markers markers_;
};
}  // namespace music
}  // namespace ei
