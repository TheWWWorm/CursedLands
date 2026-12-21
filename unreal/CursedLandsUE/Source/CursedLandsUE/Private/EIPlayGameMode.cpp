#include "EIPlayGameMode.h"
#include "EILmp.h"
#include "EILmpHits.h"
#include "EIMods.h"
#include "EIPlayGameModeInternal.h"

DEFINE_LOG_CATEGORY(LogEIPlay);

FEIUnitSpawnTimes GUnitSpawnTimes;

// CampaignMap.zone: the map.txt record with this id (found false: none).
ei::daylight::Zone TravelZoneRecord(const UObject* Context, const FString& Id)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen() || !Data->Game().texts)
	{
		return ei::daylight::Zone();
	}
	const ei::GameData& Game = Data->Game();
	return ei::daylight::zoneById(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage), TCHAR_TO_UTF8(*Id));
}

// A trip's map (zone 6's frozen variant by the variable it carries) and mob: what the arrival loads, and what a co-op
// host announces to its guests before it travels (EICoopZoneAhead).
void ArrivalMapAndMob(const ei::daylight::Zone& Target, const UEISaveGame& Trip, FString& Map, FString& Mob)
{
	const float* Frozen = Trip.ScriptVars.Find(TEXT("z.gz6g.frozen"));
	Map = UTF8_TO_TCHAR(ei::daylight::zoneMap(Target, Frozen ? *Frozen : 0.0f).c_str());
	Mob = UTF8_TO_TCHAR(Target.mob.c_str());
}

AEIPlayGameMode::AEIPlayGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	DefaultPawnClass = AEICameraPawn::StaticClass();
	PlayerControllerClass = AEIPlayerController::StaticClass();
	HUDClass = AEIHUD::StaticClass();
	GameStateClass = AEIPlayGameState::StaticClass();
}

AEIUnit* AEIPlayGameMode::SpawnUnitIn(UWorld* World, const FEIUnitSpawn& S, bool bParty, bool* bOutFailed, bool bUnbuilt)
{
	double PartStart = FPlatformTime::Seconds();
	const auto Lap = [&PartStart](double& Into)
	{
		const double Now = FPlatformTime::Seconds();
		Into += (Now - PartStart) * 1000.0;
		PartStart = Now;
	};
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const FTransform Start(FRotator(0.0f, S.Yaw, 0.0f), S.Location + FVector(0, 0, 200.0f));
	AEIUnit* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Start, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!U)
	{
		return nullptr;
	}
	U->bPlayerUnit = bParty;
	U->Side = bParty ? 0 : S.Side;
	U->ScriptId = bParty ? 0 : S.Nid;
	U->ScriptPlacementZ = S.ScriptPlacementZ;
	U->MobName = S.Name;
	U->Prototype = S.Prototype;
	U->QuickItems = S.QuickItems;
	U->QuestItems = S.QuestItems;
	U->FinishSpawning(Start);
	Lap(GUnitSpawnTimes.ActorMs);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (Data)
	{
		// Players see the edition's name of the prototype, never the .mob script name.
		U->SetNameSource(Data->UnitTitle(S.Prototype), {ei::unitview::NameKind::PrototypeTitle, TCHAR_TO_UTF8(*S.Prototype)});
		if (bParty && U->DisplayName.IsEmpty())
		{
			U->SetNameSource(TEXT("Zak"), {ei::unitview::NameKind::Literal, "Zak"});  // CampaignState.hero_name fallback
		}
		const bool bImport = !bParty && S.ImportStats.Num() >= 42;
		U->ApplyStats(Data->UnitStats(S.Prototype, bParty, S.bHasWeapons ? &S.Weapons : nullptr, nullptr, nullptr, nullptr,
			bImport ? &S.ImportStats : nullptr));
		if (!bParty && ei::play::namedUnit(U->ScriptId, false))
		{
			// PAR-7eafe02: a named map unit is keyed (0x4613a0) and strikes at the keyed rate base (0x524560).
			U->Stats.Actions = ei::play::rateBase(true, U->Stats.Dex);
			U->bKeyedPools = ei::play::keyedPools(true, U->Stats.bNpcRow);  // CL-650, owner Q-178 (B)
			U->bKeyedArmour = U->Stats.bCharacter;  // PAR-021a3b8
		}
		else if (!bParty)
		{
			// PAR-3344b50: an unkeyed map unit is no character, so its Use/Steal value is its prototype's steal skills, also
			// where the prototype has an npcs row (session.gd steal_value tests the uid range first).
			U->Stats.StealValue = U->Stats.UnkeyedStealValue;
		}
		if (bImport)
		{
			// Combat.mob_import_pools: the record's current HP and stamina.
			float Hp = 0.0f, Mana = 0.0f;
			const std::vector<int32_t> Block(S.ImportStats.GetData(), S.ImportStats.GetData() + S.ImportStats.Num());
			ei::play::mobPools(Block, U->Stats.MaxHP, U->Stats.MaxMana, Hp, Mana);
			if (Hp < U->HP)
			{
				ei::play::bodyDamage(U->Body, U->HP - Hp);
				U->HP = ei::play::bodyHp(U->Body);
			}
			U->Mana = Mana;
			U->bMobImported = true;
			// CL-638: the record's spells, not the prototype's (477b00 releases them and adds the record's, 531820).
			if (S.bImportSpells)
			{
				U->Stats.ProtoSpells = S.ImportSpells;
				U->Stats.bHasSpells = !S.ImportSpells.IsEmpty();
			}
		}
		if (bParty)
		{
			// Combat.clear_natural_armor: the party's deployment zeroes the
			// prototype's natural armour ("Human Hero" absorbs 7 of every
			// type); only worn armour stops a deployed hero's damage.
			U->Stats.Armour.Init(0.0f, 7);
		}
	}
	Lap(GUnitSpawnTimes.StatsMs);
	// LDP-ff5c665: an unbuilt record keeps its actor, stats, id and AI rows for the script and the restore, which removes
	// it before the world begins play; its figure (most of a spawn's time) is never built.
	const bool bGeared = bUnbuilt || U->SetupGear(S);
	if (bUnbuilt)
	{
		U->SetActorTickEnabled(false);
		U->Figure->SetComponentTickEnabled(false);
	}
	Lap(GUnitSpawnTimes.GearMs);
	if (!bGeared)
	{
		UE_LOG(LogEIPlay, Warning, TEXT("EI spawn failed: %s (%s) template '%s' texture '%s'"), *S.Name, *S.Prototype, *S.Template, *S.Texture);
		if (bOutFailed)
		{
			*bOutFailed = true;
		}
		U->Destroy();
		return nullptr;
	}
	if (bParty)
	{
		U->RefreshLoad();  // the belt counts too
		U->InitTraining();
	}
	// Stand on the ground point.
	U->SetActorLocation(S.Location + FVector(0, 0, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0f), false, nullptr, ETeleportType::TeleportPhysics);
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		AI->SetGenericTeamId(U->GetGenericTeamId());
		AI->SetMoveClass(U->Figure->MoveClass());
		AI->Configure(bParty ? 0 : S.LogicModel, S.GuardRadius, bParty ? S.Location : S.Home, bParty ? nullptr : &S.Patrol);
		AI->SetMotivations(bParty ? 0 : S.LogicModel, S.Aggression, bParty);
		AI->Logics = bParty ? TArray<FEIUnitLogic>() : S.Logics;
		// A patrol walks beyond the 40 m of navmesh its invoker builds: widen
		// the invoker to the farthest route point, so every leg has a path.
		float Farthest = 0.0f;
		for (const FEIPatrolPoint& P : bParty ? TArray<FEIPatrolPoint>() : S.Patrol)
		{
			Farthest = FMath::Max(Farthest, float(FVector::Dist2D(P.Location, S.Location)));
		}
		if (Farthest + 1500.0f > 4000.0f && EINavQuery::BuildsRecast(World))
		{
			U->NavInvoker->SetGenerationRadii(Farthest + 1500.0f, Farthest + 3500.0f);
			U->NavInvoker->Deactivate();  // the radii are copied when the invoker registers
			U->NavInvoker->Activate(true);
		}
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(World))
	{
		Net->Register(U, bParty ? -1.0f : S.HelpRadius);
	}
	Lap(GUnitSpawnTimes.RestMs);
	return U;
}

