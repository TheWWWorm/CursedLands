#include "EICoopCommandFacade.h"
#include "EIServer.h"
#include "EIPlayerSwap.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionGameplayTypes.h"
#include "EIGamepadRing.h"
#include "EICharacterView.h"
#include "EIFormats_field_actor.h"
// The host's side of a guest's screens: Session.apply_command for its orders,
// Session.state_for and sync_state, CoopProgress.with_purse, share_found, the
// progress packages, Revive and the death rules across every player's hero.
#include "Dom/JsonObject.h"
#include "EIFormats_campgrants.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EIDaylightSubsystem.h"
#include "EICampaignSubsystem.h"
#include "EIPlayGameModeInternal.h"
#include "EICoopFrontend.h"
#include "Kismet/GameplayStatics.h"
#include "EICoopGuest.h"
#include "EICoopBroadcast.h"
#include "EICoopDb.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIEquipmentView.h"
#include "EIHUD.h"
#include "EILmp.h"
#include "EIQuestLights.h"
#include "EIRainSnow.h"
#include "EISandStorm.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EILever.h"
#include "EIAudioSubsystem.h"
#include "EIBeltCast.h"
#include "EIOrderMarks.h"
#include "EIFormats_marks.h"
#include "EITutorial.h"
#include "EISideQuests.h"
#include "EIUnitFog.h"
#include "EIMusicSubsystem.h"
#include "EIFormats_controls.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EITravelMap.h"
#include "EISeatScreens.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "EIUnitPanelDetails.h"
#include "EIUnrealConvert.h"
#include "EngineUtils.h"
#include "Engine/GameInstance.h"
#include "Engine/NetConnection.h"
#include "Engine/World.h"
#include "Misc/Crc.h"
#include "Misc/Guid.h"
#include "EISavedEffects.h"
#include <limits>

using ei::coopguest::Order;

namespace
{
AEIPlayGameState* GuestGS(const FEICoopSessionAuthority& A)
{
	const UWorld* World = A.World.Get();
	return World ? World->GetGameState<AEIPlayGameState>() : nullptr;
}
// CL-1026. Where a purse's money and bag stand now, by its key (PurseKey: -1 the campaign's, else its guest): in the
// game state while SwapPurse has it there, else in its own store. The one place that tells which: whoever writes a
// store itself while its purse is out loses that, since SwapPurse writes the game state's over it. The campaign's
// has no place while it stands in a game state that is gone.
struct FPurseAt
{
	int32* Money = nullptr;
	TMap<FString, int32>* Bag = nullptr;
};
FPurseAt PurseAt(FEICoopSessionAuthority& A, int64 Key)
{
	AEIPlayGameState* GS = (Key < 0 ? A.ActivePurse < 0 : A.ActivePurse == Key) ? GuestGS(A) : nullptr;
	if (GS) return {&GS->Money, &GS->Bag};
	if (Key < 0) return A.ActivePurse < 0 ? FPurseAt() : FPurseAt{&A.CampaignMoney, &A.CampaignBag};
	auto* G = A.Guests.Find(Key);
	return G ? FPurseAt{&G->Money, &G->Bag} : FPurseAt();
}
// coop_progress.gd joiners' key: the player's name, trimmed, in lower case.
FString GuestKey(const FString& Name)
{
	return Name.TrimStartAndEnd().ToLower();
}
bool HasCheckpointBody(const FEISavedCoopGuest& Row)
{
	return Row.bHero && (Row.Hero.bDead || Row.Hero.MaxHP > 0.0f);
}

int32 LivingCampaignHeroes(const FEICoopSessionAuthority& A, const AEIPlayGameMode& Mode)
{
	// Retained orphans have no current player and do not prevent defeat.
	const auto LivingHero = [](const AEIUnit* Hero)
	{
		return Hero && Hero->MercNumber < 0 && !Hero->bPet && Hero->IsAlive();
	};
	const auto& Game = *A.Gameplay;
	int32 Living = 0;
	for (const AEIUnit* Hero : Mode.Party) Living += LivingHero(Hero);
	for (const auto& Peer : A.Peers)
		if (Peer->Admitted && !Peer->Closing && Peer->Controller.IsValid() && Peer->Owner.value > 0
			&& Game.Peers.Contains(Peer->Handle.value) && Game.Core
			&& Game.Core->currentPeer(Peer->Handle.value, Peer->Owner.value))
			Living += LivingHero(Game.Entities.FindRef(Game.OwnerEntity.FindRef(Peer->Owner.value)).Get());
	// PAR-994eeb8 (owner Q-171 / Q-176): a connected guest alive at the base on its own trip (GH-314) keeps the
	// party alive; its hero stands in its held context. The party is split, not reduced: no game over while that
	// guest lives, the fallen revived when it walks back or respawned as the settings allow. One rule for every seat
	// (the host's authority decides the death). Not under LMP, whose players' zones are their own games.
	if (A.LmpOwners.split() && A.World.IsValid() && !EILmp::Active(A.World.Get()))
	{
		const std::string HostZone = A.LmpOwners.zoneOf(0);
		for (const auto& Peer : A.Peers)
		{
			const int64 Owner = Peer ? Peer->Owner.value : 0;
			if (!Peer || !Peer->Admitted || Peer->Closing || Owner <= 0 || !A.LmpOwners.has(Owner)) continue;
			const std::string Zone = A.LmpOwners.zoneOf(Owner);
			if (Zone == HostZone) continue;
			if (const auto Away = A.HeldGameplay.FindRef(UTF8_TO_TCHAR(Zone.c_str())); Away.IsValid() && Away != A.Gameplay)
				Living += LivingHero(Away->Entities.FindRef(Away->OwnerEntity.FindRef(Owner)).Get());
		}
	}
	return Living;
}

// GH-316: the offers' rows as the pure rule reads them.
void SavedHeroRowsOf(const UEISaveGame& Save, std::vector<ei::coopguest::SavedHero>& Out)
{
	Out.clear();
	for (const FEISavedCoopGuest& Row : Save.CoopGuests)
	{
		if (Row.Key.IsEmpty() || !Row.bHero) continue;
		ei::coopguest::SavedHero& Offer = Out.emplace_back();
		Offer.key = TCHAR_TO_UTF8(*Row.Key);
		Offer.name = TCHAR_TO_UTF8(*Row.Name);
		Offer.prototype = TCHAR_TO_UTF8(*Row.Hero.Prototype);
		Offer.experience = Row.Hero.TotalExperience;
		for (const FString& Item : Row.Hero.Armors) Offer.gear.push_back(TCHAR_TO_UTF8(*Item));
		for (const FString& Item : Row.Hero.Weapons) Offer.gear.push_back(TCHAR_TO_UTF8(*Item));
		Offer.classHero = Row.bCampaignPurse;
	}
}
std::map<std::string, int64_t> HolderMap(const FEICoopSessionAuthority& A)
{
	std::map<std::string, int64_t> Out;
	for (const auto& H : A.HeroHolders) Out[TCHAR_TO_UTF8(*H.Key)] = H.Value;
	return Out;
}
bool AwaitingCheckpointSurvivor(const FEICoopSessionAuthority& A)
{
	for (const auto& Peer : A.Peers)
	{
		const auto* Controller = Peer->Controller.Get();
		const int64 Owner = Peer->Owner.value;
		if (!Peer->Admitted || Peer->Closing || !Controller || Owner <= 0
			|| A.Gameplay->Peers.Contains(Peer->Handle.value)) continue;
		const FEISavedUnit* Body = A.CheckpointBodies.Find(Owner);
		if (!Body && Peer->Brought.IsValid())
			if (const auto* Row = A.SavedGuests.Find(UEICoopSessionSubsystem::Get(Controller)->SavedRowKey(*Peer, Controller->SessionDisplayName())); Row && HasCheckpointBody(*Row))
				Body = &Row->Hero;
		if (Body && !Body->bDead && Body->HP > 0.0f) return true;
	}
	return false;
}

void ResolveCampaignDeath(FEICoopSessionAuthority& A, AEIPlayGameMode& Mode, AEIUnit& Unit, int32 Living, double Now)
{
	switch (ei::coopguest::onHeroDied(Living, UEIGameplaySettings::ReviveNow() == 1))
	{
	case ei::coopguest::Death::GameOver:
		Mode.GameOver(TEXT("game_over"), TEXT("game_over_msg"), false);
		break;
	case ei::coopguest::Death::Respawn:
		A.Respawns.Add({&Unit, Now + ei::coopguest::RespawnDelay});
		break;
	default:
		break;
	}
}

ei::coopguest::Toll CampaignRespawnToll(UEIGameDataSubsystem& Data, const AEIUnit& Unit, int32 Money)
{
	return ei::coopguest::respawnToll(Money, Unit.TotalExperience,
		Data.Game().aiValue("LMP", "Lost Money", 0.05f), Data.Game().aiValue("LMP", "Lost XP", 0.05f));
}

// CL-974: the toll out of that purse; the debt it adds.
template <class M> float PayRespawnToll(UEIGameDataSubsystem& Data, const AEIUnit& Unit, M& Money)
{
	const auto Toll = CampaignRespawnToll(Data, Unit, Money);
	Money -= Toll.money;
	return Toll.debt;
}

// CampaignState.add_item: only a campaign has a common story list. In network play
// even a quest item stays with the character who found, received or spent it.
bool CampaignQuestItem(const UObject* Context, const FString& Id)
{
	return !EILmp::Active(Context) && UEIGameDataSubsystem::IsQuestItem(Context, Id);
}
// CL-393: CampaignState's bag: the game state's, or the campaign's store while a guest's purse stands in it.
const TMap<FString, int32>* CampaignBagOf(const FEICoopSessionAuthority& A)
{
	return PurseAt(const_cast<FEICoopSessionAuthority&>(A), -1).Bag;  // read only
}
// The campaign's quest items (state.quest_items): the campaign bag's, wherever it stands now.
TMap<FString, int32> CampaignQuestItems(const FEICoopSessionAuthority& A, const UObject* Context)
{
	TMap<FString, int32> Out;
	if (const TMap<FString, int32>* Bag = CampaignBagOf(A))
		for (const TPair<FString, int32>& Item : *Bag)
			if (Item.Value > 0 && CampaignQuestItem(Context, Item.Key)) Out.Add(Item.Key, Item.Value);
	return Out;
}
// Checkpoint.story(st, zone) on the host: its variables, the zones it reached (stored and the current one),
// side quests, the campaign's quest items, the zone and its lead hero.
ei::coopguest::Story HostStory(const FEICoopSessionAuthority& A, const UObject* Context)
{
	ei::coopguest::Story S;
	if (const auto* Script = UEIScriptSubsystem::Get(Context))
		for (const auto& V : Script->VarList()) S.vars[V.first] = V.second;
	const auto* Campaign = UEICampaignSubsystem::Get(Context);
	if (Campaign)
	{
		for (const FString& Z : Campaign->StoredZoneIds()) S.visited.push_back(TCHAR_TO_UTF8(*Z));
		for (const auto& Q : Campaign->SideQuests) S.sideQuests[TCHAR_TO_UTF8(*Q.Key)] = TCHAR_TO_UTF8(*Q.Value);
	}
	if (!A.ZoneNow.IsEmpty()) S.visited.push_back(TCHAR_TO_UTF8(*A.ZoneNow));
	for (const auto& Q : CampaignQuestItems(A, Context)) S.questItems[TCHAR_TO_UTF8(*Q.Key)] = Q.Value;
	S.zone = TCHAR_TO_UTF8(*A.ZoneNow);
	const UWorld* World = A.World.Get();
	if (const auto* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
		for (const AEIUnit* U : Mode->Party)
			if (U && U->MercNumber < 0 && !U->bPet) {S.leadPrototype = TCHAR_TO_UTF8(*U->Prototype);break;}
	return S;
}
// CL-1027. What a player keeps of itself, for its progress package and for the host's save: its own hero and purse, not
// a role's (GuestRoles.personal), read in the world its party is in: the session's, or the base it visits alone
// (PAR-dabe42e, GitHub #314), where its hero stays when it drops out there.
struct FPersonalRecord
{
	const AEIUnit* Unit = nullptr;  // the unit it commands, a role's too
	bool bHero = false;
	FEISavedUnit Hero;
	int32 Money = 0;
	TMap<FString, int32> Bag;
};
FPersonalRecord PersonalRecord(FEICoopSessionAuthority& A, int64 Owner, const FEICoopSessionGuest& G)
{
	FPersonalRecord Out;
	if (const auto Game = EICoopOwnerContext(A, Owner)) Out.Unit = Game->Entities.FindRef(Game->OwnerEntity.FindRef(Owner)).Get();
	if (!G.RoleParty.IsEmpty())
	{
		Out.Hero = G.NormalHero;
		Out.bHero = true;
		Out.Money = G.NormalMoney;
		Out.Bag = G.NormalBag;
		return Out;
	}
	if (Out.Unit)
	{
		EICoopSessionCharacter::Snapshot(*Out.Unit, Out.Hero);
		Out.bHero = true;
	}
	if (const FPurseAt At = PurseAt(A, Owner); At.Money && At.Bag)
	{
		Out.Money = *At.Money;
		Out.Bag = *At.Bag;
	}
	return Out;
}
FString HostWorldSignature(const UObject* Context)
{
	const auto* Campaign = UEICampaignSubsystem::Get(Context);
	TMap<FString, TArray<uint8>> Zones;
	if (Campaign)
		for (const FString& Z : Campaign->StoredZoneIds())
			if (const TArray<uint8>* Bytes = Campaign->ZoneBytes(Z)) Zones.Add(Z, *Bytes);
	return EICoopGuest::WorldSignature(Zones);
}
// Checkpoint.adopt: the returning player's story becomes the host's checkpoint, all of it credited; its
// packages from now on replace its save's story (replace_checkpoint). Its hero and purse stay its own.
void AdoptHostCheckpoint(FEICoopSessionAuthority& A, FEICoopSessionGuest& G, const UObject* Context)
{
	const ei::coopguest::Story S = HostStory(A, Context);
	G.Vars.Reset();
	G.Credits.Reset();
	for (const auto& V : S.vars)
	{
		if (ei::coopguest::excludedVar(V.first)) continue;
		G.Vars.Add(UTF8_TO_TCHAR(V.first.c_str()), V.second);
		G.Credits.Add(UTF8_TO_TCHAR(V.first.c_str()), V.second);
	}
	G.Visited.Reset();
	for (const std::string& Z : S.visited) G.Visited.Add(FString(UTF8_TO_TCHAR(Z.c_str())).ToLower());
	G.CreditedZones = G.Visited;
	G.SideQuests.Reset();
	for (const auto& Q : S.sideQuests) G.SideQuests.Add(UTF8_TO_TCHAR(Q.first.c_str()), UTF8_TO_TCHAR(Q.second.c_str()));
	G.CreditedSideQuests = G.SideQuests;
	G.QuestItems = CampaignQuestItems(A, Context);
	G.CreditedQuestItems = G.QuestItems;
	G.CreditedZoneStates.Reset();
	if (const auto* Campaign = UEICampaignSubsystem::Get(Context))
		for (const FString& Z : Campaign->StoredZoneIds())
			if (const TArray<uint8>* Bytes = Campaign->ZoneBytes(Z)) G.CreditedZoneStates.Add(Z, *Bytes);
	G.bReplaceCheckpoint = true;
	G.Joiner.inSync = true;
	G.Joiner.clean = true;
	G.Joiner.present = true;
	G.LastPackage = 0;
}
// A saved entry back on a guest (CoopProgress.before_load: the save's moment).
void RestoreCheckpointHero(FEICoopSessionAuthority& A, int64 Owner, const FEISavedCoopGuest& Row)
{
	if (!Row.bHero) return;
	// The body below brings the effects; the carried copy is the character alone.
	EISavedEffects::Drop(A.CarriedHeroes.Add(Owner, Row.Hero));
	A.ArrivingHeroes.Remove(Owner);
	if (HasCheckpointBody(Row)) A.CheckpointBodies.Add(Owner, Row.Hero);
}

// What both kinds of guest own beside the purse: the script state and the followers, lent to the host while the player
// is away (CL-1070: a class hero's companions and pets stayed the host's). Restore it by checkpoint identity,
// including when a different seat rejoins.
void RestoreGuestFollowers(FEICoopSessionAuthority& A, int64 Owner, const FEISavedCoopGuest& Row)
{
	A.Guests.FindOrAdd(Owner).GodMode = Row.GodMode;
	for (const FGuid& C : Row.ScriptControls) A.ScriptControlOwners.Add(C, Owner);
	for (const int32 N : Row.Mercs) A.MercOwners.Add(N, Owner);
	for (const FGuid& P : Row.Pets) A.PetOwners.Add(P, Owner);
}

void AdoptSaved(const UObject* Context, FEICoopSessionAuthority& A, FEICoopSessionGuest& G, int64 Owner, const FEISavedCoopGuest& Row)
{
	G.bOwnPurse = true;
	G.Name = Row.Name;
	G.Tally = Row.Tally;
	G.Sequence = Row.Sequence;
	G.Money = Row.Money;
	G.Bag = Row.Bag;
	UEIGameDataSubsystem::CanonicalBag(Context, G.Bag);  // the save's bag migration, as the host's own (AUD-e8c6166)
	G.Vars = Row.Vars;
	G.Credits = Row.Credits;
	G.Visited = TSet<FString>(Row.Visited);
	G.CreditedZones = TSet<FString>(Row.CreditedZones);
	G.QuestItems = Row.QuestItems;
	G.CreditedQuestItems = Row.CreditedQuestItems;
	G.CreditedZoneStates.Reset();
	for (const FEISavedZone& Z : Row.ZoneStates) G.CreditedZoneStates.Add(Z.Id, Z.Bytes);
	G.SideQuests = Row.SideQuests;
	G.CreditedSideQuests = Row.CreditedSideQuests;
	G.CheckpointHost = Row.CheckpointHost;
	G.CheckpointWorld = Row.CheckpointWorld;
	G.bReplaceCheckpoint = Row.bReplaceCheckpoint;
	G.LastPackage = 0;
	// A rollback is no shared continuity: the next zone decides again (Godot clears in_sync / clean).
	G.Joiner = ei::coopguest::Joiner();
	RestoreCheckpointHero(A, Owner, Row);
}
TArray<FString> Lower(const TArray<FString>& In, int32 Limit)
{
	TArray<FString> Out;
	for (const FString& S : In)
	{
		if (Out.Num() >= Limit) break;
		if (!S.IsEmpty() && S.Len() <= 128) Out.Add(S.ToLower());
	}
	return Out;
}
// The bag's counts in its order, quest items left out (CoopProgress: they are never copied, the party has one list).
// AUD-987927e: the counts themselves, not a string per copy.
std::vector<std::pair<std::string, int>> CopyableCounts(const TMap<FString, int32>& Bag, const ei::Database* Db)
{
	std::vector<std::pair<std::string, int>> Out;
	Out.reserve(size_t(Bag.Num()));
	for (const TPair<FString, int32>& P : Bag)
	{
		std::string Id = TCHAR_TO_UTF8(*P.Key);
		if (P.Value <= 0 || UEIGameDataSubsystem::IsQuestItem(Db, Id)) continue;
		Out.emplace_back(std::move(Id), int(P.Value));
	}
	return Out;
}
}  // namespace

int64 UEICoopSessionSubsystem::GuestOwnerOf(const AEIUnit* Unit) const
{
	const int64 Owner = HeroOwner(Unit);
	return Owner > 0 ? Owner : -1;
}

int64 UEICoopSessionSubsystem::PartyOwnerOf(const AEIUnit* Unit) const
{
	const int64 Hero = HeroOwner(Unit);
	return Hero >= 0 ? Hero : FollowerOwnerOf(Unit);
}

const TCHAR* const UEICoopSessionSubsystem::SpellKeyPrefix = TEXT("guest:");
static const FEICoopSessionGameplayState* SpellContext(const FEICoopSessionAuthority& A, const AEIPlayGameMode& Mode)
{
	if (A.Gameplay && A.Gameplay->Mode.Get() == &Mode) return A.Gameplay.Get();
	for (const auto& Held : A.HeldGameplay)
		if (Held.Value && Held.Value->Mode.Get() == &Mode) return Held.Value.Get();
	return nullptr;
}
int64 UEICoopSessionSubsystem::SpellKeyOwner(const FString& Key) const
{
	FString Name = Key;
	if (!Authority || !Name.RemoveFromStart(SpellKeyPrefix) || Name.IsEmpty()) return -1;
	if (const int64* Writer = Authority->SpellNames.Find(Name)) return *Writer;
	// GH-316: the entry's holder, whatever it is called now. An entry nobody took up is not a namesake's.
	if (const int64* Holder = Authority->HeroHolders.Find(Name)) return *Holder;
	if (Authority->SavedGuests.Contains(Name)) return -1;
	for (const auto& Pair : Authority->Guests) if (GuestKey(Pair.Value.Name) == Name) return Pair.Key;
	return -1;
}
FString UEICoopSessionSubsystem::SpellKeyOf(int64 Owner) const
{
	const auto* Guest = Authority ? Authority->Guests.Find(Owner) : nullptr;
	const FString Name = Guest ? GuestKey(Guest->Name) : FString();
	return Name.IsEmpty() ? FString() : SpellKeyPrefix + Name;
}
int64 UEICoopSessionSubsystem::SpellOwnerOf(const AEIPlayGameMode& Mode, const AEIUnit* Unit) const
{
	const auto* Game = Unit && Authority ? SpellContext(*Authority, Mode) : nullptr;
	if (!Game) return -1;
	for (const auto& Pair : Game->OwnerEntity)
	{
		if (Pair.Key <= 0 || Game->Entities.FindRef(Pair.Value).Get() != Unit) continue;
		// A story role's unit is not the hero its save row keeps (SaveGuestCheckpoints: NormalHero).
		const auto* Guest = Authority->Guests.Find(Pair.Key);
		return Guest && Guest->RoleParty.IsEmpty() && !SpellKeyOf(Pair.Key).IsEmpty() ? Pair.Key : -1;
	}
	return -1;
}
AEIUnit* UEICoopSessionSubsystem::SpellHeroOf(const AEIPlayGameMode& Mode, int64 Owner) const
{
	const auto* Game = Owner > 0 && Authority ? SpellContext(*Authority, Mode) : nullptr;
	AEIUnit* Hero = Game ? Game->Entities.FindRef(Game->OwnerEntity.FindRef(Owner)).Get() : nullptr;
	return SpellOwnerOf(Mode, Hero) == Owner ? Hero : nullptr;
}
bool UEICoopSessionSubsystem::SpellHeroComes(const AEIPlayGameMode& Mode, const FString& Key) const
{
	if (!Authority) return false;
	const int64 Player = SpellKeyOwner(Key);
	FString Name = Key;
	if (Player <= 0 && (!Name.RemoveFromStart(SpellKeyPrefix) || !Authority->SavedGuests.Contains(Name))) return false;
	const auto* Game = SpellContext(*Authority, Mode);
	for (const int64 Owner : ConnectedGuestOwners())
	{
		if (Player > 0 && Owner != Player) continue;
		// In a story role its own hero is parked: its walls go on without it, as a host hero's that left the party.
		const auto* Guest = Authority->Guests.Find(Owner);
		if (Guest && !Guest->RoleParty.IsEmpty()) continue;
		if (!Game) return true;  // the world is being restored: nobody is placed in it yet
		// PrepareGameplayPeer's rule of who plays where (LmpTravel.peers_here).
		const std::string Zone = TCHAR_TO_UTF8(*(Game->HeldZone.IsEmpty() ? Mode.CurrentZone.ToLower() : Game->HeldZone));
		if (Authority->LmpOwners.has(Owner) ? Authority->LmpOwners.zoneOf(Owner) != Zone : !Game->HeldZone.IsEmpty()) continue;
		if (!Game->Entities.FindRef(Game->OwnerEntity.FindRef(Owner)).IsValid()) return true;
	}
	return false;
}
bool UEICoopSessionSubsystem::SpellKeyReplaced(const FString& Key) const
{
	FString Name = Key;
	if (!Authority || !Name.RemoveFromStart(SpellKeyPrefix) || !Authority->SavedGuests.Contains(Name)
		|| Authority->HeroHolders.Contains(Name) || Authority->SpellNames.Contains(Name)) return false;
	for (const auto& Pair : Authority->Guests) if (GuestKey(Pair.Value.Name) == Name) return true;
	return false;
}
void UEICoopSessionSubsystem::TakeSpellName(int64 Owner)
{
	FString Name = SpellKeyOf(Owner);
	if (Name.RemoveFromStart(SpellKeyPrefix)) Authority->SpellNames.Add(Name, Owner);
}
void UEICoopSessionSubsystem::ShowResumedSpells(const UWorld* World, const TArray<FEISavedSpell>& Rows, const TArray<const AEIUnit*>& Units)
{
	if (!Authority || !World || Authority->World.Get() != World) return;
	const FEICoopGuestEvent Event = EICoopBroadcast::RunningSpells(Rows, Authority->Epoch,
		[this, &Units](int32 R) { return Units.IsValidIndex(R) ? EntityOf(Units[R]) : int64(0); });
	if (Event.Names.IsEmpty()) return;
	for (const auto& Peer : Authority->Peers)
		if (Peer && Peer->Admitted && !Peer->Closing && Peer->StoryEpoch == Authority->Epoch) Peer->ResumedSpells.Add(Event);
}
void UEICoopSessionSubsystem::ResumeWaitingSpells()
{
	if (!Authority) return;
	TArray<TWeakObjectPtr<AEIPlayGameMode>> Modes;
	if (Authority->Gameplay) Modes.AddUnique(Authority->Gameplay->Mode);
	for (const auto& Held : Authority->HeldGameplay) if (Held.Value) Modes.AddUnique(Held.Value->Mode);
	for (const auto& Weak : Modes)
		if (auto* Mode = Weak.Get(); Mode && Mode->GetWorld() && !Mode->GetWorld()->bIsTearingDown) Mode->ResumeWaitingSpells();
}
int64 UEICoopSessionSubsystem::FollowerOwnerOf(const AEIUnit* Unit) const
{
	if (!Unit || !Authority) return -1;
	const int64* Owner = Unit->bScriptControlled ? Authority->ScriptControlOwners.Find(Unit->ScriptControlId)
		: Unit->MercNumber >= 1 ? Authority->MercOwners.Find(Unit->MercNumber)
		: Unit->bPet && Unit->PetId.IsValid() ? Authority->PetOwners.Find(Unit->PetId) : nullptr;
	return Owner && *Owner > 0 ? *Owner : -1;
}
int64 UEICoopSessionSubsystem::CampaignLeader() const
{
	if (!EIServer::Requested() || !EIServer::Settings().bCampaign || !Authority || !Authority->Gameplay
		|| !Authority->Gameplay->HeldZone.IsEmpty()) return 0;
	const auto& Game = *Authority->Gameplay;
	uint64 First = MAX_uint64;
	int64 Leader = 0;
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing || !Peer->Controller.IsValid() || Peer->Handle.value >= First
			|| !Game.Peers.Contains(Peer->Handle.value) || !Game.OwnerEntity.Contains(Peer->Owner.value)) continue;
		First = Peer->Handle.value;
		Leader = Peer->Owner.value;
	}
	return Leader;
}
int64 UEICoopSessionSubsystem::FollowerCommanderOf(const AEIUnit* Unit) const
{
	const int64 Owner = FollowerOwnerOf(Unit);
	if (Owner > 0 && OwnerPresent(Owner)) return Owner;
	// CampaignLeader alone decides whether the current world has a delegated campaign.
	if (Unit && Authority && Authority->Gameplay)
	{
		const auto* Mode = Authority->Gameplay->Mode.Get();
		if (Mode && Mode->Party.Contains(Unit))
			if (const int64 Leader = CampaignLeader()) return Leader;
	}
	return -1;
}
int64 UEICoopSessionSubsystem::MercOwner(int32 N) const
{
	const int64* Owner = Authority ? Authority->MercOwners.Find(N) : nullptr;
	return Owner && *Owner > 0 ? *Owner : 0;
}
bool UEICoopSessionSubsystem::OwnerPresent(int64 Owner) const
{
	if (!Authority || Owner <= 0) return false;
	for (const auto& P : Authority->Peers) if (P && P->Admitted && !P->Closing && P->Owner.value == Owner) return true;
	return false;
}
void UEICoopSessionSubsystem::AssignFollower(AEIUnit& Unit, int64 Owner)
{
	if (!Authority || Owner <= 0 || !EICoopSessionIdentity::MenuSession()) return;
	if (Unit.bScriptControlled)
	{
		Unit.ScriptControlId = FGuid::NewGuid();
		Authority->ScriptControlOwners.Add(Unit.ScriptControlId, Owner);
	}
	else if (Unit.MercNumber >= 1) Authority->MercOwners.Add(Unit.MercNumber, Owner);
	else if (Unit.bPet && Unit.PetId.IsValid()) Authority->PetOwners.Add(Unit.PetId, Owner);
	else return;
	++Authority->FollowersAssigned;
	// The host's own controller does not command it (SyncGameplayEntities grants it to the player).
	auto* HostPC = Cast<AEIPlayerController>(Authority->Host.Get());
	if (!HostPC) HostPC = Cast<AEIPlayerController>(Unit.GetWorld()->GetFirstPlayerController());
	if (HostPC) HostPC->RemoveMember(&Unit);
}
void UEICoopSessionSubsystem::ReleaseScriptControl(AEIUnit& Unit)
{
	if (!Unit.bScriptControlled) return;
	if (Authority && Authority->ScriptControlOwners.Remove(Unit.ScriptControlId) && Authority->Gameplay)
	{
		// Stop accepting the former controller's orders immediately, even
		// between two updates of the replicated entity list.
		auto& Game = *Authority->Gameplay;
		if (Game.Core) Game.Core->revoke(uint64(Game.EntityForUnit.FindRef(&Unit)));
	}
	Unit.ScriptControlId.Invalidate();
}
void UEICoopSessionSubsystem::ReleaseMerc(int32 N)
{
	if (Authority) Authority->MercOwners.Remove(N);
}
TArray<AEIUnit*> UEICoopSessionSubsystem::FollowersOf(int64 Owner) const
{
	TArray<AEIUnit*> Out;
	if (!Authority || !Authority->Gameplay || Owner <= 0) return Out;
	for (const auto& Pair : Authority->Gameplay->Entities)
		if (AEIUnit* U = Pair.Value.Get(); U && U->IsAlive() && FollowerCommanderOf(U) == Owner) Out.Add(U);
	return Out;
}
uint8 UEICoopSessionSubsystem::GuestGodMode(int64 Owner) const
{
	const auto* Guest = Authority && Owner > 0 ? Authority->Guests.Find(Owner) : nullptr;
	return Guest ? Guest->GodMode : 0;
}
bool UEICoopSessionSubsystem::SetGuestGodMode(int64 Owner, uint8 Value)
{
	if (!Authority || Owner <= 0 || !OwnerPresent(Owner)) return false;
	Authority->Guests.FindOrAdd(Owner).GodMode = Value;
	return true;
}
float UEICoopSessionSubsystem::MercVar(int64 Owner, const std::string& Key, float Shared) const
{
	const auto* G = Authority && Owner > 0 ? Authority->Guests.Find(Owner) : nullptr;
	const float* V = G ? G->MercVars.Find(UTF8_TO_TCHAR(Key.c_str())) : nullptr;
	return V ? *V : Shared;
}
void UEICoopSessionSubsystem::SetMercVar(int64 Owner, const std::string& Key, float Value)
{
	if (Authority && Owner > 0) Authority->Guests.FindOrAdd(Owner).MercVars.Add(UTF8_TO_TCHAR(Key.c_str()), Value);
}
void UEICoopSessionSubsystem::OverlayMercVars(int64 Owner, std::vector<std::pair<std::string, float>>& Vars) const
{
	const auto* G = Authority && Owner > 0 ? Authority->Guests.Find(Owner) : nullptr;
	if (!G) return;
	for (const auto& Pair : G->MercVars)
	{
		const std::string Key = TCHAR_TO_UTF8(*Pair.Key);
		auto It = std::find_if(Vars.begin(), Vars.end(), [&Key](const auto& V) { return V.first == Key; });
		if (It != Vars.end()) It->second = Pair.Value;
		else if (Key.rfind("b.", 0) == 0) Vars.emplace_back(Key, Pair.Value);
	}
}
int64 UEICoopSessionSubsystem::EntityOf(const AEIUnit* Unit) const
{
	if (!Unit || !Authority || !Authority->Gameplay) return 0;
	return Authority->Gameplay->EntityForUnit.FindRef(TWeakObjectPtr<AEIUnit>(const_cast<AEIUnit*>(Unit)));
}
void UEICoopSessionSubsystem::GuestFields(FJsonObject& J) const
{
	if (!Authority) return;
	const auto& A = *Authority;
	J.SetNumberField(TEXT("guest_orders"), A.OrdersSeen);
	J.SetNumberField(TEXT("guest_orders_refused"), A.OrdersRefused);
	J.SetNumberField(TEXT("guest_views"), A.ViewsSent);
	J.SetNumberField(TEXT("loot_copies"), A.LootCopies);
	J.SetNumberField(TEXT("no_way_lines"), A.NoWayLines);
	J.SetNumberField(TEXT("revives_ordered"), A.RevivesOrdered);
	J.SetNumberField(TEXT("guest_acks_sent"), GuestAcksSent);
	J.SetNumberField(TEXT("respawned"), A.Respawned);
	J.SetNumberField(TEXT("packages"), A.PackagesSent);
	J.SetNumberField(TEXT("lmp_exits"), A.LmpExitsTaken);
	J.SetNumberField(TEXT("role_swaps"), A.RoleSwaps);
	J.SetNumberField(TEXT("guest_common_view_captures"),double(A.WorldViewProducer.Captures));
	uint64 Samples=0,Encodes=0,Unchanged=0;
	for (const auto& Pair : A.Guests)
	{
		Samples+=Pair.Value.ViewProducer.Samples;Encodes+=Pair.Value.ViewProducer.Encodes;Unchanged+=Pair.Value.ViewProducer.Unchanged;
		J.SetNumberField(TEXT("guest_money"), A.ActivePurse == Pair.Key ? 0 : Pair.Value.Money);
		J.SetBoolField(TEXT("guest_own_purse"), Pair.Value.bOwnPurse);
		J.SetNumberField(TEXT("guest_view_waiting_serial"), double(Pair.Value.ViewWindow.waiting()));
		J.SetNumberField(TEXT("guest_view_epoch"), double(Pair.Value.ViewWindow.epoch()));
	}
	J.SetNumberField(TEXT("guest_view_samples"),double(Samples));
	J.SetNumberField(TEXT("guest_view_encodes"),double(Encodes));
	J.SetNumberField(TEXT("guest_view_unchanged"),double(Unchanged));
}
int64 UEICoopSessionSubsystem::PurseKey(int64 Owner) const
{
	if (!Authority || Owner <= 0) return -1;
	const FEICoopSessionAuthority::FGuest* G = Authority->Guests.Find(Owner);
	return G && G->bOwnPurse ? Owner : -1;
}
bool UEICoopSessionSubsystem::GuestSharing() const
{
	if (!Authority) return false;
	return !EILmp::Active(this) && ei::coopguest::sharing(EIOptions::Get("coop_share_loot"), PlayingCount());
}
void UEICoopSessionSubsystem::SwapPurse(int64 Key)
{
	auto* GS = Authority ? GuestGS(*Authority) : nullptr;
	if (!GS || Key == Authority->ActivePurse) return;
	auto& A = *Authority;
	// Put away what stands in the game state now, then bring the other one in.
	if (A.ActivePurse < 0) {A.CampaignMoney = GS->Money;A.CampaignBag = GS->Bag;}
	else if (auto* G = A.Guests.Find(A.ActivePurse)) {G->Money = GS->Money;G->Bag = GS->Bag;}
	if (Key < 0) {GS->Money = A.CampaignMoney;GS->Bag = A.CampaignBag;}
	else if (auto* G = A.Guests.Find(Key)) {GS->Money = G->Money;GS->Bag = G->Bag;}
	A.ActivePurse = Key;
}

