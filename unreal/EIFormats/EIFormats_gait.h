#pragma once
// The gait an order moves a unit at, from the original's order pipeline
// (CUnitServer::OrderMove 0x554740 queues the order with its double-click
// flag, TakeQueuedOrder 0x54a6e0 and SyncMoveModes 0x54a620 set the run
// request, the running gate 0x548520 runs a standing unit that is not
// refused; unit.gd gait_run / ai_combat_run). A unit runs while it stands
// and has the run gait (the requested gait 3: the HUD dial, the Z key or
// script Run), the order's double-click flag, or, outside the party, the
// combat flag an attack order sets (kept by a non-party unit). A script
// MoveToPoint (builtin 0x2) is a move order without the double-click flag:
// it runs exactly like a single click. Replayed from the original code by
// tools/tests/original_move_gait.py (fixtures/original_move_gait.json).

namespace ei {
namespace play {
inline bool orderRuns(bool standing, bool party, bool gaitRun, bool doubleClick, bool combatFlag) {
	return standing && (gaitRun || doubleClick || (!party && combatFlag));
}
// A hit's reaction (0x547890 with 0x550a80): a moving human gets its moving-hit rows and keeps walking; a
// moving non-human gets no rows at all (550a80 returns for param_4 without param_3 outside race 0x32), so it
// neither flinches nor stops; a standing unit of any race flinches (AUD-3e1d038).
inline bool hitReacts(bool human, bool moving) { return human || !moving; }
}  // namespace play
}  // namespace ei
