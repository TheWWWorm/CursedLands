#include "EISpells.h"
#include "EIUnitFog.h"
#include "EIAuthoritySubsystem.h"
#include "EIArenaHooks.h"

#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIBriefings.h"
#include "EIFormats_progression.h"
#include "EIGameMode.h"
#include "EIHostilitySubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIMapActor.h"
#include "EIGridNav.h"
#include "EngineUtils.h"
#include "EISeveredLimb.h"
#include "Misc/ScopeExit.h"

// Severed limbs are physics props without a query body (severed_limb.gd): the spell sight traces pass them (AUD-8b8867d).
static void IgnoreSeveredLimbs(UWorld* World, FCollisionQueryParams& Q)
{
	if (!World) return;
	for (TActorIterator<AEISeveredLimb> It(World); It; ++It) Q.AddIgnoredActor(*It);
}

namespace
{
	float EIRecipientGround(const AEIMapActor* Map, const FVector& At)
	{
		return Map ? Map->StandableHeightAtEI(float(At.X / 100.0), float(-At.Y / 100.0)) : float(At.Z / 100.0);
	}

	// AUD-3be1eba (spells.gd: one local pool a cast): the recipients of a multi-target cast with each one's ground,
	// sampled once and again only for a unit that has moved since (an earlier recipient's spell may move it). The pick
	// still reads every unit's place and life each round (castPick's living and target rules).
	struct FRecipientPool
	{
		TArray<AEIUnit*> Units;
		TArray<FVector> Sampled;
		TArray<float> Ground;
		int32 Samples = 0;

		void Add(AEIUnit* U, int32 At = INDEX_NONE)
		{
			const int32 I = At == INDEX_NONE ? Units.Num() : At;
			Units.Insert(U, I);
			Sampled.Insert(FVector(TNumericLimits<double>::Max()), I);
			Ground.Insert(0.0f, I);
		}
		std::vector<ei::spells::CastCandidate> Candidates(const AEIMapActor* Map, const AEIUnit* Target)
		{
			std::vector<ei::spells::CastCandidate> Out;
			Out.reserve(size_t(Units.Num()));
			for (int32 I = 0; I < Units.Num(); ++I)
			{
				const AEIUnit* U = Units[I];
				const FVector L = U->LogicLocation();
				if (L != Sampled[I])
				{
					Sampled[I] = L;
					Ground[I] = EIRecipientGround(Map, L);
					++Samples;
				}
				Out.push_back({float(L.X / 100.0), float(-L.Y / 100.0), Ground[I], !U->IsAlive(), U == Target});
			}
			return Out;
		}
		AEIUnit* Take(int32 I)
		{
			AEIUnit* U = Units[I];
			Units.RemoveAt(I);
			Sampled.RemoveAt(I);
			Ground.RemoveAt(I);
			return U;
		}
	};

	// _trace_ok on a grid world: NavGrid.ray alone, up to 1.8 x the figure's half height over the pick's ground.
	bool EIGridTraceClear(const UEIGridNav& Grid, const FVector& From, const AEIUnit& Pick, float GroundMetres)
	{
		const FVector At = Pick.LogicLocation();
		const float Half = Pick.Figure ? Pick.Figure->FigureHalfZ : 0.9f;
		const double Eye = 180.0 * double(Half) * (Pick.Stance == ei::play::StanceKneel ? 0.7 : 1.0);
		return Grid.SightRay(From, FVector(At.X, At.Y, double(GroundMetres) * 100.0 + Eye)) >= 0.1f;
	}
}

UEISpellSubsystem* UEISpellSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEISpellSubsystem>() : nullptr;
}

void UEISpellSubsystem::CastAfter(AEIUnit* Caster, const FString& Spell, AEIUnit* Target, const FVector& Point, float Seconds, bool bRequireTarget,
	float Cost, const FString& Item, int32 Slot)
{
	if (!EIArenaHooks::Active(Caster) || (Target ? !EIArenaHooks::Scope(Caster, Target, true) : !EIArenaHooks::PointScope(Caster, Point))) return;
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	FPending& P = Pending.AddDefaulted_GetRef();
	P.Caster = Caster;
	P.Target = Target;
	P.bNeedsTarget = bRequireTarget || (Target && D && !ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell)).point);
	P.Spell = Spell;
	P.Point = Point;
	P.Left = Seconds;
	P.Cost = Cost;
	P.Item = Item;
	P.Slot = Slot;
}

void UEISpellSubsystem::CastNoise(AEIUnit* Caster, const FString& Spell)
{
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	const ei::spells::Spell Sp = D ? ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell)) : ei::spells::Spell();
	if (UEIHostilitySubsystem* Net = Caster && Caster->IsAlive() && Sp.proto && ei::spells::castNoticed(Sp)
		? UEIHostilitySubsystem::Get(this) : nullptr)
	{
		++CastNoises;
		Net->Noise(Caster, Caster->HearingDetect() * 2.0f);
	}
}

// HideObject only sets a flag the original's cell collector (0x5c0bd0) does not read, so a script-hidden unit is
// struck by an area and picked as a spell's target, as in Godot (world.units_near; PAR-17c534f, the traps' AUD-fe51fd4).
// Out of the spell world: a party away on a catch-up (EIAbsence) and an arena portrait's subject (EIArenaPreviews).
bool UEISpellSubsystem::OutOfSpellWorld(const AEIUnit& U)
{
	return U.bAbsent || U.MobName == TEXT("ArenaPortraitSubject");
}

