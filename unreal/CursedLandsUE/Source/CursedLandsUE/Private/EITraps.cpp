#include "EITraps.h"

#include "EIDaylightSubsystem.h"
#include "EIFormats_progression.h"
#include "EIGameData.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EngineUtils.h"
#include "EIMapActor.h"
#include <set>

#include <algorithm>

UEITrapSubsystem* UEITrapSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEITrapSubsystem>() : nullptr;
}

void UEITrapSubsystem::AddFromMob(const ei::Mob& Mob, const ei::Terrain& Terrain, const std::map<uint32_t, std::vector<int32_t>>* SourceDiplomacy)
{
	for (const ei::MobObject& O : Mob.objects)
	{
		if (O.kind != "MAGIC_TRAP" || std::any_of(Traps.begin(), Traps.end(), [&O](const FTrap& F) { return F.T.nid == O.nid; }))
		{
			continue;
		}
		FTrap& F = Traps.emplace_back();
		const auto Source = SourceDiplomacy ? SourceDiplomacy->find(O.nid) : std::map<uint32_t, std::vector<int32_t>>::const_iterator();
		F.T = ei::traps::fromMob(O, SourceDiplomacy && Source != SourceDiplomacy->end() ? Source->second : Mob.diplomacy);
		F.GroundZ = Terrain.heightAt(O.position.x, O.position.y);
	}
}

bool UEITrapSubsystem::SetActive(int64 Nid, bool bOn)
{
	++Activations;
	for (FTrap& F : Traps)
	{
		if (int64(F.T.nid) == Nid)
		{
			F.T.active = bOn;
			return true;
		}
	}
	return false;
}

bool UEITrapSubsystem::MoveTrap(int64 Nid, const FVector& Pos, float GroundZ)
{
	for (FTrap& F : Traps)
	{
		if (int64(F.T.nid) == Nid)
		{
			F.T.pos = {float(Pos.X), float(Pos.Y), float(Pos.Z)};
			F.GroundZ = GroundZ;
			return true;
		}
	}
	return false;
}

void UEITrapSubsystem::Save(TArray<FEISavedTrap>& Out) const
{
	// The seen list holds actor ids, which a load does not keep: it is saved by the units' script ids.
	TMap<int64, int64> ScriptIds;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->ScriptId != 0) ScriptIds.Add(int64(It->GetUniqueID()), It->ScriptId);
	}
	for (const FTrap& F : Traps)
	{
		FEISavedTrap& S = Out.AddDefaulted_GetRef();
		S.Nid = F.T.nid;
		S.bActive = F.T.active;
		S.Timer = F.T.timer;
		S.Mask = int32(F.T.mask);
		for (int64_t Id : F.T.seen)
		{
			if (const int64* Script = ScriptIds.Find(int64(Id))) S.Seen.Add(*Script);
		}
	}
}

int32 UEITrapSubsystem::Restore(const TArray<FEISavedTrap>& In)
{
	int32 Restored = 0;
	bRestored = true;  // a saved zone arms every non-unit object it has (ObjectActivity._arm)
	TMap<int64, int64> Actors;  // script id -> actor id
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->ScriptId != 0) Actors.Add(It->ScriptId, int64(It->GetUniqueID()));
	}
	for (const FEISavedTrap& S : In)
	{
		for (FTrap& F : Traps)
		{
			if (int64(F.T.nid) == S.Nid)
			{
				F.T.active = S.bActive;
				F.T.timer = S.Timer;
				if (S.bHasMask) F.T.mask = uint32(S.Mask);  // traps.gd: an older row retains the load mask
				F.T.seen.clear();
				for (int64 Script : S.Seen)
				{
					if (const int64* Actor = Actors.Find(Script)) F.T.seen.push_back(int64_t(*Actor));
				}
				++Restored;
			}
		}
	}
	return Restored;
}

bool UEITrapSubsystem::ActivityApplies() const
{
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
	return Day && ei::progression::activityApplies(Day->Zone.type);
}

