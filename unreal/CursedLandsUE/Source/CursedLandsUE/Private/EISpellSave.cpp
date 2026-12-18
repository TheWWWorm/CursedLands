// The spells still on their way or running in a save (Spells.save_lasting /
// restore_lasting, CampaignState "lasting"): released casts, missiles in
// flight, fireballs and acid columns landing later, and the lasting ground
// spells (walls, acid fog, the campfire) with their counters. A load puts them
// back to run on from their next tick, and their visuals and loops come back
// as already running: no cast sound or flash (the remake's "replay" spellfx).

#include "EISpells.h"

#include "EILightning.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIGameData.h"
#include "EIUnrealConvert.h"
#include "EngineUtils.h"

void UEISpellSubsystem::SaveRunning(TArray<FEISavedSpell>& Out, TFunctionRef<int32(const AEIUnit*)> Ref) const
{
	Out.Reset();
	SaveScriptCasts(Out, Ref);
	// The spells' emitters still shown (an Acid Column, Invoke Lightning's blast): first, so a replay of an older save's
	// area row sees the column taken.
	if (const AEIParticles* Fx = AEIParticles::Find(this))
	{
		for (const FShownSpellFx& C : ShownSpellFx)
		{
			int32 Age = 0, Left = 0;
			if (!Fx->EffectAge(C.FxId, Age, Left) || Left <= 0) continue;
			FEISavedSpell& S = Out.AddDefaulted_GetRef();
			S.Kind = 6;
			S.Spell = C.Spell;
			S.Point = C.Point;
			S.Ticks = Age;
		}
	}
	const auto WriteActors = [&Ref](FEISavedSpell& Saved, const AEIUnit* Caster, const AEIUnit* Target)
	{
		Saved.Caster = Ref(Caster);
		Saved.Target = Ref(Target);
		if (Caster && Caster->bPet) Saved.CasterPet = Caster->PetId;
		if (Target && Target->bPet) Saved.TargetPet = Target->PetId;
	};
	// GitHub #320 item 4: the cast-start emitter still shown on its caster, at its age.
	if (const AEIParticles* Fx = AEIParticles::Find(this))
	{
		for (const FShownCastFx& C : ShownCastFx)
		{
			int32 Age = 0, Left = 0;
			if (!C.Caster.IsValid() || !Fx->EffectAge(C.FxId, Age, Left) || Left <= 0) continue;
			FEISavedSpell& S = Out.AddDefaulted_GetRef();
			S.Kind = 7;
			S.Spell = C.Spell;
			WriteActors(S, C.Caster.Get(), nullptr);
			S.Ticks = Age;
			S.Left = Left;
		}
	}
	for (const FPending& P : Pending)
	{
		FEISavedSpell& S = Out.AddDefaulted_GetRef();
		S.Kind = 3;
		S.Spell = P.Spell;
		WriteActors(S, P.Caster.Get(), P.Target.Get());
		S.bNeedsTarget = P.bNeedsTarget;
		S.Point = P.Point;
		S.Seconds = P.Left;
		S.CastCost = P.Cost;
		S.CastItem = P.Item;
		S.CastItemSlot = P.Slot;
	}
	// The order of existing rows is enough to restore cross-kind impacts.
	// Older saves list all missiles before areas, giving a stable fallback.
	int32 Missile = 0, Area = 0;
	while (Missile < Missiles.Num() || Area < Areas.Num())
	{
		FEISavedSpell& S = Out.AddDefaulted_GetRef();
		if (Area == Areas.Num() || (Missile < Missiles.Num()
			&& Missiles[Missile].ImpactOrder < Areas[Area].ImpactOrder))
		{
			const FMissile& M = Missiles[Missile++];
			S.Kind = 2;
			S.Spell = M.Spell;
			WriteActors(S, M.Caster.Get(), M.Target.Get());
			// A stale weak pointer still records that this missile was unit-targeted.
			S.bNeedsTarget = !M.Target.IsExplicitlyNull();
			S.Point = M.Point;
			S.Pos = M.Pos;
			S.Ticks = M.Ticks;
		}
		else
		{
			const FArea& A = Areas[Area++];
			S.Kind = 1;
			S.Spell = A.Spell;
			S.Caster = Ref(A.Caster.Get());
			// A redeployed pet has no scalar slot: its id names it (AUD-b7c43a8, as the original streams the caster).
			if (A.Caster.IsValid() && A.Caster->bPet) S.CasterPet = A.Caster->PetId;
			S.Point = A.Point;
			S.Ticks = A.Ticks;
			// A fireball's flame on its way (session.gd keeps its launch and age): where it is now, so a load goes on
			// from there instead of waiting at the impact point (AUD-c3395c1). The flame lands with the area, so its
			// ticks left are the area's.
			const ei::Vec3 To = EIUnreal::ToEI(A.Point);
			for (const FFlight& F : Flights)
			{
				if (F.bFireball && F.Impact - F.Ticks == A.Ticks && FMath::Abs(F.To.x - To.x) < 0.01f
					&& FMath::Abs(F.To.y - To.y) < 0.01f)
				{
					S.Pos = FVector(F.Pos.x * 100.0f, -F.Pos.y * 100.0f, F.Pos.z * 100.0f);
					S.FlightClearance = F.Clearance;
					break;
				}
			}
		}
	}
	const double Now = GetWorld()->GetTimeSeconds();
	for (const ei::play::Danger& D : Dangers)
	{
		if (D.until <= Now)
		{
			continue;
		}
		FEISavedSpell& S = Out.AddDefaulted_GetRef();
		S.Kind = 4;
		S.Point = FVector(D.at.x * 100.0, -D.at.y * 100.0, 0.0);
		S.Radius = D.radius;
		S.Span = FVector(D.span.x, D.span.y, D.span.z);
		S.bWall = D.wall;
		S.Seconds = float(D.until - Now);
	}
	for (const FLasting& L : Lastings)
	{
		FEISavedSpell& S = Out.AddDefaulted_GetRef();
		S.Kind = 0;
		S.Spell = L.Spell;
		S.Caster = Ref(L.Caster.Get());
		if (L.Caster.IsValid() && L.Caster->bPet) S.CasterPet = L.Caster->PetId;
		S.Point = L.Point;
		S.Dir = L.Dir;
		S.Counter = L.State.counter;
		S.Left = L.State.left;
		S.bHit = L.State.hit;
	}
	SaveTimed(Out, Ref);  // teleport, fireworks, clairvoyance: kind 5
}

