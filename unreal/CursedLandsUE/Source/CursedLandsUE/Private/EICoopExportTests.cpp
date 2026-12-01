#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGuest.h"
#include "EIFormats_script_identity.h"
#include "EISaveGame.h"
#include "EIScript.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopExportOpeningZone, "CursedLands.Development.Saves.CoopExportOpeningZone",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopExportOpeningZone::RunTest(const FString& Parameters)
{
	constexpr int64 HostLead = ei::scriptidentity::PartyBase;
	constexpr int64 GuestLead = HostLead + 37;
	const auto MakeActor = [](int64 Id, int32 Spawn = INDEX_NONE)
	{
		FEISavedUnit Actor;
		Actor.bHasScriptIdentity = true;
		Actor.ScriptIdentity = Id;
		Actor.ScriptIdentitySpawnIndex = Spawn;
		return Actor;
	};
	UEISaveGame* Zone = NewObject<UEISaveGame>();
	Zone->Zone = TEXT("gz1g");
	Zone->Map = Zone->Mob = TEXT("zone1");
	Zone->Money = 71;
	Zone->Party.Add(MakeActor(HostLead));
	Zone->Units.Add(MakeActor(699, 0));
	Zone->Units.Add(MakeActor(700, 1));
	Zone->Units[0].bScriptHidden = true;
	Zone->Units[0].AttackParty = Zone->Units[0].PhaseBlowParty = 0;
	Zone->Units[0].PhaseBlowIn = 0.2f;
	Zone->Units[0].NoticedParty = {0, INDEX_NONE};
	Zone->Units[0].NoticedSpawn = {INDEX_NONE, 1};
	Zone->ScriptVars.Add(TEXT("q.mark"), 1.0f);
	Zone->bScriptSceneState = Zone->bScriptState = true;
	auto& Scenery = Zone->ScriptSceneObjects.AddDefaulted_GetRef();
	Scenery.Nid = 477;
	Scenery.bRemoved = true;
	auto& LeadRef = Zone->ScriptGlobals.Add(TEXT("StoryLead"));
	LeadRef.Kind = uint8(ei::script::Value::Obj);
	LeadRef.Obj = HostLead;
	auto& Order = Zone->ScriptOrders.AddDefaulted_GetRef();
	Order.Unit = 700;
	Order.State = 1;
	Order.bMoving = true;
	Order.Goal = FVector(100, 200, 0);
	auto& HostSpell = Zone->RunningSpells.AddDefaulted_GetRef();
	HostSpell.Caster = 0;
	HostSpell.Target = -2;  // host party slot zero
	auto& SceneSpell = Zone->RunningSpells.AddDefaulted_GetRef();
	SceneSpell.Caster = 0;
	SceneSpell.Target = 1;  // an authored actor
	auto& HostShot = Zone->PhysicalShots.AddDefaulted_GetRef();
	HostShot.Source = {EISavedMissileActorKind::Unit, 0};
	HostShot.Target = {EISavedMissileActorKind::Party, 0};
	auto& SceneShot = Zone->PhysicalShots.AddDefaulted_GetRef();
	SceneShot.Source = {EISavedMissileActorKind::Unit, 0};
	SceneShot.Target = {EISavedMissileActorKind::Unit, 1};
	Zone->Levers.AddDefaulted_GetRef().Nid = 903;

	FEISavedZone Credit;
	Credit.Id = TEXT("GZ1G");
	if (!TestTrue(TEXT("serialize a real native scene archive"), UGameplayStatics::SaveGameToMemory(Zone, Credit.Bytes))) return false;
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->Zone = TEXT("gz1g");
	Save->Map = TEXT("maps\\Zone1.mpr");
	Save->Mob = TEXT("maps/Zone1.mob");
	Save->Money = 7;
	Save->Bag.Add(TEXT("guest item"), 1);
	Save->Party.Add(MakeActor(GuestLead));
	Save->Party[0].DisplayName = TEXT("Guest");
	Save->ScriptVars.Add(TEXT("q.mark"), 2.0f);
	Save->GameHours = 19.0;
	Save->Zones.Add(Credit);
	TestTrue(TEXT("an ordinary slot ignores a non-credited matching archive"),
		EICoopGuest::RestoreOpeningZone(*Save) && Save->Units.IsEmpty());
	Save->CoopApplied.Add(TEXT("host-tally"), 7);
	Save->Zones.Add(Credit);
	TestTrue(TEXT("ambiguous matching archives fail atomically"),
		!EICoopGuest::RestoreOpeningZone(*Save) && Save->Units.IsEmpty() && Save->Money == 7);
	Save->Zones.Pop();
	const FString OwnMap = Save->Map;
	Save->Map = TEXT("unrelated");
	TestTrue(TEXT("an incompatible authored map fails atomically"),
		!EICoopGuest::RestoreOpeningZone(*Save) && Save->Units.IsEmpty() && Save->Money == 7);
	Save->Map = OwnMap;
	if (!TestTrue(TEXT("compose the credited opening scene"), EICoopGuest::RestoreOpeningZone(*Save))) return false;
	if (!TestEqual(TEXT("the world actors are present"), Save->Units.Num(), 2)) return false;
	TestTrue(TEXT("credited actor, mechanisms and scenery are restored together"),
		Save->Units[0].bScriptHidden && Save->Levers.Num() == 1 && Save->Levers[0].Nid == 903
		&& Save->bScriptSceneState && Save->ScriptSceneObjects.Num() == 1 && Save->ScriptSceneObjects[0].bRemoved);
	TestTrue(TEXT("host-only actor endpoints cannot address the guest roster"),
		Save->Units[0].AttackParty == INDEX_NONE && Save->Units[0].PhaseBlowIn < 0
		&& Save->Units[0].NoticedParty == TArray<int32>{INDEX_NONE} && Save->Units[0].NoticedSpawn == TArray<int32>{1}
		&& Save->RunningSpells.Num() == 1 && Save->RunningSpells[0].Target == 1
		&& Save->PhysicalShots.Num() == 1 && Save->PhysicalShots[0].Target.Kind == EISavedMissileActorKind::Unit);
	TestTrue(TEXT("narrative lead and world-only order retain their actual identities"),
		Save->bScriptState && Save->ScriptGlobals.FindRef(TEXT("StoryLead")).Obj == GuestLead
		&& Save->ScriptOrders.Num() == 1 && Save->ScriptOrders[0].Unit == 700);
	TestTrue(TEXT("the guest retains private progress and exact archived checkpoint bytes"),
		Save->Money == 7 && Save->Bag.FindRef(TEXT("guest item")) == 1 && Save->Party.Num() == 1
		&& Save->Party[0].DisplayName == TEXT("Guest") && Save->Party[0].ScriptIdentity == GuestLead
		&& Save->ScriptVars.FindRef(TEXT("q.mark")) == 2.0f && Save->GameHours == 19.0
		&& Save->CoopApplied.FindRef(TEXT("host-tally")) == 7 && Save->Zones.Num() == 1 && Save->Zones[0].Bytes == Credit.Bytes);
	Save->Party.Add(MakeActor(700, 1));
	Save->Party.Last().bZoneUnit = true;
	Save->Party.Last().Merc = 3;
	Save->Units[1] = Save->Party.Last();
	Save->Units[1].HP = 23.0f;
	TestTrue(TEXT("a guest-owned authored companion keeps its saved body and cannot receive the host's pending hit"),
		EICoopGuest::RestoreOpeningZone(*Save) && Save->Party.Num() == 2 && Save->Units[1].HP == 23.0f
		&& Save->Units[1].Merc == 3 && Save->PhysicalShots.IsEmpty() && Save->RunningSpells.IsEmpty());
	return true;
}

