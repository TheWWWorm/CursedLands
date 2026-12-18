// The AI's attack options (ai.gd options / choose / rechoose / calm_tick and
// the Fear tick's idle choice) for units whose prototype has spells: the
// candidates and checks come from the world, the scoring from ei::aiopts.
#include "EIUnitAI.h"
#include "EIArenaHooks.h"
#include "EIBriefings.h"

#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIUnit.h"
#include "EngineUtils.h"
#include "NavigationPath.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISense_Sight.h"


namespace
{
ei::Vec2 ToEIPos(const FVector& P) { return {float(P.X / 100.0), float(-P.Y / 100.0)}; }

// ai.gd _flying: a flier (move class 0 at an altitude of 0.5 m or more).
bool Flying(const AEIUnit* U) { return U->MoveClass() == 0 && U->Stats.Altitude >= 0.5f; }

ei::aiopts::UnitInfo InfoOf(const AEIUnit* U);

// Built option lists (ei::aiopts::options) and weapon refreshes, counted for
// CursedLands.Campaign.AI.ChoiceRefreshesTheWeaponOnly (AUD-c872bfe).
}
int32 GEIAiOptionBuilds = 0, GEIAiWeaponRefreshes = 0;
namespace
{

// The unit's options now: its controller's built list with the weapon of the moment, or a full build without one.
ei::aiopts::Options OptionsNow(const ei::Database& Db, const AEIUnit* U, const ei::aiopts::Options* Built)
{
	if (Built)
	{
		++GEIAiWeaponRefreshes;
		return ei::aiopts::refreshWeapon(Db, *Built, InfoOf(U));
	}
	++GEIAiOptionBuilds;
	return ei::aiopts::options(Db, InfoOf(U));
}

ei::aiopts::UnitInfo InfoOf(const AEIUnit* U)
{
	ei::aiopts::UnitInfo I;
	// GH-336: 0x5cef21 checks the script ID too. Village mercenaries keep their
	// equipped spells but never autonomously cast them (ai.gd _spell_list).
	I.hero = U->bPlayerUnit;
	I.scripted = ei::play::namedUnit(U->ScriptId, I.hero);
	I.weaponTypeId = U->Stats.WeaponTypeId;
	I.weaponDamage = U->ScaleBlowDamage(U->Stats.DamageMax);
	I.attackRange = U->Stats.Range / 100.0f;
	for (int32 T = 0; T < 7 && T < U->Stats.DamageTypes.Num(); ++T)
	{
		I.damageTypes[size_t(T)] = U->Stats.DamageTypes[T];
	}
	for (const FString& S : U->Stats.ProtoSpells)
	{
		I.spells.push_back(TCHAR_TO_UTF8(*S));
	}
	return I;
}
}

bool AEIUnitAI::HasAiSpells()
{
	const AEIUnit* U = Unit();
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!U || U->bPlayerUnit || !D)
	{
		return false;
	}
	if (!bAiOptsBuilt)
	{
		bAiOptsBuilt = true;
		AiOpts = OptionsNow(*D, U, nullptr);
	}
	return !AiOpts.b.empty() || AiOpts.a.end() != std::find_if(AiOpts.a.begin(), AiOpts.a.end(), [](const ei::aiopts::Option& O) { return O.type != 0; });
}

bool AEIUnitAI::HasAiOptions()
{
	return (HasAiSpells() || bAiOptsBuilt) && (!AiOpts.a.empty() || !AiOpts.b.empty());
}

bool AEIUnitAI::IsAiIgnored(const AEIUnit* T) const
{
	const int32* Until = AiIgnored.Find(T);
	return Until && *Until > LogicTick();
}

void AEIUnitAI::AiIgnore(const AEIUnit* T, int32 Ticks)
{
	// ai.gd ignore: until time + (n + 0.5) ticks, so the tick n after this one is still under it.
	const int32 Until = LogicTick() + Ticks + 1;
	if (const int32* Kept = AiIgnored.Find(T); !Kept || *Kept < Until)
	{
		AiIgnored.Add(T, Until);
	}
	++AiIgnores;
}