void UEISpellSubsystem::RestoreRunning(const TArray<FEISavedSpell>& In, TFunctionRef<AEIUnit*(int32)> UnitOf,
	TFunctionRef<AEIUnit*(const FGuid&)> PetOf, bool bJoin)
{
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	UWorld* World = GetWorld();
	if (!D || !World)
	{
		return;
	}
	RestoreScriptCasts(In, UnitOf, PetOf, bJoin);
	for (const FEISavedSpell& S : In)
	{
		if (S.Kind >= 8 && S.Kind <= 17) continue;
		if (S.Kind == 4)
		{
			// ai.restore_danger: the time left from now.
			if (S.Seconds > 0.0f)
			{
				AddDanger({float(S.Point.X / 100.0), float(-S.Point.Y / 100.0)}, S.Radius, S.Seconds,
					{float(S.Span.X), float(S.Span.Y), float(S.Span.Z)}, S.bWall);
				++RestoredDangers;
			}
			continue;
		}
		if (S.Kind == 5)
		{
			RestoreTimed(S, S.CasterPet.IsValid() ? PetOf(S.CasterPet) : UnitOf(S.Caster));
			continue;
		}
		if (S.Kind == 6)
		{
			ReplayRunningFx(S, nullptr, nullptr);  // a column's presentation only: its damage is the area row
			continue;
		}
		if (S.Kind == 7)
		{
			// The cast-start emitter on its caster, from its saved age (the original resumes the effect's frame).
			AEIUnit* Caster = S.CasterPet.IsValid() ? PetOf(S.CasterPet) : UnitOf(S.Caster);
			const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*S.Spell));
			if (IsValid(Caster) && Caster->IsAlive() && P.proto && S.Left > 0)
			{
				ShowCastStart(Caster, P, S.Left, S.Ticks);
				++CastFxReplayed;
			}
			continue;
		}
		const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*S.Spell));
		// Every kind names a pet caster by its id (older saves only did for casts and missiles: none there, the scalar).
		const bool bCarriesPetRefs = S.Kind == 2 || S.Kind == 3;
		AEIUnit* Caster = S.CasterPet.IsValid() ? PetOf(S.CasterPet) : UnitOf(S.Caster);
		AEIUnit* Target = bCarriesPetRefs && S.TargetPet.IsValid() ? PetOf(S.TargetPet) : UnitOf(S.Target);
		if (S.Kind == 3)
		{
			// Old records only distinguished unit and point targets through the scalar reference.
			const bool bNeedsTarget = S.bNeedsTarget || (!P.point && (S.TargetPet.IsValid() || S.Target != INDEX_NONE));
			if (!IsValid(Caster) || !Caster->IsAlive() || (bNeedsTarget && (!IsValid(Target) || !Target->IsAlive()))) continue;
			// An older save's (or a Godot import's) pending cast was paid at its start: it owes nothing.
			CastAfter(Caster, S.Spell, Target, S.Point, S.Seconds, bNeedsTarget, S.CastCost, S.CastItem, S.CastItemSlot);
			++RestoredCasts;
		}
		else if (S.Kind == 2)
		{
			// A missing recorded pet caster cannot turn a filtered hit into a source-less effect.
			if ((S.CasterPet.IsValid() && !IsValid(Caster))
				|| ((S.bNeedsTarget || S.TargetPet.IsValid()) && (!IsValid(Target) || !Target->IsAlive()))) continue;
			FMissile& M = Missiles.AddDefaulted_GetRef();
			M.Caster = Caster;
			M.Target = Target;
			M.Spell = S.Spell;
			M.Pos = S.Pos;
			M.Point = S.Point;
			M.Ticks = S.Ticks;
			M.ImpactOrder = NextImpactOrder++;
			++RestoredMissiles;
			ReplayRunningFx(S, Caster, Target);
		}
		else if (S.Kind == 1)
		{
			FArea& Ar = Areas.AddDefaulted_GetRef();
			Ar.Caster = Caster;
			Ar.Spell = S.Spell;
			Ar.Point = S.Point;
			Ar.Ticks = S.Ticks;
			Ar.ImpactOrder = NextImpactOrder++;
			++RestoredAreas;
			ReplayRunningFx(S, Caster, Target);
		}
		else
		{
			FLasting& L = Lastings.AddDefaulted_GetRef();
			L.Caster = Caster;
			L.Spell = S.Spell;
			L.Point = S.Point;
			L.Dir = S.Dir;
			L.State.counter = S.Counter;
			L.State.left = S.Left;
			L.State.hit = S.bHit;
			++RestoredLastings;
			ReplayRunningFx(S, Caster, Target);
		}
	}
}

