// A hired companion's farewell (topic n10), the remake option merc_travel
// (vm.gd _keep_travelling_merc, session.gd _deploy_parties / _spawn_merc) and
// hiring a companion whose unit is not in the zone (session.gd merc_changed,
// _find_merc_record), on AEIPlayGameMode.
#include "Dom/JsonObject.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIScript.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIFormats_training.h"
#include "NavigationSystem.h"

AEIUnit* AEIPlayGameMode::PartyMerc(int32 N) const
{
	for (AEIUnit* U : Party)
	{
		if (U && U->MercNumber == N)
		{
			return U;
		}
	}
	return nullptr;
}

bool AEIPlayGameMode::HasWaitingMerc(int32 N) const
{
	return WaitingMercs.ContainsByPredicate([N](const FEISavedUnit& P) { return P.Merc == N; });
}

void AEIPlayGameMode::TakeOutOfWorld(AEIUnit* U)
{
	if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		PC->RemoveMember(U);
	}
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->RemovePartyMember(U);
		Script->OnUnitRemoved(U);
	}
	RemoveUnit(U);
}

bool AEIPlayGameMode::KeepTravellingMerc(int32 N)
{
	// A story farewell still removes the live member (GetMercsNumber() == 0
	// for the teleport's gate) but keeps its recruited record for the next
	// region. Manual dismissal and death keep the original behaviour.
	if (UEIGameplaySettings::MercTravelNow() != 1)
	{
		return false;
	}
	if (HasWaitingMerc(N))
	{
		return true;
	}
	AEIUnit* U = PartyMerc(N);
	if (!U || !U->IsAlive())
	{
		return false;
	}
	FEISavedUnit& S = WaitingMercs.AddDefaulted_GetRef();
	WritePartyRecord(U, S);
	S.bZoneUnit = false;  // the record, not the zone's unit, comes back
	S.FollowParty = S.FollowSpawn = S.FollowRow = -1;
	S.bTravelWaiting = true;
	S.TravelWaitingZone = CurrentZone;
	TakeOutOfWorld(U);
	++MercsTravelWaiting;
	return true;
}

void AEIPlayGameMode::FarewellMerc(int32 N)
{
	if (KeepTravellingMerc(N))
	{
		return;
	}
	// merc_changed(i, false, player, false): the record goes and so does the
	// unit (no walk back to a village, unlike the dismissal n2).
	if (PartyMerc(N) && DismissMerc(N, false))
	{
		++MercFarewells;
	}
}

void AEIPlayGameMode::KeepDismissedMerc(const AEIUnit* U, int32 N)
{
	// merc_changed(n, false): state.dismissed_mercs[n] = the hero record, the
	// character a later make_merc starts from instead of the npcs row.
	DismissedMercs.RemoveAll([N](const FEISavedUnit& P) { return P.Merc == N; });
	FEISavedUnit& S = DismissedMercs.AddDefaulted_GetRef();
	WritePartyRecord(U, S);
	S.Merc = N;
	S.bZoneUnit = false;
	S.FollowParty = S.FollowSpawn = S.FollowRow = -1;
	S.bDismissedMerc = true;
}

bool AEIPlayGameMode::HireAbsentMerc(int32 N, int64 ByPlayer)
{
	// merc_changed without the zone's merc<N>: its map record in basecam.mob
	// or bz2g.mob, placed 1 m east and north of the hero on the nearest
	// walkable point, then hired as the zone's own would be.
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	AEIUnit* Hero = Party.IsEmpty() ? nullptr : Party[0].Get();
	if (!Data || !Data->IsOpen() || !Map || !Hero)
	{
		return false;
	}
	const std::string Name = ei::training::mercName(N);
	for (const char* File : {"basecam", "bz2g"})
	{
		const ei::Bytes Bytes = Data->Game().readFile(std::string("maps/") + File + ".mob");
		if (Bytes.empty())
		{
			continue;
		}
		const ei::Mob Mob = ei::Mob::load(Bytes);
		for (const ei::MobObject& O : Mob.objects)
		{
			if (O.kind != "UNIT" || ei::lower(O.name) != Name)
			{
				continue;
			}
			FEIUnitSpawn S = Map->MapUnitSpawn(O);
			const FVector Feet = Hero->FeetLocation() + FVector(100.0f, -100.0f, 0.0f);
			S.Location = FVector(Feet.X, Feet.Y, Map->HeightAtEI(float(Feet.X / 100.0), float(-Feet.Y / 100.0)) * 100.0f);
			FVector Walk;
			if (EINavQuery::Project(this, nullptr, S.Location, 6.0f, Walk, FVector(300.0f, 300.0f, 400.0f)))
			{
				S.Location = Walk;  // world.nav.nearest_walkable
			}
			S.Home = S.Location;
			AEIUnit* U = SpawnUnit(S, false);
			if (!U)
			{
				return false;
			}
			// A new runtime id unless the zone has none by the name (scripts find it by name).
			const int64 Id = ei::script::nameId(Name);
			U->ScriptId = Units.ContainsByPredicate([Id, U](const AEIUnit* X) { return X && X != U && X->ScriptId == Id; }) ? 0 : Id;
			HiredAbsentFrom = UTF8_TO_TCHAR(File);
			++MercsHiredAbsent;
			// make_merc: a dismissed companion comes back as it left (experience,
			// training, gear, pools), standing here.
			const FEISavedUnit* Kept = DismissedMercs.FindByPredicate([N](const FEISavedUnit& P) { return P.Merc == N; });
			FEISavedUnit Record = Kept ? *Kept : FEISavedUnit();
			if (!HireUnit(U, N, ByPlayer))
			{
				return false;
			}
			U->VillageSide = 0;  // _spawn_merc: no village faction (a dismissal there leaves it on side 0)
			if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
			{
				Script->AddUnit(U);  // GetObjectByName("merc<N>") finds it (vm.gd _by_name)
			}
			if (Kept)
			{
				Record.Location = U->GetActorLocation();
				Record.Yaw = U->GetActorRotation().Yaw;
				Record.bDismissedMerc = false;
				U->RestoreState(Record);
				++MercsRehiredWithRecord;
			}
			return true;
		}
	}
	return false;
}

