// The spell sounds (game/spell_sounds.gd SpellSounds.spell, played on the
// "spellfx" event as a spell is applied; ei::spells::spellSoundPlan): the
// start one-shot at the caster's feet or the spell's ground point, the
// missiles' loop homing 0.6667 m a tick from 1 m over the caster to 0.5 m
// over the target's feet with end.wav at the hit, the fireball's loop flying
// level to the point over ei::spells::fireballSoundTicks with end.wav there,
// and the walls' and the fog's loop at the point for their duration, then
// their end.wav. Teleport, fireworks and clairvoyance: EISpellTimed.cpp. Not
// ported yet: the sounds of link and possession (neither can be cast:
// Spells.cast_unit refuses them).

#include "EISpells.h"
#include "EIUnitView.h"

#include "Components/AudioComponent.h"
#include "EIAudioSubsystem.h"
#include "EIMapActor.h"
#include "EIArenaHooks.h"
#include "EIUnit.h"
#include "EngineUtils.h"

void UEISpellSubsystem::PlaySpellSound(const FString& Path, const FVector& Where, float MinM, float MaxM,
	TWeakObjectPtr<UAudioComponent>* OutPlaying)
{
	++SoundStarts;
	SoundsFound += UEIAudioSubsystem::SpellSound(this, Path, Where, MinM, MaxM, OutPlaying) ? 1 : 0;
	if (SoundLog.Num() < 12)
	{
		SoundLog.Add(Path);
	}
}

void UEISpellSubsystem::CastSound(AActor* Caster, const ei::spells::Spell& P, AActor* Target, const FVector& At)
{
	SendCue(2, Cast<AEIUnit>(Caster), P, At, TArray<AEIUnit*>(), Cast<AEIUnit>(Target));
	if (P.code == "teleport" || P.code == "clairvoyence" || P.code == "fireworks")
	{
		TimedSound(P, At);  // EISpellTimed.cpp
		return;
	}
	const ei::spells::SpellSoundPlan Plan = ei::spells::spellSoundPlan(P.code);
	if (Plan.dir.empty())
	{
		return;
	}
	const FString Dir = FString(TEXT("magic\\")) + UTF8_TO_TCHAR(Plan.dir.c_str()) + TEXT("\\");
	// The board the spell is on (an Arena world has one map per board), as the effects' ground (AUD-ef4aaeb).
	const AEIMapActor* Map = EIArenaHooks::MapAt(this, float(At.X / 100.0), float(-At.Y / 100.0));
	if (!Map)
	{
		Map = AEIMapActor::Find(this);
	}
	const FVector Point(At.X, At.Y, Map ? double(Map->HeightAtEI(float(At.X / 100.0), float(-At.Y / 100.0))) * 100.0 : At.Z);
	const FVector Origin = Caster ? EIUnitView::FeetOf(Caster) : bHasSource ? Source : Point;
	if (Plan.start)
	{
		PlaySpellSound(Dir + TEXT("start.wav"), Plan.startAtPoint ? Point : Origin, Plan.minM, Plan.maxM);
	}
	if (Plan.targets)
	{
		// _target_starts: at the unit it lands on, else at the point (healing).
		PlaySpellSound(Dir + TEXT("start.wav"), Target ? EIUnitView::FeetOf(Target) : Point, Plan.minM, Plan.maxM);
	}
	using ELoop = ei::spells::SpellSoundPlan::Loop;
	if (Plan.loop == ELoop::Missile)
	{
		FSoundMover& M = SoundMovers.AddDefaulted_GetRef();
		M.Pos = Origin + FVector(0.0, 0.0, 100.0);
		M.Loop = UEIAudioSubsystem::SpellLoop(this, Dir + TEXT("circle.wav"), Origin);
		M.Target = Target;
		M.Point = Point + FVector(0.0, 0.0, 100.0);
		M.End = Dir + TEXT("end.wav");
		++SoundLoops;
	}
	else if (Plan.loop == ELoop::Line)
	{
		// The ball flies level towards the point; its end at the point after n ticks.
		const FVector D(Point.X - Origin.X, Point.Y - Origin.Y, 0.0);
		const float Dist = float(D.Size2D() / 100.0);
		const int32 N = ei::spells::fireballSoundTicks(Dist, float(P.speed));
		LastSoundTicks = N;
		if (ei::spells::fireballSoundLoops(Dist, float(P.speed)))
		{
			FSoundMover& M = SoundMovers.AddDefaulted_GetRef();
			M.bLine = true;
			M.Pos = Origin;
			M.Step = D / double(N);
			M.Ticks = N;
			M.Loop = UEIAudioSubsystem::SpellLoop(this, Dir + TEXT("circle.wav"), Origin);
			++SoundLoops;
		}
		SoundsLater.Add({float(N) * ei::play::LogicTick, nullptr, Dir + TEXT("end.wav"), Point});
	}
	else if (Plan.loop == ELoop::Lasting)
	{
		LastingSound(P, Point, int32(P.duration));
	}
}