AEIUnit* AEIPlayGameMode::SpawnUnit(const FEIUnitSpawn& S, bool bParty, bool bUnbuilt)
{
	bool bFailed = false;
	AEIUnit* U = SpawnUnitIn(GetWorld(), S, bParty, &bFailed, bUnbuilt);
	SpawnFailures += bFailed ? 1 : 0;
	if (U)
	{
		if (!bParty)
		{
			MotivationKinds.FindOrAdd(FString::Printf(TEXT("%d/%d"), S.LogicModel, S.Aggression))++;
		}
		Units.Add(U);
	}
	return U;
}

void AEIPlayGameMode::SpawnMapUnits(const UEISaveGame* Save)
{
	UnbuiltUnits.Reset();
	for (int32 I = 0; I < Map->UnitSpawns.Num(); ++I)
	{
		// LDP-ff5c665: RestoreSnapshot removes the records the save marks absent (looted, removed by a script) right after
		// the spawn; they are spawned unbuilt. A Godot save's untouched row stays as the map has it.
		const FEISavedUnit* Row = Save && Save->Units.IsValidIndex(I) ? &Save->Units[I] : nullptr;
		const bool bUnbuilt = Row && !Row->bPresent && !Row->bImportUntouched;
		if (Map->UnitSpawns[I].bRetired) continue;  // CL-730: a retired side quest's record keeps its row, no actor
		if (AEIUnit* U = SpawnUnit(Map->UnitSpawns[I], false, bUnbuilt))
		{
			U->SpawnIndex = I;
			if (bUnbuilt)
			{
				UnbuiltUnits.Add(U);
				++RestoredUnbuilt;
			}
		}
	}
}

