// A unit's magic effects (GameUnit.buffs, ei::spells::Buffs): added by the
// spells (UEISpellSubsystem), counted down a logic tick at a time, and read
// by the unit's damage, health, actions, regeneration, senses,
// detectability, spell protection and casting.

#include "EIUnit.h"
#include "EIMods.h"
#include "EIArenaHooks.h"
#include "EIGameData.h"

#include "EIUnitAI.h"
#include "EIFormats_fog.h"
#include "EIUnitFog.h"
#include "EIFigureComponent.h"

void AEIUnit::AddBuff(const std::string& Name, const ei::spells::Buff& B)
{
	// MapObject::AddEffect: each cast adds its own copy; RemoveOutdatedEffects drops only older copies it
	// renews, and the kind acts with its strongest copy (ACC-3b3fc42).
	ei::spells::addBuff(Buffs, Name, B);
	RefreshBuffs();
}

TArray<FString> AEIUnit::TickBuffs()
{
	TArray<FString> Ended;
	bool bChanged = false;
	for (const std::string& Name : ei::spells::tickBuffs(Buffs, &bChanged))
	{
		Ended.Add(UTF8_TO_TCHAR(Name.c_str()));
		BuffShown.Remove(Ended.Last());
	}
	if (bChanged)
	{
		RefreshBuffs();  // an effect ended, or a weaker copy of its kind took over
	}
	return Ended;
}

void AEIUnit::RefreshBuffs()
{
	if (ScriptStatOps) RefreshScriptStats();
	// refresh_max_hp: the strength / weakness factor on the maximum; the body's
	// parts keep their ratios (_set_max_hp). A unit without parts keeps its HP: _set_max_hp leaves the scalar alone
	// and the next healing (the regeneration pulse's heal) caps it (AUD-ce94b93: it was capped at once, so a short
	// Weakness ending before that pulse still took the HP).
	const float Mul = ei::spells::buffHpMul(Buffs);
	if (Mul != BuffHpApplied && BuffHpApplied > 0.0f)
	{
		Stats.MaxHP = Stats.MaxHP / BuffHpApplied * Mul;
		BuffHpApplied = Mul;
		if (!Body.empty)
		{
			ei::play::setBodyMaxHp(Body, Stats.MaxHP);
			HP = ei::play::bodyHp(Body);
		}
	}
	// Unit::SetStunned: the figure's clip waits while a stun lasts (AdvanceAnimation while Frozen).
	if (Figure)
	{
		Figure->HoldTime(IsStunned() && IsAlive());
	}
	// refresh_figure: the build follows strength / weakness and enlarge / shrink.
	if (!FigureComplexion().Equals(ShownComplexion, 1e-6))
	{
		RebuildFigure(bPlayerUnit && !bPet);
	}
	// Eagle sight widens the sight the AI perceives with.
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->ApplySenses(SightCm(), Stats.VisionArc);
	}
}

bool AEIUnit::NamedWeaponRatings(int32& OutAttack, int32& OutDefence) const
{
	if (bPlayerUnit || MercNumber >= 0 || !ei::play::namedUnit(ScriptId, false))
	{
		return false;
	}
	FString Weapon;
	for (const FString& W : SpawnRecord.Weapons)
	{
		if (!W.IsEmpty())
		{
			Weapon = W;
			break;
		}
	}
	if (!bNamedWeaponKnown || Weapon != NamedWeaponKey)
	{
		bNamedWeaponKnown = true;
		NamedWeaponKey = Weapon;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		float A = 0.f, D = 0.f;
		bNamedWeapon = !Weapon.IsEmpty() && Data && Data->IsOpen() && Data->Game().db
			&& ei::play::namedWeaponRatings(*Data->Game().db, TCHAR_TO_UTF8(*Prototype), TCHAR_TO_UTF8(*Weapon), A, D, NamedHeldType);
		NamedAttack = A;
		NamedDefence = D;
		bNamedDamage = !Weapon.IsEmpty() && Data && Data->IsOpen() && Data->Game().db
			&& ei::play::heldItemDamage(*Data->Game().db, TCHAR_TO_UTF8(*Weapon), NamedDamageMin, NamedDamageMax, NamedDamageTypes);
	}
	OutAttack = ScriptRatings.rating(NamedAttack, false, true, NamedHeldType, 1.f);
	OutDefence = ScriptRatings.rating(NamedDefence, true, true, NamedHeldType, 1.f);
	return bNamedWeapon;
}

bool AEIUnit::NamedWeaponDamage(float& OutMin, float& OutMax, TArray<float>& OutTypes) const
{
	int32 A = 0, D = 0;
	if (!NamedWeaponRatings(A, D) || !bNamedDamage)
	{
		return false;
	}
	OutMin = NamedDamageMin;
	OutMax = NamedDamageMax;
	OutTypes = TArray<float>(NamedDamageTypes, 7);
	return true;
}