void UEITrapSubsystem::WakePass()
{
	// object_activity.gd _arm: a loaded zone arms the traps it has once; one AddMob brings in later waits for a
	// player near its cell like any other (AUD-a7d34b6: the flag stayed on for the rest of the zone).
	const bool bArmAll = bRestored;
	bRestored = false;
	if (bArmAll || !ActivityApplies())
	{
		for (FTrap& F : Traps)
		{
			F.bAwake = true;
		}
		return;
	}
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (!It->bPlayerUnit || It->bAbsent)
		{
			continue;
		}
		// unit.gd pos: where the grid has the unit, not where it is drawn up to a tick behind (AUD-9d8bb51).
		const FVector L = EILogicAt(*It);
		const float R = ei::progression::wakeRadius(It->SightCm() / 100.0f * It->SightFactor(), It->LifeSense());
		for (FTrap& F : Traps)
		{
			F.bAwake = F.bAwake || ei::progression::wakesCell(float(L.X / 100.0), float(-L.Y / 100.0), R, F.T.pos.x, F.T.pos.y);
		}
	}
}

void UEITrapSubsystem::WakeAt(const FVector& At, float RadiusM)
{
	for (FTrap& F : Traps)
	{
		F.bAwake = F.bAwake || ei::progression::wakesCell(float(At.X / 100.0), float(-At.Y / 100.0), RadiusM, F.T.pos.x, F.T.pos.y);
	}
}

int32 UEITrapSubsystem::AwakeCount() const
{
	int32 N = 0;
	for (const FTrap& F : Traps)
	{
		N += F.bAwake ? 1 : 0;
	}
	return N;
}

void UEITrapSubsystem::TickAuthority(float DeltaTime)
{
	if (Traps.empty())
	{
		return;
	}
	Clock += DeltaTime;
	// world.gd steps the world one tick at a time and runs the trap phase after each step. The grid has already taken
	// this frame's steps (a unit's AI moves it in its own actor tick), so each pass of this frame reads where the units
	// stood after the step it belongs to: the last pass the last noted step, the one before it the step before, and so
	// on (Port audit AUD-d1fdee3: a unit that crossed a trap's circle between two steps of one frame was never seen).
	int32 Due = 0;
	for (float Left = Clock; Left >= ei::play::LogicTick; Left -= ei::play::LogicTick) ++Due;
	int64 LastStep = -1;
	if (Due > 1)
	{
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It) LastStep = FMath::Max(LastStep, It->LastNotedStep());
	}
	for (int32 Pass = 0; Clock >= ei::play::LogicTick; ++Pass)
	{
		Clock -= ei::play::LogicTick;
		++Ticks;
		WakePass();
		// AUD-ee34f88: only an awake trap looks for targets (MagicTraps.tick: trap_awake), so a pass with every trap
		// asleep gathers no units.
		if (AwakeCount() == 0)
		{
			continue;
		}
		++UnitListsBuilt;
		const int64 Step = LastStep - (Due - 1 - Pass);
		// World.units_near's rows: every unit still in the world, by its actor id.
		std::vector<ei::traps::UnitAt> Units;
		TArray<const AEIUnit*> Actors;
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			// A script-hidden unit stays a target: the original's HideObject (0xc2 in 0x4b6760) only sets bit 0x10000
			// at +8, and neither the cell collector 0x5c0bd0 nor the trap filter 0x52a920 reads it (AUD-fe51fd4).
			const FVector L = LastStep >= 0 ? It->LogicAtStep(Step) : EILogicAt(*It);
			Units.push_back({int64_t(It->GetUniqueID()), float(L.X / 100.0), float(-L.Y / 100.0), It->Side, !It->IsAlive()});
			Actors.Add(*It);
		}
		// traps.gd tick: world.objects.has(nid). A trap whose object a script removed (or a load restored as removed)
		// stays silent (Port audit AUD-8cbb717).
		std::set<int64> Removed;
		if (const AEIMapActor* Map = AEIMapActor::Find(this))
		{
			for (const ei::navheight::ObjectChange& Change : Map->QuerySceneChanges())
			{
				if (Change.removed) Removed.insert(Change.nid);
			}
		}
		for (FTrap& F : Traps)
		{
			if (!F.bAwake || Removed.count(int64(F.T.nid)))
			{
				continue;  // MagicTraps.tick: trap_awake
			}
			// _units_in reads u.dead for each trap: a unit an earlier trap just killed is not a target (Port audit
			// AUD-4c1936a: the second trap cast at the corpse and spent its cooldown).
			for (int32 I = 0; I < Actors.Num(); ++I)
			{
				Units[size_t(I)].dead = !IsValid(Actors[I]) || !Actors[I]->IsAlive();
			}
			const std::vector<int64_t> Ids = ei::traps::tick(F.T, Units);
			if (!Ids.empty())
			{
				if (TestFire) TestFire(F, Ids); else Fire(F, Ids);
			}
		}
	}
}

