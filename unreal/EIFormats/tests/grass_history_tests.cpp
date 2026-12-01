#include "../EIFormats_grass_history.h"
#include "ei_test.h"
#include <functional>

EI_TEST_CASE(testGrassRenderedHistory,"grass history promotes only a completed rendered packet") {
    using namespace ei::grass_history;
    History h;
    const auto a=h.begin({10,20},1,false);
    CHECK(a.latch && a.seedPrevious && a.uploadPressure && !a.promoteState);
    CHECK(!h.complete({10,19}));
    CHECK(h.complete({10,20}));
    CHECK(!h.complete({10,20}));
    const auto b=h.begin({11,21},2,false);
    CHECK(b.latch && b.promoteState && !b.promotePressure && b.uploadPressure && !b.seedPrevious);
    CHECK(h.previousPressure==1 && h.currentPressure==2);
    CHECK(h.complete({11,21}));
    const auto c=h.begin({12,22},2,false);
    CHECK(c.promoteState && c.promotePressure && !c.uploadPressure && !c.seedPrevious);
    CHECK(h.previousPressure==2 && h.currentPressure==2);
    CHECK(h.complete({12,22}));
    const auto d=h.begin({13,23},2,false);
    CHECK(d.promoteState && !d.promotePressure && !d.uploadPressure);
}

EI_TEST_CASE(testGrassAbortedHistory,"aborted candidate is never previous rendered pressure") {
    using namespace ei::grass_history;
    History h;
    h.begin({1,1},11,false);CHECK(h.complete({1,1}));
    h.begin({2,2},22,false); // Actual family did not execute: no complete callback.
    const auto c=h.begin({3,3},33,false);
    CHECK(c.latch && !c.promoteState && !c.promotePressure && c.uploadPressure);
    CHECK(h.previousPressure==11 && h.currentPressure==33);
    CHECK(!h.complete({2,2}));
    CHECK(h.complete({3,3}));
    const auto d=h.begin({4,4},33,false);
    CHECK(d.promoteState && d.promotePressure && h.previousPressure==33);
}

EI_TEST_CASE(testGrassDuplicateFamily,"duplicate family keeps the same A to B pair even after commit") {
    using namespace ei::grass_history;
    History h;
    h.begin({1,1},1,false);h.complete({1,1});
    h.begin({2,2},2,false);h.complete({2,2});
    const auto duplicate=h.begin({2,2},999,false);
    CHECK(!duplicate.latch && h.currentPressure==2 && h.previousPressure==1);
    CHECK(!h.complete({2,2}));
    const auto next=h.begin({2,3},2,false); // Another real family may share an engine tick.
    CHECK(next.latch && next.promotePressure && h.previousPressure==2);
}

EI_TEST_CASE(testGrassHistoryReset,"cut resize owner or resource reset seeds current without false velocity") {
    using namespace ei::grass_history;
    History h;
    h.begin({1,1},1,false);h.complete({1,1});
    const auto cut=h.begin({2,2},2,true);
    CHECK(cut.seedPrevious && !cut.promoteState && h.currentPressure==h.previousPressure && !h.valid);
    const auto afterAbort=h.begin({3,3},3,false);
    CHECK(afterAbort.seedPrevious && h.currentPressure==h.previousPressure);
    CHECK(h.complete({3,3}));
    History other;
    other.begin({3,3},777,false);
    CHECK(h.currentPressure==3 && other.currentPressure==777 && !other.valid);
    h=History{}; // Production does this on owner/resource replacement, before duplicate check.
    const auto replaced=h.begin({3,3},4,false);
    CHECK(replaced.latch && replaced.seedPrevious && h.previousPressure==4);
}

EI_TEST_CASE(testGrassUnrenderedInputs,"multiple pressure updates without a draw do not advance history") {
    using namespace ei::grass_history;
    History h;
    h.begin({1,1},1,false);h.complete({1,1});
    // Input generations2 and3 happened without any family: production never
    // calls begin from those game ticks or50ms pressure updates.
    const auto draw=h.begin({9,9},4,false);
    CHECK(draw.promoteState && h.previousPressure==1 && h.currentPressure==4);
    h.complete({9,9});
    const auto unchanged=h.begin({10,10},4,false);
    CHECK(unchanged.promotePressure && !unchanged.uploadPressure && h.previousPressure==4);
}

