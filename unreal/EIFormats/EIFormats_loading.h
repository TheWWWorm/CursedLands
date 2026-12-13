#pragma once

#include <algorithm>
#include <string>

// LoadingScreen (ui/loading_screen.gd): the 12-frame progress picture of a zone
// load. Which movie a zone shows, and which frame a load stage asks for. The
// movie is stepped, never played: a stage decodes forward to its frame, and a
// stage asking for an earlier frame keeps the picture already shown.
namespace ei::loading {

enum class Kind { NewZone, SavedZone, Client };

inline std::string lower(std::string s) {
	std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(c >= 'A' && c <= 'Z' ? c + 32 : c); });
	return s;
}

// LoadingScreen.movie_for: progres1 for gz1g and bz7g, else by the zone's allod.
inline std::string movieFor(const std::string& zone, const std::string& allod) {
	const std::string id = lower(zone);
	if (id == "gz1g" || id == "bz7g") return "progres1";
	const std::string a = lower(allod);
	if (a == "gipat" || a == "gipat2") return "progres2";
	if (a == "ingos") return "progres3";
	if (a == "suslanger") return "progres4";
	if (a == "jigran") return "progres5";
	return "progres";
}

// LoadingScreen.begin: the first frame (a joining peer starts at 8).
inline int firstFrame(Kind kind) { return kind == Kind::Client ? 8 : 0; }

// LoadingScreen.object_done: after object i of n (i counts from 1) the frame
// to show, or -1 for none: every n / 5 + 1 objects, i / per + 1, so 2..5.
inline int objectFrame(int i, int n) {
	const int per = std::max(n, 0) / 5 + 1;
	return i % per == 0 ? i / per + 1 : -1;
}

// LoadingScreen._show: the frame on screen after a stage asks for `frame`.
inline int shownFrame(int shown, int frame, int frames) {
	const int last = std::max(frames, 1) - 1;
	return std::max(shown, std::min(frame, last));
}

// LoadingScreen._remove_after_draw: the cover stays over the finished world for
// at least three frames, ends after two stable ones, and is bounded at eight.
inline bool coverDone(int framesDrawn, int stableFrames) {
	return framesDrawn >= 8 || (framesDrawn >= 3 && stableFrames >= 2);
}

// CL-692. Core ticks continue even when a viewport stops after one or two draws.
inline bool drawStalled(double lastProgress, double now) {
    return now - lastProgress >= 10.0;
}

}  // namespace ei::loading
