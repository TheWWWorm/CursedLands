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
// The effects of `From` onto `To`, a record of the same hero without any (a freshly built body): they come with their
// factor on the maximum health (CL-973).
void Carry(const FEISavedUnit& From, FEISavedUnit& To);
// What a script's effect had put on the maxima, for a hero whose cast resumes with it and takes it back (CL-988).
void CarryScripted(const FEISavedUnit& From, FEISavedUnit& To);
}