void UEISpellSubsystem::CastUnit(AEIUnit* Caster, const FString& Spell, AEIUnit* Target, const FVector& Point)
{
	if (!EIArenaHooks::Active(Caster) || (Target ? !EIArenaHooks::Scope(Caster, Target, true) : !EIArenaHooks::PointScope(Caster, Point))) return;
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D || !Caster)
	{
		return;
	}
	// unit_casts_allowed: no unit casts where the shop is (a village).
	if (UEIBriefingSubsystem::IsVillage(this))
	{
		++VillageRefused;
		return;
	}
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell));
	// game.exe's unit cast (0x58e850) does nothing for the possession, link and charm prototypes (0x15, 0x1b, 0x24),
	// whoever casts them; Godot's Spells.cast_unit refuses the same three. PAR-6af75ff (owner, Q-165): Charm is not a
	// remake feature, so a unit's charm tames nothing and writes no "Can't charm", as in the original.
	if (P.code == "possession" || P.code == "link" || P.code == "charm")
	{
		return;
	}
	if (!P.proto || ei::spells::directCast(P))
	{
		Apply(Caster, Spell, Target, Point);
		Provoke(Caster, P, (P.flags & 0x20000000u) != 0 ? nullptr : Target);
		return;
	}
	++MultiCasts;
	// _cast_unit_one: a point spell goes to the target's place, untargeted.
	const bool bPointSpell = (P.flags & 0x20000000u) != 0;
	auto One = [&](AEIUnit* T, const FVector& At)
	{
		++MultiApplied;
		if (MultiTargets.Num() < 8)
		{
			MultiTargets.Add(T ? T->DisplayName : TEXT("-"));
		}
		Apply(Caster, Spell, bPointSpell ? nullptr : T, T ? T->LogicLocation() : At);
		Provoke(Caster, P, bPointSpell ? nullptr : T);
	};
	int32 N = P.targets;
	if (ei::spells::castFirstAtPoint(P))
	{
		--N;
		One(Target, Point);
	}
	// world.units_near(caster, range), the target first.
	FRecipientPool Pool;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (*It != Target && !OutOfSpellWorld(**It) && EIArenaHooks::Scope(Caster, *It, true) && FVector::Dist2D(It->LogicLocation(), Caster->LogicLocation()) <= float(P.range) * 100.0f)
		{
			Pool.Add(*It);
		}
	}
	if (Target)
	{
		Pool.Add(Target, 0);
	}
	ON_SCOPE_EXIT { RecipientGroundSamples += Pool.Samples; };
	// A party caster shares its living members' notice: the members are found once a cast (their life is read at
	// each pick); the world was walked again for every pick it did not know.
	TArray<AEIUnit*> Party;
	bool bPartyFound = false;
	const AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Map = *It;
		break;
	}
	if (auto ArenaMap = EIArenaHooks::MapFor(Caster)) Map = ArenaMap;
	const float PointZ = Target ? EIRecipientGround(Map, Target->LogicLocation()) : 0.0f;
	const FVector2D PointEI(Point.X / 100.0, -Point.Y / 100.0);
	const bool bTrace = ei::Database::number(*P.proto, "require_trace", 0.0) != 0.0;
	const AEIUnitAI* CasterAI = Cast<AEIUnitAI>(Caster->GetController());
	while (N > 0)
	{
		const std::vector<ei::spells::CastCandidate> Cands = Pool.Candidates(Map, Target);
		const int32 I = ei::spells::castPick(Cands, float(PointEI.X), float(PointEI.Y), PointZ);
		if (I < 0)
		{
			break;
		}
		AEIUnit* Pick = Pool.Take(I);
		// Party casters share living members' notice. An NPC also knows
		// recipients whose diplomacy toward its faction is friendly.
		bool bKnown = EIArenaHooks::Knows(Caster, Pick) || (Caster->bPlayerUnit ? Pick->bPlayerUnit
			: (CasterAI && CasterAI->HasNoticed(Pick))
				|| (Map ? Map->Relation(Pick->Side, Caster->Side) == 0 : Pick->Side == Caster->Side));
		if (Caster->bPlayerUnit && !bKnown && !bPartyFound)
		{
			bPartyFound = true;
			++PartyNoticeWalks;
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (It->bPlayerUnit) Party.Add(*It);
			}
		}
		for (int32 M = 0; Caster->bPlayerUnit && !bKnown && M < Party.Num(); ++M)
		{
			const AEIUnit* Member = Party[M];
			const AEIUnitAI* MemberAI = IsValid(Member) && Member->IsAlive() ? Cast<AEIUnitAI>(Member->GetController()) : nullptr;
			bKnown = MemberAI && MemberAI->HasNoticed(Pick);
		}
		bool bClear = true;
		const UEIGridNav* TraceGrid = UEIGridNav::Get(this);
		if (bTrace && TraceGrid && TraceGrid->Applies())
		{
			const FVector C = Caster->LogicLocation();
			bClear = EIGridTraceClear(*TraceGrid, FVector(C.X, C.Y, Caster->EyeZ(true)), *Pick, EIRecipientGround(Map, Pick->LogicLocation()));
		}
		else if (bTrace)
		{
			// _trace_ok: the terrain ray from the caster's eye to the pick's eye
			// height at least 0.1: nothing solid between them, and crowns
			// (0.99 a half-metre step, left out of the trace) not too thick.
			FHitResult Hit;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(EICastTrace), false);
			Q.AddIgnoredActor(Caster);
			Q.AddIgnoredActor(Pick);
			const AEIMapActor* Crowns = AEIMapActor::Find(Caster);
			if (Crowns)
			{
				Crowns->IgnoreSightPass(Q);
			}
			IgnoreSeveredLimbs(GetWorld(), Q);
			bClear = !GetWorld()->LineTraceSingleByChannel(Hit, Caster->GetPawnViewLocation(), Pick->GetPawnViewLocation(), ECC_WorldStatic, Q)
				&& (!Crowns || Crowns->SightRay(Caster->GetPawnViewLocation(), Pick->GetPawnViewLocation()) >= 0.1f);
		}
		const AEIUnitAI* PickAI = Cast<AEIUnitAI>(Pick->GetController());
		const bool bHostile = (CasterAI && CasterAI->IsHostile(Pick)) || (PickAI && PickAI->IsHostile(Caster));
		if (bKnown && bClear && ei::spells::passesFilter(P.filter, true, bHostile, Pick->Figure ? TCHAR_TO_UTF8(*Pick->Figure->Template()) : ""))
		{
			One(Pick, Pick->LogicLocation());
			--N;
		}
		else
		{
			++MultiRefused;
		}
	}
}

