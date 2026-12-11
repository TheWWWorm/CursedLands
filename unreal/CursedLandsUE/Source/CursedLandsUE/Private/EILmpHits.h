// PAR-ab8744c: game.exe's TakeHit (0x553f40) lands a hit only when the victim has no human player, or (its player is
// not in god mode and) the source has none or is the same player; otherwise it returns 0 with no damage, hostility or
// notice. So in the original's multiplayer one human's units do not hurt another's. LMP follows it; co-op seats are
// one company and hurt each other like one player's own spells (owner, Q-163), so the rule asks EILmp::Active.
#pragma once

#include "CoreMinimal.h"

class AEIUnit;

namespace EILmp
{
// The human player a unit belongs to: 0 the host's hero and followers, a guest's owner id for its hero and the
// companions and pets it hired or tamed, -1 for every unit no player owns.
int64 HumanPlayerOf(const AEIUnit& Unit);
// 553f40's skip: LMP is on and the victim and the source belong to two different human players.
bool SparedFrom(const AEIUnit& Victim, const AEIUnit* Source);
}