bool AEIUnit::BlowDamageRange(float& OutMin, float& OutMax, TArray<float>& OutTypes) const
{
	if (!EIArenaHooks::IsArena(this) && NamedWeaponDamage(OutMin, OutMax, OutTypes)) return true;
	OutMin = Stats.DamageMin;
	OutMax = Stats.DamageMax;
	OutTypes = Stats.DamageTypes;
	return false;
}

void AEIUnit::ShownDamageRange(float& OutMin, float& OutMax, TArray<float>& OutTypes) const
{
	BlowDamageRange(OutMin, OutMax, OutTypes);
	OutMin = ScaleBlowDamage(OutMin);
	OutMax = ScaleBlowDamage(OutMax);
}

int32 AEIUnit::AttackRating(int32 Level) const
{
	int32 A = 0, D = 0;
	if (NamedWeaponRatings(A, D))
	{
		return A;
	}
	return ScriptRatings.rating(Stats.ToHit + (ScriptStatOps && Stats.HeldWeaponType >= 0 ? Stats.HitFraction : 0.f), false,
		ei::play::namedUnit(ScriptId, bPlayerUnit), Stats.HeldWeaponType,
		ei::play::difficulty(Level, ei::play::DifficultyKey::Attack, ei::play::namedUnit(ScriptId, bPlayerUnit), bPlayerUnit));
}

int32 AEIUnit::DefenceRating(int32 Level) const
{
	const int32 Held = Stats.HeldWeaponType >= 0 ? Stats.HeldWeaponType : Stats.WeaponTypeId;
	if (Held == 5 || Held == 6)
	{
		return 0;
	}
	int32 A = 0, D = 0;
	if (NamedWeaponRatings(A, D))
	{
		return D;
	}
	return ScriptRatings.rating(Stats.Parry + (ScriptStatOps && Stats.HeldWeaponType >= 0 ? Stats.ParryFraction : 0.f), true,
		ei::play::namedUnit(ScriptId, bPlayerUnit), Stats.HeldWeaponType,
		ei::play::difficulty(Level, ei::play::DifficultyKey::Defence, ei::play::namedUnit(ScriptId, bPlayerUnit), bPlayerUnit));
}

float AEIUnit::Actions() const
{
	// GameUnit.actions: actions x the worst arm's wound factor, + speed - slow, at least 1.
	float Value = FMath::Max(1.0f, Stats.Actions * ArmFactor() + ei::spells::buffActionsAdd(Buffs) + ScriptHaste);
	if (EIMods::HasFormula("unit_actions"))
		EIMods::Formula(this, "unit_actions", Value, {{"base_actions", Stats.Actions}, {"is_player", double(bPlayerUnit)}},
			nullptr, EIMods::ToUtf8(Prototype));
	return Value;
}

float AEIUnit::SenseModifier(int32 Channel) const
{
	check(Channel >= 0 && Channel < int32(UE_ARRAY_COUNT(ScriptSenses)));
	return ScriptStatOps ? ScriptSenses[Channel] : ei::spells::buffSense(Buffs, Channel);
}

float AEIUnit::HearingRange() const
{
	return Stats.Hearing + SenseModifier(3);
}

float AEIUnit::SightCm() const
{
	return Stats.Sight + SenseModifier(0) * 100.0f;
}

float AEIUnit::NightSight() const
{
	return Stats.NightSight + SenseModifier(1);
}

float AEIUnit::LifeSense() const
{
	return Stats.LifeSense + SenseModifier(2);
}

float AEIUnit::LifeDetect() const
{
	return FMath::Max(0.0f, Stats.LifeDetect + (ScriptStatOps ? ScriptLifeDetect : ei::spells::buffDetect(Buffs, 2)));
}

float AEIUnit::SightFactor() const
{
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	return ei::fog::sightFactor(Fog ? Fog->Dark : 0.0f, NightSight(), Fog ? Fog->Wet : 1.0f);
}

float AEIUnit::SightDetect() const
{
	return FMath::Max(0.0f, Stats.SightDetect + (ScriptStatOps ? ScriptSightDetect : ei::spells::buffDetect(Buffs, 0)));
}

// FEIUnitStats carries the other channels. Smell is prototype channel 4.
float AEIUnit::Smell(bool bConspicuity) const
{
	const auto* Data = UEIGameDataSubsystem::Db(this);
	const auto* Row = Data ? Data->find("monster_prototypes", TCHAR_TO_UTF8(*Prototype)) : nullptr;
	const auto Values = Row ? ei::Database::floats(*Row, bConspicuity ? "detection" : "senses") : std::vector<float>{};
	const float Base = Values.size() > 4 ? FMath::Max(0.f, Values[4]) : (bConspicuity ? 1.f : 0.f);
	// UnitVitals leaves scent signed, unlike the three other channels.
	if (!bConspicuity) return Base + ScriptSmell;
	return Base + (ScriptStatOps ? ScriptSmellDetect : ei::spells::buffDetect(Buffs, 4));
}

float AEIUnit::HearingDetect() const
{
	return FMath::Max(0.0f, Stats.HearingDetect + (ScriptStatOps ? ScriptHearingDetect : ei::spells::buffDetect(Buffs, 3)));
}
