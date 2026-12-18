// The spells on a per-tick counter after their cast (spells.gd Spells.apply's
// "teleport", fireworks and clairvoyance; ei::spells EIFormats_timedspells.h):
// teleport moves its caster to the point 30 ticks after the cast if the
// point is walkable for it ("failed 16" otherwise), fireworks makes the units
// within its radius suspect its point every tick, clairvoyance runs while its
// caster lives. Their visuals (particle_system.gd spell_cast: 0x2019 at the
// caster's head and the point, 0x2009 for the duration, the 0x2018 ring that
// closes 10 ticks before the end) and sounds (spell_sounds.gd: Teleport /
// Clairvoyence start.wav, the end 10 ticks early; the fireworks' random waves
// 1..5 one after another, then Firework\end.wav). Their lights are the
// stationary spell lights (StationaryLight).

#include "EISpells.h"
#include "EIUnitFog.h"
#include "EIUnitView.h"
#include "EIObjectActivity.h"
#include "EITraps.h"
#include "EIArenaHooks.h"

#include "Components/AudioComponent.h"
#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EIFormats_timedspells.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "EngineUtils.h"
#include "NavigationSystem.h"
#include "NavigationData.h"
#include "NavFilters/NavigationQueryFilter.h"

bool UEISpellSubsystem::StartTimed(AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At)
{
	FTimedSpell T;
	T.Code = UTF8_TO_TCHAR(P.code.c_str());
	T.Spell = UTF8_TO_TCHAR(P.id.c_str());
	T.Caster = Caster;
	T.At = At;
	T.Radius = FMath::Max(float(P.radius), 0.0f);
	if (P.code == "teleport")
	{
		// It needs a caster (the cast's unit): none, no effect.
		if (!Caster)
		{
			return true;
		}
		T.Duration = ei::spells::teleportDuration(P.duration);
		T.Counter = ei::spells::teleportCounter(P.duration);
		EIUnitView::Presentation Body;
		if (EIUnitView::ReadPresentation(Caster, Body))
		{
			T.Origin = Body.Feet + FVector(0.0, 0.0, Body.HalfHeight * 2.0f);  // TimedFx's first ring
		}
		++TeleportsStarted;
	}
	else if (P.code == "fireworks")
	{
		T.Duration = int32(P.duration);
		T.Counter = T.Duration - 1;
		++FireworksStarted;
	}
	else if (P.code == "clairvoyence")
	{
		if (!Caster)
		{
			return true;
		}
		T.Duration = int32(P.duration);
		T.Counter = T.Duration;
		++ClairvoyancesStarted;
	}
	else
	{
		return false;
	}
	// The cast tick runs at once (the remake calls the tick function from apply).
	if (StepTimed(T))
	{
		Timed.Add(T);
	}
	return true;
}

void UEISpellSubsystem::TimedTick()
{
	for (int32 I = Timed.Num() - 1; I >= 0; --I)
	{
		if (Timed[I].bFresh)
		{
			Timed[I].bFresh = false;  // its cast step ran in this update (AUD-c2e0bfb)
			continue;
		}
		--Timed[I].Counter;
		if (!StepTimed(Timed[I]))
		{
			Timed.RemoveAt(I);
		}
	}
}

