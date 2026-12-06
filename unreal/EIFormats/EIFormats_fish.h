#pragma once
// CL-546: ambient fish schools in rivers and lakes that scatter from the party. The rules and the body are those of
// the owner's fish prototype (evil-islands-owned-renderer/Prototypes/fish: fishmesh2.py FishMesh and pose,
// behaviour.py schooling, flee.py), without its scale grain, which came from the game's own artwork: the body is
// coloured by a procedural back / flank / belly gradient instead. No engine. Coordinates: x and y on the ground,
// z up, metres; a fish's body points along +x (its snout) before its heading turns it.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <functional>
#include <set>
#include <vector>

namespace ei::fish {

constexpr float Pi = 3.14159265358979f, Tau = 2.0f * Pi;
// flee.py MIN_DEPTH / HARD_DEPTH: shallower than MinDepth pushes a fish back; it never swims into HardDepth.
constexpr float MinDepth = 0.6f, HardDepth = 0.45f;
// A school starts only where the water is this deep (flee.py's regroup water).
constexpr float SpawnDepth = 0.8f;
// behaviour.py's in-game leash: a calm school stays this near its home.
constexpr float Leash = 20.0f;
// flee.py: the burst (C-start) lasts this long; a scattered school is calm again after this much quiet.
constexpr float BurstSeconds = 1.2f, QuietSeconds = 3.0f;
// The water's top and bed margins (flee.py: .06 m below the surface, .05 m above the bed) and a fleeing fish's dive.
constexpr float SurfaceMargin = 0.06f, BedMargin = 0.05f, FleeDive = 0.15f;

struct P3 { float x = 0, y = 0, z = 0; };

using Rgb = std::array<uint8_t, 3>;
// fishlib.py's roach, the common river and lake fish: length, height and width as fractions of the length.
struct Species {
    const char* name = "roach";
    float length = 0.17f, height = 0.27f, width = 0.11f;
    int schoolMin = 6, schoolMax = 12;
    float swimTop = 0.25f, swimBottom = 0.7f;  // how far under the surface it swims (fishlib.py depth)
    Rgb back{52, 66, 74}, flank{178, 184, 182}, belly{222, 220, 208};  // fishlib.py back / flank / under
    float spawnDepth = 0.8f;  // the water a school of it starts in (SpawnDepth; deeper for the large ones)
    int weight = 1;           // its share of the schools (kinds)
};

// The kinds the zones' water holds (CL-546, owner Q-122: some schools nearer the surface, larger species, and a
// modest size increase where needed, so the schools show by their movement at play distance). fishlib.py's Gipat
// species; the lengths shown are its true lengths times the factor in each comment.
inline const std::vector<Species>& kinds() {
    static const std::vector<Species> all = [] {
        std::vector<Species> k;
        Species roach;  // 0.17 m x 1.75
        roach.length = 0.30f;
        roach.weight = 4;
        k.push_back(roach);
        Species rudd;  // 0.18 m x 1.75; the surface school: just under the top among the reeds
        rudd.name = "rudd";
        rudd.length = 0.315f, rudd.height = 0.30f, rudd.width = 0.11f;
        rudd.schoolMin = 5, rudd.schoolMax = 10;
        rudd.swimTop = 0.08f, rudd.swimBottom = 0.2f;
        rudd.back = {70, 76, 48}, rudd.flank = {198, 176, 108}, rudd.belly = {226, 214, 170};
        rudd.weight = 3;
        k.push_back(rudd);
        Species bream;  // 0.24 m x 1.5: a deep-bodied, larger lake fish, browsing near the top
        bream.name = "bream";
        bream.length = 0.36f, bream.height = 0.40f, bream.width = 0.10f;
        bream.schoolMin = 4, bream.schoolMax = 8;
        bream.swimTop = 0.12f, bream.swimBottom = 0.35f;  // nearer the top than fishlib's .3-.8 to show
        bream.back = {58, 60, 50}, bream.flank = {170, 162, 126}, bream.belly = {212, 202, 170};
        bream.spawnDepth = 1.0f;
        bream.weight = 2;
        k.push_back(bream);
        Species pike;  // 0.55 m x 1 (already large): alone, lurking near the top
        pike.name = "pike";
        pike.length = 0.55f, pike.height = 0.17f, pike.width = 0.10f;
        pike.schoolMin = 1, pike.schoolMax = 1;
        pike.swimTop = 0.1f, pike.swimBottom = 0.25f;
        pike.back = {46, 58, 34}, pike.flank = {104, 118, 62}, pike.belly = {214, 210, 176};
        pike.spawnDepth = 1.2f;
        pike.weight = 1;
        k.push_back(pike);
        return k;
    }();
    return all;
}
// The kind of a hash in 0..1 by the kinds' weights, the first that the water's depth allows (roach always does).
inline int kindFor(float pick, float depth) {
    const std::vector<Species>& k = kinds();
    int total = 0;
    for (const Species& s : k) total += s.weight;
    float at = pick * float(total);
    for (int i = 0; i < int(k.size()); ++i) {
        if ((at -= float(k[i].weight)) < 0) return depth >= k[i].spawnDepth ? i : 0;
    }
    return 0;
}

// ---- Body (fishmesh2.py FishMesh)
struct Vertex {
    P3 p;
    float u = 0;         // 0 at the snout, 1 at the tail's end: the wave's phase along the body
    uint8_t kind = 0;    // 0 body, 1 a median fin (dorsal, tail)
    std::array<uint8_t, 3> color{};
};
struct Mesh {
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
};
// The body's height along u: a sine rise to its fullest, a cosine fall to the narrow peduncle (prof, u = 0.84).
inline float profile(float u) {
    u = std::clamp(u, 0.0f, 1.0f);
    if (u < 0.3f) return std::sin(u / 0.3f * Pi * 0.5f);
    if (u < 0.84f) return 0.30f + 0.70f * 0.5f * (1.0f + std::cos(Pi * (u - 0.3f) / 0.54f));
    return 0.30f;
}
// fishlib.py paint's colours without the game's grain: a dark back, the flanks and a pale belly.
inline std::array<uint8_t, 3> shade(float up, const Species& s = Species()) {
    std::array<uint8_t, 3> out{};
    const float t = std::clamp(up, -1.0f, 1.0f);
    for (int i = 0; i < 3; ++i) {
        const float back = s.back[i], flank = s.flank[i], belly = s.belly[i];
        const float c = t >= 0 ? flank + (back - flank) * t : flank + (belly - flank) * -t;
        out[i] = uint8_t(std::lround(c));
    }
    return out;
}
// LOD0: 12 rings of 8, LOD1: 6 of 6 (fishmesh2.py LODS); stations half uniform, half cosine; the cross-section a
// superellipse of exponent 0.8; a dorsal fin and a forked tail as single-sided strips.
inline Mesh mesh(const Species& s, int lod) {
    const int rings = lod <= 0 ? 12 : 6, around = lod <= 0 ? 8 : 6;
    const float L = s.length, H = s.height * L, W = s.width * L;
    Mesh m;
    const auto add = [&m](P3 p, float u, uint8_t kind, std::array<uint8_t, 3> c) {
        m.vertices.push_back({p, u, kind, c});
        return uint32_t(m.vertices.size() - 1);
    };
    const auto xAt = [L](float u) { return L * (0.5f - u); };
    const auto paint = [&s](float up) { return shade(up, s); };
    const uint32_t snout = add({xAt(0), 0, 0}, 0, 0, paint(0));
    std::vector<float> stations;
    for (int i = 1; i <= rings; ++i) {
        const float k = float(i) / float(rings);
        stations.push_back(0.5f * k + 0.5f * (0.5f - 0.5f * std::cos(Pi * k)));
    }
    const auto superellipse = [](float v) { return (v < 0 ? -1.0f : 1.0f) * std::pow(std::fabs(v), 0.8f); };
    for (const float u : stations) {
        const float h = profile(u);
        for (int j = 0; j < around; ++j) {
            const float a = Tau * float(j) / float(around);
            const float up = superellipse(std::sin(a));
            add({xAt(u), 0.5f * W * h * superellipse(std::cos(a)), 0.5f * H * h * up}, u, 0, paint(up));
        }
    }
    const auto ring = [around](int r, int j) { return uint32_t(1 + r * around + (j % around)); };
    for (int j = 0; j < around; ++j) m.indices.insert(m.indices.end(), {snout, ring(0, j + 1), ring(0, j)});
    for (int r = 0; r + 1 < rings; ++r)
        for (int j = 0; j < around; ++j)
            m.indices.insert(m.indices.end(), {ring(r, j), ring(r, j + 1), ring(r + 1, j), ring(r, j + 1), ring(r + 1, j + 1), ring(r + 1, j)});
    // The tail's end: a cap, then the fork.
    const uint32_t tail = add({xAt(1), 0, 0}, 1, 0, paint(0));
    for (int j = 0; j < around; ++j) m.indices.insert(m.indices.end(), {ring(rings - 1, j), ring(rings - 1, j + 1), tail});
    const std::array<uint8_t, 3> fin = paint(0.6f);
    const uint32_t upper = add({xAt(1) - 0.22f * L, 0, 0.18f * L}, 1.22f, 1, fin);
    const uint32_t notch = add({xAt(1) - 0.12f * L, 0, 0}, 1.12f, 1, fin);
    const uint32_t lower = add({xAt(1) - 0.22f * L, 0, -0.18f * L}, 1.22f, 1, fin);
    m.indices.insert(m.indices.end(), {tail, upper, notch, tail, notch, lower});
    // The dorsal fin on the back, from u .35 to .6.
    const float top = 0.5f * H * profile(0.45f);
    const uint32_t front = add({xAt(0.35f), 0, 0.5f * H * profile(0.35f)}, 0.35f, 1, fin);
    const uint32_t peak = add({xAt(0.42f), 0, top + 0.12f * L}, 0.42f, 1, fin);
    const uint32_t back = add({xAt(0.6f), 0, 0.5f * H * profile(0.6f)}, 0.6f, 1, fin);
    m.indices.insert(m.indices.end(), {front, peak, back});
    return m;
}

// ---- Swimming (fishmesh2.py pose): the lateral wave, strongest toward the tail.
enum class Gait : uint8_t { Idle, Swim, Dart };
inline float wave(float u, float t, Gait gait, float length, float speedLengths = 1.0f) {
    float f = 0.9f, amp = 0.028f;
    if (gait == Gait::Swim) {f = 2.4f * std::max(0.2f, speedLengths);amp = 0.085f;}
    else if (gait == Gait::Dart) {f = 6.0f;amp = 0.12f;}
    const float e = std::max(0.0f, (u - 0.15f) / 0.85f);
    const float env = 0.02f + e * e;
    return amp * length * env * std::sin(Tau * (0.95f * u - f * t));
}

// ---- Schooling and fleeing (behaviour.py, flee.py)
struct Fish {
    P3 pos;
    float heading = 0, speed = 0;
    float delay = 0;   // its reaction delay after the school is alarmed
    float burst = 0;   // seconds of its burst left
    float swim = 0.4f; // its depth under the surface
};
enum class Mood : uint8_t { Calm, Alarmed, Regroup };
struct School {
    Species species;
    int kind = 0;  // its index in kinds() (0 for a school of a species given by hand)
    std::vector<Fish> fish;
    P3 home;
    float surface = 0;  // the water's top (z)
    Mood mood = Mood::Calm;
    float quiet = 0, alarmed = 0;
    uint32_t seed = 1;
};
// The water's depth at a ground point (0 or less: dry ground).
using DepthAt = std::function<float(float x, float y)>;

inline float unit(uint32_t& seed) {
    seed = seed * 1664525u + 1013904223u;
    return float(seed >> 8) / float(1u << 24);
}
inline School spawn(const Species& s, P3 home, float surface, uint32_t seed) {
    School school;
    school.species = s;
    school.home = home;
    school.surface = surface;
    school.seed = seed ? seed : 1;
    const int n = s.schoolMin + int(unit(school.seed) * float(s.schoolMax - s.schoolMin + 1));
    for (int i = 0; i < std::min(n, s.schoolMax); ++i) {
        Fish f;
        const float a = unit(school.seed) * Tau, r = unit(school.seed) * 3.0f * s.length;
        f.pos = {home.x + r * std::cos(a), home.y + r * std::sin(a), home.z};
        f.heading = unit(school.seed) * Tau;
        f.speed = 1.8f * s.length;
        f.swim = s.swimTop + (s.swimBottom - s.swimTop) * unit(school.seed);
        school.fish.push_back(f);
    }
    return school;
}
inline float wrapAngle(float a) {
    while (a > Pi) a -= Tau;
    while (a < -Pi) a += Tau;
    return a;
}
// One step of dt seconds. Threats are the party's units (their ground points); reach is how near one scares the
// school (the ambient threat radius of that unit).
inline void step(School& s, float dt, const DepthAt& depth, const std::vector<P3>& threats, float reach) {
    if (dt <= 0 || s.fish.empty()) return;
    const float L = s.species.length;
    // The nearest threat to the school's middle.
    P3 mid;
    for (const Fish& f : s.fish) {mid.x += f.pos.x;mid.y += f.pos.y;}
    mid.x /= float(s.fish.size());
    mid.y /= float(s.fish.size());
    float nearest = 1e9f;
    P3 threat;
    for (const P3& t : threats) {
        const float d = std::hypot(t.x - mid.x, t.y - mid.y);
        if (d < nearest) {nearest = d;threat = t;}
    }
    const bool scared = nearest < reach;
    if (scared) {
        s.quiet = 0;
        if (s.mood == Mood::Calm) {
            s.mood = Mood::Alarmed;
            s.alarmed = 0;
            for (Fish& f : s.fish) {
                const float d = std::hypot(threat.x - f.pos.x, threat.y - f.pos.y);
                f.delay = std::min(0.3f, 0.03f * d) + 0.1f * unit(s.seed);
            }
        }
    } else if (s.mood != Mood::Calm && (s.quiet += dt) >= QuietSeconds) s.mood = Mood::Calm;
    if (s.mood == Mood::Alarmed && (s.alarmed += dt) > 0.4f + BurstSeconds) s.mood = Mood::Regroup;
    const std::vector<Fish> before = s.fish;
    for (size_t i = 0; i < s.fish.size(); ++i) {
        Fish& f = s.fish[i];
        float want = f.heading, wantSpeed = 1.8f * L, maxSpeed = 2.6f * L;
        // A C-start away from the threat once its delay is over.
        if (s.mood == Mood::Alarmed && f.delay > 0 && (f.delay -= dt) <= 0) {
            f.heading = std::atan2(f.pos.y - threat.y, f.pos.x - threat.x);
            f.burst = BurstSeconds;
            f.speed = 11.0f * L;
        }
        if (f.burst > 0) {
            f.burst -= dt;
            want = std::atan2(f.pos.y - threat.y, f.pos.x - threat.x);
            wantSpeed = maxSpeed = 11.0f * L;
        } else {
            // Separation within 1.5L, cohesion and alignment within 6L.
            float sx = 0, sy = 0, cx = 0, cy = 0, ax = 0, ay = 0;
            int neighbours = 0;  // not "near": windows.h defines near and far as empty macros
            for (size_t j = 0; j < before.size(); ++j) {
                if (j == i) continue;
                const float dx = before[j].pos.x - f.pos.x, dy = before[j].pos.y - f.pos.y, d = std::hypot(dx, dy);
                if (d < 1.5f * L && d > 1e-5f) {sx -= dx / d * 1.2f;sy -= dy / d * 1.2f;}
                if (d < 6.0f * L) {cx += dx;cy += dy;ax += std::cos(before[j].heading);ay += std::sin(before[j].heading);++neighbours;}
            }
            float vx = std::cos(f.heading), vy = std::sin(f.heading);
            if (neighbours) {vx += 0.8f * cx / float(neighbours) / (6.0f * L) + ax / float(neighbours) + sx;vy += 0.8f * cy / float(neighbours) / (6.0f * L) + ay / float(neighbours) + sy;}
            else {vx += sx;vy += sy;}
            // A calm school stays near home.
            const float hx = s.home.x - f.pos.x, hy = s.home.y - f.pos.y, hd = std::hypot(hx, hy);
            if (hd > Leash * 0.5f) {vx += hx / hd * (hd / Leash);vy += hy / hd * (hd / Leash);}
            want = std::atan2(vy, vx);
            if (s.mood == Mood::Regroup) maxSpeed = 4.5f * L;
        }
        // Look ahead: shallow water on one side turns the fish to the other (behaviour.py's probe at +-0.9 rad).
        const float probe = std::max(2.5f * L, 0.8f * f.speed);
        const float left = depth(f.pos.x + probe * std::cos(want + 0.9f), f.pos.y + probe * std::sin(want + 0.9f));
        const float right = depth(f.pos.x + probe * std::cos(want - 0.9f), f.pos.y + probe * std::sin(want - 0.9f));
        const float ahead = depth(f.pos.x + probe * std::cos(want), f.pos.y + probe * std::sin(want));
        if (ahead < MinDepth) want += left > right ? 0.9f : -0.9f;
        // Turning: at most speed / 1.5L radians a second (the minimum turn radius); the burst's C-start is the exception.
        const float turn = f.burst > 0 ? Pi : f.speed / (1.5f * L) * dt;
        f.heading = wrapAngle(f.heading + std::clamp(wrapAngle(want - f.heading), -turn, turn));
        f.speed += std::clamp(wantSpeed - f.speed, -25.0f * L * dt, 25.0f * L * dt);
        f.speed = std::clamp(f.speed, f.burst > 0 ? 0.0f : 0.15f * L, maxSpeed);
        // Never into water shallower than HardDepth: slide along the shore, else stay and turn back.
        const float nx = f.pos.x + std::cos(f.heading) * f.speed * dt, ny = f.pos.y + std::sin(f.heading) * f.speed * dt;
        if (depth(nx, ny) >= HardDepth) {f.pos.x = nx;f.pos.y = ny;}
        else if (depth(nx, f.pos.y) >= HardDepth) f.pos.x = nx;
        else if (depth(f.pos.x, ny) >= HardDepth) f.pos.y = ny;
        else f.heading = wrapAngle(f.heading + Pi * 0.5f);
        // At its swim depth under the surface (above the bed), deeper while it flees.
        const float d = std::max(0.0f, depth(f.pos.x, f.pos.y));
        const float below = std::clamp(f.swim + (f.burst > 0 ? FleeDive : 0.0f), SurfaceMargin, std::max(SurfaceMargin, d - BedMargin));
        f.pos.z = s.surface - below;
    }
}

// ---- Schools around the camera (the ambient wildlife's cells): one possible school per 32 m cell, at the cell's
// deepest point when the water there is SpawnDepth deep, at most MaxSchools at once; a school far behind goes and its cell
// may admit one again later. Each cell's school is of one of kinds(), by the cell's hash and its water's depth, unless
// a species is given.
constexpr float Cell = 32.0f, Range = 42.0f, DropRange = 60.0f;
constexpr int MaxSchools = 3;
struct Waters {
    DepthAt depth;
    std::function<float(float x, float y)> surface;  // the water's top there
};
inline int64_t cellKey(int x, int y) { return (int64_t(x) << 32) ^ int64_t(uint32_t(y)); }
inline P3 cellAnchor(int x, int y, uint32_t seed) {
    uint32_t h = seed ^ (uint32_t(x) * 73856093u) ^ (uint32_t(y) * 19349663u);
    const float fx = unit(h), fy = unit(h);
    return {(float(x) + 0.125f + 0.75f * fx) * Cell, (float(y) + 0.125f + 0.75f * fy) * Cell, 0};
}
struct Shoal {
    std::vector<School> schools;
    std::set<int64_t> tried;
    int admitted = 0;
    void clear() {schools.clear();tried.clear();}
    void step(const Waters& w, P3 centre, float dt, const std::vector<P3>& threats, float reach, uint32_t seed, const Species* only = nullptr) {
        for (size_t i = schools.size(); i-- > 0;) {
            const P3 h = schools[i].home;
            if (std::hypot(h.x - centre.x, h.y - centre.y) > DropRange) schools.erase(schools.begin() + long(i));
        }
        for (auto it = tried.begin(); it != tried.end();) {
            const int x = int(*it >> 32), y = int(int32_t(uint32_t(*it)));
            const float cx = (float(x) + 0.5f) * Cell, cy = (float(y) + 0.5f) * Cell;
            it = std::hypot(cx - centre.x, cy - centre.y) > DropRange + Cell ? tried.erase(it) : std::next(it);
        }
        const int x0 = int(std::floor((centre.x - Range) / Cell)), x1 = int(std::floor((centre.x + Range) / Cell));
        const int y0 = int(std::floor((centre.y - Range) / Cell)), y1 = int(std::floor((centre.y + Range) / Cell));
        // The nearest cells first: the schools are where the camera looks.
        std::vector<std::pair<float, std::pair<int, int>>> cells;
        for (int x = x0; x <= x1; ++x)
            for (int y = y0; y <= y1; ++y)
                cells.push_back({std::hypot((float(x) + 0.5f) * Cell - centre.x, (float(y) + 0.5f) * Cell - centre.y), {x, y}});
        std::sort(cells.begin(), cells.end());
        for (const auto& [distance, xy] : cells) {
                if (int(schools.size()) >= MaxSchools) break;
                const int x = xy.first, y = xy.second;
                if (!tried.insert(cellKey(x, y)).second) continue;
                // The cell's deepest point on a 4 m grid, from a hashed offset (rivers and ponds are narrow).
                const P3 o = cellAnchor(x, y, seed);
                P3 a;
                float best = 0;
                for (int i = 0; i < 8; ++i)
                    for (int j = 0; j < 8; ++j) {
                        const float px = float(x) * Cell + std::fmod(o.x - float(x) * Cell + float(i) * 4.0f, Cell);
                        const float py = float(y) * Cell + std::fmod(o.y - float(y) * Cell + float(j) * 4.0f, Cell);
                        if (std::hypot(px - centre.x, py - centre.y) > Range) continue;
                        const float d = w.depth(px, py);
                        if (d > best) {best = d;a = {px, py, 0};}
                    }
                if (best < SpawnDepth) continue;
                const float top = w.surface(a.x, a.y);
                a.z = top;
                uint32_t h = seed ^ (uint32_t(x) * 2246822519u) ^ (uint32_t(y) * 3266489917u) ^ 0x9e3779b9u;  // both halves of the cell
                int kind = only ? 0 : kindFor(unit(h), best);
                for (size_t i = 0; only && i < kinds().size(); ++i)
                    if (only->name == kinds()[i].name) kind = int(i);  // one of the kinds, given by hand
                schools.push_back(spawn(only ? *only : kinds()[size_t(kind)], a, top, seed ^ uint32_t(cellKey(x, y) * 2654435761u)));
                schools.back().kind = kind;
                ++admitted;
            }
        for (School& school : schools) ei::fish::step(school, dt, w.depth, threats, reach);
    }
};

} // namespace ei::fish
