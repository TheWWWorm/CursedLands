// Taming: the charm spell (spells.gd "charm", Spells.tame / _undo_taming,
// the original 551ae0 / 552280) and the pet it makes (CampaignState.is_pet:
// a tamed unit at stage 3 commanded by the tamer's player).
#include "Dom/JsonObject.h"
#include "EIFormats_tame.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIScriptSubsystem.h"
#include "EICoopSessionSubsystem.h"
#include "EISideQuestsPanel.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EngineUtils.h"
#include "NavigationSystem.h"

bool UEISpellSubsystem::Charm(AEIUnit* Caster, const ei::spells::Spell& P, AEIUnit* Target)
{
	if (!Caster || !Target)
	{
		return false;
	}
	++Charms;
	// Tried at least once, then until the target has the caster's player.
	bool bOk = Tame(Caster, Target, float(P.effect));
	while (bOk && Caster->bPlayerUnit && !Target->bPlayerUnit)
	{
		bOk = Tame(Caster, Target, float(P.effect));
	}
	if (!bOk && Caster->bPlayerUnit)
	{
		// Session.failed(caster, 7): "Can't charm" (texts.res "string failed_7").
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const FString Text = Data && Data->IsOpen() ? Data->TextLine(TEXT("string failed_7")) : FString();
		if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>(); GS && !Text.IsEmpty())
		{
			GS->AddMessage(Text);
		}
		++CharmsFailed;
		LastCharmMessage = Text;
	}
	LastCharm = FString::Printf(TEXT("%s (%s) tame skills %.1f power %.1f stage %d side %d pet %d peace %s"), *Target->DisplayName, *Target->Prototype, LastTameSkills, float(P.effect),
		Target->TameStage, Target->Side, Target->bPet ? 1 : 0, *FString::JoinBy(Target->PeaceSides, TEXT(","), [](int32 S) { return FString::FromInt(S); }));
	return bOk;
}

bool UEISpellSubsystem::Tame(AEIUnit* Tamer, AEIUnit* U, float Power)
{
	if (!U->IsAlive())
	{
		return false;
	}
	// The prototype's tame skill, or the .mob record's own (Combat.mob_import).
	const float TameSkills = U->Stats.TameSkills;
	LastTameSkills = TameSkills;
	if (!ei::spells::tameSucceeds(U->TameStage, Power, TameSkills, U->bPlayerUnit))
	{
		if (U->TameStage != 0 && U->TameSide == Tamer->Side)
		{
			U->UndoTaming();
		}
		// The attempt counts as an attack unless the sides are friends.
		if (U->RelationToSide(Tamer->Side) != 0)
		{
			if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
			{
				Net->Hate(U, Tamer->Side, true);
			}
		}
		return false;
	}
	const int32 PreviousStage = U->TameStage;
	U->TameStage = ei::spells::nextTameStage(PreviousStage, Tamer->bPlayerUnit);
	U->TameSide = Tamer->Side;
	switch (PreviousStage)
	{
	case 0:
		U->PeaceSides.AddUnique(Tamer->Side);
		break;
	case 1:
		U->TameOriginalSide = U->Side;
		U->SetSide(Tamer->Side);
		break;
	default:
		// Original 0x551ae0 / LiA 0x4c1220: stage two can succeed without
		// changing the creature's faction or stage when the caster is unowned.
		if (Tamer->bPlayerUnit && U->TameStage == ei::spells::PetStage)
		{
			U->SetSide(Tamer->Side);
			U->BecomePet(Tamer);
		}
		break;
	}
	// Each success stops the target's action, a swing under way included (0x551ae0 clears the command the impact
	// dispatch reads; AUD-2fc85fc).
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
	{
		AI->DropPendingBlow();
		AI->ScriptStop();
	}
	TameStages += U->TameStage != PreviousStage;
	return true;
}

void AEIUnit::BecomePet(const AEIUnit* Tamer)
{
	if (bPlayerUnit)
	{
		return;
	}
	// Stage 3: the tamer's player commands it ("player" mode), not a party hero.
	bPlayerUnit = true;
	bPet = true;
	if (!PetId.IsValid()) PetId = FGuid::NewGuid();
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
	{
		AI->ScriptStop();
		AI->Logics.Reset();
		AI->Configure(0, -1.0f, GetActorLocation(), nullptr);
		AI->SetMotivations(0, 0, true);
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->JoinParty(this);
	}
	// spells.gd tame: u.controller = tamer.controller (a guest's hero or its own follower).
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	int64 ByPlayer = Session && Tamer ? Session->GuestOwnerOf(Tamer) : -1;
	if (ByPlayer <= 0 && Session && Tamer) ByPlayer = Session->FollowerOwnerOf(Tamer);
	if (Session && ByPlayer > 0)
	{
		Session->AssignFollower(*this, ByPlayer);
	}
	else if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		PC->AddMember(this);
	}
}

