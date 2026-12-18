// Named parties (game/campaign_state.gd create_party, add_party_unit,
// party_member, set_current_party, copy_stats, copy_items, move_loot;
// game/session.gd redeploy_party) on AEIPlayGameMode. The story swaps the
// player's party for another (Zak alone in disguise, Zak turned into a Jun)
// and back: the party in play is units, the others are save records.
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"

#include "Components/CapsuleComponent.h"
#include "Dom/JsonObject.h"
#include "EICoopGuest.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_training.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EILever.h"
#include "EIHostilitySubsystem.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameState.h"
#include "EIMods.h"
#include "EIPlayerController.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EILmp.h"
#include "NavigationSystem.h"

namespace
{
// The roster name party_member matches: a roster member's map name, a
// mercenary's "merc<N>", the main hero's none (it answers to "Hero" first).
std::string MemberName(const FEISavedUnit& P)
{
	return P.Merc >= 0 ? ei::training::mercName(P.Merc) : P.bRoster ? std::string(TCHAR_TO_UTF8(*P.MobName)) : std::string();
}

std::string MemberName(const AEIUnit& U)
{
	return U.MercNumber >= 0 ? ei::training::mercName(U.MercNumber) : U.bRosterUnit ? std::string(TCHAR_TO_UTF8(*U.MobName)) : std::string();
}

// A party record's or unit's training as the ei::play rules hold it.
ei::play::Training PartyTraining(const TArray<int32>& Skills, const TArray<FString>& Perks, int32 Str, int32 Dex, int32 Int)
{
	ei::play::Training T;
	for (int32 I = 0; I < ei::play::SkillCount && I < Skills.Num(); ++I)
	{
		T.skills[size_t(I)] = Skills[I];
	}
	for (const FString& P : Perks)
	{
		T.perks.push_back(TCHAR_TO_UTF8(*P));
	}
	T.str = Str;
	T.dex = Dex;
	T.intel = Int;
	return T;
}

std::map<std::string, int> PartyBagIn(const TMap<FString, int32>& Bag)
{
	std::map<std::string, int> Out;
	for (const TPair<FString, int32>& P : Bag)
	{
		Out[TCHAR_TO_UTF8(*P.Key)] = P.Value;
	}
	return Out;
}

TMap<FString, int32> PartyBagOut(const std::map<std::string, int>& Bag)
{
	TMap<FString, int32> Out;
	for (const auto& [Item, N] : Bag)
	{
		Out.Add(UTF8_TO_TCHAR(Item.c_str()), N);
	}
	return Out;
}

// The quest-item snapshots and their loaded bag's owner, as ei::training holds them.
ei::training::QuestBags QuestBagsIn(const FString& Owner, const TMap<FString, FEIQuestBag>& Stored, const FEIQuestBag& Held)
{
	ei::training::QuestBags B;
	B.owner = TCHAR_TO_UTF8(*Owner);
	B.held = PartyBagIn(Held.Items);
	for (const TPair<FString, FEIQuestBag>& P : Stored)
	{
		B.stored[TCHAR_TO_UTF8(*P.Key)] = PartyBagIn(P.Value.Items);
	}
	return B;
}

void QuestBagsOut(const ei::training::QuestBags& B, FString& Owner, TMap<FString, FEIQuestBag>& Stored, FEIQuestBag& Held)
{
	Held.Items = PartyBagOut(B.held);
	Stored.Reset();
	for (const auto& [Party, Items] : B.stored)
	{
		Stored.Add(UTF8_TO_TCHAR(Party.c_str())).Items = PartyBagOut(Items);
	}
	Owner = UTF8_TO_TCHAR(B.owner.c_str());
}

// The bag's quest items (the live list) and the held store are collected into the owner party's snapshot when
// bStore holds, then the current party's snapshot items that Returns accepts come back and the rest are held.
// Direct moves: nothing is "picked up" (no line, note or sound).
void CollectQuestBag(const AEIPlayGameMode& Mode, FString& Owner, TMap<FString, FEIQuestBag>& Stored, FEIQuestBag& Held,
	TMap<FString, int32>& Bag, bool bStore, const std::function<bool(const std::string&)>& Returns)
{
	ei::training::QuestBags Bags = QuestBagsIn(Owner, Stored, Held);
	std::map<std::string, int> Live;
	for (auto It = Bag.CreateIterator(); It; ++It)
	{
		if (Mode.IsQuestItem(It.Key()))
		{
			Live[TCHAR_TO_UTF8(*It.Key())] = It.Value();
			It.RemoveCurrent();
		}
	}
	if (bStore)
	{
		ei::training::storeQuestBags(Bags, Live);
	}
	ei::training::restoreQuestBags(Bags, Live, TCHAR_TO_UTF8(*Mode.CurrentParty), Returns);
	for (const auto& [Item, N] : Live)
	{
		Bag.FindOrAdd(UTF8_TO_TCHAR(Item.c_str())) += N;
	}
	QuestBagsOut(Bags, Owner, Stored, Held);
}

// ei::training::questItemReturns for a stored item id in `Zone`.
std::function<bool(const std::string&)> ZoneTakes(const AEIPlayGameMode& Mode, const ei::training::QuestItemZone& Zone)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&Mode);
	const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
	return [Db, Zone](const std::string& Item) { return Db ? ei::training::questItemReturns(*Db, Zone, Item) : true; };
}
}  // namespace

ei::training::QuestItemZone AEIPlayGameMode::QuestItemZoneHere() const
{
	ei::training::QuestItemZone Z;
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	Z.zone = Daylight && !Daylight->Zone.id.empty() ? Daylight->Zone.id : std::string(TCHAR_TO_UTF8(*CurrentZone));
	Z.type = Daylight ? Daylight->Zone.type : std::string();  // no zone record (a test map): every item comes back
	// The original's network branch; a co-op or LMP game keeps the one bag it had (Q-138 asked about the campaign).
	Z.multiplayer = EICoopSessionIdentity::MenuSession() || EILmp::Active(this);
	std::vector<std::vector<int32_t>> Locks;
	if (Map)
	{
		for (const TPair<int64, TObjectPtr<AEILever>>& L : Map->AllLevers())
		{
			if (L.Value && L.Value->Rules.enabled) Locks.push_back(L.Value->Rules.science);  // Lever::NeedsKey: a disabled lever asks for nothing
		}
	}
	Z.keyIds = ei::training::zoneKeyIds(Locks);
	return Z;
}