// Audit 2026-11-10 P1 "LiA co-op export can overwrite the active substitute's progress": Bring read
// the archived FSusel party while Shaina played, and the export wrote the progress over Shaina's.
// coop_progress.gd merge resolves the main party in both directions.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopExportMainParty, "CursedLands.Development.Saves.CoopExportMainParty",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopExportMainParty::RunTest(const FString& Parameters)
{
	const auto Hero = [](const TCHAR* Proto, const TCHAR* Name, float Xp)
	{
		FEISavedUnit U;
		U.Prototype = Proto;
		U.DisplayName = Name;
		U.Experience = Xp;
		U.Location = FVector(100.0, 200.0, 0.0);
		return U;
	};
	FEICoopGuestProgress P;
	P.CampaignId = TEXT("lost_in_astral");
	P.Hero = Hero(TEXT("Human Hero"), TEXT("Lobby alias"), 900.0f);
	P.Money = 500;
	P.Bag.Add(TEXT("kel fragment"), 1);
	P.Vars.Add(TEXT("q.test"), 2.0f);

	// LiA with Shaina playing: the progress belongs to the waiting FSusel party.
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = TEXT("lost_in_astral");
	Save->CurrentParty = TEXT("Shaina");
	Save->Party.Add(Hero(TEXT("Shaina"), TEXT("Shaina"), 50.0f));
	Save->Money = 77;
	Save->Bag.Add(TEXT("shaina find"), 3);
	FEISavedParty& Susel = Save->Parties.AddDefaulted_GetRef();
	Susel.Name = TEXT("FSusel");
	Susel.Members.Add(Hero(TEXT("Human Hero"), TEXT("Susel"), 300.0f));
	Susel.Money = 10;
	const EICoopGuest::FMainParty Main = EICoopGuest::MainParty(*Save);
	TestTrue(TEXT("the main party is FSusel's"), Main.Roster == &Save->Parties[0].Members && Main.Money == &Save->Parties[0].Money);
	TestTrue(TEXT("merged"), EICoopGuest::MergeInto(*Save, P));
	const FEISavedParty& After = Save->Parties[0];
	TestEqual(TEXT("FSusel's hero has the progress"), After.Members[0].Experience, 900.0f);
	TestEqual(TEXT("and keeps its own name"), After.Members[0].DisplayName, FString(TEXT("Susel")));
	TestEqual(TEXT("FSusel's purse"), After.Money, 500);
	TestEqual(TEXT("FSusel's bag"), After.Bag.FindRef(TEXT("kel fragment")), 1);
	TestEqual(TEXT("Shaina keeps her progress"), Save->Party[0].Experience, 50.0f);
	TestEqual(TEXT("and her name"), Save->Party[0].Prototype, FString(TEXT("Shaina")));
	TestEqual(TEXT("Shaina's purse"), Save->Money, 77);
	TestEqual(TEXT("Shaina's bag"), Save->Bag.FindRef(TEXT("shaina find")), 3);
	TestEqual(TEXT("variables merged"), Save->ScriptVars.FindRef(TEXT("q.test")), 2.0f);

	// The protagonist playing (no substitute), and the base campaign: the current party.
	for (const TCHAR* Campaign : {TEXT("lost_in_astral"), TEXT("evil_islands")})
	{
		UEISaveGame* Own = NewObject<UEISaveGame>();
		Own->CampaignId = Campaign;
		Own->CurrentParty = TEXT("FSusel");
		Own->Party.Add(Hero(TEXT("Human Hero"), TEXT("Susel"), 300.0f));
		Own->Money = 10;
		TestTrue(TEXT("merged into the current party"), EICoopGuest::MergeInto(*Own, P));
		TestEqual(TEXT("current hero has the progress"), Own->Party[0].Experience, 900.0f);
		TestEqual(TEXT("current purse"), Own->Money, 500);
	}

	// No hero to merge into: refused, nothing changed.
	UEISaveGame* Empty = NewObject<UEISaveGame>();
	Empty->CampaignId = TEXT("lost_in_astral");
	TestFalse(TEXT("no roster"), EICoopGuest::MergeInto(*Empty, P));
	TestEqual(TEXT("no variables written"), Empty->ScriptVars.Num(), 0);
	return true;
}
// Audit 2026-11-10 P1 "Co-op export can record quest progress without the required world state": the
// export took the variables but left the zones and quest items of the earlier solo save.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopExportWorldState, "CursedLands.Development.Saves.CoopExportCarriesWorldState",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopExportWorldState::RunTest(const FString& Parameters)
{
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = TEXT("evil_islands");
	Save->Party.AddDefaulted();
	Save->Bag.Add(TEXT("old key"), 1);      // a quest item the shared story used up
	Save->Bag.Add(TEXT("potion"), 2);
	FEISavedZone& Before = Save->Zones.AddDefaulted_GetRef();
	Before.Id = TEXT("gz1g");
	Before.Bytes = {1, 1, 1};
	FEICoopGuestProgress P;
	P.Vars.Add(TEXT("q.gz2g.wolves"), 2.0f);
	P.Bag = Save->Bag;                       // the guest's own purse as it is in the host's world
	P.QuestItems.Add(TEXT("old key"), 0);
	P.QuestItems.Add(TEXT("wolf pelt"), 3);
	P.Tally = TEXT("tally1");
	P.Sequence = 4;
	Save->SideQuests.Add(TEXT("sq.ended"), TEXT("active"));
	Save->SideQuests.Add(TEXT("sq.mine"), TEXT("active"));
	P.SideQuests.Add(TEXT("sq.ended"), TEXT(""));
	P.SideQuests.Add(TEXT("sq.new"), TEXT("active"));
	FEISavedZone& Shared = P.Zones.AddDefaulted_GetRef();
	Shared.Id = TEXT("GZ1G");
	Shared.Bytes = {7, 7};
	FEISavedZone& New = P.Zones.AddDefaulted_GetRef();
	New.Id = TEXT("gz2g");
	New.Bytes = {9};
	TestTrue(TEXT("merged"), EICoopGuest::MergeInto(*Save, P));
	TestEqual(TEXT("variables"), Save->ScriptVars.FindRef(TEXT("q.gz2g.wolves")), 2.0f);
	TestEqual(TEXT("one row per zone"), Save->Zones.Num(), 2);
	const FEISavedZone* Gz1g = Save->Zones.FindByPredicate([](const FEISavedZone& Z) {return Z.Id.Equals(TEXT("gz1g"), ESearchCase::IgnoreCase);});
	const FEISavedZone* Gz2g = Save->Zones.FindByPredicate([](const FEISavedZone& Z) {return Z.Id == TEXT("gz2g");});
	TestTrue(TEXT("the shared zone as it was left"), Gz1g && Gz1g->Bytes == TArray<uint8>({7, 7}));
	TestTrue(TEXT("a newly shared zone"), Gz2g && Gz2g->Bytes == TArray<uint8>({9}));
	TestFalse(TEXT("the used-up quest item is gone"), Save->Bag.Contains(TEXT("old key")));
	TestEqual(TEXT("the gained quest item"), Save->Bag.FindRef(TEXT("wolf pelt")), 3);
	TestEqual(TEXT("the guest's own items stay"), Save->Bag.FindRef(TEXT("potion")), 2);
	TestFalse(TEXT("an ended side quest"), Save->SideQuests.Contains(TEXT("sq.ended")));
	TestEqual(TEXT("a side quest taken with the host"), Save->SideQuests.FindRef(TEXT("sq.new")), FString(TEXT("active")));
	TestEqual(TEXT("an untouched side quest"), Save->SideQuests.FindRef(TEXT("sq.mine")), FString(TEXT("active")));
	TestEqual(TEXT("the package recorded as taken"), Save->CoopApplied.FindRef(TEXT("tally1")), int64(4));
	return true;
}