void UEISpellSubsystem::Provoke(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target)
{
	if (!P.proto || !Caster || !Target || Caster == Target || !ei::progression::provokingEffect(P.code))
	{
		return;
	}
	AEIUnitAI* AI = Cast<AEIUnitAI>(Target->GetController());
	if (!AI)
	{
		return;
	}
	++Provoked;
	// _hate(target, caster's side, attacked) unless a diplomacy friend, then
	// on_attacked; a friend has nothing to answer (is_enemy).
	AI->HateAttacker(Caster);
	if (AI->IsHostile(Caster))
	{
		AI->OnAttacked(Caster);
	}
}

void UEISpellSubsystem::CastFrom(const FString& Spell, const FVector& From, AEIUnit* Target, const FVector& Point, bool bSourceHeight, int64 MapTarget)
{
	// Ownerless script casts keep the campaign path; an arena effect must
	// retain its caster to identify a board and native combat budget.
	if (EIArenaHooks::IsArena(this)) return;
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D)
	{
		return;
	}
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell));
	if (!P.proto || P.code == "possession" || P.code == "link" || P.code == "charm")
	{
		return;
	}
	++CastsFrom;
	const AEIMapActor* Map = AEIMapActor::Find(this);
	TGuardValue<bool> HasSource(bHasSource, true);
	// Mission Lua supplies a literal (x,y,0) for cast.from.
	const bool bScripted = !ei::Database::text(*P.proto,"script").empty();
	const double SourceGround = !bScripted && !bSourceHeight && Map ? double(Map->HeightAtEI(float(From.X / 100.0), float(-From.Y / 100.0))) * 100.0 : From.Z;
	TGuardValue<FVector> SourceAt(Source, FVector(From.X, From.Y, SourceGround));
	LastCastFromSource = Source;
	auto One = [&](AEIUnit* T, const FVector& At, int64 Object = 0)
	{
		++CastsFromApplied;
		if (CastsFromTargets.Num() < 12)
		{
			CastsFromTargets.Add(T ? T->DisplayName : TEXT("-"));
		}
		Apply(nullptr, Spell, T, At, Object);
	};
	// _cast_one for one unfiltered target; a point spell first at its point.
	if (ei::spells::directCast(P))
	{
		One(Target, Target ? Target->LogicLocation() : Point, MapTarget);
		return;
	}
	int32 N = P.targets;
	if (ei::spells::castFirstAtPoint(P))
	{
		--N;
		One(Target, Point);
	}
	// world.units_near(from, range), the target first.
	FRecipientPool Pool;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (*It != Target && !OutOfSpellWorld(**It) && FVector::Dist2D(It->LogicLocation(), From) <= float(P.range) * 100.0f)
		{
			Pool.Add(*It);
		}
	}
	if (Target)
	{
		Pool.Add(Target, 0);
	}
	ON_SCOPE_EXIT { RecipientGroundSamples += Pool.Samples; };
	const float PointZ = Target ? EIRecipientGround(Map, Target->LogicLocation()) : 0.0f;
	const FVector2D PointEI(Point.X / 100.0, -Point.Y / 100.0);
	const bool bTrace = ei::Database::number(*P.proto, "require_trace", 0.0) != 0.0;
	while (N > 0)
	{
		const std::vector<ei::spells::CastCandidate> Cands = Pool.Candidates(Map, Target);
		const int32 I = ei::spells::castPick(Cands, float(PointEI.X), float(PointEI.Y), PointZ);
		if (I < 0)
		{
			break;
		}
		AEIUnit* Pick = Pool.Take(I);
		bool bClear = true;
		const UEIGridNav* TraceGrid = UEIGridNav::Get(this);
		if (bTrace && TraceGrid && TraceGrid->Applies())
		{
			bClear = EIGridTraceClear(*TraceGrid, From, *Pick, EIRecipientGround(Map, Pick->LogicLocation()));
		}
		else if (bTrace)
		{
			// _trace_ok from the source height to the pick's eye.
			FHitResult Hit;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(EICastFromTrace), false);
			Q.AddIgnoredActor(Pick);
			if (Map)
			{
				Map->IgnoreSightPass(Q);
			}
			IgnoreSeveredLimbs(GetWorld(), Q);
			bClear = !GetWorld()->LineTraceSingleByChannel(Hit, From, Pick->GetPawnViewLocation(), ECC_WorldStatic, Q)
				&& (!Map || Map->SightRay(From, Pick->GetPawnViewLocation()) >= 0.1f);
			if (CastsFromTraces.Num() < 12)
			{
				const FVector Eye = Pick->GetPawnViewLocation();
				CastsFromTraces.Add(FString::Printf(TEXT("%s@%.2f,%.2f,%.2f:%s:%s"), *Pick->DisplayName, Eye.X / 100.0, -Eye.Y / 100.0, Eye.Z / 100.0,
					bClear ? TEXT("clear") : TEXT("blocked"), Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("-")));
			}
		}
		if (bClear && ei::spells::passesFilter(P.filter, false, false, Pick->Figure ? TCHAR_TO_UTF8(*Pick->Figure->Template()) : ""))
		{
			One(Pick, Pick->LogicLocation());
			--N;
		}
		else
		{
			++MultiRefused;
		}
	}
}

