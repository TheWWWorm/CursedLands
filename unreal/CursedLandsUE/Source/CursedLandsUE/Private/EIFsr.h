#pragma once
// AMD FSR upscaling and frame generation (platform/fsr_graphics.gd FsrGraphics), through AMD's
// optional plugin. Without the plugin the rows report unavailable and nothing else changes.
#include "CoreMinimal.h"
#include "EIFormats_fsr.h"
class FJsonObject;
namespace EIFsr
{
ei::fsr::Facts Facts();
// A row's translatable reason, or nullptr when it can be changed.
const TCHAR* SelectionBlock(const char* Name, int32 DlssQuality = -1, int32 FsrVersion = -1);
// A player row changed: applied before the option is stored (EIOptions::Set).
bool ApplyUpscaling(int32 Version, int32 Quality);
// The saved rows, at every begun world (a console variable is not kept by a level change).
void ApplySaved();
bool UpscalingActive();
bool Generating();
// FsrGraphics.campaign_gate's view (pause, focus, menus, loading, movies): DLSS frame generation
// shares it (option, supported and swapchain are left for the caller).
ei::fsr::Gate ViewGate();
// This session started with frame generation, so it has FSR's swap chain (CursedLandsEarly; it
// cannot appear later).
bool SwapChainActive();
// Frame generation was chosen after this session's swap chain was made.
bool RestartPending();
// The same for a value being chosen (the options screen's pending fsr_frame_generation).
bool RestartNeeded(int32 FrameGeneration);
// The swap chain's measured output rate while frames are generated, else a negative number.
float PresentedFps();
// The FPS counter's lines (frame_rate_meter.gd): the rendered rate, and the presented rate
// while frames are generated.
void Fields(FJsonObject& Out);
}
