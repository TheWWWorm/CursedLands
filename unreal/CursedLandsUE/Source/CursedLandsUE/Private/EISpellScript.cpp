#include "EISpells.h"
#include "EIUnitFog.h"
#include "EISpellScriptCue.h"
#include "EIArenaHooks.h"
#include "EIAudioSubsystem.h"
#include "EIAuthoritySubsystem.h"
#include "EIFormats_spellcast.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIObjectActivity.h"
#include "EIMods.h"
#include "EIParticles.h"
#include "EIFormats_particle_record.h"
#include "EICoopBroadcast.h"
#include "EIFormats_archives.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIMapActor.h"
#include "EIFigureComponent.h"
#include "EIUnitAI.h"
#include "EngineUtils.h"
#include <array>

// Keep successful operations, so changing a stock buff (even inside a Lua
// callback) can recalculate the same totals without re-entering the VM.
struct FEIScriptStatOps
{
	enum EField : uint8 { Strength, Haste, Piercing, Slashing, Crushing, Fire, Acid, Lightning, General, HitPointRegen, ManaRegen, Regeneration, Stunned, NoCasting, Speed,
		Girth, Size,
		Sight, DaySight, NearSense, Hearing,
		SightConspicuity, HearingConspicuity, NearConspicuity, SmellConspicuity, Smell,
		ElementalSkill, SenseSkill, AstralSkill,
		Science, Taming,
		Attack, Defence, MeleeSkill, ArcherySkill,
		MaxHitPoints, MaxMana,
		Might, Frailty, Damage,
		Dexterity, Intelligence, Count };
	using FValues = std::array<float,Count>;
	static EField Find(const std::string& Key)
	{
		static constexpr const char* Names[] = {"Strength","Haste",
			"PiercingProtection","SlashingProtection","CrushingProtection","FireProtection",
			"AcidProtection","LightningProtection","GeneralProtection",
			"HitPointRegen","ManaRegen","Regeneration","Stunned","NoCasting","Speed",
			"Girth","Size",
			"Sight","DaySight","NearSense","Hearing",
			"SightConspicuity","HearingConspicuity","NearConspicuity","SmellConspicuity","Smell",
			"ElementalSkill","SenseSkill","AstralSkill",
			"Science","Taming",
			"Attack","Defence","MeleeSkill","ArcherySkill",
			"MaxHitPoints","MaxMana",
			"Might","Frailty","Damage",
			"Dexterity","Intelligence"};
		static_assert(UE_ARRAY_COUNT(Names) == Count);
		for (uint8 I = 0; I < Count; ++I)
			if (Key == Names[I]) return EField(I);
		return Count;
	}
	enum class EOp : uint8 { Add, Subtract, Largest, Multiply };
	struct FChange
	{
		EField Field;
		EOp Op;
		float Amount;

		void Apply(FValues& Sum) const
		{
			float& V = Sum[Field];
			switch (Op)
			{
			case EOp::Add: V += Amount; break;
			case EOp::Subtract: V -= Amount; break;
			case EOp::Largest: V = FMath::Max(V,Amount); break;
			case EOp::Multiply: V *= Amount; break;
			}
		}
	};
	std::map<const ei::DbRow*,TArray<FChange>> ByKind;
	bool bRestoring = false;
	float AppliedStrength = 0.f;
	float BaseStrength = 0.f, BaseCapacity = 0.f;
	float BaseDex = 0.f, BaseIntel = 0.f, BaseActions = 0.f;
	float AppliedDex = 0.f, AppliedIntel = 0.f;
};

#if !UE_BUILD_SHIPPING
void AEIUnit::CopyScriptStatsForProbe(const AEIUnit& Source)
{
	if (!Source.ScriptStatOps) return;
	ScriptStatOps = MakeShared<FEIScriptStatOps>();
	ScriptStatOps->ByKind = Source.ScriptStatOps->ByKind;
}
#endif