void AEIPlayGameMode::BuildUnbuiltSurvivors()
{
	for (const TWeakObjectPtr<AEIUnit>& Weak : UnbuiltUnits)
	{
		AEIUnit* U = Weak.Get();
		if (!IsValid(U) || U->IsActorBeingDestroyed() || !Map || !Map->UnitSpawns.IsValidIndex(U->SpawnIndex)) continue;
		const FEIUnitSpawn& S = Map->UnitSpawns[U->SpawnIndex];
		++UnbuiltSurvivors;
		if (!U->SetupGear(S))
		{
			UE_LOG(LogEIPlay, Warning, TEXT("EI spawn failed late: %s (%s)"), *S.Name, *S.Prototype);
			Units.Remove(U);
			if (AController* Ctl = U->GetController()) Ctl->Destroy();
			U->Destroy();
			continue;
		}
		U->SetActorLocation(S.Location + FVector(0, 0, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0f), false,
			nullptr, ETeleportType::TeleportPhysics);
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController())) AI->SetMoveClass(U->Figure->MoveClass());
		U->SetActorTickEnabled(true);
		U->Figure->SetComponentTickEnabled(true);
	}
	UnbuiltUnits.Reset();
}

// Session._set_merc_control changes the same actor's membership and keeps its pending script commands: a hire, a
// dismissal or a roster removal ends the AI's own pursuit but not a story walk or wait under way (AUD-a7751d5).
static void EIStopUnlessScripted(const UObject* Context, AEIUnit* U, AEIUnitAI* AI)
{
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Context);
	if (!(Script && Script->IsScriptBusy(U))) AI->ScriptStop();
}

bool AEIPlayGameMode::AddPartyRecord(const FString& Ref, const FString& Prototype)
{
	const ei::training::PartyRef R = ei::training::partyRef(TCHAR_TO_UTF8(*Ref));
	if (R.unit.empty())
	{
		++PartyRefsRefused;
		return false;
	}
	// _party_roster(_bag_name(party)): the current party's waiting records (or,
	// after SetCurrentParty, its records), else the named party's (an unknown
	// name: the main party's).
	const FString Target = ResolveParty(UTF8_TO_TCHAR(R.party.c_str()));
	FEISavedParty* Stored = Target == CurrentParty ? nullptr : FindStored(Target);
	if (Target != CurrentParty && !Stored)
	{
		Stored = &StoredParties.AddDefaulted_GetRef();
		Stored->Name = Target;
	}
	TArray<FEISavedUnit>& Into = Stored ? Stored->Members : bPartySwapped ? SwappedRecords : PendingRecords;
	FEISavedUnit& P = Into.AddDefaulted_GetRef();
	P.bPresent = false;  // no state yet: hp -1, the npcs row's training
	P.bRoster = true;
	P.bPending = true;
	P.Prototype = Prototype;
	P.MobName = UTF8_TO_TCHAR(R.unit.c_str());
	if (P.MobName.Equals(TEXT("Hero"), ESearchCase::IgnoreCase)) EIUnitView::SetCampaignHeroName(P, this);
	++RosterAdded;
	return true;
}

bool AEIPlayGameMode::RemoveFromParty(const FString& Ref)
{
	const ei::training::PartyRef R = ei::training::partyRef(TCHAR_TO_UTF8(*Ref));
	const FString Target = ResolveParty(UTF8_TO_TCHAR(R.party.c_str()));
	if (Target != CurrentParty || bPartySwapped)
	{
		// remove_party_unit on a party not in play: its record goes.
		AEIUnit* U = nullptr;
		FEISavedUnit* Record = nullptr;
		FEISavedParty* Stored = FindStored(Target);
		TArray<FEISavedUnit>& From = Stored ? Stored->Members : SwappedRecords;
		if (!FindMember(Ref, U, Record) || !Record || From.RemoveAll([Record](const FEISavedUnit& X) { return &X == Record; }) == 0)
		{
			++PartyRefsRefused;
			return false;
		}
		++RosterRemoved;
		return true;
	}
	const FString Name = UTF8_TO_TCHAR(R.unit.c_str());
	// A hired mercenary: its record goes, apartyn<N> = 0 (it stays an NPC here).
	for (AEIUnit* U : Party)
	{
		if (U && U->MercNumber >= 0 && Name.Equals(UTF8_TO_TCHAR(ei::training::mercName(U->MercNumber).c_str()), ESearchCase::IgnoreCase))
		{
			UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
			if (Script)
			{
				// merc_changed(..., script_removal): it stays where it stands.
				TGuardValue<bool> ScriptRemoval(bScriptMercRemoval, true);
				Script->SetVar(ei::training::mercName(U->MercNumber).replace(0, 4, "apartyn"), 0.0f);
			}
			++RosterRemoved;
			return true;
		}
	}
	if (PendingRecords.RemoveAll([&Name](const FEISavedUnit& P) { return P.MobName.Equals(Name, ESearchCase::IgnoreCase); }) > 0)
	{
		++RosterRemoved;
		return true;
	}
	for (AEIUnit* U : Party)
	{
		if (U && U->bRosterUnit && U->MobName.Equals(Name, ESearchCase::IgnoreCase))
		{
			// remove_named_party_unit: a detached NPC where it stands.
			U->bRosterUnit = false;
			U->bDetachedNpc = U->SpawnIndex < 0;
			U->LeaveAsHero();
			U->SetSide(0);
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
			{
				EIStopUnlessScripted(this, U, AI);
				AI->Configure(0, -1.0f, U->GetActorLocation(), nullptr);
				AI->SetMotivations(0, 0, false);
			}
			if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
			{
				Net->LeaveParty(U, -1.0f);
			}
			Party.Remove(U);
			if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
			{
				Script->RemovePartyMember(U);
			}
			if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
			{
				PC->RemoveMember(U);
			}
			++RosterRemoved;
			return true;
		}
	}
	return false;
}