// -EIPlayFarewell=<N>: at 45 % of the run the farewell topic of merc<N> ends
// (as its conversation would: MercBriefingDone("b.merc<N>.n10_<N>")); with
// -EIPlayTravel the trip that follows shows where the companion went.
void AEIPlayGameMode::FarewellSmoke()
{
	RehireSmoke();
	static int32 N = 0;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayFarewell="), N);
	if (!bOn || bFarewellSmokeDone || LoadedSave || Elapsed < PlaySeconds * 0.45f)
	{
		return;
	}
	bFarewellSmokeDone = true;
	MercBriefingDone(FString::Printf(TEXT("b.merc%d.n10_%d"), N, N));
}

void AEIPlayGameMode::AppendDetached(TArray<FEISavedUnit>& Out, TMap<const AEIUnit*, int32>* ShotRows) const
{
	// store_zone "detached": a detached party NPC's record (its look, state and character), a body too: its death,
	// blood and loot come back with it (Port audit AUD-6f3fc64: a dead one vanished on reload with its loot).
	for (const AEIUnit* U : Units)
	{
		if (U && U->bDetachedNpc && !U->bPlayerUnit)
		{
			if (ShotRows) ShotRows->Add(U, Out.Num());
			FEISavedUnit& S = Out.AddDefaulted_GetRef();
			WritePartyRecord(U, S);
			S.Merc = -1;
			S.bZoneUnit = false;
			S.FollowParty = S.FollowSpawn = S.FollowRow = -1;
			S.ImportStats = U->SpawnRecord.ImportStats;
			S.bImportSpells = U->SpawnRecord.bImportSpells;
			S.ImportSpells = U->SpawnRecord.ImportSpells;
		}
	}
}

void AEIPlayGameMode::RestoreDetached(const UEISaveGame& Save,TFunction<void(AEIUnit*,const FEISavedUnit&)> IdentityBinding)
{
	for (const FEISavedUnit& P : Save.DetachedUnits)
	{
		// restore_zone: the record where it stood, its id by its name (scripts
		// and a rehire find "merc<N>" by name) unless a unit here has it.
		FEIUnitSpawn M;
		M.Template = P.LookTemplate;
		M.Texture = P.LookTexture;
		M.Prototype = P.Prototype;
		M.Name = P.MobName;
		M.Parts = P.LookParts;
		M.Complexion = P.LookComplexion;
		M.Side = P.Side;
		M.ImportStats = P.ImportStats;
		M.bImportSpells = P.bImportSpells;
		M.ImportSpells = P.ImportSpells;
		M.Location = P.Location;
		if (P.bLuaServerUnit)
		{
			M.Nid = P.ScriptIdentity;
			M.Home = M.Location;
		}
		AEIUnit* U = P.bLuaServerUnit ? SpawnScriptUnit(M) : SpawnUnit(M, false);
		if (!U)
		{
			continue;
		}
		const int64 Id = P.bLuaServerUnit ? P.ScriptIdentity : ei::script::nameId(TCHAR_TO_UTF8(*P.MobName));
		U->ScriptId = Units.ContainsByPredicate([Id, U](const AEIUnit* X) { return X && X != U && X->ScriptId == Id; }) ? 0 : Id;
		U->RestoreState(P);
		U->bDetachedNpc = true;
		if(IdentityBinding)IdentityBinding(U,P);
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);Script && (!P.bHasScriptIdentity||!IdentityBinding))
		{
			Script->AddUnit(U);
		}
		++DetachedRestored;
	}
}