void UEISpellSubsystem::Apply(AEIUnit* Caster, const FString& Spell, AEIUnit* Target, const FVector& Point, int64 MapTarget)
{
	if (EIArenaHooks::IsArena(this) && (!Caster || !EIArenaHooks::Active(Caster) || (Target ? !EIArenaHooks::Scope(Caster, Target, true) : !EIArenaHooks::PointScope(Caster, Point)))) return;
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D)
	{
		return;
	}
	const ei::spells::Spell P = ei::spells::parse(*D, TCHAR_TO_UTF8(*Spell));
	++Applied;
	LastSpell = UTF8_TO_TCHAR(P.code.c_str());
	// One target at a time (CastUnit picks them for the t / f runes).
	const FVector At = Target ? Target->GetActorLocation() : Point;
	if (P.proto && !ei::Database::text(*P.proto, "script").empty())
	{
		StartScriptCast(P, Caster, Target, At, MapTarget);
		return;
	}
	if (P.code == "healing")
	{
		// Heal(effect).
		LastPower = float(P.effect);
		LastHealed = Target ? Target->Heal(float(P.effect)) : 0.0f;
		++Heals;
		CastFx(Caster, P, Target, At);
		// An automatic heal that fills the health (the packed shorts, truncated) is silent.
		if (bAutoHeal && Target && int32(Target->HP) == int32(Target->Stats.MaxHP))
		{
			++AutoHealsSilent;
			return;
		}
		CastSound(Caster, P, Target, At);
		return;
	}
	if (P.code == "vision_fog")
	{
		// case 0x17: needs a caster and a target unit; the overlay is shown to the caster's player. AUD-6700645: the
		// target's VisionFog/start.wav is the spell's own cue (spell_sounds.gd on the spell event), heard for every
		// caster and on every seat through the shared CastSound, not a part of the overlay.
		if (Caster && Target)
		{
			if (Caster->bPlayerUnit)
			{
				StartVisionFog(Caster, Target, float(P.duration) * ei::play::LogicTick);
			}
			CastSound(Caster, P, Target, At);
		}
		CastFx(Caster, P, Target, At);
		return;
	}
	if (P.code == "charm")
	{
		// The charm's sound plays only for a tamed target.
		const bool bTamed = Charm(Caster, P, Target);
		CastFx(Caster, P, Target, At);
		if (bTamed)
		{
			CastSound(Caster, P, Target, At);
		}
		return;
	}
	if (StartTimed(Caster, P, At))
	{
		CastFx(Caster, P, Target, At);
		CastSound(Caster, P, Target, At);
		return;
	}
	switch (ei::spells::delivery(P.code))
	{
	case ei::spells::Delivery::Instant:
		Hit(Caster, P, Target);
		break;
	case ei::spells::Delivery::Missile:
		if (!Caster && !bHasSource)
		{
			Hit(Caster, P, Target);
		}
		else
		{
			FMissile& M = Missiles.AddDefaulted_GetRef();
			M.Caster = Caster;
			M.Target = Target;
			M.Spell = Spell;
			M.Pos = Caster ? EILogicAt(Caster) : Source;
			M.Point = Point;
			M.ImpactOrder = NextImpactOrder++;
			++MissilesLaunched;
		}
		break;
	case ei::spells::Delivery::Area:
	{
		// _damage_spell: the fireball flies to its point from the caster or the
		// cast's source (at once without either), the acid column rises for 15
		// ticks, inv_lit strikes at once.
		const int32 Ticks = P.code == "acid_column" ? ei::spells::AcidColumnTicks
			: P.code == "fireball" && (Caster || bHasSource) ? ei::spells::fireballTicks(float(FVector::Dist2D(Caster ? EILogicAt(Caster) : Source, At)) / 100.0f, float(P.speed))
			: 0;
		LastAreaTicks = Ticks;
		if (Ticks <= 0)
		{
			++AreasLanded;
			AreaStruck += LandArea(Caster, P, At);
		}
		else
		{
			FArea& A = Areas.AddDefaulted_GetRef();
			A.Caster = Caster;
			A.Spell = Spell;
			A.Point = At;
			A.Ticks = Ticks;
			A.ImpactOrder = NextImpactOrder++;
		}
		break;
	}
	case ei::spells::Delivery::Effect:
		ApplyBuff(P, Target);
		break;
	case ei::spells::Delivery::Lasting:
	{
		// _start_lasting: walls run across the direction from the caster.
		FLasting& L = Lastings.AddDefaulted_GetRef();
		L.Caster = Caster;
		L.Spell = Spell;
		L.Point = At;
		if (P.code == "firewall" || P.code == "litnwall")
		{
			const FVector From = Caster ? Caster->GetActorLocation() : bHasSource ? Source : At;
			const std::array<float, 2> D2 = ei::spells::wallDirection(float(At.X - From.X), float(At.Y - From.Y));
			L.Dir = FVector2D(D2[0], D2[1]);
		}
		L.State = ei::spells::lastingStart(P.code, int32(P.duration));
		++LastingStarted;
		LastLastingPoint = At;
		if (P.code == "firewall" || P.code == "litnwall" || P.code == "acid_fog")
		{
			// The effect's cells become dangerous until duration + 2 ticks; a
			// wall's half span runs across its direction (the lightning wall's
			// z: half the ground difference of its ends). The campfire makes none.
			const bool bWall = P.code != "acid_fog";
			const ei::Vec2 AtEI{float(At.X / 100.0), float(-At.Y / 100.0)};
			const float R = FMath::Max(float(P.radius), 0.0f);
			ei::Vec3 Span;
			if (bWall)
			{
				const ei::Vec2 DirEI{float(L.Dir.X), float(-L.Dir.Y)};
				Span = {-DirEI.y * R, DirEI.x * R, 0.0f};
				if (P.code == "litnwall")
				{
					const AEIMapActor* Map = nullptr;
					for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
					{
						Map = *It;
						break;
					}
					if (auto ArenaMap = EIArenaHooks::MapFor(Caster)) Map = ArenaMap;
					if (Map)
					{
						Span.z = (Map->HeightAtEI(AtEI.x + Span.x, AtEI.y + Span.y) - Map->HeightAtEI(AtEI.x - Span.x, AtEI.y - Span.y)) * 0.5f;
					}
				}
			}
			if (EIArenaHooks::IsArena(this)) AddArenaDanger(Caster, AtEI, R, float(int32(P.duration) + 2) * 0.055f, Span, bWall);
			else AddDanger(AtEI, R, float(int32(P.duration) + 2) * 0.055f, Span, bWall);
		}
		break;
	}
	default:
		++Unported;
		break;
	}
	if (bQuietCast) return;
	CastFx(Caster, P, Target, At);
	CastSound(Caster, P, Target, At);
}

void UEISpellSubsystem::LightMapCampfires(const AEIMapActor& Map, const ei::Mob& Mob)
{
	if (EIArenaHooks::IsArena(this)) return;
	const TGuardValue<bool> Quiet(bQuietCast, true);
	for (const ei::MobObject& O : Mob.objects)
	{
		if (O.kind != "TORCH" || !ei::spells::mapCampfire(O.position.z, O.torchOffset.z)) continue;
		ei::Vec3 Fire;
		if (!Map.TorchFlameAt(O, Fire)) continue;
		const FVector At(Fire.x * 100.0, -Fire.y * 100.0, Fire.z * 100.0);
		const TGuardValue<bool> HasSource(bHasSource, true);
		const TGuardValue<FVector> SourceAt(Source, At);
		Apply(nullptr, TEXT("campfire"), nullptr, At);
		++MapCampfires;
	}
}

