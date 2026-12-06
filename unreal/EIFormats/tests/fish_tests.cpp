#include "ei_test.h"
#include "../EIFormats_fish.h"
#include <string>
using namespace ei::fish;

namespace {
// A round lake 12 m across, 2 m deep in the middle, shoaling to its shore.
float Lake(float x, float y) { return 2.0f * (1.0f - std::hypot(x, y) / 6.0f); }
}

EI_TEST_CASE(testFishMesh, "CL-546: the fish body is the prototype's rings, a forked tail and a dorsal fin") {
    const Species roach;
    const Mesh m0 = mesh(roach, 0), m1 = mesh(roach, 1);
    // Snout, 12 rings of 8, the tail's end, 3 tail and 3 dorsal fin points; LOD1 6 rings of 6.
    CHECK(m0.vertices.size() == 1 + 12 * 8 + 1 + 6 && m1.vertices.size() == 1 + 6 * 6 + 1 + 6);
    for (const Mesh* m : {&m0, &m1}) {
        CHECK(m->indices.size() % 3 == 0);
        for (uint32_t i : m->indices) CHECK(i < m->vertices.size());
    }
    // The snout points along +x, the tail behind; it is no longer than the species and narrow at the peduncle.
    CHECK(m0.vertices[0].p.x == roach.length * 0.5f && m0.vertices[0].u == 0.0f);
    float minX = 1, maxZ = 0;
    for (const Vertex& v : m0.vertices) {minX = std::min(minX, v.p.x);if (v.kind == 0) maxZ = std::max(maxZ, v.p.z);}
    CHECK(minX < -roach.length * 0.5f && minX > -roach.length * 0.8f);
    CHECK(std::fabs(maxZ - 0.5f * roach.height * roach.length) < 1e-3f);
    CHECK(profile(0.84f) == 0.30f && profile(0.3f) > 0.99f);
    // A dark back and a pale belly, from the procedural gradient (no game artwork).
    CHECK(shade(1)[0] == 52 && shade(-1)[0] == 222 && shade(0)[1] == 184);
}

EI_TEST_CASE(testFishWave, "CL-546: the swim wave is near still at the head and widest at the tail") {
    const float L = 0.17f;
    float head = 0, tail = 0;
    for (int i = 0; i < 40; ++i) {
        const float t = i * 0.025f;
        head = std::max(head, std::fabs(wave(0.1f, t, Gait::Swim, L)));
        tail = std::max(tail, std::fabs(wave(1.0f, t, Gait::Swim, L)));
    }
    CHECK(head < 0.002f * L * 2 && tail > 0.08f * L && tail <= 0.085f * L * 1.03f);
    CHECK(std::fabs(wave(1.0f, 0.13f, Gait::Dart, L)) <= 0.12f * L * 1.03f);
}

EI_TEST_CASE(testFishSchool, "CL-546: a school keeps to deep water, scatters from the party and settles again") {
    const Species roach;
    School s = spawn(roach, {0, 0, 0}, 0, 7);
    CHECK(int(s.fish.size()) >= roach.schoolMin && int(s.fish.size()) <= roach.schoolMax);
    const DepthAt depth = Lake;
    // Calm for 20 s: never into water shallower than HardDepth, turning no faster than its turn radius allows.
    for (int i = 0; i < 1200; ++i) {
        const auto was = s.fish;
        step(s, 1.0f / 60.0f, depth, {}, 4.0f);
        for (size_t k = 0; k < s.fish.size(); ++k) {
            CHECK(Lake(s.fish[k].pos.x, s.fish[k].pos.y) >= HardDepth);
            const float turned = std::fabs(wrapAngle(s.fish[k].heading - was[k].heading));
            CHECK(turned <= was[k].speed / (1.5f * roach.length) / 60.0f + 1e-4f || turned == Pi * 0.5f);
            CHECK(s.fish[k].pos.z < 0 && s.fish[k].pos.z >= -std::max(0.0f, Lake(s.fish[k].pos.x, s.fish[k].pos.y)));
            CHECK(s.fish[k].pos.z >= -(roach.swimBottom + 1e-4f));  // near the surface, as the prototype's roach
        }
    }
    CHECK(s.mood == Mood::Calm);
    // The party walks up to the shore beside it: the school scatters away from it.
    P3 mid;
    for (const Fish& f : s.fish) {mid.x += f.pos.x / s.fish.size();mid.y += f.pos.y / s.fish.size();}
    const P3 party{mid.x + 3.0f, mid.y, 0};
    float before = 0;
    for (const Fish& f : s.fish) before += std::hypot(f.pos.x - party.x, f.pos.y - party.y);
    for (int i = 0; i < 60; ++i) step(s, 1.0f / 60.0f, depth, {party}, 4.0f);
    CHECK(s.mood != Mood::Calm);
    float after = 0, fastest = 0;
    for (const Fish& f : s.fish) {after += std::hypot(f.pos.x - party.x, f.pos.y - party.y);fastest = std::max(fastest, f.speed);}
    CHECK(after > before && fastest > 5.0f * roach.length);
    // The party goes away: after the quiet the school is calm and slow again.
    for (int i = 0; i < 600; ++i) step(s, 1.0f / 60.0f, depth, {{50, 50, 0}}, 4.0f);
    CHECK(s.mood == Mood::Calm);
    for (const Fish& f : s.fish) CHECK(f.speed <= 2.6f * roach.length + 1e-4f && Lake(f.pos.x, f.pos.y) >= HardDepth);
}

