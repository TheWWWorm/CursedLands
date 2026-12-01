#pragma once
// Long choice lists as a dropdown (owner request 2026-11-15): a choice with more than three entries opens a list under
// its value instead of stepping through the entries one click at a time. The list opens below the value box, or above
// it when there is more room there, shows at most `maxShown` entries and scrolls with the current entry in view.
// Used by the options screen and the co-op panel. Coordinates are those of the screen's 800 x 600 layout.
#include <algorithm>

namespace ei::dropdown {

constexpr int Threshold = 3;  // more entries than this: a dropdown
inline bool uses(int count) { return count > Threshold; }

struct Box {
	float x = 0, y = 0, w = 0, h = 0;
	bool contains(float px, float py) const { return px >= x && py >= y && px < x + w && py < y + h; }
};

struct List {
	Box box;           // the whole list, frame included
	float rowH = 0;    // one entry
	int first = 0;     // the top entry shown
	int shown = 0;     // entries shown
	int count = 0;
	bool above = false;
	Box row(int i) const { return {box.x + 2.0f, box.y + 2.0f + rowH * float(i - first), box.w - 4.0f, rowH}; }
	bool scrolls() const { return shown < count; }
};

// The scroll position that keeps `index` in view, clamped to the list.
inline int keepInView(int first, int index, int shown, int count) {
	if (shown <= 0 || count <= shown) return 0;
	if (index < first) first = index;
	if (index >= first + shown) first = index - shown + 1;
	return std::clamp(first, 0, count - shown);
}

// The list for a value box `anchor` with `count` entries, the current `index`, between `top` and `bottom` of the screen.
inline List place(const Box& anchor, int count, int index, float rowH, float top, float bottom, int maxShown = 10) {
	List l;
	l.count = count;
	l.rowH = rowH;
	const float below = bottom - (anchor.y + anchor.h), over = anchor.y - top;
	const int fitBelow = int((below - 4.0f) / rowH), fitAbove = int((over - 4.0f) / rowH);
	const int want = std::min(count, maxShown);
	l.above = fitBelow < want && fitAbove > fitBelow;
	l.shown = std::max(1, std::min(want, l.above ? fitAbove : fitBelow));
	const float h = float(l.shown) * rowH + 4.0f;
	l.box = {anchor.x, l.above ? anchor.y - h : anchor.y + anchor.h, anchor.w, h};
	l.first = keepInView(0, std::clamp(index, 0, count - 1), l.shown, count);
	return l;
}

// The entry under a point, or -1.
inline int hit(const List& l, float x, float y) {
	if (!l.box.contains(x, y)) return -1;
	const int i = l.first + int((y - l.box.y - 2.0f) / l.rowH);
	return i >= l.first && i < std::min(l.count, l.first + l.shown) ? i : -1;
}

// The wheel: `notches` entries at a time (positive scrolls down).
inline void scroll(List& l, int notches) { l.first = std::clamp(l.first + notches, 0, std::max(0, l.count - l.shown)); }

}  // namespace ei::dropdown
