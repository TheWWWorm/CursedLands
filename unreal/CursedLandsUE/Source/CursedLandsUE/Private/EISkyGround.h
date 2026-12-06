#pragma once
// When the daylight takes a new sky capture (AUD-d427e64). The capture's lower hemisphere carries the path tracer's
// ground term as a share of its fill (ei::gfx::pathSky ground / fill), and the engine applies that colour only in a
// capture; the regular sky tint scales both hemispheres and keeps the share. The ambient-based rule alone recaptured a
// Gipat day five times, so at 22.25 h the ground kept 4.97 h's share (red 0.090 against 0.136). Godot recomputes the
// ground with the current palette, so under path tracing a capture is also taken when that share has drifted.
#include "EIFormats_gfx.h"
#include <array>
#include <cmath>

namespace EISkyGround
{
// The ground's share of the fill, per channel; it depends on the sun's day factor and the sky's tint, not on the
// ambient's level (both terms scale with it).
inline std::array<float, 3> Share(const ei::gfx::PathSky& Sky)
{
	std::array<float, 3> Out{};
	for (size_t C = 0; C < 3; ++C) Out[C] = Sky.ground[C] / std::fmax(Sky.fill[C], 1e-4f);
	return Out;
}

// Relative drift of the share at which the ground is recaptured: about 2 % of a dark surface's light (the ground is
// at most an eighth of the fill), below what the eye separates, at a few more captures around dawn and dusk.
constexpr float ShareTolerance = 0.08f;

inline bool ShareDrifted(const std::array<float, 3>& Captured, const std::array<float, 3>& Now)
{
	for (size_t C = 0; C < 3; ++C)
		if (std::fabs(Now[C] - Captured[C]) > ShareTolerance * std::fmax(Captured[C], 1e-4f)) return true;
	return false;
}

// The whole admission rule: a change of mode, the ambient's own rule (ei::gfx::skyRecapture), or under path tracing a
// drifted ground share.
inline bool Recapture(int Captures, bool bModeChanged, const std::array<float, 3>& CapturedAmbient, const std::array<float, 3>& NowAmbient,
	bool bPathSky, const std::array<float, 3>& CapturedShare, const std::array<float, 3>& NowShare)
{
	return bModeChanged || ei::gfx::skyRecapture(Captures, CapturedAmbient, NowAmbient)
		|| (bPathSky && ShareDrifted(CapturedShare, NowShare));
}
}
