#pragma once

#include "CoreMinimal.h"

class AEIPlayGameMode;
class FJsonObject;

// -EIPlayMarksPause (with -EIPlayStill): the report of issue 185 as a smoke run. At 25 % of the run the party is
// ordered to a point a few metres away with the world running; seven real seconds later the game is paused and
// the party is ordered again, and the pause is held for seven real seconds more.
// Fields: marks_pause_step (5: the whole run), marks_free_start / marks_free_end (the order's marks alive 0.3 s
// and 7 s after the order with the world running), marks_pause_start / marks_pause_end (the same in the pause).
// The marks are interface: they fade on the real clock, in a pause as they do out of it.
// The camera in the same pause (issue 177): at +7.3 s the wheel zooms out six notches; pause_zoom_target_cm is the
// distance asked for and pause_zoom_eye_cm the eye's distance from the look-at point at the pause's end.
namespace EIMarksPauseSmoke
{
void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds);
void Fields(FJsonObject& J);
}