bool AEIPlayGameMode::IsQuestItem(const FString& Id) const
{
	return UEIGameDataSubsystem::IsQuestItem(this, Id);
}

void AEIPlayGameMode::StorePartyQuestItems()
{
	// CollectParty (StorePlayerItems 0x590160, not in an edge zone) then Redeploy (RestorePlayerItems 0x590460).
	AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!GS)
	{
		return;
	}
	const ei::training::QuestItemZone Zone = QuestItemZoneHere();
	CollectQuestBag(*this, QuestParty, PartyQuestItems, HeldQuestItems, GS->Bag, ei::training::questItemsStoredOnLeaving(Zone.type),
		ZoneTakes(*this, Zone));
	++QuestCollections;
}

void AEIPlayGameMode::SnapshotPartyQuestItems(UEISaveGame& Save) const
{
	const ei::training::QuestItemZone Here = QuestItemZoneHere();
	const bool bAll = Here.multiplayer;
	CollectQuestBag(*this, Save.QuestParty, Save.PartyQuestItems, Save.HeldQuestItems, Save.Bag, ei::training::questItemsStoredOnLeaving(Here.type),
		[bAll](const std::string&) { return bAll; });
}

void AEIPlayGameMode::ArriveQuestItems()
{
	AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!GS)
	{
		return;
	}
	CollectQuestBag(*this, QuestParty, PartyQuestItems, HeldQuestItems, GS->Bag, false, ZoneTakes(*this, QuestItemZoneHere()));
	++QuestCollections;
}

FEISavedParty* AEIPlayGameMode::FindStored(const FString& Name)
{
	return StoredParties.FindByPredicate([&Name](const FEISavedParty& P) { return P.Name == Name; });
}

FString AEIPlayGameMode::ResolveParty(const FString& Name) const
{
	std::vector<std::string> Known;
	for (const FEISavedParty& P : StoredParties)
	{
		Known.push_back(TCHAR_TO_UTF8(*P.Name));
	}
	return UTF8_TO_TCHAR(ei::training::partyName(TCHAR_TO_UTF8(*Name), TCHAR_TO_UTF8(*CurrentParty), Known).c_str());
}

bool AEIPlayGameMode::FindMember(const FString& Ref, AEIUnit*& OutUnit, FEISavedUnit*& OutRecord)
{
	OutUnit = nullptr;
	OutRecord = nullptr;
	const ei::training::PartyRef R = ei::training::partyRef(TCHAR_TO_UTF8(*Ref));
	const FString Party0 = ResolveParty(UTF8_TO_TCHAR(R.party.c_str()));
	// Records in roster order: the heroes and roster members count for "Hero"
	// (the first), mercenaries go by their own name.
	auto InRecords = [&R](TArray<FEISavedUnit>& Records, int32 First) -> FEISavedUnit*
	{
		int32 K = First;
		for (FEISavedUnit& P : Records)
		{
			if (ei::training::memberIs(MemberName(P), P.Merc >= 0 ? -1 : K, R.unit))
			{
				return &P;
			}
			K += P.Merc >= 0 ? 0 : 1;
		}
		return nullptr;
	};
	if (Party0 != CurrentParty)
	{
		FEISavedParty* Stored = FindStored(Party0);
		OutRecord = Stored ? InRecords(Stored->Members, 0) : nullptr;
		return OutRecord != nullptr;
	}
	if (bPartySwapped)
	{
		OutRecord = InRecords(SwappedRecords, 0);
		return OutRecord != nullptr;
	}
	int32 K = 0;
	for (AEIUnit* U : Party)
	{
		if (U && ei::training::memberIs(MemberName(*U), U->MercNumber >= 0 ? -1 : K, R.unit))
		{
			OutUnit = U;
			return true;
		}
		K += U && U->MercNumber >= 0 ? 0 : 1;
	}
	OutRecord = InRecords(PendingRecords, K);
	return OutRecord != nullptr;
}

bool AEIPlayGameMode::CreateParty(const FString& Name)
{
	// create_party: a repeated name (or the current or main party) changes nothing.
	if (Name.IsEmpty() || Name == CurrentParty || FindStored(Name))
	{
		++PartyOpsRefused;
		return false;
	}
	FEISavedParty& P = StoredParties.AddDefaulted_GetRef();
	P.Name = Name;
	PartyQuestItems.Add(Name, FEIQuestBag());
	++PartiesCreated;
	return true;
}

void AEIPlayGameMode::RemoveStoredParty(const FString& Name)
{
	// NamedPartyRecords::Remove compares the raw name. Never resolve a miss to main.
	// During a pending redeploy the parked record can still own live units or quest items.
	if (Name.IsEmpty() || Name == CurrentParty || Name == QuestParty) return;
	const int32 Index = StoredParties.IndexOfByPredicate([&Name](const FEISavedParty& P)
	{
		return !P.bLive && P.Name.Equals(Name, ESearchCase::CaseSensitive);
	});
	if (Index == INDEX_NONE) return;
	StoredParties.RemoveAt(Index);
	PartyQuestItems.Remove(Name);
	WaitingPets.RemoveAll([&Name](const FEISavedUnit& Pet) { return Pet.PetParty == Name; });
}