void UEISpellSubsystem::LastingSound(const ei::spells::Spell& P, const FVector& Point, int32 Ticks)
{
	const ei::spells::SpellSoundPlan Plan = ei::spells::spellSoundPlan(P.code);
	if (Plan.dir.empty() || Plan.loop != ei::spells::SpellSoundPlan::Loop::Lasting)
	{
		return;
	}
	const FString Dir = FString(TEXT("magic\\")) + UTF8_TO_TCHAR(Plan.dir.c_str()) + TEXT("\\");
	SoundsLater.Add({float(Ticks) * ei::play::LogicTick, UEIAudioSubsystem::SpellLoop(this, Dir + TEXT("circle.wav"), Point),
		Plan.end ? Dir + TEXT("end.wav") : FString(), Point});
	++SoundLoops;
}

void UEISpellSubsystem::SoundLaterTick(float DeltaTime)
{
	for (int32 I = SoundsLater.Num() - 1; I >= 0; --I)
	{
		if ((SoundsLater[I].Left -= DeltaTime) > 0.0f)
		{
			continue;
		}
		const FSoundLater Due = SoundsLater[I];
		SoundsLater.RemoveAt(I);
		if (UAudioComponent* Loop = Due.Stop.Get())
		{
			Loop->Stop();
		}
		if (!Due.Path.IsEmpty())
		{
			++SoundEnds;
			PlaySpellSound(Due.Path, Due.At, 10.0f, 50.0f);
		}
	}
}

void UEISpellSubsystem::SoundMoverTick()
{
	const ei::spells::GroundFn NoGround = [](float, float) { return -1.0e9f; };
	for (int32 I = SoundMovers.Num() - 1; I >= 0; --I)
	{
		FSoundMover& M = SoundMovers[I];
		bool bDone = false;
		if (M.bLine)
		{
			M.Pos += M.Step;
			bDone = --M.Ticks <= 0;
		}
		else
		{
			// A homing missile: 0.5 m over the target's feet (where it was last).
			if (const AActor* T = M.Target.Get())
			{
				M.Point = EIUnitView::FeetOf(T) + FVector(0.0, 0.0, 50.0);
			}
			auto EI = [](const FVector& V) { return ei::Vec3{float(V.X / 100.0), float(-V.Y / 100.0), float(V.Z / 100.0)}; };
			bool bExpired = false;
			const ei::Vec3 Next = ei::spells::missileFlight(EI(M.Pos), EI(M.Point), ++M.Ticks, 0.0f, NoGround, bDone, bExpired);
			M.Pos = FVector(double(Next.x) * 100.0, -double(Next.y) * 100.0, double(Next.z) * 100.0);
			if (bExpired)
			{
				// Gone without arriving: the loop stops and no end sound plays (ACC-8375b38).
				if (UAudioComponent* Loop = M.Loop.Get())
				{
					Loop->Stop();
				}
				++SoundMissilesExpired;
				SoundMovers.RemoveAt(I);
				continue;
			}
		}
		if (UAudioComponent* Loop = M.Loop.Get())
		{
			Loop->SetWorldLocation(M.Pos);
			if (bDone)
			{
				Loop->Stop();
			}
		}
		if (bDone)
		{
			if (!M.End.IsEmpty())
			{
				++SoundEnds;
				PlaySpellSound(M.End, M.Pos, 10.0f, 50.0f);  // at the hit unit
			}
			SoundMovers.RemoveAt(I);
		}
	}
}
