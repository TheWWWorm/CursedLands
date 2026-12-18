#include "../EIFormats_particle_expr.h"
#include "ei_test.h"
#include <cstdlib>
#include <fstream>

namespace {
using namespace ei::effectdata;
Resolved particleName(std::string_view name) {
    using Kind = Resolved::Kind;
    if (name == "size") return {Kind::Value, Scope::Source, 0};
    if (name == "origin") return {Kind::Value, Scope::Source, 1, 0, 0, 3};
    if (name == "p.velocity") return {Kind::Value, Scope::Particle, 0, 0, 0, 3};
    if (name == "p.t") return {Kind::Value, Scope::Particle, 3};
    if (name == "p.age") return {Kind::Value, Scope::Particle, 4};
    if (name == "glow") return {Kind::Curve};
    if (name == "fade") return {Kind::Table};
    if (name == "mode") return {Kind::Value, Scope::Input, 0};
    if (name == "mode.storm") return {Kind::Constant, Scope::Source, 0, 1};
    if (name == "charge") return {Kind::Value, Scope::Input, 1};
    if (name == "p.spawn") return {Kind::Value, Scope::Particle, 5, 0, 0, 3};
    if (name == "p.size") return {Kind::Value, Scope::Particle, 8};
    if (name == "a.index") return {Kind::Value, Scope::Anchor, 0};
    if (name == "burst") return {Kind::Value, Scope::Input, 2};
    for (auto id : {"spin", "bursts", "pulses"})
        if (name == id) return {Kind::Value, Scope::SourceVar, 0};
    for (auto id : {"total", "emitting", "count", "age", "stage_age"})
        if (name == id) return {Kind::Value, Scope::Source, 4};
    return {};
}

EI_TEST_CASE(testParticleExpr, "EI-Rebuild particle motion, curves and stage inputs") {
    std::string error;
    auto compile = [&](const char* text) {
        auto expr = Compile(text, particleName, &error);
        if (expr.Empty()) std::printf("%s: %s\n", text, error.c_str());
        CHECK(!expr.Empty());
        return expr;
    };
    float source[] = {0.8f, 4, 5, 6, 1}, particle[] = {1, 2, 3, 0.25f, 2, 3, 1, 2, .5f};
    float input[] = {1, 0.5f, 0}, spin = .35f, index = 1;
    std::vector<Curve> curves = {{{0, 0.5f, 1}, {0, 200, 0}}};
    std::vector<std::vector<float>> tables = {{0, 140, 230, 255}};
    Env env;
    env.scopes[int(Scope::Source)] = source;
    env.scopes[int(Scope::Particle)] = particle;
    env.scopes[int(Scope::Input)] = input;
    env.curves = &curves;
    env.tables = &tables;
    env.scopes[int(Scope::Anchor)] = &index;
    env.scopes[int(Scope::SourceVar)] = &spin;
    env.ground = [](float x, float y) { return x + y; };
    auto velocity = compile("p.velocity * 0.88 + vec3(0, 0, -0.002)").RunVector(env, {});
    CHECK(near(velocity.x, .88f) && near(velocity.y, 1.76f) && near(velocity.z, 2.638f));
    auto ground = compile("on_ground(origin, 0.05)").RunVector(env, {});
    CHECK(near(ground.z, 9.05f));
    CHECK(near(compile("glow(p.t)").Run(env), 100));
    CHECK(near(compile("fade[p.age]").Run(env), 230));
    auto rate = compile("(mode == mode.storm ? 12 : 6) + charge * 10");
    CHECK(rate.Run(env) == 17);
    input[0] = 0;
    CHECK(rate.Run(env) == 11);
    auto joined = Joined({compile("origin.yx"), compile("p.t > 0 ? 1 : 2")}, &error).RunVector(env, {});
    CHECK(joined.x == 5 && joined.y == 4 && joined.z == 1);
    IsaacRandom draws(17), reference(17);
    env.random = &draws;
    CHECK(compile("false && pick(16) || true").Run(env) == 1);
    CHECK(compile("pick(16)").Run(env) == float(reference.Next() % 16));
    CHECK(compile("range(6, 12)").Run(env) == reference.Range(6, 12));
    CHECK(near(compile("length(normalize(ball()))").Run(env), 1));
    CHECK(near(compile("length(circle(pi))").Run(env), 1));

    // Run the expression strings from the original mod when available.
    const char* root = std::getenv("EI_REBUILD_SHOWCASE");
    if (root && *root) {
        // In these fixtures all expressions contain punctuation or spaces.
        // Match counts against the TOML fields, so a missed expression fails.
        for (auto [file, count] : std::vector<std::pair<std::string,int>>{
                 {"ChainSpark",12}, {"ChainSparkCast",0}, {"ChainSparkHit",13},
                 {"ChainSparkShock",9}, {"showcase_aura",28}, {"showcase_hooks",15}}) {
            std::ifstream f(std::string(root) + "/Res/effects/" + file + ".effect.toml");
            CHECK(f.good());
            int evaluated = 0;
            for (std::string line; std::getline(f, line);) {
                line = line.substr(0, line.find('#'));
                for (auto pos = line.find('"'); pos != std::string::npos;) {
                    auto end = line.find('"', pos + 1);
                    if (end == std::string::npos) break;
                    auto value = line.substr(pos + 1, end - pos - 1);
                    pos = line.find('"', end + 1);
                    if (value.find_first_of(" ()![") == std::string::npos) continue;
                    auto expr = compile(value.c_str());
                    const auto lanes = expr.RunLanes(env);
                    for (float lane : lanes.v) CHECK(std::isfinite(lane));
                    ++evaluated;
                }
            }
            CHECK(evaluated == count);
        }
    }
}

EI_TEST_CASE(testParticleExprLimits, "EI-Rebuild particle expression bounds and invalid names") {
    for (auto text : {"p.missing", "vec3(1,2)", "vec4(1)+origin", "p.velocity.w", "unknown()", "fade[", "1 ? 2"}) {
        std::string error;
        CHECK(Compile(text, particleName, &error).Empty() && !error.empty());
    }
    CHECK(Compile(std::string(2000, '!') + "1", {}, nullptr).Empty());
    CHECK(Compile(std::string(2000, '(') + "0" + std::string(2000, ')'), {}, nullptr).Empty());
    CHECK(Compile(std::string(4097, '0'), {}, nullptr).Empty());
    CHECK(Joined({}, nullptr).Empty());
    CHECK(Joined(std::vector<Expr>(10, ConstantExpr(1)), nullptr).Empty());
    CHECK(Joined({Expr{}}, nullptr).Empty());
    CHECK(Compile("pick(1e30)", {}, nullptr).Run({}) == 0);
}
} // namespace