bool AEIPlayGameMode::SetCurrentParty(const FString& Name)
{
	const FString Target = ResolveParty(Name);
	const int32 TargetIndex = StoredParties.IndexOfByPredicate([&Target](const FEISavedParty& P) { return P.Name == Target; });
	// set_current_party: nothing changes for the current party or an empty named one.
	if (Target == CurrentParty || (!Target.IsEmpty() && (TargetIndex == INDEX_NONE || StoredParties[TargetIndex].Members.IsEmpty())))
	{
		++PartyOpsRefused;
		return false;
	}
	// Escrow belongs to the campaign party that is about to be parked.
	auto* Session = UEICoopSessionSubsystem::Get(this);
	FEICoopPurseScope CampaignPurse(Session, 0, false);
	if (Session && !Session->CancelCampaignPurseSwaps(*this)) return false;
	FEISavedParty New;
	if (TargetIndex != INDEX_NONE)
	{
		New = StoredParties[TargetIndex];
		StoredParties.RemoveAt(TargetIndex);
	}
	FEISavedParty& Old = StoredParties.AddDefaulted_GetRef();
	Old.Name = CurrentParty;
	if (bPartySwapped)
	{
		Old.Members = SwappedRecords;
	}
	else
	{
		WritePartyRecords(Old.Members);
		Old.bLive = true;
	}
	// AUD-c486963 (merc_party_active): a companion waiting after its farewell belongs to the party that hired it. It
	// parks with that party and waits again when the party is back; before, it stayed in WaitingMercs and deployed
	// with whichever party was current.
	Old.Members.Append(WaitingMercs);
	WaitingMercs.Reset();
	for (int32 I = 0; I < New.Members.Num();)
	{
		if (New.Members[I].bTravelWaiting && New.Members[I].Merc >= 0)
		{
			WaitingMercs.Add(New.Members[I]);
			New.Members.RemoveAt(I);
		}
		else
		{
			++I;
		}
	}
	// The bag goes with the party; its quest items stay loaded (their owner
	// is QuestParty until the next collection).
	if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		Old.Money = GS->Money;
		Old.Bag.Reset();
		TMap<FString, int32> Quest;
		for (const TPair<FString, int32>& P : GS->Bag)
		{
			(IsQuestItem(P.Key) ? Quest : Old.Bag).Add(P.Key, P.Value);
		}
		GS->Money = New.Money;
		GS->Bag = Quest;
		for (const TPair<FString, int32>& P : New.Bag)
		{
			if (IsQuestItem(P.Key))
			{
				// An older save's stored bag with quest items: its snapshot.
				PartyQuestItems.FindOrAdd(Target).Items.FindOrAdd(P.Key) += P.Value;
			}
			else
			{
				GS->Bag.FindOrAdd(P.Key) += P.Value;
			}
		}
	}
	// Back to the party still in play: its units are current again.
	SwappedRecords = New.bLive ? TArray<FEISavedUnit>() : New.Members;
	bPartySwapped = !New.bLive;
	CurrentParty = Target;
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->bRosterAway = bPartySwapped;
	}
	++PartySwaps;
	return true;
}

namespace
{
// copy_stats' source: its training (a waiting record without its own: the npcs row's), experience and shown name.
struct FEICopiedStats
{
	ei::play::Training T;
	float Exp = 0.0f, Total = 0.0f, Debt = 0.0f;
	TArray<uint8> ExtraSkills;
	FString Proto, Shown;
	ei::unitview::Name Name;
};

FEICopiedStats RecordCopiedStats(UEIGameDataSubsystem& Data, const FEISavedUnit& FR)
{
	FEICopiedStats S;
	S.T = FR.Skills.Num() == ei::play::SkillCount ? PartyTraining(FR.Skills, FR.TrainedPerks, 0, 0, 0)
		: ei::play::heroTraining(*Data.Game().db, TCHAR_TO_UTF8(*FR.Prototype));
	S.T.refundCredit = FR.TrainingRefundCredit;  // copy_stats duplicates training_refund (AUD-4ae3f87)
	if (FR.Grants.Num() == 3)
	{
		S.T.str = FR.Grants[0];
		S.T.dex = FR.Grants[1];
		S.T.intel = FR.Grants[2];
	}
	S.Exp = FR.Experience;
	S.Total = FR.TotalExperience;
	S.Debt = FR.ExperienceDebt;
	S.ExtraSkills = FR.ExtraSkills;
	S.Proto = FR.Prototype;
	S.Shown = FR.DisplayName.IsEmpty() ? Data.UnitTitle(FR.Prototype) : FR.DisplayName;
	S.Name = EIUnitView::SavedName(FR);
	return S;
}

// copy_stats into a waiting record (the copied grants already fitted to its prototype).
void IntoRecord(const FEICopiedStats& S, FEISavedUnit& TR)
{
	TR.Skills.Reset();
	for (int32 V : S.T.skills)
	{
		TR.Skills.Add(V);
	}
	TR.TrainedPerks.Reset();
	for (const std::string& P : S.T.perks)
	{
		TR.TrainedPerks.Add(UTF8_TO_TCHAR(P.c_str()));
	}
	TR.Grants = {S.T.str, S.T.dex, S.T.intel};
	TR.TrainingRefundCredit = S.T.refundCredit;
	TR.Experience = S.Exp;
	TR.TotalExperience = S.Total;
	TR.ExperienceDebt = S.Debt;
	TR.ExtraSkills = S.ExtraSkills;
	// Port audit AUD-b0259f7: the saved maxima belong to the old stats. The deployment works them out from the
	// copied ones (as a live copy's ApplyTraining does) and keeps the saved wounds and mana within them.
	TR.bImportPools = true;
	EIUnitView::SetSavedName(TR, S.Shown, S.Name);  // the original copies the shown name after the stats
}
}

bool AEIPlayGameMode::CopyPartyStats(const FString& From, const FString& To)
{
	AEIUnit* FU = nullptr;
	AEIUnit* TU = nullptr;
	FEISavedUnit* FR = nullptr;
	FEISavedUnit* TR = nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !FindMember(From, FU, FR) || !FindMember(To, TU, TR) || (FU && FU == TU) || (FR && FR == TR))
	{
		++PartyOpsRefused;
		return false;
	}
	const ei::Database& Db = *Data->Game().db;
	FEICopiedStats S;
	if (FU)
	{
		S.T = PartyTraining(FU->Skills, FU->TrainedPerks, FU->GrantStr, FU->GrantDex, FU->GrantInt);
		S.T.refundCredit = FU->TrainingRefundCredit;
		S.Exp = FU->Experience;
		S.Total = FU->TotalExperience;
		S.Debt = FU->ExperienceDebt;
		S.ExtraSkills = FU->ExtraSkills;
		S.Proto = FU->Prototype;
		S.Shown = FU->DisplayName;
		S.Name = FU->ReadNameSource();
	}
	else
	{
		S = RecordCopiedStats(*Data, *FR);
	}
	const FString ToProto = TU ? TU->Prototype : TR->Prototype;
	const std::array<int, 3> G = ei::training::copiedGrants(Db, TCHAR_TO_UTF8(*S.Proto), {S.T.str, S.T.dex, S.T.intel}, TCHAR_TO_UTF8(*ToProto));
	S.T.str = G[0];
	S.T.dex = G[1];
	S.T.intel = G[2];
	if (TR)
	{
		IntoRecord(S, *TR);  // every waiting record's copy, a guest's role too (CL-507)
	}
	else
	{
		TU->TotalExperience = S.Total;
		TU->Stats.TotalExperience = S.Total;
		TU->ExperienceDebt = S.Debt;
		TU->ExtraSkills = S.ExtraSkills;
		TU->ApplyTraining(S.T, S.Exp);
		TU->SetNameSource(S.Shown, S.Name);
	}
	++StatCopies;
	return true;
}