void AEIUnit::RefreshScriptStats(bool bEquipmentRebuilt)
{
	if (!ScriptStatOps) return;
	// convert_legacy_mod appends scripted kinds after the stock database
	// rows. Speed and Slow therefore contribute before the first script.
	const float StockHaste = ei::spells::buffActionsAdd(Buffs);
	using FOps = FEIScriptStatOps;
	FOps::FValues Sum{};
	Sum[FOps::Haste] = StockHaste;
	// Buff.lua adds the stock effect's value. One is the fallback
	// multiplier at pulse time, not the initial value of this total.
	if (const auto It = Buffs.find("regeneration"); It != Buffs.end())
		Sum[FOps::Regeneration] = It->second.regenMul;
	// Damage channels use the engine order (acid before lightning). Stock
	// protection already takes the greater of the school and antimagic.
	static_assert(FOps::General - FOps::Piercing + 1 == UE_ARRAY_COUNT(ScriptProtection));
	for (int32 I = 0; I < 7; ++I)
		Sum[FOps::Piercing + I] = ei::spells::buffTypeProtection(Buffs,I);
	// Stun and the teleport arrival contribute independently.
	for (const auto& Pair : Buffs)
	{
		if (Pair.second.stun) Sum[FOps::Stunned] += 1.f;
		if (Pair.second.noCast) Sum[FOps::NoCasting] += 1.f;
	}
	Sum[FOps::Girth] = ei::spells::buffGirth(Buffs);
	Sum[FOps::Size] = ei::spells::buffSize(Buffs);
	static_assert(FOps::Hearing - FOps::Sight + 1 == UE_ARRAY_COUNT(ScriptSenses));
	for (int32 I = 0; I < 4; ++I)
		Sum[FOps::Sight + I] = ei::spells::buffSense(Buffs, I);
	Sum[FOps::SightConspicuity] = ei::spells::buffDetect(Buffs, 0);
	Sum[FOps::NearConspicuity] = ei::spells::buffDetect(Buffs, 2);
	Sum[FOps::HearingConspicuity] = ei::spells::buffDetect(Buffs, 3);
	Sum[FOps::SmellConspicuity] = ei::spells::buffDetect(Buffs, 4);
	if (const auto It = Buffs.find("strength"); It != Buffs.end()) Sum[FOps::Might] = It->second.value;
	if (const auto It = Buffs.find("weak"); It != Buffs.end()) Sum[FOps::Frailty] = It->second.value;
	const auto Stock = Sum;
	// Check derived values too. A finite spell operand can overflow when
	// converted to carrying capacity or a health limit.
	auto& Ops = *ScriptStatOps;
	if (bEquipmentRebuilt || Ops.AppliedDex == 0.f)
	{
		Ops.BaseDex = Stats.Dex;
		Ops.BaseActions = Stats.Actions;
	}
	if (bEquipmentRebuilt || Ops.AppliedIntel == 0.f) Ops.BaseIntel = Stats.Intel;
	const bool bModified = !bEquipmentRebuilt && ScriptStatOps->AppliedStrength != 0.f;
	const float Unmodified = bModified ? ScriptStatOps->BaseStrength : Stats.Str;
	const float Capacity = bModified ? ScriptStatOps->BaseCapacity : Stats.MaxLoad;
	for (const auto& Pair : ScriptStatOps->ByKind)
	{
		const auto Before = Sum;
		for (const auto& Change : Pair.second) Change.Apply(Sum);
		for (float V : Sum)
			if (!FMath::IsFinite(V)) { Sum = Before; break; }
		// The mesh extrapolates its corners along all three axes.
		if (FMath::Abs(Sum[FOps::Girth] + Sum[FOps::Size]) > 1.e6f) Sum = Before;
		// Ranges are converted to centimetres and squared for perception.
		// Spell, lever and combat checks convert the totals to integers.
		for (int32 I = FOps::Sight; I <= FOps::Intelligence; ++I)
			if (FMath::Abs(Sum[I]) > 1.e6f) { Sum = Before; break; }
		if (FMath::IsNearlyZero(1.f + .005f * Sum[FOps::Frailty]) ||
			FMath::IsNearlyZero(1.f + .003f * Sum[FOps::Frailty])) Sum = Before;
		// Check the scaled curve before touching any body slots.
		const float Combined = (1.f + .005f * Sum[FOps::Might]) / (1.f + .005f * Sum[FOps::Frailty]);
		const float Curve = ei::play::experiencePool(TotalExperience, Unmodified + Sum[FOps::Strength], Stats.HealthPerk);
		if (!FMath::IsFinite((Curve + Sum[FOps::MaxHitPoints]) * Combined * CoopHealthMul)) Sum = Before;
		// Intelligence enters the exponential XP calculation, Dexterity the mana curve.
		if (Sum[FOps::Intelligence] != Before[FOps::Intelligence] &&
			!FMath::IsFinite(float(std::pow(1.04, double(Ops.BaseIntel + Sum[FOps::Intelligence]) - 25.0))))
			Sum = Before;
		if (Sum[FOps::Dexterity] != Before[FOps::Dexterity] && !FMath::IsFinite(
			ei::play::experiencePool(TotalExperience, Ops.BaseDex + Sum[FOps::Dexterity], Stats.ManaPerk, true) + Sum[FOps::MaxMana]))
			Sum = Before;
		const float Boost = Sum[FOps::Regeneration] > 0.f ? Sum[FOps::Regeneration] : 1.f;
		const auto Pulse = ei::play::regenStep(Stats.MaxHP, Stats.MaxMana, Stats.HealthRegen + Sum[FOps::HitPointRegen],
			Stats.ManaRegen + Sum[FOps::ManaRegen], true, false, Boost, Stats.RegenHpPercent, Stats.RegenManaPercent);
		if (!FMath::IsFinite(Pulse.health) || !FMath::IsFinite(Pulse.stamina)) Sum = Before;
		if (Sum[FOps::Strength] != Before[FOps::Strength])
		{
			const float Attribute = Unmodified + Sum[FOps::Strength];
			const float Pool = ei::play::experiencePool(TotalExperience, Attribute, Stats.HealthPerk);
			if (!FMath::IsFinite(Attribute * 12.f) || !FMath::IsFinite(Pool * BuffHpApplied * CoopHealthMul) ||
				(Unmodified > 0.f && !FMath::IsFinite(Capacity * (Attribute / Unmodified))))
				Sum = Before;
		}
	}
	const float OldStrength = bEquipmentRebuilt ? 0.f : ScriptStatOps->AppliedStrength;
	const float Strength = Sum[FOps::Strength];
	if (Strength != OldStrength)
	{
		if (OldStrength == 0.f)
		{
			ScriptStatOps->BaseStrength = Stats.Str;
			ScriptStatOps->BaseCapacity = Stats.MaxLoad;
		}
		const float Base = ScriptStatOps->BaseStrength;
		Stats.Str = Base + Strength;
		ScriptStatOps->AppliedStrength = Strength;
		// The base capacity includes the lift perk. Preserve it even across zero Strength.
		if (Base > 0.f)
			Stats.MaxLoad = Strength == 0.f ? ScriptStatOps->BaseCapacity : ScriptStatOps->BaseCapacity * (Stats.Str / Base);

	}
	const bool bNamed = ei::play::namedUnit(ScriptId, bPlayerUnit);
	const float Dex = Sum[FOps::Dexterity], Intel = Sum[FOps::Intelligence];
	const bool bDexChanged = Dex != Ops.AppliedDex;
	Stats.Dex = Ops.BaseDex + Dex;
	Stats.Intel = Ops.BaseIntel + Intel;
	Ops.AppliedDex = Dex;
	Ops.AppliedIntel = Intel;
	if (bNamed)
	{
		// Preserve the quickness multiplier captured before the first effect.
		const float Rate = ei::play::rateBase(true, Ops.BaseDex);
		Stats.Actions = Dex == 0.f ? Ops.BaseActions :
			ei::play::rateBase(true, Stats.Dex) * (Rate != 0.f ? Ops.BaseActions / Rate : 1.f);
	}
	const bool bCurve = (HasTraining() || bKeyedPools) && TotalExperience > 0.f && !PetXp.bPresent;
	const float Health = Sum[FOps::MaxHitPoints];
	const float Stamina = bNamed ? Sum[FOps::MaxMana] : 0.f;
	ScriptBlowBonus = Sum[FOps::Damage];
	const bool bScale = Sum[FOps::Might] != Stock[FOps::Might] || Sum[FOps::Frailty] != Stock[FOps::Frailty];
	const auto Scale = [&](float K)
	{
		return (1.f + K * Sum[FOps::Might]) / (1.f + K * Sum[FOps::Frailty]);
	};
	const float StockHP = ei::spells::buffHpMul(Buffs);
	const bool bResize = bScale != ScriptHealthScale.IsSet() || (bScale && ScriptHealthScale.GetValue() != Scale(.005f)) ||
		StockHP != BuffHpApplied || Sum[FOps::Size] != ScriptSize || Sum[FOps::Girth] != ScriptGirth;
	// Old saves can carry just a multiplier. Keep it when the script leaves
	// the stock totals alone. Otherwise use the combined ratio exactly once.
	if (bScale)
	{
		ScriptHealthScale = Scale(.005f);
		ScriptDamageScale = Scale(.003f);
	}
	else
	{
		ScriptHealthScale.Reset();
		ScriptDamageScale.Reset();
	}
	if (!bEquipmentRebuilt && (bScale || Health != ScriptHealth || (bCurve && Strength != OldStrength) || ScriptBaseHP.IsSet()))
	{
		// A fixed pool cannot be reconstructed by subtracting a bonus after
		// the one-point floor. Remember the original before the first change.
		if (!ScriptBaseHP.IsSet()) ScriptBaseHP = Stats.MaxHP / (BuffHpApplied * CoopHealthMul);
		ScriptHealth = Health;
		BuffHpApplied = StockHP;
		// ScaleSlotMaxima runs first, using the previous Strength. Saved
		// wounds already use the effective maximum during cast restoration.
		if (bResize && !ScriptStatOps->bRestoring && !Body.empty)
		{
			const float OldBase = bCurve ? ei::play::experiencePool(TotalExperience, Unmodified + OldStrength, Stats.HealthPerk)
				: ScriptBaseHP.GetValue();
			ei::play::setBodyMaxHp(Body, HealthLimit(OldBase));
			if (!bDead) HP = ei::play::bodyHp(Body);
		}
		const float Base = bCurve ? ExperiencePool(false) : ScriptBaseHP.GetValue();
		const float Limit = HealthLimit(Base);
		if (FMath::IsFinite(Limit) && (Limit != Stats.MaxHP || bResize))
		{
			Stats.MaxHP = Limit;
			if (Body.empty) HP = FMath::Min(HP, Limit);
			else
			{
				// UnitStats::Recompute caps wounds without filling new capacity.
				const auto Previous = Body.parts;
				ei::play::setBodyMaxHp(Body, Limit);
				for (size_t I = 0; I < Body.parts.size(); ++I)
					if (Body.parts[I].state > 0)
						Body.parts[I].cur = FMath::Min(Previous[I].cur, Body.parts[I].max);
				if (!bDead) HP = ei::play::bodyHp(Body);
			}
		}
		if (!bScale && Health == 0.f && (!bCurve || Strength == 0.f)) ScriptBaseHP.Reset();
		if (!bDead) RefreshSpeeds();
	}
	if (!bEquipmentRebuilt && (Stamina != ScriptMana || (bCurve && bDexChanged) || ScriptBaseMana.IsSet()))
	{
		if (!ScriptBaseMana.IsSet()) ScriptBaseMana = Stats.MaxMana;
		ScriptMana = Stamina;
		Stats.MaxMana = (bCurve ? ExperiencePool(true) : ScriptBaseMana.GetValue()) + Stamina;
		if (Stamina == 0.f && (!bCurve || Dex == 0.f)) ScriptBaseMana.Reset();
	}
	ScriptHaste = Sum[FOps::Haste] - StockHaste;
	ScriptRatings = {Sum[FOps::Attack], Sum[FOps::Defence], Sum[FOps::MeleeSkill] + Dex, Sum[FOps::ArcherySkill] + Dex};
	ScriptScience = Sum[FOps::Science] + (bNamed ? Dex : 0.f);
	ScriptTaming = Sum[FOps::Taming] + (bNamed ? Intel : 0.f);
	ScriptSchoolSkills = {Sum[FOps::ElementalSkill], Sum[FOps::SenseSkill], Sum[FOps::AstralSkill]};
	ScriptSightDetect = Sum[FOps::SightConspicuity];
	ScriptLifeDetect = Sum[FOps::NearConspicuity];
	ScriptHearingDetect = Sum[FOps::HearingConspicuity];
	ScriptSmellDetect = Sum[FOps::SmellConspicuity];
	ScriptSmell = Sum[FOps::Smell];
	for (int32 I = 0; I < 4; ++I)
		ScriptSenses[I] = Sum[FOps::Sight + I];
	ScriptGirth = Sum[FOps::Girth];
	ScriptSize = Sum[FOps::Size];
	if (ScriptSpeed != Sum[FOps::Speed])
	{
		ScriptSpeed = Sum[FOps::Speed];
		if (!bDead) RefreshSpeeds();
	}
	bScriptStunned = Sum[FOps::Stunned] > 0.f;
	bScriptNoCast = Sum[FOps::NoCasting] > 0.f && Stats.WeaponTypeId != 16;
	ScriptHpRegen = Sum[FOps::HitPointRegen];
	ScriptManaRegen = Sum[FOps::ManaRegen];
	ScriptRegenMul = Sum[FOps::Regeneration] > 0.f ? Sum[FOps::Regeneration] : 1.f;
	for (int32 I = 0; I < 7; ++I)
		ScriptProtection[I] = Sum[FOps::Piercing + I] - Stock[FOps::Piercing + I];
	if (ScriptStatOps->ByKind.empty()) ScriptStatOps.Reset();
}

float AEIUnit::HealthLimit(float Base) const
{
	if (ScriptHealthScale.IsSet() || ScriptHealth != 0.f)
		return FMath::Max(1.f, (Base + ScriptHealth) * ScriptHealthScale.Get(BuffHpApplied)) * CoopHealthMul;
	return FMath::Max(1.f, Base) * BuffHpApplied * CoopHealthMul;
}

float AEIUnit::MaxManaWithoutScript() const
{
	if (ScriptStatOps && ScriptStatOps->AppliedDex != 0.f && (HasTraining() || bKeyedPools) &&
		TotalExperience > 0.f && !PetXp.bPresent)
		return ei::play::experiencePool(TotalExperience, ScriptStatOps->BaseDex, Stats.ManaPerk, true);
	return ScriptBaseMana.Get(Stats.MaxMana);
}

void AEIUnit::SetManaLimit(float Base)
{
	if (ScriptBaseMana.IsSet()) ScriptBaseMana = Base;
	Stats.MaxMana = Base + ScriptMana;
}

float AEIUnit::MaxHPWithoutScript() const
{
	if (ScriptBaseHP.IsSet() && !((HasTraining() || bKeyedPools) && TotalExperience > 0.f && !PetXp.bPresent))
		return ScriptBaseHP.GetValue() * BuffHpApplied * CoopHealthMul;
	if (!ScriptStatOps || !ScriptBaseHP.IsSet() || !(HasTraining() || bKeyedPools) ||
		TotalExperience <= 0.f || PetXp.bPresent) return Stats.MaxHP;
	const float Pool = ei::play::experiencePool(TotalExperience, ScriptStatOps->AppliedStrength != 0.f ? ScriptStatOps->BaseStrength : Stats.Str, Stats.HealthPerk);
	return FMath::Max(1.f, Pool) * BuffHpApplied * CoopHealthMul;
}

// Each cast owns its pending Lua callbacks. Its active effects may survive OnEnd.
// World references across the Lua boundary are the same IDs used by the mission VM.
struct FEIScriptCast
{
	using Value = ei::script::Value;
	struct FFlight
	{
		int32 Key = 0, Handle = 0;
		TWeakObjectPtr<AEIUnit> Target;
		FVector Position = FVector::ZeroVector, Point = FVector::ZeroVector;
		float Speed = 0, Size = 1;
		FString Look, Clip;
	};
	struct FEffect
	{
		std::string Kind;
		const ei::DbRow* Proto = nullptr;
		TWeakObjectPtr<AEIUnit> Unit;
		int32 Left = 0, LookHandle = 0;
		float Value = 0, Power = 0, Radius = 0;
		bool bFresh = true, bRemoved = false, bRenewed = false, bSelected = false;

		void ClearStats()
		{
			AEIUnit* U = Unit.Get();
			if (bSelected && U && U->ScriptStatOps && U->ScriptStatOps->ByKind.erase(Proto))
				U->RefreshBuffs();
		}

		// Detach immediately. The owning step dispatches OnEffectEnded after
		// the current hook returns, without re-entering the Lua state.
		bool Detach()
		{
			if (bRemoved) return false;
			bRemoved = true;
			ClearStats();
			return true;
		}
	};
	UEISpellSubsystem& Owner;
	ei::spells::Spell Spell;
	int32 Id;
	TWeakObjectPtr<AEIUnit> Caster, Target;
	int64 MapTarget = 0;
	bool bEnded = false;
	TArray<FFlight> Flights;
	struct FVision
	{
		int32 Handle = 0, Left = 0;
		TWeakObjectPtr<AEIUnit> Seer, Observer;
	};
	TArray<FVision> Visions;

