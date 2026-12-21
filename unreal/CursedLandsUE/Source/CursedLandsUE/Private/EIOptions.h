#pragma once

#include "CoreMinimal.h"
#include "EIFormats_options.h"

class USoundWave;

// The player's options (GameData.options and its settings file; the Options
// screen's rows and key map, ei::options): read from -EIOptionsFile=<path>, else
// <Saved>/EIOptions.cfg ("name=value" lines), written by the screen's ✓.
// The volumes scale every sound of their kind at once (each wave's Volume:
// the effects, the music / movies / ending, the speech), the Screen rows go
// through UGameUserSettings (the window mode it keeps itself), show_fps draws
// the counter (AEIHUD), and a remake gameplay row written here overrides the
// project setting (UEIGameplaySettings; the command line still wins).
namespace EIOptions
{
enum class ESound : uint8 { Sfx, Stream, Voice };

FString Path();
const ei::options::Values& Values();
// A new installation's values on this platform (ei::options::platformDefaults: phones start without the costly effects).
ei::options::Values Defaults();
int32 Get(const char* Name);
// Ordinary preference, excluding immutable current-run rule overrides.
int32 Preference(const char* Name);
// Written in the player's file (a remake row then overrides the project setting).
bool IsSet(const char* Name);
void Override(const char* Name, int32& Value);
// One row while the screen is up: the live rows apply at once (not saved).
bool Set(const char* Name, int32 Value);
// The key actions the player changed from the defaults (engine key names).
const ei::options::KeyMap& Keys();
uint64 KeyRevision();
// A quick local preference (the view keys): kept and saved, nothing applied again.
bool Keep(const char* Name, int32 Value);
// confine_mouse: the pointer stays in the window while the game has focus (either seat's
// AEICampaignViewController::FieldMouseLock, FieldInputMode and FieldApplyMouse apply it, CL-386).
// ✓: every value kept, applied and saved, with the changed key actions when given.
void Preview(const ei::options::Values& Values);
// A mode selected from a launch override can already be in the file.
bool Commit(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys = nullptr, bool bDisplayModePicked = false);
// Explicit normal PT selection; ordinary Commit must not claim a legacy profile.
bool CommitPreset(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys = nullptr, bool bDisplayModePicked = false);
// A deliberate Screen > Lighting change may replace a saved Off preset.
bool CommitLegacyLighting(const ei::options::Values& InValues, const ei::options::KeyMap* ChangedKeys = nullptr, bool bDisplayModePicked = false);
FString CommitError();
// The volumes' gain (0..1) and the waves they scale.
float Gain(ESound Sound);
// volume_master as the audio device's primary volume, 0..1.
float MasterGain();
void Track(USoundWave* Wave, ESound Sound);
void ApplyVolumes();
// Brightness / contrast / gamma (gamma_ramp): the back buffer's pass over
// the whole window (EIScreenRamp), else the world's M_EIGamma volume (the 3D
// view), at every game world's begin play, when the rows change and on ✓.
void ApplyDisplay(class UWorld* World);
int32 DisplayApplied();
// True while the ramp runs as the back buffer's pass (the interface ramped too).
bool ScreenRamp();
// VSync and the frame-rate limit (UGameUserSettings); the window mode only when asked.
void ApplyScreen();
void ApplyDisplayMode(int32 Mode);
// CL-636: the stored display mode for the game window the engine is about to create (UEIGameInstance::Init runs before
// UGameEngine::CreateGameWindow). Before, the window took UGameUserSettings' own ini and a stored Fullscreen started
// borderless. A -windowed / -fullscreen launch still overrides it (ConditionallyOverrideSettings).
void StageLaunchDisplayMode();
int32 CurrentDisplayMode();
// The window as it is (0 windowed, 1 exclusive fullscreen, 2 borderless), whatever the option says.
int32 ActualWindowMode();
// Resolution (GameData.resolutions): the monitor's size and the common sizes
// that fit it; the file keeps the size (ei::options::resolutionCode).
TArray<FIntPoint> Resolutions();
// _apply_window: windowed, the chosen size (native: the window maximised);
// fullscreen, the screen's own size with the 3D view drawn at the chosen one.
void ApplyResolution();
// The 3D view's screen percentage (render_scale x the fullscreen factor),
// at every game world's begin play once either row is in the file.
void ApplyRenderScale();
float RenderScaleApplied();  // the last screen percentage set (0: none yet)
}