void AEIPlayGameMode::CopyRecordStats(const FEISavedUnit& From, FEISavedUnit& To) const
{
	// CopyPartyStats' record to record copy (CL-507: before, this copy set no pool recomputation and no shown name).
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return;
	FEICopiedStats S = RecordCopiedStats(*Data, From);
	const std::array<int, 3> G = ei::training::copiedGrants(*Data->Game().db, TCHAR_TO_UTF8(*S.Proto), {S.T.str, S.T.dex, S.T.intel}, TCHAR_TO_UTF8(*To.Prototype));
	S.T.str = G[0];
	S.T.dex = G[1];
	S.T.intel = G[2];
	IntoRecord(S, To);
}

void AEIPlayGameMode::CopyRecordItems(const FEISavedUnit& A, FEISavedUnit& TR)
{
	// copy_items into a waiting record: the four item lists (spell containers too) and the weapon cells; the
	// weapons' instances are made again at the deployment.
	TR.Armors = A.Armors;
	TR.Weapons = A.Weapons;
	TR.WeaponInstances.Reset();
	TR.WeaponCellInstances.Reset();
	TR.ArmorWear = A.ArmorWear;
	TR.WeaponWear = A.WeaponWear;
	TR.WeaponSlots = A.WeaponSlots;
	TR.QuickItems = A.QuickItems;
	TR.bItems = true;
	TR.Spells = A.Spells;
	TR.bSpells = true;
	TR.bGear = true;
}

bool AEIPlayGameMode::CopyPartyItems(const FString& From, const FString& To)
{
	AEIUnit* FU = nullptr;
	AEIUnit* TU = nullptr;
	FEISavedUnit* FR = nullptr;
	FEISavedUnit* TR = nullptr;
	if (!FindMember(From, FU, FR) || !FindMember(To, TU, TR) || (FU && FU == TU) || (FR && FR == TR))
	{
		++PartyOpsRefused;
		return false;
	}
	// copy_items: the four item lists (spell containers too) and the weapon cells.
	FEISavedUnit A;
	if (FU)
	{
		A.Armors = FU->Armors;
		A.Weapons = FU->Weapons;
		A.ArmorWear = FU->ArmorWear;
		A.WeaponWear = FU->WeaponWear;
		A.WeaponSlots = FU->WeaponCells();
		A.QuickItems = FU->QuickItems;
		A.Spells = FU->Spells;
	}
	else
	{
		A = *FR;
		// Port audit AUD-a0aceec: an AddUnitToParty record that never deployed has no item lists yet; its first
		// deployment wears the prototype's gear (AEIUnit::SetupGear) and knows its spells (heroSpells), so those
		// are what it carries (campaign_state.gd fills them when the member is added).
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (FR->bPending && !FR->bGear && Data && Data->IsOpen() && Data->Game().db)
		{
			const FString Prototype = FR->Prototype.IsEmpty() ? FString(TEXT("Human Hero")) : FR->Prototype;
			const FEIUnitStats St = Data->UnitStats(Prototype, true);
			A.Armors = St.Wears;
			A.Weapons.Reset();
			if (!St.Weapon.IsEmpty()) A.Weapons.Add(St.Weapon);
			A.ArmorWear.Init(0.0f, A.Armors.Num());
			A.WeaponWear.Init(0.0f, A.Weapons.Num());
			A.WeaponSlots.Reset();
			if (!FR->bSpells)
			{
				A.Spells.Reset();
				for (const std::string& S : ei::play::heroSpells(*Data->Game().db, TCHAR_TO_UTF8(*Prototype)))
				{
					A.Spells.Add(UTF8_TO_TCHAR(S.c_str()));
				}
			}
		}
	}
	if (TR)
	{
		CopyRecordItems(A, *TR);  // every waiting record's copy, a guest's role too (CL-507)
	}
	else
	{
		TU->Armors = A.Armors;
		TU->Weapons = A.Weapons;
		TU->WeaponInstances.Reset();
		TU->WeaponCellInstances.Reset();
		TU->ArmorWear = A.ArmorWear;
		TU->WeaponWear = A.WeaponWear;
		TU->ArmorWear.SetNum(TU->Armors.Num());
		TU->WeaponWear.SetNum(TU->Weapons.Num());
		TU->WeaponSlots = A.WeaponSlots;
		TU->EnsureWeaponCellInstances();
		TU->QuickItems = A.QuickItems;
		TU->Spells = A.Spells;
		TU->RefreshEquipment();
	}
	++ItemCopies;
	return true;
}

void AEIPlayGameMode::CaptureLuaPartyLoot(FEILuaPartyLoot& Out) const
{
	Out = {};
	const auto& Mods = EIMods::Current();
	if (Mods.missions.empty() && Mods.spellScripts.empty()) return;
	const auto* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!GS) return;
	FEICoopPurseScope CampaignPurse(UEICoopSessionSubsystem::Get(this), 0);
	Out.bValid = true;
	Out.Name = CurrentParty;
	Out.Money = GS->Money;
	for (const auto& Item : GS->Bag)
		if (!IsQuestItem(Item.Key)) Out.Bag.Add(Item.Key, Item.Value);
	// RestorePlayerItems returns every item in network play. The campaign
	// bag also exposes stored gear to the UI, but it is no longer loose loot.
	if (!EICoopSessionIdentity::MenuSession() && !EILmp::Active(this)) Out.Held = Out.Bag;
}

