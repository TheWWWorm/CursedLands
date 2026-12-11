#pragma once

#include "CoreMinimal.h"

class AEIPlayGameMode;
class FJsonObject;

// -EIPlayFrameGenToggles=N (CL-163): the player's way of changing DLSS frame generation during play, N times.
// Each cycle waits until the field has run three seconds with generation in the state the option asks for (on and
// generating, or off), opens Esc > Options, clicks the frame generation row on the Display page as a player does
// (until the option flips), accepts, closes the menu and watches the next five seconds.
// Fields: fg_toggle_cycles (cycles finished), fg_toggle_log (per cycle: the row's name, the option before and after,
// the window mode actually shown five seconds later, and whether generation ran again), fg_toggle_generated (cycles
// whose "on" state reached actual generation).
// The report's crash ("changing the frame generation option also crashes often", experimental.11, display_mode 1)
// needs live DLSS-G: on this workstation the local RTX 30 test copy (docs/integrations/dlssg-sm86.md).
// -EIPlayUpscalerToDlss (UPS-8c444f1): once, chooses NVIDIA DLSS on the anti-aliasing and upscaling row through
// Esc > Options > Display as a player does, from the filter the options file stored. Fields: upscaler_flip_done,
// upscaler_flip_q_aa (stored filter), upscaler_flip_aa_before / _after (r.AntiAliasingMethod), upscaler_flip_rtx_upscaling,
// upscaler_flip_dlss (EIDlss::Enabled five seconds later), upscaler_flip_log.
namespace EIFrameGenSmoke
{
void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds);
void Fields(FJsonObject& J);
}
