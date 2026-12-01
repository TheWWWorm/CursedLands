#pragma once
#include "CoreMinimal.h"
class AEIUnit;
// Test driver for the mod and import screens: -EIModScript=<file>, -EIModReport=<file>.
namespace EIModDriver
{
void Start();
bool CarrierEffect(const AEIUnit* Unit, int32 Type, FVector& Origin, int32& Particles);
bool HareEffectVisible(const AEIUnit* Hare, bool bBlast);
}