void AEIUnit::UndoTaming()
{
	if (TameStage == 0)
	{
		return;
	}
	if (bPet)
	{
		// A pet leaves its player and its Tamed mode: the map record's logics again.
		bPlayerUnit = false;
		bPet = false;
		if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			PC->RemoveMember(this);
		}
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(GetController()))
		{
			AI->ScriptStop();
			AI->Logics = SpawnRecord.Logics;
			AI->Configure(SpawnRecord.LogicModel, SpawnRecord.GuardRadius, SpawnRecord.Home, &SpawnRecord.Patrol);
			AI->SetMotivations(SpawnRecord.LogicModel, SpawnRecord.Aggression, false);
		}
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->LeaveParty(this, SpawnRecord.HelpRadius);
		}
	}
	PeaceSides.Reset();
	if (TameStage > 1 && TameOriginalSide >= 0)
	{
		SetSide(TameOriginalSide);
	}
	TameStage = 0;
	TameSide = TameOriginalSide = -1;
}

void AEIPlayGameMode::AppendPetRecords(TArray<FEISavedUnit>& Out, TMap<const AEIUnit*, int32>* ShotRows) const
{
	// collect_pets: every living pet, its record and body state, labelled with
	// the party deployed in this world; the other parties' waiting pets stay.
	for (const AEIUnit* U : Units)
	{
		if (U && U->bPet && U->IsAlive())
		{
			if (ShotRows) ShotRows->Add(U, Out.Num());
			FEISavedUnit& S = Out.AddDefaulted_GetRef();
			WritePartyRecord(U, S);
			S.bPetRecord = true;
			S.FollowParty = S.FollowSpawn = S.FollowRow = -1;
			S.ImportStats = U->SpawnRecord.ImportStats;
			S.bImportSpells = U->SpawnRecord.bImportSpells;
			S.ImportSpells = U->SpawnRecord.ImportSpells;
			S.bHasPetArmors = U->SpawnRecord.bHasArmors;
			S.Armors = U->SpawnRecord.Armors;
			S.bHasPetWeapons = U->SpawnRecord.bHasWeapons;
			S.Weapons = U->SpawnRecord.Weapons;
			S.WeaponInstances.Reset();
			S.WeaponCellInstances.Reset();
			S.PetParty = DeployedPetParty;
		}
	}
	for (const FEISavedUnit& W : WaitingPets)
	{
		if (W.PetParty != DeployedPetParty)
		{
			Out.Add(W);
		}
	}
}

FString AEIPlayGameMode::PetPartyKey() const
{
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const std::string Campaign = Data && Data->IsOpen() ? std::string(TCHAR_TO_UTF8(*Data->CampaignId())) : std::string();
	return UTF8_TO_TCHAR(ei::spells::petParty(Campaign, TCHAR_TO_UTF8(*CurrentParty)).c_str());
}

int32 AEIPlayGameMode::RedeployPets(const FVector& At, float Yaw, int32 Slot)
{
	// redeploy_party: this world's pets are collected and leave with the old
	// party; the new party's (pet_party_active) stand after its members.
	TArray<FEISavedUnit> Pets;
	AppendPetRecords(Pets);
	for (AEIUnit* U : TArray<AEIUnit*>(Units))
	{
		if (U && U->bPet && U->IsAlive())
		{
			TakeOutOfWorld(U);
		}
	}
	WaitingPets.Reset();
	DeployedPetParty = PetPartyKey();
	for (const FEISavedUnit& P : Pets)
	{
		if (P.PetParty != DeployedPetParty)
		{
			WaitingPets.Add(P);
			continue;
		}
		const FVector2D AtEI(At.X / 100.0, -At.Y / 100.0);
		const FVector2D Q = AtEI + FVector2D(float(Slot % 3 - 1) * 1.5f, float(Slot / 3) * 1.5f);
		FVector Spot(Q.X * 100.0, -Q.Y * 100.0, Map ? Map->HeightAtEI(Q.X, Q.Y) * 100.0f : At.Z);
		FVector Walk;
		if (EINavQuery::Project(this, nullptr, Spot, 6.0f, Walk, FVector(300.0f, 300.0f, 400.0f)))
		{
			Spot = Walk;  // world.nav.nearest_walkable
		}
		if (AEIUnit* U = DeployPet(P, Spot, true))
		{
			U->SetActorRotation(FRotator(0.0f, Yaw, 0.0f));
			// Its saved script identity: a script's reference to the pet finds the new actor, not the tomb the
			// collection left (Port audit AUD-ed02822).
			if (UEIScriptSubsystem* Script = P.bHasScriptIdentity ? UEIScriptSubsystem::Get(this) : nullptr)
			{
				PetIdentitiesRestored += Script->RestoreUnitIdentities({{U, &P, false}}, true) ? 1 : 0;
			}
		}
		++Slot;
	}
	++PetRedeploys;
	return Slot;
}