// coop_checkpoint.gd: a complete package leaves a receipt in the merged save (its story and world signatures);
// the save brings it back while it stays unchanged, and a package replacing the checkpoint clears the save's
// own story first (Checkpoint.clear_story) but keeps its hero and items.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCheckpointReceipts, "CursedLands.Development.Saves.CoopCheckpointReceipts",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopCheckpointReceipts::RunTest(const FString& Parameters)
{
	UEISaveGame* Save = NewObject<UEISaveGame>();
	Save->CampaignId = TEXT("evil_islands");
	Save->Zone = TEXT("gz1g");
	FEISavedUnit& Hero = Save->Party.AddDefaulted_GetRef();
	Hero.Prototype = TEXT("Human Hero");
	Save->Bag.Add(TEXT("potion"), 2);
	Save->ScriptVars.Add(TEXT("q.gz1g.mine"), 1.0f);
	Save->ScriptVars.Add(TEXT("gtime"), 12.0f);
	Save->SideQuests.Add(TEXT("sq.mine"), TEXT("active"));
	FEISavedZone& Own = Save->Zones.AddDefaulted_GetRef();
	Own.Id = TEXT("gz1g");
	Own.Bytes = {1};
	FEICoopGuestProgress P;
	P.CampaignId = Save->CampaignId;
	P.Hero = Hero;
	P.Money = 5;
	P.Bag = Save->Bag;
	P.Tally = TEXT("tally1");
	P.Sequence = 3;
	P.Vars.Add(TEXT("q.gz3g.host"), 2.0f);
	P.bCompleteCheckpoint = true;
	TestTrue(TEXT("merged"), EICoopGuest::MergeInto(*Save, P));
	EICoopGuest::StampCheckpoint(nullptr, *Save, P);
	FEICoopGuestBring Back;
	TestTrue(TEXT("brought"), EICoopGuest::BringFromSave(nullptr, *Save, Back));
	TestTrue(TEXT("the receipt while the save is unchanged"), Back.Checkpoints.Contains(TEXT("tally1")));
	TestEqual(TEXT("the receipt is the save's own signature"), Back.Checkpoints.FindRef(TEXT("tally1")), EICoopGuest::Signature(EICoopGuest::BringStory(nullptr, Back)));
	// Played on alone: no receipt.
	Save->ScriptVars.Add(TEXT("q.gz1g.later"), 1.0f);
	FEICoopGuestBring Played;
	EICoopGuest::BringFromSave(nullptr, *Save, Played);
	TestFalse(TEXT("no receipt after solo story"), Played.Checkpoints.Contains(TEXT("tally1")));
	Save->ScriptVars.Remove(TEXT("q.gz1g.later"));
	// A changed world (a zone stored since) is independent progress too.
	Save->Zones[0].Bytes = {2};
	FEICoopGuestBring Changed;
	EICoopGuest::BringFromSave(nullptr, *Save, Changed);
	TestFalse(TEXT("no receipt after the world changed"), Changed.Checkpoints.Contains(TEXT("tally1")));
	// A package that replaces the checkpoint: the save's own story goes, the host's comes, the purse stays.
	FEICoopGuestProgress R = P;
	R.bReplaceCheckpoint = true;
	R.Vars.Reset();
	R.Vars.Add(TEXT("q.gz3g.host"), 3.0f);
	FEISavedZone& HostZone = R.Zones.AddDefaulted_GetRef();
	HostZone.Id = TEXT("gz3g");
	HostZone.Bytes = {3};
	TestTrue(TEXT("merged the replacement"), EICoopGuest::MergeInto(*Save, R));
	TestFalse(TEXT("its own story variable is gone"), Save->ScriptVars.Contains(TEXT("q.gz1g.mine")));
	TestEqual(TEXT("the host's story"), Save->ScriptVars.FindRef(TEXT("q.gz3g.host")), 3.0f);
	TestTrue(TEXT("time is not story"), Save->ScriptVars.Contains(TEXT("gtime")));
	TestFalse(TEXT("its own side quest is gone"), Save->SideQuests.Contains(TEXT("sq.mine")));
	TestEqual(TEXT("only the host's zones"), Save->Zones.Num(), 1);
	TestEqual(TEXT("its own items stay"), Save->Bag.FindRef(TEXT("potion")), 2);
	// Without replace_checkpoint the same package keeps the save's own story.
	UEISaveGame* Keep = NewObject<UEISaveGame>();
	Keep->Party.AddDefaulted();
	Keep->ScriptVars.Add(TEXT("q.gz1g.mine"), 1.0f);
	TestTrue(TEXT("merged without replace"), EICoopGuest::MergeInto(*Keep, P));
	TestTrue(TEXT("its own story stays"), Keep->ScriptVars.Contains(TEXT("q.gz1g.mine")));
	return true;
}
#endif