void UEISpellSubsystem::ReplayRunningFx(const FEISavedSpell& S, AActor* Caster, AActor* Target)
{
	// The remake's spellfx with "replay" and its age: the visuals, light and sounds a running spell still shows, with no
	// state. A loaded save's RestoreRunning and a late guest's ledger (the host's SaveRunning rows) call it, each with its
	// own bodies (ONE-lasting-replay).
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	UWorld* World = GetWorld();
	if (!D || !World) return;
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*S.Spell));
	const AEIMapActor* Map = AEIMapActor::Find(World);
	auto Ground = [Map](float X, float Y) { return Map ? Map->HeightAtEI(X, Y) : 0.0f; };
	AEIParticles* Fx = AEIParticles::Find(this);
	const ei::Vec3 A = EIUnreal::ToEI(S.Point);
	const ei::Vec3 Gp{A.x, A.y, Ground(A.x, A.y)};
	if (S.Kind == 5)
	{
		ReplayTimedFx(S, Caster);
		return;
	}
	if (S.Kind == 6)
	{
		const int32 Age = FMath::Clamp(S.Ticks, 0, 60);
		if (!Fx || Age >= 60) return;
		int32 Id = 0;
		if (P.code == "inv_lit")
		{
			// particle_system.gd replay "inv_lit": the first strike only at age 0, the second three ticks after the cast
			// if still due (now at age 3), and the blast at its age (AUD-4584e85).
			const ei::Vec3 Top{A.x, A.y, Gp.z - 3.0f + 30.0f};
			const ei::Vec3 Bot{A.x, A.y, Gp.z - 3.0f};
			const float K = ei::spells::strength(P);
			if (AEILightning* Bolts = AEILightning::Get(World))
			{
				if (Age < 1) {Bolts->Add(Top, Bot, -7.0 * double(K), ei::play::LogicTick, false, true); ++FxBolts;}
				if (Age < 3) BoltsLater.Add({3 - Age, Top, Bot, -7.0});
				else if (Age == 3) {Bolts->Add(Top, Bot, -7.0, ei::play::LogicTick, false, true); ++FxBolts;}
			}
			Id = Fx->SpawnSpellAged(0x2030, Bot, float(P.radius), K, 60 - Age, Age);
		}
		else
		{
			// particle_system.gd replay "acid_column": spawn(0x200c, gp, 1.0, null, {"age": age}) for its 60 ticks.
			Id = Fx->SpawnSpellAged(0x200c, Gp, 1.0f, 1.0f, 60 - Age, Age);  // k118 1.0 as the cast's (CL-649)
		}
		FxSpawns += Id ? 1 : 0;
		KeepShownFx(Id, S.Spell, S.Point);
		++RunningFxReplayed;
		return;
	}
	if (S.Kind == 2)
	{
		// Its particles on from where it was, homing as before.
		const int32 Type = P.code == "arrow" ? 0x2011 : P.code == "rick_magic" ? 0x204e : P.code == "acid_ray" ? 0x2012 : 0;
		const float K = ei::spells::strength(P);
		const ei::Vec3 Start = EIUnreal::ToEI(S.Pos);
		const int32 Id = Fx && Type ? Fx->SpawnScript(Type, Start, P.code == "acid_ray" ? K * 0.4f : K) : 0;
		if (Id != 0)
		{
			FFlight& F = Flights.AddDefaulted_GetRef();
			F.Id = Id;
			F.Code = UTF8_TO_TCHAR(P.code.c_str());
			F.Target = Target;
			F.Pos = Start;
			F.To = {Gp.x, Gp.y, Gp.z + 1.0f};
			F.S = K;
			F.Ticks = S.Ticks;
			F.Clearance = ei::spells::launchClearance(Start.z, Ground(Start.x, Start.y));
			// Its moving light, as the live flight's (particle_system.gd recreates the prototype's light on a replay;
			// AUD-4d464c9: the replayed missile flew dark). FlightTick carries it with the particles.
			const ei::spells::SpellLight Light = ei::spells::spellLight(P);
			F.LightKey = Light.on() ? AddSpellLight(Light, Light.radius, Start, {}, 1, 0, -1) : 0;
			LightsFlight += F.LightKey != 0 ? 1 : 0;
			++RunningFxReplayed;
		}
		return;
	}
	if (S.Kind == 1)
	{
		const float K = ei::spells::strength(P);
		if (Fx && P.code == "fireball")
		{
			// The fireball's flame from where it was saved, on its way at the level step with its moving light
			// (particle_system.gd replays the flight by its age, AUD-c3395c1); an older save without the flame's place
			// waits at the point. The blast on the landing tick.
			const ei::Vec3 To{Gp.x, Gp.y, Gp.z + 1.0f};
			const bool bInFlight = !S.Pos.IsZero() && S.FlightClearance >= 0.0f;
			const ei::Vec3 Start = bInFlight ? EIUnreal::ToEI(S.Pos) : To;
			const float Range = P.speed > 0.0 ? float(P.speed) : 5.0f;
			const float Dx = To.x - Start.x, Dy = To.y - Start.y;
			const int32 Left = FMath::Max(1, S.Ticks);
			FFlight& F = Flights.AddDefaulted_GetRef();
			F.Id = Fx->SpawnScript(0x2000, Start, K * 0.3f);
			F.bFireball = true;
			F.Code = TEXT("fireball");
			F.Pos = Start;
			F.To = To;
			if (bInFlight)
			{
				F.Speed = ei::spells::fireballSpeed(Dx, Dy, Range);
				F.Clearance = S.FlightClearance;
				const ei::spells::SpellLight Light = ei::spells::spellLight(P);
				const float Len = FMath::Sqrt(Dx * Dx + Dy * Dy);
				const float Step = Len > 0.0f ? Range * 0.06666667f / Len : 0.0f;
				F.LightKey = Light.on() ? AddSpellLight(Light, Light.radius, Start, {Dx * Step, Dy * Step, 0.0f}, 1, Left, Left) : 0;
				LightsFlight += F.LightKey != 0 ? 1 : 0;
			}
			F.Size = ei::spells::fireballSize(P.radius, P.proto ? ei::Database::number(*P.proto, "area", 0.0f) : 0.0, K);
			F.S = K;
			F.Impact = FMath::Max(1, S.Ticks);
			++RunningFxReplayed;
			// SpellSounds.spell with replay: a fireball, as a missile, is silent.
		}
		else if (Fx && P.code == "acid_column" && !ShownSpellFx.ContainsByPredicate([&S](const FShownSpellFx& C)
			{ return FVector::Dist2D(C.Point, S.Point) < 1.0; }))
		{
			// An older save without the column's own row (AUD-ec4145e).
			// The column's 60 ticks less those already shown.
			const int32 Life = 60 - (ei::spells::AcidColumnTicks - S.Ticks);
			FxSpawns += Fx->SpawnSpell(0x200c, Gp, 1.0f, 1.0f, FMath::Max(1, Life)) ? 1 : 0;  // k118 1.0 (CL-649)
			++RunningFxReplayed;
		}
		return;
	}
	if (S.Kind == 0)
	{
		ei::spells::Lasting State;
		State.counter = S.Counter;
		State.left = S.Left;
		State.hit = S.bHit;
		const int32 Ticks = ei::spells::lastingTicksLeft(State);
		if (Ticks > 0)
		{
			// The wall's direction in EI space (Unreal's Y negated).
			const ei::Vec3 Dir{float(S.Dir.X), float(-S.Dir.Y), 0.0f};
			const int32 Before = FxSpawns + FxBolts;
			// GitHub #327: the emitter at its age (before: a fresh emitter). The cast made it with round(duration) ticks
			// while the spell runs counter + 1 = round(duration) + 1 of them (lastingTicksLeft).
			LastingFx(P, S.Point, S.Dir.IsZero() ? ei::Vec3{1.0f, 0.0f, 0.0f} : Dir, Ticks,
				FMath::Max(0, FMath::RoundToInt(float(P.duration)) + 1 - Ticks));
			// Its light as old as the wall (cast duration - ticks left).
			const int32 Lights = LightsStationary;
			StationaryLight(P, nullptr, S.Point, FMath::Max(0, int32(P.duration) - Ticks));
			LightsRestored += LightsStationary - Lights;
			RunningFxReplayed += FxSpawns + FxBolts > Before ? 1 : 0;
			LastingSound(P, FVector(S.Point.X, S.Point.Y, Gp.z * 100.0), Ticks);
		}
	}
}

void UEISpellSubsystem::KeepShownFx(int32 FxId, const FString& Spell, const FVector& Point)
{
	if (FxId == 0) return;
	const AEIParticles* Fx = AEIParticles::Find(this);
	int32 Age = 0, Left = 0;
	ShownSpellFx.RemoveAll([Fx, &Age, &Left](const FShownSpellFx& C) { return !Fx || !Fx->EffectAge(C.FxId, Age, Left) || Left <= 0; });
	ShownSpellFx.Add({FxId, Spell, Point});
}