void UEITrapSubsystem::Fire(FTrap& F, const std::vector<int64_t>& Ids)
{
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
	if (!Spells)
	{
		return;
	}
	// _fire: from the trap at its height over the ground.
	const ei::traps::Trap& T = F.T;
	const FVector From(T.pos.x * 100.0, -T.pos.y * 100.0, (T.pos.z + F.GroundZ) * 100.0);
	const FString Spell = UTF8_TO_TCHAR(T.spell.c_str());
	auto Log = [this, &T, &Spell](const FString& To)
	{
		++Casts;
		if (CastLog.Num() < 12)
		{
			CastLog.Add(FString::Printf(TEXT("%u %s -> %s"), T.nid, *Spell, *To));
		}
	};
	// A spell that targets no unit goes to the fixed points when there are some.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::spells::Spell P = Data && Data->IsOpen() && Data->Game().db ? ei::spells::parse(*Data->Game().db, T.spell) : ei::spells::Spell();
	// 0x52ac20 skips a trap whose spell is missing: no cast counted, no timer restarted (AUD-af178f2).
	if (Data && Data->IsOpen() && Data->Game().db && !P.proto) return;
	const bool bUnitSpell = !P.proto || ei::Database::number(*P.proto, "target", 117.0) == 117.0;
	if (!bUnitSpell && !T.targets.empty())
	{
		for (const ei::Vec2& Pt : T.targets)
		{
			Log(FString::Printf(TEXT("(%.1f,%.1f)"), Pt.x, Pt.y));
			Spells->CastFrom(Spell, From, nullptr, FVector(Pt.x * 100.0, -Pt.y * 100.0, From.Z), true);
		}
	}
	else
	{
		const size_t First = T.once ? Ids.size() - 1 : 0;
		for (size_t K = First; K < Ids.size(); ++K)
		{
			AEIUnit* U = nullptr;
			for (TActorIterator<AEIUnit> It(GetWorld()); It && !U; ++It)
			{
				U = int64_t(It->GetUniqueID()) == Ids[K] ? *It : nullptr;
			}
			if (U)
			{
				Log(U->DisplayName);
				Spells->CastFrom(Spell, From, U, U->GetActorLocation(), true);
			}
		}
	}
	ei::traps::fired(F.T);
}

const ei::traps::Trap* UEITrapSubsystem::Find(int64 Nid) const
{
	for (const FTrap& F : Traps)
	{
		if (int64(F.T.nid) == Nid)
		{
			return &F.T;
		}
	}
	return nullptr;
}

TArray<FString> UEITrapSubsystem::Describe() const
{
	TArray<FString> Out;
	for (const FTrap& F : Traps)
	{
		const ei::traps::Trap& T = F.T;
		FString Places;
		for (const ei::Vec3& A : T.areas)
		{
			Places += FString::Printf(TEXT(" a%.1f,%.1f,%.1f"), A.x, A.y, A.z);
		}
		for (const ei::Vec2& P : T.targets)
		{
			Places += FString::Printf(TEXT(" t%.1f,%.1f"), P.x, P.y);
		}
		Out.Add(FString::Printf(TEXT("%u %s mask=%x areas=%d targets=%d interval=%d once=%d at=%.1f,%.1f,%.2f%s"), T.nid, UTF8_TO_TCHAR(T.spell.c_str()), T.mask,
			int32(T.areas.size()), int32(T.targets.size()), T.interval, T.once ? 1 : 0, T.pos.x, T.pos.y, T.pos.z, *Places));
	}
	return Out;
}
