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

namespace
{
// The factor RestoreState's RefreshBuffs puts on the maximum health: the same copies, merged the same way.
float HealthFactor(const FEISavedUnit& Row)
{
	ei::spells::Buffs Live;
	for (const FEISavedEffect& E : Row.Effects) ei::spells::restoreBuffCopy(Live, TCHAR_TO_UTF8(*E.Name), Buff(E));
	return ei::spells::buffHpMul(Live);
}
}

void Carry(const FEISavedUnit& From, FEISavedUnit& To)
{
	To.Effects = From.Effects;
	// A scripted maximum is its script cast's to give and take back: it comes only with that cast (CarryScripted);
	// carried here, nothing would ever take it back (PAR-4dc5180).
	if (const float Mul = HealthFactor(From); Mul > 0.0f) To.MaxHP *= Mul;
}

void CarryScripted(const FEISavedUnit& From, FEISavedUnit& To)
{
	if (From.bDead) return;
	if (From.MaxHPBeforeScript > 0.f && FMath::IsFinite(From.MaxHPBeforeScript) && From.MaxHP > 0.f)
	{
		To.MaxHPBeforeScript = To.MaxHP;
		To.MaxHP *= From.MaxHP / From.MaxHPBeforeScript;
	}
	if (From.MaxManaBeforeScript >= 0.f && FMath::IsFinite(From.MaxManaBeforeScript))
	{
		To.MaxManaBeforeScript = To.MaxMana;
		To.MaxMana += From.MaxMana - From.MaxManaBeforeScript;
	}
}

void Drop(FEISavedUnit& Row)
{
	// The factor RestoreState's RefreshBuffs would put on the maximum: the same copies, merged the same way.
	const float Mul = HealthFactor(Row);
	if (Row.MaxHPBeforeScript > 0.f && FMath::IsFinite(Row.MaxHPBeforeScript))
		Row.MaxHP = Row.MaxHPBeforeScript;
	Row.MaxHPBeforeScript = 0.f;
	if (Row.MaxManaBeforeScript >= 0.f && FMath::IsFinite(Row.MaxManaBeforeScript))
		Row.MaxMana = Row.MaxManaBeforeScript;
	Row.MaxManaBeforeScript = -1.f;
	if (Row.MaxHP > 0.0f && Mul > 0.0f && Mul != 1.0f) Row.MaxHP /= Mul;
	Row.Effects.Reset();
}
}
