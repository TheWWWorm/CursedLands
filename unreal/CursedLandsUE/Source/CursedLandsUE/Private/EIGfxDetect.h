#pragma once
// The graphics test (gfx_detect.gd GfxDetect): on the first start, after a change
// of graphics card, or from Options, it steps down the tier ladder over the main
// menu's island until the measured frame cost fits, keeps that tier as the Detected
// preset, and restores the earlier settings when it is skipped or interrupted.
#include "CoreMinimal.h"
#include "EIFormats_graphics_options.h"
#include <string>
class UWorld;
class FJsonObject;
namespace EIGfxDetect {
// A test that died in a driver call: the rollback values go back before anything draws.
void Recover();
// The main menu, once built. Never under -unattended unless -EIGfxDetect asks for it.
void AutoStart(UWorld* World);
bool Start(UWorld* World,bool bManual);
bool Running();
// The detection record and this device's fingerprint: Options' Original look keeps the tier it went on over there
// (GfxDetect.original_look_record, AUD-c6d0338).
ei::gfx_presets::Record LoadDetectRecord();
bool SaveDetectRecord(const ei::gfx_presets::Record& Record);
std::string DetectFingerprint();
void Fields(FJsonObject& Out);
// The low-FPS watchdog (GfxDetect.Watchdog): counted in play, paused time left out. In a zone,
// on a device where the test chose the settings and they are still in force, about 20 s well
// below the target offer one tier down in a small notice at the top: Lower or Not now, once a
// session. It never changes anything by itself.
void WatchTick(UWorld* World,float Dt);
// A press at these window pixels; true when it went to one of the notice's words.
bool WatchClick(UWorld* World,float X,float Y);
void WatchFields(FJsonObject& Out);
// The measurement's VSync off and back (gfx_detect.gd saves and restores the real value), written at r.VSync's own
// priority: a Code-priority write outranked the option's later GameSetting writes (AUD-c5216a9).
int32 HoldVSyncOff();
void RestoreVSync(int32 Saved);
}
