#pragma once
// pt_target_fps (scene_raytrace.gd's PT frame budget) under -EIPtTuning: Unreal's dynamic resolution
// between 65 % and 100 % towards the chosen rendered frame rate, while the target applies.
#include "CoreMinimal.h"
class FJsonObject;
namespace EIPTFrameTarget
{
int32 Applied();  // the frame rate aimed at now, 0 when off
// The target asked for (0: off) put in force when the renderer lets a game setting write all four dynamic resolution
// values, read back as written; else the earlier values with their own priority. The target in force (AUD-5f07c76).
int32 ApplyTarget(int32 Want);
void Fields(FJsonObject& Out);
}