void UEICoopSessionSubsystem::AdoptLmpPurse(int64 Owner, int32 Money)
{
	if (!Authority || Owner <= 0) return;
	if (ei::swap::find(Authority->SwapOffers, Owner))
	{
		SwapCommand(Owner, 1, 0, {}, 0);
		if (ei::swap::find(Authority->SwapOffers, Owner)) return;
	}
	auto& G = Authority->Guests.FindOrAdd(Owner);
	// A rejoin sends its character's money again; the finds it carried stay its own.
	if (!G.bOwnPurse) G.Bag.Reset();
	G.bOwnPurse = true;
	if (int32* Money_ = LiveMoney(Owner)) *Money_ = Money;
}
int32* UEICoopSessionSubsystem::LiveMoney(int64 Owner)
{
	if (!Authority || PurseKey(Owner) < 0) return nullptr;
	return PurseAt(*Authority, Owner).Money;
}
TMap<FString, int32>* UEICoopSessionSubsystem::LiveBag(int64 Owner)
{
	if (!Authority || PurseKey(Owner) < 0) return nullptr;
	return PurseAt(*Authority, Owner).Bag;
}

FEICoopPurseScope::FEICoopPurseScope(UEICoopSessionSubsystem* S, int64 Owner, bool bFound)
{
	if (!S || !EICoopSessionIdentity::MenuSession() || (!S->GameplayReady() && !S->SourceTravelActive())) return;
	Session = S;
	auto& A = *S->Authority;
	OwnerNow = Owner;
	PreviousMessages = A.MessageOwner;
	A.MessageOwner = Owner > 0 ? Owner : -1;
	bMessages = true;
	Previous = A.ActivePurse;
	const int64 Key = S->PurseKey(Owner);
	if (Key != A.ActivePurse) {S->SwapPurse(Key);bSwapped = true;}
	bFinds = bFound && S->GuestSharing();
	if (bFinds)
	{
		auto* GS = GuestGS(A);
		auto* Data = UEIGameDataSubsystem::Get(S);
		const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
		MoneyBefore = GS ? GS->Money : 0;
		ItemsBefore.clear();
		if (GS)
			for (auto& [Id, Count] : CopyableCounts(GS->Bag, Db)) ItemsBefore[Id] += Count;
	}
}
FEICoopPurseScope::~FEICoopPurseScope()
{
	auto* S = Session.Get();
	if (!S || !S->Authority) return;
	auto& A = *S->Authority;
	TArray<FString> Found;
	int32 FoundMoney = 0;
	const int64 FoundIn = A.ActivePurse;
	if (bFinds)
	{
		auto* GS = GuestGS(A);
		auto* Data = UEIGameDataSubsystem::Get(S);
		const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
		if (GS)
		{
			for (const std::string& It : ei::coopguest::foundCounts(ItemsBefore, CopyableCounts(GS->Bag, Db))) Found.Add(UTF8_TO_TCHAR(It.c_str()));
			FoundMoney = FMath::Max(0, GS->Money - MoneyBefore);
		}
	}
	if (bSwapped) S->SwapPurse(Previous);
	if (bMessages) A.MessageOwner = PreviousMessages;
	if (!Found.IsEmpty() || FoundMoney > 0) S->ShareFound(OwnerNow, FoundIn, Found, FoundMoney);
}
void UEICoopSessionSubsystem::ShareFound(int64 Finder, int64 FoundIn, const TArray<FString>& Items, int32 Money)
{
	// CoopProgress._give_copies, its purses named by the owner key.
	auto& A = *Authority;
	std::vector<ei::coopguest::Purse> Players;
	Players.push_back({0, "campaign"});
	FString Who = OwnerLabelOf(Finder);
	for (const auto& Peer : A.Peers)
	{
		if (Peer->Admitted) Players.push_back({int(Peer->Owner.value), ei::coopguest::purseKey(int(Peer->Owner.value), PurseKey(Peer->Owner.value) > 0)});
	}
	const std::string Key = FoundIn < 0 ? std::string("campaign") : "p" + std::to_string(FoundIn);
	const ei::coopguest::Copies Plan = ei::coopguest::copiesFor(int(Finder), Key, Players);
	for (const std::string& Purse : Plan.purses)
	{
		// The player closing another's talk has its own purse in the game state here (CL-1026).
		const FPurseAt To = PurseAt(A, Purse == "campaign" ? -1 : FCString::Atoi64(UTF8_TO_TCHAR(Purse.c_str() + 1)));
		if (!To.Money || !To.Bag) continue;
		*To.Money += Money;
		for (const FString& It : Items) To.Bag->FindOrAdd(It) += 1;
	}
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::LootCopy;
	Event.A = Who;
	Event.Names = Items;
	Event.Number = Money;
	for (const int32 Player : Plan.told)
	{
		if (Player == 0)
		{
			// The host's own seat presents it as a guest does (CL-217).
			if (auto* Seat = Cast<AEICampaignViewController>(GetGameInstance()->GetFirstLocalPlayerController(GetWorld())))
				Seat->FieldSeatLootCopy(Event);
		}
		else BroadcastGuests(Event, Player);
	}
	++A.LootCopies;
}
bool UEICoopSessionSubsystem::RouteGuestMessage(const FString& Text, const FLinearColor& Color)
{
	if (!Authority || Authority->MessageOwner <= 0) return false;
	BroadcastGuests(EICoopGuest::FieldLine(Text, Color), Authority->MessageOwner);
	return true;
}
void UEICoopSessionSubsystem::RouteGuestReceived(FEICoopGuestEvent& Receipt)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession() || (Receipt.Names.IsEmpty() && Receipt.Number <= 0)) return;
	// GH-363. A shared inventory has one set of finds even with coop_share_loot off. ShareFound handles
	// copies to *other* purses separately. LMP retains its individual body/owner rule.
	const bool bLmp = EILmp::Active(this);
	const int64 FoundIn = bLmp ? Authority->MessageOwner : Authority->ActivePurse;
	FEICoopGuestEvent Story;
	Story.Kind = EEICoopGuestEvent::Received;
	if (!bLmp)
	{
		// Session.notify_got: quest items go to the common campaign list even from a private purse.
		for (int32 I = 0; I < Receipt.Names.Num(); ++I)
			if (UEIGameDataSubsystem::IsQuestItem(this, Receipt.Names[I]))
			{
				Story.Names.Add(Receipt.Names[I]);
				Story.Numbers.Add(Receipt.Numbers[I]);
			}
	}
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		const int64 Owner = Peer->Owner.value;
		const auto& Lines = (bLmp ? Owner : PurseKey(Owner)) == FoundIn ? Receipt : Story;
		if (Lines.Names.IsEmpty() && Lines.Number <= 0) continue;
		if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Lines);
	}
	if (FoundIn > 0) Receipt = MoveTemp(Story);
}
bool UEICoopSessionSubsystem::TakeQuestItemToCampaign(const FString& Id, int32 Count)
{
	// CampaignState.add_item: the campaign's one quest item list, whoever finds it.
	if (!Authority || Authority->ActivePurse < 0) return false;
	if (!CampaignQuestItem(this, Id)) return false;
	Authority->CampaignBag.FindOrAdd(Id) += Count;
	return true;
}
const TMap<FString, int32>* UEICoopSessionSubsystem::CampaignBagNow() const
{
	return Authority ? CampaignBagOf(*Authority) : nullptr;
}
const TMap<FString, int32>* UEICoopSessionSubsystem::QuestBagNow(int64 Owner)
{
	return Owner > 0 && EILmp::Active(this) ? LiveBag(Owner) : CampaignBagNow();
}
bool UEICoopSessionSubsystem::TakeQuestItemFromCampaign(const FString& Id, int32 Count)
{
	if (!Authority || Authority->ActivePurse < 0 || Count <= 0) return false;
	if (!CampaignQuestItem(this, Id)) return false;
	int32* Have = Authority->CampaignBag.Find(Id);
	if (!Have || *Have <= 0) return false;
	if (*Have <= Count) Authority->CampaignBag.Remove(Id);
	else *Have -= Count;
	return true;
}
int32 UEICoopSessionSubsystem::FixGuestItems()
{
	if (!Authority || !Authority->Gameplay) return 0;
	auto& A = *Authority;
	int32 Fixed = 0;
	for (AEIUnit* Hero : GuestHeroes()) if (Hero) Fixed += UEIScriptSubsystem::FixUnit(*Hero);
	for (auto& Pair : A.Guests)
	{
		auto& G = Pair.Value;
		if (G.bOwnPurse && A.ActivePurse != Pair.Key) Fixed += UEIScriptSubsystem::FixBag(G.Bag);  // an active one is GS->Bag
		Fixed += UEIScriptSubsystem::FixRecord(G.NormalHero) + UEIScriptSubsystem::FixBag(G.NormalBag);
		for (auto& Role : G.RoleRecords) Fixed += UEIScriptSubsystem::FixRecord(Role.Value);
		for (auto& Role : G.RoleBags) Fixed += UEIScriptSubsystem::FixBag(Role.Value);
	}
	if (A.ActivePurse >= 0) Fixed += UEIScriptSubsystem::FixBag(A.CampaignBag);  // the host's, while a guest's stands in
	for (auto& Carried : A.CarriedHeroes) Fixed += UEIScriptSubsystem::FixRecord(Carried.Value);
	return Fixed;
}
void UEICoopSessionSubsystem::RechargeGuestBags(int32 Steps)
{
	// _recharge_items: a present player's own bag; the one standing in the game state was stepped already
	// (AUD-6b2e8c1). Present in any world: the session's, or a held one while the player is away on its own trip
	// (PAR-c495fb8: a held zone's game mode steps no guest bag, and its context is installed only inside its tick).
	if (!Authority || !Authority->Gameplay || Steps <= 0) return;
	auto* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return;
	auto& A = *Authority;
	const auto Present = [&A](int64 Owner)
	{
		if (A.Gameplay->OwnerEntity.Contains(Owner)) return true;
		for (const auto& Held : A.HeldGameplay)
			if (Held.Value && Held.Value != A.Gameplay && Held.Value->OwnerEntity.Contains(Owner)) return true;
		return false;
	};
	for (auto& Pair : A.Guests)
	{
		if (!Pair.Value.bOwnPurse || A.ActivePurse == Pair.Key || !Present(Pair.Key)) continue;
		A.GuestBagSteps += Steps;
		for (int32 I = 0; I < Steps; ++I) A.GuestRecharges += AEIPlayGameState::RechargeItems(*Data->Game().db, Pair.Value.Bag);
	}
}
FString UEICoopSessionSubsystem::OwnerLabelOf(int64 Owner) const
{
	if (Owner == 0)
	{
		const auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>();
		return Frontend ? Frontend->PlayerName : FString();
	}
	return Authority ? Authority->KnownLabel(Owner) : FString();
}
void UEICoopSessionSubsystem::BroadcastGuests(const FEICoopGuestEvent& Event, int64 OnlyOwner)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return;
	if (OnlyOwner < 0)
	{
		// Session._track: what a later joiner is sent again (ReplayStoryEvents).
		switch (Event.Kind)
		{
		case EEICoopGuestEvent::Movie: Authority->TrackedMovie = Event; Authority->bTrackedMovie = true; break;
		case EEICoopGuestEvent::MovieRelease: Authority->bTrackedMovie = false; break;
		case EEICoopGuestEvent::Staging:
		case EEICoopGuestEvent::Dialog: Authority->TrackedDialog = Event; Authority->bTrackedDialog = true; break;
		case EEICoopGuestEvent::DialogClose: Authority->bTrackedDialog = false; break;
		default: break;
		}
	}
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing || (OnlyOwner >= 0 && Peer->Owner.value != OnlyOwner)) continue;
		if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Event);
	}
}
void UEICoopSessionSubsystem::GuestController(FEICoopSessionGuest& G, AEICoopSessionPlayerController* PC)
{
	if (G.LastController.Get() == PC) return;
	G.LastController = PC;
	G.LastOrder = 0;
	G.LmpExit = {};
	G.ViewProducer.Reset();
	G.ViewWindow.reset();
	G.SentVars.Reset();
}
namespace
{
FEICoopSessionGameplayState::FPeer* ActiveGameplayPeer(FEICoopSessionAuthority& Authority, const FEICoopSessionAuthority::FPeer& Peer)
{
	if (!Peer.Admitted || Peer.Closing || !Authority.Gameplay) return nullptr;
	auto* Delivery = Authority.Gameplay->Peers.Find(Peer.Handle.value);
	return Delivery && Delivery->Ready && Delivery->Activation.active() && Delivery->Header.LocalOwner == Peer.Owner.value
		&& Delivery->Permit.ready(Authority.Epoch, uint64(Delivery->Header.Baseline), Authority.Revision) ? Delivery : nullptr;
}

void PublishPanelDetails(FEICoopSessionAuthority& Authority, const FEICoopSessionAuthority::FPeer& Peer, FEICoopGuestView& View)
{
	auto* Delivery = ActiveGameplayPeer(Authority, Peer);
	if (!Delivery) return;
	const auto& Request = Delivery->PanelRequest;
	if (!Request.matches(Delivery->Header.Epoch, Delivery->Header.Baseline)) return;
	View.PanelDetailsSequence = Request.sequence;

	// Same visibility/life admission as the ordinary inspection panel. The
	// identity comes from this peer's active world ledger, never the guest's hero record.
	const AEIUnit* Unit = Request.entity > 0 ? Authority.Gameplay->Entities.FindRef(Request.entity).Get() : nullptr;
	if (!Unit || !Unit->IsAlive() || Unit->bScriptHidden || UEIUnitFogSubsystem::FoggedForPlayer(Unit, Peer.Owner.value))
	{
		Delivery->PanelDetails = {};
		Delivery->SampledPanelSequence = 0;
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (Now >= Delivery->NextPanelSample)
	{
		Delivery->NextPanelSample = Now + 0.25;
		// The requesting guest's first own unit: its hero (the guest's own-unit list starts with it).
		const AEIUnit* Viewer = Authority.Gameplay->Entities.FindRef(Authority.Gameplay->OwnerEntity.FindRef(Peer.Owner.value)).Get();
		FEICoopPanelDetails Sample = EIBuildPanelDetails(*Unit, Unit->bPlayerUnit, Viewer);
		Sample.Entity = Request.entity;
		Sample.Epoch = Request.epoch;
		Sample.Baseline = Request.baseline;
		Delivery->PanelDetails = Sample.IsValid() ? MoveTemp(Sample) : FEICoopPanelDetails{};
		Delivery->SampledPanelSequence = Request.sequence;
	}
	if (Delivery->SampledPanelSequence == Request.sequence && Delivery->PanelDetails.Entity == Request.entity)
	{
		View.PanelDetails = Delivery->PanelDetails;
	}
}
}

void UEICoopSessionSubsystem::SendCurrentParty(int32 Seat)
{
	// The host already reads the live party. Force a fresh view for the addressed peer.
	if (!Authority || Seat <= 0) return;
	for (const auto& Peer : Authority->Peers)
	{
		if (SeatOfOwner(Peer->Owner.value) != Seat) continue;
		const auto Before = Authority->ViewsSent;
		PublishGuest(*Peer, true);
		if (Authority->ViewsSent != Before)
			UE_LOG(LogTemp, Display, TEXT("Lua refreshed party view for seat %d"), Seat);
		return;
	}
}

void UEICoopSessionSubsystem::PublishGuest(FEICoopSessionAuthority::FPeer& Peer, bool bForce)
{
	auto* PC = Peer.Controller.Get();
	if (!PC || !Peer.Admitted || Peer.Closing || !GameplayReady()) return;
	// The view is of the world the guest's party is in (AUD-039769e): its village, exits and units.
	FEICoopGameplayScope Scope(*Authority, EICoopOwnerContext(*Authority, Peer.Owner.value));
	// The epoch-framed view follows the acknowledged world baseline. A role
	// deployment before activation is picked up by the first ready periodic view.
	if (!ActiveGameplayPeer(*Authority,Peer)) return;
	GuestController(Authority->Guests.FindOrAdd(Peer.Owner.value), PC);
	auto& A = *Authority;
	auto& Game = *A.Gameplay;
	auto* Mode = Game.Mode.Get();
	auto* GS = GuestGS(A);
	if (!Mode || !GS) return;
	const int64 Owner = Peer.Owner.value;
	auto& G = A.Guests.FindOrAdd(Owner);
	if (G.ViewWindow.epoch() != A.Epoch) G.ViewProducer.Reset();
	if (!G.ViewWindow.begin(A.Epoch) || !G.ViewWindow.canPublish(bForce)) return;
	FEICoopGuestView V=A.WorldViewProducer.Capture(A.Epoch,GFrameCounter,bForce,&Game,[&](FEICoopGuestView& V) {
		V.bVillage = UEIBriefingSubsystem::IsVillage(Mode);
		const auto Circle = EICoopCommand::VillageMoveLimit(Mode);
		V.VillageCircle = FVector3f(Circle.x, Circle.y, Circle.r);
		if (const auto* Script = UEIScriptSubsystem::Get(Mode)) V.LastQuest = Script->LastQuest;
		if (const auto* Day = UEIDaylightSubsystem::Get(Mode))
			for (int32 Index = 0; Index < int32(Day->Zone.exits.size()); ++Index)
				if (EILmp::ExitOpen(Mode, Day->Zone, Index)) V.OpenExits.Add(Index);
		V.bMapOpen = EISeatScreensOf(*Mode).MapVisible();
		V.bRevive = UEIGameplaySettings::FieldReviveAllowed(Mode);
		// The dials and the Esc menu: Session's clock and permissions.
		V.bLmp = EILmp::Active(Mode);
		V.bSplit = QuickFacts(Mode, 0).bSplit;  // PAR-7727972
		// SeatClockAllowed(0) reports the shared switch and presentation holds. Both seats apply the sector rule.
		if (const auto* HostPC = Cast<AEIPlayerController>(Mode->GetWorld()->GetFirstPlayerController()))
		{
			V.bClockEnabled = HostPC->SeatClockAllowed(0);
			V.Clock = HostPC->ClockDial();
		}
		const auto* Fog = UEIUnitFogSubsystem::Get(Mode);
		V.bFog = Fog && Fog->IsActive();
		if (Fog) V.bSightFogging = Fog->Fogging();
		if (const AEIQuestLights* Lights = AEIQuestLights::Find(Mode))
		{
			TArray<const AEIUnit*> Carriers;
			Lights->ShownRows(V.QuestPoints, Carriers);
			for (const AEIUnit* U : Carriers) V.QuestPointCarriers.Add(U ? EntityOf(U) : 0);
			// quest_lights.gd on each peer: the carriers' white (AUD-ffb9a18); the talk white is the player's own, below.
			TArray<const AEIUnit*> Lit;
			Lights->ShownCarriers(Lit);
			for (const AEIUnit* U : Lit) if (const int64 Id = EntityOf(U)) V.QuestCarriers.Add(Id);
			V.QuestCarriers.Sort();
		}
		if (const AEIRainSnow* Rain = AEIRainSnow::Find(Mode))
		{
			V.Weather = uint8(FMath::Clamp(Rain->State(), 0, 2));
			V.WeatherFade = Rain->ChangeFade;
		}
		if (const AEISandStorm* Sand = AEISandStorm::Find(Mode))
		{
			V.Sand = uint8(FMath::Clamp(Sand->State(), 0, 1));
			V.SandFade = Sand->ChangeFade;
		}
		// The village's offers.
		if (const auto* Campaign = UEICampaignSubsystem::Get(Mode))
		{
			V.SideQuests = Campaign->SideQuests;
			V.Zones = Campaign->ZoneNames();
		}
		if (const auto* Script = UEIScriptSubsystem::Get(Mode))
		{
			// The same 0.1 h as the shown hour: a running clock alone no longer changes the view every poll (AUD-8c6b2c4).
			V.GameHours = FMath::RoundToDouble(Script->GameHours * 10.0) / 10.0;
			V.WorldHour = EICoopShownHour(Script->WorldHour);
			V.WaterLevels = Script->WaterLevels;  // world.gd water state: (ticks, offset, step) per material (AUD-0f294d1)
			Script->WorldFxRecords(V.WorldFx);  // session.gd's fxcmd replay: the sustained sources (AUD-5571885)
		}
	});
	// A guest's LMP keys are private, so keep them out of the shared world cache.
	for (int32 Key : EICampaignLeverQuestIds(Mode, Owner)) V.LeverQuestIds.AddUnique(Key);
	V.LeverQuestIds.Sort();
	V.Permissions=PermissionMask(Owner);
	// PAR-3b115c9: this player's own combat flag (game_sound.gd sends one per player), not the host's.
	if (const UEIMusicSubsystem* Music = Mode->GetWorld()->GetSubsystem<UEIMusicSubsystem>()) V.MusicCombat = uint8(FMath::Clamp(Music->CombatFlagFor(Owner), 0, 2));
	// AUD-142d01a: under LMP each player sees by its own units, so its sight circles are its own, not the shared part's.
	if (const auto* Fog = UEIUnitFogSubsystem::Get(Mode)) Fog->SightCirclesFor(Owner, V.SightCircles);
	// GitHub #314 stage 2: the exits this player's own hero leads out of (GuestLeadsExit), its stars' and clicks' answer.
	V.LeadExits.Reset();
	if (const auto* Day = UEIDaylightSubsystem::Get(Mode))
	{
		const AEIUnit* Hero = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
		for (int32 Index = 0; Index < int32(Day->Zone.exits.size()); ++Index)
			if (GuestLeadsExit(*Mode, Day->Zone, Owner, Hero, Index)) V.LeadExits.Add(Index);
	}
	// CL-179: this player's talk white (AEIQuestLights::ScanTalk, Briefings.pending_for(player)), not the host's:
	// a companion the guest hired is white on the guest's seat only.
	V.TalkLit.Reset();
	if (const AEIQuestLights* Lights = AEIQuestLights::Find(Mode))
	{
		TArray<const AEIUnit*> Lit;
		Lights->TalkLitUnits(Lit, Owner);
		for (const AEIUnit* U : Lit) if (const int64 Id = EntityOf(U)) V.TalkLit.Add(Id);
		V.TalkLit.Sort();
	}
	V.Acknowledged = G.LastOrder;
	V.DealSequence = G.DealSequence;
	V.bDealDone = G.bDealDone;
	V.DealOp = G.DealOp;
	V.DealMade = G.DealMade;
	V.bPanelDetailsSupported = true;
	PublishPanelDetails(A, Peer, V);
	// CL-362: Minimap._draw_marks' mine[0] for this seat by the host's own rule (AEIHUD::MinimapObserver): the player's
	// hero, then its companions and pets.
	// An escort can see and operate a lever even though it has no party inventory.
	const auto FieldFacts = [&V](int64 Entity, const AEIUnit& Unit)
	{
		V.LeverSkills.Add(Entity, Unit.ScienceValue());
		if (V.bFog && Unit.IsAlive()) V.LabelSightCm.Add(Entity, EIGamepadRing::WorldLabelSightCm(Unit));
	};
	TArray<const AEIUnit*> ViewerParty;
	AEIUnit* Own = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
	if (Own)
	{
		ViewerParty.Add(Own);
		Own->EnsureWeaponCellInstances();
		EICharacterView::CaptureRecord(*Own,V.Hero);
		V.bHero=true;
		FieldFacts(EntityOf(Own), *Own);
	}
	// Camp.party_units(player): this player's living companions and pets, as records (their poses come with the motion).
	const auto Followers = FollowersOf(Owner);
	for (AEIUnit* Follower : Followers)
	{
		if (!Follower || !Follower->bPlayerUnit || !Follower->IsAlive()) continue;
		const int64 Entity = Game.EntityForUnit.FindRef(Follower);
		if (!Entity) continue;
		FieldFacts(Entity, *Follower);
		if (Follower->bScriptControlled) continue;
		Follower->EnsureWeaponCellInstances();
		FEISavedUnit R;
		EICharacterView::CaptureRecord(*Follower,R);
		V.Followers.Add(MoveTemp(R));
		V.FollowerEntities.Add(Entity);
	}
	V.bOwnPurse = G.bOwnPurse;
	GuestViewPurse(Owner, V.Money, V.Bag);
	// _ensure_lmp_hero: a network character's money is its own.
	if (V.bLmp)
	{
		if (const auto* Lmp = UEILmpSubsystem::Get(Mode)) V.Money = Lmp->PurseOf(Owner);
	}
	for (AEIUnit* Follower : Followers) ViewerParty.Add(Follower);
	const AEIUnit* MinimapObserver = AEIHUD::MinimapObserver(ViewerParty, Owner);
	TArray<TPair<const AEIUnit*, int64>> CursorParty;
	if (Own)
	{
		V.TutorialEpoch = int64(A.Epoch);
		V.TutorialHero = EntityOf(Own);
		// tutorial_context.gd on the guest's peer: its own units (hero, companions, mercenaries), one shared rule.
		TSet<const AEIUnit*> Mine;
		// CL-407: from the session's units, not Mode->Units: a menu session keeps a guest's hero out of the host's
		// records (Mode->Units and Party), so that list never held the guest's hero and its lessons never came.
		for (const auto& Pair : Game.Entities)
			if (const AEIUnit* U = Pair.Value.Get(); U && U->IsAlive() && EICoopCommand::Commands(Owner, U)) Mine.Add(U);
		// CL-370: the host's one rule for a player's tutorial facts, the call its own HUD makes for its rows.
		if (Mode->GetWorld())
			EITutorial::AuthorityFacts(*Mode->GetWorld(), Mine, Mode->Map, UEIHostilitySubsystem::Get(Mode), UEIGameDataSubsystem::Db(Mode),
				[&](const AEIUnit& U) { return EntityOf(&U); }, V.TutorialRows, V.TutorialOpponents);
		const auto* Delivery = Game.Peers.Find(Peer.Handle.value);
		if (Delivery && Delivery->Ready && Delivery->Header.Epoch == V.TutorialEpoch
			&& Delivery->Header.Owned == V.TutorialHero && Delivery->Header.Roster == int64(A.Revision))
		{
			V.EnemyBarBaseline = Delivery->Header.Baseline;
		}
		for (const AEIUnit* P : ViewerParty)
		{
			const int64 PId = EntityOf(P);
			CursorParty.Emplace(P, PId);
			if (PId && P->IsAlive() && AEIHUD::EnemyBarActing(P)) V.EnemyBarActing.Add(PId);
		}
	}
	const auto* AI = Own ? Cast<AEIUnitAI>(Own->GetController()) : nullptr;
	const auto* Talk = Own && V.bVillage ? UEIBriefingSubsystem::Get(Mode) : nullptr;
	auto* Data = Talk ? UEIGameDataSubsystem::Get(Mode) : nullptr;
	for (const AEIUnit* U : Mode->Units)
	{
		if (!U || !U->IsAlive()) continue;
		const int64 Id = EntityOf(U);
		if (!Id) continue;
		if (Own)
		{
			const bool bOwnHostile = AI && AI->IsHostile(U);
			if (bOwnHostile) V.Hostile.Add(Id);
			EICoopGuest::AddPartyHostile(CursorParty, U, Id, V.PartyHostile);
			EICoopGuest::AddQuickCastEnemy(Owner, CursorParty, U, Id, V.QuickCastEnemies);  // per caster (PAR-23c899b)
		}
		// One visibility decision for this viewer's minimap, bars and conversation hints.
		if (U->bScriptHidden || UEIUnitFogSubsystem::FoggedForPlayer(U, Owner)) continue;
		if (U->IsRedOnMinimap(MinimapObserver, Mode->CurrentZone)) V.MinimapRed.Add(Id);
		if (V.EnemyBarBaseline) AEIHUD::EnemyBarRelations(*U, ViewerParty).Publish(V, Id);
		if (Talk)
		{
			// CL-995: the authority's one reading of the unit for this player, as its own seat and UnitClick ask it.
			// This list had left out every party unit, so a guest's own companion never showed its talk.
			FEISeatUnit Facts;
			EICoopCommand::UnitFacts(Mode, *U, Owner, Facts);
			if (Facts.bTalks) V.Talkable.Add(Id);
			// CL-363: the host's own hover rule (VillageName._process); fog above stays the peers' filter.
			if (UEIBriefingSubsystem::VillagePersonaReady(U, Data)) V.VillagePersonas.Add(Id, U->ScriptId);
		}
	}
	V.EnemyBarPartyHostile.Sort();
	V.TutorialOpponents.Sort();
	V.EnemyBarEngaged.Sort();
	V.Shop = G.OpenShop;
	if (const FEIShopRecord* R = G.OpenShop ? GS->Shops.Find(G.OpenShop) : nullptr) V.ShopRecord = *R;
	TArray<uint8> Bytes;
	if(!G.ViewProducer.Encode(V,bForce,Bytes))return;
	PC->ClientGuestView(int64(A.Epoch),int64(G.ViewWindow.published()),Bytes);
	++A.ViewsSent;
}
namespace EICoopGuest
{
void AddPartyHostile(const TArray<TPair<const AEIUnit*, int64>>& Party, const AEIUnit* U, int64 Id, TMap<int64, FEICoopEntityList>& Out)
{
	// world.is_enemy(member, u) for each unit of this player: its cursor asks the list of its first selected one.
	for (const auto& Member : Party)
		if (Member.Value && AEICampaignViewController::FieldEnemyOf(Member.Key, U)) Out.FindOrAdd(Member.Value).Ids.Add(Id);
}
void PackTravelOptions(const TArray<FEITravelOption>& Options, FEICoopGuestEvent& Event)
{
	for (const FEITravelOption& O : Options)
	{
		Event.Names.Add(O.Zone);
		Event.Values.Add(O.Title);
		Event.Numbers.Add(O.Entrance);
		Event.Hours.Add(O.Hours);
		Event.Slots.Add((O.bRevisit ? 1 : 0) | (O.bCross ? 2 : 0));
	}
	for (const FEITravelOption& O : Options) Event.Values.Add(O.ReturnAllod);
}

TArray<FEITravelOption> UnpackTravelOptions(const FEICoopGuestEvent& Event)
{
	TArray<FEITravelOption> Options;
	const int32 N = Event.Names.Num();
	for (int32 I = 0; I < N; ++I)
	{
		FEITravelOption O;
		O.Zone = Event.Names[I];
		O.Title = Event.Values.IsValidIndex(I) ? Event.Values[I] : FString();
		O.ReturnAllod = Event.Values.IsValidIndex(N + I) ? Event.Values[N + I] : FString();
		O.Entrance = Event.Numbers.IsValidIndex(I) ? Event.Numbers[I] : 1;
		O.Hours = Event.Hours.IsValidIndex(I) ? Event.Hours[I] : 0.0f;
		const int32 Flags = Event.Slots.IsValidIndex(I) ? Event.Slots[I] : 0;
		O.bRevisit = (Flags & 1) != 0;
		O.bCross = (Flags & 2) != 0;
		Options.Add(O);
	}
	return Options;
}

void AddQuickCastEnemy(int64 Player, const TArray<TPair<const AEIUnit*, int64>>& Party, const AEIUnit* U, int64 Id, TMap<int64, FEICoopEntityList>& Out)
{
	// AEIPlayerController::NearestEnemy(Caster)'s candidates for whichever living unit of this player casts or uses.
	if (!U) return;
	for (const auto& Member : Party)
		if (Member.Key && Member.Value && Member.Key->IsAlive() && AEIPlayerController::IsVisibleEnemy(*U, *Member.Key, Player))
			Out.FindOrAdd(Member.Value).Ids.Add(Id);
}
}
void UEICoopSessionSubsystem::GuestViewAcknowledged(AEICoopSessionPlayerController* Controller,int64 Epoch,int64 Serial)
{
	if (!Authority || !Controller || Epoch<=0 || Serial<=0 || uint64(Epoch)!=Authority->Epoch) return;
	int64 Owner=-1;
	if (!ReadOwner(Controller,Owner) || Owner<=0) return;
	if (auto* Guest=Authority->Guests.Find(Owner); Guest && Guest->LastController.Get()==Controller)
		Guest->ViewWindow.acknowledge(uint64(Epoch),uint64(Serial));
}
bool UEICoopSessionSubsystem::SendGuestVars(FEICoopSessionAuthority::FPeer& Peer)
{
	// Session.sync_state's "vars": a client's map, camp and quest list read them.
	auto* PC = Peer.Controller.Get();
	const auto* Script = GameplayReady() ? UEIScriptSubsystem::Get(Authority->Gameplay->Mode.Get()) : nullptr;
	if (!PC || !Script) return false;
	auto& G = Authority->Guests.FindOrAdd(Peer.Owner.value);
	TArray<FString> Keys;
	TArray<float> Values;
	const auto Vars = Script->VarList();
	TSet<FString> Now;
	Now.Reserve(int32(Vars.size()));
	for (const auto& V : Vars)
	{
		const FString Key = UTF8_TO_TCHAR(V.first.c_str());
		Now.Add(Key);
		const float* Sent = G.SentVars.Find(Key);
		if (Sent && *Sent == V.second) continue;
		G.SentVars.Add(Key, V.second);
		Keys.Add(Key);
		Values.Add(V.second);
		if (Keys.Num() >= 256) break;
	}
	// What the table lost goes too (a NaN value), once what it holds has been sent.
	if (Keys.Num() < 256)
	{
		for (auto It = G.SentVars.CreateIterator(); It && Keys.Num() < 256; ++It)
		{
			if (Now.Contains(It.Key())) continue;
			Keys.Add(It.Key());
			Values.Add(std::numeric_limits<float>::quiet_NaN());
			It.RemoveCurrent();
		}
	}
	if (Keys.IsEmpty()) return false;
	PC->ClientGuestVars(Keys, Values);
	return true;
}
void UEICoopSessionSubsystem::GuestOrder(AEICoopSessionPlayerController* Controller, const FEICoopGuestOrder& In)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return;
	auto& A = *Authority;
	FEICoopSessionAuthority::FPeer* Peer = nullptr;
	for (auto& P : A.Peers) if (P->Controller.Get() == Controller) Peer = P.Get();
	int64 Owner = -1;
	if (!Peer || Peer->Closing || !ReadOwner(Controller, Owner) || Owner != Peer->Owner.value || Owner <= 0) return;
	if (!GameplayReady() || In.A.Len() > 256 || In.B.Len() > 256 || In.C.Len() > 256 || In.List1.Num() > 64 || In.List2.Num() > 64 || In.Selection.Num() > 64)
	{
		// PAR-c5d33d8: a gameplay order the host refuses is still read: its sequence is acknowledged, or every later view
		// (older than the guest's last order) would be dropped until the guest's next accepted order.
		if (Order(In.Kind) != Order::InspectPanel)
			if (auto* Refused = A.Guests.Find(Owner)) Refused->LastOrder = FMath::Max(Refused->LastOrder, In.Sequence);
		return;
	}
	// An order is for the world the guest's party is in (AUD-039769e).
	FEICoopGameplayScope Scope(A, EICoopOwnerContext(A, Owner));
	if (Order(In.Kind) == Order::InspectPanel)
	{
		// The panel's serial is independent of gameplay orders and their acknowledgements.
		if (auto* Delivery = ActiveGameplayPeer(A, *Peer))
		{
			ei::coopguest::PanelRequest Request;
			Request.sequence = In.Sequence;
			Request.entity = In.Entity;
			if (ei::coopguest::parsePanelGeneration(TCHAR_TO_UTF8(*In.A), Request.epoch)
				&& ei::coopguest::parsePanelGeneration(TCHAR_TO_UTF8(*In.B), Request.baseline))
			{
				ei::coopguest::acceptPanelRequest(Delivery->PanelRequest, Request, Delivery->Header.Epoch, Delivery->Header.Baseline);
			}
		}
		return;
	}
	auto& G = A.Guests.FindOrAdd(Owner);
	GuestController(G, Controller);
	if (In.Sequence <= G.LastOrder) return;
	G.LastOrder = In.Sequence;
	auto& Game = *A.Gameplay;
	auto* Mode = Game.Mode.Get();
	const int64 Hero = Game.OwnerEntity.FindRef(Owner);
	AEIUnit* Unit = Game.Entities.FindRef(Hero).Get();
	auto* Camp = Mode ? UEICampSubsystem::Get(Mode) : nullptr;
	auto* Talk = Mode ? UEIBriefingSubsystem::Get(Mode) : nullptr;
	if (!Mode || !Camp || !Talk) return;
	const Order Kind = Order(In.Kind);
	// CL-1003. A reliable order can precede this peer's acknowledgement of its replacement party.
	// Consume the sequence above, but never resolve the old hero (Character == 0) to its successor.
	// Dialogue, film acknowledgements and screen cleanup do not need a field actor.
	const bool bCharacter = ei::coopguest::characterOrder(Kind);
	const bool bFieldActor = ei::coopguest::fieldActorOrder(Kind);
	const bool bDial = Kind == Order::Gait || Kind == Order::Aggression;
	if (bCharacter || bFieldActor || bDial)
	{
		const auto* Delivery = ActiveGameplayPeer(A, *Peer);
		if (!Delivery || Delivery->Header.Owned != Hero)
		{
			++A.OrdersRefused;
			PublishGuest(*Peer, true);
			return;
		}
	}
	// Camp.party_units(player): a camp order may name one of this player's own companions; it acts for that one.
	if (In.Character && (bCharacter || bFieldActor))
	{
		AEIUnit* Chosen = Game.Entities.FindRef(In.Character).Get();
        const bool Allowed=Chosen && (bFieldActor
            ? ei::coopguest::fieldActorAllowed(In.Character,Hero,FollowerCommanderOf(Chosen),Owner,Chosen->IsAlive(),Chosen->bPlayerUnit)
            : FollowerCommanderOf(Chosen)==Owner && Chosen->bPlayerUnit && Chosen->IsAlive());
        if (!Allowed)
		{
			++A.OrdersRefused;
			PublishGuest(*Peer, true);
			return;
		}
		Unit = Chosen;
		++A.CompanionOrders;
	}
    TArray<TWeakObjectPtr<AEIUnit>> Selection;
    const bool bInteraction = Kind == Order::Click || Kind == Order::Lever;
    if (bDial || (bInteraction && !In.Selection.IsEmpty()))
    {
        for (const int64 Id : In.Selection)
        {
            auto* Chosen = Game.Entities.FindRef(Id).Get();
            using ei::coopguest::FieldActor;
            const auto State = Chosen ? ei::coopguest::fieldActor(Id, Hero,
                FollowerCommanderOf(Chosen), Owner, Chosen->IsAlive(), Chosen->bPlayerUnit) : FieldActor::Invalid;
            // Session.apply_command: a dial applies to the survivors. Interactions must keep their named actors.
            if (!bInteraction && State == FieldActor::Fallen) continue;
            if (State != FieldActor::Living)
            {
                ++A.OrdersRefused;
                PublishGuest(*Peer, true);
                return;
            }
            Selection.AddUnique(Chosen);
        }
        if (!bInteraction) Unit = Selection.IsEmpty() ? nullptr : Selection[0].Get();
    }
    else if (bInteraction && Unit)
    {
        Selection.Add(Unit);
    }
	const bool bVillage = UEIBriefingSubsystem::IsVillage(Mode);
	const bool bMap = Mode->TravelMap && Mode->TravelMap->IsOpen();
	const bool bShop = G.OpenShop != 0 && In.Shop == G.OpenShop;
	++A.OrdersSeen;
	if (!ei::coopguest::orderAllowed(Kind, bVillage, bMap, !Unit || !Unit->IsAlive(), bShop, In.Number))
	{
		++A.OrdersRefused;
		UE_LOG(LogTemp, Display, TEXT("Session guest order %u refused"), unsigned(In.Kind));
		PublishGuest(*Peer, true);
		return;
	}
	if (Kind == Order::Travel)
	{
		// A choice carries only the id of the offer and its row. The same
		// callbacks as the host's map recheck the route and do the travel.
		AEITravelMap* Map = Mode->TravelMap;
		if (!Map || !ei::coopguest::canPickRoute(Owner, CampaignLeader(), In.Entity, A.OpenRoute.Entity,
			In.Number, Map->Options.Num()))
		{
			++A.OrdersRefused;
			PublishGuest(*Peer, true);
			return;
		}
		Mode->ChooseRoute(In.Number);
		return;
	}
	if (Kind == Order::Lever)
	{
		// The operator and the later use both test the campaign's quest keys.
		auto* Host = Cast<AEIPlayerController>(Mode->GetWorld()->GetFirstPlayerController());
		AEILever* Lever = Mode->Map ? Mode->Map->FindLever(In.Entity) : nullptr;
		if (Host && Host->ApplyLeverSelection(Selection, Lever, In.bFlag, Owner)) ++A.GuestLevers;
		PublishGuest(*Peer, true);
		return;
	}
	// session.gd's trade / repair / spell_constr replies: the outcome goes with the state it changed.
	const auto Deal = [&](bool bDone, const FString& Op = FString(), const TArray<FString>& Made = TArray<FString>())
	{
		G.DealSequence = In.Sequence;
		G.bDealDone = bDone;
		G.DealOp = Op;
		G.DealMade = Made;
	};
	// A pile's counted entries, lower case, up to the economy's limit.
	const auto Unpile = [](const TArray<FString>& Entries, TArray<FString>& Out)
	{
		std::vector<std::string> Raw, Copies;
		for (const FString& S : Entries) Raw.push_back(TCHAR_TO_UTF8(*S.ToLower()));
		if (!ei::coopguest::unpackPile(Raw, size_t(ei::shops::MaxTradeItems), Copies)) return false;
		for (const std::string& S : Copies) Out.Add(UTF8_TO_TCHAR(S.c_str()));
		return true;
	};
	{
		FEICoopPurseScope Purse(this, Owner, false);
		UEICampSubsystem::FActing Acting(*Camp, Unit, In.Shop);
		switch (Kind)
		{
		case Order::Press: Camp->Press(In.A, In.B); break;
		case Order::PressSpell: Camp->PressSpell(In.A, In.bFlag); break;
		case Order::Trade:
		{
			TArray<FString> Buy, Sell;
			const bool bTraded = Unpile(In.List1, Buy) && Unpile(In.List2, Sell) && Buy.Num() + Sell.Num() <= ei::shops::MaxTradeItems && Camp->Trade(Buy, Sell);
			Deal(bTraded, FString(), bTraded ? Camp->DealReceived : TArray<FString>());  // what the bag received (CL-504)
			break;
		}
		case Order::Repair:
		{
			TArray<FString> Items;
			Deal(Unpile(In.List1, Items) && Camp->Repair(Items));
			break;
		}
		case Order::RepairAll: Deal(Camp->RepairAll(&In.List1)); break;  // the guest's quoted list (AUD-db6056b)
		case Order::Construct:
		{
			const bool bBuilt = Camp->Construct(In.A, In.B, In.List1.IsEmpty() ? In.C : In.List1[0], In.bFlag);
			Deal(bBuilt, FString(), bBuilt ? Camp->DealReceived : TArray<FString>());
			break;
		}
		case Order::Deconstruct:
		{
			const bool bApart = Camp->Deconstruct(In.A, In.bFlag);  // the guest's own pile says whose item (GitHub #324)
			Deal(bApart, FString(), bApart ? Camp->DealReceived : TArray<FString>());
			break;
		}
		case Order::SpellConstr:
		{
			ei::camp::SpellPile Pile;
			FString Code = In.A, Op;
			Pile.ready = !In.bFlag;
			Code.Split(TEXT(":"), nullptr, &Code);
			Pile.spell = TCHAR_TO_UTF8(*Code.ToLower());
			Pile.from = TCHAR_TO_UTF8(*In.B);
			for (const FString& R : In.List1) Pile.runes.push_back(TCHAR_TO_UTF8(*R));
			for (const FString& R : In.List2) Pile.runeFrom.push_back(TCHAR_TO_UTF8(*R));
			TArray<FString> Made;
			Deal(Pile.runes.size() == Pile.runeFrom.size() && Camp->SpellConstr(Pile, Op, Made), Op, Made);
			break;
		}
		// AUD-1f8a004: the host's camp screen refuses training away from a camp; the authority holds a guest's order
		// to the same rule (the host's own CampAvailable: the shared world's village or open travel map).
		case Order::Train: if (Unit && ei::coopguest::campOrderAllowed(Kind, Camp->CampAvailable())) Unit->Train(In.bFlag, In.A); break;
		case Order::Untrain: if (Unit && ei::coopguest::campOrderAllowed(Kind, Camp->CampAvailable())) Unit->Untrain(In.bFlag, In.A); break;
		case Order::Refund: if (Unit && ei::coopguest::campOrderAllowed(Kind, Camp->CampAvailable())) Unit->RefundTraining(In.bFlag); break;
		case Order::Weapon:
		{
			if (In.bFlag)
			{
				FGuid Instance;
				if (!Unit || !FGuid::ParseExact(In.A, EGuidFormats::Digits, Instance) || !Unit->SelectWeaponInstance(Instance))
				{
					++A.OrdersRefused;
				}
			}
			// A text key names a cell only for a unit without weapon instances, the rule EIEquipmentView::Resolve
			// applies to every seat's click (CL-406): a unit with them is ordered by instance, so a stale cached text
			// (its charge changed since) selects nothing instead of the copy the AUD-1beec69 fallback would find.
			else if (!Unit) ++A.OrdersRefused;
			else
			{
				Unit->EnsureWeaponCellInstances();
				if (EIEquipmentView::ValidInstances(Unit->Weapons.Num(), Unit->WeaponInstances, Unit->WeaponCellInstances)) ++A.OrdersRefused;
				else Unit->SelectWeapon(In.A);
			}
			break;
		}
		case Order::Gait: AEIPlayerController::ApplyPartyGait(Selection, In.Number); break;
        case Order::Aggression: AEIPlayerController::ApplyPartyAggression(Selection, In.bFlag); break;
        case Order::Clock: GuestClock(*Mode, Owner, In.Number); break;
		case Order::SideQuest: EISideQuests::Accept(Mode, In.A); break;
		case Order::LeaveExit:
			if (ei::lmp::answerExit(G.LmpExit, In.Number, !In.bFlag) && Unit)
				GuestLeaveExit(*Mode, Owner, *Unit, In.Number);
			break;
		// NetStatus.set_trading: a closed trader's screen ends this player's shop (Session.shop_id).
		case Order::Trading: SetTrading(Owner, In.bFlag); if (!In.bFlag) G.OpenShop = 0; break;  // the host's own path too
		case Order::MovieDone: MovieAck(Owner, In.Entity); break;
		case Order::Swap: break;  // below, outside this purse scope
		case Order::Belt:
		{
			if (In.bFlag)
			{
				if (Unit) GuestAimedBelt(*Mode, Owner, *Unit, In);
				break;
			}
			if (Unit) EIBeltCast::UseNow(*Unit, In.A, In.Slot, In.Number != 0);  // the host's own belt key's order (ONE-belt)
			break;
		}
		case Order::Click:
			GuestClick(*Mode, Owner, *Unit, Game.Entities.FindRef(In.Entity).Get(), In.bFlag, Selection, In.Number != 0, In.bPoint ? &In.Point : nullptr,
				In.Lever && Mode->Map ? Mode->Map->FindLever(In.Lever) : nullptr);
			break;
		case Order::Steal: if (Unit) GuestSteal(*Mode, *Unit, Game.Entities.FindRef(In.Entity).Get(), In.bFlag); break;
		case Order::Topic: GuestTopic(*Mode, Owner, *Unit, In.A, Game.Entities.FindRef(In.Entity).Get()); break;
		case Order::DialogDone: Talk->DoneBy(Owner, In.A); break;
		case Order::DialogSkip: Talk->SkipBy(Owner); break;
		default: break;
		}
	}
	// PlayerSwap.command: the host moves the purses itself (EIPlayerSwap.cpp).
	if (Kind == Order::Swap)
	{
		// AUD-b558b52: the guest sends its pile as stacks (EIPlayerSwap::PackItems); a malformed one is no command.
		TArray<FString> Items;
		if (EIPlayerSwap::UnpackItems(In.List1, Items)) SwapCommand(Owner, In.Number, In.Entity, Items, FCString::Atoi64(*In.A));
	}
	PublishGuest(*Peer, true);
}
void UEICoopSessionSubsystem::GuestAimedBelt(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero, const FEICoopGuestOrder& In)
{
	// Session "use" with a target: AEIPlayerController::CastOn's belt branch (EIBeltCast), the guest's own direct
	// view's in-place flag (Order.Number) and the order marks sent to that player, as the host's own pick shows.
	if (In.Point.ContainsNaN() || !Authority || !Authority->Gameplay) return;
	AEIUnit* Clicked = In.Entity ? Authority->Gameplay->Entities.FindRef(In.Entity).Get() : nullptr;
	const FVector* Ground = In.Point.IsNearlyZero() ? nullptr : &In.Point;  // (0, 0): no place
	const EIBeltCast::FCast Belt = EIBeltCast::OrderBelt(Hero, In.A, Clicked, Ground, In.Number != 0, false, In.Slot);
	if (!Belt.bOk)
	{
		UE_LOG(LogTemp, Display, TEXT("Session guest belt aim refused: %s"), *In.A);
		return;
	}
	Belt.ShowMarks(Hero, Owner);
}
void UEICoopSessionSubsystem::GuestClock(AEIPlayGameMode& Mode, int64 Owner, int32 Sector)
{
	// Session.set_coop_clock: its permission (LMP alike, GitHub #281), and a speed permission alone
	// does not resume the game. A village or the map takes the pause alone (Game.set_speed).
	// The rule and the change are the authority's, the host's own dial's (ONE-clock): the clock switch, a village or
	// the route map, a film's hold (AUD-21db16f). The host's Esc menu and its click are the host's own.
	auto* HostPC = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
	const int32 Mask = PermissionMask(Owner);
	if (!HostPC || !HostPC->SeatClockAllowed(Sector) || !ei::coopguest::clockPermitted(Sector, Mask)) return;
	const bool bPaused = HostPC->IsPaused();
	HostPC->ApplyClockSector(Sector);
	if (ei::coopguest::clockKeepsPause(Sector, bPaused, Mask))
	{
		Mode.bClockKey = true;
		HostPC->SetPause(true);
		Mode.bClockKey = false;
	}
}
void UEICoopSessionSubsystem::GuestQuestNote(const FString& Label, const FString& Quest, int32 Objective, int32 SoundPriority, bool bBird)
{
	// GameHUD._quest_note on every peer, through the seat's FieldSeatQuestNote (CL-253).
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::QuestNote;
	Event.A = Label;
	Event.B = Quest;
	Event.Number = Objective;
	// GameHUD._quest_note on each peer: its sound's priority and, a whole quest done, the bird (AUD-aa0b5d3).
	Event.Numbers = {FMath::Clamp(SoundPriority, 0, 3), bBird ? 1 : 0};
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Event);
	}
}
void UEICoopSessionSubsystem::GuestSay(const AEIUnit& Who, const FString& Id, bool bBlock)
{
	// vm.gd "say": every peer speaks the line and shows its text, in its own language (ONE-say-text).
	if (!Authority || !EICoopSessionIdentity::MenuSession() || !GameplayReady() || Id.IsEmpty() || Id.Len() > 64) return;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Speech;
	Event.Entity = WorldEpoch();
	Event.A = Id;
	Event.B = Who.Prototype;
	Event.Entities = {EntityOf(&Who)};
	Event.Number = bBlock ? 1 : 0;
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Event);
	}
}
void UEICoopSessionSubsystem::GuestRemark(const AEIUnit& Speaker, int32 Code, const TSet<int64>& Audience)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession() || !GameplayReady()) return;
	const int64 Entity = EntityOf(&Speaker);
	if (!Entity) return;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Remark;
	Event.Entity = WorldEpoch();
	Event.Entities = {Entity};
	Event.Number = Code;
	for (const auto& Peer : Authority->Peers)
	{
		if (!Audience.Contains(Peer->Owner.value) || !ActiveGameplayPeer(*Authority, *Peer)) continue;
		if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Event);
	}
}