bool AEIPlayGameMode::StoryCompanion(int32 N) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this);
	return N == 2 && Data && Data->IsOpen() && Data->Game().officialAstral && !(Lmp && Lmp->Active());
}

bool AEIPlayGameMode::HireMerc(int32 N, int64 ByPlayer)
{
	// merc_changed hires only while no recruited record holds the companion (state.mercs): a party member or a
	// record waiting to travel; before, a village NPC of the same name was hired beside the one already held
	// (Port audit AUD-4f0cc02).
	if (HasWaitingMerc(N) || PartyMerc(N))
	{
		return false;
	}
	const auto Finish = [this, N](bool bHired)
	{
		// A travelling mercenary restores its dismissed record after HireUnit.
		if (bHired) EIMods::CompanionExperience(this, "hire", N);
		return bHired;
	};
	const FString Name = UTF8_TO_TCHAR(ei::training::mercName(N).c_str());
	for (AEIUnit* U : Units)
	{
		// Its NPC here, also one a script has taken under control (no hero record yet): hired in place, not
		// spawned again from the map record (AUD-a690306).
		if (U && U->MercNumber < 0 && (!U->bPlayerUnit || U->bScriptControlled) && !U->bPet && U->MobName.Equals(Name, ESearchCase::IgnoreCase))
		{
			return Finish(HireUnit(U, N, ByPlayer));
		}
	}
	// Else the companion comes from its map record.
	return Finish(HireAbsentMerc(N, ByPlayer));
}

bool AEIPlayGameMode::HireUnit(AEIUnit* U, int32 N, int64 ByPlayer)
{
	if (!U || U->MercNumber >= 0 || (U->bPlayerUnit && !U->bScriptControlled))
	{
		return false;
	}
	// A script's temporary control ends: the unit is a roster member now (session.gd _set_merc_control, in place).
	if (U->bScriptControlled)
	{
		if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->ReleaseScriptControl(*U);
		U->bScriptControlled = false;
		U->bPlayerUnit = false;
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this)) Script->RemoveControlled(U);
	}
	U->MercNumber = N;
	U->VillageSide = U->Side;
	// make_merc: the companion's record is the one it was dismissed with, else npc_character's: the npcs row's
	// training and the kit the NPC stands in. A unit hired in this level before has both on itself already.
	const FEISavedUnit* Kept = DismissedMercs.FindByPredicate([N](const FEISavedUnit& P) { return P.Merc == N; });
	const bool bFromRecord = Kept && !U->bHiredHere;
	FEISavedUnit Record = bFromRecord ? *Kept : FEISavedUnit();
	if (!Kept && !U->bHiredHere)
	{
		U->TakeSpawnKit();
	}
	U->bHiredHere = true;
	DismissedMercs.RemoveAll([N](const FEISavedUnit& P) { return P.Merc == N; });  // make_merc
	U->JoinAsHero();
	U->SetSide(0);
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		EIStopUnlessScripted(this, U, AI);
		AI->Logics.Reset();
		AI->Configure(0, -1.0f, U->GetActorLocation(), nullptr);
		AI->SetMotivations(0, 0, true);
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->JoinParty(U);
	}
	Party.AddUnique(U);
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->AddPartyMember(U);
	}
	// session.gd merc_changed(i, true, player): the companion is the hirer's (LiA's Kel the host's).
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	if (const int64 Hirer = ei::training::followerOwner(StoryCompanion(N), ByPlayer); Session && Hirer > 0)
	{
		Session->AssignFollower(*U, Hirer);
	}
	else if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		PC->AddMember(U);
	}
	if (bFromRecord)
	{
		// The map's NPC again (the zone was left and entered, or loaded): as it was dismissed, standing here.
		Record.Location = U->GetActorLocation();
		Record.Yaw = U->GetActorRotation().Yaw;
		Record.bDismissedMerc = false;
		U->RestoreState(Record);
	}
	++MercsHired;
	return true;
}

