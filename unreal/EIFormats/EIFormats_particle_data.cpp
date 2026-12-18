// Adapted from DoctorGester/ei-rebuild c3ea939bd808cd942564204e93573300daed00b6
// src/engine/particles/particle_data.cpp and particle_manager.cpp. MIT license in EIFormats_particle_data.h.
#include "EIFormats_particle_data.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace ei::effectdata {
namespace {

Vec3 operator+(Vec3 a, Vec3 b) { return {a.x+b.x,a.y+b.y,a.z+b.z}; }
Vec3 operator-(Vec3 a, Vec3 b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
float Length(Vec3 a) { return std::sqrt(a.x*a.x + a.y*a.y + a.z*a.z); }
void Normalize(Vec3& a, float length) {
    if (length > 0) a = {a.x/length,a.y/length,a.z/length};
}
Vec3 Cross(Vec3 a, Vec3 b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }

constexpr int kMaxLive = 16384;
constexpr int kMaxTries = 65536;

float& Value(std::vector<float>& values, SourceValue which) { return values[static_cast<int>(which)]; }

int Truncated(float value, int low, int high) {
    if (!(value > static_cast<float>(low))) return low;
    if (value >= static_cast<float>(high)) return high;
    return static_cast<int>(value);
}

std::uint8_t Channel(float value) { return static_cast<std::uint8_t>(Truncated(value, 0, 255)); }

Vec3 AnchorPosition(const State& state, int anchor) {
    if (anchor < 0) return {};
    const float* values = state.anchors[anchor].values + static_cast<int>(AnchorValue::PositionX);
    return {values[0], values[1], values[2]};
}

void WriteCarrier(const ParticleSource& s, std::vector<float>& v) {
    const Carrier state = s.attached ? s.carrier : Carrier{};
    Value(v, SourceValue::CarrierRadius) = state.radius;
    Value(v, SourceValue::CarrierZ) = state.z;
    Value(v, SourceValue::CarrierUnit) = state.unit ? 1.0f : 0.0f;
    Value(v, SourceValue::CarrierRunning) = state.unit && state.running ? 1.0f : 0.0f;
    Value(v, SourceValue::CarrierDead) = state.unit && state.dead ? 1.0f : 0.0f;
    const Vec3 axis = state.axis;
    Value(v, SourceValue::CarrierAxisX) = axis.x;
    Value(v, SourceValue::CarrierAxisY) = axis.y;
    Value(v, SourceValue::CarrierAxisZ) = axis.z;
    Value(v, SourceValue::CarrierBoundsRadius) = state.boundsRadius;
    Value(v, SourceValue::CarrierUnitRadius) = state.unit ? state.unitRadius : 0.0f;
    const Vec3 axisY = state.axisY;
    Value(v, SourceValue::CarrierAxisYX) = axisY.x;
    Value(v, SourceValue::CarrierAxisYY) = axisY.y;
    Value(v, SourceValue::CarrierAxisYZ) = axisY.z;
    const Vec3 left = state.unit ? state.leftFoot : s.origin;
    const Vec3 right = state.unit ? state.rightFoot : s.origin;
    Value(v, SourceValue::CarrierLeftFootX) = left.x;
    Value(v, SourceValue::CarrierLeftFootY) = left.y;
    Value(v, SourceValue::CarrierLeftFootZ) = left.z;
    Value(v, SourceValue::CarrierRightFootX) = right.x;
    Value(v, SourceValue::CarrierRightFootY) = right.y;
    Value(v, SourceValue::CarrierRightFootZ) = right.z;
}

// The values that change when the source lets go of its carrier.
void WriteAttachment(ParticleSource& s, State& state) {
    std::vector<float>& v = state.source;
    Value(v, SourceValue::Attached) = s.attached ? 1.0f : 0.0f;
    Value(v, SourceValue::OriginX) = s.origin.x;
    Value(v, SourceValue::OriginY) = s.origin.y;
    Value(v, SourceValue::OriginZ) = s.origin.z;
    WriteCarrier(s, v);
}

// A source value (SourceValue: size, height, growth, alpha, param, the spread box, the extent) written back to the
// source.
void WriteBack(ParticleSource& s, int which, float value) {
    switch (static_cast<SourceValue>(which)) {
    case SourceValue::Size: s.size = value; break;
    case SourceValue::Height: s.height = value; break;
    case SourceValue::Growth: s.growth = value; break;
    case SourceValue::Alpha: s.alpha = value; break;
    case SourceValue::Param: s.typeParam = value; break;
    case SourceValue::SpreadMinX: s.spreadMin.x = value; break;
    case SourceValue::SpreadMinY: s.spreadMin.y = value; break;
    case SourceValue::SpreadMinZ: s.spreadMin.z = value; break;
    case SourceValue::SpreadMaxX: s.spreadMax.x = value; break;
    case SourceValue::SpreadMaxY: s.spreadMax.y = value; break;
    case SourceValue::SpreadMaxZ: s.spreadMax.z = value; break;
    case SourceValue::ExtentX: s.extent.x = value; break;
    case SourceValue::ExtentY: s.extent.y = value; break;
    case SourceValue::ExtentZ: s.extent.z = value; break;
    default: break;
    }
}

// Update the source before particles read it again after detachment.
void ApplyActions(ParticleSource& s, State& state) {
    for (const int written : state.sourceWrites) WriteBack(s, written, state.source[written]);
    state.sourceWrites.clear();
    const bool detached = state.stopRequested || state.letGo;
    if (state.stopRequested) {
        state.stopRequested = false;
        s.Stop();
    }
    if (state.stopEmitting) {
        state.stopEmitting = false;
        s.emitting = false;
    }
    if (state.letGo) {
        state.letGo = false;
        s.attached = false;
    }
    if (detached) WriteAttachment(s, state);
}

// The source's values its expressions read, as the tick starts.
void WriteSource(ParticleSource& s, State& state) {
    std::vector<float>& v = state.source;
    Value(v, SourceValue::Size) = s.size;
    Value(v, SourceValue::Height) = s.height;
    Value(v, SourceValue::Growth) = s.growth;
    Value(v, SourceValue::Alpha) = s.alpha;
    Value(v, SourceValue::Param) = s.typeParam;
    Value(v, SourceValue::BaseSize) = s.baseSize;
    state.measured = false;
    Value(v, SourceValue::Attached) = s.attached ? 1.0f : 0.0f;
    Value(v, SourceValue::Distance) = s.distance;
    Value(v, SourceValue::MotionX) = s.motion.x;
    Value(v, SourceValue::MotionY) = s.motion.y;
    Value(v, SourceValue::MotionZ) = s.motion.z;
    Value(v, SourceValue::OriginX) = s.origin.x;
    Value(v, SourceValue::OriginY) = s.origin.y;
    Value(v, SourceValue::OriginZ) = s.origin.z;
    Value(v, SourceValue::Particles) = static_cast<float>(s.particles.size());
    Value(v, SourceValue::Index) = 0.0f;
    Value(v, SourceValue::Total) = static_cast<float>(state.total);
    Value(v, SourceValue::WindX) = s.windDirection.x;
    Value(v, SourceValue::WindY) = s.windDirection.y;
    Value(v, SourceValue::WindZ) = s.windDirection.z;
    Value(v, SourceValue::WindStrength) = s.windStrength;
    Value(v, SourceValue::ExtentX) = s.extent.x;
    Value(v, SourceValue::ExtentY) = s.extent.y;
    Value(v, SourceValue::ExtentZ) = s.extent.z;
    Value(v, SourceValue::TurnCos) = s.turnCos;
    Value(v, SourceValue::TurnSin) = s.turnSin;
    Value(v, SourceValue::Emitting) = s.emitting ? 1.0f : 0.0f;
    Value(v, SourceValue::SpreadMinX) = s.spreadMin.x;
    Value(v, SourceValue::SpreadMinY) = s.spreadMin.y;
    Value(v, SourceValue::SpreadMinZ) = s.spreadMin.z;
    Value(v, SourceValue::SpreadMaxX) = s.spreadMax.x;
    Value(v, SourceValue::SpreadMaxY) = s.spreadMax.y;
    Value(v, SourceValue::SpreadMaxZ) = s.spreadMax.z;
    Value(v, SourceValue::SideX) = s.side.x;
    Value(v, SourceValue::SideY) = s.side.y;
    Value(v, SourceValue::SideZ) = s.side.z;
    Value(v, SourceValue::UpX) = s.up.x;
    Value(v, SourceValue::UpY) = s.up.y;
    Value(v, SourceValue::UpZ) = s.up.z;
    Value(v, SourceValue::SunR) = s.sun.x;
    Value(v, SourceValue::SunG) = s.sun.y;
    Value(v, SourceValue::SunB) = s.sun.z;
    WriteCarrier(s, v);
}

// A particle's own values (`p.*`) as its update or emission reads them.
struct ParticleValues {
    float values[kParticleValues] = {};
    float& operator[](ParticleValue which) { return values[static_cast<int>(which)]; }
};

void WriteParticle(const Particle& p, ParticleValues& v) {
    v[ParticleValue::Age] = static_cast<float>(p.age);
    v[ParticleValue::Life] = static_cast<float>(p.life);
    v[ParticleValue::T] = p.life > 0 ? static_cast<float>(p.age) / static_cast<float>(std::int64_t(p.age) + p.life) : 1.0f;
    v[ParticleValue::PositionX] = p.pos.x;
    v[ParticleValue::PositionY] = p.pos.y;
    v[ParticleValue::PositionZ] = p.pos.z;
    v[ParticleValue::VelocityX] = p.velocity.x;
    v[ParticleValue::VelocityY] = p.velocity.y;
    v[ParticleValue::VelocityZ] = p.velocity.z;
    v[ParticleValue::Size] = p.size;
    v[ParticleValue::Alpha] = static_cast<float>(p.color >> 24);
    v[ParticleValue::ColorR] = static_cast<float>((p.color >> 16) & 0xFF);
    v[ParticleValue::ColorG] = static_cast<float>((p.color >> 8) & 0xFF);
    v[ParticleValue::ColorB] = static_cast<float>(p.color & 0xFF);
    v[ParticleValue::Frame] = static_cast<float>(p.frame);
    v[ParticleValue::Anchor] = static_cast<float>(p.state);
}

Env ParticleEnv(ParticleSource& s, const State& state, Particle& p, ParticleValues& values) {
    Env env = p.state >= 0 ? state.AnchorEnv(p.state, &s.random) : state.SourceEnv(&s.random);
    env.scopes[static_cast<int>(Scope::Particle)] = values.values;
    env.scopes[static_cast<int>(Scope::ParticleVar)] = p.vars;
    return env;
}

// The first kind whose `when` holds (-1: none).
int ChooseKind(ParticleSource& s, const State& state) {
    const Env env = state.SourceEnv(&s.random);
    for (std::size_t i = 0; i < state.record->particles.size(); ++i) {
        const Expr& when = state.record->particles[i].when;
        if (when.Empty() || when.Run(env) != 0.0f) return static_cast<int>(i);
    }
    return -1;
}

// One of the live anchors of `group` for a new particle (-1: none live).
int ChooseAnchor(ParticleSource& s, const State& state, int group, AnchorPick pick) {
    std::vector<int> live;
    for (std::size_t i = 0; i < state.anchors.size(); ++i)
        if (state.anchors[i].group == group && state.anchors[i].live) live.push_back(static_cast<int>(i));
    if (live.empty()) return -1;
    const std::uint32_t n = static_cast<std::uint32_t>(live.size());
    switch (pick) {
    case AnchorPick::Random: return live[s.random.Next() % n];
    case AnchorPick::First: return live[0];
    case AnchorPick::Cycle: break;
    }
    return live[static_cast<std::uint32_t>(state.total) % n];
}

std::uint32_t Rgb(const ParticleKind& kind, const Env& env, std::uint32_t current) {
    if (kind.color.Empty()) return current & 0xFFFFFFu;
    const Vec3 rgb = kind.color.RunVector(env, {});
    return std::uint32_t{Channel(rgb.x)} << 16 | std::uint32_t{Channel(rgb.y)} << 8 | Channel(rgb.z);
}

// The live anchor of `group` numbered `number` (wrapped by the live count; -1: none live).
int NumberedAnchor(const State& state, int group, float number) {
    std::vector<int> live;
    for (std::size_t i = 0; i < state.anchors.size(); ++i)
        if (state.anchors[i].group == group && state.anchors[i].live) live.push_back(static_cast<int>(i));
    if (live.empty()) return -1;
    const int n = static_cast<int>(live.size());
    const int at = Truncated(number, std::numeric_limits<int>::min() / 2, std::numeric_limits<int>::max() / 2) % n;
    return live[at < 0 ? at + n : at];
}

// A new particle's vars started, in order.
void StartVars(const ParticleKind& kind, const Env& env, Particle& p) {
    for (const Var& var : kind.vars) Store(p.vars + var.slot, var.width, var.start.RunLanes(env));
}

// What EmitKind made.
enum class Emitted { None, Kept, Dropped };

// A particle's spawn point written to its values (`p.spawn`).
void WriteSpawn(const Vec3& point, ParticleValues& values) {
    values[ParticleValue::SpawnX] = point.x;
    values[ParticleValue::SpawnY] = point.y;
    values[ParticleValue::SpawnZ] = point.z;
}

// Where a kind's `position` is measured from outside world space: the source's origin in source space, its anchor's
// place in anchor space.
Vec3 SpaceOrigin(const ParticleSource& s, const State& state, const ParticleKind& kind, int anchor) {
    if (kind.space == Space::Source) return s.origin;
    return s.origin + AnchorPosition(state, anchor);
}

// A particle of kind `kindIndex` (-1: the regular choice) at anchor `anchor` (-1: chosen by the kind) into `p`, its
// spawn's centre `place` when given (a dying particle's); the order of its parts is the order of its draws: lifetime,
// the spawn's point, vars, the anchor by its number, position, velocity, size, colour, frame, then `drop`.
Emitted EmitKind(ParticleSource& s, Particle& p, int kindIndex, int anchor, int index, const Vec3* place = nullptr) {
    State& state = s.data;
    if (kindIndex < 0) kindIndex = ChooseKind(s, state);
    if (kindIndex < 0) return Emitted::None;
    const ParticleKind& kind = state.record->particles[kindIndex];
    const bool numbered = !kind.anchorIndex.Empty();
    if (numbered) anchor = -1;
    else if (kind.anchor >= 0 && (anchor < 0 || state.anchors[anchor].group != kind.anchor))
        anchor = ChooseAnchor(s, state, kind.anchor, kind.pick);
    if (kind.anchor >= 0 && anchor < 0 && !numbered) return Emitted::None;
    if (kind.anchor < 0) anchor = -1;

    p.kind = kindIndex;
    p.state = anchor;
    p.age = 0;
    p.velocity = {};
    p.drift = {};
    for (float& var : p.vars) var = 0.0f;
    p.frame = 0;
    p.frameTimer = 0;
    p.color = 0xFFFFFFFFu;
    p.size = s.size;
    p.pos = s.origin;

    ParticleValues values;
    values[ParticleValue::Anchor] = static_cast<float>(anchor);
    values[ParticleValue::Index] = static_cast<float>(index);
    Env env = ParticleEnv(s, state, p, values);
    p.life = Truncated(kind.lifetime.Run(env, 1.0f), 1, std::numeric_limits<int>::max());
    values[ParticleValue::Life] = static_cast<float>(p.life);
    const Vec3 offset = kind.spawn.RunVector(env, {});
    WriteSpawn(offset, values);
    StartVars(kind, env, p);
    if (numbered) {
        anchor = NumberedAnchor(state, kind.anchor, kind.anchorIndex.Run(env));
        if (anchor < 0) return Emitted::None;
        p.state = anchor;
        values[ParticleValue::Anchor] = static_cast<float>(anchor);
        env = ParticleEnv(s, state, p, values);
    }

    const Vec3 centre = place ? *place : anchor >= 0 ? s.origin + AnchorPosition(state, anchor) : s.origin;
    // The default place first: a position's start reads it as p.position (a tick alone then starts by one step from it).
    p.pos = offset + centre;
    const Vec3 origin = kind.space == Space::World ? Vec3{} : SpaceOrigin(s, state, kind, anchor);
    if (!kind.position.Empty()) {
        WriteParticle(p, values);
        const Vec3 at = kind.position.RunVector(env, {});
        p.pos = kind.space == Space::World ? at : origin + at;
    }
    if (kind.space != Space::World) p.drift = p.pos - origin;
    WriteParticle(p, values);

    p.velocity = kind.velocity.RunVector(env, {});
    WriteParticle(p, values);

    p.size = kind.sizeStart.Run(env, s.size);
    const std::uint32_t alpha = Channel(kind.alphaStart.Run(env, 255.0f));
    p.color = alpha << 24 | Rgb(kind, env, kind.rgb);
    // Past the grid it stays (the update's step wraps or holds it by the mode; drawn as the first frame meanwhile).
    p.frame = Truncated(kind.frameStart.Run(env, 0.0f), 0, std::numeric_limits<int>::max());
    p.frameTimer = Truncated(kind.frameDelay.Run(env, 0.0f), 0, std::numeric_limits<int>::max());
    if (!kind.drop.Empty() && kind.drop.Run(env) != 0.0f) return Emitted::Dropped;
    if (s.hooks && !s.hooks->ParticleHook(s, p, origin, index)) return Emitted::Dropped;
    if (state.total < std::numeric_limits<int>::max()) ++state.total;
    return Emitted::Kept;
}

// What the actions of an emission's reactions did, at once (the emission's later tries and particles see it).
void ApplyEmissionActions(ParticleSource& s, State& state) {
    ApplyActions(s, state);
    if (state.ended) s.emitting = s.keepAlive = false;
    state.sawEmitting = s.emitting;
    Value(state.source, SourceValue::Emitting) = state.sawEmitting ? 1.0f : 0.0f;
}

// Before a particle of the emission: the "before_emit" reactions.
void BeforeEmission(ParticleSource& s, State& state) {
    if (!state.record->beforeEmit) return;
    state.BeforeEmission(s.random);
    ApplyEmissionActions(s, state);
}

void SavePrevious(Particle* p) {
    p->prevPos = p->pos;
    p->prevColor = p->color;
    p->prevSize = p->size;
    p->prevFrame = p->frame;
}

void RestorePrevious(Particle* p) {
    p->pos = p->prevPos;
    p->frame = p->prevFrame;
    p->size = p->prevSize;
    p->color = p->prevColor;
}

// side = normalize(motion x (0, 0, 1)) (another perpendicular when that is degenerate),
// up = normalize(motion x side); both zero when the source barely moved.
void BuildBasis(ParticleSource& s) {
    const Vec3& m = s.motion;
    float distance = Length(m);
    s.distance = distance;
    if (distance <= 0.001f) {
        s.side = {};
        s.up = {};
        return;
    }
    // (0 - m.x, not -m.x: the same value, but +0 for m.x = 0.)
    s.side = {m.y, 0.0f - m.x, 0.0f};
    float length = Length(s.side);
    if (length < 1e-10f) {
        s.side = {m.y - m.z, -m.x, m.x};
        length = Length(s.side);
    }
    Normalize(s.side, length);
    s.up = Cross(m, s.side);
    Normalize(s.up, Length(s.up));
}

// One particle of `kind` moved (0: it dies).
int UpdateKind(ParticleSource& s, State& state, const ParticleKind& kind, Particle& p) {
    --p.life;
    if (p.age < std::numeric_limits<int>::max()) ++p.age;
    if (p.life <= 0) return 0;
    ParticleValues values;
    WriteParticle(p, values);
    const Env env = ParticleEnv(s, state, p, values);
    // The frame first: a particle past its last frame in `die` mode ends before it moves, as the originals'.
    if (!kind.frameTick.Empty()) {
        p.frame = Truncated(kind.frameTick.Run(env), 0, std::numeric_limits<int>::max());
    } else if (p.frameTimer > 0 && --p.frameTimer == 0) {
        if (p.frame < std::numeric_limits<int>::max()) ++p.frame;
        if (p.frame >= s.frameCount && kind.frameMode == FrameMode::Die) return 0;
        p.frameTimer = Truncated(kind.frameDelay.Run(env, 0.0f), 0, std::numeric_limits<int>::max());
    }
    if (p.frame >= s.frameCount) {
        switch (kind.frameMode) {
        case FrameMode::Loop: p.frame %= s.frameCount; break;
        case FrameMode::Hold: p.frame = s.frameCount - 1; break;
        case FrameMode::Die: return 0;
        case FrameMode::Free: break;   // kept past the grid (drawn as the first frame)
        }
    }
    for (const Var& var : kind.vars)
        if (!var.tick.Empty()) Store(p.vars + var.slot, var.width, var.tick.RunLanes(env));

    // The move: by the position's tick when given (from this tick's values), else by the velocity; then the velocity's
    // tick.
    const bool ticked = !kind.positionTick.Empty();
    const Vec3 next = kind.positionTick.RunVector(env, {});
    switch (kind.space) {
    case Space::World: p.pos = ticked ? next : p.pos + p.velocity; break;
    case Space::Source:
        p.drift = ticked ? next : p.drift + p.velocity;
        p.pos = s.origin + p.drift;
        break;
    case Space::Anchor:
        p.drift = ticked ? next : p.drift + p.velocity;
        p.pos = s.origin + AnchorPosition(state, p.state) + p.drift;
        break;
    }
    if (!kind.velocityTick.Empty()) p.velocity = kind.velocityTick.RunVector(env, {});

    if (!kind.sizeTick.Empty()) p.size = kind.sizeTick.Run(env);
    const std::uint32_t alpha = kind.alphaTick.Empty() ? p.color >> 24 : Channel(kind.alphaTick.Run(env));
    p.color = alpha << 24 | Rgb(kind, env, p.color);
    // The values this particle sets (the source's, the effect's vars, its anchor's): the next particles' updates and the
    // emission read them.
    for (const ParticleKind::Write& write : kind.writes) {
        const Lanes written = write.value.RunLanes(env);
        switch (write.to) {
        case ParticleKind::Write::To::Source:
            Store(&state.source[write.index], write.width, written);
            for (int k = 0; k < write.width; ++k) WriteBack(s, write.index + k, written.v[k]);
            break;
        case ParticleKind::Write::To::Var: Store(&state.vars[write.index], write.width, written); break;
        case ParticleKind::Write::To::AnchorVar:
            if (p.state >= 0) Store(&state.anchors[p.state].vars[write.index], write.width, written);
            break;
        }
    }

    if (!kind.kill.Empty() && kind.kill.Run(env) != 0.0f) return 0;
    // A jump: drawn at its new place this tick, not moving there from the old.
    if (!kind.jump.Empty() && kind.jump.Run(env) != 0.0f) {
        p.prevPos = p.pos;
        p.prevColor = p.color;
        p.prevSize = kind.jumpSize.Run(env, p.size);
    }
    return 1;
}

int UpdateData(ParticleSource& s, Particle& p) {
    State& state = s.data;
    if (p.kind < 0 || p.kind >= static_cast<int>(state.record->particles.size())) return 0;
    const ParticleKind& kind = state.record->particles[p.kind];
    int alive = UpdateKind(s, state, kind, p);
    if (alive && s.hooks) {
        const Vec3 origin = kind.space == Space::World ? Vec3{} : SpaceOrigin(s, state, kind, p.state);
        if (!s.hooks->ParticleHook(s, p, origin, -1)) alive = 0;
    }
    // Its death: its on_death actions, the particles at this tick's emission, the effects at once.
    if (!alive && !kind.onDeath.empty()) {
        ParticleValues values;
        WriteParticle(p, values);
        state.Died(kind, ParticleEnv(s, state, p, values), p.pos);
    }
    return alive;
}

void Keep(ParticleSource& s, Particle& p) {
    SavePrevious(&p);
    s.particles.push_back(p);
}

// Reactions to queued particles see the new particle. Reactions to a
// regular attempt run before insertion. Reaction children never recurse.
void Attempt(ParticleSource& s, int index, const Queued* request, bool react) {
    State& state = s.data;
    if (!request) Value(state.source, SourceValue::Index) = static_cast<float>(index);
    Value(state.source, SourceValue::Particles) = static_cast<float>(s.particles.size());
    Value(state.source, SourceValue::Total) = static_cast<float>(state.total);
    if (react) BeforeEmission(s, state);
    Particle p;
    const Emitted made = EmitKind(s, p, request ? request->kind : -1, request ? request->anchor : -1,
                                  index, request && request->placed ? &request->place : nullptr);
    if (made == Emitted::None) return;
    if (made == Emitted::Kept) {
        if (request) Keep(s, p);
        else if (state.record->once) s.emitting = state.sawEmitting = false;
    }
    if (react) {
        state.Emitted(s.random);
        ApplyEmissionActions(s, state);
        if (!state.queue.empty()) {
            auto children = std::move(state.queue);
            state.queue.clear();
            int childIndex = 0;
            for (const auto& child : children) {
                if (int(s.particles.size()) >= s.maxParticles) break;
                Attempt(s, childIndex++, &child, false);
            }
        }
    }
    if (!request && made == Emitted::Kept && int(s.particles.size()) < s.maxParticles) Keep(s, p);
}

void Emit(ParticleSource& s) {
    State& state = s.data;
    const Record& r = *state.record;
    const int rate = state.emitting ? Truncated(state.rate, 0, kMaxTries) : 0;
    const int chance = Truncated(state.chance, 0, 100);
    auto queue = std::move(state.queue);
    state.queue.clear();
    int index = 0;
    for (const auto& entry : queue) {
        if (int(s.particles.size()) >= s.maxParticles) break;
        Attempt(s, index++, &entry, true);
    }
    if (!s.emitting || (r.attach == Attach::AttachedOnly && !s.attached)) return;
    const int spacing = state.emitting && s.spacing > 0
        ? Truncated(std::round(s.distance / s.spacing), 0, kMaxTries) : 0;
    const int tries = std::max(spacing, std::min(kMaxTries, rate + std::min(kMaxTries, state.burst)));
    int emitted = 0;
    for (int i = 0; i < tries && int(s.particles.size()) < s.maxParticles; ++i)
        if (int(s.random.Next() % 100) < chance) Attempt(s, emitted++, nullptr, true);
    if (!emitted && chance > 50 && tries > 0 && int(s.particles.size()) < s.maxParticles)
        Attempt(s, 0, nullptr, true);
}

} // namespace

ParticleSource::ParticleSource(std::shared_ptr<const Record> r, std::uint32_t seed, Vec3 start)
    : data(r), random(seed), keepAlive(r->keepAlive), origin(start), spreadMin(r->spreadMin),
      spreadMax(r->spreadMax), extent(r->extent), spacing(r->spacing), size(r->size), height(r->height), growth(r->growth),
      alpha(r->alpha), typeParam(r->param), maxParticles(std::clamp(r->maxParticles, 0, kMaxLive)),
      frameCount(r->frames), world(data.inputs.size()) {
    WriteSource(*this, data);
    data.Create(random);
}

bool ParticleSource::SetInput(std::string_view name, Vec3 value, bool vector) {
    const auto* input = data.record->FindInput(name);
    if (!input || !std::isfinite(value.x) || !std::isfinite(value.y) || !std::isfinite(value.z)) return false;
    if (vector) {
        if (input->type != InputType::Vector) return false;
    } else {
        const auto held = input->Holds(value.x);
        if (!held) return false;
        value = {*held,0,0};
    }
    auto& w = world[input->slot];
    if (!w.set || w.value.x != value.x || w.value.y != value.y || w.value.z != value.z) {
        w.set = w.dirty = true;
        w.value = value;
    }
    return true;
}

int ParticleSource::FireEvent(std::string_view name, int total) {
    const auto* input = data.record->FindInput(name);
    if (!input || input->type != InputType::Event) return 0;
    auto& w = world[input->slot];
    const int previous = static_cast<int>(w.value.x);
    if (total == 0) total = previous + 1;
    if (total < 1 || total > 16777216) return 0;
    if (total > previous) {
        w.value.x = static_cast<float>(total);
        w.dirty = true;
    }
    return static_cast<int>(w.value.x);
}

// EI-Rebuild EffectParticle::ApplyInputs, shared by every seat.
void ParticleSource::ApplyInputs() {
    for (const Input& input : data.record->inputs) {
        auto& w = world[input.slot];
        if (!w.dirty) continue;
        w.dirty = false;
        if (input.type == InputType::Event) {
            const int total = static_cast<int>(w.value.x);
            for (int n=0; n<std::min(16,total-w.taken); ++n) data.Fire(input.name);
            w.taken = total;
        } else if (input.type == InputType::Vector) {
            data.SetVector(input.name,w.value.x,w.value.y,w.value.z);
        } else data.SetValue(input.name,w.value.x);
    }
}

void ParticleSource::Resize(float worldSize) {
    if (!(worldSize > 0) || !std::isfinite(worldSize) || baseSize == worldSize) return;
    const float factor = worldSize / baseSize;
    for (Vec3* v : {&spreadMin,&spreadMax}) {
        v->x *= factor;
        v->y *= factor;
        v->z *= factor;
    }
    size *= factor;
    height *= factor;
    spacing *= factor;
    baseSize = worldSize;
}

void ParticleSource::CopySprites(std::vector<fx::Particle>& out) const {
    out.clear();
    out.reserve(particles.size());
    auto valid = [](float n) { return std::abs(n) < 1000000.f; };
    for (const Particle& p : particles) {
        if (!valid(p.pos.x) || !valid(p.pos.y) || !valid(p.pos.z) || !valid(p.size) ||
            !valid(p.prevPos.x) || !valid(p.prevPos.y) || !valid(p.prevPos.z) || !valid(p.prevSize)) continue;
        auto& dst = out.emplace_back();
        dst.pos = p.pos;
        dst.prevPos = p.prevPos;
        dst.color = p.color;
        dst.prevColor = p.prevColor;
        dst.frame = p.frame;
        dst.prevFrame = p.prevFrame;
        dst.size = p.size;
        dst.prevSize = p.prevSize;
        dst.dead = p.dead;
    }
}

std::array<float, 4> ParticleSource::Cell(int frame) const {
    if (frame < 0 || frame >= frameCount) frame = 0;
    const int columns = data.record->columns;
    const float step = 1.f / columns;
    const float x = float(frame % columns), y = float(frame / columns);
    constexpr float inset = 1.f / 512.f;
    return {x*step+inset, 1.f-((y+1)*step-inset), (x+1)*step-inset, 1.f-(y*step+inset)};
}

void ParticleSource::Spawned() {
    if (!data.record->spawns && !hooks) return;
    WriteSource(*this, data);
    data.Spawned(random);
    if (hooks) hooks->Event(*this, "spawn", 1);
    ApplyEmissionActions(*this, data);
}

bool ParticleSource::Tick(Vec3 position) {
    ApplyInputs();
    motion = position - origin;
    origin = position;
    BuildBasis(*this);
    const bool stopped = data.sawEmitting && !emitting && !data.ended;
    if (stopped) data.Stopped();
    WriteSource(*this, data);
    if (hooks) hooks->BeforeStep(*this, stopped);
    data.Step(random);
    if (hooks) hooks->AfterStep(*this);
    ApplyEmissionActions(*this, data);
    // A dead particle keeps its last displayed frame for one tick.
    particles.erase(std::remove_if(particles.begin(), particles.end(),
                                   [](const Particle& p) { return p.dead; }), particles.end());
    for (Particle& p : particles) {
        SavePrevious(&p);
        if (!UpdateData(*this, p)) {
            p.dead = true;
            RestorePrevious(&p);
        }
    }
    Emit(*this);
    return !particles.empty() || (attached ? emitting : keepAlive);
}

} // namespace ei::effectdata
