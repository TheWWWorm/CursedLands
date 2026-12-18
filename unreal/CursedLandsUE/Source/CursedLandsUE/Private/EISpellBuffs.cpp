// The magic-effect spells (game/spells.gd Spells.apply's lasting effects and
// _buff; ParticleFx.magic_fx; SpellSounds.effect): the effect goes on the
// target (AEIUnit::AddBuff) and counts down a logic tick at a time; the
// "magicfx" visuals ride on the unit for the duration (lichdom's and
// strength / weakness's bursts at its start and, negated, at its end); the
// effect's start.wav at the unit, end.wav when it ends (FeebleMind loops
// circle.wav meanwhile, Stench sounds 1..3 every 16 ticks); a named unit
// hears the end warning (magic\end1.wav) while an effect has under 30 ticks
// left. A load brings effects back as already running (RestoreBuffs).
// Invisibility's screen door is the figure's (AEIUnit::Tick, SetStealth). The
// script EnemyNear check reads stench through AEIUnit::Smell.

#include "EISpells.h"
#include "EIUnitView.h"

#include "Components/AudioComponent.h"
#include "EIAudioSubsystem.h"
#include "EIObjectActivity.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EICoopReplica.h"
#include "EICoopSessionSubsystem.h"

void UEISpellSubsystem::ApplyBuff(const ei::spells::Spell& P, AEIUnit* Target, float VisualPower)
{
	std::string Name;
	ei::spells::Buff B;
	if (!Target || !ei::spells::buffOf(P.code, float(P.effect), int32(P.duration), Target->Stats.WeaponTypeId == 16, Name, B))
	{
		++Unported;
		return;
	}
	B.strength = float(P.radius);  // MapEffect::strength: the renewal rule compares the casts' radii
	B.ending = bAutoHeal;          // MapEffect::ending: an item's constant cast (PAR-040ab49)
	// AUD-044e0d8: an item's constant enchantment casts in the equipment phase, after the units' effect
	// countdown (world.gd: units, then session._ic_spells; unit.gd _tick_effects), so its new copy keeps its full
	// counter through that tick. Here the unit's actor tick casts it (AEIUnit::ConstantSpells) and this subsystem's
	// countdown follows later in the same frame when the buff clock crosses the logic tick in it: the copy gets that
	// tick back. A cast in a frame without the countdown, and any other cast, keep the authored duration.
	if (bAutoHeal && GetWorld() && BuffClock + GetWorld()->GetDeltaSeconds() >= ei::play::LogicTick - LogicSumSlack)
	{
		++B.ticks;
		++EquipmentPhaseTicks;
	}
	// The magicfx event comes first (its visuals and sounds), then the effect.
	const FString Effect = UTF8_TO_TCHAR(Name.c_str());
	if (ei::spells::magicEffectShown(P.code))
	{
		const float Power = VisualPower >= 0.f ? VisualPower : ei::spells::strength(P);
		MagicFx(Target, UTF8_TO_TCHAR(P.code.c_str()), float(P.duration) * ei::play::LogicTick, Power);
		Target->BuffShown.Add(Effect, {UTF8_TO_TCHAR(P.code.c_str()), Power});
		if (bAutoHeal) Target->BuffQuiet.Add(Effect);  // MagicFx's warn: an automatic cast has none
		else Target->BuffQuiet.Remove(Effect);
	}
	else
	{
		Target->BuffShown.Remove(Effect);
		Target->BuffQuiet.Remove(Effect);
	}
	Target->AddBuff(Name, B);
	BuffedUnits.AddUnique(Target);
	++BuffsApplied;
	LastBuff = UTF8_TO_TCHAR(Name.c_str());
	LastBuffState = FString::Printf(TEXT("ticks %d actions %.4f max_hp %.4f damage_mul %.6f prot_fire %.2f sight_cm %.0f cannot_cast %d"),
		B.ticks, Target->Actions(), Target->Stats.MaxHP, Target->BuffDamageMul(), ei::spells::buffProtection(Target->Buffs, "fire"),
		Target->SightCm(), Target->CannotCast() ? 1 : 0);
}

void UEISpellSubsystem::RestoreBuffs(AEIUnit* U, bool bShow)
{
	if (!U || U->Buffs.empty())
	{
		return;
	}
	BuffedUnits.AddUnique(U);
	++BuffsRestored;
	for (const TPair<FString, TPair<FString, float>>& It : U->BuffShown)
	{
		const auto B = U->Buffs.find(TCHAR_TO_UTF8(*It.Key));
		if (bShow && B != U->Buffs.end() && B->second.ticks > 0)
		{
			// AUD-cdcb969: an automatic cast's effect stays without its warning after a load.
			TGuardValue<bool> Quiet(bAutoHeal, U->BuffQuiet.Contains(It.Key));
			MagicFx(U, It.Value.Key, float(B->second.ticks) * ei::play::LogicTick, It.Value.Value, true);
			++BuffFxReplayed;
		}
	}
}