	void ShowVision(const FVision& V)
	{
		// Same player selection, sight calculation and rendering as stock Vision.
		// The Lua lifetime and Release control when this overlay ends.
		Owner.StartVisionFog(V.Observer.Get(),V.Seer.Get(),MAX_flt);
		for (auto& Pair : Owner.VisionFogs)
			if (Pair.Value.Caster == V.Observer && Pair.Value.Target == V.Seer)
				Pair.Value.ScriptHandle = V.Handle;
	}

	const int64* VisionSeat(int32 Handle) const
	{
		for (const auto& Pair : Owner.VisionFogs)
			if (Pair.Value.ScriptHandle == Handle) return &Pair.Key;
		return nullptr;
	}

	void DropVision(int32 Index)
	{
		// A later cast can have replaced this player's overlay.
		if (const auto* Seat = VisionSeat(Visions[Index].Handle)) Owner.EndVisionFog(*Seat);
		Visions.RemoveAtSwap(Index);
	}

	struct FVisual
	{
		int32 Handle = 0, Left = 0;
		FString Name;
		TWeakObjectPtr<AEIUnit> Carrier;
		int32 Part = EISpellScriptCue::Particle;
		bool IsBolt() const { return Part == EISpellScriptCue::Bolt; }
		TArray<FString> Clips;
		int32 Sequence = 0, NextClip = 0;
		bool IsLoop() const { return Part == EISpellScriptCue::SoundLoop; }
		bool IsLight() const { return Part == EISpellScriptCue::Light; }
		TWeakObjectPtr<AEIUnit> From;
		FVector EndPoint = FVector::ZeroVector;
		FVector Origin, Params, Velocity;
		struct FControl
		{
			FString Key;
			int32 Part = 0;
			FVector Value = FVector::ZeroVector;
			bool bDirty = false;
		};
		TArray<FControl> Inputs;
		bool bVelocityDirty = false;
	};
	TArray<FVisual> Visuals;
	// Released and free sources still consume a cue and a native allocation.
	int32 VisualsThisTick = 0;

	void VisualCue(const FVisual& V, int32 Part)
	{
		AEIUnit* Body = V.Carrier.Get();
		AEIUnit* StartBody = V.From.Get();
		const FVector& At = V.IsBolt() ? V.EndPoint : V.Velocity;
		Owner.PresentCue(V.Name,Part,V.Origin,V.Params,At,{},StartBody,Body,V.Handle);
		EICoopBroadcast::SpellCue(&Owner,V.Name,Part,V.Origin,V.Params,At,{},StartBody,Body,V.Handle);
	}

	static bool ValidClip(const FString& Path)
	{
		return Path.Len() <= 128 && Path.EndsWith(TEXT(".wav")) && ei::archives::safePath(TCHAR_TO_UTF8(*Path));
	}

	void PlayClip(FVisual& V,bool bOpening)
	{
		// Choose once on the authority, without advancing gameplay randomness.
		if (!bOpening)
		{
			if (V.Clips.IsEmpty()) return;
			FRandomStream Random(HashCombineFast(uint32(V.Handle),uint32(V.Sequence)));
			V.Name = V.Clips[Random.RandRange(0,V.Clips.Num()-1)];
			V.Sequence = (V.Sequence+1) % 16777216;
		}
		const float Seconds = UEIAudioSubsystem::SfxSeconds(&Owner,V.Name.Replace(TEXT("/"),TEXT("\\")));
		V.NextClip = Seconds > 0 ? FMath::Max(1,FMath::CeilToInt(Seconds/ei::play::LogicTick)) : 20;
		V.Params.Z = bOpening ? 1 : 0;
		VisualCue(V,V.Part);
	}

	// Send one final value per input and tick. Events carry cumulative counts.
	void FlushControls(FVisual& V)
	{
		auto Send = [&](const FString& Key,int32 Part,const FVector& Value)
		{
			Owner.PresentCue(Key,Part,Value,{},{},{},nullptr,nullptr,V.Handle);
			EICoopBroadcast::SpellCue(&Owner,Key,Part,Value,{},{},{},nullptr,nullptr,V.Handle);
		};
		if (V.bVelocityDirty)
		{
			Send(V.Name,V.IsLoop() ? EISpellScriptCue::LoopVelocity : V.IsLight() ? EISpellScriptCue::LightVelocity : EISpellScriptCue::Velocity,V.Velocity);
			V.bVelocityDirty = false;
		}
		for (auto& C : V.Inputs)
		{
			if (!C.bDirty) continue;
			Send(C.Key,C.Part,C.Value);
			C.bDirty = false;
		}
	}

	bool Control(FVisual& V,const std::string& Name,const std::vector<Value>& A)
	{
		if (V.IsLoop() || V.IsLight() || A.size()<3 || A[2].str.empty() || A[2].str.size()>128) return false;
		const auto& Records = EIMods::Current().effects;
		const auto Found = Records.find(TCHAR_TO_UTF8(*V.Name.ToLower()));
		if (Found == Records.end()) return false;
		const auto& Key = A[2].str;
		const auto* Input = Found->second->FindInput(Key);
		if (!Input) return false;
		FVisual::FControl C;
		C.Key = EIMods::ToF(Key);
		auto* Previous = V.Inputs.FindByPredicate([&](const auto& Entry) { return Entry.Key.Equals(C.Key,ESearchCase::CaseSensitive); });
		if (Name == "~spell.Fire")
		{
			if (Input->type != ei::effectdata::InputType::Event) return false;
			C.Part = EISpellScriptCue::Fire;
			C.Value.X = Previous ? Previous->Value.X + 1 : 1;
			if (C.Value.X > 16777216) return false;
		}
		else if (A.size()==6)
		{
			if (Input->type != ei::effectdata::InputType::Vector) return false;
			C.Part = EISpellScriptCue::Vector;
			C.Value = FVector(A[3].num,A[4].num,A[5].num);
		}
		else if (A.size()==4)
		{
			const float Scalar = A[3].kind == Value::Str ? float(Input->ValueIndex(A[3].str)) : A[3].num;
			if (!FMath::IsFinite(Scalar) || (A[3].kind == Value::Str && Scalar < 0)) return false;
			const auto Held = Input->Holds(Scalar);
			if (!Held) return false;
			C.Part = EISpellScriptCue::Scalar;
			C.Value.X = *Held;
		}
		else return false;
		if (C.Value.ContainsNaN() || C.Value.GetAbsMax()>1.e8) return false;
		C.bDirty = true;
		if (Previous) *Previous = MoveTemp(C);
		else V.Inputs.Add(MoveTemp(C));
		return true;
	}

	void FlightCue(const FFlight& F, bool bDrop, AEIUnit* Launcher = nullptr)
	{
		if (!F.Handle || F.Look.IsEmpty()) return;
		FVisual V;
		V.Handle = F.Handle;
		V.Name = F.Look;
		V.Carrier = F.Target;
		V.Origin = F.Position;
		FVector Start;
		if (Launcher && Launcher->CastPoint(Start)) V.Origin = Start;
		V.Params = FVector(F.Size,F.Speed*(100./15.),1);
		V.Velocity = F.Point;
		VisualCue(V,bDrop ? EISpellScriptCue::Drop : EISpellScriptCue::Missile);
		// EffectArrow::MoveParts keeps all three components on one trajectory.
		V.Velocity = FVector::ZeroVector;
		V.Carrier.Reset();
		const auto Light = ei::spells::spellLight(Spell);
		if (Light.radius > 0 && Light.radius <= 10000)
		{
			V.Name = FString::Printf(TEXT("%.9g"), Light.radius);
			V.Params = FVector(Light.r, Light.g, Light.b);
			VisualCue(V, bDrop ? EISpellScriptCue::DropLight : EISpellScriptCue::MissileLight);
		}
		if (!F.Clip.IsEmpty())
		{
			V.Name = F.Clip;
			V.Params = FVector(0,30,0);
			VisualCue(V, bDrop ? EISpellScriptCue::DropLoop : EISpellScriptCue::MissileLoop);
		}
	}

	void EffectCue(FEffect& E, bool bDrop)
	{
		const auto Name = ei::Database::text(*E.Proto,"look");
		if (Name.empty() || Name.size()>128 || !AEIParticles::ScriptType(Name)) return;
		if (!bDrop && !E.LookHandle && Owner.NextScriptCast <= 16777215) E.LookHandle = Owner.NextScriptCast++;
		if (!E.LookHandle) return;
		FVisual V;
		V.Handle = E.LookHandle;
		V.Name = EIMods::ToF(Name);
		V.Carrier = E.Unit;
		V.Origin = V.Velocity = FVector::ZeroVector;
		V.Params = FVector(E.Power,1,1);
		VisualCue(V,bDrop ? EISpellScriptCue::Drop : EISpellScriptCue::Look);
		if (bDrop) E.LookHandle = 0;
	}

	void DropVisual(int32 Index)
	{
		const auto& V = Visuals[Index];
		VisualCue(V,V.IsBolt() ? EISpellScriptCue::DropBolt : V.IsLoop() ? EISpellScriptCue::DropLoop : V.IsLight() ? EISpellScriptCue::DropLight : EISpellScriptCue::Drop);
		Visuals.RemoveAtSwap(Index);
	}
	TArray<FEffect> Effects;
	FEffect* Current = nullptr;
	TArray<FEIScriptStatOps::FChange>* StatChanges = nullptr;
	TOptional<ei::play::Danger> Footprint;
	const ei::nav::Grid* MarkedGrid = nullptr;
	std::vector<int> Marks;
	ei::missionlua::Runtime VM;

	FEIScriptCast(UEISpellSubsystem& InOwner,
		const ei::spells::Spell& InSpell, int32 InId)
		: Owner(InOwner), Spell(InSpell), Id(InId),
		VM([this](const std::string& Name, const std::vector<Value>& Args) { return Call(Name, Args); },
			[](const std::string& Message) { UE_LOG(LogTemp, Display, TEXT("Spell Lua: %s"), UTF8_TO_TCHAR(Message.c_str())); })
	{}

	static int64 Ref(const AEIUnit* U) { return IsValid(U) ? U->ScriptId : 0; }
	static ei::Vec3 Metres(const FVector& V) { return {float(V.X / 100), float(-V.Y / 100), float(V.Z / 100)}; }

