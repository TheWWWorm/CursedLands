// Adapted from DoctorGester/ei-rebuild c3ea939bd808cd942564204e93573300daed00b6
// src/engine/particles/particle_data.cpp and particle_manager.cpp. MIT license in EIFormats_particle_data.h.
/*
MIT License

Copyright (c) 2026 DoctorGester

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
*/
#pragma once
#include "EIFormats_particle_record.h"

namespace ei::effectdata {

struct Particle {
    Vec3 pos{}, prevPos{}, velocity{}, drift{};
    float size = 0, prevSize = 0, vars[kParticleVars]{};
    int frame = 0, prevFrame = 0, frameTimer = 0, life = 0, age = 0, kind = -1, state = -1;
    std::uint32_t color = 0, prevColor = 0;
    bool dead = false;
};

// A snapshot supplied by the presenting seat, in game coordinates.
struct Carrier {
    bool unit = false, running = false, dead = false;
    Vec3 axis{}, axisY{}, leftFoot{}, rightFoot{};
    float boundsRadius = 0, unitRadius = 0, radius = 0.1f, z = 0;
};

struct ParticleSource;
struct Hooks {
    virtual ~Hooks() = default;
    virtual void Event(ParticleSource&, const char* name, int count) = 0;
    virtual void BeforeStep(ParticleSource&, bool stopped) = 0;
    virtual void AfterStep(ParticleSource&) = 0;
    // Negative index denotes update, non-negative denotes spawn.
    virtual bool ParticleHook(ParticleSource&, Particle&, Vec3 spaceOrigin, int index) = 0;
};

struct ParticleSource {
    // Requires a compiled record. Cosmetic draws never advance gameplay RNG.
    explicit ParticleSource(std::shared_ptr<const Record> record, std::uint32_t seed, Vec3 start = {});
    // World inputs are snapshots. A hook's local changes stand until a
    // different value arrives. Event totals survive save and seat replay.
    bool SetInput(std::string_view name, Vec3 value, bool vector);
    int FireEvent(std::string_view name, int total = 0);
    void Resize(float worldSize);
    void CopySprites(std::vector<fx::Particle>& out) const;
    std::array<float, 4> Cell(int frame) const;
    void Stop() { emitting = keepAlive = attached = false; }
    void Spawned();
    // Absolute position after following the carrier. Read effects, shakes and
    // scorches from data before the next tick clears this step's requests.
    bool Tick(Vec3 position);

    State data;
    std::unique_ptr<Hooks> hooks;
    IsaacRandom random;
    std::vector<Particle> particles;
    Carrier carrier;
    bool attached = false, emitting = true, keepAlive = false;
    Vec3 origin{}, motion{}, side{}, up{}, spreadMin{}, spreadMax{}, extent{}, windDirection{}, sun{};
    float distance = 0, windStrength = 0, turnCos = 0, turnSin = 0;
    float spacing, baseSize = 1, size, height, growth, alpha, typeParam;
    int maxParticles, frameCount;

private:
    struct WorldInput {
        Vec3 value{};
        bool set = false, dirty = false;
        int taken = 0;
    };
    std::vector<WorldInput> world;
    void ApplyInputs();
};

} // namespace ei::effectdata
