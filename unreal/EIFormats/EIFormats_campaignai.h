#pragma once

// Campaign AI's moving support post (ai.gd set_post / _near_post).
// Coordinates and reach are in EI metres, independent of the rendering engine.
#include "EIFormats.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace ei::campaignai {
struct SupportPost {
    bool valid = false;
    Vec2 from, to;

    void set(Vec2 p) {
        if (!valid) { from = to = p; valid = true; }
        else if (from.x != p.x || from.y != p.y || to.x != p.x || to.y != p.y) {
            from = to;
            to = p;
        }
    }
};

// ai.gd _friend_grid: the original's 16 m notice cells. A cell's distance D counts the whole cells
// between it and the watcher's (each axis less one), and a list holds every cell up to the first
// distinct D that reaches p = senses x 2 / 32. A cast's friends come from this list (ai.gd _friends),
// so they reach far beyond the watcher's sight: sight 9 m lists cells two away, 32 to 48 m.
inline bool noticeCellListed(double p, int dx, int dy) {
    static const std::vector<double> keys = [] {
        std::vector<double> out;
        for (int a = 0; a <= 9; ++a)
            for (int b = 0; b <= 9; ++b) out.push_back(std::sqrt(double(a * a + b * b)));
        std::sort(out.begin(), out.end());
        out.erase(std::unique(out.begin(), out.end()), out.end());
        return out;
    }();
    if (dx < -10 || dx > 10 || dy < -10 || dy > 10) return false;
    const auto first = std::lower_bound(keys.begin(), keys.end(), p);
    if (first == keys.end()) return true;  // none reaches it: every cell
    const int ex = std::max(std::abs(dx) - 1, 0), ey = std::max(std::abs(dy) - 1, 0);
    return std::sqrt(double(ex * ex + ey * ey)) <= *first;
}