EEIAckDelivery UEICoopSessionSubsystem::RouteGuestAck(const AEIUnit& Unit, int32 Code, int32 Said, int64 Context)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return EEIAckDelivery::Local;
	const int64 Owner = EICoopCommand::Commander(&Unit);
	if (Owner <= 0) return EEIAckDelivery::Local;
	const int64 Entity = EntityOf(&Unit);
	if (!GameplayReady() || !Entity || !OwnerPresent(Owner)) return EEIAckDelivery::Refused;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Ack;
	Event.Entity = WorldEpoch();
	Event.Entities = {Entity};
	Event.Number = Code;
	Event.Numbers = {Said};
	// CL-131: a Bored line's context (gait, allod, hour, weather) goes with it.
	if (Context >= 0 && Context <= MAX_int32) Event.Numbers.Add(int32(Context));
	BroadcastGuests(Event, Owner);
	++GuestAcksSent;
	return EEIAckDelivery::Routed;
}
void UEICoopSessionSubsystem::GuestClick(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero, AEIUnit* Clicked, bool bDouble,
	const TArray<TWeakObjectPtr<AEIUnit>>& Selection, bool bAdd, const FVector* Ground, AEILever* Lever)
{
	// Game.order_on's orders for this player through the host's own click's application (CL-346): its selection, judged
	// against its first (CL-428); Hero, the unit the order names, is the one that talks; its pointer's ground and lever.
	auto* Host = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
	if (Host) Host->IssueClick(Owner, Authority->RevivesOrdered, &Hero, Selection, Clicked, bAdd, bDouble, Ground, Lever);
}
void UEICoopSessionSubsystem::SendGuestOrderMarks(int64 Owner, AEIUnit* Unit, const FVector& At, int32 MarkMode, float Reach,
	const FString& Spell, bool bSpellOnUnit)
{
	if (!Unit || !Authority || !Authority->Gameplay) return;
	const int64 Entity = EntityOf(Unit);
	auto* Marks = AEIOrderMarks::Find(Unit);
	FEIOrderNotice N;
	if (!Entity || !Marks || !Marks->BuildOrder(Unit, At, MarkMode, Reach, N, Spell, bSpellOnUnit)) return;
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::OrderPath;
	Event.Entity = int64(Authority->Epoch);
	Event.Entities = {Entity};
	Event.Number = N.DotsMode;
	Event.bFlag = N.bCross;
	for (int32 I = 0; I < FMath::Min(N.Ticks.Num(), int32(ei::coopguest::MaxOrderPathTicks)); ++I)
	{
		const FVector& Dot = N.Ticks[int32(ei::coopguest::orderPathTickIndex(size_t(I), size_t(N.Ticks.Num())))];
		Event.Hours.Append({float(Dot.X), float(Dot.Y), float(Dot.Z)});
	}
	Event.Hours.Append({float(N.Target.X), float(N.Target.Y), float(N.Target.Z)});
	BroadcastGuests(Event, Owner);
	++Authority->OrderPathsSent;
}
void UEICoopSessionSubsystem::GuestSteal(AEIPlayGameMode& Mode, AEIUnit& Hero, AEIUnit* Victim, bool bRun)
{
	// Session "steal" (AUD-98f78d7, Game.cast_on SCIENCE): the host's own steal order (ONE-steal). The take is
	// credited to the thief's owner (AEIPlayGameState's FEICoopPurseScope).
	if (AEIPlayerController::StealOrder(&Hero, Victim, bRun)) ++Authority->GuestThefts;
}
void UEICoopSessionSubsystem::GuestTopic(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero, const FString& Var, AEIUnit* Partner)
{
	// Briefings.topic: a "constr<N>" row opens that player's own camp screen on the
	// trader (the record restocks for the whole party); any other plays for everyone.
	auto* Talk = UEIBriefingSubsystem::Get(&Mode);
	auto* Camp = UEICampSubsystem::Get(&Mode);
	if (!Talk || !Camp) return;
	// Briefings.topic: the one topic rule, the host's own pick's (ONE-topic); this seat opens a trader's shop.
	int32 N = -1;
	if (!Talk->TopicBy(Owner, &Hero, Partner, Var, N))
	{
		++Authority->OrdersRefused;
		return;
	}
	if (N >= 0)
	{
		if (Camp->PrepareShop(N))
		{
			Authority->Guests.FindOrAdd(Owner).OpenShop = N;
			for (auto& Peer : Authority->Peers) if (Peer->Owner.value == Owner) PublishGuest(*Peer, true);
			FEICoopGuestEvent Event;
			Event.Kind = EEICoopGuestEvent::Shop;
			Event.Number = N;
			BroadcastGuests(Event, Owner);
		}
	}
}
void UEICoopSessionSubsystem::GuestBring(AEICoopSessionPlayerController* Controller, const TArray<uint8>& Payload)
{
	if (!Authority || Payload.Num() > 1024 * 1024) return;
	for (auto& P : Authority->Peers)
	{
		if (P->Controller.Get() != Controller || (Authority->Gameplay && Authority->Gameplay->Peers.Contains(P->Handle.value))) continue;
		auto Bring = MakeShared<FEICoopGuestBring>();
		auto* Data = UEIGameDataSubsystem::Get(this);
		// CoopProgress._rpc_bring: another campaign's hero stays home.
		if (!EICoopGuest::Unpack(*Bring, Payload) || !Data || !Data->IsOpen() || Bring->CampaignId != Data->CampaignId()) return;
		P->Brought = Bring;
		UE_LOG(LogTemp, Display, TEXT("Session guest brings a hero of %s"), *Bring->Hero.Prototype);
	}
}
bool UEICoopSessionSubsystem::SanitizeBrought(FEICoopGuestBring& B, const FString& PlayerName) const
{
	// CoopProgress.sanitize_hero: an unknown prototype becomes the campaign's hero,
	// unknown items are dropped, numbers clamped; a fresh body in this world.
	auto* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return false;
	const ei::Database& Db = *Data->Game().db;
	FEISavedUnit& H = B.Hero;
	// Only the authority's own checkpoint can restore this session's party variables.
	H.LuaPartyVars.Reset();
	if (H.Prototype.IsEmpty() || H.Prototype.Len() > 64 || !Db.find("monster_prototypes", TCHAR_TO_UTF8(*H.Prototype))) H.Prototype = TEXT("Human Hero");
	H.Experience = ei::coopguest::clampExperience(H.Experience);
	H.TotalExperience = ei::coopguest::clampExperience(H.TotalExperience);
	// CoopProgress.sanitize_hero: the clerk's receipt, sanitized (camp_grants.gd).
	H.CampChoice = UTF8_TO_TCHAR(ei::campgrants::encode(ei::campgrants::sanitize(TCHAR_TO_UTF8(*H.CampChoice))).c_str());
	H.ExperienceDebt = ei::coopguest::clampExperience(H.ExperienceDebt);
	// TrainingRefund.sanitize: a finite credit of at least 0, at most the billion-point ceiling (AUD-4ae3f87).
	H.TrainingRefundCredit = FMath::IsFinite(H.TrainingRefundCredit) ? FMath::Clamp(H.TrainingRefundCredit, 0.0, 1.0e9) : 0.0;
	// CL-592: a brought class hero's reset baseline is the class's own preset, recomputed (a lower one would refund
	// experience the hero never spent); a hero without one resets to its npcs row.
	H.StartingPerks.Reset();
	if (H.StartingSkills.Num() != 0)
	{
		FEISavedUnit Preset;
		FString Error;
		H.StartingSkills.Reset();
		if (EICoopSessionCharacter::BuildNew(*Data, H.Prototype, PlayerName, Preset, Error))
		{
			H.StartingSkills = Preset.StartingSkills;
			H.StartingPerks = Preset.StartingPerks;
		}
	}
	const auto Filter = [&Db](const TArray<FString>& In, const char* Kind, int32 Limit)
	{
		TArray<FString> Out;
		for (const FString& S : In)
		{
			if (Out.Num() >= Limit) break;
			const std::string Id = TCHAR_TO_UTF8(*S.ToLower());
			if (S.Len() <= 96 && (!Kind ? !ei::play::itemKind(Db, Id).empty() : ei::play::itemKind(Db, Id) == Kind)) Out.Add(S.ToLower());
		}
		return Out;
	};
	H.Armors = Filter(H.Armors, "armor", 16);
	H.Weapons = Filter(H.Weapons, "weapon", ei::coopguest::WeaponMax);
	H.WeaponInstances.Reset();
	H.WeaponCellInstances.Reset();
	H.ArmorWear.SetNum(H.Armors.Num());
	H.WeaponWear.SetNum(H.Weapons.Num());
	H.WeaponSlots = Filter(H.WeaponSlots, "weapon", ei::coopguest::WeaponMax);
	std::vector<std::string> Belt;
	for (const FString& S : Filter(H.QuickItems, nullptr, 32)) Belt.push_back(TCHAR_TO_UTF8(*S));
	const std::vector<std::string> Extras = ei::coopguest::capBelt(Belt);
	H.QuickItems.Reset();
	for (const std::string& S : Belt) H.QuickItems.Add(UTF8_TO_TCHAR(S.c_str()));
	B.Money = ei::coopguest::clampMoney(B.Money);
	TMap<FString, int32> Bag;
	int32 Total = 0;
	for (const TPair<FString, int32>& P : B.Bag)
	{
		const FString Key = P.Key.ToLower();
		const std::string Id = TCHAR_TO_UTF8(*Key);
		if (P.Value <= 0 || Total >= ei::coopguest::BagMax || (Key.Len() > 128) || (ei::play::itemKind(Db, Id).empty() && !Key.StartsWith(TEXT("spell:")))) continue;
		const int32 N = FMath::Min(P.Value, ei::coopguest::BagMax - Total);
		Bag.Add(Key, N);
		Total += N;
	}
	for (const std::string& S : Extras) Bag.FindOrAdd(UTF8_TO_TCHAR(S.c_str())) += 1;
	B.Bag = MoveTemp(Bag);
	// The player's name, and a fresh unit in the host's world.
	H.MobName = PlayerName;
	EIUnitView::SetSavedName(H, PlayerName, {ei::unitview::NameKind::Literal, TCHAR_TO_UTF8(*PlayerName)});
	H.Side = 0;
	H.Merc = -1;
	H.bDead = false;
	H.bPresent = true;
	H.bGear = H.bItems = H.bSpells = true;
	H.bRoster = H.bPending = H.bPetRecord = H.bTravelWaiting = H.bDismissedMerc = false;
	H.Location = FVector::ZeroVector;
	EISavedEffects::Drop(H);
	H.Loot.Reset();
	H.Pockets.Reset();
	H.PartFractions.Reset();
	H.PartStates.Reset();
	H.Hostility.Reset();
	return true;
}
void UEICoopSessionSubsystem::AdoptSavedClassHero(int64 Owner, const FString& Key, const FString& PlayerName, bool bBrought)
{
	// CL-234 (session.gd _spawn_late_joiner: state.party_records(idx)): the class hero the host's save kept for this
	// player deploys again, with its experience, training and gear, instead of a fresh one of the chosen class.
	// GH-316: the row is the one the player chose (SavedRowKey), not only the one of its name.
	auto& A = *Authority;
	const FEISavedCoopGuest* Saved = bBrought || Key.IsEmpty() || A.CarriedHeroes.Contains(Owner) ? nullptr : A.SavedGuests.Find(Key);
	if (!Saved || !Saved->bCampaignPurse || !Saved->bHero) return;
	RestoreCheckpointHero(A, Owner, *Saved);
	RestoreGuestFollowers(A, Owner, *Saved);
	A.Guests.FindOrAdd(Owner).Name = PlayerName;
	A.SavedGuests.Remove(Key);
	A.HeroHolders.Add(Key, Owner);
}
FString UEICoopSessionSubsystem::SavedRowKey(const FEICoopSessionPeerRef& Peer, const FString& PlayerName) const
{
	if (!Authority) return FString();
	const FString Key = UTF8_TO_TCHAR(ei::coopguest::claimedRowKey(ei::coopguest::HeroClaim(Peer.HeroClaim),
		TCHAR_TO_UTF8(*Peer.ClaimedKey), TCHAR_TO_UTF8(*GuestKey(PlayerName))).c_str());
	// A row another player holds is not this one's, whatever its name.
	const int64* Holder = Authority->HeroHolders.Find(Key);
	return Holder && *Holder != Peer.Owner.value ? FString() : Key;
}
void UEICoopSessionSubsystem::SendHeroOffers(FEICoopSessionPeerRef& Peer, bool bRefused)
{
	auto* Controller = Peer.Controller.Get();
	if (!Authority || !Controller) return;
	TArray<FEICoopHeroOffer> Offers;
	for (const auto& Row : ei::coopguest::heroOffers(Authority->SavedHeroRows, HolderMap(*Authority), Peer.Owner.value))
	{
		FEICoopHeroOffer& O = Offers.AddDefaulted_GetRef();
		O.Key = UTF8_TO_TCHAR(Row.key.c_str());
		O.Name = UTF8_TO_TCHAR(Row.name.c_str());
		O.Prototype = UTF8_TO_TCHAR(Row.prototype.c_str());
		O.Experience = Row.experience;
		for (const std::string& G : Row.gear) O.Gear.Add(UTF8_TO_TCHAR(G.c_str()));
		O.bClassHero = Row.classHero;
		O.bOccupied = Row.occupied;
	}
	Peer.bHeroOffered = true;
	Controller->ClientSessionHeroOffers(Offers, bRefused);
}
void UEICoopSessionSubsystem::OfferLobbyHeroes(FEICoopSessionPeerRef& Peer)
{
	// GH-316: in the lobby the start save is not loaded yet (RestoreGuestCheckpoints runs at the game's start), so its
	// guest heroes are read from the save itself, and the guest answers before the game begins.
	auto& A = *Authority;
	auto* Lmp = UEILmpSubsystem::Get(this);
	if (A.Started || A.StartSlot.IsEmpty() || (Lmp && Lmp->Active()) || !EICoopSessionIdentity::MenuSession()) return;
	if (!A.bLobbyHeroRowsRead)
	{
		A.bLobbyHeroRowsRead = true;
		if (const auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(A.StartSlot, 0))) SavedHeroRowsOf(*Save, A.SavedHeroRows);
	}
	if (!A.SavedHeroRows.empty()) SendHeroOffers(Peer, false);
}
bool UEICoopSessionSubsystem::OfferSavedHeroes(FEICoopSessionPeerRef& Peer, double Now)
{
	// GH-316: only a game loaded from a save with guest heroes asks; a new game deploys at once as before.
	auto& A = *Authority;
	const bool bOffered = !A.SavedHeroRows.empty() && EICoopSessionIdentity::MenuSession();
	if (!bOffered) return true;
	// A player that already has its hero (restored to it at the load, or carried from its last world) is not asked.
	const int64 Owner = Peer.Owner.value;
	if (A.CarriedHeroes.Contains(Owner) || A.CheckpointBodies.Contains(Owner)) return true;
	for (const auto& H : A.HeroHolders) if (H.Value == Owner && Peer.HeroClaim == 0) return true;
	if (Peer.HeroOffersAt < 0)
	{
		Peer.HeroOffersAt = Now;
		SendHeroOffers(Peer, false);
	}
	// ClaimHero applied the answer; without one by HeroClaimWait the player goes on as before (its name's row).
	return !ei::coopguest::awaitClaim(true, ei::coopguest::HeroClaim(Peer.HeroClaim), Now, Peer.HeroOffersAt);
}
void UEICoopSessionSubsystem::ClaimHero(AEICoopSessionPlayerController* Controller, uint8 Claim, const FString& Key)
{
	if (!Authority || Claim > uint8(ei::coopguest::HeroClaim::Import) || Key.Len() > 256) return;
	auto& A = *Authority;
	for (auto& P : A.Peers)
	{
		if (P->Controller.Get() != Controller || P->Owner.value <= 0) continue;
		// Once deployed, the hero is chosen.
		if (A.Gameplay && A.Gameplay->Peers.Contains(P->Handle.value)) return;
		const int64 Owner = P->Owner.value;
		const auto C = ei::coopguest::HeroClaim(Claim);
		const FString RowKey = C == ei::coopguest::HeroClaim::Continue ? Key : FString();
		if (!ei::coopguest::claimAllowed(A.SavedHeroRows, HolderMap(A), Owner, C, TCHAR_TO_UTF8(*RowKey))
			|| (!RowKey.IsEmpty() && !A.SavedGuests.Contains(RowKey) && A.HeroHolders.FindRef(RowKey) != Owner))
		{
			++A.HeroClaimsRefused;
			SendHeroOffers(*P, true);
			return;
		}
		// Its earlier claim, if any, is free again.
		for (auto It = A.HeroHolders.CreateIterator(); It; ++It)
			if (It->Value == Owner && A.SavedGuests.Contains(It->Key)) It.RemoveCurrent();
		P->HeroClaim = Claim;
		P->ClaimedKey = RowKey;
		if (!RowKey.IsEmpty()) A.HeroHolders.Add(RowKey, Owner);
		++A.HeroClaims;
		// Continuing a class hero, or making a new one, never takes the brought save's hero (it was that save's Zak).
		const FEISavedCoopGuest* Row = RowKey.IsEmpty() ? nullptr : A.SavedGuests.Find(RowKey);
		if (!ei::coopguest::useBrought(C, Row && Row->bCampaignPurse)) P->Brought.Reset();
		// A new hero's class comes with the answer (Key); a continued hero is its row's.
		if (C == ei::coopguest::HeroClaim::New && !Key.IsEmpty()) ChooseCharacter(Controller, Key);
		else if (Row && Row->bHero && P->CharacterPrototype.IsEmpty()) P->CharacterPrototype = Row->Hero.Prototype;
		// The others still choosing see it taken.
		for (auto& Other : A.Peers)
			if (Other.Get() != P.Get() && Other->bHeroOffered && !(A.Gameplay && A.Gameplay->Peers.Contains(Other->Handle.value)))
				SendHeroOffers(*Other, false);
		return;
	}
}
void UEICoopSessionSubsystem::ApplyBring(FEICoopSessionAuthority::FPeer& Peer, int64 Owner, const FString& PlayerName)
{
	// CoopProgress.on_hello: once. A returning player keeps its hero in this game.
	auto& G = Authority->Guests.FindOrAdd(Owner);
	if (!Peer.Brought.IsValid() || G.bOwnPurse) return;
	// The host's save had this player (on_hello: joiners has the key): it goes on with that entry. GH-316: the entry
	// it chose, else the one of its name.
	const FString RowKey = SavedRowKey(Peer, PlayerName);
	FString KeepTally, KeepHost, KeepWorld;
	int64 KeepSequence = 0;
	bool bSharedResume = false;
	if (const FEISavedCoopGuest* Saved = Authority->SavedGuests.Find(RowKey); Saved && !Saved->bCampaignPurse)
	{
		RestoreGuestFollowers(*Authority, Owner, *Saved);
		const int64* Seen = Peer.Brought->Applied.Find(Saved->Tally);
		if (ei::coopguest::acknowledgedSource(Saved->Sequence, Seen != nullptr, Seen ? *Seen : -1))
		{
			// _acknowledged_source: it brings its co-op save made from every package of this tally; that
			// save is its game now (its hero, purse and story), the tally goes on from it.
			KeepTally = Saved->Tally;
			KeepSequence = *Seen;
			KeepHost = Saved->CheckpointHost;
			KeepWorld = Saved->CheckpointWorld;
			// Checkpoint.eligible: its save stands unchanged at this tally's last complete package and the
			// host stands where that package was made: it resumes the host's checkpoint (adopted below).
			ei::coopguest::Eligibility E;
			E.receipt = TCHAR_TO_UTF8(*Peer.Brought->Checkpoints.FindRef(Saved->Tally));
			E.broughtSignature = TCHAR_TO_UTF8(*EICoopGuest::Signature(EICoopGuest::BringStory(this, *Peer.Brought)));
			E.checkpointHost = TCHAR_TO_UTF8(*Saved->CheckpointHost);
			E.hostSignature = TCHAR_TO_UTF8(*EICoopGuest::Signature(HostStory(*Authority, this)));
			E.checkpointWorld = TCHAR_TO_UTF8(*Saved->CheckpointWorld);
			E.worldSignature = TCHAR_TO_UTF8(*HostWorldSignature(this));
			E.savedLead = TCHAR_TO_UTF8(*Saved->Hero.Prototype);
			E.broughtLead = TCHAR_TO_UTF8(*Peer.Brought->Hero.Prototype);
			bSharedResume = ei::coopguest::checkpointEligible(E);
			Authority->LastResumeWeighed = FString::Printf(TEXT("eligible=%d receipt=%d brought=%d host=%d world=%d lead=%d"), bSharedResume,
				!E.receipt.empty(), E.receipt == E.broughtSignature, E.checkpointHost == E.hostSignature, E.checkpointWorld == E.worldSignature,
				E.savedLead == E.broughtLead);
			// The brought source supplies progress and the purse. The host save
			// still owns the body in its restored world.
			if (HasCheckpointBody(*Saved)) Authority->CheckpointBodies.Add(Owner, Saved->Hero);
			Authority->SavedGuests.Remove(RowKey);
			Authority->HeroHolders.Add(RowKey, Owner);
			++Authority->GuestsRebased;
		}
		else
		{
			const bool bHero = Saved->bHero;
			const FString Proto = Saved->Hero.Prototype;
			AdoptSaved(this, *Authority, G, Owner, *Saved);
			G.Name = PlayerName;
			// on_hello, a saved joiner that did not rebase: in step only where its own game reached this zone.
			const FString Here = Authority->ZoneNow.ToLower();
			const float* Reached = G.Vars.Find(TEXT("z.") + Here);
			G.Joiner.present = false;
			G.Joiner.clean = false;
			G.Joiner.inSync = !Here.IsEmpty() && ei::coopguest::reachedZone(G.Visited.Contains(Here), Reached ? *Reached : 0.0f);
			Authority->SavedGuests.Remove(RowKey);
			Authority->HeroHolders.Add(RowKey, Owner);
			++Authority->GuestsResumed;
			if (bHero && !Proto.IsEmpty()) {Peer.CharacterPrototype = Proto;return;}
		}
	}
	FEICoopGuestBring Bring = *Peer.Brought;
	if (!SanitizeBrought(Bring, PlayerName)) return;
	if (Bring.bNew)
	{
		// CoopProgress.fresh_state: the campaign's own hero, built as a new game's.
		auto* Data = UEIGameDataSubsystem::Get(this);
		FEISavedUnit Fresh;
		FString Error;
		if (!Data || !EICoopSessionCharacter::BuildNew(*Data, TEXT("Human Hero"), PlayerName, Fresh, Error, true, false, true)) return;
		Bring.Hero = Fresh;
		SanitizeBrought(Bring, PlayerName);
	}
	G.bOwnPurse = true;
	G.Money = Bring.Money;
	G.Bag = Bring.Bag;
	G.Vars = Bring.Vars;
	G.Visited.Empty();
	for (const FString& Z : Bring.Visited) G.Visited.Add(Z.ToLower());
	G.Tally = KeepTally.IsEmpty() ? FGuid::NewGuid().ToString(EGuidFormats::Digits) : KeepTally;
	G.Sequence = KeepSequence;
	G.CheckpointHost = KeepHost;
	G.CheckpointWorld = KeepWorld;
	G.bReplaceCheckpoint = false;
	G.Name = PlayerName;
	// A new tally (or a rebased one) starts with nothing credited.
	G.Credits.Reset();
	G.CreditedZones.Reset();
	G.CreditedQuestItems.Reset();
	G.CreditedZoneStates.Reset();
	G.CreditedSideQuests.Reset();
	G.SideQuests.Reset();
	for (const TPair<FString, FString>& S : Bring.SideQuests)
		if (G.SideQuests.Num() < 256 && S.Key.Len() <= 64 && S.Value.Len() <= 32) G.SideQuests.Add(S.Key, S.Value);
	// Its own game's quest items (_rpc_bring quest_items): what a change of the host's is weighed against.
	G.QuestItems.Reset();
	for (const TPair<FString, int32>& Item : Bring.Bag)
		if (Item.Value > 0 && CampaignQuestItem(this, Item.Key)) G.QuestItems.Add(Item.Key, Item.Value);
	const bool bSameCheckpoint = JoinRunningWorld(G, *Peer.Brought);
	// on_hello shared_resume: rebased, not already at this checkpoint, and eligible.
	if (bSharedResume && !bSameCheckpoint && !Authority->ZoneNow.IsEmpty())
	{
		AdoptHostCheckpoint(*Authority, G, this);
		++Authority->GuestsSharedResumes;
	}
	Authority->CarriedHeroes.Add(Owner, Bring.Hero);
	Authority->ArrivingHeroes.Remove(Owner);
	Peer.CharacterPrototype = Bring.Hero.Prototype;
	if (auto* Frontend = GetGameInstance()->GetSubsystem<UEICoopFrontend>()) Frontend->Notice(EIText::T(TEXT("%s brings their own hero.")).Replace(TEXT("%s"), *PlayerName));
}
void UEICoopSessionSubsystem::HeroFell(AEIPlayGameMode& Mode, AEIUnit* Unit)
{
	if (!Authority || !Authority->Gameplay || !Unit || Mode.IsGameOver()
		|| Unit->MercNumber >= 0 || Unit->bPet) return;
	auto& A = *Authority;
	const double Now = FPlatformTime::Seconds();
	const int32 Living = LivingCampaignHeroes(A, Mode);
	if (!Living && AwaitingCheckpointSurvivor(A))
	{
		// Deployment can span several ticks. Give a pending survivor the
		// world-hold window, without arming a respawn until its actor attaches.
		if (A.DeferredCheckpointDeaths.IsEmpty())
			A.CheckpointDeathDeadline = HoldTicker.IsValid() ? HoldDeadline : Now + 30.0;
		A.DeferredCheckpointDeaths.AddUnique(Unit);
		return;
	}
	const int64 Owner = GuestOwnerOf(Unit);
	UE_LOG(LogTemp, Display, TEXT("Session hero fell: owner %lld, %d heroes alive"), Owner, Living);
	ResolveCampaignDeath(A, Mode, *Unit, Living, Now);
}
bool UEICoopSessionSubsystem::CampaignTravelHasSurvivor(const AEIPlayGameMode& Mode) const
{
	return EICoopSessionIdentity::MenuSession() && !EILmp::Active(&Mode) && !Mode.IsGameOver()
		&& GameplayReady() && Authority->Gameplay->Mode.Get() == &Mode
		&& LivingCampaignHeroes(*Authority, Mode) > 0;
}