AEIUnit* AEIPlayGameMode::DeployPet(const FEISavedUnit& P, const FVector& At, bool bAtSpot)
{
	// _spawn_pet: its record (look, stats block) on a new id, then its state;
	// arriving it stands on its deploy slot, a load puts it where it was.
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
	M.bHasArmors = P.bHasPetArmors;
	M.Armors = P.Armors;
	M.bHasWeapons = P.bHasPetWeapons;
	M.Weapons = P.Weapons;
	M.Location = At;
	AEIUnit* U = SpawnUnit(M, false);
	if (!U)
	{
		return nullptr;
	}
	FEISavedUnit Record = P;
	if (bArrival || bAtSpot)
	{
		Record.Location = U->GetActorLocation();
	}
	U->RestoreState(Record);  // tame stage 3: BecomePet
	++PetsDeployed;
	return U;
}

void UEISpellSubsystem::CharmFields(FJsonObject& J) const
{
	TimedFields(J);  // teleport, fireworks, clairvoyance
	ProgressFields(J);  // -EIPlayProgress
	EISideQuests::SmokeFields(GetWorld(), J);  // -EIPlaySideQuests
	J.SetNumberField(TEXT("spells_charms"), Charms);
	J.SetNumberField(TEXT("spells_charms_failed"), CharmsFailed);
	J.SetNumberField(TEXT("spells_tame_stages"), TameStages);
	J.SetStringField(TEXT("spells_last_charm"), LastCharm);
	J.SetStringField(TEXT("spells_last_charm_message"), LastCharmMessage);
	TArray<FString> Pets;
	TSet<FString> PetPrototypes;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (It->bPet && It->IsAlive())
		{
			const FVector L = It->GetActorLocation();
			Pets.Add(FString::Printf(TEXT("%s side %d hp %.1f/%.1f at %.1f,%.1f"), *It->DisplayName, It->Side, It->HP, It->Stats.MaxHP,
				L.X / 100.0, -L.Y / 100.0));
			PetPrototypes.Add(It->Prototype);
		}
	}
	J.SetStringField(TEXT("pets"), FString::Join(Pets, TEXT(", ")));
	// Living units of a pet's prototype (no copy of a travelling pet stays behind).
	int32 Kin = 0;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		Kin += It->IsAlive() && PetPrototypes.Contains(It->Prototype) ? 1 : 0;
	}
	J.SetNumberField(TEXT("pet_prototype_units"), Kin);
}

void AEIPlayGameMode::TameSmoke()
{
	CastAtSmoke();  // -EIPlayCastAt (EISpellTimed.cpp)
	EISideQuests::SmokeTick(GetWorld(), Elapsed, PlaySeconds, PlayLog);  // -EIPlaySideQuests (EISideQuestsPanel.cpp)
	static FString Spec;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIPlayTame="), Spec, false);
	TArray<FString> Parts;
	Spec.ParseIntoArray(Parts, TEXT(","), false);
	const int32 Casts = Parts.Num() > 2 ? FCString::Atoi(*Parts[2]) : 1;
	if (!bOn || LoadedSave || Party.IsEmpty() || !Party[0] || TameSmokeCasts >= Casts || Elapsed < FMath::Max(PlaySeconds * 0.3f, TameSmokeNext))
	{
		return;
	}
	AEIUnit* Hero = Party[0];
	AEIUnit* Best = nullptr;
	for (AEIUnit* U : Units)
	{
		if (U && U->IsAlive() && !U->bPlayerUnit && !U->bScriptHidden && (Parts.Num() < 2 || U->Prototype.Contains(Parts[1]))
			&& (!Best || FVector::Dist2D(U->GetActorLocation(), Hero->GetActorLocation()) < FVector::Dist2D(Best->GetActorLocation(), Hero->GetActorLocation())))
		{
			Best = U;
		}
	}
	if (TameSmokeCasts > 0)
	{
		// Later casts go to the unit the first one charmed (a pet is a player unit then).
		for (AEIUnit* U : Units)
		{
			Best = U && U->TameStage > 0 && U->IsAlive() ? U : Best;
		}
	}
	++TameSmokeCasts;
	TameSmokeNext = Elapsed + 2.0f;
	if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this); Spells && Best)
	{
		Spells->Apply(Hero, Parts.IsEmpty() ? FString(TEXT("charm")) : Parts[0].Replace(TEXT("+"), TEXT(" ")), Best, Best->GetActorLocation());
	}
}