bool AEIPlayGameMode::MovePartyLoot(const FString& From, const FString& To, bool bCopy, bool bStoredOnly)
{
	AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!GS)
	{
		++PartyOpsRefused;
		return false;
	}
	const FString Source = ResolveParty(From), Target = ResolveParty(To);
	// move_loot: the quest items through the stored snapshots (the active
	// party's too); CopyLoot clears the destination's first, also when both
	// names are one party.
	{
		ei::training::QuestBags Bags = QuestBagsIn(QuestParty, PartyQuestItems, HeldQuestItems);
		ei::training::moveQuestLoot(Bags, TCHAR_TO_UTF8(*Source), TCHAR_TO_UTF8(*Target), bCopy, bStoredOnly);
		QuestBagsOut(Bags, QuestParty, PartyQuestItems, HeldQuestItems);
	}
	// NamedPartyRecords::Find returns the stored record even for the
	// deployed party. The legacy script host still uses the active purse.
	auto Bag = [this, GS, bStoredOnly](const FString& Name, TMap<FString, int32>*& OutBag, int32*& OutMoney)
	{
		if (bStoredOnly && LuaPartyLoot.bValid && Name == LuaPartyLoot.Name)
		{
			OutBag = &LuaPartyLoot.Bag;
			OutMoney = &LuaPartyLoot.Money;
			return;
		}
		if (Name == CurrentParty)
		{
			OutBag = &GS->Bag;
			OutMoney = &GS->Money;
			return;
		}
		FEISavedParty* P = FindStored(Name);
		if (!P)
		{
			P = &StoredParties.AddDefaulted_GetRef();
			P->Name = Name;
		}
		OutBag = &P->Bag;
		OutMoney = &P->Money;
	};
	TMap<FString, int32>* FromBag = nullptr;
	TMap<FString, int32>* ToBag = nullptr;
	int32* FromMoney = nullptr;
	int32* ToMoney = nullptr;
	Bag(Target, ToBag, ToMoney);  // a new entry first: the source's pointer then stays valid
	Bag(Source, FromBag, FromMoney);
	if (Source != Target)
	{
		Bag(Target, ToBag, ToMoney);
	}
	// The live quest items are not loot: kept out of the move, back afterwards.
	TMap<FString, int32> KeptFrom, KeptTo;
	auto Split = [this](TMap<FString, int32>& Bag, TMap<FString, int32>& Kept)
	{
		for (auto It = Bag.CreateIterator(); It; ++It)
		{
			if (IsQuestItem(It.Key()))
			{
				Kept.Add(It.Key(), It.Value());
				It.RemoveCurrent();
			}
		}
	};
	Split(*FromBag, KeptFrom);
	if (Source != Target)
	{
		Split(*ToBag, KeptTo);
	}
	std::map<std::string, int> A = PartyBagIn(*FromBag), B = Source == Target ? A : PartyBagIn(*ToBag);
	int AM = *FromMoney, BM = Source == Target ? AM : *ToMoney;
	if (Source == Target)
	{
		ei::training::moveLoot(A, AM, A, AM, bCopy, true);
		*FromBag = PartyBagOut(A);
		*FromMoney = AM;
	}
	else
	{
		ei::training::moveLoot(A, AM, B, BM, bCopy, false);
		*ToBag = PartyBagOut(B);
		*ToMoney = BM;
	}
	for (const TPair<FString, int32>& P : KeptFrom)
	{
		FromBag->FindOrAdd(P.Key) += P.Value;
	}
	for (const TPair<FString, int32>& P : KeptTo)
	{
		ToBag->FindOrAdd(P.Key) += P.Value;
	}
	++LootMoves;
	return true;
}

void AEIPlayGameMode::ApplyRecord(AEIUnit* U, const FEISavedUnit& P) const
{
	if (U) EIUnitView::ApplyCharacterRecord(*U, P, false);
}

bool AEIPlayGameMode::RedeployParty()
{
	// redeploy_party: the party's units leave and its records come back where
	// its first hero stood, facing its way, 1.5 m apart in rows of three.
	const AEIUnit* First = nullptr;
	for (const AEIUnit* U : Party)
	{
		First = !First && U && U->MercNumber < 0 ? U : First;
	}
	if (!First || !Map)
	{
		++PartyOpsRefused;
		return false;
	}
	const FVector At = First->GetActorLocation();
	const float Yaw = First->GetActorRotation().Yaw;
	// redeploy_party: the original's script RedeployParty (0x4b6760) collects (CollectParty 0x590a40) and deploys
	// (0x590700), so the quest items are stored and this zone's come back.
	StorePartyQuestItems();
	CaptureLuaPartyLoot(LuaPartyLoot);
	TArray<FEISavedUnit> Records;
	if (bPartySwapped)
	{
		Records = SwappedRecords;
	}
	else
	{
		WritePartyRecords(Records);
	}
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	for (AEIUnit* U : TArray<AEIUnit*>(Party))
	{
		if (PC)
		{
			PC->RemoveMember(U);
		}
		if (Script)
		{
			Script->RemovePartyMember(U);
			Script->OnUnitRemoved(U);
		}
		RemoveUnit(U);
	}
	Party.Reset();
	PendingRecords.Reset();
	// The units a parked party kept in play are gone now: campaign_state.gd keeps its roster and a
	// return rebuilds it from the records written when it was parked (not from absent actors).
	for (FEISavedParty& Parked : StoredParties) Parked.bLive = false;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	int32 Slot = 0;
	// Port audit AUD-4816522: a record whose actor cannot be made stays a roster record (saved, and tried again by
	// the next redeployment), and the operation reports the failure instead of success.
	bool bComplete = true;
	// Q-44: a co-op or LMP game returns its members by Godot's rule (ReturningPartyRecord), as a guest's hero does.
	const bool bCoopReturn = EICoopSessionIdentity::MenuSession() || EILmp::Active(this);
	for (const FEISavedUnit& Stored : Records)
	{
		// CL-36: a deployed member's record comes back by the shared rule (whole, without effects, a fallen hire
		// dropped), as a co-op guest's hero returning from its role does.
		FEISavedUnit P = Stored;
		if (P.bPresent && !P.bPending && !ReturningPartyRecord(P, bCoopReturn)) continue;
		const FVector2D AtEI(At.X / 100.0, -At.Y / 100.0);
		const ei::Vec2 Off = ei::daylight::redeploySlotOffset(Slot);  // PAR-add4717
		const FVector2D Q = AtEI + FVector2D(Off.x, Off.y);
		FVector Spot(Q.X * 100.0, -Q.Y * 100.0, Map->HeightAtEI(Q.X, Q.Y) * 100.0f);
		FVector Walk;
		if (EINavQuery::Project(this, nullptr, Spot, 6.0f, Walk, FVector(300.0f, 300.0f, 400.0f)))
		{
			Spot = Walk;  // world.nav.nearest_walkable
		}
		const bool bHero = P.Merc < 0 && !P.bRoster;
		FEIUnitSpawn M;
		M.Prototype = P.Prototype.IsEmpty() ? FString(TEXT("Human Hero")) : P.Prototype;
		M.Name = bHero ? FString(TEXT("Zak")) : P.MobName;
		M.Template = P.LookTemplate;
		M.Texture = P.LookTexture;
		M.Parts = P.LookParts;
		M.Complexion = P.LookComplexion;
		// unit.gd figure_info: every party record but a hire or an animal keeps its authored face, Zak's
		// roster records (the Hadagan disguise and back, CL-50) included.
		M.bUsePrototypeFace = P.Merc < 0 && !P.bPetRecord && !EILmp::Active(this);
		M.bHasArmors = !P.bPending || P.bGear;
		M.Armors = P.Armors;
		M.bHasWeapons = !P.bPending || P.bGear;
		M.Weapons = P.Weapons;
		if (M.Template.IsEmpty() || (P.bPending && !P.bPresent))
		{
			// add_party_unit / the hero: the prototype's figure and complexion.
			const FEIUnitStats St = Data ? Data->UnitStats(M.Prototype, true) : FEIUnitStats();
			M.Template = St.Figure;
			M.Complexion = St.Complexion;
		}
		M.Location = Spot;
		M.Yaw = Yaw;
		AEIUnit* U = SpawnUnit(M, true);
		if (!U)
		{
			PendingRecords.Add(P);
			bComplete = false;
			continue;
		}
		++Slot;
		U->bRosterUnit = P.bRoster;
		U->MercNumber = P.Merc;
		U->VillageSide = P.VillageSide;
		if (P.bRoster && U->DisplayName.IsEmpty())
		{
			U->SetNameSource(P.MobName, {ei::unitview::NameKind::PrototypeTitle, TCHAR_TO_UTF8(*P.MobName)});
		}
		if (P.bPresent && !P.bPending)
		{
			U->RestoreState(P);
			U->TeleportTo(Spot + FVector(0, 0, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() + 2.0f), FRotator(0.0f, Yaw, 0.0f), false, true);
			if (!P.DisplayName.IsEmpty())
			{
				EIUnitView::RestoreName(*U, P);
			}
		}
		else
		{
			ApplyRecord(U, P);
		}
		Party.Add(U);
	}
	RedeployPets(At, Yaw, Slot);
	TArray<AEIUnit*> Members;
	for (AEIUnit* U : Party)
	{
		Members.Add(U);
	}
	if (Script && !Script->ReplaceParty(Members))
	{
		bComplete = false;  // the script identity plan was refused
	}
	if (PC)
	{
		PC->SetParty(Members);
		EIAddControlledMembers(Units, *PC);  // the recreated pets stay in numbered selection (AUD-ce15ed6)
	}
	SwappedRecords.Reset();
	bPartySwapped = false;
	++Redeploys;
	if (!bComplete)
	{
		++PartyOpsRefused;
		UE_LOG(LogTemp, Warning, TEXT("EI RedeployParty: %d of %d records deployed"), Party.Num(), Records.Num());
	}
	return bComplete;
}