bool UEICoopSessionSubsystem::DefeatHasSurvivor(const AEIPlayGameMode& Mode) const
{
	return EICoopSessionIdentity::MenuSession() && !EILmp::Active(&Mode) && GameplayReady()
		&& Authority->Gameplay->Mode.Get() == &Mode && LivingCampaignHeroes(*Authority, Mode) > 0;
}

const AEIUnit* UEICoopSessionSubsystem::FallenHoldsTrip(const AEIPlayGameMode& Mode) const
{
	if (!Authority || !Authority->Gameplay || !UEIGameplaySettings::FieldReviveAllowed(&Mode)) return nullptr;
	for (const AEIUnit* U : Mode.Party)
		if (U && RisesForTrip(*U)) return U;
	const auto& Game = *Authority->Gameplay;
	for (const auto& Pair : Game.OwnerEntity)
		if (Pair.Key > 0)
			if (const AEIUnit* U = Game.Entities.FindRef(Pair.Value).Get(); U && RisesForTrip(*U)) return U;
	return nullptr;
}

UEICoopSessionSubsystem::FGuestExit UEICoopSessionSubsystem::GuestExit(const AEIPlayGameMode& Mode,
	int64 Owner, const AEIUnit* Hero, const FString& ExitTarget, bool bExitOpen) const
{
	// A player leading the group never takes a private trip. Resolve the world and its leader once
	// for both the exit prompt and the travel order.
	if (EILmp::Active(&Mode) || ei::coopguest::leadsCampaign(Owner, CampaignLeader()))
		return {bExitOpen, ei::coopguest::SoloTrip::None};
	const auto* WorldMode = Authority && Authority->World.IsValid() ? Cast<AEIPlayGameMode>(Authority->World->GetAuthGameMode()) : nullptr;
	if (!WorldMode || Owner <= 0) return {};
	const auto& A = *Authority;
	// The zone the player's party is in: the session's world's unless it was placed elsewhere.
	const FString Here = A.LmpOwners.has(Owner) ? FString(UTF8_TO_TCHAR(A.LmpOwners.zoneOf(Owner).c_str())) : WorldMode->CurrentZone.ToLower();
	// The allod's base: a village ("brief" zone), the one the player is in or the one the exit leads to.
	const auto IsBase = [&Mode](const FString& Zone) { return !Zone.IsEmpty() && TravelZoneRecord(&Mode, Zone).type == "brief"; };
	const FString Base = IsBase(Here) ? Here : IsBase(ExitTarget.ToLower()) ? ExitTarget.ToLower() : FString();
	const auto* Campaign = UEICampaignSubsystem::Get(const_cast<AEIPlayGameMode*>(WorldMode));
	ei::coopguest::SoloTripCase C;
	C.guest = true;
	C.heroAlive = Hero && Hero->IsAlive();
	C.exitOpen = bExitOpen;
	C.baseStored = !Base.IsEmpty() && Campaign && Campaign->HasZone(Base);
	C.playerZone = TCHAR_TO_UTF8(*Here);
	C.hostZone = TCHAR_TO_UTF8(*WorldMode->CurrentZone.ToLower());
	C.exitTarget = TCHAR_TO_UTF8(*ExitTarget.ToLower());
	C.base = TCHAR_TO_UTF8(*Base);
	const auto Trip = ei::coopguest::soloTrip(C);
	return {Trip != ei::coopguest::SoloTrip::None, Trip};
}