bool AEIPlayGameMode::DismissMerc(int32 N, bool bLeaveNpc)
{
	AEIUnit* U = nullptr;
	for (AEIUnit* P : Party)
	{
		U = P && P->MercNumber == N ? P : U;
	}
	if (!U)
	{
		return false;
	}
	KeepDismissedMerc(U, N);
	// session.gd merc_changed: the NPC stays in its home zone, or as a detached
	// NPC where a script removed it; otherwise the unit leaves the world.
	const int32 HomeIndex = MercHomeIndex(N);
	const bool bHome = HomeIndex != INDEX_NONE;
	const bool bStays = bLeaveNpc && (bHome || bScriptMercRemoval);
	U->bDetachedNpc = bStays && !bHome;
    // Keep the actual mercenary role before LeaveAsHero clears it; a later
    // ordinary rehire may reclaim this same named tomb, never another actor.
    if(!bStays)if(auto* Script=UEIScriptSubsystem::Get(this))Script->OnUnitRemoved(U);
	// _set_merc_control(false): its village side and mode (the map record's logics).
	U->LeaveAsHero();
	U->SetSide(U->VillageSide);
	U->MercNumber = -1;
	// A returning party member replaced the village actor on arrival. Its
	// deployment record has no village AI. Reclaim the vacant map slot for
	// saves and restore the local behaviour without replacing the worn gear.
	if (bStays && bHome && U->SpawnIndex == INDEX_NONE &&
		!Units.ContainsByPredicate([HomeIndex](const AEIUnit* Other) { return Other && Other->SpawnIndex == HomeIndex; }))
	{
		U->SpawnIndex = HomeIndex;
	}
	const FEIUnitSpawn& S = bHome && U->SpawnIndex == HomeIndex ? Map->UnitSpawns[HomeIndex] : U->SpawnRecord;
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		EIStopUnlessScripted(this, U, AI);
		AI->Logics = S.Logics;
		AI->Configure(S.LogicModel, S.GuardRadius, S.Home, &S.Patrol);
		AI->SetMotivations(S.LogicModel, S.Aggression, false);
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->LeaveParty(U, S.HelpRadius);
	}
	Party.Remove(U);
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->RemovePartyMember(U);
	}
	if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		PC->RemoveMember(U);
	}
	++MercsDismissed;
	if (!bStays)
	{
		TakeOutOfWorld(U);
		++MercsDismissedAway;
	}
	return true;
}

int32 AEIPlayGameMode::MercHomeIndex(int32 N) const
{
	const FString Name = UTF8_TO_TCHAR(ei::training::mercName(N).c_str());
	return Map ? Map->UnitSpawns.IndexOfByPredicate([&Name](const FEIUnitSpawn& S) {
		return S.Name.Equals(Name, ESearchCase::IgnoreCase);
	}) : INDEX_NONE;
}

bool AEIPlayGameMode::TakeUnderControl(AEIUnit* U, int64 ByPlayer)
{
	if (!U || (U->bPlayerUnit && !U->bScriptControlled)) return false;
	auto* Session = UEICoopSessionSubsystem::Get(this);
	if (ByPlayer > 0 && (!Session || !Session->OwnerPresent(ByPlayer))) return false;
	if (U->bScriptControlled)
	{
		// Transfer an existing escort without reconfiguring its AI or
		// touching its orders, side or membership in the script group.
		if (ByPlayer < 0 || !Session || EILmp::HumanPlayerOf(*U) == ByPlayer) return false;
		Session->ReleaseScriptControl(*U);
	}
	else
	{
		U->bPlayerUnit = true;
		U->bScriptControlled = true;
		U->SetSide(0);
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			AI->ScriptStop();
			AI->Logics.Reset();
			AI->Configure(0, -1.0f, U->GetActorLocation(), nullptr);
			AI->SetMotivations(0, 0, true);
		}
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->JoinParty(U);
		}
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
		{
			Script->AddControlled(U);
		}
		++UnitsTakenUnderControl;
	}
	if (ByPlayer > 0)
	{
		Session->AssignFollower(*U, ByPlayer);
	}
	else if (!Session || Session->FollowerCommanderOf(U) <= 0)
	{
		if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
			PC->AddMember(U);
	}
	return true;
}

bool AEIPlayGameMode::ReleaseFromControl(AEIUnit* U)
{
	if (!U || !U->bScriptControlled)
	{
		return false;
	}
	if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->ReleaseScriptControl(*U);
	U->bScriptControlled = false;
	U->bPlayerUnit = false;
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		EIStopUnlessScripted(this, U, AI);
		AI->Configure(0, -1.0f, U->GetActorLocation(), nullptr);
		AI->SetMotivations(0, 0, false);
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->LeaveParty(U, -1.0f);
	}
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->RemoveControlled(U);
	}
	if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		PC->RemoveMember(U);
	}
	return true;
}

bool AEIPlayGameMode::AddMob(const FString& File, ei::Mob& Out, TArray<AEIUnit*>& NewUnits, EEIMobLoad LoadMode)
{
	const int32 First = Map ? EIWorldPresentation::AddMob(*Map, File, Out, LoadMode) : INDEX_NONE;  // with the torch fire
	if (First == INDEX_NONE)
	{
		return false;
	}
	// PAR-b7f5d71: the added mob's ground flames are campfires too (the original's loader runs for every mob).
	if (auto* Spells = GetWorld()->GetSubsystem<UEISpellSubsystem>()) Spells->LightMapCampfires(*Map, Out);
	for (int32 I = First; I < Map->UnitSpawns.Num(); ++I)
	{
		if (Map->UnitSpawns[I].bRetired) continue;  // CL-730
		if (AEIUnit* U = SpawnUnit(Map->UnitSpawns[I], false))
		{
			U->SpawnIndex = I;
			NewUnits.Add(U);
		}
	}
	// quest_lights.gd rescans on the units' revision: the added carriers light up (CL-175).
	if (AEIQuestLights* Lights = AEIQuestLights::Find(this)) Lights->Refresh();
	return true;
}

bool AEIPlayGameMode::GodModeOn(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode && Mode->GodMode != 0;
}

