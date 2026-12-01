#pragma once
#include <cstdint>
#include <array>

namespace ei { namespace grass_history {
struct Frame {
    std::uint64_t tick=0;
    std::uint32_t scene=0;
    bool operator==(const Frame& b) const { return tick==b.tick && scene==b.scene; }
    bool operator!=(const Frame& b) const { return !(*this==b); }
};
struct Plan {
    bool latch=false, promoteState=false, promotePressure=false;
    bool uploadPressure=false, seedPrevious=false;
};
// Immutable CPU upload snapshots; History's existing Plan is the only
// lifecycle authority. No GPU current->previous copy is needed for64B state.
using State = std::array<float,16>;
static_assert(sizeof(State)==64,"Grass state is exactly fourfloat4 slots");
struct StatePair {
    State current{}, previous{};
    void latch(const Plan& plan, State incoming) {
        if(!plan.latch) return;
        if(plan.seedPrevious) previous=incoming;
        else if(plan.promoteState) previous=current;
        current=incoming;
    }
};
// Used by the production render-command bridge, not by a GT clock/ticker.
// Current remains immutable throughout all draws of one actual main family.
// A successful graph only marks it committed: promotion happens before NEXT
// family's draws, so a duplicate/second eye still sees the same A -> B pair.
struct History {
    Frame active;
    std::uint64_t currentPressure=0, previousPressure=0;
    bool initialized=false, valid=false, committed=false;
    Plan begin(Frame frame,std::uint64_t pressure,bool reset) {
        if(initialized && frame==active) return {};
        Plan p;
        p.latch=true;
        const bool seed=!valid || reset;
        p.promoteState=!seed && committed;
        p.promotePressure=p.promoteState && currentPressure!=previousPressure;
        if(p.promoteState) previousPressure=currentPressure;
        p.uploadPressure=!initialized || pressure!=currentPressure;
        currentPressure=pressure;
        p.seedPrevious=seed;
        if(seed) { previousPressure=pressure; valid=false; }
        active=frame;
        initialized=true;
        committed=false;
        return p;
    }
    bool complete(Frame frame) {
        if(!initialized || frame!=active || committed) return false;
        valid=committed=true;
        return true;
    }
};
}} // namespace ei::grass_history