ei::coopguest::SoloTrip UEICoopSessionSubsystem::SoloTripAt(const AEIPlayGameMode& Mode, int64 Owner, const AEIUnit* Hero,
	const FString& ExitTarget, bool bExitOpen) const
{
	return GuestExit(Mode, Owner, Hero, ExitTarget, bExitOpen).Trip;
}

bool UEICoopSessionSubsystem::GuestLeadsExit(const AEIPlayGameMode& Mode, int64 Owner, const AEIUnit* Hero,
	const FString& ExitTarget, bool bExitOpen) const
{
	return GuestExit(Mode, Owner, Hero, ExitTarget, bExitOpen).bLeads;
}

bool UEICoopSessionSubsystem::GuestLeadsExit(const AEIPlayGameMode& Mode, const ei::daylight::Zone& Zone, int64 Owner,
	const AEIUnit* Hero, int32 Exit) const
{
	if (Exit < 0 || Exit >= int32(Zone.exits.size())) return false;
	return GuestLeadsExit(Mode, Owner, Hero, UTF8_TO_TCHAR(Zone.exits[size_t(Exit)].to.c_str()), EILmp::ExitOpen(&Mode, Zone, Exit));
}

FString UEICoopSessionSubsystem::SoloTripNote(const AEIPlayGameMode& Mode, int64 Owner, const AEIUnit* Hero,
	const FString& ExitTarget, bool bExitOpen) const
{
	if (SoloTripAt(Mode, Owner, Hero, ExitTarget, bExitOpen) != ei::coopguest::SoloTrip::ToBase || FollowersOf(Owner).IsEmpty())
		return FString();
	return EIText::Keyed(TEXT("Your companions wait with the party until you come back."));
}

