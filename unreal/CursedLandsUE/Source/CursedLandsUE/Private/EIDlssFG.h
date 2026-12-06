#pragma once
// NVIDIA DLSS frame generation (platform/rtx_graphics.gd, rtx_frame_generation) through the
// Streamline plugins the NvRTX engine ships. A build without them (the stock engine) reports the
// row unavailable and changes nothing.
#include "CoreMinimal.h"
#include "EIFormats_dlssg.h"
class FJsonObject;
namespace EIDlssFG
{
ei::dlssg::Facts Facts();
// The row's translatable reason, or nullptr when it can be chosen.
const TCHAR* SelectionBlock(int32 DlssQuality = -1);
// Generation is requested for the current gameplay view.
bool Generating();
void SuspendForViewportChange();
// CL-163: generation has run in this session. The window then stays borderless until the next launch: a switch
// into or out of exclusive fullscreen under Streamline's swap-chain proxy crashed the RHI thread.
bool GeneratedThisSession();
// UPS-db36c3c: DLSS-G can run here now (this build, GPU, driver, Reflex and a DLSS mode: no support block).
bool CanGenerate();
float PresentedFps(int32* FrameCount = nullptr);
void Fields(FJsonObject& Out);
}
