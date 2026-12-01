#pragma once

#include "CoreMinimal.h"

class AEIPlayGameMode;
class FJsonObject;

// -EIPlayHireHere: the report of issue 198 as a smoke run. At 30 % of the run the first companion standing in the
// zone as an NPC (a unit named merc<N>) is hired, as its conversation does (GSSetVar(0, "apartyn<N>", 1)). At 55 %
// everything is taken off it, as the player can in the camp; at 65 % it is dismissed and at 80 % hired again.
// Fields: hire_here ("merc<N>:hired", "none" without such a unit), hire_here_kit_armors / _kit_weapons (what the NPC
// wore: its map record's kit), hire_here_armors / _weapons (its own, as the equipment screen and the figure read
// them, at 50 %), hire_here_rehired_armors / _rehired_weapons (at the end: an emptied companion stays empty).
namespace EIHireSmoke
{
void Tick(AEIPlayGameMode& Mode, float Elapsed, float PlaySeconds);
void Fields(FJsonObject& J);
}