FString AEIPlayGameMode::PartyRosterText() const
{
	TArray<FString> Rows, Names;
	for (const AEIUnit* U : Party) if (U) Names.Add(U->Prototype);
	for (const FEISavedUnit& P : PendingRecords) Names.Add(P.Prototype + TEXT("?"));
	Rows.Add(FString::Printf(TEXT("%s[%s]"), *CurrentParty, *FString::Join(Names, TEXT(","))));
	for (const FEISavedParty& S : StoredParties)
	{
		Names.Reset();
		for (const FEISavedUnit& P : S.Members) Names.Add(P.Prototype);
		Rows.Add(FString::Printf(TEXT("%s[%s] live%d"), *S.Name, *FString::Join(Names, TEXT(",")), S.bLive ? 1 : 0));
	}
	return FString::Join(Rows, TEXT(" | "));
}

void AEIPlayGameMode::RecalcMercBriefings()
{
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (!Script || !Script->IsRunning())
	{
		return;
	}
	std::array<ei::training::MercRoster, 11> Mercs{};
	int32 Hired = 0;
	auto Dead = [Script](int32 N) { return Script->Var("adeadn" + std::to_string(N)) >= 1.0f; };
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	std::vector<ei::training::MercHolder> Held;  // the shared world's companions and their players
	auto Count = [&](int32 Merc, const FString& Name, int32 Slot, bool bAlive)
	{
		if (Merc >= 1 && Merc <= 10)
		{
			Held.push_back({Merc, Session ? (long long)Session->MercOwner(Merc) : 0LL, !Dead(Merc)});
			if (Session && Session->MercOwner(Merc) > 0)
			{
				Mercs[size_t(Merc)].known = true;  // another player's (vm.gd _merc_of)
				return;
			}
			Mercs[size_t(Merc)].known = Mercs[size_t(Merc)].here = true;
			Hired += Dead(Merc) ? 0 : 1;
			return;
		}
		for (int32 I = 1; I <= 10; ++I)
		{
			Mercs[size_t(I)].named |= Name.Equals(UTF8_TO_TCHAR(ei::training::mercName(I).c_str()), ESearchCase::IgnoreCase);
		}
		Hired += Slot > 0 && bAlive ? 1 : 0;
	};
	// The current party: its units and waiting records, or its swapped records.
	int32 Slot = 0;
	if (bPartySwapped)
	{
		for (const FEISavedUnit& P : SwappedRecords)
		{
			Count(P.Merc, P.bRoster ? P.MobName : FString(), P.Merc >= 0 ? -1 : Slot, !P.bDead);
			Slot += P.Merc >= 0 ? 0 : 1;
		}
	}
	else
	{
		for (const AEIUnit* U : Party)
		{
			if (U)
			{
				Count(U->MercNumber, U->bRosterUnit ? U->MobName : FString(), U->MercNumber >= 0 ? -1 : Slot, U->IsAlive());
				Slot += U->MercNumber >= 0 ? 0 : 1;
			}
		}
		for (const FEISavedUnit& P : PendingRecords)
		{
			Count(P.Merc, P.MobName, Slot++, !P.bDead);  // as the swapped records (AUD-e792917)
		}
	}
	// A record waiting to travel (merc_travel) is recruited, not here.
	for (const FEISavedUnit& P : WaitingMercs)
	{
		if (P.Merc >= 1 && P.Merc <= 10)
		{
			Mercs[size_t(P.Merc)].known = true;
		}
	}
	// A mercenary another party holds is recruited, not here.
	for (const FEISavedParty& Other : StoredParties)
	{
		for (const FEISavedUnit& P : Other.Members)
		{
			if (P.Merc >= 1 && P.Merc <= 10)
			{
				Mercs[size_t(P.Merc)].known = true;
			}
		}
	}
	const auto Writes = ei::training::mercBriefings(TCHAR_TO_UTF8(*CurrentZone), [Script](const std::string& K) { return Script->Var(K); }, Mercs, Hired);
	std::map<std::string, float> Final;
	for (const auto& [K, V] : Writes)
	{
		Final[K] = V;
	}
	TArray<FString> Open;
	for (const auto& [K, V] : Final)
	{
		if (Script->Var(K) != V)
		{
			Script->SetVar(K, V);
		}
		if (V != 0.0f)
		{
			Open.Add(FString::Printf(TEXT("%s=%g"), UTF8_TO_TCHAR(K.c_str()), V));
		}
	}
	MercBriefingLast = FString::Join(Open, TEXT(","));
	++MercBriefingRecalcs;
	// Each connected guest: its own companions counted, its own variables (vm.gd set_pvar per player).
	for (const int64 Guest : Session ? Session->PresentGuestOwners() : TArray<int64>())
	{
		std::array<ei::training::MercRoster, 11> Own{};
		for (int32 I = 1; I <= 10; ++I)
		{
			Own[size_t(I)].known = Mercs[size_t(I)].known || Mercs[size_t(I)].here;  // recruited by someone; mercRosterFor marks its own
		}
		const int32 GuestHired = ei::training::mercRosterFor(Guest, Held, Own);
		const auto GuestWrites = ei::training::mercBriefings(TCHAR_TO_UTF8(*CurrentZone),
			[Session, Guest, Script](const std::string& K) { return Session->MercVar(Guest, K, Script->Var(K)); }, Own, GuestHired);
		for (const auto& [K, V] : GuestWrites)
		{
			Session->SetMercVar(Guest, K, V);
		}
	}
}

