#pragma once
// The sound effects' options (game/game_data.gd _apply_audio, game/sound_mixer.gd
// _set_reverb_params / _apply_reverb): reverse_stereo swaps the effect
// samples' left and right, cave_echo adds the cave's reverb. Header only.
#include <algorithm>
#include <cstddef>
#include <utility>

namespace ei::soundfx {

// "reverse_stereo" (Reverse_Stereo, settings -> the sound manager): the
// original negates every effect sample's pan before AIL_set_sample_pan (music
// and speech are not panned); the remake swaps the SFX bus's channels. Here
// an interleaved buffer's left / right pairs: front (0, 1), and with 5.1 / 7.1
// (FL FR FC LFE SL SR BL BR) the sides (4, 5) and backs (6, 7).
inline void swapChannels(float* samples, size_t frames, int channels) {
	if (!samples || channels < 2) return;
	for (size_t f = 0; f < frames; ++f) {
		float* s = samples + f * size_t(channels);
		std::swap(s[0], s[1]);
		if (channels == 4) std::swap(s[2], s[3]);  // quad: FL FR SL SR (AUD-90ad978)
		if (channels >= 6) std::swap(s[4], s[5]);
		if (channels >= 8) std::swap(s[6], s[7]);
	}
}

// "cave_echo" (the remake's option, on by default): in a zone with the cave
// sky every sample gets the original's AIL_set_sample_reverb(level 0.3,
// reflect time 1.0 s, decay 3.0 s). The remake's reverb: wet 0.3, dry 1, a
// large room for the 3 s decay, 100 ms pre-delay for the first reflections.
struct Reverb {
	float wet = 0.3f, dry = 1.0f, decaySeconds = 3.0f, reflectionsDelay = 0.1f, lateDelay = 0.1f;
};
inline Reverb caveReverb() { return {}; }
// _apply_reverb: the reverb is on in a cave with the option on.
inline bool reverbOn(bool cave, int caveEcho) { return cave && caveEcho != 0; }

}  // namespace ei::soundfx