	bool HasMapObject(int64 Key) const
	{
		const auto* Scripts = UEIScriptSubsystem::Get(&Owner);
		FVector Place;
		return Key && Scripts && Scripts->ObjectPlace(Key, Place);
	}

	int64 TargetRef() const
	{
		// A removed prop must become nil, even if a callback kept its id.
		return MapTarget ? (HasMapObject(MapTarget) ? MapTarget : 0) : Ref(Target.Get());
	}

	AEIUnit* Resolve(int64 Key) const
	{
		if (!Key) return nullptr;
		if (Key == Ref(Caster.Get())) return Caster.Get();
		if (Key == Ref(Target.Get())) return Target.Get();
		if (auto* Scripts = UEIScriptSubsystem::Get(&Owner))
			if (AEIUnit* Unit = Scripts->FindScriptUnit(Key)) return Unit;
		for (TActorIterator<AEIUnit> It(Owner.GetWorld()); It; ++It)
			if (It->ScriptId == Key) return *It;
		return nullptr;
	}

	const ei::DbRow* EffectRow(const std::string& Code) const
	{
		if (Code == Spell.code) return Spell.proto;
		const auto* Db = UEIGameDataSubsystem::Db(&Owner);
		const auto* Row = Db ? ei::play::spellPrototype(*Db,Code) : nullptr;
		return Row && ei::lower(ei::Database::text(*Row,"code")) == Code ? Row : nullptr;
	}

	// Has and Remove use the same kind lookup, including casts whose OnEnd
	// already ran. Detach never calls Lua or erases a live iterator.
	int32 MatchingEffects(AEIUnit* U, const std::string& Code, bool bRemove)
	{
		if (!EffectRow(Code)) return -1;
		if (!U) return 0;
		int32 Count = 0;
		for (const auto& State : Owner.ScriptCasts)
		{
			for (auto& E : State->Effects)
			{
				if (E.Kind != Code || E.Unit.Get() != U || E.bRemoved) continue;
				if (bRemove) E.Detach();
				++Count;
			}
		}
		std::string Key;
		ei::spells::Buff Buff;
		if (ei::spells::buffOf(Code,0,1,false,Key,Buff))
		{
			const auto It = U->Buffs.find(Key);
			if (It != U->Buffs.end())
			{
				Count += 1 + int32(It->second.held.size());
				if (bRemove)
				{
					U->Buffs.erase(It);
					const FString Kind = UTF8_TO_TCHAR(Key.c_str());
					U->BuffShown.Remove(Kind);
					U->BuffQuiet.Remove(Kind);
					U->RefreshBuffs();
					// Zero duration and strength end the existing presentation on every seat.
					Owner.MagicFx(U,UTF8_TO_TCHAR(Code.c_str()),0.f,0.f);
				}
			}
		}
		return Count;
	}

	// Each cast contributes one reference per cell, independent of the
	// stock timed danger list. A replacement grid needs fresh indices.
	void SyncFootprint()
	{
		if (!Footprint) return;
		auto* Nav = UEIGridNav::Get(&Owner);
		// During save restoration the route worker can still own the grid.
		// Join it before the first path query, without waiting for a spell tick.
		if (Nav && !Nav->View()) Nav->EnsureReady();
		const auto* Grid = Nav ? Nav->View() : nullptr;
		if (MarkedGrid == Grid) return;
		MarkedGrid = Grid;
		Marks.clear();
		if (!Grid) return;
		for (const auto& Cell : ei::play::dangerCells(*Footprint,Grid->width(),Grid->height()))
			Marks.push_back(Grid->indexOf({Cell[0],Cell[1]}));
		Nav->MarkSpellArea(Marks,1);
	}

	bool Unblock()
	{
		if (!Footprint) return false;
		if (auto* Nav = UEIGridNav::Get(&Owner); Nav && MarkedGrid && MarkedGrid == Nav->View())
			Nav->MarkSpellArea(Marks,-1);
		MarkedGrid = nullptr;
		Marks.clear();
		Footprint.Reset();
		return true;
	}

	bool Block(const ei::play::Danger& Shape)
	{
		// Native cell enumeration is outside Lua's instruction and allocation
		// budget. Bound its square to about one million half-metre cells and
		// reject non-finite/out-of-range grid coordinates before conversion.
		const auto& V = Shape.span;
		const float Reach = Shape.wall ? FMath::Sqrt(V.x*V.x+V.y*V.y+V.z*V.z) : FMath::Abs(Shape.radius);
		if (!(Reach <= 255.f && FMath::Abs(Shape.at.x) < 1.e9f && FMath::Abs(Shape.at.y) < 1.e9f)) return false;
		Unblock();
		Footprint = Shape;
		SyncFootprint();
		return true;
	}

	void End()
	{
		Unblock();
		bEnded = true;
		for (const auto& F : Flights) FlightCue(F,true);
		Flights.Reset();
		while (!Visions.IsEmpty()) DropVision(Visions.Num()-1);
		while (!Visuals.IsEmpty()) DropVisual(Visuals.Num()-1);
	}

