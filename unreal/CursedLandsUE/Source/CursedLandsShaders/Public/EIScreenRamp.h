#pragma once

#include "CoreMinimal.h"

// GameData._apply_display's screen layer: the original's hardware gamma ramp
// (brightness / contrast / gamma) over the whole window, the interface
// included. A full-screen pass on each window's back buffer after Slate has
// drawn it (FSlateRenderer::OnBackBufferReadyToPresent), with the ramp's
// clamp(clamp(c^e * k + off, 0, 1) + bright, 0, 1) on the stored (display)
// values. Not with HDR output (its back buffer is not display-referred).
namespace EIScreenRamp
{
// The ramp (bright, k, off, e); the identity ramp (0, 1, 0, 1) turns the pass off.
// Game thread; the first call hooks the renderer. False when it cannot run
// (no Slate renderer, a null RHI, HDR output): the caller ramps the 3D view instead.
CURSEDLANDSSHADERS_API bool Set(const FVector4f& Ramp);
CURSEDLANDSSHADERS_API bool Available();
// Back buffers ramped so far, and a PNG of the next ramped frame (smoke runs:
// engine screenshots are taken before the pass).
CURSEDLANDSSHADERS_API int32 Frames();
CURSEDLANDSSHADERS_API void Shot(const FString& Path);
}