void UEISpellSubsystem::AddDanger(const ei::Vec2& At, float Radius, float Seconds, const ei::Vec3& Span, bool bWall)
{
	ei::play::Danger D;
	D.at = At;
	D.radius = Radius;
	D.span = Span;
	D.wall = bWall;
	D.until = GetWorld()->GetTimeSeconds() + Seconds;
	Dangers.push_back(D);
	++DangersAdded;
}

void UEISpellSubsystem::SyncDangerMarks()
{
	// AIMap's kind-3 occluders (ACC-92a542a): while a lasting area lasts its cells cost double to the planner. The
	// marks follow the live dangers: rebuilt when one is added or runs out, or when the grid is a new one.
	UEIGridNav* Nav = UEIGridNav::Get(this);
	const ei::nav::Grid* View = Nav ? Nav->View() : nullptr;
	const double Now = GetWorld()->GetTimeSeconds();
	// ai.gd: the expired rows go before any cell is tested (AUD-c3e3332). Without a grid view no mark expiry is kept,
	// and the arena's rows were only removed with their caster, so both lists grew for the zone's life.
	Dangers.erase(std::remove_if(Dangers.begin(), Dangers.end(), [Now](const ei::play::Danger& D) { return D.until <= Now; }), Dangers.end());
	ArenaDangers.RemoveAll([Now](const FArenaDanger& D) { return D.Value.until <= Now || !D.Caster.IsValid(); });
	const bool bExpired = DangerMarkExpiry > 0.0 && Now >= DangerMarkExpiry;
	if (View == DangerMarkGrid && Dangers.size() == DangerMarkCount && !bExpired)
	{
		return;
	}
	if (View && View == DangerMarkGrid && !DangerMarks.empty())
	{
		Nav->MarkSpellArea(DangerMarks, -1);
	}
	DangerMarks.clear();
	Dangers.erase(std::remove_if(Dangers.begin(), Dangers.end(), [Now](const ei::play::Danger& D) { return D.until <= Now; }), Dangers.end());
	DangerMarkExpiry = 0.0;
	if (View && !EIArenaHooks::IsArena(this))
	{
		for (const ei::play::Danger& D : Dangers)
		{
			for (const std::array<int, 2>& C : ei::play::dangerCells(D, View->width(), View->height()))
			{
				DangerMarks.push_back(View->indexOf({C[0], C[1]}));
			}
			DangerMarkExpiry = DangerMarkExpiry > 0.0 ? FMath::Min(DangerMarkExpiry, D.until) : D.until;
		}
		Nav->MarkSpellArea(DangerMarks, +1);
	}
	DangerMarkGrid = View;
	DangerMarkCount = Dangers.size();
	++DangerMarkSyncs;
}

bool UEISpellSubsystem::DangerAtEI(const ei::Vec2& P) const
{
	if (Dangers.empty())
	{
		return false;
	}
	// The zone's nav grid: half-metre cells over the map.
	FVector2D Size(1.0e6, 1.0e6);
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Size = It->SizeEI();
		break;
	}
	return ei::play::dangerAt(Dangers, P, GetWorld()->GetTimeSeconds(), int32(Size.X * 2.0), int32(Size.Y * 2.0));
}

bool UEISpellSubsystem::FilterAllows(const AEIUnit* C, const ei::spells::Spell& P, const AEIUnit* U) const
{
	// world.is_enemy either way against the filter.
	const AEIUnitAI* CasterAI = C ? Cast<AEIUnitAI>(C->GetController()) : nullptr;
	const AEIUnitAI* UAI = Cast<AEIUnitAI>(U->GetController());
	const bool bHostile = C && ((CasterAI && CasterAI->IsHostile(U)) || (UAI && UAI->IsHostile(C)));
	return ei::spells::passesFilter(P.filter, C != nullptr, bHostile, U->Figure ? TCHAR_TO_UTF8(*U->Figure->Template()) : "");
}

int32 UEISpellSubsystem::LandArea(AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At)
{
	const int32 Struck = AreaHit(Caster, P, At);
	// PAR-2103cfa: game.exe's fireball (decompile 681b70, after its hits and end.wav) makes a noise of loudness 5 at the
	// landing point when a unit cast it (0x5c98c0; Fireball.lua NOISE 5, NOISE_DELAY 4): the caster's enemies that hear
	// it come to look there. Before, only the units the blast damaged reacted.
	if (P.code == "fireball" && Caster)
	{
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->NoiseAt(Caster, At, ei::play::BlastLoudness, ei::play::BlastNoiseTicks);
			++BlastNoises;
		}
	}
	return Struck;
}

int32 UEISpellSubsystem::AreaHit(AEIUnit* Caster, const ei::spells::Spell& P, const FVector& At, const FVector2D& Dir, bool bOwnerOnly)
{
	// is_instance_valid only: a dead caster's body keeps its filter and its credit.
	AEIUnit* C = Caster;
	const float Radius = FMath::Max(0.0f, float(P.radius)) * 100.0f;
	TArray<AEIUnit*> Struck;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		if (!U->IsAlive() || OutOfSpellWorld(*U) || !EIArenaHooks::Scope(Caster, U, true) || FVector::Dist2D(U->LogicLocation(), At) > Radius
			|| ei::spells::areaFlyer(U->MoveClass(), U->Stats.Altitude))
		{
			continue;
		}
		if (!Dir.IsZero() && !ei::spells::inWallStrip(float((U->LogicLocation().X - At.X) / 100.0), float((U->LogicLocation().Y - At.Y) / 100.0),
			float(Dir.X), float(Dir.Y)))
		{
			continue;
		}
		// AUD-6b2b134: the impact's filter needs its caster (the original's caster guard before the damage, 683570; Hit
		// and Godot's area impact the same): an ownerless area (a script's Acid Column) strikes every race.
		if (!C || FilterAllows(C, P, U))
		{
			Struck.Add(U);
		}
	}
	for (AEIUnit* U : Struck)
	{
		if (Progress.IsValid() && ProgressStruck.Num() < 16)
		{
			ProgressStruck.Add(U->Prototype);
		}
		SpellDamage(C, P, U, bOwnerOnly);
	}
	return Struck.Num();
}