ei::aiopts::Candidate AEIUnitAI::AiCandidate(const AEIUnit* T, int32 Id) const
{
	ei::aiopts::Candidate C;
	C.id = Id;
	C.pos = ToEIPos(EILogicAt(T));
	C.hp = T->HP;
	C.weaponReach = Reach(T) / 100.0f;
	std::vector<float> Severed;
	if (!T->Body.empty)
	{
		for (const ei::play::BodyPart& P : T->Body.parts)
		{
			if (P.state == 1)
			{
				Severed.push_back(P.lethal);
			}
		}
	}
	C.healMax = ei::aiopts::healingMax(T->Stats.MaxHP, Severed);
	// _armour: the natural armour and the torso's worn layers, per type. PackBodyProtection starts from
	// protection[k].current, which includes the effects' fire / acid / lightning protection (ACC-4694014).
	for (int32 K = 0; K < 7; ++K)
	{
		float A = T->Protection(K);
		if (T->Stats.Worn.Num() > 1)
		{
			const TArray<float>& L = T->Stats.Worn[1].Layers;
			for (int32 I = K; I < L.Num(); I += 7)
			{
				A += L[I];
			}
		}
		C.armour[size_t(K)] = int(FMath::RoundHalfFromZero(A));
	}
	const AAIController* AI = Cast<AAIController>(T->GetController());
	C.walking = AI && AI->GetMoveStatus() == EPathFollowingStatus::Moving;
	for (const auto& [Key, Buff] : T->Buffs)
	{
		C.effects.push_back(Key);
	}
	// Its own power (a heal for a badly hurt friend): from its controller's built list when it has one (AUD-c872bfe).
	if (const ei::Database* D = !AiOpts.b.empty() ? UEIGameDataSubsystem::Db(this) : nullptr)
	{
		const AEIUnitAI* TAI = Cast<AEIUnitAI>(T->GetController());
		C.power = OptionsNow(*D, T, TAI && TAI->bAiOptsBuilt ? &TAI->AiOpts : nullptr).power;
	}
	return C;
}

bool AEIUnitAI::AiNearPost(const ei::aiopts::Option& O, const AEIUnit* T) const
{
	const AEIUnit* U = Unit();
	const float Dist = FVector::Dist2D(EILogicAt(T), EILogicAt(U));
	const bool bInReach = O.type == 0 ? Dist <= Reach(T) : (T == U || Dist <= O.range * 100.0f);
	if (EIArenaHooks::IsArena(U)) return (!Home.IsZero() && FVector::Dist2D(EILogicAt(T), Home) < 3000.0f) || bInReach;
	return ei::campaignai::nearSupportPost(SupportPost, ToEIPos(EILogicAt(T)), bInReach);
}

bool AEIUnitAI::AiAreaSafe(const ei::aiopts::Option& O, const AEIUnit* T) const
{
	// _area_safe: no area spell where the caster stands inside the radius or a
	// walking ally stands within 7 m of the target (a flying caster skips this).
	// The remake arena protects same-side spell damage, matching Godot
	// expedition_spell_safety; keep campaign avoidance unchanged.
	const AEIUnit* U = Unit();
	if ((O.type != 2 && O.type != 3) || Flying(U) || EIArenaHooks::SpellSafety(U))
	{
		return true;
	}
	if (FVector::Dist2D(EILogicAt(U), EILogicAt(T)) < O.radius * 100.0f)
	{
		return false;
	}
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (*It != U && It->IsAlive() && EIArenaHooks::Scope(U, *It, true) && U->RelationToSide(It->Side) == 0 && !Flying(*It)
			&& FVector::DistSquared2D(EILogicAt(*It), EILogicAt(T)) < 700.0 * 700.0)
		{
			return false;
		}
	}
	return true;
}

bool AEIUnitAI::AiReach(const ei::aiopts::Option& O, const AEIUnit* T) const
{
	if (!EIArenaHooks::Scope(Unit(), T, true)) return false;
	// _reach_option: the weapon within its reach, a spell within its range
	// centre to centre (a point spell never at a flier), from where it stands
	// or the end of a path no longer than 3 d + 10.
	const AEIUnit* U = Unit();
	if (O.point && Flying(T))
	{
		return false;
	}
	// cannot_reach_high: no blow at a flier 1.5 m up but with a bow or crossbow.
	if (O.type == 0 && ei::play::cannotReachHigh(T->MoveClass(), T->Stats.Altitude, U->Stats.HeldWeaponType))
	{
		return false;
	}
	const float R = O.type == 0 ? Reach(T) : O.range * 100.0f;
	const FVector From = EILogicAt(U);
	const FVector To = EILogicAt(T);
	if (T == U || FVector::Dist2D(From, To) <= R)
	{
		return true;
	}
	if (EINavQuery::Sealed(this, U, T, R))
	{
		return false;
	}
	// _reachable: 3 d + 10, in the party with d at most 10; the end of a path that
	// fits it must be in reach. _reach_option's spells search 3 d + 10 for anyone.
	const double D = FVector::Dist(From, To) / 100.0;
	EINavQuery::FPathOptions Options;
	Options.Target = T;
	Options.LimitM = O.type == 0 && U->bPlayerUnit && EINavQuery::UsesGrid(this) ? 3.0 * FMath::Min(D, 10.0) + 10.0 : 3.0 * D + 10.0;
	Options.RecastContext = const_cast<AEIUnit*>(U);
	Options.RecastFilter = DefaultNavigationFilterClass;
	EINavQuery::FPath Path;
	if (!EINavQuery::FindPath(this, U, From, To, Options, Path) || !Path.bFits)
	{
		return false;
	}
	return FVector::Dist2D(Path.End, To) <= R;
}

