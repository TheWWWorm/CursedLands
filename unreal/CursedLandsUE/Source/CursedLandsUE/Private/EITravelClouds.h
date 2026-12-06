#pragma once
// The route map's astral cloud opacity (AUD-cc46079): alpha = 1 - (248 / 255)^max(0, v - 119) for a cloud value v in
// 0..255. The map evaluated it with a pow for each of the 65,536 texels on every tick; the table holds it at a
// sixteenth of a value step and is interpolated, within a thousandth of the pow (the layers store it in eight bits).
#include "CoreMinimal.h"

namespace EITravelClouds
{
inline float ExactOpacity(float V)
{
	return 1.0f - FMath::Pow(248.0f / 255.0f, FMath::Max(0.0f, V - 119.0f));
}

inline float Opacity(float V)
{
	constexpr int32 Steps = 16, OpacityEntries = 256 * Steps + 2;
	static const TArray<float> Table = []
	{
		TArray<float> T;
		T.SetNumUninitialized(OpacityEntries);
		for (int32 I = 0; I < OpacityEntries; ++I) T[I] = ExactOpacity(float(I) / Steps);
		return T;
	}();
	const float At = FMath::Clamp(V, 0.0f, 256.0f) * Steps;
	const int32 I = FMath::Min(int32(At), OpacityEntries - 2);
	return FMath::Lerp(Table[I], Table[I + 1], At - float(I));
}
}