bool UEISpellSubsystem::StepTimed(FTimedSpell& T)
{
	AEIUnit* C = T.Caster.Get();
	if (T.Code == TEXT("teleport"))
	{
		if (ei::spells::teleportEnds(T.Counter))
		{
			return false;
		}
		if (!C || !C->IsAlive())
		{
			++TeleportsCancelled;
			return false;
		}
		if (ei::spells::teleportMoves(T.Counter, T.Duration))
		{
			TeleportArrive(C, T.At, T.Duration);
		}
		return true;
	}
	const auto WakeArea = [&]
	{
		const float Radius = T.Radius + 5.0f;
		if (UEIObjectActivity* Activity = UEIObjectActivity::Get(this))
		{
			Activity->WakeAt(T.At, Radius);
		}
		if (UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
		{
			Traps->WakeAt(T.At, Radius);
		}
	};
	if (T.Code == TEXT("fireworks"))
	{
		if (T.Counter < 0 || T.Duration <= 0)
		{
			return false;
		}
		// Its light wakes the objects 5 m beyond the radius (ObjectActivity.wake_at).
		WakeArea();
		// The units within the radius suspect the point at the counter's level.
		const float Level = ei::spells::fireworksLevel(T.Counter, T.Duration);
		// The levels on the cast tick and on the last (smoke), only on those ticks.
		const bool bEdge = T.Counter == T.Duration - 1 || T.Counter == 0;
		TArray<FString> Levels;
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (It->IsAlive() && EIArenaHooks::Scope(C, *It, true) && FVector::Dist2D(It->LogicLocation(), T.At) <= T.Radius * 100.0f)
			{
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController()))
				{
					const float Before = AI->SuspicionLevel();
					AI->Suspect(T.At, Level, ei::spells::FireworksLevelDelta);
					if (FireworkTrace.Len() < FireworkTraceCap)
					{
						FireworkTrace += FString::Printf(TEXT(" %d:%.0f>%.0f"), T.Counter, Before, AI->SuspicionLevel());
					}
					++FireworkSuspects;
					if (bEdge)
					{
						Levels.Add(FString::Printf(TEXT("%s=%.0f"), *It->Prototype, AI->SuspicionLevel()));
					}
				}
			}
		}
		if (bEdge)
		{
			if (T.Counter == T.Duration - 1)
			{
				LastFireworkLevels.Reset();  // the latest Fireworks' rows
			}
			Levels.Sort();
			LastFireworkLevels += FString::Printf(TEXT("%s%d:%s"), LastFireworkLevels.IsEmpty() ? TEXT("") : TEXT(" "), T.Counter, *FString::Join(Levels, TEXT(",")));
		}
		return true;
	}
	// Clairvoyance keeps the area awake while its caster exists and its counter is valid. PAR-a9395ab: a caster's
	// death does not end it; the body stays in the world (ei-rebuild Clairvoyance.lua ends on `not caster`, cleared
	// only when the object leaves the world; Godot spells.gd "while its caster exists").
	if (T.Counter < 0 || !C)
	{
		return false;
	}
	WakeArea();
	++ClairvoyanceTicks;
	return true;
}

void UEISpellSubsystem::ClairvoyanceAreas(TFunctionRef<bool(const AEIUnit*)> bPlayersCaster, TArray<FVector>& Out) const
{
	for (const FTimedSpell& T : Timed)
	{
		const AEIUnit* C = T.Caster.Get();
		if (T.Code == TEXT("clairvoyence") && T.Counter >= 0 && C && bPlayersCaster(C))
			Out.Add(FVector(T.At.X, T.At.Y, double(T.Radius) * 100.0));
	}
}

void UEISpellSubsystem::ClairvoyanceSeen(TFunctionRef<bool(const AEIUnit*)> bPlayersCaster, TArray<AEIUnit*>& Out) const
{
	UWorld* World = GetWorld();
	TArray<FVector> Circles;
	ClairvoyanceAreas(bPlayersCaster, Circles);
	if (const auto* Fog = UEIUnitFogSubsystem::Get(this)) Fog->RevealedTo(bPlayersCaster, Out);
	if (!World) return;
	for (const FVector& A : Circles)
	{
		// 0x5c0bd0 on the world's grid: the 2D distance below the radius (spell+0x5c).
		for (TActorIterator<AEIUnit> It(World); It; ++It)
			if (FVector::DistSquared2D(It->LogicLocation(), FVector(A.X, A.Y, 0.0)) < A.Z * A.Z) Out.AddUnique(*It);
	}
}