void AEIPlayGameMode::MercBriefingDone(const FString& Key, int64 ByPlayer)
{
	const std::pair<int, int> T = ei::training::mercTopic(TCHAR_TO_UTF8(*Key));
	// The story's own farewell key b.merc<i>.n<i>_10 (its script removes the
	// unit): merc_travel keeps the record first.
	if (const int32 F = ei::training::mercFarewell(TCHAR_TO_UTF8(*Key)); F > 0 && T.second != 10)
	{
		KeepTravellingMerc(F);
	}
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (T.first > 0 && Script)
	{
		const int32 N = T.first;
		// vm.gd _merc_of(i, player): only the player whose companion it is dismisses it.
		UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
		const bool bMine = (Session ? Session->MercOwner(N) : 0) == FMath::Max<int64>(ByPlayer, 0);
		const bool bHere = Party.ContainsByPredicate([N](const AEIUnit* U) { return U && U->MercNumber == N; });
		switch (T.second)
		{
		case 8:
			if (Session && ByPlayer > 0) Session->SetMercVar(ByPlayer, TCHAR_TO_UTF8(*Key.ToLower()), 0.0f);
			else Script->SetVar(TCHAR_TO_UTF8(*Key.ToLower()), 0.0f);
			break;
		case 1:
		case 3:
			Script->SetVar("amerc_" + std::to_string(N), 2.0f);
			MercBriefingHires += HireMerc(N, ByPlayer) ? 1 : 0;
			break;
		case 2:
			if (bHere && bMine && DismissMerc(N))
			{
				++MercBriefingDismissals;
				if (Session) Session->ReleaseMerc(N);
			}
			// AUD-899f19d: a named slot (merc<N> without a recruited number) gets the same topic; the original
			// passes the named actor to the roster remover (FUN_00591de0 -> FUN_006620b0), so it leaves by name.
			else if (!bHere && bMine && RemoveFromParty(UTF8_TO_TCHAR(ei::training::mercName(N).c_str())))
			{
				++MercBriefingDismissals;
			}
			break;
		case 10:
			// The farewell: the unit leaves the world; merc_travel keeps its record.
			if (!bMine) break;
			MercBriefingDismissals += bHere ? 1 : 0;
			FarewellMerc(N);
			if (Session && !HasWaitingMerc(N)) Session->ReleaseMerc(N);
			break;
		default:
			break;
		}
	}
	RecalcMercBriefings();
}

void AEIPlayGameMode::PartySmoke()
{
	if (SmokeBriefingDone.IsEmpty() || bBriefingDoneRun || LoadedSave || Elapsed < PlaySeconds * 0.25f)
	{
		return;
	}
	bBriefingDoneRun = true;
	MercBriefingBefore = MercBriefingLast;
	TArray<FString> Keys;
	SmokeBriefingDone.ParseIntoArray(Keys, TEXT(","));
	for (const FString& Key : Keys)
	{
		MercBriefingDone(Key);
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
		{
			Script->SetVar(TCHAR_TO_UTF8(*Key), 2.0f);
		}
	}
}