// ai.gd NOTICE_CELL_ORDER: the original reads the notice cells in this offset order (dx, dy pairs).
// notice_cell_rank is an offset's place in it, 441 outside the 21 x 21 grid.
inline int noticeCellRank(int dx, int dy) {
    static const int order[] = {
        0, 0, 1, 0, 1, 1, 0, 1, -1, 1, -1, 0, 1, -1, 0, -1, -1, -1, -2, 0, 2, 0, -2, 1, 2, 1, 1, 2, 0, 2, -1, 2, 0, -2,
        -1, -2, 2, -1, -2, -1, 1, -2, 2, -2, -2, 2, 2, 2, -2, -2, 3, 0, -1, 3, -3, -1, 3, -1, -3, 0, -3, 1, 3, 1, -1,
        -3, 0, 3, 1, 3, 1, -3, 0, -3, 2, -3, -3, -2, -3, 2, 3, -2, 2, 3, 3, 2, -2, -3, -2, 3, -3, 3, 3, -3, -3, -3, 3,
        3, -1, 4, 0, 4, 1, -4, 4, 0, 1, 4, -1, -4, -4, 0, -4, 1, -4, -1, 0, -4, 4, 1, 4, -1, 2, 4, -2, 4, -4, 2, -2, -4,
        4, 2, -4, -2, 2, -4, 4, -2, 3, 4, -3, -4, 4, -3, -4, -3, 3, -4, -3, 4, 4, 3, -4, 3, 5, 1, -1, -5, -1, 5, 5, 0,
        -5, -1, 5, -1, -5, 0, 1, -5, 0, 5, 0, -5, -5, 1, 1, 5, -2, 5, 5, -2, 2, -5, 5, 2, 2, 5, -5, 2, -5, -2, -2, -5,
        -4, -4, -4, 4, 4, -4, 4, 4, -3, -5, 5, -3, 3, -5, -3, 5, -5, 3, 3, 5, 5, 3, -5, -3, 1, 6, -6, 1, 0, 6, 6, -1,
        -6, 0, 6, 1, 0, -6, -4, 5, -4, -5, 1, -6, 4, -5, 5, 4, -5, 4, 6, 0, -1, 6, -1, -6, -6, -1, 4, 5, 5, -4, -5, -4,
        6, -2, -6, 2, -2, -6, -6, -2, 2, -6, -2, 6, 6, 2, 2, 6, 3, 6, -3, -6, 3, -6, -6, 3, -3, 6, -6, -3, 6, 3, 6, -3,
        -5, 5, -5, -5, 5, -5, 5, 5, -4, -6, 4, 6, 4, -6, -4, 6, 6, -4, -6, -4, -6, 4, 6, 4, 0, -7, -1, -7, 1, -7, 0, 7,
        -7, -1, 1, 7, 7, -1, -7, 1, -1, 7, 7, 0, -7, 0, 7, 1, -2, -7, 7, -2, 7, 2, -7, 2, 2, -7, 2, 7, -7, -2, -2, 7, 3,
        -7, 3, 7, -3, 7, 7, -3, -7, -3, -3, -7, 7, 3, -7, 3, -5, -6, -6, -5, 6, -5, 5, -6, -5, 6, -6, 5, 6, 5, 5, 6, 7,
        4, -7, 4, 7, -4, -4, 7, -7, -4, -4, -7, 4, 7, 4, -7, -8, -1, -1, -8, 8, -1, 8, 1, 0, -8, 1, 8, -8, 0, 1, -8, 8,
        0, -1, 8, 0, 8, -8, 1, -8, 2, -2, -8, 8, 2, 2, -8, 2, 8, -6, -6, 6, 6, -8, -2, 8, -2, -6, 6, -2, 8, 6, -6, 7, 5,
        5, 7, 5, -7, -7, 5, -7, -5, -5, 7, -5, -7, 7, -5, -8, 3, 8, 3, 8, -3, -3, -8, 3, 8, -8, -3, -3, 8, 3, -8, -4,
        -8, -4, 8, 4, -8, -8, -4, 8, -4, 8, 4, -8, 4, 4, 8, 7, -6, -6, 7, 6, 7, 7, 6, -7, -6, 6, -7, -7, 6, -6, -7, -1,
        -9, 0, -9, -9, 1, 9, 1, -9, 0, 1, -9, -9, -1, -1, 9, 9, 0, 0, 9, 1, 9, 9, -1, 2, -9, 9, 2, -2, -9, 2, 9, -8, 5,
        -9, -2, -2, 9, -5, -8, 5, 8, 9, -2, -5, 8, 8, 5, -9, 2, 5, -8, 8, -5, -8, -5, -9, 3, 9, 3, 3, 9, 3, -9, -3, 9,
        -3, -9, -9, -3, 9, -3, -7, -7, -7, 7, 7, -7, 7, 7, -4, 9, 9, -4, 4, -9, -9, 4, -9, -4, -4, -9, 9, 4, 4, 9, 8,
        -6, -8, 6, 6, -8, -6, 8, -6, -8, 6, 8, 8, 6, -8, -6, -5, 9, 9, -5, 5, -9, -9, 5, 9, 5, -9, -5, 5, 9, -5, -9, 1,
        -10, -10, 1, -10, -1, 0, -10, -10, 0, 10, 1, -1, -10, 10, -1, 10, 0, -1, 10, 0, 10, 1, 10, -2, 10, 10, -2, -2,
        -10, -10, -2, 10, 2, 2, -10, 2, 10, -10, 2, 3, -10, -3, 10, 3, 10, -10, 3, 8, -7, 10, 3, -8, -7, 8, 7, 7, 8, 10,
        -3, 7, -8, -10, -3, -7, 8, -3, -10, -7, -8, -8, 7, 6, -9, -9, 6, 9, 6, -9, -6, 6, 9, 9, -6, -6, 9, -6, -9, -10,
        4, 4, -10, 10, 4, 4, 10, -4, -10, -4, 10, 10, -4, -10, -4, 10, -5, -5, -10, 5, -10, 10, 5, 5, 10, -10, -5, -5,
        10, -10, 5, -8, 8, -8, -8, 8, -8, 8, 8, 9, 7, -9, 7, 7, -9, 9, -7, -7, -9, -7, 9, -9, -7, 7, 9, -6, 10, 10, 6,
        -10, -6, -6, -10, 10, -6, 6, 10, -10, 6, 6, -10, -8, -9, -8, 9, 9, 8, 9, -8, 8, 9, -9, 8, -9, -8, 8, -9, 7, -10,
        10, -7, -10, -7, 10, 7, 7, 10, -10, 7, -7, -10, -7, 10, 9, 9, 9, -9, -9, -9, -9, 9, -8, 10, 10, -8, 10, 8, 8,
        10, -10, 8, -10, -8, -8, -10, 8, -10, -9, 10, 10, 9, 10, -9, -10, -9, -10, 9, 9, -10, -9, -10, 9, 10, 10, -10,
        -10, -10, 10, 10, -10, 10
    };
    constexpr int cells = int(sizeof(order) / sizeof(order[0])) / 2;
    for (int i = 0; i < cells; ++i)
        if (order[i * 2] == dx && order[i * 2 + 1] == dy) return i;
    return cells;
}