	Value Call(const std::string& Name, const std::vector<Value>& A)
	{
		const auto N = Value::number;
		if (Name == "GetObjectID" && !A.empty()) return N(float(A[0].obj));
		if (Name.compare(0, 7, "~spell.") != 0)
		{
			if (auto* Scripts = UEIScriptSubsystem::Get(&Owner)) return Scripts->CallLuaWorld(Name, A);
			return {};
		}
		// Only casts in this authority's active world can be addressed. Resolve by the
		// original table, then keep the cast id even when its global is reassigned.
		if (Name == "~spell.CastRef" && A.size() == 1)
		{
			for (int32 I = Owner.ScriptCasts.Num() - 1; I >= 0; --I)
			{
				const auto& Other = Owner.ScriptCasts[I];
				if (Other.Get() != this && !Other->bEnded && Other->VM.exportsCast(Other->Id, A[0].str))
					return N(float(Other->Id));
			}
			return {};
		}
		if (Name == "~spell.CastSignal" && !A.empty())
		{
			for (const auto& Other : Owner.ScriptCasts)
				if (Other.Get() != this && !Other->bEnded && float(Other->Id) == A[0].num)
					return N(Other->VM.spell("signal", A) ? 1.f : 0.f);
			return {};
		}
		if (Name == "~spell.End") { End(); return {}; }
		if (Name == "~spell.Unblock") return N(Unblock());
		if (Name == "~spell.Block" && A.size() == 8)
			return N(Block({{A[1].num,A[2].num},A[4].num,{A[5].num,A[6].num,A[7].num},A[3].num!=0,0}));
		if (Name == "~spell.Ground" && A.size() == 5)
		{
			const auto* Nav = UEIGridNav::Get(&Owner);
			return N(ei::spells::scriptGround(Nav ? Nav->View() : nullptr,A[1].num,A[2].num,A[3].num != 0) + A[4].num);
		}
		if (Name == "~spell.Coordinate" && (A.size() == 3 || A.size() == 4))
		{
			const bool bEye = A.size() == 4 && A[3].str == "eye";
			const auto* Nav = UEIGridNav::Get(&Owner);
			const auto* Grid = Nav ? Nav->View() : nullptr;
			ei::Vec3 P{}, Centre{};
			if (AEIUnit* Unit = Resolve(A[1].obj))
			{
				if (!IsValid(Unit) || Unit->bAbsent) return {};
				P = Metres(Unit->LogicLocation());
				P.z = Unit->ScriptPlacementZ;
				if (A.size() == 4 && A[2].num == 3)
					P.z = ei::spells::scriptUnitHeight(Grid,P,Unit->Figure ? Unit->Figure->FigureHalfZ : .9f,
						Unit->Stance,!Unit->IsAlive(),bEye && Unit->Figure && Unit->MoveClass()==0);
			}
			else
			{
				const auto* Map = AEIMapActor::Find(&Owner);
				if (!Map || !Map->ScriptObjectBounds(A[1].obj,P,Centre)) return {};
				if (bEye)
				{
					P.x += Centre.x;
					P.y += Centre.y;
					P.z += Centre.z + ei::spells::scriptGround(Grid,P.x,P.y,false);
				}
			}
			return N(A[2].num == 1 ? P.x : A[2].num == 2 ? P.y : P.z);
		}
		// Gameplay events use the authority's existing AI and activity systems.
		const bool bNotice = Name == "~spell.Notice" && A.size() == 6;
		if (bNotice || (Name == "~spell.Noise" && A.size() == 6) || (Name == "~spell.Wake" && A.size() == 5))
		{
			const size_t K = bNotice ? 2 : 1;
			const FVector Point(A[K].num*100.,A[K+1].num*-100.,A[K+2].num*100.);
			if (Point.ContainsNaN() || !FMath::IsFinite(A[4].num)) return {};
			// The VM bridge stores numbers as floats, including INT_MAX rounded up.
			const int32 Amount = A.size() == 6 ? int32(FMath::Clamp(double(A[5].num),double(MIN_int32),double(MAX_int32))) : 0;
			if (bNotice)
			{
				AEIUnit* Unit = Resolve(A[1].obj);
				if (IsValid(Unit) && !Unit->bAbsent && EIArenaHooks::Scope(Caster.Get(),Unit,true))
					if (auto* AI = Cast<AEIUnitAI>(Unit->GetController())) AI->Suspect(Point,float(Amount),-1.f);
			}
			else if (Name == "~spell.Wake")
			{
				// WakeAt converts twice each coordinate to a signed grid index.
				if (FMath::Abs(A[1].num) >= 1073741824.f || FMath::Abs(A[2].num) >= 1073741824.f) return {};
				if (auto* Activity = UEIObjectActivity::Get(&Owner)) Activity->WakeAt(Point,A[4].num);
			}
			else if (Caster.IsValid() && !Caster->bAbsent)
			{
				if (auto* Net = UEIHostilitySubsystem::Get(&Owner)) Net->NoiseAt(Caster.Get(),Point,A[4].num,Amount);
			}
			return {};
		}
		auto At = [&](size_t K)
		{
			if (AEIUnit* Unit = Resolve(A[K].obj)) return Unit->LogicLocation();
			return FVector(A[K+1].num * 100., A[K+2].num * -100., A[K+3].num * 100.);
		};
		if (Name == "~spell.Vision" && A.size() == 4)
		{
			AEIUnit* Seer = Resolve(A[1].obj);
			AEIUnit* Observer = Resolve(A[2].obj);
			if (!Seer || !Observer || Seer->bAbsent || Observer->bAbsent ||
				Visions.Num() >= 32 || VisualsThisTick >= 256 || Owner.NextScriptCast > 16777215 ||
				!(A[3].num >= 0 && A[3].num <= 16777215)) return {};
			++VisualsThisTick;
			auto& V = Visions.AddDefaulted_GetRef();
			V.Seer = Seer;
			V.Observer = Observer;
			V.Left = int32(A[3].num);
			V.Handle = Owner.NextScriptCast++;
			ShowVision(V);
			return N(float(V.Handle));
		}
		if (Name == "~spell.SoundLoop" && A.size() >= 13 && A.size() <= 44)
		{
			if (VisualsThisTick >= 256 || Visuals.Num() >= 256 || Owner.NextScriptCast > 16777215 ||
				!(A[11].num >= 0 && A[11].num <= 16777215)) return {};
			FVisual V;
			V.Part = EISpellScriptCue::SoundLoop;
			V.Origin = At(1);
			V.Params = FVector(A[6].num,A[7].num,0);
			V.Velocity = FVector(A[8].num*100.,A[9].num*-100.,A[10].num*100.);
			if (V.Origin.ContainsNaN() || V.Velocity.ContainsNaN() || V.Velocity.GetAbsMax()>1.e8 ||
				!(V.Params.X >= 0 && V.Params.Y > 0 && V.Params.X <= V.Params.Y && V.Params.Y <= 10000)) return {};
			for (size_t I=5; I<A.size(); I=I==5 ? 12 : I+1)
			{
				if (I==5 && A[I].str.empty()) continue;
				if (A[I].str.size()>128 || A[I].str.find('\0')!=std::string::npos) return {};
				const FString Path = FString(UTF8_TO_TCHAR(A[I].str.c_str())).Replace(TEXT("\\"),TEXT("/"));
				if (!ValidClip(Path)) return {};
				if (I==5) V.Name = Path;
				else V.Clips.Add(Path);
			}
			V.Left = int32(A[11].num);
			V.Handle = Owner.NextScriptCast++;
			++VisualsThisTick;
			PlayClip(V,!V.Name.IsEmpty());
			Visuals.Add(MoveTemp(V));
			return N(float(Visuals.Last().Handle));
		}
		if (Name == "~spell.Light" && A.size() == 14)
		{
			if (VisualsThisTick >= 256 || Visuals.Num() >= 256 || Owner.NextScriptCast > 16777215 ||
				!(A[13].num >= 0 && A[13].num <= 16777215)) return {};
			const auto Light = ei::spells::spellLight(Spell);
			const float DefaultRange = Spell.proto ? FMath::Abs(float(ei::Database::number(*Spell.proto,"light_radius",0))) : 0.f;
			const float Range = A[9].kind == Value::Null ? DefaultRange : A[9].num;
			if (!(Range >= 0 && Range <= 10000)) return {};
			FVisual V;
			V.Part = EISpellScriptCue::Light;
			// All nine vector components are in use. Carry the range in the cue label.
			V.Name = FString::Printf(TEXT("%.9g"),Range);
			V.Origin = At(1);
			V.Params = A[5].num ? FVector(A[6].num,A[7].num,A[8].num) : FVector(Light.r,Light.g,Light.b);
			V.Velocity = FVector(A[10].num*100.,A[11].num*-100.,A[12].num*100.);
			if (V.Origin.ContainsNaN() || V.Params.ContainsNaN() || V.Velocity.ContainsNaN() ||
				V.Origin.GetAbsMax()>1.e8 || V.Params.GetAbsMax()>1.e8 || V.Velocity.GetAbsMax()>1.e8) return {};
			V.Left = int32(A[13].num);
			V.Handle = Owner.NextScriptCast++;
			++VisualsThisTick;
			Visuals.Add(V);
			VisualCue(V,V.Part);
			return N(float(V.Handle));
		}
		if (Name == "~spell.Effect" && A.size() == 15)
		{
			if (VisualsThisTick >= 256 || Visuals.Num() >= 256 || Owner.NextScriptCast > 16777215 || A[1].str.empty() || A[1].str.size() > 128 ||
				!(A[6].num > 0 && A[6].num <= 10000) || !(A[7].num >= 0 && A[7].num <= 16777215)) return {};
			const int32 Type = AEIParticles::ScriptType(A[1].str);
			if (!Type) return {};
			FVisual V;
			V.Name = EIMods::ToF(A[1].str);
			V.Carrier = Resolve(A[2].obj);
			if (A[2].obj && !V.Carrier.IsValid()) return {};
			AEIUnit* AtBody = Resolve(A[14].obj);
			V.Origin = AtBody ? AtBody->LogicLocation() : FVector(A[3].num*100.,A[4].num*-100.,A[5].num*100.);
			V.Params = FVector(A[6].num,A[8].num,A[9].num);
			V.Velocity = FVector(A[10].num*100.,A[11].num*-100.,A[12].num*100.);
			if (V.Origin.ContainsNaN() || V.Params.ContainsNaN() || V.Velocity.ContainsNaN() ||
				V.Origin.GetAbsMax()>1.e8 || V.Params.GetAbsMax()>1.e8 || V.Velocity.GetAbsMax()>1.e8) return {};
			V.Left = int32(A[7].num);
			for (const auto& Pair : EIMods::Current().effects)
				if (Pair.second->id == Type && Pair.second->oneShot > 0 && (!V.Left || Pair.second->oneShot < V.Left))
					V.Left = Pair.second->oneShot;
			const bool bFree = A[13].num != 0;
			++VisualsThisTick;
			V.Handle = Owner.NextScriptCast++;
			if (!bFree) Visuals.Add(V);
			VisualCue(V,bFree ? EISpellScriptCue::FreeParticle : EISpellScriptCue::Particle);
			return N(float(V.Handle));
		}
		if (Name == "~spell.SetVelocity" && A.size() == 5)
		{
			const FVector Velocity(A[2].num*100.,A[3].num*-100.,A[4].num*100.);
			if (Velocity.ContainsNaN() || Velocity.GetAbsMax()>1.e8 || A[1].num<=0) return N(0);
			// Effect::SetVelocity accepts any owned effect. EffectArrow steers again
			// before moving, lightning follows its endpoints and vision its seer.
			for (const auto& F : Flights) if (F.Handle == A[1].num) return N(1);
			for (const auto& V : Visions) if (V.Handle == A[1].num) return N(1);
			for (auto& V : Visuals)
			{
				if (V.Handle != A[1].num) continue;
				if (!V.IsBolt())
				{
					V.Velocity = Velocity;
					V.bVelocityDirty = true;
				}
				return N(1);
			}
			return N(0);
		}
		if ((Name == "~spell.SetInput" || Name == "~spell.Fire") && A.size() >= 2)
		{
			for (auto& V : Visuals)
				if (V.Handle == A[1].num) return N(!V.IsBolt() && Control(V,Name,A));
			return N(0);
		}
		if (Name == "~spell.Release" && A.size() == 2)
		{
			for (int32 I=0; I<Visions.Num(); ++I)
				if (Visions[I].Handle == A[1].num)
				{
					DropVision(I);
					return N(1);
				}
			for (int32 I=0; I<Visuals.Num(); ++I)
				if (Visuals[I].Handle == A[1].num)
				{
					DropVisual(I);
					return N(1);
				}
			// A released flight must disappear immediately from handle lookups.
			// Step compacts the remaining flights in launch order.
			for (auto& F : Flights)
			{
				if (F.Handle && F.Handle == A[1].num)
				{
					FlightCue(F,true);
					F.Handle = 0;
					return N(1);
				}
			}
			return N(0);
		}
		if (Name == "~spell.Missile" && A.size() >= 13)
		{
			// Keep the cast-local payload key separate from the public handle.
			// Cast and flight IDs share an exact-in-float sequence for this world.
			if (Flights.Num() >= 256 || Owner.NextScriptCast > 16777215) return {};
			FFlight& F = Flights.AddDefaulted_GetRef();
			F.Key = int32(A[1].num);
			F.Handle = Owner.NextScriptCast++;
			F.Position = At(2);
			F.Target = Resolve(A[6].obj);
			F.Point = At(6);
			F.Speed = A[11].num > 0 ? A[11].num : 5.f;
			const std::string Look = A[10].kind == Value::Str ? A[10].str : "FireArrow";
			if (Look.size() <= 128 && AEIParticles::ScriptType(Look) && F.Speed < 1.e6f && A[12].num > 0 &&
				A[12].num <= 10000 && !F.Position.ContainsNaN() && !F.Point.ContainsNaN())
			{
				F.Look = EIMods::ToF(Look);
				F.Size = A[12].num;
				if (A.size() > 13 && A[13].kind == Value::Str && A[13].str.size() <= 128 &&
					A[13].str.find('\0') == std::string::npos)
				{
					const FString Clip = FString(UTF8_TO_TCHAR(A[13].str.c_str())).Replace(TEXT("\\"),TEXT("/"));
					if (ValidClip(Clip)) F.Clip = Clip;
				}
				FlightCue(F,false,Resolve(A[2].obj));
			}
			return N(float(F.Handle));
		}
		if (Name == "~spell.FindUnits" && A.size() >= 18)
		{
			const FVector Center = At(1);
			const bool bMapOrder = A[12].num != 0;
			const auto* Nav = bMapOrder ? UEIGridNav::Get(&Owner) : nullptr;
			const ei::Vec3 Along = A[13].num ? Metres(At(14)) : ei::Vec3{};
			ei::spells::ScriptSearch Search(Metres(Center), A[5].num, bMapOrder, Along);
			AEIUnit* Source = Caster.Get();
			const auto* AI = Source ? Cast<AEIUnitAI>(Source->GetController()) : nullptr;
			for (TActorIterator<AEIUnit> It(Owner.GetWorld()); It; ++It)
			{
				AEIUnit* U = *It;
				if (!U->ScriptId || Owner.OutOfSpellWorld(*U) || (A[7].num && !U->IsAlive())) continue;
				const auto Position = Metres(U->LogicLocation());
				const int Sector = Search.sectorOf(Position);
				if (Sector < 0 || !EIArenaHooks::Scope(Source,U,true)) continue;
				if (A[11].num && ei::spells::areaFlyer(U->MoveClass(), U->Stats.Altitude)) continue;
				const auto* Other = Cast<AEIUnitAI>(U->GetController());
				const bool Enemy = Source && ((AI && AI->IsHostile(U)) || (Other && Other->IsHostile(Source)));
				if (!Search.sideAllows(Source!=nullptr,Enemy,A[6].num!=0,A[10].num!=0)) continue;
				if (A[9].num && Source && !Owner.FilterAllows(Source,Spell,U)) continue;
				if (A[8].num)
				{
					FCollisionQueryParams Query;
					Query.AddIgnoredActor(Resolve(A[1].obj));
					Query.AddIgnoredActor(U);
					if (Owner.GetWorld()->LineTraceTestByChannel(Center+FVector(0,0,100),U->GetPawnViewLocation(),ECC_WorldStatic,Query)) continue;
				}
				Search.add(U->ScriptId, Position, Sector, Nav ? Nav->SectorEntry(U) : 0);
			}
			return Value::groupOf(Search.ids());
		}
		if (Name == "~spell.Stat" && StatChanges && A.size() >= 4)
		{
			using EOp = FEIScriptStatOps::EOp;
			const auto Field = FEIScriptStatOps::Find(A[2].str);
			if (Field == FEIScriptStatOps::Count) return {};
			const EOp Op = A[1].str == "Subtract" ? EOp::Subtract : A[1].str == "Multiply" ? EOp::Multiply :
				A[1].str == "Larger" ? EOp::Largest : EOp::Add;
			StatChanges->Add(FEIScriptStatOps::FChange{Field,Op,A[3].num});
			return {};
		}
		const bool bBolt = Name == "~spell.Bolt" && A.size() >= 12;
		if (bBolt || (Name == "~spell.Sound" && A.size() >= 8))
		{
			std::string Label = bBolt ? Spell.code : A[1].str;
			if (!bBolt)
			{
				for (char& C : Label) if (C == '\\') C = '/';
				if (!ei::archives::safePath(Label)) return {};
			}
			const FString Cue = UTF8_TO_TCHAR(Label.c_str());
			const bool bMoving = !bBolt && A.size()==11;
			const int32 Part = bBolt ? EISpellScriptCue::Bolt : bMoving ? EISpellScriptCue::MovingSound : EISpellScriptCue::Sound;
			const FVector Start = At(bBolt ? 1 : 2), End = bBolt ? At(5) : bMoving ? FVector(A[8].num*100.,A[9].num*-100.,A[10].num*100.) : Start;
			if (bMoving && (End.GetAbsMax()>1.e8 || VisualsThisTick++ >= 256)) return {};
			const FVector Params = bBolt ? FVector(A[9].num,A[10].num,A[11].num) : FVector(A[6].num,A[7].num,0);
			AEIUnit* From = Resolve(A[bBolt ? 1 : 2].obj);
			AEIUnit* To = bBolt ? Resolve(A[5].obj) : nullptr;
			if (Cue.IsEmpty() || Cue.Len() > 128 || Start.ContainsNaN() || End.ContainsNaN() || Params.ContainsNaN()) return {};
			if (bBolt)
			{
				if (VisualsThisTick >= 256 || Visuals.Num() >= 256 || Owner.NextScriptCast > 16777215 ||
					FMath::Abs(Params.X) > 1000 || Params.Y < 0 || Params.Y > 3600) return {};
				++VisualsThisTick;
				auto& V = Visuals.AddDefaulted_GetRef();
				V.Part = EISpellScriptCue::Bolt;
				V.Handle = Owner.NextScriptCast++;
				V.Name = Cue;
				V.From = From;
				V.Carrier = To;
				V.Origin = Start;
				V.EndPoint = End;
				V.Params = Params;
				V.Left = int32(Params.Y);
				VisualCue(V,Part);
				return N(float(V.Handle));
			}
			Owner.PresentCue(Cue, Part, Start, Params, End, {}, From, To);
			EICoopBroadcast::SpellCue(&Owner, Cue, Part, Start, Params, End, {}, From, To);
			return {};
		}
		AEIUnit* U = A.size() > 1 ? Resolve(A[1].obj) : nullptr;
		if (Name == "~spell.Reveal" && A.size() == 2)
		{
			if (auto* Fog = UEIUnitFogSubsystem::Get(&Owner)) Fog->Reveal(Caster.Get(),U);
			return {};
		}
		if (Name == "~spell.Shout" && A.size() == 3)
		{
			// Ack routes the line and portrait reaction to the controlling seat.
			if (IsValid(U) && !U->bAbsent && EIArenaHooks::Scope(Caster.Get(),U,true))
				UEIAudioSubsystem::Ack(U,int32(A[2].num));
			return {};
		}
		if (Name == "~spell.Move" && A.size() == 5)
		{
			auto* Scripts = UEIScriptSubsystem::Get(&Owner);
			const float X = A[2].num, Y = A[3].num;
			if (!Scripts || !IsValid(U) || U->bAbsent || !EIArenaHooks::Scope(Caster.Get(),U,true)
				|| !(FMath::Abs(X)<1.e9f && FMath::Abs(Y)<1.e9f)) return N(0);
			FVector Dest(double(X)*100.,double(Y)*-100.,U->LogicLocation().Z);
			if (!EIArenaHooks::PointScope(U,Dest)) return N(0);
			if (A[4].num)
			{
				// As for Teleport, lift the mover's stamp and only accept the requested point.
				if (const auto* Map = AEIMapActor::Find(U)) Dest.Z = Map->HeightAtEI(X,Y)*100.;
				FVector Walk;
				if (!EINavQuery::Project(&Owner,U,Dest,0.f,Walk,FVector(50,50,250),Cast<AAIController>(U->GetController()))
					|| FVector::Dist2D(Walk,Dest)>Owner.TeleportExactCm) return N(0);
			}
			// Share SetCP's order cancellation and logical, visual and grid updates.
			Scripts->RelocateUnit(U,X,Y,U->ScriptPlacementZ);
			return N(1);
		}
		const bool bApply = Name == "~spell.Apply" && A.size() >= 7;
		const auto* AppliedRow = bApply ? EffectRow(A[2].str) : nullptr;
		if (bApply && !AppliedRow) return N(-1); // Validate even with no target.
		if ((Name == "~spell.Has" || Name == "~spell.Remove") && A.size() >= 3)
			return N(float(MatchingEffects(U,A[2].str,Name == "~spell.Remove")));
		if (Name == "~spell.IsUnit" || Name == "~spell.IsDead" || Name == "~spell.IsHurt")
		{
			if (!IsValid(U) || U->bAbsent) return N(0);
			if (Name == "~spell.IsUnit") return N(1);
			if (Name == "~spell.IsDead") return N(!U->IsAlive());
			if (const bool* Packed = Owner.ScriptHurtBeforeWrite.Find(U)) return N(*Packed);
			return N(ei::spells::scriptHurt(U->HP,U->Stats.MaxHP));
		}
		if (Name == "~spell.CanAffect" && !U)
		{
			// Spell::CanAffect accepts any existing object before it needs a
			// unit for restrictions. Ownerless casts bypass even those.
			return N(A.size() > 1 && HasMapObject(A[1].obj) && (!Caster.IsValid() || !(Spell.filter & 0xffffu)));
		}
		if (!U) return N(0);
		// SpellEffect::HitUnit checks the target before choosing who gets
		// named as attacker. Effect ticks have neither caster nor attacker.
		const bool bCastHit = Name == "~spell.Damage";
		if (bCastHit || Name == "~spell.CanAffect")
		{
			if (Caster.IsValid() && !Owner.FilterAllows(Caster.Get(),Spell,U)) return N(0);
			if (!bCastHit) return N(1);
		}
		// EI-Rebuild publishes packed vitals after the dirty-state pass.
		if (Name == "~spell.Heal" || Name == "~spell.Damage" || Name == "~spell.EffectDamage")
			Owner.ScriptHurtBeforeWrite.FindOrAdd(U,ei::spells::scriptHurt(U->HP,U->Stats.MaxHP));
		if (Name == "~spell.Heal" && A.size() >= 3) return N(U->Heal(A[2].num));
		if ((Name == "~spell.Damage" || Name == "~spell.EffectDamage") && A.size() >= 4)
		{
			static const std::string Types[] = {"piercing","slashing","crushing","fire","acid","lightning","general"};
			const auto* Type = std::find(std::begin(Types),std::end(Types),A[3].str);
			if (Type == std::end(Types)) return N(0);
			auto Hit = Spell;
			Hit.effect = FMath::Max(0.f,A[2].num);
			Hit.duration = A.size() >= 6 ? ei::spells::scriptSplit(A[5].num) : 1;
			const float Before = U->HP;
			const bool bOwnerOnly = bCastHit && A.size() >= 5 && A[4].num != 0.f;
			Owner.SpellDamage(bCastHit ? Caster.Get() : nullptr,Hit,U,bOwnerOnly,int32(Type-Types));
			return N(FMath::Max(0.f,Before-U->HP));
		}
		if (AppliedRow && Effects.Num() < 256 && U->IsAlive())
		{
			// Active copies share the object limit. Detached records are queued hooks only.
			int32 Count = 0;
			for (const auto& Pair : U->Buffs) Count += 1 + int32(Pair.second.held.size());
			for (const auto& State : Owner.ScriptCasts)
				for (const auto& Old : State->Effects)
					if (Old.Unit.Get() == U && !Old.bRemoved) ++Count;
			if (Count >= 255) return N(0);
			FEffect Added;
			Added.Kind = A[2].str;
			Added.Proto = AppliedRow;
			Added.Unit = U;
			Added.Left = int32(FMath::Clamp(A[3].num,1.f,1000000.f));
			Added.Value = A[4].num;
			Added.Power = A[5].num;
			Added.Radius = A[6].num;
			const auto Script = ei::Database::text(*AppliedRow,"script");
			if (Script.empty())
			{
				// A stock kind keeps its ordinary timing, save record and presentation.
				ei::spells::Spell Stock;
				Stock.proto = AppliedRow;
				Stock.code = Stock.id = Added.Kind;
				Stock.duration = Added.Left;
				Stock.effect = Added.Value;
				Stock.radius = Added.Radius;
				Owner.ApplyBuff(Stock,U,Added.Power);
				return N(0);
			}
			if (!EIMods::Current().spellScripts.count(Script)) return N(0);
			// StartScriptCast currently creates combat casts only (no constant item flag).
			for (const auto& State : Owner.ScriptCasts)
			{
				for (auto& Old : State->Effects)
					if (Old.Kind == Added.Kind && Old.Unit.Get() == U && !Old.bRemoved && ei::spells::renews(
						Old.Left,Old.Value,Old.Radius,false,Added.Left,Added.Value,Added.Radius,false))
					{
						Old.bRenewed = true;
						Old.bRemoved = true;  // the new selection replaces its stats in one pass
					}
			}
			EffectCue(Effects.Add_GetRef(Added),false);
		}
		if (Name == "~spell.EffectRemove" && Current) return N(Current->Detach());
		return N(0);
	}