void AEIPlayGameMode::RestoreLmpBodies(const UEISaveGame& Save)
{
	// CampaignState.restore_zone "bodies": the dead copy where it fell, its owner's to loot.
	for (const FEISavedUnit& P : Save.LmpBodies) SpawnLmpBody(P);
}

AEIUnit* AEIPlayGameMode::SpawnLmpBody(const FEISavedUnit& P)
{
	FEIUnitSpawn M;
	M.Template = P.LookTemplate;
	M.Texture = P.LookTexture;
	M.Prototype = P.Prototype;
	M.Name = P.MobName;
	M.Parts = P.LookParts;
	M.Complexion = P.LookComplexion;
	M.bHasArmors = M.bHasWeapons = true;
	M.Armors = P.Armors;
	M.Weapons = P.Weapons;
	M.Side = P.Side;
	M.Location = P.Location;
	AEIUnit* U = SpawnUnit(M, false);
	if (!U)
	{
		return nullptr;
	}
	U->ScriptId = 0;
	U->RestoreState(P);
	U->LmpBodyOwner = P.LmpBodyOwner;
	return U;
}

// -EIPlayRehire=<N>: in a zone entered by travel, merc<N> is hired at 30 % of
// the run (GSSetVar(0, "apartyn<N>", 1) without its unit here).
void AEIPlayGameMode::RehireSmoke()
{
	static int32 N = 0;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayRehire="), N);
	if (!bOn || !bArrival || !RehireSmokeResult.IsEmpty() || Elapsed < PlaySeconds * 0.3f)
	{
		return;
	}
	RehireSmokeResult = HireMerc(N) ? TEXT("hired") : TEXT("refused");
}

void AEIPlayGameMode::MercTravelFields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("merc_travel_option"), UEIGameplaySettings::MercTravelNow());
	TArray<FString> Waiting;
	for (const FEISavedUnit& P : WaitingMercs)
	{
		Waiting.Add(FString::Printf(TEXT("merc%d@%s"), P.Merc, *P.TravelWaitingZone));
	}
	J.SetStringField(TEXT("mercs_waiting"), FString::Join(Waiting, TEXT(",")));
	J.SetNumberField(TEXT("mercs_travel_waiting"), MercsTravelWaiting);
	J.SetNumberField(TEXT("merc_farewells"), MercFarewells);
	J.SetNumberField(TEXT("mercs_hired_absent"), MercsHiredAbsent);
	TArray<FString> Dismissed;
	for (const FEISavedUnit& P : DismissedMercs)
	{
		Dismissed.Add(FString::Printf(TEXT("merc%d exp=%.0f"), P.Merc, P.TotalExperience));
	}
	J.SetStringField(TEXT("mercs_dismissed_records"), FString::Join(Dismissed, TEXT(",")));
	J.SetNumberField(TEXT("mercs_rehired_with_record"), MercsRehiredWithRecord);
	J.SetStringField(TEXT("merc_rehire_smoke"), RehireSmokeResult);
	// The companions standing in the zone as NPCs (detached ones marked).
	TArray<FString> Npcs;
	for (const AEIUnit* U : Units)
	{
		if (U && !U->bPlayerUnit && U->IsAlive() && U->MobName.StartsWith(TEXT("merc"), ESearchCase::IgnoreCase))
		{
			const FVector L = U->GetActorLocation();
			Npcs.Add(FString::Printf(TEXT("%s%s side %d id=%lld hp=%.1f/%.1f grants=%d at %.1f,%.1f"), *U->MobName, U->bDetachedNpc ? TEXT(" detached") : TEXT(""),
				U->Side, U->ScriptId, U->HP, U->Stats.MaxHP, U->GrantStr, L.X / 100.0, -L.Y / 100.0));
		}
	}
	J.SetStringField(TEXT("merc_npcs"), FString::Join(Npcs, TEXT(" | ")));
	J.SetNumberField(TEXT("detached_restored"), DetachedRestored);
	J.SetNumberField(TEXT("mercs_dismissed_away"), MercsDismissedAway);
	J.SetStringField(TEXT("merc_hired_absent_from"), HiredAbsentFrom);
	TArray<FString> Members;
	for (const AEIUnit* U : Party)
	{
		if (U && U->MercNumber >= 0)
		{
			const FVector L = U->GetActorLocation();
			Members.Add(FString::Printf(TEXT("merc%d %s id=%lld hp=%.1f/%.1f at %.1f,%.1f exp=%.0f grants=%d/%d/%d"), U->MercNumber, *U->DisplayName,
				U->ScriptId, U->HP, U->Stats.MaxHP, L.X / 100.0, -L.Y / 100.0, U->TotalExperience, U->GrantStr, U->GrantDex, U->GrantInt));
		}
	}
	J.SetStringField(TEXT("party_mercs"), FString::Join(Members, TEXT(" | ")));
}