EI_TEST_CASE(testFishKinds, "CL-546: the water holds roach shown larger, a surface school and larger bream and pike") {
    // Owner, Q-122: some schools nearer the surface, larger species, and a modest size increase (1.5-2x) where needed.
    const std::vector<Species>& k = kinds();
    CHECK(k.size() == 4 && std::string(k[0].name) == "roach");
    const Species trueRoach;
    CHECK(k[0].length >= 1.5f * trueRoach.length && k[0].length <= 2.0f * trueRoach.length);
    int nearTop = 0, large = 0;
    for (const Species& s : k) {
        nearTop += s.swimBottom <= 0.35f;
        large += s.length >= 0.35f;
        CHECK(s.swimTop >= 0.08f && s.swimTop < s.swimBottom && s.schoolMin >= 1 && s.schoolMin <= s.schoolMax);
    }
    CHECK(nearTop >= 3 && large >= 2 && k[0].swimBottom > 0.5f);  // the roach stay deeper: not every school stands out
    // Each kind's body is its own size and colour, with the same vertex count (one mesh draws them all).
    const Mesh roach = mesh(k[0], 0), pike = mesh(k[3], 0);
    CHECK(roach.vertices.size() == pike.vertices.size() && roach.indices.size() == pike.indices.size());
    CHECK(roach.vertices[0].p.x == k[0].length * 0.5f && pike.vertices[0].p.x == k[3].length * 0.5f);
    CHECK(shade(1, k[3])[1] == 58 && shade(1, k[0])[1] == 66);
    // The large ones need deeper water: in 0.9 m only roach and rudd.
    for (int i = 0; i < 100; ++i) {
        const int deep = kindFor(float(i) / 100.0f, 3.0f), shallow = kindFor(float(i) / 100.0f, 0.9f);
        CHECK(deep >= 0 && deep < int(k.size()) && shallow <= 1);
    }
    // Deep water everywhere: walking the camera across it meets every kind, each school of its kind's body and
    // depth; a surface school swims within its band under the top.
    const Waters sea{[](float, float) { return 3.0f; }, [](float, float) { return 0.0f; }};
    Shoal open;
    std::set<int> seen;
    int surfaceChecked = 0;
    for (int i = 0; i < 400; ++i) {
        open.step(sea, {float(i) * 40, float(i % 7) * 40, 0}, 0.1f, {}, 4.0f, 9);
        for (const School& s : open.schools) {
            seen.insert(s.kind);
            CHECK(s.species.length == k[size_t(s.kind)].length && int(s.fish.size()) <= k[size_t(s.kind)].schoolMax);
            if (s.kind == 1)
                for (const Fish& f : s.fish) {
                    CHECK(f.pos.z <= -SurfaceMargin + 1e-4f && f.pos.z >= -(k[1].swimBottom + FleeDive + 1e-4f));
                    ++surfaceChecked;
                }
        }
    }
    CHECK(seen.size() == k.size() && surfaceChecked > 0);
    // A species given by hand keeps every school of it.
    Shoal only;
    only.step(sea, {0, 0, 0}, 0.1f, {}, 4.0f, 9, &trueRoach);
    for (const School& s : only.schools) CHECK(s.species.length == trueRoach.length && s.kind == 0);
    Shoal pikes;
    pikes.step(sea, {0, 0, 0}, 0.1f, {}, 4.0f, 9, &k[3]);
    CHECK(!pikes.schools.empty());
    for (const School& s : pikes.schools) CHECK(s.kind == 3 && s.fish.size() == 1);
}

EI_TEST_CASE(testFishShoal, "CL-546: schools start only in deep water near the camera, at most three, and go when far") {
    // Dry land with one lake 20 m across at (100, 100), 2 m deep.
    const Waters w{[](float x, float y) { return 2.0f * (1.0f - std::hypot(x - 100, y - 100) / 10.0f); }, [](float, float) { return 5.0f; }};
    Shoal shoal;
    shoal.step(w, {300, 300, 0}, 1.0f / 60.0f, {}, 4.0f, 11);
    CHECK(shoal.schools.empty());
    // Over the lake: any school admitted stands in its deep water.
    shoal.step(w, {100, 100, 0}, 1.0f / 60.0f, {}, 4.0f, 11);
    for (const School& s : shoal.schools) {
        CHECK(w.depth(s.home.x, s.home.y) >= SpawnDepth && s.surface == 5.0f);
        for (const Fish& f : s.fish) CHECK(f.pos.z < 5.0f);
    }
    CHECK(int(shoal.schools.size()) <= MaxSchools);
    // Deep water everywhere: never more than MaxSchools.
    const Waters sea{[](float, float) { return 3.0f; }, [](float, float) { return 0.0f; }};
    Shoal open;
    for (int i = 0; i < 30; ++i) open.step(sea, {float(i) * 10, 0, 0}, 0.1f, {}, 4.0f, 5);
    CHECK(int(open.schools.size()) == MaxSchools && open.admitted >= MaxSchools);
    // The camera leaves: the schools go.
    open.step(sea, {5000, 5000, 0}, 0.1f, {}, 4.0f, 5);
    for (const School& s : open.schools) CHECK(std::hypot(s.home.x - 5000, s.home.y - 5000) <= Range);
}