void UEISpellSubsystem::LastingTick()
{
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	for (int32 I = Lastings.Num() - 1; I >= 0; --I)
	{
		bool bStrike = false, bOwnerOnly = false;
		if (Lastings[I].bFresh)
		{
			Lastings[I].bFresh = false;  // cast in this update: it starts running on the next logic tick
			continue;
		}
		if (!ei::spells::lastingTick(Lastings[I].State, bStrike, bOwnerOnly))
		{
			Lastings.RemoveAt(I);
			++LastingEnded;
			continue;
		}
		if (bStrike && D)
		{
			const FLasting L = Lastings[I];
			++LastingStrikes;
			LastingOwnerOnly += bOwnerOnly ? 1 : 0;
			TGuardValue<bool> Strike(bLastingStrike, true);
			LastingStruck += AreaHit(L.Caster.Get(), ei::spells::parse(*D, TCHAR_TO_UTF8(*L.Spell)), L.Point, L.Dir, bOwnerOnly);
		}
	}
}

bool UEISpellSubsystem::Hit(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target)
{
	if (!Target || !Target->IsAlive() || (Caster && !FilterAllows(Caster, P, Target))
		|| (EIArenaHooks::SpellSafety(this) && (!EIArenaHooks::Scope(Caster, Target, true) || Caster->Side == Target->Side)))
	{
		return false;
	}
	SpellDamage(Caster, P, Target);
	return true;
}

void UEISpellSubsystem::SpellDamage(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* T, bool bOwnerOnly, int32 ScriptType)
{
	if (EIArenaHooks::SpellSafety(this) && (!EIArenaHooks::Scope(Caster,T,true) || Caster->Side == T->Side)) return;
	const float ArenaPower = EIArenaHooks::SpellPower(Caster, float(P.effect));
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!D || !T || !T->IsAlive())
	{
		return;
	}
	// The spell's damage school, natural armour, and difficulty absorption.
	const int32 Type = ScriptType >= 0 && ScriptType < 7 ? ScriptType : FMath::Max(0, ei::spells::damageType(P.code));
	const float Armour = T->Stats.Armour.IsValidIndex(Type) ? T->Stats.Armour[Type] : 0.0f;
	const float Absorb = ei::play::difficulty(EIArenaHooks::Difficulty(T, EIDifficultyLevel()), ei::play::DifficultyKey::Absorption,
		ei::play::namedUnit(T->ScriptId, T->bPlayerUnit), T->bPlayerUnit);
	// The optional armour formula: at least 20 % of the power past natural and
	// worn armour, the same floor for each part's layers (Combat.armor_minimum).
	const float MinFrac = EIArenaHooks::ArmorMinimum(T, UEIGameplaySettings::ArmorMinimumFraction());
	FEISpellDamageEvent Event;
	Event.Type = Type;
	Event.bOwnerOnly = bOwnerOnly;
	Event.bNoSide = bLastingStrike;
	// A lasting spell's later strikes name no attacker (take_damage owner_only,
	// AEIUnit::TakeDamage), but the caster stays the killer: the experience goes
	// to the owner's party.
	AController* By = Caster && !bOwnerOnly ? Caster->GetController() : nullptr;
	AEIUnit* Causer = Caster;
	// The struck armour spells fire before the damage (the roll always lands).
	T->ArmorSpells(true);
	if (!T->IsAlive())
	{
		return;
	}
	// A synchronous on-struck enchantment protects against the triggering spell.
	const float Prot = T->EffectProtection(Type);
	// A scripted hit supplies its explicit split count in the temporary spell.
	const double Split = ScriptType >= 0 ? P.duration : ei::spells::splitDuration(P.code, P.duration);
	const ei::spells::SpellHit H = ei::spells::spellHit(ArenaPower, Split, Armour, Prot, Absorb, MinFrac);
	if (const float Plain = ei::spells::spellHit(ArenaPower, Split, Armour, Prot, Absorb).damage; H.damage > FMath::Max(Plain, 0.0f))
	{
		++ArmorFloorHits;
		ArmorFloorAdded += H.damage - FMath::Max(Plain, 0.0f);
	}
	LastPower = H.power;
	// The caster's weapon in hand (a hero's, not on a lasting spell's later
	// strikes) loses what the natural armour and the worn layers absorbed.
	float Absorbed = H.power - FMath::Max(H.damage, 0.0f);
	auto WearCaster = [&]()
	{
		if (Caster && Caster->bPlayerUnit && !bOwnerOnly && Absorbed > 0.0f && !Caster->Weapons.IsEmpty() && !T->Invulnerable())
		{
			SpellWeaponWear += Absorbed;
			Caster->WearWeapon(Absorbed);
		}
	};
	if (H.damage <= 0.0f)
	{
		// Combat.blank_hit: the struck path without damage ("0", hostility).
		WearCaster();
		++BlankHits;
		LastDamage = 0.0f;
		T->TakeDamage(0.0f, Event, By, Causer);
		return;
	}
	// A hero's worn layers on each living part, outer first, x the armour
	// factor, on that part's share; when they stop all of it, a blank hit.
	// Each layer reached wears its pieces by the damage left after it x the
	// part's share (ei::spells::spellLayersWear).
	ei::play::Wear Wear;
	if (!T->Armors.IsEmpty() && !T->Body.empty)
	{
		// Co-op scales the post-natural remainder and its floor before worn
		// protection, so the same damage drives the blank check and wear.
		const float CoopScale = Caster ? Caster->CoopDamageMul : 1.0f;
		const float LayerAmount = H.damage * CoopScale;
		const float LayerMinimum = FMath::Max(H.power, 0.0f) * MinFrac * CoopScale;
		std::array<std::vector<ei::play::WornLayer>, 6> PartLayers;
		std::vector<std::string> Ids;
		std::vector<float> Lost;
		for (int32 I = 0; I < T->Armors.Num(); ++I)
		{
			Ids.push_back(TCHAR_TO_UTF8(*T->Armors[I]));
			Lost.push_back(T->ArmorWear.IsValidIndex(I) ? T->ArmorWear[I] : 0.0f);
		}
		bool bStopped = true;
		float Lethal = 0.0f;
		for (int32 I = 0; I < 6; ++I)
		{
			const ei::play::BodyPart& Part = T->Body.parts[size_t(I)];
			if (Part.state <= 1)
			{
				continue;
			}
			Lethal += Part.lethal;
			std::vector<std::array<float, 7>> Layers;
			PartLayers[size_t(I)] = ei::play::wornLayerItems(*D, Ids, ei::play::partGroup(I), &Lost);
			for (const ei::play::WornLayer& L : PartLayers[size_t(I)])
			{
				Layers.push_back(L.sum);
			}
			Event.Parts[size_t(I)] = ei::spells::spellLayers(LayerAmount, Layers, Type, H.af, LayerMinimum);
			ArmorFloorParts += Event.Parts[size_t(I)] > ei::spells::spellLayers(LayerAmount, Layers, Type, H.af) ? 1 : 0;
			bStopped &= Event.Parts[size_t(I)] <= 0.0f;
		}
		for (int32 I = 0; I < 6 && Lethal > 0.0f; ++I)
		{
			const ei::play::BodyPart& Part = T->Body.parts[size_t(I)];
			if (Part.state <= 1)
			{
				continue;
			}
			std::vector<std::array<float, 7>> Layers;
			for (const ei::play::WornLayer& L : PartLayers[size_t(I)])
			{
				Layers.push_back(L.sum);
			}
			std::vector<float> LayerWear;
			const float Share = Part.max / FMath::Max(Lethal * T->Stats.MaxHP, 0.0001f);
			ei::spells::spellLayersWear(LayerAmount, Layers, Type, H.af, Share, LayerWear, Absorbed, LayerMinimum);
			for (size_t K = 0; K < LayerWear.size(); ++K)
			{
				for (const int Item : PartLayers[size_t(I)][K].items)
				{
					if (LayerWear[K] > 0.0f)
					{
						Wear.armors[Item] += LayerWear[K];
						SpellArmourWear += LayerWear[K];
					}
				}
			}
		}
		if (bStopped && Lethal > 0.0f)
		{
			T->WearArmor(Wear);
			WearCaster();
			++BlankHits;
			LastDamage = 0.0f;
			T->TakeDamage(0.0f, Event, By, Causer);
			return;
		}
		Event.bParts = true;
	}
	++Hits;
	LastDamage = H.damage;
	const float Before = T->HP;
	T->TakeDamage(H.damage, Event, By, Causer);
	LastHpLoss = Before - T->HP;
	if (!Wear.armors.empty())
	{
		T->WearArmor(Wear);
	}
	WearCaster();
	// A unit that lives on after the damage: the healing armour.
	if (T->IsAlive())
	{
		T->ArmorSpells(false);
	}
	if (HpLosses.Num() < 6)
	{
		HpLosses.Add(Before - T->HP);
	}
}