namespace
{
// The seat's shown actor for an effect, a unit or a replica, read through one presentation (ONE-fx-bone).
bool CarrierAlive(const AActor* A)
{
	EIUnitView::Presentation P;
	return EIUnitView::ReadPresentation(const_cast<AActor*>(A), P) && P.Alive;
}
FVector CarrierFeet(const AActor* A)
{
	EIUnitView::Presentation P;
	return EIUnitView::ReadPresentation(const_cast<AActor*>(A), P) ? P.Feet : FVector::ZeroVector;
}
// particle_system.gd spawn on the unit: the type's bone, k118/k11c, prewarmed for a replay, on every seat.
int32 SpawnOnCarrier(AEIParticles& Fx, int32 Type, AActor* A, float K, int32 LifeTicks, int32 Prewarm)
{
	return A && Fx.SpawnOnOwn(Type, A, K, LifeTicks, Prewarm) ? Fx.LastEffectId() : 0;
}
}

void UEISpellSubsystem::MagicFx(AEIUnit* U, const FString& Code, float Secs, float K, bool bReplay)
{
	// spells.gd broadcasts "magicfx" (a loaded save's replay stays local: a joiner replays the effect ledger).
	const bool bWarn = !bAutoHeal;
	const bool bNamed = U && ei::play::namedUnit(U->ScriptId, U->bPlayerUnit);
	if (!bReplay && U)
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(U)) Session->BroadcastMagicFx(*U, Code, Secs, K, bWarn, bNamed);
	PresentMagicFx(U, Code, Secs, K, bReplay, bWarn, bNamed);
}

void UEISpellSubsystem::PresentMagicFx(AActor* U, const FString& Code, float Secs, float K, bool bReplay, bool bWarn, bool bNamed)
{
	if (!U) return;
	// A normal cast has positive strength. Explicit removal stops its emitter
	// and takes the ordinary end burst and sound on the next presentation tick.
	if (!bReplay && Secs == 0.f && K == 0.f)
	{
		AEIParticles* Fx = AEIParticles::Find(this);
		MagicEmitters.RemoveAll([Fx, U, &Code](const FMagicEmitter& E)
		{
			if (E.Unit.Get() != U || E.Code != Code) return false;
			if (Fx && Fx->HasEffect(E.Id)) Fx->RemoveEffect(E.Id);
			return true;
		});
		for (auto& E : BurstEnds)
			if (E.Unit.Get() == U && E.Code == Code) E.Left = 1.f;
		for (auto& E : EffectSounds)
			if (E.Unit.Get() == U && E.Code == Code) E.Left = 1;
		return;
	}
	const std::string C = TCHAR_TO_UTF8(*Code);
	const int32 LifeTicks = FMath::Max(1, FMath::RoundToInt(Secs / ei::play::LogicTick));
	if (AEIParticles* Fx = AEIParticles::Find(this))
	{
		const int32 Type = ei::spells::magicFxType(C);
		if (C == "lichdom" || C == "strength" || C == "weak")
		{
			// _magic_burst: the start burst (strength +k, weakness -k), unless the
			// same power is already running (then only its end moves on); the end
			// burst negated after the duration.
			const float Kb = C == "weak" ? -K : K;
			FBurstEnd* Old = BurstEnds.FindByPredicate([U, &Code](const FBurstEnd& E) { return E.Unit.Get() == U && E.Code == Code; });
			if (!bReplay && (!Old || Old->K != Kb))
			{
				FxSpawns += SpawnOnCarrier(*Fx, Type, U, Kb, 0, 0) ? 1 : 0;
				if (Old)
				{
					FxSpawns += SpawnOnCarrier(*Fx, Type, U, -Old->K, 0, 0) ? 1 : 0;
				}
			}
			// AUD-e92b4e9: the end burst counts the effect's whole logic ticks, as its gameplay counter and end sound
			// do; a float of seconds less a tick each time came out a tick late (a 100-tick Strength on tick 101).
			if (Old)
			{
				Old->K = Kb;
				Old->Left = float(LifeTicks);
			}
			else
			{
				BurstEnds.Add({U, Code, Type, Kb, float(LifeTicks)});
			}
		}
		else if (Type != 0)
		{
			MagicEmitters.RemoveAll([Fx, U, &Code](const FMagicEmitter& E)
			{
				const bool bGone = !E.Unit.IsValid() || !Fx->HasEffect(E.Id);
				const bool bSame = E.Unit.Get() == U && E.Code == Code;
				if (bSame && !bGone) Fx->RemoveEffect(E.Id);
				return bGone || bSame;
			});
			if (const int32 Id = SpawnOnCarrier(*Fx, Type, U, K, LifeTicks, bReplay ? 30 : 0))
			{
				++FxSpawns;
				MagicEmitters.Add({U, Code, Id});
			}
		}
	}
	// SpellSounds.effect: a running one of the same code is replaced.
	const FString Dir = UTF8_TO_TCHAR(ei::spells::effectSoundDir(C).c_str());
	if (Dir.IsEmpty() && C != "stench")
	{
		return;
	}
	for (int32 I = EffectSounds.Num() - 1; I >= 0; --I)
	{
		if (EffectSounds[I].Unit.Get() == U && EffectSounds[I].Code == Code)
		{
			if (UAudioComponent* Loop = EffectSounds[I].Loop.Get())
			{
				Loop->Stop();
			}
			EffectSounds.RemoveAt(I);
		}
	}
	FEffectSound& E = EffectSounds.AddDefaulted_GetRef();
	E.Unit = U;
	E.Code = Code;
	E.Dir = Dir;
	E.Left = LifeTicks;
	E.bWarn = bWarn;  // magicfx "warn": not from an automatic cast
	E.bNamed = bNamed;
	if (!Dir.IsEmpty() && !bReplay)
	{
		PlaySpellSound(TEXT("magic\\") + Dir + TEXT("\\start.wav"), CarrierFeet(U), 10.0f, 50.0f);
	}
	if (C == "feeblemind")
	{
		E.Loop = UEIAudioSubsystem::SpellLoop(this, TEXT("magic\\FeebleMind\\circle.wav"), CarrierFeet(U));
		++SoundLoops;
	}
}

