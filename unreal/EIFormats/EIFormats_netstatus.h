#pragma once
// game/net_status.gd NetStatus: a co-op player's state line, as the host
// works it out each second and every player's list and base strip shows it
// (textslmp lmp_status_*; "lag" is the remake's «Connection problems»).
#include <cstdint>

namespace ei::netstatus {

enum class State : uint8_t { Connect = 0, Zone = 1, Base = 2, Camp = 3, Lag = 4 };

constexpr double Every = 1.0;      // STATUS_EVERY, seconds
constexpr int LagPing = 1000;      // ms

// _physics_process: "base" in a briefing zone (a village / the LMP base), else
// "zone"; a guest whose world is not loaded in the host's zone "connect", over a
// second of round trip "lag"; the host while loading "connect"; a player with a
// trader's screen open in a base "camp".
inline State state(bool host, bool brief, bool worldReady, bool peerLoaded, int pingMs, bool trading) {
    State s = brief ? State::Base : State::Zone;
    if (!host) {
        if (!peerLoaded || !worldReady) s = State::Connect;
        else if (pingMs > LagPing) s = State::Lag;
    } else if (!worldReady) {
        s = State::Connect;
    }
    if (s == State::Base && trading) s = State::Camp;
    return s;
}

// state_text: the textslmp key and the English fallback.
inline const char* key(State s) {
    switch (s) {
    case State::Zone: return "lmp_status_zone";
    case State::Base: return "lmp_status_base";
    case State::Camp: return "lmp_status_camp";
    case State::Connect: return "lmp_status_connect";
    default: return "";
    }
}
inline const char* fallback(State s) {
    switch (s) {
    case State::Zone: return "In zone";
    case State::Base: return "In base";
    case State::Camp: return "Trading";
    case State::Connect: return "Enters";
    default: return "Connection problems";
    }
}

// NetStatus row: the round trip a player's row shows; hidden (-1) while connecting or unknown (AUD-d2fbbfb).
inline int shownPing(State s, int pingMs) { return s == State::Connect || pingMs < 0 ? -1 : (pingMs > 9999 ? 9999 : pingMs); }
} // namespace ei::netstatus
