#pragma once

#include "CoreMinimal.h"
#include "EIFormats_spells.h"

struct FEISavedEffect;
struct FEISavedUnit;

// A saved unit's magic effects, read the one way RestoreState reads them.
namespace EISavedEffects
{
// The live copy a saved entry restores to.
ei::spells::Buff Buff(const FEISavedEffect& E);
// The record's effects end (a trip, a co-op snapshot of the player's own hero): SaveState wrote the maximum health
// with the strength / weakness factor in it, so the factor leaves the maximum with them (PAR-4dc5180). Without it
// the next restore took the buffed maximum as the hero's own: Strength's +50% (or Weakness's loss) for good.
void Drop(FEISavedUnit& Row);
}