	void Hook(FEffect& E, const char* Name, const char* Reason = "")
	{
		// Apply runs inside Lua. Load a second module only after that call unwinds.
		if (E.Kind != Spell.code)
		{
			const auto& Scripts = EIMods::Current().spellScripts;
			const auto It = Scripts.find(ei::Database::text(*E.Proto,"script"));
			if (It == Scripts.end() || !VM.ensureSpell(E.Kind,It->second)) return;
		}
		Current = &E;
		VM.spell("effect",{Value::string(Name),Value::string(E.Kind),Value::number(float(Id)),
			Value::object(Ref(E.Unit.Get())),Value::number(float(E.Left)),Value::number(StatChanges ? FMath::Max(0.f,E.Value) : E.Value),Value::string(Reason),
			Value::number(E.Power),Value::number(E.Radius),Value::object(Ref(Caster.Get()))});
		Current = nullptr;
	}

	// ActiveEffectStats::Of selects the largest value per kind, then runs the
	// kinds in database order. The prototype pointers are rows of one vector.
	static void RefreshStats(UEISpellSubsystem& System, AEIUnit* U, bool bRestoring = false)
	{
		if (!U) return;
		struct FSource { FEIScriptCast* Cast = nullptr; FEffect* Effect = nullptr; };
		std::map<const ei::DbRow*,FSource> Selected;
		TArray<FEffect*> Copies;
		for (const auto& State : System.ScriptCasts)
			for (auto& E : State->Effects)
			{
				if (E.Unit.Get() != U) continue;
				Copies.Add(&E);
				if (E.bRemoved || (bRestoring && E.bFresh) || !U->IsAlive()) continue;
				auto& Slot = Selected[E.Proto];
				if (!Slot.Effect || E.Value > Slot.Effect->Value) Slot = {State.Get(),&E};
			}
		bool bChanged = false;
		for (auto* E : Copies)
		{
			const auto It = Selected.find(E->Proto);
			const bool bSelected = It != Selected.end() && It->second.Effect == E;
			bChanged |= E->bSelected != bSelected;
			E->bSelected = bSelected;
		}
		if (!bChanged) return;
		if (!U->ScriptStatOps) U->ScriptStatOps = MakeShared<FEIScriptStatOps>();
		auto& ByKind = U->ScriptStatOps->ByKind;
		ByKind.clear();
		for (auto& Pair : Selected)
		{
			auto& Source = Pair.second;
			TGuardValue<TArray<FEIScriptStatOps::FChange>*> Guard(Source.Cast->StatChanges,&ByKind[Pair.first]);
			Source.Cast->Hook(*Source.Effect,"OnStats");
		}
		const auto Ops = U->ScriptStatOps;
		TGuardValue<bool> Restoring(Ops->bRestoring, bRestoring);
		U->RefreshBuffs();
	}