void UEISpellSubsystem::BuffTick()
{
	// GameUnit._tick_effects: every effect's counter, even on a dead unit.
	UEIObjectActivity* Activity = UEIObjectActivity::Get(this);
	for (int32 I = BuffedUnits.Num() - 1; I >= 0; --I)
	{
		AEIUnit* U = BuffedUnits[I].Get();
		if (!U)
		{
			BuffedUnits.RemoveAt(I);
			continue;
		}
		// A travelling party still absent in a revisit's catch-up is deployed after it, its effects
		// unaged (Godot's order; port audit AUD-4893563).
		if (U->bAbsent)
		{
			continue;
		}
		// world.gd: a frozen unit whose effect runs out on this tick is woken first (58d5d0), so its ordinary update
		// takes the end (the Rebirth fix, sleep_tick_effects; AUD-5b1480d: it lost the effect asleep).
		if (Activity && Activity->IsFrozen(U) && ei::spells::buffEndsThisTick(U->Buffs))
		{
			Activity->WakeUnit(U);
			++FrozenExpiryWakes;
		}
		for (const FString& Name : U->TickBuffs())
		{
			++BuffsEnded;
			LastBuffEnded = Name;
		}
		if (U->Buffs.empty())
		{
			BuffedUnits.RemoveAt(I);
		}
	}
	EffectPresentationTick();
}

void UEISpellSubsystem::EffectPresentationTick()
{
	AEIParticles* Fx = AEIParticles::Find(this);
	for (int32 I = BurstEnds.Num() - 1; I >= 0; --I)
	{
		FBurstEnd& E = BurstEnds[I];
		AActor* U = E.Unit.Get();
		if (!CarrierAlive(U))
		{
			BurstEnds.RemoveAt(I);  // _prune_magic_ends
			continue;
		}
		if ((E.Left -= 1.0f) > 0.0f)  // whole ticks (AUD-e92b4e9)
		{
			continue;
		}
		if (Fx)
		{
			FxSpawns += SpawnOnCarrier(*Fx, E.Type, U, -E.K, 0, 0) ? 1 : 0;
		}
		BurstEnds.RemoveAt(I);
	}
	for (int32 I = EffectSounds.Num() - 1; I >= 0; --I)
	{
		FEffectSound& E = EffectSounds[I];
		AActor* U = E.Unit.Get();
		UAudioComponent* Loop = E.Loop.Get();
		if (!CarrierAlive(U))
		{
			if (Loop)
			{
				Loop->Stop();
			}
			EffectSounds.RemoveAt(I);
			continue;
		}
		const FVector At = CarrierFeet(U);
		if (Loop)
		{
			Loop->SetWorldLocation(At);
		}
		if (--E.Left <= 0)
		{
			if (Loop)
			{
				Loop->Stop();
			}
			if (!E.Dir.IsEmpty())
			{
				++SoundEnds;
				PlaySpellSound(TEXT("magic\\") + E.Dir + TEXT("\\end.wav"), At, 10.0f, 50.0f);
			}
			EffectSounds.RemoveAt(I);
			continue;
		}
		if (E.Code == TEXT("stench") && --E.StenchIn <= 0)
		{
			E.StenchIn = 16;
			PlaySpellSound(FString::Printf(TEXT("magic\\Stench\\%d.wav"), FMath::RandRange(1, 3)), At, 10.0f, 50.0f);
		}
		// The end warning, one at a time per unit (not for an "ic" item's effect).
		if (E.bWarn && ei::spells::effectWarns(E.Left, E.bNamed) && !Warns.Contains(U))
		{
			static const FString Warn = TEXT("magic\\end1.wav");
			++EffectWarnings;
			PlaySpellSound(Warn, At, 8.0f, 20.0f);
			Warns.Add(U, FMath::Max(1, FMath::CeilToInt(UEIAudioSubsystem::SfxSeconds(this, Warn) / ei::play::LogicTick)));
		}
	}
	// A warning is playing until its length has passed.
	for (auto It = Warns.CreateIterator(); It; ++It)
	{
		if (!It.Key().IsValid() || --It.Value() <= 0)
		{
			It.RemoveCurrent();
		}
	}
}