void UEISpellSubsystem::TeleportArrive(AEIUnit* C, const FVector& Dest, int32 StunTicks)
{
	// 5b7a40 tests the exact destination for the caster's move class; a
	// blocked point fails (no snapping to another point nearby).
	bool bOk = false;
	FVector Spot = Dest;
	const AAIController* AI = Cast<AAIController>(C->GetController());
	if (AI)
	{
		const AEIMapActor* Map = AEIMapActor::Find(C);
		const ei::Vec3 E = EIUnreal::ToEI(Dest);
		const FVector Probe(Dest.X, Dest.Y, (Map ? Map->HeightAtEI(E.x, E.y) : E.z) * 100.0f);
		// The point itself must be on the class's navigation: a projection that
		// moved it (into a hole's edge) is a blocked cell.
		FVector Walk = Probe;
		bOk = EINavQuery::Project(this, C, Probe, 0.0f, Walk, FVector(50.0f, 50.0f, 250.0f), AI)
			&& FVector::Dist2D(Walk, Probe) <= TeleportExactCm;
		Spot = Walk;
		if (bOk && Map && EINavQuery::UsesGrid(this))
		{
			// Exact admission is owned by the grid. Use its authored floor
			// support at the destination even when it is above the probe.
			Spot.Z = double(Map->StandableHeightAtEI(E.x, E.y)) * 100.0;
		}
	}
	if (bOk)
	{
		const float Half = C->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		C->TeleportTo(FVector(Dest.X, Dest.Y, Spot.Z + Half + 2.0f), C->GetActorRotation(), false, true);
		if (AEIUnitAI* UnitAI = Cast<AEIUnitAI>(C->GetController()))
		{
			UnitAI->ScriptStop();  // c.path, c.order and c.orders are cleared
		}
		// Arrived, the caster stands stunned for the cast's duration (ACC-99c04d2).
		C->AddBuff("teleport", ei::spells::teleportArrivalStun(StunTicks));
		BuffedUnits.AddUnique(C);
		++TeleportsArrived;
	}
	else
	{
		// Session.failed(c, 16): the edition's "string failed_16" for a player's unit.
		++TeleportsFailed;
		// PAR-0061ca8: Teleport.lua's cast:Shout(caster, "cant_teleport"), the ack kind 0x10 (acks_db), which replaces a
		// queued Cast line. Before, the failure was silent.
		UEIAudioSubsystem::Ack(C, ei::acks::CANT_TELEPORT);
		if (C->bPlayerUnit)
		{
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
			const FString Text = Data && Data->IsOpen() ? Data->TextLine(TEXT("string failed_16")) : FString();
			if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>(); GS && !Text.IsEmpty())
			{
				GS->AddMessage(Text);
			}
			LastTeleportMessage = Text;
		}
	}
	const FVector L = C->GetActorLocation();
	LastTeleport = FString::Printf(TEXT("%s %s to %.2f,%.2f now %.2f,%.2f"), *C->DisplayName, bOk ? TEXT("arrived") : TEXT("failed"), Dest.X / 100.0,
		-Dest.Y / 100.0, L.X / 100.0, -L.Y / 100.0);
}

void UEISpellSubsystem::TimedFx(AActor* Caster, const ei::spells::Spell& P, const ei::Vec3& Gp, float S)
{
	AEIParticles* Fx = AEIParticles::Find(this);
	if (!Fx)
	{
		return;
	}
	const int32 Ticks = FMath::Max(FMath::RoundToInt(float(P.duration)), 1);
	if (P.code == "fireworks")
	{
		// game.exe 0x67f830 spawns the fireworks (:836) with k118 1.0 (CL-649; before 0).
		FxSpawns += Fx->SpawnSpell(0x2009, Gp, S, 1.0f, Ticks) ? 1 : 0;
	}
	else if (P.code == "clairvoyence")
	{
		// The ring opens at the point, and closes (a negative size) 10 ticks before the end.
		const float R = FMath::Max(float(P.radius), 1.0f);
		FxSpawns += Fx->Spawn(0x2018, Gp, R) ? 1 : 0;
		RingsLater.Add({ei::spells::clairvoyanceCloseTicks(Ticks), Gp, -R});
	}
	else if (P.code == "teleport")
	{
		// At the caster's head (feet + its height), and at the point 0.2 m down, closing.
		EIUnitView::Presentation Body;
		if (Caster && EIUnitView::ReadPresentation(Caster, Body))  // a unit or a guest's replica (ONE-cue-ids)
		{
			const ei::Vec3 Feet = EIUnreal::ToEI(Body.Feet);
			FxSpawns += Fx->Spawn(0x2019, {Feet.x, Feet.y, Feet.z + Body.HalfHeight * 2.0f / 100.0f}, 1.0f) ? 1 : 0;
		}
		FxSpawns += Fx->Spawn(0x2019, {Gp.x, Gp.y, Gp.z - 0.2f}, -1.0f) ? 1 : 0;
	}
}

void UEISpellSubsystem::RingLaterTick()
{
	AEIParticles* Fx = AEIParticles::Find(this);
	for (int32 I = RingsLater.Num() - 1; I >= 0; --I)
	{
		if (--RingsLater[I].Ticks > 0)
		{
			continue;
		}
		if (Fx)
		{
			FxSpawns += Fx->Spawn(0x2018, RingsLater[I].At, RingsLater[I].Size) ? 1 : 0;
		}
		RingsLater.RemoveAt(I);
	}
}

