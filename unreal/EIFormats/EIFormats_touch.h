#pragma once
// platform/touch_input.gd TouchInput: own the touch until its intent is known. A tap clicks on release (the HUD and the
// world both read a mouse click), a one-finger drag on the world moves the map under the finger instead of giving an
// order, two fingers turn and zoom, a drag that starts on the interface is a mouse drag, and a held finger (0.5 s) never
// clicks: its hover stays for the help. Pure: the port's viewport client feeds it and carries out what it returns.
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace ei::touch {

struct Point {
	float x = 0.f, y = 0.f;
};
inline float dist(Point a, Point b) {return std::hypot(a.x - b.x, a.y - b.y);}

enum class Kind {
	Hover,      // the pointer moves to `at` (no button)
	Down,       // left button down at `at`
	Move,       // pointer moves to `at` with the button held
	Up,         // left button up at `at`
	Click,      // down and up at `at` (`twice`: a double tap)
	Pan,        // the world moves under the finger: from `from` to `at`
	Pair,       // two fingers: `before` pair to `after` pair (turn, zoom and move)
};
struct Event {
	Kind kind = Kind::Hover;
	Point at, from;
	Point before[2], after[2];
	bool twice = false;
};

// TouchInput.target_pixels: 48 px at 160 dpi, scaled up for denser screens.
inline float targetPixels(float dpi) {return 48.f * std::max(1.f, dpi / 160.f);}
// The touch bar's cell in screen pixels: the finger target, but never smaller on a large screen than 48 px is at 1080
// lines (Godot keeps 48 px, a speck on a 4K monitor or TV).
inline float cellPixels(float dpi, float screenHeight) {return std::max(targetPixels(dpi), 48.f * screenHeight / 1080.f);}

constexpr float HoldSeconds = 0.5f;      // _process: a still finger becomes a hold
constexpr float DragShare = 0.22f;       // _drag: a move under 0.22 targets is still a tap
constexpr float DoubleShare = 0.4f;      // _release: a second tap within 0.4 targets ...
constexpr int DoubleMs = 330;            // ... and 330 ms is a double tap

class Gesture {
public:
	explicit Gesture(float target = 48.f) : target_(target) {}
	// The screen's touch target for the next gesture; the last tap is kept, so a second tap can still be a double
	// tap (AUD-79a70be: a new Gesture per touch-down forgot it).
	void setTarget(float target) {target_ = target;}

	// `overUi`: the finger came down on the interface (TouchInput's _control).
	std::vector<Event> press(int id, Point p, bool overUi) {
		std::vector<Event> out;
		fingers_[id] = p;
		if (fingers_.size() == 1) {
			primary_ = id;
			start_ = last_ = p;
			cancelled_ = dragging_ = held_ = panning_ = false;
			elapsed_ = 0.f;
			ui_ = overUi;
			out.push_back(ev(Kind::Hover, p));
		} else {
			cancelled_ = true;
			panning_ = false;
			tapMs_ = -100000;
			if (dragging_) out.push_back(ev(Kind::Up, last_));
			dragging_ = false;
			pairFrom(pair_);
		}
		return out;
	}

	std::vector<Event> move(int id, Point p) {
		std::vector<Event> out;
		auto f = fingers_.find(id);
		if (f == fingers_.end()) return out;
		f->second = p;
		if (fingers_.size() >= 2) {
			Point now[2];
			pairFrom(now);
			if (!ui_ && hasPair_) {
				Event e;
				e.kind = Kind::Pair;
				e.before[0] = pair_[0], e.before[1] = pair_[1], e.after[0] = now[0], e.after[1] = now[1];
				out.push_back(e);
			}
			pair_[0] = now[0], pair_[1] = now[1];
			hasPair_ = true;
			return out;
		}
		if (id != primary_) return out;
		if (panning_ && !cancelled_) {
			Event e = ev(Kind::Pan, p);
			e.from = last_;
			last_ = p;
			out.push_back(e);
			return out;
		}
		if (cancelled_ || held_) return out;
		last_ = p;
		if (dist(p, start_) < target_ * DragShare && !dragging_) return out;
		if (!ui_) {
			// The ground stays under the finger: from the touch-down point.
			panning_ = true;
			Event e = ev(Kind::Pan, p);
			e.from = start_;
			out.push_back(e);
			return out;
		}
		if (!dragging_) {
			dragging_ = true;
			out.push_back(ev(Kind::Down, start_));
		}
		out.push_back(ev(Kind::Move, p));
		return out;
	}

	// `nowMs`: a clock for double taps. `cancelled`: the system took the touch.
	std::vector<Event> release(int id, Point p, int nowMs, bool cancelled = false) {
		std::vector<Event> out;
		if (!fingers_.count(id)) return out;
		fingers_.erase(id);
		if (id == primary_) {
			if (dragging_) {
				out.push_back(ev(Kind::Up, p));
			} else if (!cancelled_ && !held_ && !panning_ && !cancelled) {
				const bool twice = nowMs - tapMs_ < DoubleMs && dist(p, tapAt_) < target_ * DoubleShare && ui_ == tapUi_;
				tapMs_ = twice ? -100000 : nowMs;
				tapAt_ = p;
				tapUi_ = ui_;
				Event e = ev(Kind::Click, p);
				e.twice = twice;
				out.push_back(e);
			}
			primary_ = -1;
			dragging_ = panning_ = false;
		}
		// The remaining pair is a new baseline: comparing it with the old pair made a zoom jump (AUD-2041286).
		if (fingers_.size() < 2) hasPair_ = false;
		else pairFrom(pair_);
		return out;
	}

	// TouchInput._process: a still single finger held 0.5 s is a hold; it will not click.
	void tick(float dt) {
		if (primary_ < 0 || cancelled_ || dragging_ || held_ || panning_ || fingers_.size() != 1) return;
		elapsed_ += dt;
		if (elapsed_ >= HoldSeconds) {
			held_ = true;
			tapMs_ = -100000;
		}
	}

	// TouchInput.cancel_gesture (focus lost): a drag lets go, every finger is forgotten and nothing clicks. The
	// fingers' later lifts find nothing to release (AUD-de2ec40).
	std::vector<Event> cancel() {
		std::vector<Event> out;
		if (dragging_) out.push_back(ev(Kind::Up, last_));
		fingers_.clear();
		primary_ = -1;
		dragging_ = held_ = panning_ = hasPair_ = false;
		cancelled_ = true;
		tapMs_ = -100000;
		return out;
	}

	bool holding() const {return held_ && primary_ >= 0;}
	int fingers() const {return int(fingers_.size());}

private:
	Event ev(Kind k, Point p) const {
		Event e;
		e.kind = k;
		e.at = p;
		return e;
	}
	void pairFrom(Point (&out)[2]) {
		int n = 0;
		for (const auto& [id, p] : fingers_) {
			if (n == 2) break;
			out[n++] = p;
		}
		if (n == 2) hasPair_ = true;
	}

	float target_;
	std::map<int, Point> fingers_;
	int primary_ = -1;
	Point start_, last_, tapAt_{-1000.f, -1000.f};
	bool cancelled_ = false, dragging_ = false, held_ = false, panning_ = false, ui_ = false, tapUi_ = false;
	bool hasPair_ = false;
	float elapsed_ = 0.f;
	int tapMs_ = -100000;
	Point pair_[2];
};

}  // namespace ei::touch