AEIUnit* AEIUnitAI::ReachableEnemy()
{
	// The original enters Aggression only when Choose found a reachable option (10000 against -1000). An
	// unreachable foe leaves Suspection's uncapped walk (0x5d21a0 OrderMove 1e6) running, so a monster hit
	// across a river walks the detour and attacks once a route fits 3 d + 10 (GH-250).
	const AEIUnit* U = Unit();
	const ei::Database* Db = U ? UEIGameDataSubsystem::Db(this) : nullptr;
	if (!U || !Db)
	{
		return NextEnemy();
	}
	ei::aiopts::Options Os = HasAiOptions() ? AiOpts : ei::aiopts::Options{};
	const ei::aiopts::Options Now = OptionsNow(*Db, U, bAiOptsBuilt ? &AiOpts : nullptr);
	if (Os.a.empty())
	{
		Os.a = Now.a;
	}
	else if (!Now.a.empty() && Os.a[0].type == 0)
	{
		Os.a[0] = Now.a[0];
	}
	if (Os.a.empty())
	{
		return NextEnemy();
	}
	while (AEIUnit* Foe = NextEnemy())
	{
		for (const ei::aiopts::Option& O : Os.a)
		{
			if (AiReach(O, Foe))
			{
				return Foe;
			}
		}
		AiIgnore(Foe, 0x14);  // 0x5cc620 Report(target, 0x14): not asked again for a second
	}
	return nullptr;
}

AEIUnit* AEIUnitAI::PartyTarget()
{
	AEIUnit* U = Unit();
	const ei::Database* Db = U ? UEIGameDataSubsystem::Db(this) : nullptr;
	if (!U || !Db)
	{
		return nullptr;
	}
	if (EIArenaHooks::IsArena(U))
	{
		return NextEnemy();
	}
	// ACC-9bf084d: UpdateCombat (0x5d4170) tries the Player motivation's commanded target first: an attack order's
	// target, while it lives and can be reached (0x5cf3c0), before any other candidate and whatever its Aggression.
	if (AEIUnit* C = CommandedTarget.Get(); C && C != U && C->IsAlive() && !C->bScriptHidden)
	{
		const ei::aiopts::Options Cmd = OptionsNow(*Db, U, bAiOptsBuilt ? &AiOpts : nullptr);
		if (!Cmd.a.empty() && AiReach(Cmd.a[0], C))
		{
			return C;
		}
	}
	// The enemies this unit knows that are themselves in Aggression, no farther
	// than 1.1 x their own senses.
	TArray<AActor*> Known;
	AddKnownTo(Known);
	TArray<AEIUnit*> Candidates;
	for (AActor* A : Known)
	{
		AEIUnit* E = Cast<AEIUnit>(A);
		if (!E || !E->IsAlive() || E->bScriptHidden || E->bPlayerUnit || !IsHostile(E) || IsAiIgnored(E) || !InAggression(E))
		{
			continue;
		}
		// PAR-d4b9c4d: the enemy's own senses with its buffs (before: its base life sense, so a Detect Life NPC past its
		// sight was not taken on).
		if (FVector::Dist2D(EILogicAt(U), EILogicAt(E)) <= 1.1f * SensesCm(*E))
		{
			Candidates.AddUnique(E);
		}
	}
	if (Candidates.IsEmpty())
	{
		return nullptr;
	}
	// _target_score: the weapon option's score; the best reachable one.
	const ei::aiopts::Options Now = OptionsNow(*Db, U, bAiOptsBuilt ? &AiOpts : nullptr);
	if (Now.a.empty())
	{
		return nullptr;
	}
	ei::aiopts::Caster Me;
	Me.pos = ToEIPos(EILogicAt(U));
	Me.hp = U->HP;
	Me.maxHp = U->Stats.MaxHP;
	TArray<TPair<float, AEIUnit*>> Scored;
	for (int32 I = 0; I < Candidates.Num(); ++I)
	{
		const ei::aiopts::Candidate C = AiCandidate(Candidates[I], I);
		Scored.Emplace(ei::aiopts::score(Me, C, Now.a[0], {C}, Candidates[I] == Target.Get(), -1e30f), Candidates[I]);
	}
	Scored.Sort([](const TPair<float, AEIUnit*>& X, const TPair<float, AEIUnit*>& Y) { return X.Key > Y.Key; });
	for (const TPair<float, AEIUnit*>& Entry : Scored)
	{
		if (AiReach(Now.a[0], Entry.Value))
		{
			return Entry.Value;
		}
		AiIgnore(Entry.Value, 0x14);  // no path: not asked again for a second
	}
	return nullptr;
}