void UEISpellSubsystem::TimedSound(const ei::spells::Spell& P, const FVector& At)
{
	const float Dur = float(P.duration) * ei::play::LogicTick;
	if (P.code == "teleport")
	{
		PlaySpellSound(TEXT("magic\\Teleport\\start.wav"), At, 10.0f, 50.0f);
	}
	else if (P.code == "clairvoyence")
	{
		PlaySpellSound(TEXT("magic\\Clairvoyence\\start.wav"), At, 10.0f, 50.0f);
		SoundsLater.Add({FMath::Max(Dur - 10.0f * ei::play::LogicTick, 0.0f), nullptr, TEXT("magic\\Clairvoyence\\end.wav"), At});
	}
	else if (P.code == "fireworks")
	{
		// No start wave: a random wave 1..5 after every finished one, for the
		// duration and a tick; then end.wav.
		FFireworkSound& F = FireworkSounds.AddDefaulted_GetRef();
		F.At = At;
		F.Left = Dur + ei::play::LogicTick;
		F.WaveLeft = 0.0f;
		++SoundLoops;
	}
}

void UEISpellSubsystem::FireworkSoundTick(float DeltaTime)
{
	for (int32 I = FireworkSounds.Num() - 1; I >= 0; --I)
	{
		FFireworkSound& F = FireworkSounds[I];
		F.Left -= DeltaTime;
		if (F.Left <= 0.0f)
		{
			++SoundEnds;
			// The burst still playing stops before the end cue (AUD-e166ff6).
			if (UAudioComponent* Burst = F.Burst.Get())
			{
				Burst->Stop();
				++FireworkBurstsStopped;
			}
			PlaySpellSound(TEXT("magic\\Firework\\end.wav"), F.At, 10.0f, 50.0f);
			FireworkSounds.RemoveAt(I);
			continue;
		}
		if ((F.WaveLeft -= DeltaTime) > 0.0f)
		{
			continue;
		}
		const FString Wave = FString::Printf(TEXT("magic\\Firework\\%d.wav"), FMath::RandRange(1, 5));
		const float Seconds = UEIAudioSubsystem::SfxSeconds(this, Wave);
		PlaySpellSound(Wave, F.At, 10.0f, 50.0f, &F.Burst);
		++FireworkWaves;
		// A missing wave ends the chain (the original frees the compound).
		F.WaveLeft = Seconds > 0.0f ? Seconds : F.Left + 1.0f;
	}
}

void UEISpellSubsystem::SaveTimed(TArray<FEISavedSpell>& Out, TFunctionRef<int32(const AEIUnit*)> Ref) const
{
	for (const FTimedSpell& T : Timed)
	{
		FEISavedSpell& S = Out.AddDefaulted_GetRef();
		S.Kind = 5;
		S.Spell = T.Spell;
		S.Caster = Ref(T.Caster.Get());
		if (T.Caster.IsValid() && T.Caster->bPet) S.CasterPet = T.Caster->PetId;  // AUD-b7c43a8
		S.Point = T.At;
		S.Pos = T.Origin;  // a timed spell's Pos: the teleport ring's cast origin
		S.Radius = T.Radius;
		S.Counter = T.Counter;
		S.Ticks = T.Duration;
	}
}

void UEISpellSubsystem::RestoreTimed(const FEISavedSpell& S, AEIUnit* Caster)
{
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D)
	{
		return;
	}
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*S.Spell));
	FTimedSpell T;
	T.Code = UTF8_TO_TCHAR(P.code.c_str());
	T.Spell = S.Spell;
	T.Caster = Caster;
	T.At = S.Point;
	T.Origin = S.Pos;
	T.Radius = S.Radius;
	T.Counter = S.Counter;
	T.Duration = S.Ticks;
	Timed.Add(T);
	++RestoredTimed;
	ReplayTimedFx(S, Caster);
}

