#pragma once

#include "CoreMinimal.h"

// Script spell events share the stock spell cue transport. Origin and At are
// world endpoints. CastPoint carries the three parameters of the requested cue.
namespace EISpellScriptCue
{
	constexpr int32 MissileLoop = 143, MissileLight = 144;
	constexpr int32 SoundLoop = 139, DropLoop = 140, LoopVelocity = 141, MovingSound = 142;
	inline bool IsLoop(int32 Part) { return Part == MissileLoop || Part == SoundLoop || Part == DropLoop || Part == LoopVelocity; }
	constexpr int32 Light = 136, DropLight = 137, LightVelocity = 138;
	inline bool IsLight(int32 Part) { return Part == MissileLight || Part == Light || Part == DropLight || Part == LightVelocity; }
	constexpr int32 DropBolt = 135;
	constexpr int32 Bolt = 8;   // width, lifetime in ticks, demon
	constexpr int32 Sound = 16; // volume, hearing, reserved
	constexpr int32 Particle = 32, Drop = 64, FreeParticle = 128, Missile = 129, Look = 130;
	constexpr int32 Scalar = 131, Vector = 132, Fire = 133, Velocity = 134;
	inline bool IsControl(int32 Part) { return Part >= Scalar && Part <= Velocity; }
	inline bool IsParticle(int32 Part) { return Part == Particle || Part == Drop || Part == FreeParticle || Part == Missile || Part == Look || IsControl(Part); }
	inline bool HasHandle(int32 Part) { return Part == Bolt || Part == DropBolt || IsLoop(Part) || IsLight(Part) || IsParticle(Part); }
	inline bool IsScript(int32 Part) { return Part == Sound || Part == MovingSound || HasHandle(Part); }
}

class UWorld;
class FJsonObject;
void EIReportCastLights(UWorld* World, FJsonObject& Out);