void UEISpellSubsystem::ImpactTick()
{
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	struct FDueImpact
	{
		uint64 Order;
		TWeakObjectPtr<AEIUnit> Caster, Target;
		FString Spell;
		FVector Point;
		bool bMissile;
	};
	TArray<FDueImpact, TInlineAllocator<8>> Due;
	const bool bArena = EIArenaHooks::IsArena(this);
	// Advance both queues before dispatch. RemoveAll keeps surviving records
	// ordered, and effects enqueued by a hit start on the next logic tick.
	Missiles.RemoveAll([&](FMissile& M)
	{
		AEIUnit* T = M.Target.Get();
		if (bArena && !EIArenaHooks::Scope(M.Caster.Get(), T, true))
		{
			return true;
		}
		const FVector Dest = T ? EILogicAt(T) : M.Point;
		const FVector2D To(Dest - M.Pos);
		if (To.Size() < ei::spells::MissileStep * 100.0f)
		{
			Due.Add({M.ImpactOrder, M.Caster, M.Target, MoveTemp(M.Spell), M.Point, true});
			return true;
		}
		// Not there on its last update: the original ends it with no hit (ACC-8375b38).
		if (ei::spells::missileExpired(++M.Ticks))
		{
			++MissilesExpired;
			return true;
		}
		const FVector2D Step = To.GetSafeNormal() * ei::spells::MissileStep * 100.0f;
		M.Pos += FVector(Step.X, Step.Y, 0.0f);
		return false;
	});
	Areas.RemoveAll([&](FArea& A)
	{
		if (--A.Ticks > 0)
		{
			return false;
		}
		Due.Add({A.ImpactOrder, A.Caster, {}, MoveTemp(A.Spell), A.Point, false});
		return true;
	});
	if (!D)
	{
		return;
	}
	// Homing movement and area countdown keep their own rules. Only effects
	// due this tick are merged by their creation order.
	Due.Sort([](const FDueImpact& A, const FDueImpact& B) { return A.Order < B.Order; });
	for (const FDueImpact& Done : Due)
	{
		const auto Spell = ei::spells::parse(*D, TCHAR_TO_UTF8(*Done.Spell));
		if (Done.bMissile)
		{
			if (Hit(Done.Caster.Get(), Spell, Done.Target.Get()))
			{
				++MissileHits;
			}
		}
		else
		{
			++AreasLanded;
			AreaStruck += LandArea(Done.Caster.Get(), Spell, Done.Point);
		}
	}
}

bool UEISpellSubsystem::HasPendingCast(const AEIUnit* Caster) const
{
	return Pending.ContainsByPredicate([Caster](const FPending& P) { return P.Caster.Get() == Caster; });
}

int32 UEISpellSubsystem::DropPending(const AEIUnit* Caster)
{
	const int32 N = Pending.RemoveAll([Caster](const FPending& P) { return P.Caster.Get() == Caster; });
	Dropped += N;
	return N;
}