void UEISpellSubsystem::ReplayTimedFx(const FEISavedSpell& S, AActor* Caster)
{
	// The replay: no cast sound or flash; the visuals, light and sounds for
	// the ticks left (the remake's spellfx with "replay" and its age). Every seat (ONE-lasting-replay).
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D) return;
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*S.Spell));
	FTimedSpell T;
	T.Code = UTF8_TO_TCHAR(P.code.c_str());
	T.Counter = S.Counter;
	T.Duration = S.Ticks;
	// The caster's board in the arena, else the world's map.
	const AEIMapActor* Map = AEIMapActor::Find(Caster ? static_cast<const UObject*>(Caster) : static_cast<const UObject*>(GetWorld()));
	const ei::Vec3 A = EIUnreal::ToEI(S.Point);
	const ei::Vec3 Gp{A.x, A.y, Map ? Map->HeightAtEI(A.x, A.y) : A.z};
	AEIParticles* Fx = AEIParticles::Find(this);
	const float K = ei::spells::strength(P);
	const int32 Left = FMath::Max(T.Counter + 1, 1);
	int32 Age = 0;
	if (T.Code == TEXT("fireworks"))
	{
		Age = T.Duration - Left;
		// GitHub #327: the rockets at their age (before: a fresh emitter that launched them again).
		FxSpawns += Fx && Fx->SpawnSpell(0x2009, Gp, K, 1.0f, Left, Age) ? 1 : 0;  // k118 1.0 as the cast's (CL-649)
		FFireworkSound& F = FireworkSounds.AddDefaulted_GetRef();
		F.At = FVector(S.Point.X, S.Point.Y, Gp.z * 100.0f);
		F.Left = float(Left) * ei::play::LogicTick + ei::play::LogicTick;
	}
	else if (T.Code == TEXT("clairvoyence"))
	{
		Age = T.Duration - T.Counter;
		const float R = FMath::Max(float(P.radius), 1.0f);
		// GitHub #327: the opening ring at its age (before: made again from its start).
		FEIFxRecipe Ring;
		Ring.Type = 0x2018;
		Ring.Size = R;
		Ring.At = Ring.Ofs = Ring.Wp = Gp;
		FxSpawns += Fx && Fx->SpawnAged(Ring, Age) ? 1 : 0;
		RingsLater.Add({FMath::Max(T.Counter - 10, 0), Gp, -R});
		SoundsLater.Add({float(FMath::Max(T.Counter - 10, 0)) * ei::play::LogicTick, nullptr, TEXT("magic\\Clairvoyence\\end.wav"), S.Point});
	}
	else
	{
		Age = ei::spells::teleportCounter(P.duration) - T.Counter;
		// The two 0x2019 rings TimedFx made at the cast, played forward by the ticks already run: the caster's head
		// where it stood (an older save has no origin and gets only the second) and the point 0.2 m down, closing
		// (session.gd replays both with their age; AUD-8cfb0ba). A ring already over spawns nothing.
		const float AgeSeconds = float(FMath::Max(Age, 0)) * ei::play::LogicTick;
		const auto Ring = [Fx, AgeSeconds](const ei::Vec3& At, float Size)
		{
			FEIFxRecipe R;
			R.Type = 0x2019;
			R.Size = Size;
			R.At = R.Ofs = R.Wp = At;
			return Fx && Fx->SpawnRecipe(R, nullptr, nullptr, AgeSeconds) != 0;
		};
		if (!S.Pos.IsZero())
		{
			FxSpawns += Ring(EIUnreal::ToEI(S.Pos), 1.0f) ? 1 : 0;
		}
		FxSpawns += Ring({Gp.x, Gp.y, Gp.z - 0.2f}, -1.0f) ? 1 : 0;
	}
	RunningFxReplayed += 1;
	const int32 Lights = LightsStationary;
	StationaryLight(P, nullptr, S.Point, FMath::Max(Age, 0));
	LightsRestored += LightsStationary - Lights;
}