	void Step()
	{
		auto N = Value::number;
		auto O = Value::object;
		// Deliver queued applications and renewals in insertion order.
		for (int32 I=0; I<Effects.Num(); )
		{
			FEffect& E = Effects[I];
			AEIUnit* U = E.Unit.Get();
			if (E.bFresh && U && U->IsAlive())
			{
				E.bFresh = false;
				// An application queued before removal still gets its hook.
				if (!E.bRemoved) RefreshStats(Owner,U);
				Hook(E,"OnEffectApplied");
				if (!E.bRemoved && U->IsAlive()) { ++I; continue; }
			}
			else if (U && U->IsAlive() && !E.bRemoved && --E.Left > 0)
			{
				Hook(E,"OnEffectTick");
				if (!E.bRemoved && U->IsAlive()) { ++I; continue; }
			}
			const char* Reason = E.bRenewed ? "renewed" : E.bRemoved ? "removed" : !U || !U->IsAlive() ? "died" : "expired";
			// Choose the surviving copy before changing health limits. Clearing
			// the old value first can permanently clamp wounds to the base pool.
			E.bRemoved = true;
			RefreshStats(Owner,U);
			EffectCue(E,true);
			Hook(E,"OnEffectEnded",Reason);
			Effects.RemoveAt(I);
		}
		if (bEnded) return;
		VisualsThisTick = 0;
		for (int32 I=Visions.Num()-1; I>=0; --I)
		{
			auto& V = Visions[I];
			if ((V.Left > 0 && !--V.Left) || !V.Seer.IsValid() || !V.Observer.IsValid()) DropVision(I);
		}
		for (int32 I=Visuals.Num()-1; I>=0; --I)
		{
			auto& V = Visuals[I];
			if (!V.IsBolt())
			{
				FlushControls(V);
				V.Origin += V.Velocity;
			}
			if ((V.Left > 0 && !--V.Left) || (!V.IsBolt() && V.Carrier.IsStale())) DropVisual(I);
			else if (V.IsLoop() && --V.NextClip <= 0) PlayClip(V,false);
		}
		SyncFootprint();
		// TickOwned detaches every arrival before the first OnHit. Callbacks
		// may launch more flights, all of which start moving next tick.
		TArray<FFlight> Arrivals;
		for (FFlight& F : Flights)
		{
			if (!F.Handle) continue;
			if (F.Target.IsValid()) F.Point = F.Target->LogicLocation();
			const FVector Delta = F.Point-F.Position;
			const double Travel = F.Speed * (100. / 15.);
			if (Delta.Size() > Travel) { F.Position += Delta.GetSafeNormal()*Travel; continue; }
			FlightCue(F,true);
			Arrivals.Add(MoveTemp(F));
			F.Handle = 0;
		}
		Flights.RemoveAll([](const FFlight& F){ return !F.Handle; });
		if (!Arrivals.IsEmpty())
		{
			if (!VM.spell("advance",{N(float(Id)),O(Ref(Caster.Get())),O(TargetRef())})) { End(); return; }
			for (const FFlight& F : Arrivals)
			{
				const auto Hit = Metres(F.Point);
				const int64 Victim = Ref(F.Target.Get());
				if (!VM.spell("hit",{N(float(Id)),N(float(F.Key)),O(Victim),N(Hit.x),N(Hit.y),N(Hit.z)})) End();
				if (bEnded) return;
			}
		}
		if (!VM.spell("step",{N(float(Id)),O(Ref(Caster.Get())),O(TargetRef())})) End();
	}
};

void UEISpellSubsystem::StartScriptCast(const ei::spells::Spell& P, AEIUnit* Caster, AEIUnit* Target, const FVector& Point, int64 MapTarget)
{
	if (!UEIAuthoritySubsystem::HasSimulationAuthority(this)) return;
	const auto& Scripts = EIMods::Current().spellScripts;
	const auto Found = Scripts.find(ei::Database::text(*P.proto,"script"));
	if (Found == Scripts.end()) return;
	const FVector From = Caster ? Caster->LogicLocation() : (bHasSource ? Source : Point);
	auto Aim = FEIScriptCast::Metres(Target ? Target->LogicLocation() : Point);
	const auto* Nav = UEIGridNav::Get(this);
	Aim.z = ei::spells::scriptAimHeight(Nav ? Nav->View() : nullptr, Aim.x, Aim.y);
	if (P.flags & 0x20000000u)  // AtPoint retains the aim but tracks no object.
	{
		Target = nullptr;
		MapTarget = 0;
	}
	const auto State = MakeShared<FEIScriptCast>(*this,P,NextScriptCast++);
	State->Caster = Caster;
	State->Target = Target;
	State->MapTarget = Target ? 0 : MapTarget;
	if (!State->VM.spell("link", {}) || !State->VM.loadSpell(P.code,Found->second)) return;
	ScriptCasts.Add(State);
	if (!ei::spells::startScript(State->VM,P,State->Id,FEIScriptCast::Ref(Caster),State->TargetRef(),
		FEIScriptCast::Metres(From),Aim)) State->End();
}

void UEISpellSubsystem::TickScriptCasts()
{
	ScriptHurtBeforeWrite.Reset();
	const auto Active = ScriptCasts;
	for (const auto& State : Active) State->Step();
	ScriptCasts.RemoveAll([](const auto& State){ return State->bEnded && State->Effects.IsEmpty(); });
}

void UEISpellSubsystem::SaveScriptCasts(TArray<FEISavedSpell>& Out, TFunctionRef<int32(const AEIUnit*)> Ref) const
{
	for (const auto& State : ScriptCasts)
	{
		auto Write = [&](int32 Kind, AEIUnit* T) -> FEISavedSpell&
		{
			FEISavedSpell& S = Out.AddDefaulted_GetRef();
			S.Kind = Kind;
			S.LuaCast = State->Id;
			S.Spell = UTF8_TO_TCHAR(State->Spell.id.c_str());
			S.Caster = Ref(State->Caster.Get());
			S.Target = Ref(T);
			if (State->Caster.IsValid() && State->Caster->bPet) S.CasterPet = State->Caster->PetId;
			if (T && T->bPet) S.TargetPet = T->PetId;
			return S;
		};
		auto& Cast = Write(8,State->Target.Get());
		if (State->MapTarget) Cast.LuaMapTarget = State->TargetRef();
		const auto Bytes = State->VM.checkpoint();
		Cast.LuaCheckpoint.Append(reinterpret_cast<const uint8*>(Bytes.data()),int32(Bytes.size()));
		Cast.bHit = State->bEnded;
		Cast.Ticks = NextScriptCast;
		// Kind 8 stores the final shape in EI metres. Older casts have
		// Counter == 0. VM replay consumes recorded calls without grid writes.
		if (const auto& Shape = State->Footprint)
		{
			Cast.Counter = 1;
			Cast.Point = FVector(Shape->at.x,Shape->at.y,0);
			Cast.Span = FVector(Shape->span.x,Shape->span.y,Shape->span.z);
			Cast.Radius = Shape->radius;
			Cast.bWall = Shape->wall;
		}
		for (const auto& V : State->Visions)
		{
			auto& S = Write(17,V.Seer.Get());
			S.Caster = Ref(V.Observer.Get());
			S.CasterPet = V.Observer.IsValid() && V.Observer->bPet ? V.Observer->PetId : FGuid();
			S.Ticks = V.Handle;
			S.Left = V.Left;
			S.Counter = State->VisionSeat(V.Handle) ? 1 : 0;
		}
		// Kind 11 stores the source state. VM replay restores handles without
		// playing previous emissions, sounds or hits a second time.
		for (const auto& V : State->Visuals)
		{
			auto& S = Write(V.IsBolt() ? 13 : V.IsLight() ? 14 : V.IsLoop() ? 15 : 11,V.Carrier.Get());
			if (V.IsBolt())
			{
				// Kind 13 stores both arc endpoints independently of the cast targets.
				S.Caster = Ref(V.From.Get());
				S.CasterPet = V.From.IsValid() && V.From->bPet ? V.From->PetId : FGuid();
			}
			S.Spell = V.Name;
			S.bNeedsTarget = V.Carrier.IsValid();
			S.Ticks = V.Handle;
			S.Left = V.Left;
			S.Pos = V.Origin;
			S.Span = V.Params;
			S.Point = V.IsBolt() ? V.EndPoint : V.Velocity;
			if (V.IsLoop())
			{
				S.Counter = V.Sequence;
				S.Seconds = float(V.NextClip);
				for (const auto& Clip : V.Clips)
				{
					auto& Entry = Write(16,nullptr);
					Entry.Ticks = V.Handle;
					Entry.Spell = Clip;
				}
			}
			for (const auto& Control : V.Inputs)
			{
				auto& Input = Write(12,nullptr);
				Input.Spell = Control.Key;
				Input.Ticks = V.Handle;
				Input.Counter = Control.Part;
				Input.Pos = Control.Value;
			}
		}
		for (const auto& F : State->Flights)
		{
			if (!F.Handle) continue;
			auto& S = Write(9,F.Target.Get());
			S.Counter = F.Key;
			S.Ticks = F.Handle;
			S.Pos = F.Position;
			S.Point = F.Point;
			S.Seconds = F.Speed;
			S.Spell = F.Look;
			S.MissileSound = F.Clip;
			S.Radius = F.Size;
		}
		for (const auto& E : State->Effects)
		{
			auto& S = Write(10,E.Unit.Get());
			S.Spell = UTF8_TO_TCHAR(E.Kind.c_str());
			S.Left = E.Left;
			S.Ticks = E.LookHandle;
			S.Radius = E.Radius;
			S.Span = FVector(E.Value,E.Power,0);
			S.bHit = E.bFresh;
			S.Counter = E.bRenewed ? 2 : E.bRemoved ? 1 : 0; // Detached, with OnEffectEnded still queued.
		}
	}
}