uint8 AEIPlayGameMode::GodModeLevelFor(const AEIUnit& Unit)
{
	if (!Unit.bPlayerUnit) return 0;
	if (const auto* Session = UEICoopSessionSubsystem::Get(&Unit))
	{
		const int64 Player = Session->PartyOwnerOf(&Unit);
		if (Player > 0) return Session->GuestGodMode(Player);
	}
	const auto* Mode = Unit.GetWorld() ? Unit.GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode ? uint8(Mode->GodMode) : 0;
}

bool AEIPlayGameMode::GodModeFor(const AEIUnit& Unit)
{
	return GodModeLevelFor(Unit) != 0;
}

// EI-Rebuild CreateUnits with a null player. The party record supplies
// equipment and player motivation, but the actor has no seat or roster slot.
AEIUnit* AEIPlayGameMode::SpawnScriptUnit(const FEIUnitSpawn& Record)
{
	const auto* Db = UEIGameDataSubsystem::Db(this);
	if (!Db) return nullptr;
	const auto Prototype = ei::play::unitStats(*Db, TCHAR_TO_UTF8(*Record.Prototype));
	if (!Prototype.found || Prototype.figure.empty()) return nullptr;
	FEIUnitSpawn Spawn = Record;
	if (Spawn.Template.IsEmpty())
	{
		Spawn.Template = UTF8_TO_TCHAR(Prototype.figure.c_str());
		Spawn.Complexion = FVector(Prototype.complexion.x, Prototype.complexion.y, Prototype.complexion.z);
	}
	Spawn.bHasWeapons = true;
	for (const auto& Weapon : {Prototype.weapon, Prototype.secondWeapon})
		if (!Weapon.empty() && ei::lower(Weapon) != "none") Spawn.Weapons.Add(UTF8_TO_TCHAR(Weapon.c_str()));
	AEIUnit* U = SpawnUnit(Spawn, false);
	if (U)
	{
		U->bDetachedNpc = U->bLuaServerUnit = true;
		U->Stats.Armour.Init(0.f, 7);
		U->TakeSpawnKit();
		U->RefreshLoad();
		if (auto* AI = Cast<AEIUnitAI>(U->GetController())) AI->SetMotivations(0, 0, true);
	}
	return U;
}

void AEIPlayGameMode::RemoveUnit(AEIUnit* U)
{
	if (!U)
	{
		return;
	}
	Units.Remove(U);
	Party.Remove(U);
	if (const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		RemovedStrikes += AI->Strikes;
		RemovedHits += AI->Hits;
		RemovedFrameTimed += AI->ImpactsFromFrame;
		RemovedShots += AI->Shots;
		RemovedWornAbsorbed += AI->WornAbsorbed;
	}
	if (AController* C = U->GetController())
	{
		C->Destroy();
	}
	U->Destroy();
}

TSharedRef<FJsonObject> AEIPlayGameMode::CaptureWalkTimestamp() const
{
	const uint64 CounterBegin = FPlatformTime::Cycles64();
	const FDateTime Utc = FDateTime::UtcNow();
	const uint64 CounterEnd = FPlatformTime::Cycles64();
	const TSharedRef<FJsonObject> Stamp = MakeShared<FJsonObject>();
	Stamp->SetStringField(TEXT("counter_begin_ticks"), LexToString(CounterBegin));
	Stamp->SetStringField(TEXT("counter_end_ticks"), LexToString(CounterEnd));
	Stamp->SetNumberField(TEXT("counter_frequency_hz"), 1.0 / FPlatformTime::GetSecondsPerCycle64());
	Stamp->SetStringField(TEXT("utc_ticks_100ns"), LexToString(Utc.GetTicks()));
	Stamp->SetStringField(TEXT("utc_iso8601"), Utc.ToIso8601());
	Stamp->SetNumberField(TEXT("utc_unix_s"), double(Utc.ToUnixTimestamp()) + double(Utc.GetMillisecond()) / 1000.0);
	Stamp->SetNumberField(TEXT("world_s"), GetWorld() ? double(GetWorld()->GetTimeSeconds()) : -1.0);
	Stamp->SetNumberField(TEXT("game_mode_elapsed_s"), double(Elapsed));
	Stamp->SetStringField(TEXT("game_frame"), LexToString(GFrameCounter));
	return Stamp;
}

void AEIPlayGameMode::RecordWalkVariable(const std::string& Key, float Value)
{
	if (!bWalkTimestamps || !WalkDispatchBegin.IsValid()) return;
	const auto Sample = ei::walk_timestamps::sampleKey(Key);
	if (Sample.index < 0) return;
	if (WalkTimestampSamples.Num() >= 128) { bWalkTimestampOverflow = true; return; }
	const TSharedRef<FJsonObject> Stamp = CaptureWalkTimestamp();
	Stamp->SetNumberField(TEXT("sequence"), WalkTimestampSamples.Num());
	Stamp->SetNumberField(TEXT("sample_index"), Sample.index);
	Stamp->SetStringField(TEXT("axis"), Sample.axis == 'x' ? TEXT("x") : TEXT("y"));
	Stamp->SetStringField(TEXT("key"), UTF8_TO_TCHAR(Key.c_str()));
	Stamp->SetNumberField(TEXT("value"), Value);
	WalkTimestampSamples.Add(MakeShared<FJsonValueObject>(Stamp));
}

void AEIPlayGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// Viewport widgets survive map travel. Retire the old world's defeat backdrop.
	if (GameOverBox.IsValid())
	{
		if (UGameViewportClient* Viewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr)
		{
			Viewport->RemoveViewportWidgetContent(GameOverBox.ToSharedRef());
		}
		GameOverBox.Reset();
	}
	// A level change keeps viewport widgets; a notice must not outlive its texture.
	if (DeathNotice.IsValid())
	{
		DeathNotice->Close();
		if (UGameViewportClient* NoticeViewport = GetWorld() ? GetWorld()->GetGameViewport() : nullptr) NoticeViewport->RemoveViewportWidgetContent(DeathNotice.ToSharedRef());
		DeathNotice.Reset();
	}
	// The menus too: a screen still up holds its signpost's material, and with it this level, through the collection.
	if (SaveLoad.IsValid())
	{
		SaveLoad->OnClosed = nullptr;
		SaveLoad->Close();
	}
	if (EscMenu.IsValid() && EscMenu->IsUp())
	{
		EscMenu->Close();
	}
	if (UEIScriptSubsystem* Script = WalkTimestampScript.Get()) Script->RemoveVariableAssignmentObserver(WalkTimestampObserver);
	WalkTimestampObserver.Reset();
	WalkTimestampScript.Reset();
	Super::EndPlay(EndPlayReason);
}

bool AEIPlayGameMode::RestoreSavedCampaignScript(UEIScriptSubsystem& Script, const FString& LoadSlot)
{
	Script.RestoreVars(LoadedSave->ScriptVars, LoadedSave->CompletedJournalQuests);
	Script.LastQuest = LoadedSave->LastQuest;  // AUD-6e3ed6f: RestoreVars writes the vars without OnVarChanged
	if (!FParse::Param(FCommandLine::Get(), TEXT("EINoScriptRestore")))
	{
		// Scenery replay stays before unit placement. Story order owners and
		// targets are resolved only after the saved identities and life state.
		Script.RestoreThreads(*LoadedSave, true);
	}
	return CheckSavedCampaignScriptRestore(Script, LoadSlot);
}

bool AEIPlayGameMode::CheckSavedCampaignScriptRestore(const UEIScriptSubsystem& Script, const FString& LoadSlot)
{
	if (!Script.SceneRestoreFailed()) return true;

	// A zone without its saved scenery cannot safely resume or start its WorldScript.
	bStartupRejected = true;
	UE_LOG(LogEIPlay, Warning, TEXT("EI %s %s: the saved script state could not be restored"),
		bArrival ? TEXT("revisit") : TEXT("save"), bArrival ? *CurrentZone : *LoadSlot);
	OnCampaignStartupRejected(TEXT("saved campaign scenery restore failed"));
	UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EISaveUnreadable=1"));
	return false;
}

void AEIPlayGameMode::TickDialKeys()
{
	static const FKey Keys[7] = {EKeys::SpaceBar, EKeys::Subtract, EKeys::SpaceBar, EKeys::Subtract, EKeys::Add, EKeys::Tab, EKeys::Tab};
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	const int32 Key = DialKeyFrame / 3;
	if (!PC || Key >= 7)
	{
		return;
	}
	// Through Slate, as a key press travels: a focused screen (the zone
	// objectives that Tab opens in a game zone) takes it first, else the
	// viewport hands it to the controller's input. (Injected straight into the
	// controller, the second Tab never reached the open objectives screen and
	// the paused run never ended.)
	const FKeyEvent Event(Keys[Key], FModifierKeysState(), 0, false, 0, 0);
	switch (DialKeyFrame++ % 3)
	{
	case 0:
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ProcessKeyDownEvent(Event);
		}
		else
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(Keys[Key], IE_Pressed, 1.0f));
		}
		break;
	case 1:
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().ProcessKeyUpEvent(Event);
		}
		else
		{
			PC->InputKey(FInputKeyEventArgs::CreateSimulated(Keys[Key], IE_Released, 0.0f));
		}
		break;
	default:
	{
		// key:paused,speed,journal,objectives
		const AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD());
		DialKeyLog.Add(FString::Printf(TEXT("%s:%d,%d,%d,%d"), *Keys[Key].GetFName().ToString(), PC->IsPaused() ? 1 : 0, PC->GameSpeed,
			Hud && Hud->IsJournalOpen() ? 1 : 0, IsObjectivesOpen() ? 1 : 0));
		break;
	}
	}
}

void AEIPlayGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bStartupRejected) return;
	// GH-311, GH-364: the authority resolves player/story lookalikes for both kinds of multiplayer.
	if (PlainFacesLeft -= DeltaSeconds; PlainFacesLeft <= 0.0f)
	{
		PlainFacesLeft = 0.5f;
		if (EILmp::Active(this) || EICoopSessionIdentity::MenuSession())
			PlainFacesChanged += EILmp::PlainStoryFaces(GetWorld());
	}
	EIBaseVillageStory::Tick(*this, DeltaSeconds);  // opt-in observer; normal gameplay keeps ticking
	EICampaignDriver::Tick(*this, DeltaSeconds);  // opt-in campaign route
	EICheckpointRunner::Tick(*this, DeltaSeconds);  // opt-in replay of an original-game checkpoint
	EIGameplayCheck::Tick(*this, DeltaSeconds);  // opt-in scenario and passive recording
	PortExtrasTick(DeltaSeconds);
	RestorePausedClock();
	EIApplySavedExit(*this);
	if (CatacombMotionTick(DeltaSeconds)) return;
	if (SceneryContinuityTick(DeltaSeconds)) return;
	if (CampaignAISmoke(DeltaSeconds)) return;
	if (bDialSmoke && DialSmokeStep >= 3 && (GetWorld()->IsPaused() || Elapsed >= PlaySeconds * 0.6f))
	{
		TickDialKeys();
	}
	DeathNoticeTick();
	// AUD-64bdae2: a seamless travel carries this mode into the transition world, where its party's units are gone
	// (null entries); the play-log smokes read Party[0] and the zone's actors, so they wait for the arrival.
	const bool bSmokes = !PlayLog.IsEmpty() && !GetWorld()->IsInSeamlessTravel();
	if (bSmokes)
	{
		EscSmoke();  // runs under the paused Esc menu too
		TravelMapSmoke();  // and under the travel map
	}
	GameOverTick(DeltaSeconds);
	EndOfGameTick();
	if (GetWorld()->IsPaused())
	{
		return;
	}
	// Session._recharge_items: the bag, while the party has a hero (its belts: AEIUnit).
	if (AEIPlayGameState* BagState = !Party.IsEmpty() ? GetGameState<AEIPlayGameState>() : nullptr)
	{
		BagState->RechargeBag(DeltaSeconds);
	}
	// The zone autosave, 10 frames in (Session._enter_zone). A zone change
	// waits for the movie the script played before it (the original's modal loop).
	const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	// A film the host finished waits for the guests still watching it (bHeld, AUD-21db16f).
	if (!PendingTravelTo.IsEmpty() && !(Movie && (Movie->IsPlaying() || Movie->IsHeld())))
	{
		TravelNow();
	}
	if (ei::play::autosaveDue(++PlayFrames, LoadedSave.Get() != nullptr && !bArrival, bAutosave) && Map)
	{
		const UEIScriptSubsystem* AutoScript = UEIScriptSubsystem::Get(this);
		bAutosaveBeforeVm = !AutoScript || !AutoScript->HasStarted();
		SaveToSlot(UEISaveGame::AutoSlot);
	}
	// The deploy's five main-script steps, the party standing (game.exe 0x590700 param_3 = 1, from the message-9
	// deploy that follows every zone entry, load and new game; CL-610), once per zone and after its entry autosave,
	// so loading that autosave replays them as the arrival did (Session._enter_zone: the autosave holds the zone
	// before any script step).
	if (PlayFrames >= ei::play::AutosaveFrame)
	{
		if (UEIScriptSubsystem* DeployScript = UEIScriptSubsystem::Get(this); DeployScript && DeployScript->DeployStepsRun == 0)
		{
			DeployScript->RunDeploySteps();
		}
	}
	if (bSmokes)
	{
		TravelSmoke();
		AutosaveLoadSmoke();
		ControlSmoke();
		PartySmoke();
		PanelSmoke();
		FarewellSmoke();
		TameSmoke();
		EndingSmoke();
		MovieSmoke();
		ReviveSmoke();
		DeathNoticeSmoke();
		CameraSaveSmoke();
		SmokeTick(DeltaSeconds);
	}
}

bool AEIPlayGameMode::IsEndOfGameUp() const
{
	return EndOfGameBox.IsValid() && EndOfGameBox->IsUp();
}

void AEIPlayGameMode::ShowEndOfGame()
{
	// _show_end_of_game through the seats' one presenter (CL-372); the host's own world pauses under it (box, 1, 1).
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	auto Freeze = [this]
	{
		bEndOfGameTickWhenPaused = PrimaryActorTick.bTickEvenWhenPaused;
		bEndOfGamePausedBefore = GetWorld()->IsPaused();
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->SetPause(true);
		}
		SetTickableWhenPaused(true);
	};
	auto Thaw = [Self]
	{
		if (Self.IsValid())
		{
			Self->CloseEndOfGame();
		}
	};
	if (!EIDeathNotices::ShowEndOfGame(*this, EndOfGameBox, IsEscMenuOpen(), bGameOver, Freeze, Thaw, &EndOfGameTitle, &EndOfGameText))
	{
		return;
	}
	++EndOfGames;
	EndOfGameUpFor = 0.0;
}

void AEIPlayGameMode::CloseEndOfGame()
{
	++EndOfGameClosed;
	SetTickableWhenPaused(bEndOfGameTickWhenPaused);
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetPause(bEndOfGamePausedBefore);
	}
}

void AEIPlayGameMode::EndOfGameTick()
{
	// A smoke run's timeline goes on: the check after a second under the box.
	if (!PlayLog.IsEmpty() && IsEndOfGameUp() && (EndOfGameUpFor += FApp::GetDeltaTime()) > 1.0)
	{
		EndOfGameBox->Answer(true);
	}
}

AEIUnit* AEIPlayGameMode::MainHero(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	return Mode && !Mode->Party.IsEmpty() ? Mode->Party[0].Get() : nullptr;
}