void UEISpellSubsystem::ReleasePending(float Seconds)
{
	for (int32 I = 0; I < Pending.Num();)
	{
		FPending& P = Pending[I];
		// CL-652, game.exe UpdateState 0x5499f0: a Frozen (stunned) caster skips TickAction and AdvanceAnim moves
		// its plan's times on, so the cast waits and still pays and fires once the stun ends (before: it fired).
		if (const AEIUnit* Held = P.Caster.Get(); Held && Held->IsAlive() && Held->IsStunned())
		{
			++I;
			continue;
		}
		if ((P.Left -= Seconds) > LogicSumSlack)
		{
			++I;
			continue;
		}
		const FPending Due = P;
		Pending.RemoveAt(I);
		AEIUnit* C = Due.Caster.Get();
		AEIUnit* T = Due.Target.Get();
		// A dead caster, or a target gone, never reaches the cast's end: nothing is paid (PAR-5f4ba87).
		if (!C || !C->IsAlive() || (Due.bNeedsTarget && (!T || !T->IsAlive()))
			|| !EIArenaHooks::Active(C) || (T ? !EIArenaHooks::Scope(C,T,true) : !EIArenaHooks::PointScope(C,Due.Point)))
		{
			++Dropped;
			continue;
		}
		// PAR-5f4ba87: game.exe 0x54ee10 pays at the cast's fire, right before CastSpell (0x58e850): a learned spell's
		// stamina, clamped to [0, max], or the item's charge, with no cast when the charge no longer covers it.
		if (!Due.Item.IsEmpty() ? !C->ConsumeQuick(Due.Item, Due.Slot) : false)
		{
			++Dropped;
			continue;
		}
		if (Due.Cost > 0.0f)
		{
			C->Mana = FMath::Clamp(C->Mana - Due.Cost, 0.0f, FMath::Max(C->Stats.MaxMana, 0.0f));
		}
		// A caster that can no longer cast (feeblemind) by the release loses the paid spell.
		if (C->CannotCast())
		{
			++Dropped;
			continue;
		}
		const int32 AreasBefore = Areas.Num(), LastingsBefore = Lastings.Num(), TimedBefore = Timed.Num();
		if (!Due.Item.IsEmpty()) C->LastQuickSpell = Due.Spell;
		CastUnit(C, Due.Spell, T, Due.Point);
		// _area_later waits on the world's timers: a countdown started in this tick first runs on the next, and the loop below is this tick's.
		for (int32 New = AreasBefore; New < Areas.Num(); ++New)
		{
			++Areas[New].Ticks;
		}
		// AUD-c2e0bfb: so do a new wall's or fog's counter and a teleport's (spells.gd registers them for the next
		// world tick); the logic loop below would otherwise step them on the cast's own update.
		for (int32 New = LastingsBefore; New < Lastings.Num(); ++New)
		{
			Lastings[New].bFresh = true;
		}
		for (int32 New = TimedBefore; New < Timed.Num(); ++New)
		{
			Timed[New].bFresh = true;
		}
		EIArenaHooks::Cast(C, Due.Spell, T, Due.Point);
		CastNoise(C, Due.Spell);
	}
}

void UEISpellSubsystem::Tick(float DeltaTime)
{
	if (!UEIAuthoritySubsystem::HasSimulationAuthority(this))
	{
		PresentationTick(DeltaTime);
		return;
	}
	ProgressSmoke(DeltaTime);
	SyncDangerMarks();
	VisionFogTick(DeltaTime);
	SoundLaterTick(DeltaTime);
	FireworkSoundTick(DeltaTime);
	// AUD-72a7f8c: the update runs in slices that end at the next buff or logic tick, so a long frame (a hitch, Fast
	// mode) keeps the order of the short frames it stands for: each tick's buff countdown, then the casts released by
	// that time, then that tick's logic step. A single long batch ran every due buff tick before any cast (a
	// protection could expire before a hit that was due first) and moved a missile launched by the last cast as many
	// times as the whole batch had ticks. spells.gd finishes each world tick before it starts the next.
	for (float Left = DeltaTime; Left > 0.0f;)
	{
		const float Slice = FMath::Min(Left, FMath::Min(ei::play::LogicTick - BuffClock, ei::play::LogicTick - Clock));
		Left -= Slice;
		BuffClock += Slice;
		Clock += Slice;
		// GameUnit._tick_effects is part of the units' tick: a buff that lands below first counts down on the next one.
		if (BuffClock >= ei::play::LogicTick - LogicSumSlack)
		{
			BuffClock = FMath::Max(BuffClock - ei::play::LogicTick, 0.0f);
			BuffTick();
		}
		// Expire the previous spell tick before any newly released cast adds its units.
		if (Clock >= ei::play::LogicTick - LogicSumSlack)
			if (auto* Fog = UEIUnitFogSubsystem::Get(this)) Fog->ClearReveals();
		ReleasePending(Slice);
		if (Clock >= ei::play::LogicTick - LogicSumSlack)
		{
			Clock = FMath::Max(Clock - ei::play::LogicTick, 0.0f);
			TickScriptCasts();
			ImpactTick();
			LastingTick();
			BoltLaterTick();
			LightTick();  // the lights a flight lands this tick start moving on the next
			FlightTick();
			SoundMoverTick();
			TimedTick();
			RingLaterTick();
		}
		// No logic tick in this slice: the next one is already the cast's next tick.
		for (FLasting& L : Lastings)
		{
			L.bFresh = false;
		}
		for (FTimedSpell& T : Timed)
		{
			T.bFresh = false;
		}
		if (Slice <= 0.0f)
		{
			break;  // a clock left at a boundary by rounding: never spin
		}
	}
	if (Missiles.IsEmpty() && Areas.IsEmpty() && Lastings.IsEmpty() && BoltsLater.IsEmpty() && Flights.IsEmpty() && SpellLights.IsEmpty() && SoundMovers.IsEmpty() && BuffedUnits.IsEmpty()
		&& BurstEnds.IsEmpty() && EffectSounds.IsEmpty() && Warns.IsEmpty() && Timed.IsEmpty() && RingsLater.IsEmpty() && ScriptCasts.IsEmpty())
	{
		Clock = 0.0f;
	}
}