void UEISpellSubsystem::ReserveScriptCasts(const TArray<FEISavedSpell>& Held)
{
	// A cast begun while these wait must not take their cast, source or flight numbers.
	for (const FEISavedSpell& S : Held)
		if (S.Kind == 8 && S.Ticks > 0 && S.Ticks <= 16777216) NextScriptCast = FMath::Max(NextScriptCast, S.Ticks);
}

void UEISpellSubsystem::RestoreScriptCasts(const TArray<FEISavedSpell>& In, TFunctionRef<AEIUnit*(int32)> UnitOf,
	TFunctionRef<AEIUnit*(const FGuid&)> PetOf, bool bJoin)
{
	// bJoin: spells that waited for their guest's hero join the ones already running.
	if (!bJoin)
	{
		ScriptHurtBeforeWrite.Reset();
		for (const auto& Previous : ScriptCasts)
		{
			for (auto& E : Previous->Effects) E.ClearStats();
			Previous->End();
		}
		ScriptCasts.Reset();
	}
	TSet<AEIUnit*> RestoredUnits;
	TSharedPtr<FEIScriptCast> State;
	for (const auto& S : In)
	{
		if (S.Kind < 8 || S.Kind > 17) continue;
		auto* T = S.TargetPet.IsValid() ? PetOf(S.TargetPet) : UnitOf(S.Target);
		if (S.Kind == 8)
		{
			State.Reset();
			const auto P = ei::spells::parse(*UEIGameDataSubsystem::Db(this),TCHAR_TO_UTF8(*S.Spell));
			if (!P.proto || S.LuaCheckpoint.IsEmpty() || S.LuaCast <= 0 || S.LuaCast > 16777215 ||
				!EIMods::Current().spellScripts.count(ei::Database::text(*P.proto,"script"))) continue;
			auto Loaded = MakeShared<FEIScriptCast>(*this,P,S.LuaCast);
			const std::string Data(reinterpret_cast<const char*>(S.LuaCheckpoint.GetData()),S.LuaCheckpoint.Num());
			if (!Loaded->VM.restore(Data)) continue;
			State = Loaded;
			State->Caster = S.CasterPet.IsValid() ? PetOf(S.CasterPet) : UnitOf(S.Caster);
			State->Target = T;
			if (!T && !(P.flags & 0x20000000u)) State->MapTarget = S.LuaMapTarget;
			State->bEnded = S.bHit;
			if (!State->bEnded && S.Counter == 1)
				State->Block({{float(S.Point.X),float(S.Point.Y)},S.Radius,{float(S.Span.X),float(S.Span.Y),float(S.Span.Z)},S.bWall,0});
			NextScriptCast = FMath::Max(NextScriptCast,State->Id+1);
			if (S.Ticks > 0 && S.Ticks <= 16777216) NextScriptCast = FMath::Max(NextScriptCast,S.Ticks);
			ScriptCasts.Add(State);
		}
		else if (State && State->Id == S.LuaCast)
		{
			if (S.Kind == 9)
			{
				auto& F = State->Flights.AddDefaulted_GetRef();
				F.Key = S.Counter;
				// Pre-handle saves recorded the payload serial as Missile's result.
				F.Handle = S.Ticks > 0 ? S.Ticks : F.Key;
				if (F.Handle < 16777216) NextScriptCast = FMath::Max(NextScriptCast,F.Handle+1);
				F.Target = T;
				F.Position = S.Pos;
				F.Point = S.Point;
				F.Speed = S.Seconds;
				// Pre-look flight saves have zero Radius and the cast spell id.
				if (S.Radius > 0 && S.Radius <= 10000 && S.Spell.Len() <= 128 &&
					F.Speed > 0 && F.Speed < 1.e6f && AEIParticles::ScriptType(TCHAR_TO_UTF8(*S.Spell)))
				{
					F.Look = S.Spell;
					if (FEIScriptCast::ValidClip(S.MissileSound)) F.Clip = S.MissileSound;
					F.Size = S.Radius;
					State->FlightCue(F,false);
				}
			}
			else if (S.Kind == 12)
			{
				if (State->Visuals.IsEmpty() || State->Visuals.Last().Part != EISpellScriptCue::Particle || State->Visuals.Last().Handle != S.Ticks ||
					S.Spell.IsEmpty() || S.Spell.Len()>128 || S.Pos.ContainsNaN() || S.Pos.GetAbsMax()>1.e8 ||
					S.Counter < EISpellScriptCue::Scalar || S.Counter > EISpellScriptCue::Fire) continue;
				auto& V = State->Visuals.Last();
				auto& Input = V.Inputs.AddDefaulted_GetRef();
				Input.Key = S.Spell;
				Input.Part = S.Counter;
				Input.Value = S.Pos;
				Input.bDirty = true;
			}
			else if (S.Kind == 17)
			{
				auto* Observer = S.CasterPet.IsValid() ? PetOf(S.CasterPet) : UnitOf(S.Caster);
				if (!Observer || !T || State->bEnded || State->Visions.Num() >= 32 ||
					S.Ticks <= 0 || S.Ticks > 16777215 || S.Left < 0) continue;
				auto& V = State->Visions.AddDefaulted_GetRef();
				V.Seer = T;
				V.Observer = Observer;
				V.Handle = S.Ticks;
				V.Left = S.Left;
				NextScriptCast = FMath::Max(NextScriptCast,V.Handle+1);
				if (S.Counter == 1) State->ShowVision(V);
			}
			else if (S.Kind == 16)
			{
				if (State->Visuals.IsEmpty() || !FEIScriptCast::ValidClip(S.Spell)) continue;
				auto& V = State->Visuals.Last();
				if (V.IsLoop() && V.Handle == S.Ticks && V.Clips.Num()<32) V.Clips.Add(S.Spell);
			}
			else if (S.Kind == 11 || S.Kind == 13 || S.Kind == 14 || S.Kind == 15)
			{
				if (State->bEnded || State->Visuals.Num() >= 256 || S.Ticks <= 0 || S.Ticks > 16777215 ||
					S.Left < 0 || S.Spell.Len() > 128 || (S.bNeedsTarget && !T) ||
					S.Pos.ContainsNaN() || S.Span.ContainsNaN() || S.Point.ContainsNaN()) continue;
				auto& V = State->Visuals.AddDefaulted_GetRef();
				V.Handle = S.Ticks;
				V.Left = S.Left;
				V.Name = S.Spell;
				V.Carrier = T;
				V.Origin = S.Pos;
				V.Params = S.Span;
				if (S.Kind == 13) V.Part = EISpellScriptCue::Bolt;
				if (S.Kind == 14) V.Part = EISpellScriptCue::Light;
				if (S.Kind == 15)
				{
					V.Part = EISpellScriptCue::SoundLoop;
					V.Sequence = FMath::Clamp(int32(S.Counter),0,16777215);
					V.NextClip = S.Seconds >= 1 && S.Seconds <= 16777215 ? int32(S.Seconds) : 1;
				}
				if (V.IsBolt())
				{
					V.From = S.CasterPet.IsValid() ? PetOf(S.CasterPet) : UnitOf(S.Caster);
					V.EndPoint = S.Point;
				}
				else V.Velocity = S.Point;
				NextScriptCast = FMath::Max(NextScriptCast,V.Handle+1);
				// Resume on the next clip boundary, never replay the opener.
				if (!V.IsLoop()) State->VisualCue(V,V.Part);
			}
			else if (T)
			{
				// Earlier kind 10 children stored the parent id, including any runes.
				const std::string Saved = TCHAR_TO_UTF8(*S.Spell);
				const auto& Kind = Saved == State->Spell.id ? State->Spell.code : Saved;
				const auto* Proto = State->EffectRow(Kind);
				if (!Proto) continue;
				auto& E = State->Effects.AddDefaulted_GetRef();
				E.Kind = Kind;
				E.Proto = Proto;
				E.Unit = T;
				E.Left = S.Left;
				E.Radius = S.Radius;
				E.Value = float(S.Span.X);
				E.Power = float(S.Span.Y);
				E.bFresh = S.bHit;
				E.bRemoved = S.Counter != 0;
				E.bRenewed = S.Counter == 2;
				if (!E.bRemoved)
				{
					if (S.Ticks > 0 && S.Ticks <= 16777215) E.LookHandle = S.Ticks;
					State->EffectCue(E,false);
					if (!E.bFresh) RestoredUnits.Add(T);
				}
			}
		}
	}
	for (auto* U : RestoredUnits) FEIScriptCast::RefreshStats(*this,U,true);
}