void UEISpellSubsystem::TimedFields(FJsonObject& J) const
{
	// ParticleFx.cast_point and unit_point(0) of one unit per prototype, from
	// its feet (EI metres): <prototype>=cast x,y,z/point0 x,y,z.
	{
		const AEIMapActor* Map = AEIMapActor::Find(GetWorld());
		TMap<FString, FString> Points;
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			FVector C, P0;
			if (!It->IsAlive() || Points.Contains(It->Prototype) || !It->CastPoint(C) || !It->BonePoint(0, P0))
			{
				continue;
			}
			const ei::Vec3 F = EIUnreal::ToEI(It->GetActorLocation());
			const float G = Map ? Map->HeightAtEI(F.x, F.y) : 0.0f;
			const ei::Vec3 Ce = EIUnreal::ToEI(C), Pe = EIUnreal::ToEI(P0);
			Points.Add(It->Prototype, FString::Printf(TEXT("%.2f,%.2f,%.2f/%.2f,%.2f,%.2f"), Ce.x - F.x, Ce.y - F.y, Ce.z - G, Pe.x - F.x, Pe.y - F.y, Pe.z - G));
		}
		Points.KeySort([](const FString& A, const FString& B) { return A < B; });
		TArray<FString> Rows;
		for (const TPair<FString, FString>& R : Points)
		{
			Rows.Add(R.Key + TEXT("=") + R.Value);
		}
		J.SetStringField(TEXT("cast_points"), FString::Join(Rows, TEXT(" ")));
	}
	J.SetStringField(TEXT("spells_timed"), FString::Printf(TEXT("teleports %d arrived %d failed %d cancelled %d fireworks %d suspects %d waves %d clairvoyance %d ticks %d running %d"),
		TeleportsStarted, TeleportsArrived, TeleportsFailed, TeleportsCancelled, FireworksStarted, FireworkSuspects, FireworkWaves, ClairvoyancesStarted,
		ClairvoyanceTicks, Timed.Num()));
	J.SetStringField(TEXT("spells_last_teleport"), LastTeleport);
	J.SetStringField(TEXT("spells_last_teleport_message"), LastTeleportMessage);
	J.SetStringField(TEXT("spells_fireworks_levels"), LastFireworkLevels);
	J.SetNumberField(TEXT("spells_timed_restored"), RestoredTimed);
	J.SetStringField(TEXT("spells_fireworks_trace"), FireworkTrace);
	// The suspicion traces of the units under the fireworks (a load's resumed investigation).
	TArray<FString> Traces;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		const AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController());
		if (AI && !AI->SuspicionTrace.IsEmpty() && LastFireworkLevels.Contains(It->Prototype + TEXT("=")))
		{
			Traces.Add(It->Prototype + TEXT(":") + AI->SuspicionTrace.Left(400));
		}
	}
	J.SetStringField(TEXT("spells_fireworks_suspicion_traces"), FString::Join(Traces, TEXT(" | ")));
	// The suspicion levels the fireworks left (each AI with a suspected point).
	TArray<FString> Levels;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		const AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController());
		const float L = AI && It->IsAlive() ? AI->SuspicionLevel() : -1e30f;
		if (L > -1e29f)
		{
			Levels.Add(FString::Printf(TEXT("%s=%.0f"), *It->Prototype, L));
		}
	}
	Levels.Sort();
	J.SetStringField(TEXT("spells_suspicion"), FString::Join(Levels, TEXT(",")));
}

void AEIPlayGameMode::CastAtSmoke()
{
	// -EIPlayCastAt=<spell>,<x>,<y> or <spell>,@<prototype part>: at 30 % of
	// the run the first hero applies the spell at the EI point, or at the
	// nearest living unit of that prototype (Spells.apply; no cast order or mana).
	static FString Spec;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayCastAt="), Spec, false);
	if (!bOn || bCastAtDone || LoadedSave || Party.IsEmpty() || !Party[0] || Elapsed < PlaySeconds * 0.3f)
	{
		return;
	}
	bCastAtDone = true;
	TArray<FString> Parts;
	Spec.ParseIntoArray(Parts, TEXT(","), false);
	FVector At(0.0f, 0.0f, Party[0]->GetActorLocation().Z);
	if (Parts.Num() >= 2 && Parts[1].StartsWith(TEXT("@")))
	{
		const FString Part = Parts[1].Mid(1);
		const AEIUnit* Best = nullptr;
		for (const AEIUnit* U : Units)
		{
			if (U && U->IsAlive() && U->Prototype.Contains(Part)
				&& (!Best || FVector::Dist2D(U->GetActorLocation(), Party[0]->GetActorLocation()) < FVector::Dist2D(Best->GetActorLocation(), Party[0]->GetActorLocation())))
			{
				Best = U;
			}
		}
		if (!Best)
		{
			return;
		}
		At = Best->GetActorLocation();
	}
	else if (Parts.Num() >= 3)
	{
		At = FVector(FCString::Atof(*Parts[1]) * 100.0f, -FCString::Atof(*Parts[2]) * 100.0f, At.Z);
	}
	else
	{
		return;
	}
	if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
	{
		Spells->Apply(Party[0], Parts[0].Replace(TEXT("+"), TEXT(" ")), nullptr, At);
	}
}