bool UEICoopSessionSubsystem::HeldHeroFell(AEIPlayGameMode& Mode, AEIUnit* Unit)
{
	if (!Authority || !Unit || Unit->IsAlive() || Unit->MercNumber >= 0 || Unit->bPet || EILmp::Active(&Mode)) return false;
	auto& A = *Authority;
	for (const auto& Held : A.HeldGameplay)
	{
		if (!Held.Value || Held.Value->Mode.Get() != &Mode) continue;
		const int64* Entity = Held.Value->EntityForUnit.Find(Unit);
		for (const auto& Pair : Held.Value->OwnerEntity)
			if (Entity && Pair.Key > 0 && Pair.Value == *Entity)
			{
				UE_LOG(LogTemp, Display, TEXT("GH-314: player %lld fell at %s, carried back to the party"), Pair.Key, *Held.Key);
				A.FallenReturns.Add(Pair.Key, FPlatformTime::Seconds() + FallenReturnDelay);
				return true;
			}
	}
	return false;
}

void UEICoopSessionSubsystem::ReturnFallenGuests(double Now)
{
	if (!Authority) return;
	auto& A = *Authority;
	auto* WorldMode = A.World.IsValid() ? Cast<AEIPlayGameMode>(A.World->GetAuthGameMode()) : nullptr;
	for (auto It = A.FallenReturns.CreateIterator(); It; ++It)
	{
		if (Now < It.Value()) continue;
		const int64 Owner = It.Key();
		It.RemoveCurrent();
		const FString Zone = A.LmpOwners.has(Owner) ? FString(UTF8_TO_TCHAR(A.LmpOwners.zoneOf(Owner).c_str())) : FString();
		const auto Context = A.HeldGameplay.FindRef(Zone);
		AEIPlayGameMode* HeldMode = Context ? Context->Mode.Get() : nullptr;
		AEIUnit* Hero = Context ? Context->Entities.FindRef(Context->OwnerEntity.FindRef(Owner)).Get() : nullptr;
		// Raised in the meantime (nothing does now; the base has no one else): it walks back itself.
		if (!WorldMode || !HeldMode || !Hero || Hero->IsAlive()) continue;
		const auto* G = A.Guests.Find(Owner);
		bool bBack = false;
		{
			FEICoopGameplayScope Scope(A, Context);
			bBack = DepartIndependent(*HeldMode, Owner, *Hero, WorldMode->CurrentZone, FMath::Max(1, G ? G->SoloTripEntrance : 1));
		}
		if (bBack)
			NoticeAll(EIText::Keyed(TEXT("%s fell at the base and was carried back to the party."), OwnerLabelOf(Owner)), Owner);
	}
}

FString UEICoopSessionSubsystem::AwayAtBase() const
{
	if (!Authority || !Authority->LmpOwners.split() || !Authority->World.IsValid() || EILmp::Active(Authority->World.Get())) return FString();
	// Connected players only: a guest that dropped out at the base holds nothing (its record waits there, and a
	// whole-session move gathers it with the base's other parties).
	const std::string Host = Authority->LmpOwners.zoneOf(0);
	for (const int64 Owner : ConnectedGuestOwners())
		if (Authority->LmpOwners.has(Owner) && Authority->LmpOwners.zoneOf(Owner) != Host)
		{
			// Never "" while split: an unnamed player still holds the party (its number stands for its name).
			const FString Label = OwnerLabelOf(Owner);
			return Label.IsEmpty() ? FString::Printf(TEXT("%lld"), Owner) : Label;
		}
	return FString();
}

void UEICoopSessionSubsystem::GuestViewPurse(int64 Owner, int32& Money, TMap<FString, int32>& Bag) const
{
	Money = 0;
	Bag.Reset();
	if (!Authority) return;
	FEICoopSessionAuthority& A = *Authority;
	if (const FPurseAt At = PurseAt(A, PurseKey(Owner)); At.Money && At.Bag) {Money = *At.Money;Bag = *At.Bag;}
	const UWorld* World = A.World.Get();
	for (const TPair<FString, int32>& Q : CampaignQuestItems(A, World ? static_cast<const UObject*>(World) : this)) Bag.Add(Q.Key, Q.Value);
}

void UEICoopSessionSubsystem::DismissGameOverForGuests()
{
	if (!Authority) return;
	for (const auto& Peer : Authority->Peers)
	{
		FEICoopGuestEvent Event;
		Event.Kind = EEICoopGuestEvent::Dismiss;
		if (Peer->Admitted && !Peer->Closing) if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Event);
	}
}

void UEICoopSessionSubsystem::ProjectHostRespawn(const AEIUnit& Unit, UEISaveGame& Snapshot, int32 PartyRow) const
{
	auto* Data = UEIGameDataSubsystem::Get(&Unit);
	if (!Data || !Data->IsOpen() || !Snapshot.Party.IsValidIndex(PartyRow)) return;
	const float Debt = PayRespawnToll(*Data, Unit, Snapshot.Money);
	EICoopSessionCharacter::ProjectFullRespawn(Unit, Debt, Snapshot.Party[PartyRow]);
	if (Snapshot.Units.IsValidIndex(Unit.SpawnIndex) && Snapshot.Units[Unit.SpawnIndex].bPresent)
		EICoopSessionCharacter::ProjectFullRespawn(Unit, Debt, Snapshot.Units[Unit.SpawnIndex]);
}