void AEIPlayGameMode::PartyFields(FJsonObject& J) const
{
	J.SetStringField(TEXT("merc_briefings_before"), MercBriefingBefore);
	J.SetStringField(TEXT("merc_briefings"), MercBriefingLast);
	J.SetStringField(TEXT("merc_briefing_counts"), FString::Printf(TEXT("recalcs %d hires %d dismissals %d"), MercBriefingRecalcs,
		MercBriefingHires, MercBriefingDismissals));
	J.SetStringField(TEXT("party_current"), CurrentParty);
	// The quest items: the bag's (owned by QuestParty) and the snapshots.
	TArray<FString> LiveQuest, Bags;
	if (const AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		for (const TPair<FString, int32>& P : GS->Bag)
		{
			if (IsQuestItem(P.Key))
			{
				LiveQuest.Add(P.Key);
			}
		}
	}
	for (const TPair<FString, FEIQuestBag>& B : PartyQuestItems)
	{
		TArray<FString> Ids;
		B.Value.Items.GetKeys(Ids);
		Bags.Add((B.Key.IsEmpty() ? FString(TEXT("main")) : B.Key) + TEXT("=") + FString::Join(Ids, TEXT("+")));
	}
	J.SetStringField(TEXT("party_quest_live"), FString::Join(LiveQuest, TEXT(",")));
	J.SetStringField(TEXT("party_quest_owner"), QuestParty.IsEmpty() ? FString(TEXT("main")) : QuestParty);
	J.SetStringField(TEXT("party_quest_bags"), FString::Join(Bags, TEXT(" ")));
	TArray<FString> HeldIds;
	HeldQuestItems.Items.GetKeys(HeldIds);
	J.SetStringField(TEXT("party_quest_held"), FString::Join(HeldIds, TEXT(",")));
	J.SetNumberField(TEXT("party_quest_collections"), QuestCollections);
	MercTravelFields(J);
	if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
	{
		Spells->CharmFields(J);  // charms, tame stages and pets
	}
	// Units spawned with their .mob record's own stats (Combat.mob_import).
	TArray<FString> Imported;
	for (const AEIUnit* U : Units)
	{
		if (U && U->bMobImported)
		{
			Imported.Add(FString::Printf(TEXT("%s (%s) hp %.1f/%.1f mana %.1f/%.1f tame %.0f steal %.0f arc %.1f sight %.0f"), *U->MobName,
				*U->Prototype, U->HP, U->Stats.MaxHP, U->Mana, U->Stats.MaxMana, U->Stats.TameSkills, U->Stats.StealValue, U->Stats.VisionArc,
				U->Stats.Sight));
		}
	}
	J.SetNumberField(TEXT("units_mob_imported"), Imported.Num());
	J.SetNumberField(TEXT("pets_deployed"), PetsDeployed);
	// Named parties' pets: those waiting for their party, by party label.
	TArray<FString> Waiting;
	for (const FEISavedUnit& W : WaitingPets)
	{
		Waiting.Add(FString::Printf(TEXT("%s@%s"), *W.Prototype, W.PetParty.IsEmpty() ? TEXT("main") : *W.PetParty));
	}
	J.SetStringField(TEXT("pets_waiting"), FString::Join(Waiting, TEXT(", ")));
	J.SetNumberField(TEXT("pet_redeploys"), PetRedeploys);
	J.SetStringField(TEXT("pet_party_deployed"), DeployedPetParty);
	// The hit roll's terms: the hero's last blow, and each prototype's figure radius.
	if (const AEIUnitAI* HeroAI = !Party.IsEmpty() && Party[0] ? Cast<AEIUnitAI>(Party[0]->GetController()) : nullptr)
	{
		J.SetStringField(TEXT("hero_hit_adjust"), FString::Printf(TEXT("%.4f,%.4f"), HeroAI->LastHitAdjust.X, HeroAI->LastHitAdjust.Y));
	}
	TMap<FString, float> Radii;
	for (const AEIUnit* U : Units)
	{
		if (U && U->Figure)
		{
			Radii.Add(U->Prototype, U->Figure->FigureRadius);
		}
	}
	Radii.KeySort([](const FString& A, const FString& B) { return A < B; });
	TArray<FString> RadiusText;
	for (const TPair<FString, float>& R : Radii)
	{
		RadiusText.Add(FString::Printf(TEXT("%s=%.4f"), *R.Key, R.Value));
	}
	J.SetStringField(TEXT("figure_radii"), FString::Join(RadiusText, TEXT(",")));
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		// The level script's running instances in saves (EIScriptSave.cpp).
		J.SetNumberField(TEXT("script_threads_saved"), Script->ThreadsSaved);
		J.SetNumberField(TEXT("script_threads_restored"), Script->ThreadsRestored);
		J.SetNumberField(TEXT("script_threads_dropped"), Script->ThreadsDropped);
		// vm.gd story_orders (EIScriptSave.cpp): saved, commanded again, and those under way now.
		J.SetNumberField(TEXT("script_orders_saved"), Script->OrdersSaved);
		J.SetNumberField(TEXT("script_orders_restored"), Script->OrdersRestored);
		J.SetStringField(TEXT("script_orders_live"), Script->OrdersText());
		J.SetStringField(TEXT("script_orders_restored_moves"), Script->RestoredMovesText());
	}
	J.SetNumberField(TEXT("pets_left_zone"), PetsLeftZone);
	J.SetStringField(TEXT("units_mob_imported_list"), FString::Join(Imported, TEXT(" | ")));
	J.SetBoolField(TEXT("party_swapped"), bPartySwapped);
	TArray<FString> Stored, Swapped;
	for (const FEISavedParty& P : StoredParties)
	{
		TArray<FString> Members;
		for (const FEISavedUnit& M : P.Members)
		{
			Members.Add(FString::Printf(TEXT("%s/%s"), *M.MobName, *M.Prototype));
		}
		Stored.Add(FString::Printf(TEXT("'%s' [%s] money %d bag %d"), *P.Name, *FString::Join(Members, TEXT(",")), P.Money, P.Bag.Num()));
	}
	for (const FEISavedUnit& M : SwappedRecords)
	{
		Swapped.Add(FString::Printf(TEXT("%s/%s"), *M.MobName, *M.Prototype));
	}
	J.SetStringField(TEXT("parties_stored"), FString::Join(Stored, TEXT(" | ")));
	J.SetStringField(TEXT("party_swapped_records"), FString::Join(Swapped, TEXT(",")));
	J.SetStringField(TEXT("party_counts"), FString::Printf(TEXT("created %d swaps %d stats %d items %d loot %d redeploys %d refused %d"),
		PartiesCreated, PartySwaps, StatCopies, ItemCopies, LootMoves, Redeploys, PartyOpsRefused));
	TArray<FString> Shown;
	for (const AEIUnit* U : Party)
	{
		if (U)
		{
			TArray<FString> Levels;
			for (int32 L : U->Skills)
			{
				Levels.Add(FString::FromInt(L));
			}
			Shown.Add(FString::Printf(TEXT("%s (%s) %s hp=%.2f/%.2f exp=%g total=%g skills=%s attrs=%g,%g,%g grants=%d,%d,%d armors=%d weapons=%d"),
				*U->DisplayName, *U->Prototype, *U->MobName, U->HP, U->Stats.MaxHP, U->Experience, U->TotalExperience, *FString::Join(Levels, TEXT(",")),
				U->Stats.Str, U->Stats.Dex, U->Stats.Intel, U->GrantStr, U->GrantDex, U->GrantInt, U->Armors.Num(), U->Weapons.Num()));
		}
	}
	J.SetStringField(TEXT("party_units"), FString::Join(Shown, TEXT(" | ")));
	if (const AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		J.SetStringField(TEXT("party_purse"), FString::Printf(TEXT("money %d bag %d"), GS->Money, GS->Bag.Num()));
	}
}