bool AEIUnitAI::AiChoose(EAiFrom From)
{
	AEIUnit* U = Unit();
	const ei::Database* D = UEIGameDataSubsystem::Db(this);
	if (!U || !D || !HasAiOptions())
	{
		return false;
	}
	const bool bFriendly = From != EAiFrom::Fight;
	// GH-336: CastUnit rejects every village spell. Do not start a cast that
	// can never apply its effect, or the AI immediately tries the same buff again.
	const bool bVillage = UEIBriefingSubsystem::IsVillage(this);
	if (bVillage && bFriendly) return false;
	// The weapon option follows the damage factor of the moment.
	// (AUD-c872bfe: the whole list was built again, its spells parsed, for each choice.)
	ei::aiopts::Options Os = OptionsNow(*D, U, &AiOpts);
	if (bVillage)
	{
		// Keep the cached spell list intact and allow physical attacks.
		Os.b.clear();
		std::erase_if(Os.a, [](const ei::aiopts::Option& O) { return O.type != 0; });
	}
	TArray<AEIUnit*> Pool;
	std::vector<ei::aiopts::Candidate> Foes, Friends;
	if (!bFriendly)
	{
		// enemies: noticed, hostile, alive, not ignored, nearest first.
		TArray<AActor*> Seen;
		AddKnownTo(Seen);
		TArray<AEIUnit*> List;
		for (AActor* A : Seen)
		{
			AEIUnit* E = Cast<AEIUnit>(A);
			// The AI filters the script's hiding only (ai.gd o.hidden), not the player's fog.
			// 5d2390: a Revenge unit keeps its attacker while it lives; the general chooser (5d0030) is
			// not consulted for another target (AUD-26df1bc). Its options over that target still are.
			if (From == EAiFrom::Fight && !ei::play::rechoiceConsiders(Mots.revenge, Target.IsValid() && Target->IsAlive(), E == Target.Get())) continue;
			if (E && E->IsAlive() && !E->bScriptHidden && IsHostile(E) && !IsAiIgnored(E))
			{
				List.Add(E);
			}
		}
		const FVector At = EILogicAt(U);
		List.Sort([At](const AEIUnit& X, const AEIUnit& Y) { return FVector::DistSquared(X.LogicLocation(), At) < FVector::DistSquared(Y.LogicLocation(), At); });
		for (AEIUnit* E : List)
		{
			Foes.push_back(AiCandidate(E, Pool.Add(E)));
		}
	}
	if (!Os.b.empty())
	{
		// _friends: itself, then its side's units on its notice candidate list, which runs
		// well past its sight (16 m cells). The arena keeps its own radius.
		Friends.push_back(AiCandidate(U, Pool.Add(U)));
		TArray<AEIUnit*> List;
		if (EIArenaHooks::IsArena(U))
		{
			const float R = FMath::Max(U->SightCm(), U->LifeSense() * 100.0f);
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (*It != U && It->IsAlive() && !It->bScriptHidden && EIArenaHooks::Scope(U, *It, true) && U->RelationToSide(It->Side) == 0 && !IsAiIgnored(*It)
					&& FVector::Dist2D(EILogicAt(*It), EILogicAt(U)) <= R)
				{
					List.Add(*It);
				}
			}
		}
		else
		{
			if (SimNow() >= NoticeCandidatesDue)
			{
				RefreshNoticeCandidates();
			}
			for (const TWeakObjectPtr<AEIUnit>& Candidate : FriendCandidates)
			{
				AEIUnit* F = Candidate.Get();
				if (F && F->IsAlive() && !F->bScriptHidden && U->RelationToSide(F->Side) == 0 && !IsAiIgnored(F))
				{
					List.Add(F);
				}
			}
		}
		const FVector At = EILogicAt(U);
		List.Sort([At](const AEIUnit& X, const AEIUnit& Y) { return FVector::DistSquared(X.LogicLocation(), At) < FVector::DistSquared(Y.LogicLocation(), At); });
		for (AEIUnit* F : List)
		{
			Friends.push_back(AiCandidate(F, Pool.Add(F)));
		}
	}
	// _current: an AI attack or cast under way.
	ei::aiopts::Current Cur;
	AEIUnit* CurT = nullptr;
	if (State == EState::Fighting && Target.IsValid() && Target->IsAlive())
	{
		CurT = Target.Get();
	}
	else if (State == EState::Casting && bAiCast && CastTarget.IsValid() && CastTarget->IsAlive())
	{
		CurT = CastTarget.Get();
		Cur.slot = TCHAR_TO_UTF8(*CastSpell);
	}
	if (CurT && !EIArenaHooks::Scope(U, CurT, true)) CurT = nullptr;
	if (CurT)
	{
		int32 Id = Pool.Find(CurT);
		Cur.target = AiCandidate(CurT, Id != INDEX_NONE ? Id : Pool.Add(CurT));
	}
	ei::aiopts::Caster Me;
	Me.pos = ToEIPos(EILogicAt(U));
	Me.hp = U->HP;
	Me.maxHp = U->Stats.MaxHP;
	Me.trialsBudget = EIArenaHooks::IsArena(U);
	Me.cannotCast = U->CannotCast();  // AUD-b8d7909
	if (Me.trialsBudget)
	{
		// ai.gd _trials_protection_needed: every opponent's weapon and spell damage types (AUD-7dde3af).
		Me.selfId = Pool.Find(U);
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (*It == U || !It->IsAlive() || !EIArenaHooks::Scope(U, *It, true) || !IsHostile(*It)) continue;
			for (int32 T = 3; T <= 5; ++T)
				if (It->Stats.DamageTypes.IsValidIndex(T) && It->Stats.DamageTypes[T] > 0.0f) Me.enemySchools |= uint8(1u << T);
			for (const ei::aiopts::Option& O : ei::aiopts::options(*D, InfoOf(*It)).a)
				for (int32 T = 3; T <= 5; ++T)
					if (O.type > 0 && O.v[size_t(T)] > 0) Me.enemySchools |= uint8(1u << T);
		}
	}
	auto Safe = [this, &Pool](const ei::aiopts::Option& O, const ei::aiopts::Candidate& C) { return AiAreaSafe(O, Pool[C.id]); };
	auto Accept = [this, &Pool, bFriendly](const ei::aiopts::Option& O, const ei::aiopts::Candidate& C)
	{
		const AEIUnit* T = Pool[C.id];
		if (bFriendly)
		{
			// _near_post: within 30 m of its post, else only from where it stands.
			if (!AiNearPost(O, T))
			{
				return false;
			}
		}
		return AiReach(O, T);
	};
	auto Ignore = [this, &Pool](const ei::aiopts::Candidate& C) { AiIgnore(Pool[C.id], 0x14); };
	auto Bonus = [U, &Pool](const ei::aiopts::Option& O, const ei::aiopts::Candidate& C) { return EIArenaHooks::TargetBonus(U, Pool[C.id], O.type, O.range); };
	const ei::aiopts::Choice Ch = ei::aiopts::choose(Os, Me, Foes, Friends, Cur, bFriendly, Safe, Accept, Ignore, Bonus);
	if (!Ch.valid)
	{
		return false;
	}
	AEIUnit* T = Pool[Ch.target];
	if (T == CurT && Ch.option.slot == Cur.slot)
	{
		return false;
	}
	if (Ch.option.slot.empty())
	{
		// The weapon: an attack on the target (the cast under way is dropped).
		++AiTargetSwitches;
		if (State == EState::Casting)
		{
			StopMovement();
			bAiCast = false;
			State = EState::Fighting;  // still in Aggression: no new aggression call
		}
		Fight(T);
		return true;
	}
	// ai.gd calm_tick: a calm cast leaves the calm state as it is, its look round included.
	const bool bKeepsLook = From == EAiFrom::Calm && (State == EState::Glancing || (State == EState::Walking && bLookRolled));
	const auto LookBefore = Glances;
	const double UntilBefore = GlanceUntil;
	const bool bThenFight = From == EAiFrom::Fight && State == EState::Fighting && FightIssuedTick != LogicTick();
	// CastTarget is the spell recipient, which can be an ally or self.
	// Keep the target and identity of the attack that entered this AI cast.
	TWeakObjectPtr<AEIUnit> PreviousAttack;
	if (From == EAiFrom::Fight && ActiveAttackOrder != 0)
	{
		if (State == EState::Fighting) PreviousAttack = Target;
		else if (State == EState::Casting && bAiCast && AiCastFrom == EAiFrom::Fight) PreviousAttack = AiCastAttackTarget;
	}
	const uint64 PreviousAttackOrder = ActiveAttackOrder;
	const int32 CastsBefore = CastOrders;
	OrderCast(UTF8_TO_TCHAR(Ch.option.slot.c_str()), T, EILogicAt(T));
	if (CastOrders == CastsBefore)
	{
		return false;
	}
	if (PreviousAttack.IsValid())
	{
		ActiveAttackOrder = PreviousAttackOrder;
		AiCastAttackTarget = PreviousAttack;
	}
	bCastThen = bThenFight;
	bCalmLookKept = bKeepsLook;
	if (bKeepsLook)
	{
		CalmLookKept = LookBefore;
		CalmLookUntil = UntilBefore;
	}
	CastRange = Ch.option.range * 100.0f;  // _act: the option's range (a type 16 unit's attack range)
	bAiCast = true;
	AiCastFrom = From;
	++AiCasts;
	AiCalmCasts += From == EAiFrom::Calm ? 1 : 0;
	AiFearCasts += From == EAiFrom::Fear ? 1 : 0;
	if (AiCastLog.Len() < 400)
	{
		AiCastLog += FString::Printf(TEXT("%s%d:%s@%s"), AiCastLog.IsEmpty() ? TEXT("") : TEXT(" "), LogicTick(), *CastSpell, *T->DisplayName);
	}
	return true;
}