void UEICoopSessionSubsystem::RespawnHero(AEIPlayGameMode& Mode, AEIUnit& Unit, bool bPlaceBesideSurvivor)
{
	// Session.respawn: the death toll from its owner's purse, whole again next to
	// a living party member.
	if (Mode.IsGameOver() || Unit.IsAlive()) return;
	auto* Data = UEIGameDataSubsystem::Get(&Mode);
	auto* GS = Mode.GetWorld()->GetGameState<AEIPlayGameState>();
	if (!Data || !Data->IsOpen() || !GS) return;
	const int64 Owner = GuestOwnerOf(&Unit);
	FEICoopPurseScope Purse(this, Owner > 0 ? Owner : 0, false);
	Unit.ExperienceDebt += PayRespawnToll(*Data, Unit, GS->Money);
	if (bPlaceBesideSurvivor)
	{
		TArray<AEIUnit*> Others = GuestHeroes();
		for (AEIUnit* U : Mode.Party) Others.Add(U);
		for (AEIUnit* U : Others)
		{
			if (U && U != &Unit && U->IsAlive())
			{
				Unit.SetActorLocation(U->GetActorLocation() + FVector(100.0f, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
				break;
			}
		}
	}
	Unit.Respawn();
	++Authority->Respawned;
}
void UEICoopSessionSubsystem::ShowGameOverToGuests(const FString& TitleKey, const FString& TextKey)
{
	if (!Authority) return;
	// Both a party wipe and a scripted failure end pending campaign respawns.
	Authority->Respawns.Reset();
	Authority->DeferredCheckpointDeaths.Reset();
	for (const auto& Peer : Authority->Peers)
	{
		FEICoopGuestEvent Event;
		Event.Kind = EEICoopGuestEvent::GameOver;
		Event.A = TitleKey;
		Event.B = TextKey;
		Event.bFlag = !AEICampaignViewController::FieldQuickRefusal(false, QuickFacts(Authority->World.Get(), Peer->Owner.value));
		if (Peer->Admitted && !Peer->Closing) if (auto* PC = Peer->Controller.Get()) PC->ClientGuestEvent(Event);
	}
}
void UEICoopSessionSubsystem::GuestTravelOpened(const FString& Edge, const TArray<FEITravelOption>& Options, const TArray<FString>& StartZones)
{
	// Session.leave_zone's "travel": every peer's map; the leader alone picks.
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::Travel;
	Event.A = Edge;
	EICoopGuest::PackTravelOptions(Options, Event);
	Event.Names2 = StartZones;
	// Session.leave_zone's "zone_states": the regions this edge revealed (OpenTravelMap) reach each guest
	// before its map is built from them. Both calls are reliable on one controller, so they arrive in order.
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return;
	if (EIServer::Requested())
	{
		Event.Entity = ++Authority->NextTravelOffer;
		Authority->OpenRoute = Event;
	}
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		SendTravelMap(*Peer, Event);
	}
}
void UEICoopSessionSubsystem::SendTravelMap(FEICoopSessionPeerRef& Peer, FEICoopGuestEvent& Event)
{
	auto* PC = Peer.Controller.Get();
	if (!PC) return;
	const auto* Game = Authority->Gameplay.Get();
	const auto* Delivery = Game ? Game->Peers.Find(Peer.Handle.value) : nullptr;
	if (Event.Entity && (!Delivery || !Delivery->Ready)) return;
	const bool bLeader = Event.Entity && ei::coopguest::leadsCampaign(Peer.Owner.value, CampaignLeader());
	if (Event.Entity && Peer.TravelOffer == Event.Entity && Peer.bTravelLeader == bLeader) return;
	if (Delivery && Delivery->Ready)
		for (int32 Part = 0; Part < 16 && SendGuestVars(Peer); ++Part) {}
	Event.bFlag = bLeader;
	PC->ClientGuestEvent(Event);
	Peer.TravelOffer = Event.Entity;
	Peer.bTravelLeader = bLeader;
}
void UEICoopSessionSubsystem::GuestTravelClosed()
{
	if (Authority) Authority->OpenRoute = {};
	FEICoopGuestEvent Event;
	Event.Kind = EEICoopGuestEvent::TravelClose;
	BroadcastGuests(Event);
}
TOptional<FString> EICoopGuest::DesiredRole(const AEIPlayGameMode& Mode)
{
	auto* Data = UEIGameDataSubsystem::Get(&Mode);
	if (!Data || !Data->IsOpen() || EILmp::Active(&Mode)) return {};
	const bool bAstral = Data->CampaignId() == TEXT("lost_in_astral");
	return ei::coopguest::temporaryParty(bAstral, TCHAR_TO_UTF8(*Mode.CurrentParty)) ? Mode.CurrentParty : FString();
}

void UEICoopSessionSubsystem::SyncGuestRoles(AEIPlayGameMode& Mode)
{
	// CoopGuestRoles.redeploy: when the host's party has changed and stands in the world, each
	// guest's body follows: its role in a temporary party, its own hero and purse afterwards.
	auto& A = *Authority;
	A.RolesParty = Mode.CurrentParty;
	A.bRolesRead = true;
	const auto Desired = EICoopGuest::DesiredRole(Mode);
	if (!Desired.IsSet()) return;
	const FString& Want = Desired.GetValue();
	auto* Data = UEIGameDataSubsystem::Get(&Mode);
	auto& Game = *A.Gameplay;
	bool bChanged = false;
	for (const auto& Peer : A.Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		const int64 Owner = Peer->Owner.value;
		const AEIUnit* Unit = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
		const auto* Existing = A.Guests.Find(Owner);
		if (!Unit || (Existing ? Existing->RoleParty : FString()) == Want) continue;
		// The outgoing role may be parked or merged into the shared purse.
		if (ei::swap::find(A.SwapOffers, Owner))
		{
			SwapCommand(Owner, 1, 0, {}, 0);
			if (ei::swap::find(A.SwapOffers, Owner))
			{
				A.bRolesRead = false;
				continue;
			}
		}
		auto& G = A.Guests.FindOrAdd(Owner);
		FEISavedUnit Now;
		EICoopSessionCharacter::Snapshot(*Unit, Now);
		const bool bFromNormal = G.RoleParty.IsEmpty();
		const FEISavedUnit& Normal = bFromNormal ? Now : G.NormalHero;
		FEISavedUnit Next;
		if (Want.IsEmpty()) Next = Normal;
		else if (const FEISavedUnit* Kept = G.RoleRecords.Find(Want)) Next = *Kept;
		else
		{
			// seed_role: this player's stats and items, fresh stock roles; no host equipment, purse or wounds.
			const ei::coopguest::Role Role = ei::coopguest::seedRole(TCHAR_TO_UTF8(*Want));
			FString Error;
			if (!EICoopSessionCharacter::BuildNew(*Data, UTF8_TO_TCHAR(Role.prototype.c_str()), Now.DisplayName.IsEmpty() ? Now.MobName : Now.DisplayName, Next, Error, true, true))
			{
				UE_LOG(LogTemp, Warning, TEXT("Session guest role has no record: %s, %s"), *Want, *Error);
				A.bRolesRead = false;
				continue;
			}
			// The host's record copies (CopyPartyStats', CopyPartyItems'; CL-507).
			if (Role.copyStats) Mode.CopyRecordStats(Normal, Next);
			if (Role.copyItems) AEIPlayGameMode::CopyRecordItems(Normal, Next);
		}
		if (!ReplaceGuestHero(*Peer, Mode, Owner, Next))
		{
			A.bRolesRead = false;
			continue;
		}
		// Deployment succeeded. Park the outgoing role and commit the purse
		// change together, so a refused return can be retried without a merge.
		if (bFromNormal)
		{
			G.NormalHero = Now;
			G.NormalMoney = G.Money;
			G.NormalBag = G.Bag;
			G.bNormalOwnPurse = G.bOwnPurse;
		}
		else
		{
			G.RoleRecords.Add(G.RoleParty, Now);
			G.RoleMoney.Add(G.RoleParty, G.Money);
			G.RoleBags.Add(G.RoleParty, G.Bag);
		}
		// The bag goes with the party (set_current_party); a class-only guest's findings return once.
		if (Want.IsEmpty())
		{
			if (ei::coopguest::roleFindsGoToHost(!G.bNormalOwnPurse, true))
			{
				if (auto* GS = GuestGS(A))
				{
					GS->Money += G.Money;
					for (const TPair<FString, int32>& Item : G.Bag) GS->Bag.FindOrAdd(Item.Key) += Item.Value;
				}
			}
			// Once: what went to the host's bag is no longer the role's.
			if (!G.bNormalOwnPurse && !G.RoleParty.IsEmpty())
			{
				G.RoleMoney.Add(G.RoleParty, 0);
				G.RoleBags.Remove(G.RoleParty);
			}
			G.bOwnPurse = G.bNormalOwnPurse;
			G.Money = G.NormalMoney;
			G.Bag = G.NormalBag;
		}
		else
		{
			// The role's own bag when it was played before, else its seed's.
			const bool bMove = ei::coopguest::seedRole(TCHAR_TO_UTF8(*Want)).moveBag;
			const int32* KeptMoney = G.RoleMoney.Find(Want);
			const TMap<FString, int32>* KeptBag = G.RoleBags.Find(Want);
			G.bOwnPurse = true;
			G.Money = KeptMoney ? *KeptMoney : bMove ? G.NormalMoney : 0;
			G.Bag = KeptBag ? *KeptBag : bMove ? G.NormalBag : TMap<FString, int32>();
		}
		G.RoleParty = Want;
		if (Want.IsEmpty()) Mode.ResumeWaitingSpells();  // its own hero stands here again
		bChanged = true;
		++A.RoleSwaps;
		PublishGuest(*Peer, true);
	}
	// The host's own party went through the same swap: every entity is current before anyone's baseline.
	if (bChanged)
	{
		SyncGameplayEntities(Mode);
		if (GameplayReady()) RebaselineGameplay();
	}
}
void UEICoopSessionSubsystem::TickGuests(AEIPlayGameMode& Mode)
{
	if (!Authority || !EICoopSessionIdentity::MenuSession() || !GameplayReady()) return;
	auto& A = *Authority;
	const double Now = FPlatformTime::Seconds();
	if (!A.DeferredCheckpointDeaths.IsEmpty())
	{
		const int32 Living = LivingCampaignHeroes(A, Mode);
		if (Living || Now >= A.CheckpointDeathDeadline || !AwaitingCheckpointSurvivor(A))
		{
			const auto Deferred = MoveTemp(A.DeferredCheckpointDeaths);
			for (const auto& Body : Deferred)
			{
				if (Mode.IsGameOver()) break;
				if (AEIUnit* Unit = Body.Get(); Unit && !Unit->IsAlive())
					ResolveCampaignDeath(A, Mode, *Unit, Living, Now);
			}
		}
	}
	// CoopGuestRoles.ensure at a deployment and a late join, redeploy after the host's swap.
	if (!Mode.bPartySwapped)
	{
		bool bRoleDue = !A.bRolesRead || A.RolesParty != Mode.CurrentParty;
		if (const auto Role = EICoopGuest::DesiredRole(Mode); Role.IsSet())
			for (const auto& Peer : A.Peers)
			{
				if (!Peer->Admitted || Peer->Closing || !A.Gameplay->OwnerEntity.Contains(Peer->Owner.value)) continue;
				const auto* Guest = A.Guests.Find(Peer->Owner.value);
				if ((Guest ? Guest->RoleParty : FString()) != Role.GetValue()) {bRoleDue = true;break;}
			}
		if (bRoleDue) SyncGuestRoles(Mode);
	}
	// Session.respawn's timer (Revive off).
	for (int32 I = A.Respawns.Num() - 1; I >= 0; --I)
	{
		if (Now < A.Respawns[I].Value) continue;
		AEIUnit* U = A.Respawns[I].Key.Get();
		A.Respawns.RemoveAt(I);
		if (U) RespawnHero(Mode, *U);
	}
	ReturnFallenGuests(Now);
	if (Now < A.NextGuestTick) return;
	A.NextGuestTick = Now + 0.25;
	auto& Game = *A.Gameplay;
	if (A.ZoneNow != Mode.CurrentZone) {CancelSwaps();GuestZoneEntered(Mode);}
	TickStatus(Mode);
	for (const auto& Peer : A.Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		auto* PC = Peer->Controller.Get();
		auto* Connection = PC ? PC->GetNetConnection() : nullptr;
		if (!Connection || !Connection->IsNetReady()) continue;
		// A guest's views come from the context its party is in (AUD-039769e).
		const auto Context = EICoopOwnerContext(A, Peer->Owner.value);
		const auto* Delivery = Context ? Context->Peers.Find(Peer->Handle.value) : nullptr;
		if (!Delivery || !Delivery->Ready) continue;
		PublishGuest(*Peer, false);
		SendGuestVars(*Peer);
		// A new player may have joined or become leader with the map open.
		if (A.OpenRoute.Entity && Context == A.Gameplay) SendTravelMap(*Peer, A.OpenRoute);
	}
	CheckAloneExits(Mode);
	if (!GameplayReady()) return;
	// Each held zone's exits, for the parties in it (LmpTravel.check_exits per context, AUD-039769e).
	TArray<TSharedPtr<FEICoopSessionGameplayState>> HeldContexts;
	A.HeldGameplay.GenerateValueArray(HeldContexts);
	for (const auto& Context : HeldContexts)
		if (Context && Context->Ready && !Context->Failed)
			if (AEIPlayGameMode* HeldMode = Context->Mode.Get())
			{
				FEICoopGameplayScope Scope(A, Context);
				CheckLmpExits(*HeldMode);
			}
	CreditGuests(Mode);
}
void UEICoopSessionSubsystem::GuestLeaveExit(AEIPlayGameMode& Mode, int64 Owner, AEIUnit& Hero, int32 Exit)
{
	const auto* Day = UEIDaylightSubsystem::Get(&Mode);
	if (!Day || Exit < 0 || Exit >= int32(Day->Zone.exits.size())) return;
	const FString Who = OwnerLabelOf(Owner);
	// PAR-102335a: every departure line goes to every seat (NoticeAll), the traveller's copy after its next baseline,
	// as the campaign base trip's always did; the LMP lines were the host's alone.
	const auto Announce = [this, &Who, Owner](const TCHAR* Line) { NoticeAll(EIText::Keyed(Line, Who), Owner); };
	// GitHub #314 stage 2 (owner, Q-86/Q-93): outside LMP a guest goes alone to the allod's base and comes back, the
	// host staying. To the base by an open exit its hero stands in (the host's PartyExit); back by any exit of the
	// base, whatever its story lock says (never stranded), to the entrance of the host's zone it left by.
	if (!EILmp::Active(&Mode))
	{
		const ei::daylight::ZoneExit& E = Day->Zone.exits[size_t(Exit)];
		const auto Trip = SoloTripAt(Mode, Owner, &Hero, UTF8_TO_TCHAR(E.to.c_str()), EILmp::ExitOpen(&Mode, Day->Zone, Exit));
		if (Trip != ei::coopguest::SoloTrip::None)
		{
			const bool bToBase = Trip == ei::coopguest::SoloTrip::ToBase;
			if (bToBase && EILmp::PartyExit(&Mode, Day->Zone, {&Hero}) != Exit) return;
			auto& G = Authority->Guests.FindOrAdd(Owner);
			const auto* WorldMode = Authority->World.IsValid() ? Cast<AEIPlayGameMode>(Authority->World->GetAuthGameMode()) : nullptr;
			const FString To = bToBase ? FString(UTF8_TO_TCHAR(E.to.c_str())) : WorldMode ? WorldMode->CurrentZone : FString();
			if (!DepartIndependent(Mode, Owner, Hero, To, bToBase ? E.toExit : FMath::Max(1, G.SoloTripEntrance))) return;
			if (bToBase) G.SoloTripEntrance = Exit + 1;
			Announce(bToBase ? TEXT("%s goes back to the base.") : TEXT("%s comes back to the party."));
			++Authority->LmpExitsTaken;
			return;
		}
	}
	// Session "leave_exit": the host's own rule (EILmp::LeaveExitAllowed, CL-316/CL-391), an open exit its living party
	// still occupies; a fallen party may finish the confirmation it received before death.
	const auto Party = EILmp::ExitParty(Mode, Owner, &Hero);
	if (!EILmp::LeaveExitAllowed(Mode, Day->Zone, Exit, Owner, Party)) return;
	const ei::daylight::ZoneExit& E = Day->Zone.exits[size_t(Exit)];
	// A party in a held zone moves on its own, back into the base with the host (AUD-039769e); it never
	// starts the session's travel, which is the session's world's.
	if (!Authority->Gameplay->HeldZone.IsEmpty())
	{
		auto* Lmp = UEILmpSubsystem::Get(&Mode);
		const FString To = Lmp ? Lmp->Route(UTF8_TO_TCHAR(E.to.c_str())) : FString();
		if (!Lmp || !DepartIndependent(Mode, Owner, Hero, To, E.toExit)) return;
		const bool bBase = To.Equals(UTF8_TO_TCHAR(Lmp->Cycle.base.c_str()), ESearchCase::IgnoreCase);
		Announce(bBase ? TEXT("%s goes back to the base.") : TEXT("%s goes to the quest."));
		++Authority->LmpExitsTaken;
		return;
	}
	// From the quest to the base the guest goes to a base of its own; the others play on.
	if (auto* Lmp = UEILmpSubsystem::Get(&Mode); Lmp && Lmp->GuestReturnsToBase(Mode, UTF8_TO_TCHAR(E.to.c_str())))
	{
		if (!Lmp->GuestDeparts(Mode, Owner, Hero)) return;
		Announce(TEXT("%s goes back to the base."));
		++Authority->LmpExitsTaken;
		return;
	}
	// From the base into the quest the guest's party goes alone; the host and the others stay (AUD-039769e).
	if (auto* Lmp = UEILmpSubsystem::Get(&Mode); Lmp && Lmp->GuestGoesAlone(Mode, UTF8_TO_TCHAR(E.to.c_str())))
	{
		if (!DepartIndependent(Mode, Owner, Hero, Lmp->Route(UTF8_TO_TCHAR(E.to.c_str())), E.toExit)) return;
		Announce(TEXT("%s goes to the quest."));
		++Authority->LmpExitsTaken;
		return;
	}
	// The whole session goes along: the host's own leave (CL-391).
	++Authority->LmpExitsTaken;
	EILmp::LeaveWithEveryone(Mode, Day->Zone, Exit, Owner);
}
void UEICoopSessionSubsystem::ArmGuestExit(int64 Owner, const ei::coop::Command& Command)
{
	// Session._dispatch_cmd calls _arm_exit only for an accepted move. Camera,
	// steering renewals and refused/replayed input must not mutate this state.
	if(Command.action!=ei::coop::Action::Move)return;
	auto* Mode = Authority->Gameplay->Mode.Get();
	const auto* Day = Mode ? UEIDaylightSubsystem::Get(Mode) : nullptr;
	const auto* Script = Mode ? UEIScriptSubsystem::Get(Mode) : nullptr;
	if (!Day || !Script) return;
	const int32 Exit = ei::controls::exitAt(Day->Zone, float(Command.x), float(Command.y));
	// Outside LMP a guest's own exit is only its trip to the base and back (GitHub #314 stage 2); the party's exits
	// are the host's.
	const auto& Game = *Authority->Gameplay;
	const AEIUnit* Hero = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
	const bool bLeads = GuestLeadsExit(*Mode, Day->Zone, Owner, Hero, Exit);
	if (!EILmp::Active(Mode) && !bLeads) return;
	const bool bOpen = bLeads && (EIOptions::Get("auto_exit")==1 || Command.aim==Exit);
	ei::lmp::armExit(Authority->Guests.FindOrAdd(Owner).LmpExit, Exit, bOpen, true);
}
// GH-314: only the primary hero takes the private campaign trip. Its companions stay in the
// host's world. At the frozen base the return is offered even through a story-locked gate.
static int32 PersonalExit(const UEICoopSessionSubsystem& Session, const AEIPlayGameMode& Mode,
	const ei::daylight::Zone& Zone, int64 Owner, const AEIUnit* Hero)
{
	if (!Hero || !Hero->IsAlive()) return -1;
	const FVector At = Hero->GetActorLocation();
	const int32 N = ei::controls::exitAt(Zone, float(At.X / 100.), float(-At.Y / 100.));
	return Session.GuestLeadsExit(Mode, Zone, Owner, Hero, N) ? N : -1;
}

void UEICoopSessionSubsystem::CheckLmpExits(AEIPlayGameMode& Mode)
{
	// Held worlds run this same check. A campaign visit brings only its hero. In LMP all living
	// heroes the player commands must reach the same open gate before asking.
	const bool bLmp = EILmp::Active(&Mode);
	const auto* Day = UEIDaylightSubsystem::Get(&Mode);
	const auto* Script = UEIScriptSubsystem::Get(&Mode);
	const auto* Talk = UEIBriefingSubsystem::Get(&Mode);
	if (!Day || !Script || Day->Zone.exits.empty() || Mode.HasPendingTravel()) return;
	const ei::daylight::Zone& Zone = Day->Zone;
	const bool bAuto = EIOptions::Get("auto_exit") == 1;
	const bool bBusy = Talk && Talk->IsActive();
	auto& Game = *Authority->Gameplay;
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		const int64 Owner = Peer->Owner.value;
		// Only the parties in this context's zone use its exits.
		if (EICoopOwnerContext(*Authority, Owner) != Authority->Gameplay) continue;
		AEIUnit* Unit = Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get();
		const int32 Exit = bLmp && Unit
			? EILmp::PartyExit(&Mode, Zone, EILmp::ExitParty(Mode, Owner, Unit))
			: PersonalExit(*this, Mode, Zone, Owner, Unit);
		if (StepGuestExit(Mode, Owner, Unit, Exit, bAuto, bBusy)) return;
	}
}
bool UEICoopSessionSubsystem::StepGuestExit(AEIPlayGameMode& Mode, int64 Owner, AEIUnit* Unit, int32 Exit, bool bAuto, bool bBusy)
{
	// LmpTravel.check_exits for one player. Stop iterating after a departure changes the context.
	const auto* Day = UEIDaylightSubsystem::Get(&Mode);
	if (!Day) return false;
	const ei::daylight::Zone& Zone = Day->Zone;
	auto& G = Authority->Guests.FindOrAdd(Owner);
	// LmpTravel.check_exits' `automatic`, the host's own rule: the option, or in a village a hero the player steers.
	switch (ei::lmp::exitStep(G.LmpExit, Exit, ei::lmp::exitAutomatic(bAuto, Zone.type == "brief",
		EICoopCommand::WalkingToExit(Unit, Exit)), Zone.type == "brief", bBusy))
	{
	case ei::lmp::ExitStep::Leave:
		if (Unit) GuestLeaveExit(Mode, Owner, *Unit, Exit);
		return true;
	case ei::lmp::ExitStep::Box:
	{
		FEICoopGuestEvent Event;
		Event.Kind = EEICoopGuestEvent::LeaveBox;
		Event.Number = Exit;
		// GitHub #314 stage 2 (owner Q-97): before a guest leaves for the base alone, that its companions stay.
		if (Exit >= 0 && Exit < int32(Zone.exits.size()))
			Event.A = SoloTripNote(Mode, Owner, Unit, UTF8_TO_TCHAR(Zone.exits[size_t(Exit)].to.c_str()), EILmp::ExitOpen(&Mode, Zone, Exit));
		BroadcastGuests(Event, Owner);
		break;
	}
	default: break;
	}
	return false;
}
void UEICoopSessionSubsystem::CheckAloneExits(AEIPlayGameMode& Mode)
{
	if (EILmp::Active(&Mode))
	{
		CheckLmpExits(Mode);
		return;
	}
	// Session._alone_exit_check: a guest standing in an open exit without the
	// host's party hears "string no_way" once per stay; the host's party decides.
	const auto* Day = UEIDaylightSubsystem::Get(&Mode);
	const auto* Script = UEIScriptSubsystem::Get(&Mode);
	auto* Data = UEIGameDataSubsystem::Get(&Mode);
	if (!Day || !Script || !Data || !Data->IsOpen() || Day->Zone.exits.empty() || Mode.HasPendingTravel()
		|| (Mode.TravelMap && Mode.TravelMap->IsOpen()) || (Day->Zone.type == "brief" && !CampaignLeader())) return;
	const ei::daylight::Zone& Zone = Day->Zone;
	const auto& Game = *Authority->Gameplay;
	const auto HeroOf = [&Game](int64 Owner) { return Game.Entities.FindRef(Game.OwnerEntity.FindRef(Owner)).Get(); };
	const auto PartyGate = [&](int64 Owner)
	{
		return EILmp::PartyExit(&Mode, Zone, EILmp::ExitParty(Mode, Owner, HeroOf(Owner)));
	};
	const int64 Leader = CampaignLeader();
	const int32 LeaderGate = PartyGate(Leader);
	const bool bAuto = EIOptions::Get("auto_exit") == 1;
	const auto* Talk = UEIBriefingSubsystem::Get(&Mode);
	const bool bBusy = Talk && Talk->IsActive();
	for (const auto& Peer : Authority->Peers)
	{
		if (!Peer->Admitted || Peer->Closing) continue;
		const int64 Owner = Peer->Owner.value;
		if (EICoopOwnerContext(*Authority, Owner) != Authority->Gameplay) continue;
		AEIUnit* Unit = HeroOf(Owner);
		const bool bLeader = ei::coopguest::leadsCampaign(Owner, Leader);
		const int32 Exit = bLeader ? LeaderGate : PersonalExit(*this, Mode, Zone, Owner, Unit);
		if (StepGuestExit(Mode, Owner, Unit, Exit, bAuto, bBusy)) return;
		// Everyone who commands a party has the same occupancy rule. A private trip never
		// produces the blocked-party line and ends the previous stay.
		const int32 Waiting = Exit >= 0 || bLeader ? -1 : PartyGate(Owner);
		auto& G = Authority->Guests.FindOrAdd(Owner);
		if (ei::coopguest::aloneExit(Waiting, LeaderGate, G.ToldExit) >= 0)
			NoticeBlockedExit(Owner);
	}
}
void UEICoopSessionSubsystem::GuestZoneEntered(AEIPlayGameMode& Mode)
{
	// LmpTravel: a new deployment asks the "entered inside an exit" question anew.
	for (auto& Pair : Authority->Guests) Pair.Value.LmpExit = ei::lmp::PlayerExit();
	// CoopProgress.zone_entered, without party contexts: a zone counts for a guest
	// when its own game reached it or it walked here with a clean shared history.
	auto& A = *Authority;
	const FString Zone = Mode.CurrentZone.ToLower();
	const bool bFirst = A.ZoneNow.IsEmpty();
	const bool bLoading = A.bGuestLoad;
	A.bGuestLoad = false;
	// credits.zones: the zone left, as it was stored on leaving.
	const FString Left = A.ZoneNow.ToLower();
	const auto* Campaign = UEICampaignSubsystem::Get(&Mode);
	const TArray<uint8>* LeftBytes = Campaign && !Left.IsEmpty() && Left != Zone ? Campaign->ZoneBytes(Left) : nullptr;
	A.ZoneNow = Mode.CurrentZone;
	A.LastQuestItems = CampaignQuestItems(A, &Mode);
	A.LastSideQuests = Campaign ? Campaign->SideQuests : TMap<FString, FString>();
	const auto* Script = UEIScriptSubsystem::Get(&Mode);
	A.LastHostVars.Reset();
	if (Script) for (const auto& V : Script->VarList()) A.LastHostVars.Add(UTF8_TO_TCHAR(V.first.c_str()), V.second);
	for (auto& Pair : A.Guests)
	{
		auto& G = Pair.Value;
		if (!G.bOwnPurse) continue;
		if (LeftBytes && ei::coopguest::creditZoneState(bFirst, bLoading, G.Joiner.inSync, G.Joiner.clean, G.Joiner.present))
			G.CreditedZoneStates.Add(Left, *LeftBytes);
		const bool bWas = G.Joiner.inSync && !bFirst && !bLoading;
		const bool bShared = bWas && G.Joiner.clean && G.Joiner.present;
		const FString ZoneVar = TEXT("z.") + Zone;
		const float* Reached = G.Vars.Find(ZoneVar);
		G.Joiner.inSync = G.Joiner.active && (ei::coopguest::reachedZone(G.Visited.Contains(Zone), Reached ? *Reached : 0.0f) || bShared);
		G.Joiner.present = G.Joiner.active;
		G.Joiner.clean = G.Joiner.inSync && StoryMatches(G);
		if (G.Joiner.inSync && !G.Visited.Contains(Zone))
		{
			G.Visited.Add(Zone);
			G.CreditedZones.Add(Zone);
		}
	}
	A.NextProgress = 0;
}
bool UEICoopSessionSubsystem::JoinRunningWorld(FEICoopSessionAuthority::FGuest& G, const FEICoopGuestBring& Sent)
{
	// CoopProgress.on_hello, a join while the host's world runs (the zone was already entered, so
	// zone_entered does not weigh this joiner here): it shares the story from here only when it is a
	// pristine new hero at the untouched opening (_admit_new_origin) or its own save stands at this exact
	// checkpoint (_matches_checkpoint); else it is in step only where its own game reached this zone.
	auto& A = *Authority;
	if (A.ZoneNow.IsEmpty()) return false;
	const FString Zone = A.ZoneNow.ToLower();
	auto* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	const auto* Campaign = GetGameInstance()->GetSubsystem<UEICampaignSubsystem>();
	const auto* Script = UEIScriptSubsystem::Get(this);
	ei::coopguest::OriginHost Host;
	Host.loading = A.bGuestLoad;
	Host.originalCampaign = Campaign && Campaign->CampaignId() == TEXT("cursed_lands");
	Host.zone = TCHAR_TO_UTF8(*Zone);
	if (Campaign)
	{
		for (const FString& Z : Campaign->StoredZoneIds()) Host.zones.push_back(TCHAR_TO_UTF8(*Z.ToLower()));
		Host.sideQuests = Campaign->SideQuests.Num() > 0;
	}
	Host.questItems = CampaignQuestItems(A, this).Num() > 0;
	if (Mode)
	{
		for (const AEIUnit* U : Mode->Party)
		{
			if (!U) continue;
			if (U->MercNumber >= 0 || U->bPet) Host.followers = true;
			else {++Host.leadHeroes;Host.leadPrototype = TCHAR_TO_UTF8(*U->Prototype);}
		}
		Host.followers = Host.followers || Mode->WaitingMercs.Num() > 0 || Mode->WaitingPets.Num() > 0;
	}
	if (Script) Host.vars = Script->VarList();
	// _pristine_new_origin: the menu's New hero with nothing of its own (the hero itself is the host's build).
	bool bPristine = Sent.bNew && Sent.Vars.IsEmpty() && Sent.SideQuests.IsEmpty() && Sent.Bag.IsEmpty() && Sent.Money == 0
		&& Sent.Zone.ToLower() == TEXT("gz1g");
	for (const FString& V : Sent.Visited) bPristine = bPristine && V.ToLower() == TEXT("gz1g");
	std::vector<std::pair<std::string, float>> Opening;
	bool bMatching = ei::coopguest::admitNewOrigin(bPristine, Host, Opening);
	{
		FString Vars, Zones;
		for (const auto& V : Host.vars) if (!ei::coopguest::excludedVar(V.first)) Vars += FString::Printf(TEXT("%s=%g;"), UTF8_TO_TCHAR(V.first.c_str()), V.second);
		for (const auto& Z : Host.zones) Zones += UTF8_TO_TCHAR(Z.c_str()) + FString(TEXT(";"));
		A.LastJoinWeighed = FString::Printf(TEXT("pristine=%d new=%d vars=%d sides=%d bag=%d money=%d zone=%s | host loading=%d original=%d zone=%s zones=%s sides=%d items=%d followers=%d lead=%d %s vars=%s"),
			bPristine, Sent.bNew, Sent.Vars.Num(), Sent.SideQuests.Num(), Sent.Bag.Num(), Sent.Money, *Sent.Zone,
			Host.loading, Host.originalCampaign, *Zone, *Zones, Host.sideQuests, Host.questItems, Host.followers, Host.leadHeroes,
			UTF8_TO_TCHAR(Host.leadPrototype.c_str()), *Vars);
	}
	if (bMatching)
	{
		// The opening's own variables are credited to it (_credit), as if it had played them.
		for (const auto& V : Opening)
		{
			const FString Key = UTF8_TO_TCHAR(V.first.c_str());
			G.Vars.Add(Key, V.second);
			G.Credits.Add(Key, V.second);
		}
	}
	else bMatching = !A.bGuestLoad && Sent.Zone.ToLower() == Zone && StoryMatches(G);
	G.Joiner.present = bMatching;
	G.Joiner.clean = bMatching;
	const float* Reached = G.Vars.Find(TEXT("z.") + Zone);
	G.Joiner.inSync = bMatching || ei::coopguest::reachedZone(G.Visited.Contains(Zone), Reached ? *Reached : 0.0f);
	if (bMatching) ++A.GuestsAdmittedShared;
	return bMatching;
}
bool UEICoopSessionSubsystem::StoryMatches(const FEICoopSessionAuthority::FGuest& G) const
{
	// CoopProgress._story_matches for the variables: the joiner stands at the host's exact point.
	for (const auto& Pair : Authority->LastHostVars)
	{
		if (ei::coopguest::excludedVar(TCHAR_TO_UTF8(*Pair.Key))) continue;
		const float* Mine = G.Vars.Find(Pair.Key);
		if (!ei::coopguest::sameFloat(Mine ? *Mine : 0.0f, Pair.Value)) return false;
	}
	for (const auto& Pair : G.Vars)
	{
		if (ei::coopguest::excludedVar(TCHAR_TO_UTF8(*Pair.Key))) continue;
		const float* Host = Authority->LastHostVars.Find(Pair.Key);
		if (!ei::coopguest::sameFloat(Host ? *Host : 0.0f, Pair.Value)) return false;
	}
	// _story_matches: the side quests and the campaign's quest items as well.
	const auto* Campaign = GetGameInstance()->GetSubsystem<UEICampaignSubsystem>();
	const TMap<FString, FString> NoSides;
	const TMap<FString, FString>& Sides = Campaign ? Campaign->SideQuests : NoSides;
	if (Sides.Num() != G.SideQuests.Num()) return false;
	for (const auto& S : Sides)
		if (G.SideQuests.FindRef(S.Key) != S.Value) return false;
	const TMap<FString, int32> Quest = CampaignQuestItems(*Authority, this);
	if (Quest.Num() != G.QuestItems.Num()) return false;
	for (const auto& Q : Quest)
		if (!G.QuestItems.Contains(Q.Key)) return false;
	return true;
}
void UEICoopSessionSubsystem::CreditGuests(AEIPlayGameMode& Mode)
{
	// CampaignState.watch -> _credit_var, as the differences of a quarter second:
	// a variable changing twice inside one is credited with its final value.
	auto& A = *Authority;
	const auto* Script = UEIScriptSubsystem::Get(&Mode);
	if (!Script) return;
	bool bAnyone = false;
	for (const auto& Pair : A.Guests) bAnyone = bAnyone || Pair.Value.bOwnPurse;
	if (!bAnyone) return;
	for (const auto& V : Script->VarList())
	{
		const FString Key = UTF8_TO_TCHAR(V.first.c_str());
		const float* Was = A.LastHostVars.Find(Key);
		const float Old = Was ? *Was : 0.0f;
		if (ei::coopguest::sameFloat(Old, V.second)) continue;
		A.LastHostVars.Add(Key, V.second);
		for (auto& Pair : A.Guests)
		{
			auto& G = Pair.Value;
			if (!G.bOwnPurse || !G.Joiner.active) continue;
			const float* Mine = G.Vars.Find(Key);
			float QuestMine = 0.0f, HostQuest = 0.0f;
			FString QuestKey;
			bool bReached = false;
			TArray<FString> Parts;
			Key.ParseIntoArray(Parts, TEXT("."), false);
			if (Parts.Num() >= 3 && Parts[0] == TEXT("q"))
			{
				QuestKey = FString::Printf(TEXT("q.%s.%s"), *Parts[1], *Parts[2]);
				const float* Q = G.Vars.Find(QuestKey);
				QuestMine = Q ? *Q : 0.0f;
				HostQuest = Script->Var(TCHAR_TO_UTF8(*QuestKey));
				const float* Z = G.Vars.Find(TEXT("z.") + Parts[1]);
				bReached = ei::coopguest::reachedZone(G.Visited.Contains(Parts[1]), Z ? *Z : 0.0f);
			}
			switch (ei::coopguest::creditVar(V.first, Old, V.second, Mine ? *Mine : 0.0f, QuestMine, G.Joiner, bReached, HostQuest))
			{
			case ei::coopguest::Credit::GiveWithQuest:
				// coop_progress.gd _credit_var: the host had the objective's quest already; the joiner gets it too (PAR-48a629c).
				G.Vars.Add(QuestKey, HostQuest);
				G.Credits.Add(QuestKey, HostQuest);
				[[fallthrough]];
			case ei::coopguest::Credit::Give:
				G.Vars.Add(Key, V.second);
				G.Credits.Add(Key, V.second);
				break;
			case ei::coopguest::Credit::Dirty:
				G.Joiner.clean = false;
				break;
			default:
				break;
			}
		}
	}
	// CoopProgress._settle: the campaign's quest items gained or used up while a player shares the story.
	const TMap<FString, int32> QuestNow = CampaignQuestItems(A, &Mode);
	TSet<FString> QuestNames;
	for (const auto& Q : QuestNow) QuestNames.Add(Q.Key);
	for (const auto& Q : A.LastQuestItems) QuestNames.Add(Q.Key);
	for (const FString& N : QuestNames)
	{
		const int32 Count = QuestNow.FindRef(N);
		const bool bHad = A.LastQuestItems.FindRef(N) > 0, bHas = Count > 0;
		for (auto& Pair : A.Guests)
		{
			auto& G = Pair.Value;
			if (!G.bOwnPurse || !ei::coopguest::creditQuestItem(G.Joiner, G.QuestItems.FindRef(N) > 0, bHad, bHas)) continue;
			if (bHas) G.QuestItems.Add(N, Count);
			else G.QuestItems.Remove(N);
			G.CreditedQuestItems.Add(N, Count);
		}
	}
	A.LastQuestItems = QuestNow;
	// The side quests' changes the same way (a diverged copy is no longer clean).
	if (const auto* Campaign = UEICampaignSubsystem::Get(&Mode))
	{
		TSet<FString> Ids;
		for (const auto& S : Campaign->SideQuests) Ids.Add(S.Key);
		for (const auto& S : A.LastSideQuests) Ids.Add(S.Key);
		for (const FString& Id : Ids)
		{
			const FString Was = A.LastSideQuests.FindRef(Id), NowState = Campaign->SideQuests.FindRef(Id);
			for (auto& Pair : A.Guests)
			{
				auto& G = Pair.Value;
				if (!G.bOwnPurse || !G.Joiner.active) continue;
				switch (ei::coopguest::creditSideQuest(G.Joiner.inSync, TCHAR_TO_UTF8(*G.SideQuests.FindRef(Id)), TCHAR_TO_UTF8(*Was), TCHAR_TO_UTF8(*NowState)))
				{
				case ei::coopguest::SideCredit::Give:
					if (NowState.IsEmpty()) G.SideQuests.Remove(Id);
					else G.SideQuests.Add(Id, NowState);
					G.CreditedSideQuests.Add(Id, NowState);
					break;
				case ei::coopguest::SideCredit::Dirty:
					G.Joiner.clean = false;
					break;
				default:
					break;
				}
			}
		}
		A.LastSideQuests = Campaign->SideQuests;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now < A.NextProgress) return;
	A.NextProgress = Now + 15.0;  // CoopProgress.SEND_EVERY
	for (const auto& Peer : A.Peers) SendGuestProgress(*Peer);
}
void UEICoopSessionSubsystem::SendGuestProgress(FEICoopSessionAuthority::FPeer& Peer,bool bForce)
{
	// CoopProgress.package, sent when it changed: the hero, its purse and the credits.
	auto* PC = Peer.Controller.Get();
	auto* Data = UEIGameDataSubsystem::Get(this);
	if (!PC || PC->bDurableDeparting || !Peer.Admitted || Peer.Closing || (!GameplayReady() && !SourceTravelActive()) || !Data || !Data->IsOpen()) return;
	auto& A = *Authority;
	auto* G = A.Guests.Find(Peer.Owner.value);
	const UObject* LmpContext = A.Gameplay && A.Gameplay->Mode.IsValid() ? static_cast<const UObject*>(A.Gameplay->Mode.Get()) : this;
	const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(LmpContext);
	if (!G || !TakesProgressPackages(*G, Lmp && Lmp->Active())) return;
	FPersonalRecord Own = PersonalRecord(A, Peer.Owner.value, *G);
	if (!Own.Unit) return;
	FEICoopGuestProgress P;
	P.CampaignId = Data->CampaignId();
	P.HostName = OwnerLabelOf(0);
	P.Tally = G->Tally;
	P.Hero = MoveTemp(Own.Hero);
	P.Hero.Location = FVector::ZeroVector;
	EISavedEffects::Drop(P.Hero);
	P.Hero.HP = FMath::RoundToFloat(P.Hero.HP);
	P.Hero.Mana = FMath::RoundToFloat(P.Hero.Mana);
	P.Money = Own.Money;
	P.Bag = MoveTemp(Own.Bag);
	P.Vars = G->Credits;
	P.Visited = G->CreditedZones.Array();
	for (const auto& Z : G->CreditedZoneStates)
	{
		FEISavedZone& Row = P.Zones.AddDefaulted_GetRef();
		Row.Id = Z.Key;
		Row.Bytes = Z.Value;
	}
	P.QuestItems = G->CreditedQuestItems;
	P.SideQuests = G->CreditedSideQuests;
	// package complete_checkpoint: this player shares the host's story here (in step, clean, present).
	P.bCompleteCheckpoint = G->Joiner.inSync && G->Joiner.clean && G->Joiner.present && !A.ZoneNow.IsEmpty();
	P.bReplaceCheckpoint = P.bCompleteCheckpoint && G->bReplaceCheckpoint;
	TArray<uint8> Bytes = EICoopGuest::Pack(P);
	const uint32 Crc = FCrc::MemCrc32(Bytes.GetData(), Bytes.Num());
	if (!bForce && Crc == G->LastPackage) return;
	G->LastPackage = Crc;
	if (P.bCompleteCheckpoint)
	{
		// e.checkpoint_host / checkpoint_world: the host's story and world this package stands for.
		G->CheckpointHost = EICoopGuest::Signature(HostStory(A, this));
		G->CheckpointWorld = HostWorldSignature(this);
	}
	P.Sequence = ++G->Sequence;
    if(PC->ProgressOutEpoch!=WorldEpoch()){PC->ProgressSavedSequence=0;PC->ProgressFailedSequence=0;}
    PC->ProgressOutEpoch=WorldEpoch();PC->ProgressOutSequence=P.Sequence;
	const TArray<uint8> Out = EICoopGuest::Pack(P);
	Authority->ProgressBytesMax = FMath::Max(Authority->ProgressBytesMax, Out.Num());
	// -EICoopProgressPart=<bytes>: tests may only lower the part size (1 KB at least), to send a small package in parts.
	int32 PartBytes = EICoopDb::PartBytes;
	if (FParse::Value(FCommandLine::Get(), TEXT("EICoopProgressPart="), PartBytes)) PartBytes = FMath::Clamp(PartBytes, 1024, EICoopDb::PartBytes);
	{
		// Zone states make it large: CoopDb-sized parts, a few a tick (a newer package replaces it).
		PC->ProgressOut.Reset();
		for (int32 At = 0; At < Out.Num(); At += PartBytes)
			PC->ProgressOut.Emplace(Out.GetData() + At, FMath::Min(PartBytes, Out.Num() - At));
		PC->ProgressOutNext = 0;
	}
	++A.PackagesSent;
}
void UEICoopSessionSubsystem::SendProgressParts(AEICoopSessionPlayerController* PC)
{
	if (!PC) return;
	if (PC->ProgressOutNext < PC->ProgressOut.Num() && PC->QueueGuestProgressPart(PC->ProgressOutNext, PC->ProgressOut.Num(), PC->ProgressOut[PC->ProgressOutNext]))
	{
		++PC->ProgressOutNext;
		if (Authority) ++Authority->ProgressParts;
	}
    if (PC->ProgressOutNext >= PC->ProgressOut.Num() && PC->BulkAccepted()) {PC->ProgressOut.Reset();PC->ProgressOutNext = 0;}
}
void UEICoopSessionSubsystem::CheckpointFields(FJsonObject& Out, const FString& Prefix) const
{
	if (!Authority) return;
	Out.SetNumberField(Prefix + TEXT("guests_resumed"), Authority->GuestsResumed);
	Out.SetNumberField(Prefix + TEXT("guests_rebased"), Authority->GuestsRebased);
	Out.SetNumberField(Prefix + TEXT("guests_restored"), Authority->GuestsRestored);
	Out.SetNumberField(Prefix + TEXT("progress_parts"), Authority->ProgressParts);
	Out.SetNumberField(Prefix + TEXT("progress_bytes_max"), Authority->ProgressBytesMax);
	Out.SetNumberField(Prefix + TEXT("saved_waiting"), Authority->SavedGuests.Num());
	// The first own-purse guest's joiner state (CoopProgress joiner: in_sync, clean, present) and credits.
	Out.SetStringField(Prefix + TEXT("zone_now"), Authority->ZoneNow);
	Out.SetNumberField(Prefix + TEXT("guests_admitted_shared"), Authority->GuestsAdmittedShared);
	Out.SetNumberField(Prefix + TEXT("guests_shared_resumes"), Authority->GuestsSharedResumes);
	Out.SetStringField(Prefix + TEXT("join_weighed"), Authority->LastJoinWeighed);
	Out.SetStringField(Prefix + TEXT("resume_weighed"), Authority->LastResumeWeighed);
	for (const auto& Pair : Authority->Guests)
	{
		const auto& G = Pair.Value;
		if (!G.bOwnPurse) continue;
		Out.SetBoolField(Prefix + TEXT("joiner_in_sync"), G.Joiner.inSync);
		Out.SetBoolField(Prefix + TEXT("joiner_clean"), G.Joiner.clean);
		Out.SetBoolField(Prefix + TEXT("joiner_present"), G.Joiner.present);
		Out.SetNumberField(Prefix + TEXT("credited_zone_states"), G.CreditedZoneStates.Num());
		Out.SetNumberField(Prefix + TEXT("credited_zones"), G.CreditedZones.Num());
		break;
	}
}
void UEICoopSessionSubsystem::SaveGuestCheckpoints(UEISaveGame& Save) const
{
	// CoopProgress.before_save: every guest with its own entry, and those of the save not back yet.
	Save.CoopGuests.Reset();
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return;
	auto& A = *Authority;
	for (const auto& Pair : A.Guests)
	{
		const int64 Owner = Pair.Key;
		const auto& G = Pair.Value;
		const bool bOwn = G.RoleParty.IsEmpty() ? G.bOwnPurse : G.bNormalOwnPurse;
		FPersonalRecord Own = PersonalRecord(A, Owner, G);
		const FEISavedUnit* Carried = A.CarriedHeroes.Find(Owner);
		// CL-234: a class hero on the campaign purse is the player's own as well (CampaignState.heroes keeps
		// every player's); its row holds the hero and the units it commands.
		const bool bClassHero = !bOwn && (Own.bHero || Carried);
		if ((!bOwn && !bClassHero) || GuestKey(G.Name).IsEmpty()) continue;
		FEISavedCoopGuest& Row = Save.CoopGuests.AddDefaulted_GetRef();
		Row.Key = GuestKey(G.Name);
		Row.Name = G.Name;
		Row.Tally = G.Tally;
		Row.Sequence = G.Sequence;
		Row.GodMode = G.GodMode;
		// Shared-purse guests also command temporary escorts, companions and pets of their own.
		for (const auto& C : A.ScriptControlOwners) if (C.Value == Owner) Row.ScriptControls.Add(C.Key);
		for (const auto& M : A.MercOwners) if (M.Value == Owner) Row.Mercs.Add(M.Key);
		for (const auto& P : A.PetOwners) if (P.Value == Owner) Row.Pets.Add(P.Key);
		// The live body keeps its magic effects, as the host's hero does in this save (CL-973; campaign_state.gd
		// body_state of every player's hero). A hero that has left its zone has none (CL-155), nor has one at the base
		// its player visited alone (CL-1027): a load gathers the party, so it comes back beside the host's hero.
		const bool bOwnBody = G.RoleParty.IsEmpty() && Own.Unit && Own.Unit->GetWorld() == A.World.Get();
		Row.bHero = Own.bHero || Carried;
		if (Own.bHero) Row.Hero = MoveTemp(Own.Hero);
		else if (Carried) Row.Hero = *Carried;
		if (G.RoleParty.IsEmpty() && Own.Unit && !bOwnBody) Row.Hero.bImportNoPosition = true;
		if (!bOwnBody) EISavedEffects::Drop(Row.Hero);
		// A loaded hero this save finds before its player has it back.
		if (const auto* Waiting = !bOwnBody && G.RoleParty.IsEmpty() && Carried ? A.CheckpointBodies.Find(Owner) : nullptr)
		{
			EISavedEffects::Carry(*Waiting, Row.Hero);
			if (A.Gameplay && A.Gameplay->Mode.IsValid() && A.Gameplay->Mode->ScriptEffectWaits(Owner)) EISavedEffects::CarryScripted(*Waiting, Row.Hero);
		}
		if (bClassHero) {Row.bCampaignPurse = true;continue;}
		Row.Money = Own.Money;
		Row.Bag = MoveTemp(Own.Bag);
		Row.Vars = G.Vars;
		Row.Credits = G.Credits;
		Row.Visited = G.Visited.Array();
		Row.CreditedZones = G.CreditedZones.Array();
		Row.QuestItems = G.QuestItems;
		Row.CreditedQuestItems = G.CreditedQuestItems;
		Row.SideQuests = G.SideQuests;
		Row.CreditedSideQuests = G.CreditedSideQuests;
		Row.CheckpointHost = G.CheckpointHost;
		Row.CheckpointWorld = G.CheckpointWorld;
		Row.bReplaceCheckpoint = G.bReplaceCheckpoint;
		for (const auto& Z : G.CreditedZoneStates)
		{
			FEISavedZone& Zone = Row.ZoneStates.AddDefaulted_GetRef();
			Zone.Id = Z.Key;
			Zone.Bytes = Z.Value;
		}
	}
	for (const auto& Pair : A.SavedGuests)
		if (!Save.CoopGuests.ContainsByPredicate([&Pair](const FEISavedCoopGuest& R) {return R.Key == Pair.Key;})) Save.CoopGuests.Add(Pair.Value);
}
void UEICoopSessionSubsystem::RestoreGuestCheckpoints(const UEISaveGame& Save)
{
	// CoopProgress.before_load: a connected player of the save goes back to the save's moment; one
	// not here waits for its rejoin; a player the save does not know keeps what it has.
	if (!Authority || !EICoopSessionIdentity::MenuSession()) return;
	auto& A = *Authority;
	A.SavedGuests.Reset();
	SavedHeroRowsOf(Save, A.SavedHeroRows);
	A.HeroHolders.Reset();
	A.SpellNames.Reset();
	A.CheckpointBodies.Reset();
	A.CheckpointZone = Save.bRedeploy ? FString() : Save.Zone;
	A.bGuestLoad = true;
	A.MercOwners.Reset();  // the save's own followers' players follow
	A.PetOwners.Reset();
	A.ScriptControlOwners.Reset();
	for (auto& Pair : A.Guests) Pair.Value.GodMode = 0;
	for (const FEISavedCoopGuest& Row : Save.CoopGuests)
	{
		if (Row.Key.IsEmpty()) continue;
		bool bHere = false;
		for (auto& Pair : A.Guests)
		{
			auto& Guest = Pair.Value;
			const bool bOwn = Guest.RoleParty.IsEmpty() ? Guest.bOwnPurse : Guest.bNormalOwnPurse;
			if (GuestKey(Guest.Name) != Row.Key) continue;
			// Owner Q-97: a load restores the save exactly. The hero a connected player carried out of the abandoned
			// timeline (CarryGuestHeroes, with its experience, gear and purchases) goes for every row of its key, not
			// only the matched one: the row's own hero comes back below, or the saved-hero offer decides (GH-316). A
			// story role keeps its unit; a player the save does not know keeps what it has.
			if (Guest.RoleParty.IsEmpty()) A.CarriedHeroes.Remove(Pair.Key), A.ArrivingHeroes.Remove(Pair.Key);
			if (bOwn == Row.bCampaignPurse) continue;
			RestoreGuestFollowers(A, Pair.Key, Row);
			if (Row.bCampaignPurse)
			{
				// An explicit load replaces travel progress. A temporary story role parks the normal hero.
				if (Guest.RoleParty.IsEmpty()) RestoreCheckpointHero(A, Pair.Key, Row);
				else if (Row.bHero) EISavedEffects::Drop(Guest.NormalHero = Row.Hero);
			}
			else AdoptSaved(this, A, Guest, Pair.Key, Row);
			++A.GuestsRestored;
			A.HeroHolders.Add(Row.Key, Pair.Key);
			bHere = true;
			break;
		}
		if (!bHere) A.SavedGuests.Add(Row.Key, Row);
	}
	for (const auto& Peer : A.Peers)
		if (Peer->HeroClaim == uint8(ei::coopguest::HeroClaim::Continue) && A.SavedGuests.Contains(Peer->ClaimedKey))
			A.HeroHolders.Add(Peer->ClaimedKey, Peer->Owner.value);
}
void UEICoopSessionSubsystem::SendAllProgress()
{
	if (!Authority) return;
	for (const auto& Peer : Authority->Peers) SendGuestProgress(*Peer);
}
void UEICoopSessionSubsystem::FlushGuestProgress(bool bLeaving)
{
	if (!Authority || !GameplayReady() || !EICoopSessionIdentity::MenuSession()) return;
	AEIPlayGameMode* Mode = Authority->Gameplay ? Authority->Gameplay->Mode.Get() : nullptr;
	if (!Mode) return;
	CreditGuests(*Mode);  // _settle: this tick's variables, quest items and side quests
	for (const auto& Peer : Authority->Peers)
	{
        if(bLeaving)if(auto* PC=Peer->Controller.Get();PC && PC->bDurableDeparting)continue;
        SendGuestProgress(*Peer,bLeaving);  // Departure restarts a full package, including any queued-but-unaccepted parts.
		if (!bLeaving) continue;
		if (auto* PC = Peer->Controller.Get())
		{
            // Keep the final package on the same admitted bulk lane. Departure
            // retains the world until the client confirms its save write.
            PC->bDurableDeparting=true;
		}
	}
}
FString UEICoopSessionSubsystem::CopyText(const UObject* Context, const FEICoopGuestEvent& Event)
{
	// CoopProgress.copy_text in the reader's language.
	auto* Data = UEIGameDataSubsystem::Get(Context);
	TArray<FString> Parts;
	TArray<FString> Seen;
	if (Data && Data->IsOpen())
	{
		for (const FString& Id : Event.Names)
		{
			if (Seen.Contains(Id)) continue;
			Seen.Add(Id);
			int32 Count = 0;
			for (const FString& Other : Event.Names) Count += Other == Id ? 1 : 0;
			Parts.Add(Data->ItemLogText(Id, Count));  // PAR-c7239fd: format_item2 for a stack, as the pick-up lines
		}
		if (Event.Number > 0)
		{
			FString Fmt = Data->TextLine(TEXT("string format_money"));
			Fmt.TrimStartAndEndInline();
			Parts.Add(Fmt.Contains(TEXT("%d")) ? Fmt.Replace(TEXT("%d"), *FString::FromInt(Event.Number)) : FString::Printf(TEXT("%s (%d)"), *Fmt, Event.Number));
		}
	}
	const FString What = FString::Join(Parts, TEXT(", "));
	if (Event.A.IsEmpty()) return EIText::T(TEXT("The party got %s — you get a copy too.")).Replace(TEXT("%s"), *What);
	FString Line = EIText::T(TEXT("%s found %s — you get a copy too."));
	const int32 At = Line.Find(TEXT("%s"));
	if (At != INDEX_NONE) Line = Line.Left(At) + Event.A + Line.Mid(At + 2);
	return Line.Replace(TEXT("%s"), *What);
}

int32 UEICoopSessionSubsystem::GuestOpenShop(int64 Owner) const
{
	const FEICoopSessionGuest* G = Authority ? Authority->Guests.Find(Owner) : nullptr;
	return G ? G->OpenShop : 0;
}