// world.gd _cell_list_order: the candidates by cell rank, a cell's units in arrival order, and the whole list
// reversed (every unit is pushed at the list head). Without per-cell arrival rows a unit keeps its registry place
// inside its cell, as Godot does for units outside its buckets (Port audit AUD-62b310f: registry order only).
// `offsets` are each candidate's cell offset from the watcher's, in registry order; the result indexes them.
inline std::vector<size_t> noticeOrder(const std::vector<std::pair<int, int>>& offsets) {
    std::vector<size_t> out(offsets.size());
    for (size_t i = 0; i < out.size(); ++i) out[i] = i;
    std::stable_sort(out.begin(), out.end(), [&](size_t a, size_t b) {
        return noticeCellRank(offsets[a].first, offsets[a].second) < noticeCellRank(offsets[b].first, offsets[b].second);
    });
    std::reverse(out.begin(), out.end());
    return out;
}

// The cell of an EI coordinate: x87 FISTP (nearest, ties to even) of 2x - 0.5, truncated by 32.
inline int noticeCell(float coordinate) {
    return int(std::nearbyint(double(coordinate) * 2.0 - 0.5)) / 32;
}

// ai.gd can_notice's sight reach: the observer's sight (x 1.05 for a unit it already
// sees), sight factor, and the target's visibility and sight detectability.
inline float noticeRadius(float sight, bool wasVisible, float sightFactor, float visibility, float sightDetect) {
    return sight * (wasVisible ? 1.05f : 1.0f) * sightFactor * visibility * sightDetect;
}
// 5caa00's drop pass for a noticed living unit: a hostile stays known to an NPC at
// any distance, and one fighting this unit stays known to anyone; the others
// while within the sight reach or the life sense.
// ai.gd player_perceive's life term: the target's life detectability x the observer's life sense with its buffs
// (sense(2)) x f, 1.0 for a party observer and 1.05 else; in centimetres. The port used the base sense alone (CL-202).
inline float lifeReachCm(float observerLifeSense, float targetLifeDetect, bool party) {
    return observerLifeSense * 100.0f * targetLifeDetect * (party ? 1.0f : 1.05f);
}
inline bool keepsNoticed(bool party, bool hostile, bool targetFightsThis, float distance, float reach, float lifeSense) {
    if ((!party && hostile) || targetFightsThis) return true;
    return !(distance >= reach && distance >= lifeSense);
}

inline bool nearSupportPost(const SupportPost& post, Vec2 target, bool inReach) {
    if (post.valid) {
        const float dx = post.to.x - post.from.x, dy = post.to.y - post.from.y;
        const float length2 = dx * dx + dy * dy;
        const float along = length2 > 0 ? std::clamp(((target.x - post.from.x) * dx + (target.y - post.from.y) * dy) / length2, 0.0f, 1.0f) : 0.0f;
        const float x = target.x - (post.from.x + along * dx);
        const float y = target.y - (post.from.y + along * dy);
        if (x * x + y * y < 30.0f * 30.0f) return true;
    }
    return inReach;
}
} // namespace ei::campaignai
