#include "EISavedEffects.h"

#include "EISaveGame.h"

namespace EISavedEffects
{
ei::spells::Buff Buff(const FEISavedEffect& E)
{
	ei::spells::Buff B;
	B.ticks = E.Ticks;
	B.dmgMul = E.DmgMul;
	B.hpMul = E.HpMul;
	B.actionsAdd = E.ActionsAdd;
	B.regenMul = E.RegenMul;
	B.armor = E.Armor;
	B.resist = TCHAR_TO_UTF8(*E.Resist);
	B.noCast = E.bNoCast;
	B.sense = E.Sense;
	B.senseAdd = E.SenseAdd;
	B.detect = E.Detect;
	B.detectAdd = E.DetectAdd;
	B.value = E.Value;
	B.strength = E.Strength;
	B.stun = E.bStun || E.Name == TEXT("stun");  // a save from before the flag still stuns
	B.ending = E.bEnding;
	return B;
}

void Drop(FEISavedUnit& Row)
{
	// The factor RestoreState's RefreshBuffs would put on the maximum: the same copies, merged the same way.
	ei::spells::Buffs Live;
	for (const FEISavedEffect& E : Row.Effects) ei::spells::restoreBuffCopy(Live, TCHAR_TO_UTF8(*E.Name), Buff(E));
	const float Mul = ei::spells::buffHpMul(Live);
	if (Row.MaxHP > 0.0f && Mul > 0.0f && Mul != 1.0f) Row.MaxHP /= Mul;
	Row.Effects.Reset();
}
}