namespace {
ei::grass_history::State grassState(float value) {
    ei::grass_history::State state{};
    for(unsigned i=0;i<state.size();++i) state[i]=value+float(i)*.125f;
    return state;
}
}
EI_TEST_CASE(testGrassCpuStatePair,"grass state CPU pair preserves actual completed A to B inputs") {
    using namespace ei::grass_history;
    History h;StatePair pair;const auto a=grassState(1),b=grassState(2);
    pair.latch(h.begin({10,20},1,false),a);CHECK(pair.current==a && pair.previous==a);CHECK(h.complete({10,20}));
    const auto changed=h.begin({11,21},2,false);CHECK(changed.promoteState && !changed.seedPrevious);
    const auto pressureBefore=h.previousPressure;pair.latch(changed,b);
    CHECK(pair.current==b && pair.previous==a);CHECK(h.previousPressure==pressureBefore && h.currentPressure==2);CHECK(h.complete({11,21}));
    pair.latch(h.begin({12,22},2,false),b);CHECK(pair.current==b && pair.previous==b);
}
EI_TEST_CASE(testGrassCpuStateDuplicate,"grass CPU state duplicate does not replace either upload snapshot") {
    using namespace ei::grass_history;
    History h;StatePair pair;const auto a=grassState(1),b=grassState(2),unsubmitted=grassState(99);
    pair.latch(h.begin({1,1},1,false),a);CHECK(h.complete({1,1}));pair.latch(h.begin({2,2},2,false),b);CHECK(h.complete({2,2}));
    const auto duplicate=h.begin({2,2},999,false);pair.latch(duplicate,unsubmitted);CHECK(!duplicate.latch && pair.current==b && pair.previous==a);CHECK(!h.complete({2,2}));
    pair.latch(h.begin({2,3},2,false),b);CHECK(pair.current==b && pair.previous==b);
}
EI_TEST_CASE(testGrassCpuStateAborted,"grass CPU state abort retains last rendered previous until valid promotion") {
    using namespace ei::grass_history;
    History h;StatePair pair;const auto a=grassState(1),b=grassState(2),c=grassState(3),d=grassState(4);
    pair.latch(h.begin({1,1},11,false),a);CHECK(h.complete({1,1}));
    pair.latch(h.begin({2,2},22,false),b);CHECK(pair.previous==a && pair.current==b); // no graph completion
    const auto next=h.begin({3,3},33,false);CHECK(!next.promoteState && !next.seedPrevious);pair.latch(next,c);CHECK(pair.previous==a && pair.current==c);
    CHECK(!h.complete({2,2}));CHECK(h.complete({3,3}));pair.latch(h.begin({4,4},33,false),d);CHECK(pair.previous==c && pair.current==d);
}
EI_TEST_CASE(testGrassCpuStateReset,"grass CPU state cut resize owner resource resets seed independent snapshots") {
    using namespace ei::grass_history;
    History h;StatePair pair;const auto a=grassState(1),b=grassState(2),c=grassState(3);
    pair.latch(h.begin({1,1},1,false),a);CHECK(h.complete({1,1}));
    pair.latch(h.begin({2,2},2,true),b);CHECK(pair.current==b && pair.previous==b);
    pair.latch(h.begin({3,3},3,false),c);CHECK(pair.current==c && pair.previous==c);CHECK(h.complete({3,3}));
    h=History{};pair.latch(h.begin({3,3},4,false),a);CHECK(pair.current==a && pair.previous==a); // same key after resource replacement
    History other;StatePair otherPair;otherPair.latch(other.begin({3,3},7,false),b);CHECK(otherPair.current==b && otherPair.previous==b);CHECK(pair.current==a && pair.previous==a);
}
EI_TEST_CASE(testGrassDeferredGpuCopy,"grass immutable CPU uploads survive deferred current overwrite counterfactual") {
    using namespace ei::grass_history;
    const auto a=grassState(1),b=grassState(2);History h;StatePair pair;
    pair.latch(h.begin({1,1},1,false),a);CHECK(h.complete({1,1}));pair.latch(h.begin({2,2},1,false),b);CHECK(pair.previous==a && pair.current==b);
    // Counterfactual command model, NOT a claim about the installed D3D12
    // implementation: a deferred resource copy observes current after a
    // later overwrite. This reproduces the observed CPUprevA/GPUprevB result.
    State gpuCurrent=a,gpuPrevious=a;std::vector<std::function<void()>> commands;
    commands.push_back([&](){gpuPrevious=gpuCurrent;});gpuCurrent=b;
    for(auto& command:commands) command();CHECK(gpuPrevious==b && gpuCurrent==b);
    // Production uploads distinct immutable core arrays, never rereads the
    // mutable GPU current texture to construct the previous64B snapshot.
    commands.clear();gpuCurrent=a;gpuPrevious=a;
    commands.push_back([&,upload=pair.current](){gpuCurrent=upload;});
    commands.push_back([&,upload=pair.previous](){gpuPrevious=upload;});
    for(auto& command:commands) command();CHECK(gpuCurrent==b && gpuPrevious==a);
}

EI_TEST_CASE(testGrassCpuStateUnrenderedInputs,"grass CPU state advances on submitted family not intermediate updates") {
    using namespace ei::grass_history;
    History h;StatePair pair;const auto a=grassState(1),b=grassState(2),c=grassState(3),d=grassState(4);
    pair.latch(h.begin({1,1},1,false),a);CHECK(h.complete({1,1}));
    State incoming=b;incoming=c;incoming=d; // GT updates, no family yet.
    CHECK(pair.current==a && pair.previous==a);
    pair.latch(h.begin({9,9},4,false),incoming);CHECK(pair.current==d && pair.previous==a);CHECK(h.complete({9,9}));
    pair.latch(h.begin({10,10},4,false),incoming);CHECK(pair.current==d && pair.previous==d);
}