void AEIUnitAI::AiCastDone(bool bNoPath)
{
	AEIUnit* U = Unit();
	bAiCast = false;
	AiChooseTick = -1;
	// _fail_order: an AI cast that found no way leaves its target out for 15 ticks.
	if (bNoPath && CastTarget.IsValid())
	{
		AiIgnore(CastTarget.Get(), 0xf);
	}
	State = EState::Idle;
	RetryIn = 0.0f;
	switch (AiCastFrom)
	{
	case EAiFrom::Fight:
		if (AEIUnit* E = Mots.fight ? NextEnemy() : nullptr)
		{
			// Back to Aggression, which chooses again on its next tick. With no attack to go back to
			// the unit had no order: think's choice runs in its tick.
			State = EState::Fighting;
			Target = E;
			if (!bCastThen)
			{
				FightIssuedTick = LogicTick();
			}
			RepathIn = 0.0f;
			U->bRunning = true;
		}
		break;
	case EAiFrom::Fear:
		State = EState::Fleeing;
		bFleeWalk = false;
		U->bRunning = true;
		break;
	case EAiFrom::Calm:
		if (bCalmLookKept)
		{
			Glances = CalmLookKept;
			GlanceUntil = CalmLookUntil;
			bCalmLookKept = false;
			bLookRolled = false;
			State = EState::Glancing;
		}
		else if (bPatrolWalk && !Route.IsEmpty())
		{
			RouteIndex = (RouteIndex + Route.Num() - 1) % Route.Num();  // the walk resumes to the same point
		}
		break;
	}
}

void AEIUnitAI::CalmCastLogic()
{
	// calm_tick: a calm unit (no suspicion under way) with protections or heals.
	const AEIUnit* U = Unit();
	if (!U || U->bPlayerUnit || !U->IsAlive() || bAiCast || LogicModel == 0
		|| (State != EState::Idle && State != EState::Walking && State != EState::Glancing)
		|| (Susp.has && Susp.active) || !HasAiSpells() || AiOpts.b.empty())
	{
		return;
	}
	AiChoose(EAiFrom::Calm);
}
