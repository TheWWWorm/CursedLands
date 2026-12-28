#if WITH_DEV_AUTOMATION_TESTS
// The guest-purse economy rules, run on the real functions in an isolated campaign world with a fake session authority
// (as CursedLands.Coop.Lmp.HeldGameplayContext and CursedLands.Campaign.Script.QuestItemStack build theirs).
#include "EIFormats_coopguest.h"
#include "EIMapActor.h"
#include "EIFormats_arena_terrain.h"
#include "EILmp.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EICharacterView.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats.h"
#include "EIFormats_shops.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIUnitAI.h"
#include "EIUnitFog.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

struct FEIGuestPurseWorld
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	UWorld* World = nullptr;
	AEIPlayGameMode* Mode = nullptr;
	AEIPlayGameState* GS = nullptr;
	UEICoopSessionSubsystem* Session = nullptr;
	bool bMenuChanged = false, bMenuWas = false;

	bool Begin(FAutomationTestBase& Test)
	{
		if (GEngine)
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
				if (auto* Candidate = UEIGameDataSubsystem::Get(Context.World());
					Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
				{
					Game = Context.World()->GetGameInstance();
					Data = Candidate;
					break;
				}
		if (!Test.TestTrue(TEXT("stock campaign data and a game instance"), Game && Data)) return false;
		Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
		if (!Test.TestTrue(TEXT("a session subsystem with no session running"), Session && !Session->Authority)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!Test.TestNotNull(TEXT("isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
		if (!Test.TestTrue(TEXT("campaign mode installed"), World->SetGameMode(URL))) return false;
		World->InitializeActorsForPlay(URL);
		Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		GS = World->GetGameState<AEIPlayGameState>();
		if (!GS)
		{
			GS = World->SpawnActor<AEIPlayGameState>();
			World->SetGameState(GS);
		}
		if (!Test.TestTrue(TEXT("campaign mode and game state"), Mode && GS)) return false;
		// The session as the menu runs it, over this world.
		bMenuWas = EICoopSessionIdentity::MenuSession();
		bMenuChanged = true;
		EICoopSessionIdentity::SetMenuSession(true);
		Session->Authority = MakeShared<FEICoopSessionAuthority>();
		auto& A = *Session->Authority;
		A.World = World;
		A.Started = true;
		A.ActivePurse = -1;
		const uint64 Key = EICoopWorldKey(World);
		if (!Test.TestTrue(TEXT("loaded session world"),
			A.WorldLease.begin(Key + 1000, 1) && A.WorldLease.adopt(1, Key + 1000, Key) && A.WorldLease.complete(Key))) return false;
		A.Gameplay = MakeShared<FEICoopSessionGameplayState>();
		A.Gameplay->Mode = Mode;
		A.Gameplay->Ready = true;
		return Test.TestTrue(TEXT("session gameplay ready"), Session->GameplayReady());
	}
	void End()
	{
		if (Session) Session->Authority.Reset();
		if (bMenuChanged) EICoopSessionIdentity::SetMenuSession(bMenuWas);
		if (World)
		{
			World->EndPlay(EEndPlayReason::Quit);
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
			World = nullptr;
		}
	}
	FEICoopSessionAuthority& Auth() const { return *Session->Authority; }
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFixItemsEveryoneTest, "CursedLands.Coop.Guest.FixItemsEveryone",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// AUD-5851451 (CampaignState.fix_items): the script's FixItems mends the party, the incoming party the transition staged,
// the parked parties and their bags, the waiting and dismissed companions, and every player's heroes, records and bags;
// before, only Mode->Party and the active bag.
bool FEIFixItemsEveryoneTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	UEIScriptSubsystem* Script = Fix.World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestNotNull(TEXT("the script subsystem"), Script)) return false;
	const FString Worn = TEXT("long bow.iron@4.5"), Whole = TEXT("long bow.iron");
	const auto WornRecord = []
	{
		FEISavedUnit R;
		R.ArmorWear = {3.0f};
		R.WeaponWear = {1.5f};
		R.QuickItems = {TEXT("long bow.iron@2.0")};
		return R;
	};
	// The incoming party the bz13h transition staged, a parked party with its bag, the waiting and dismissed companions.
	Fix.Mode->SwappedRecords = {WornRecord()};
	FEISavedParty Parked;
	Parked.Members = {WornRecord()};
	Parked.Bag.Add(Worn, 1);
	Fix.Mode->StoredParties = {Parked};
	Fix.Mode->WaitingMercs = {WornRecord()};
	Fix.Mode->DismissedMercs = {WornRecord()};
	Fix.GS->Bag.Add(Worn, 1);  // the active bag: the one the old code did mend
	auto& Record = Fix.Mode->LuaPartyLoot;
	Record.bValid = true;
	Record.Bag.Add(Worn, 2);
	Record.Bag.Add(Whole, 1);
	Record.Held.Add(Worn, 1);
	// Guest 2: a private purse, its own hero record and bag waiting behind a role, a role's record and bag, a carried hero.
	auto& A = Fix.Auth();
	A.Guests.FindOrAdd(2);
	auto& Guest = A.Guests.FindChecked(2);
	Guest.bOwnPurse = true;
	Guest.Bag.Add(Worn, 1);
	Guest.NormalHero = WornRecord();
	Guest.NormalBag.Add(Worn, 2);
	Guest.RoleRecords.Add(TEXT("story"), WornRecord());
	Guest.RoleBags.Add(TEXT("story"), TMap<FString, int32>{{Worn, 1}});
	A.CarriedHeroes.Add(2, WornRecord());

	const int32 Fixed = Script->FixItems();
	TestTrue(TEXT("something was mended"), Fixed > 0);
	// Control: what the old code mended.
	TestFalse(TEXT("the active bag is mended"), Fix.GS->Bag.Contains(Worn));
	TestEqual(TEXT("and its stack is whole"), Fix.GS->Bag.FindRef(Whole), 1);
	TestTrue(TEXT("the deployed Lua record merges repaired stacks"), !Record.Bag.Contains(Worn) && Record.Bag.FindRef(Whole) == 3);
	TestTrue(TEXT("the live bow remains collected"), !Record.Held.Contains(Worn) && Record.Held.FindRef(Whole) == 1);
	// Everything the old code skipped.
	const FEISavedUnit& Incoming = Fix.Mode->SwappedRecords[0];
	TestTrue(TEXT("the incoming party's staged record is mended (before: worn)"),
		Incoming.ArmorWear[0] == 0.0f && Incoming.WeaponWear[0] == 0.0f && Incoming.QuickItems[0] == Whole);
	const FEISavedParty& Stored = Fix.Mode->StoredParties[0];
	TestTrue(TEXT("a parked party's member is mended"), Stored.Members[0].ArmorWear[0] == 0.0f);
	TestTrue(TEXT("and its bag"), !Stored.Bag.Contains(Worn) && Stored.Bag.FindRef(Whole) == 1);
	TestTrue(TEXT("a waiting companion is mended"), Fix.Mode->WaitingMercs[0].ArmorWear[0] == 0.0f);
	TestTrue(TEXT("a dismissed companion is mended"), Fix.Mode->DismissedMercs[0].WeaponWear[0] == 0.0f);
	TestTrue(TEXT("a guest's private bag is mended (before: worn)"), !Guest.Bag.Contains(Worn) && Guest.Bag.FindRef(Whole) == 1);
	TestTrue(TEXT("its own hero's waiting record and bag are mended"),
		Guest.NormalHero.ArmorWear[0] == 0.0f && !Guest.NormalBag.Contains(Worn) && Guest.NormalBag.FindRef(Whole) == 2);
	TestTrue(TEXT("a role's record and bag are mended"),
		Guest.RoleRecords.FindChecked(TEXT("story")).ArmorWear[0] == 0.0f && !Guest.RoleBags.FindChecked(TEXT("story")).Contains(Worn));
	TestTrue(TEXT("a carried hero is mended"), A.CarriedHeroes.FindChecked(2).ArmorWear[0] == 0.0f);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestBagRechargeTest, "CursedLands.Coop.Guest.PrivateBagRecharges",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// AUD-6b2e8c1 (_recharge_items: every present player's own bag): a spent charged item in a guest's private bag
// regains charge with the world's tick; before, only the bag standing in the game state did.
bool FEIGuestBagRechargeTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	const ei::Database& Db = *Fix.Data->Game().db;
	FString Spent;
	for (const TCHAR* Candidate : {TEXT("uniquegipathadagan plate.steel|healing{it}"), TEXT("uniquegipathadagan helm.iron|prot_fire{it}"),
		TEXT("uniquegipathadagan plate.adamantium|regeneration{ic;e2;e2;e2}")})
	{
		const FString Id = FString(Candidate) + TEXT("@0~3.0");  // "<item>@<lost>~<spent>"
		if (FString(UTF8_TO_TCHAR(ei::shops::recharge(Db, TCHAR_TO_UTF8(*Id)).c_str())) != Id) { Spent = Id; break; }
	}
	if (!TestFalse(TEXT("precondition: a stock charged item that recharges"), Spent.IsEmpty())) return false;

	auto& A = Fix.Auth();
	A.Gameplay->OwnerEntity.Add(2, 7);  // guest 2 stands in this world
	A.Guests.FindOrAdd(2);
	A.Guests.FindOrAdd(3);              // guest 3 is in no world
	A.Guests.FindChecked(2).bOwnPurse = true;
	A.Guests.FindChecked(2).Bag.Add(Spent, 1);
	A.Guests.FindChecked(3).bOwnPurse = true;
	A.Guests.FindChecked(3).Bag.Add(Spent, 1);
	Fix.GS->Bag.Add(Spent, 1);  // the host's own bag
	auto& Record = Fix.Mode->LuaPartyLoot;
	Record.bValid = true;
	Record.Name = Fix.Mode->CurrentParty;
	Record.Bag.Add(Spent, 1);
	Record.Held.Add(Spent, 1);

	const int32 StepsBefore = A.GuestBagSteps, MovedBefore = A.GuestRecharges;
	Fix.GS->RechargeBag(0.2f);  // three 0.055 s steps
	TestFalse(TEXT("control: the active bag recharged"), Fix.GS->Bag.Contains(Spent));
	TestTrue(TEXT("a recharged item stays collected"), Record.Held.OrderIndependentCompareEqual(Fix.GS->Bag));
	TestEqual(TEXT("the stored party remains at deployment charge"), Record.Bag.FindRef(Spent), 1);
	TestTrue(TEXT("the present guest's private bag recharged (before: untouched)"), !A.Guests.FindChecked(2).Bag.Contains(Spent));
	TestTrue(TEXT("and it was counted"), A.GuestBagSteps > StepsBefore && A.GuestRecharges > MovedBefore);
	TestTrue(TEXT("a guest in no world is not stepped"), A.Guests.FindChecked(3).Bag.Contains(Spent));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestBrokenGearTest, "CursedLands.Coop.Guest.BrokenGearToItsOwnersBag",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// AUD-3f2792d (Session._on_item_worn): the broken piece goes into its wearer's own bag.
bool FEIGuestBrokenGearTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	const ei::Database& Db = *Fix.Data->Game().db;
	const FString Pieces[2] = {TEXT("uniquegipathadagan plate.steel|healing{it}"), TEXT("uniquegipathadagan helm.iron|prot_fire{it}")};
	float Max[2];
	for (int32 I = 0; I < 2; ++I) Max[I] = ei::play::itemMaxDurability(Db, TCHAR_TO_UTF8(*Pieces[I]));
	if (!TestTrue(TEXT("two stock armour pieces that can break"), Max[0] > 0.0f && Max[1] > 0.0f)) return false;
	const auto SpawnHero = [&](const FString& Piece) -> AEIUnit*
	{
		FEIUnitSpawn Row;
		Row.Prototype = TEXT("Human Hero");
		const auto Stats = Fix.Data->UnitStats(Row.Prototype);
		Row.Template = Stats.Figure;
		Row.Complexion = Stats.Complexion;
		Row.Texture = TEXT("default0");
		Row.bHasArmors = true;
		Row.Armors = {Piece};
		return AEIPlayGameMode::SpawnUnitIn(Fix.World, Row, true);
	};
	AEIUnit* GuestHero = SpawnHero(Pieces[0]);
	AEIUnit* HostHero = SpawnHero(Pieces[1]);
	if (!TestTrue(TEXT("two figured heroes"), GuestHero && GuestHero->Figure && HostHero && HostHero->Figure)) return false;
	TestFalse(TEXT("ordinary, vulnerable heroes"), GuestHero->Invulnerable() || HostHero->Invulnerable());

	auto& A = Fix.Auth();
	A.Guests.FindOrAdd(2);
	A.Guests.FindChecked(2).bOwnPurse = true;
	A.Gameplay->Entities.Add(7, TWeakObjectPtr<AEIUnit>(GuestHero));
	A.Gameplay->EntityForUnit.Add(TWeakObjectPtr<AEIUnit>(GuestHero), 7);
	A.Gameplay->OwnerEntity.Add(2, 7);
	if (!TestEqual(TEXT("the guest's hero is its entity"), Fix.Session->GuestOwnerOf(GuestHero), int64(2))) return false;
	TestEqual(TEXT("the host's hero is nobody's guest"), Fix.Session->GuestOwnerOf(HostHero), int64(-1));

	const auto Break = [](AEIUnit* U, const FString& Piece, float Durability)
	{
		U->Armors = {Piece};
		U->ArmorWear = {Durability - 0.5f};  // a step from breaking
		ei::play::Wear Blow;
		Blow.armors = {{0, 5.0f}};
		U->WearArmor(Blow);
	};
	const int32 Broken = GuestHero->ItemsBroken + HostHero->ItemsBroken;
	Break(GuestHero, Pieces[0], Max[0]);
	Break(HostHero, Pieces[1], Max[1]);
	if (!TestEqual(TEXT("both pieces broke"), GuestHero->ItemsBroken + HostHero->ItemsBroken, Broken + 2)) return false;
	const auto Holds = [](const TMap<FString, int32>& Bag, const FString& Piece)
	{
		for (const TPair<FString, int32>& P : Bag) if (P.Key.StartsWith(Piece)) return true;
		return false;
	};
	TestTrue(TEXT("the guest's broken piece is in the guest's bag"), Holds(A.Guests.FindChecked(2).Bag, Pieces[0]));
	TestFalse(TEXT("and not in the host's (before: it was)"), Holds(Fix.GS->Bag, Pieces[0]));
	TestTrue(TEXT("control: the host hero's broken piece is in the host's bag"), Holds(Fix.GS->Bag, Pieces[1]));
	TestFalse(TEXT("and not in the guest's"), Holds(A.Guests.FindChecked(2).Bag, Pieces[1]));
	TestEqual(TEXT("the host's purse stands again"), A.ActivePurse, int64(-1));
	return !HasAnyErrors();
}

struct FEIPartyPurseWorld : FEIGuestPurseWorld
{
	FEICoopSessionAuthority::FPeer* GuestPeer = nullptr;
	AEIUnit* GuestHero = nullptr;
	AEIUnit* GuestHire = nullptr;
	AEIUnit* HostHire = nullptr;
	FEIUnitSpawn Row;

	AEIUnit* Spawn(bool bPlayer = false, int64 Entity = 0)
	{
		auto* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, bPlayer);
		if (Unit && Entity > 0)
		{
			Auth().Gameplay->Entities.Add(Entity, Unit);
			Auth().Gameplay->EntityForUnit.Add(Unit, Entity);
		}
		return Unit;
	}
	bool Hire(FAutomationTestBase& Test)
	{
		auto& A = Auth();
		A.Guests.FindOrAdd(2).bOwnPurse = true;
		auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
		Peer->Handle = ei::cooprost::Connection{101};
		Peer->Owner = ei::cooprost::Owner{2};
		Peer->Admitted = true;
		GuestPeer = Peer.Get();
		A.Peers.Add(MoveTemp(Peer));
		Row.Prototype = TEXT("Human Hero");
		const auto Stats = Data->UnitStats(Row.Prototype);
		Row.Template = Stats.Figure;
		Row.Complexion = Stats.Complexion;
		Row.Texture = TEXT("default0");
		Row.Side = 3;
		GuestHero = Spawn(true, 7);
		GuestHire = Spawn(false, 8);
		HostHire = Spawn(false, 9);
		if (!Test.TestTrue(TEXT("a hero and two hireable units"), GuestHero && GuestHire && HostHire)) return false;
		A.Gameplay->OwnerEntity.Add(2, 7);
		if (!Test.TestTrue(TEXT("each player hires a companion"), Mode->HireUnit(GuestHire, 3, 2)
			&& Mode->HireUnit(HostHire, 4, 0))) return false;
		return Test.TestEqual(TEXT("the guest commands its hire"), Session->FollowerCommanderOf(GuestHire), int64(2));
	}
};

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHiredFollowerPurseTest, "CursedLands.Coop.Guest.HiredFollowerPurses",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHiredFollowerPurseTest::RunTest(const FString& Parameters)
{
	FEIPartyPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this) || !Fix.Hire(*this)) return false;
	const int32 Sharing = EIOptions::Get("coop_share_loot");
	ON_SCOPE_EXIT { EIOptions::Set("coop_share_loot", Sharing); };
	EIOptions::Set("coop_share_loot", 0);

	auto& A = Fix.Auth();
	auto& Guest = A.Guests.FindChecked(2);
	const FString Piece = TEXT("uniquegipathadagan helm.iron|prot_fire{it}");
	const std::string PieceId = TCHAR_TO_UTF8(*Piece);
	const float Max = ei::play::itemMaxDurability(*Fix.Data->Game().db, PieceId);
	if (!TestTrue(TEXT("breakable stock helmet"), Max > 0.0f)) return false;
	const FString Worn = UTF8_TO_TCHAR(ei::camp::withWear(PieceId, Max).c_str());
	const FString Potion = TEXT("tiny potion 1");
	const auto Exercise = [&](const FString& Label, AEIUnit* Hire, bool bGuestFinds, bool bGuestGear)
	{
		Guest.Bag.Reset();
		Fix.GS->Bag.Reset();
		Guest.Money = 30;
		Fix.GS->Money = 70;
		auto* Target = Fix.Spawn();
		if (!TestNotNull(Label + TEXT(" has a target"), Target)) return;
		Hire->Stats.StealValue = 100.0f;
		Target->Stats.StealValue = 0.0f;
		Target->QuickItems = {Potion};
		Target->SetPockets({Potion});
		Fix.GS->TakeTheft(Hire, Target);
		TestTrue(Label + TEXT(" steals the single belt item"), Target->QuickItems.IsEmpty() && !Target->bLooted);
		TestEqual(Label + TEXT(" guest stolen potion"), Guest.Bag.FindRef(Potion), bGuestFinds ? 1 : 0);
		TestEqual(Label + TEXT(" host stolen potion"), Fix.GS->Bag.FindRef(Potion), bGuestFinds ? 0 : 1);

		Target->Kill();
		Target->Loot = {TEXT("arrow.steel[5]"), TEXT("money[17]")};
		TestTrue(Label + TEXT(" collects the body"), Fix.GS->TakeLoot(Hire, Target));
		TestEqual(Label + TEXT(" guest stack"), Guest.Bag.FindRef(TEXT("arrow.steel")), bGuestFinds ? 5 : 0);
		TestEqual(Label + TEXT(" host stack"), Fix.GS->Bag.FindRef(TEXT("arrow.steel")), bGuestFinds ? 0 : 5);
		TestEqual(Label + TEXT(" guest gold"), Guest.Money, bGuestFinds ? 47 : 30);
		TestEqual(Label + TEXT(" host gold"), Fix.GS->Money, bGuestFinds ? 70 : 87);

		Hire->Armors = {Piece};
		Hire->ArmorWear = {Max - 0.5f};
		ei::play::Wear Blow;
		Blow.armors = {{0, 5.0f}};
		Hire->WearArmor(Blow);
		TestTrue(Label + TEXT(" loses the helmet"), Hire->Armors.IsEmpty());
		TestEqual(Label + TEXT(" guest broken helmet"), Guest.Bag.FindRef(Worn), bGuestGear ? 1 : 0);
		TestEqual(Label + TEXT(" host broken helmet"), Fix.GS->Bag.FindRef(Worn), bGuestGear ? 0 : 1);
		TestEqual(Label + TEXT(" restores the host purse"), A.ActivePurse, int64(-1));
		TestEqual(Label + TEXT(" restores the message recipient"), A.MessageOwner, int64(-1));
	};
	Exercise(TEXT("Host hire"), Fix.HostHire, false, false);
	Exercise(TEXT("Guest hire"), Fix.GuestHire, true, true);
	// session.gd loot_player keeps a loan's finds for the absent owner. _on_item_worn uses the controller.
	Fix.GuestPeer->Admitted = false;
	TestTrue(TEXT("the host commands the loan while its owner is away"),
		Fix.Session->FollowerCommanderOf(Fix.GuestHire) <= 0 && Fix.Session->PartyOwnerOf(Fix.GuestHire) == 2);
	Exercise(TEXT("Lent hire"), Fix.GuestHire, true, false);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpFieldPurseTest, "CursedLands.Coop.Guest.LmpFieldPurse",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpFieldPurseTest::RunTest(const FString& Parameters)
{
	FEIPartyPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this) || !Fix.Hire(*this)) return false;
	const int32 Sharing = EIOptions::Get("coop_share_loot");
	ON_SCOPE_EXIT { EIOptions::Set("coop_share_loot", Sharing); };
	EIOptions::Set("coop_share_loot", 1);

	auto* Lmp = UEILmpSubsystem::Get(Fix.World);
	if (!TestNotNull(TEXT("multiplayer mode"), Lmp)) return false;
	TGuardValue<bool> Campaign(Lmp->bActive, false);
	TGuardValue<int32> CountBodies(Lmp->BodiesLooted, 0);
	auto& Guest = Fix.Auth().Guests.FindChecked(2);
	if (!TestEqual(TEXT("two connected players"), Fix.Session->PlayingCount(), 2)) return false;
	const auto Body = [&](int64 Owner, const TArray<FString>& Loot)
	{
		auto* Target = Fix.Spawn();
		if (Target)
		{
			Target->Kill();
			Target->LmpBodyOwner = Owner;
			Target->Loot = Loot;
		}
		return Target;
	};
	const FString Arrows = TEXT("arrow.steel");
	for (const bool bLmp : {false, true})
	{
		TGuardValue<bool> Mode(Lmp->bActive, bLmp);
		Guest.Money = 30;
		Guest.Bag.Reset();
		Fix.GS->Money = 70;
		Fix.GS->Bag.Reset();
		auto* Find = Body(-1, {TEXT("arrow.steel[5]"), TEXT("money[17]")});
		if (!TestTrue(TEXT("guest takes a field find"), Find && Fix.GS->TakeLoot(Fix.GuestHero, Find))) return false;
		TestEqual(TEXT("finder's gold"), Guest.Money, 47);
		TestEqual(TEXT("finder's arrows"), Guest.Bag.FindRef(Arrows), 5);
		TestEqual(TEXT("only the campaign copies gold"), Fix.GS->Money, bLmp ? 70 : 87);
		TestEqual(TEXT("only the campaign copies arrows"), Fix.GS->Bag.FindRef(Arrows), bLmp ? 0 : 5);
	}
	TGuardValue<bool> Network(Lmp->bActive, true);
	Fix.GS->Money = 70;
	Fix.GS->Bag.Reset();
	const int32 Smiles = Fix.GS->SmileUnits;
	auto* Coins = Body(2, {TEXT("money[11]")});
	if (!TestTrue(TEXT("the hero recovers its gold"), Coins && Fix.GS->TakeLoot(Fix.GuestHero, Coins))) return false;
	TestEqual(TEXT("a money-only recovery smiles once"), Fix.GS->SmileUnits, Smiles + 1);
	TestEqual(TEXT("recovered gold"), Guest.Money, 58);
	auto* Own = Body(2, {TEXT("money[9]"), TEXT("arrow.steel[4]"), TEXT("money[3]")});
	auto* Other = Body(0, {TEXT("money[6]")});
	if (!Own || !Other) return false;
	TestFalse(TEXT("no host hire on the guest body"), Fix.GS->TakeLoot(Fix.HostHire, Own));
	TestFalse(TEXT("no guest hire on the host body"), EICoopCommand::UnitClick(Fix.World, Other, Fix.GuestHire, 2).lootable);
	TestTrue(TEXT("the guest hire can retrieve its owner's pack"), EICoopCommand::UnitClick(Fix.World, Own, Fix.GuestHire, 2).lootable);
	TestTrue(TEXT("the authority accepts the same guest hire"), Fix.GS->TakeLoot(Fix.GuestHire, Own));
	TestEqual(TEXT("both stacks of coins were recovered"), Guest.Money, 70);
	TestEqual(TEXT("the arrows went to the same purse"), Guest.Bag.FindRef(Arrows), 9);
	TestEqual(TEXT("no host gold from a recovered bag"), Fix.GS->Money, 70);
	TestFalse(TEXT("no host items from a recovered bag"), Fix.GS->Bag.Contains(Arrows));
	TestTrue(TEXT("host hire can recover the host body"), Fix.GS->TakeLoot(Fix.HostHire, Other));
	TestEqual(TEXT("host's own coins"), Fix.GS->Money, 76);
	TestEqual(TEXT("one smile per recovery"), Fix.GS->SmileUnits, Smiles + 3);
	TestEqual(TEXT("one recovery per owned body"), Lmp->BodiesLooted, 3);

	// CL-1003. The authority's local drawing hides the guest's victim and shows the
	// host's. The same steal order must use the eyes of the player who issued it.
	AEIUnit* GuestMark = Fix.Spawn();
	AEIUnit* HostMark = Fix.Spawn();
	auto* Fog = UEIUnitFogSubsystem::Get(Fix.World);
	if (!TestTrue(TEXT("two marks in per-player fog"), GuestMark && HostMark && Fog && Fog->IsActive())) return false;
	const auto Place = [](AEIUnit* U, double X)
	{
		const FVector At(X, 0, 100);
		U->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		U->SetLogicSpot(At);
		U->NoteLogicDrawn(At);
	};
	Place(Fix.GuestHero, 0);
	Place(Fix.GuestHire, 200);
	Place(GuestMark, 400);
	Place(Fix.HostHire, 20000);
	Place(HostMark, 20400);
	Fog->TickAuthority(0.5f);
	GuestMark->SnapFogFade();
	HostMark->SnapFogFade();
	if (!TestTrue(TEXT("opposite sight verdicts on host and guest"), GuestMark->IsHidden() && !HostMark->IsHidden()
		&& Fog->FoggedFor(GuestMark, 0) && !Fog->FoggedFor(HostMark, 0)
		&& !Fog->FoggedFor(GuestMark, 2) && Fog->FoggedFor(HostMark, 2))) return false;
	for (AEIUnit* Thief : {Fix.GuestHero, Fix.GuestHire, Fix.HostHire})
	{
		const bool bGuest = Thief != Fix.HostHire;
		auto* AI = Cast<AEIUnitAI>(Thief->GetController());
		if (!TestNotNull(TEXT("authority handles the thief"), AI)) return false;
		const int32 Before = AI->StealOrders;
		TestFalse(TEXT("cannot steal through the other player's sight"),
			AEIPlayerController::StealOrder(Thief, bGuest ? HostMark : GuestMark, false));
		TestEqual(TEXT("unseen victim gets no order"), AI->StealOrders, Before);
		AEIUnit* Visible = bGuest ? GuestMark : HostMark;
		Visible->SetScriptHidden(true);
		TestFalse(TEXT("script-hidden takes priority"), AEIPlayerController::StealOrder(Thief, Visible, false));
		Visible->SetScriptHidden(false);
		Visible->SetShotHidden(true);
		TestFalse(TEXT("a hidden shot blocks the order"), AEIPlayerController::StealOrder(Thief, Visible, false));
		Visible->SetShotHidden(false);
		Visible->SnapFogFade();
		TestTrue(TEXT("can steal from the unit seen by this player"), AEIPlayerController::StealOrder(Thief, Visible, false));
		TestEqual(TEXT("one allowed order"), AI->StealOrders, Before + 1);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHireSpellControllerTest, "CursedLands.Coop.Guest.HireSpellController",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHireSpellControllerTest::RunTest(const FString& Parameters)
{
	FEIPartyPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this) || !Fix.Hire(*this)) return false;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(Fix.World);
	auto* First = Fix.Spawn();
	auto* Second = Fix.Spawn();
	if (!TestTrue(TEXT("spells and two targets"), Spells && First && Second)) return false;
	const auto Pet = [&](AEIUnit* Target)
	{
		Target->Stats.TameSkills = 5;
		for (int32 Stage = 1; Stage <= 3; ++Stage)
			if (!TestTrue(TEXT("each cast advances one stage"),
				Spells->Tame(Fix.GuestHire, Target, 100.0f) && Target->TameStage == Stage)) return false;
		return TestTrue(TEXT("the pet is now a player unit"), Target->bPlayerUnit && Target->bPet);
	};
	Spells->Apply(Fix.GuestHire, TEXT("vision_fog"), First, First->GetActorLocation());
	TestTrue(TEXT("a guest hire casts on the guest's map"), Spells->VisionFogOpenFor(2));
	TestFalse(TEXT("no guest overlay on the host's map"), Spells->VisionFogOpenFor(0));
	if (!Pet(First)) return false;
	TestEqual(TEXT("a guest hire tames for the guest"), Fix.Session->PartyOwnerOf(First), int64(2));

	Fix.GuestPeer->Admitted = false;
	TestEqual(TEXT("the host commands the loan"), EICoopCommand::Commander(Fix.GuestHire), int64(0));
	Spells->Apply(Fix.GuestHire, TEXT("vision_fog"), Second, Second->GetActorLocation());
	TestTrue(TEXT("the loan opens the host's view without replacing the guest's"), Spells->VisionFogOpenFor(0)
		&& Spells->VisionFogOpenFor(2));
	if (!Pet(Second)) return false;
	Fix.GuestPeer->Admitted = true;
	TestEqual(TEXT("the first pet returns with its owner"), EICoopCommand::Commander(First), int64(2));
	TestEqual(TEXT("the pet tamed during the loan stays with its tamer's commander"), EICoopCommand::Commander(Second), int64(0));
	return !HasAnyErrors();
}

// AUD-bba1c6f: the Field of Vision a guest's hero casts opens on that guest's seat. Before, every cast opened the host's
// and drew there.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestVisionSeatTest, "CursedLands.Coop.Guest.VisionOpensOnTheCastersSeat",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIGuestVisionSeatTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(Fix.World);
	if (!TestNotNull(TEXT("the spells"), Spells)) return false;
	const auto Spawn = [&Fix](double X, bool bParty)
	{
		const FTransform At(FVector(X, 0.0, 200.0));
		AEIUnit* Unit = Fix.World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return (AEIUnit*)nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = bParty;
		Unit->Side = bParty ? 0 : 1;
		Unit->FinishSpawning(At);
		Unit->Body.empty = true;
		Unit->HP = Unit->Stats.MaxHP = 1000.0f;
		return Unit;
	};
	AEIUnit* HostHero = Spawn(0.0, true);
	AEIUnit* GuestHero = Spawn(500.0, true);
	AEIUnit* Target = Spawn(2000.0, false);
	if (!TestTrue(TEXT("two heroes and a target"), HostHero && GuestHero && Target)) return false;
	auto& A = Fix.Auth();
	A.Guests.FindOrAdd(2);
	A.Gameplay->Entities.Add(7, TWeakObjectPtr<AEIUnit>(GuestHero));
	A.Gameplay->EntityForUnit.Add(TWeakObjectPtr<AEIUnit>(GuestHero), 7);
	A.Gameplay->OwnerEntity.Add(2, 7);
	const auto DrawnHere = [&Fix]
	{
		int32 Found = 0;
		for (TActorIterator<AActor> It(Fix.World); It; ++It) Found += It->Tags.Contains(TEXT("EIVisionFog")) ? 1 : 0;
		return Found;
	};
	Spells->Apply(GuestHero, TEXT("vision_fog"), Target, Target->GetActorLocation());
	TestTrue(TEXT("the guest's cast opens the guest's"), Spells->VisionFogOpenFor(2));
	TestFalse(TEXT("and not the host's (before: it did)"), Spells->VisionFogOpenFor(0));
	TestEqual(TEXT("nothing is drawn on the host's map"), DrawnHere(), 0);
	Spells->Apply(HostHero, TEXT("vision_fog"), Target, Target->GetActorLocation());
	TestTrue(TEXT("the host's cast opens the host's"), Spells->VisionFogOpenFor(0));
	TestEqual(TEXT("which is drawn there"), DrawnHere(), 1);
	TestTrue(TEXT("beside the guest's"), Spells->VisionFogOpenFor(2));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestConstrPartyTest, "CursedLands.Coop.Guest.ConstructorLimitsOfTheActingPlayer",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// AUD-fa97d67 (session.gd 3853-3862, 3966-3974): the constructor's limits are the requesting player's heroes and
// companions; a stronger host hero beside a weak guest does not lift them.
bool FEIGuestConstrPartyTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	UEICampSubsystem* Camp = UEICampSubsystem::Get(Fix.World);
	if (!TestNotNull(TEXT("the camp"), Camp)) return false;
	const auto SpawnHero = [&]() -> AEIUnit*
	{
		FEIUnitSpawn Row;
		Row.Prototype = TEXT("Human Hero");
		const auto Stats = Fix.Data->UnitStats(Row.Prototype);
		Row.Template = Stats.Figure;
		Row.Complexion = Stats.Complexion;
		Row.Texture = TEXT("default0");
		return AEIPlayGameMode::SpawnUnitIn(Fix.World, Row, true);
	};
	AEIUnit* HostHero = SpawnHero();
	AEIUnit* GuestHero = SpawnHero();
	if (!TestTrue(TEXT("two heroes"), HostHero && GuestHero)) return false;
	HostHero->Stats.MaxMana = 400.0f;  HostHero->Stats.Intel = 25.0f;   // a strong stamina pool
	GuestHero->Stats.MaxMana = 10.0f;  GuestHero->Stats.Intel = 25.0f;  // a weak one
	Fix.Mode->Party.Add(HostHero);
	auto& A = Fix.Auth();
	A.Guests.FindOrAdd(2);
	A.Gameplay->Entities.Add(7, TWeakObjectPtr<AEIUnit>(GuestHero));
	A.Gameplay->EntityForUnit.Add(TWeakObjectPtr<AEIUnit>(GuestHero), 7);
	A.Gameplay->OwnerEntity.Add(2, 7);
	const FEICharacterView Guest = EICharacterView::FromNative(GuestHero), Host = EICharacterView::FromNative(HostHero);
	const auto Units = [](const FEICharacterView& V) { return int32(V.Stats.MaxMana / (25.0f / V.Stats.Intel)); };
	if (!TestTrue(TEXT("precondition: the host hero is the stronger"), Units(Host) > Units(Guest) && Units(Guest) > 0)) return false;

	Camp->Acting = GuestHero;  // the guest's order runs in its own scope (UEICampSubsystem::ActingScope)
	Camp->bActing = true;
	const TArray<AEIUnit*> Party = Camp->ConstrParty();
	TestTrue(TEXT("the constructor's party is the acting player's hero alone"), Party.Num() == 1 && Party[0] == GuestHero);
	const ei::spells::Limits Limits = Camp->PartyLimits(TEXT("healing{e1}"));
	TestEqual(TEXT("its stamina limit is the guest's, not the host hero's (before: the combined roster's best)"), Limits.stamina, Units(Guest));
	Camp->bActing = false;
	Camp->Acting = nullptr;
	return !HasAnyErrors();
}
// AUD-13463fe: SideQuests._lmp_complete pays every player in the game into its own purse; a guest kept only for its
// return (disconnected) takes nothing, a guest at its own base is credited on its return.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpHandInPayeesTest, "CursedLands.Coop.Lmp.HandInPaysConnectedPlayersOnly",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpHandInPayeesTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	UEILmpSubsystem* Lmp = Fix.Game->GetSubsystem<UEILmpSubsystem>();
	if (!TestNotNull(TEXT("the LMP subsystem"), Lmp)) return false;
	ON_SCOPE_EXIT
	{
		Lmp->GuestCharacters.Reset();
		Lmp->AtPrivateBase.Reset();
		Lmp->BaseCredits.Reset();
		Lmp->Purses.Reset();
	};
	// Guest 1 is connected with a purse of its own; guest 2 is a cached character no one plays now (a disconnected
	// guest's kept hero); guest 3 will be away at a base of its own.
	{
		auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
		Peer->Handle = ei::cooprost::Connection{101};
		Peer->Owner = ei::cooprost::Owner{1};
		Peer->Admitted = true;
		Fix.Auth().Peers.Add(MoveTemp(Peer));
		FEICoopSessionGuest& One = Fix.Auth().Guests.FindOrAdd(1);
		One.bOwnPurse = true;
		One.Money = 0;
	}
	Lmp->GuestCharacters.Add(2, ei::lmp::Character());
	Fix.GS->Money = 0;

	// 600 gold and 300 experience between the host and one connected guest: 300 and 150 each.
	Lmp->PayAll(*Fix.Mode, 600, 300.0f);
	TestEqual(TEXT("each player's share counts the host and the connected guest only (before: the orphan too)"), Lmp->LastHandInShare, 300);
	TestEqual(TEXT("one player was paid"), Lmp->HandInsPaid, 1);
	TestEqual(TEXT("the host took its share"), Fix.GS->Money, 300);
	TestEqual(TEXT("the connected guest's own purse took its share"), Fix.Auth().Guests.FindChecked(1).Money, 300);
	TestEqual(TEXT("the orphan's purse took nothing (before: it was paid)"), Lmp->PurseOf(2), 0);

	// A guest away at its own base: the reward waits as a credit on the character it brings back.
	Lmp->GuestCharacters.Add(3, ei::lmp::Character());
	Lmp->AtPrivateBase.Add(3);
	Lmp->PayAll(*Fix.Mode, 600, 300.0f);
	TestEqual(TEXT("three players share it now"), Lmp->LastHandInShare, 200);
	TestEqual(TEXT("one more held for the player at its base"), Lmp->HandInsHeld, 1);
	const ei::lmp::HandInCredit* Credit = Lmp->BaseCredits.Find(3);
	if (TestNotNull(TEXT("the base guest's credit (before: none)"), Credit))
	{
		TestEqual(TEXT("its money"), Credit->money, 200);
		TestEqual(TEXT("its experience"), Credit->exp, 100.0f);
	}
	TestEqual(TEXT("the connected guest took the second share"), Fix.Auth().Guests.FindChecked(1).Money, 500);
	TestEqual(TEXT("the orphan still took nothing"), Lmp->PurseOf(2), 0);
	TestEqual(TEXT("the host's second share"), Fix.GS->Money, 500);
	return !HasAnyErrors();
}

// PAR-48a629c (coop_progress.gd _credit_var): a joiner credited a quest objective through the quest rule (in step, not
// clean or present) also gets the parent quest at the host's value while the host has it open (above the joiner's,
// below 2). A finished quest is not brought along.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestJoinerQuestCreditTest, "CursedLands.Coop.Guest.ObjectiveCreditBringsTheHostsQuest",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuestJoinerQuestCreditTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	UEIScriptSubsystem* Script = Fix.World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestNotNull(TEXT("the script subsystem"), Script)) return false;
	Fix.Mode->Map = Fix.World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("a map for the script"), Fix.Mode->Map.Get())) return false;
	Fix.Mode->CurrentZone = TEXT("gz1g");
	Fix.Mode->CurrentMap = Fix.Mode->CurrentMob = TEXT("zone1");
	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (I * 8)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Fix.Mode->Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("the native script VM starts"), Script->Start(Fix.Mode->Map, {}, {}))) return false;

	auto& A = Fix.Auth();
	FEICoopSessionGuest& Joiner = A.Guests.Add(5);
	Joiner.bOwnPurse = true;
	Joiner.Name = TEXT("Joiner");
	Joiner.Joiner.inSync = true;     // in step with the host's story, but not clean and not present: the quest branch
	Joiner.Joiner.clean = false;
	Joiner.Joiner.present = false;
	Joiner.Joiner.active = true;

	Script->SetVar("q.gz1g.q0g", 1.0f);       // the host has the quest open
	Script->SetVar("q.gz1g.q0g.1", 1.0f);     // and has just reached its first objective
	Script->SetVar("q.gz1g.q1g", 2.0f);       // a quest the host finished
	Script->SetVar("q.gz1g.q1g.1", 1.0f);     // one of its objectives changes later
	A.LastHostVars.Add(TEXT("q.gz1g.q0g"), 1.0f);   // the two quests themselves are not news for this pass
	A.LastHostVars.Add(TEXT("q.gz1g.q1g"), 2.0f);
	Fix.Session->CreditGuests(*Fix.Mode);

	TestEqual(TEXT("the objective is credited"), Joiner.Vars.FindRef(TEXT("q.gz1g.q0g.1")), 1.0f);
	TestEqual(TEXT("with the host's open quest (before: the objective alone)"), Joiner.Vars.FindRef(TEXT("q.gz1g.q0g")), 1.0f);
	TestEqual(TEXT("the quest is a credit of the package too"), Joiner.Credits.FindRef(TEXT("q.gz1g.q0g")), 1.0f);
	TestEqual(TEXT("control: an objective of a finished quest is credited"), Joiner.Vars.FindRef(TEXT("q.gz1g.q1g.1")), 1.0f);
	TestFalse(TEXT("but its finished quest is not brought along"), Joiner.Vars.Contains(TEXT("q.gz1g.q1g")));
	return !HasAnyErrors();
}

// PAR-e9ba709 (coop_progress.gd _settle: e.active and e.in_sync): a joiner that left the session is credited no
// campaign quest item. detach() keeps inSync, so the quest-item rule must look at active as the variable and the
// side-quest rules do (AUD-bf4c5be).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestDetachedQuestItemTest, "CursedLands.Coop.Guest.DetachedJoinerGetsNoQuestItem",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuestDetachedQuestItemTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	const FString Key = TEXT("sackofgold");
	if (!TestTrue(TEXT("sackofgold is a campaign quest item"), UEIGameDataSubsystem::IsQuestItem(Fix.Mode, Key))) return false;
	auto& A = Fix.Auth();
	A.Guests.Add(5);
	A.Guests.Add(6);
	FEICoopSessionGuest& Present = A.Guests.FindChecked(5);
	FEICoopSessionGuest& Gone = A.Guests.FindChecked(6);
	for (FEICoopSessionGuest* G : {&Present, &Gone})
	{
		G->bOwnPurse = true;
		G->Joiner.inSync = G->Joiner.clean = G->Joiner.present = G->Joiner.active = true;
	}
	Present.Name = TEXT("Present");
	Gone.Name = TEXT("Gone");
	ei::coopguest::detach(Gone.Joiner);  // the peer's disconnect (RemovePeer -> ei::coopguest::detach)
	if (!TestTrue(TEXT("a detached joiner stays in step but is no longer active"), Gone.Joiner.inSync && !Gone.Joiner.active)) return false;

	Fix.GS->Bag.Add(Key, 1);  // the host picks the campaign's quest item up
	Fix.Session->CreditGuests(*Fix.Mode);
	TestEqual(TEXT("control: the joiner still in the session is credited the item"), Present.QuestItems.FindRef(Key), 1);
	TestEqual(TEXT("and it is a credit of its package"), Present.CreditedQuestItems.FindRef(Key), 1);
	TestFalse(TEXT("the disconnected joiner is credited nothing (before: the item)"), Gone.QuestItems.Contains(Key));
	TestFalse(TEXT("and no credit is recorded for it"), Gone.CreditedQuestItems.Contains(Key));
	return !HasAnyErrors();
}

// CL-1026: a talk's reward goes to its speaker and is copied to every other player's purse, whoever closes the talk.
// The closing player's order has that player's purse standing in the game state; before, its copy went to the stored
// purse, which the end of the order wrote over.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITalkRewardCloserTest, "CursedLands.Coop.Guest.TalkRewardCopyReachesTheCloser",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITalkRewardCloserTest::RunTest(const FString& Parameters)
{
	FEIGuestPurseWorld Fix;
	ON_SCOPE_EXIT { Fix.End(); };
	if (!Fix.Begin(*this)) return false;
	const int32 Sharing = EIOptions::Get("coop_share_loot");
	ON_SCOPE_EXIT { EIOptions::Set("coop_share_loot", Sharing); };
	EIOptions::Set("coop_share_loot", 1);
	auto& A = Fix.Auth();
	for (const int64 Owner : {int64(2), int64(3)})
	{
		auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
		Peer->Handle = ei::cooprost::Connection{uint64(100 + Owner)};
		Peer->Owner = ei::cooprost::Owner{Owner};
		Peer->Admitted = true;
		A.Peers.Add(MoveTemp(Peer));
		A.Guests.FindOrAdd(Owner).bOwnPurse = true;
	}
	auto* Talk = UEIBriefingSubsystem::Get(Fix.World);
	if (!TestTrue(TEXT("three sharing players and the conversations"), Talk && Fix.Session->PlayingCount() == 3)) return false;
	// A stock conversation that pays money and gives or takes no items.
	FString Id;
	int32 Pay = 0;
	for (const ei::DbRow& Row : Fix.Data->Game().db->table("briefings"))
	{
		const ei::talk::Reward R = ei::talk::reward(&Row);
		const FString Name = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
		if (R.money <= 0 || Name.IsEmpty() || !R.giveItems.empty() || !R.takeItems.empty() || Name.Contains(TEXT("merc")) || Name.Contains(TEXT("."))) continue;
		Id = Name;
		Pay = R.money;
		break;
	}
	if (!TestTrue(TEXT("a stock conversation with a money reward"), Pay > 0)) return false;

	const FString Arrows = TEXT("arrow.steel");
	const auto Reset = [&]
	{
		Fix.GS->Money = 70;
		Fix.GS->Bag.Reset();
		for (const int64 Owner : {int64(2), int64(3)})
		{
			A.Guests.FindChecked(Owner).Money = 30;
			A.Guests.FindChecked(Owner).Bag.Reset();
		}
	};
	const auto Purses = [&](const FString& Label, int32 Money, int32 Count)
	{
		TestEqual(Label + TEXT(": the host's purse stands again"), A.ActivePurse, int64(-1));
		TestEqual(Label + TEXT(": the host's money"), Fix.GS->Money, 70 + Money);
		TestEqual(Label + TEXT(": the host's arrows"), Fix.GS->Bag.FindRef(Arrows), Count);
		for (const int64 Owner : {int64(2), int64(3)})
		{
			TestEqual(FString::Printf(TEXT("%s: player %lld's money"), *Label, Owner), A.Guests.FindChecked(Owner).Money, 30 + Money);
			TestEqual(FString::Printf(TEXT("%s: player %lld's arrows"), *Label, Owner), A.Guests.FindChecked(Owner).Bag.FindRef(Arrows), Count);
		}
	};
	for (const int64 Speaker : {int64(0), int64(2), int64(3)})
		for (const int64 Closer : {int64(0), int64(2)})
		{
			const FString Label = FString::Printf(TEXT("%lld speaks, %lld closes"), Speaker, Closer);
			Reset();
			{
				// Order::DialogDone runs inside its player's purse (EICoopGuestHost.cpp); the host's own close too.
				FEICoopPurseScope Order(Fix.Session, Closer, false);
				Talk->Active = TEXT("b.elder.") + Id;
				Talk->SpeakerOwner = Speaker;
				Talk->DoneBy(Closer, Talk->Active);
			}
			TestTrue(Label + TEXT(": the talk ended"), Talk->ActiveVar().IsEmpty());
			Purses(Label, Pay, 0);
			// Items a reward gives take the same way.
			Reset();
			{
				FEICoopPurseScope Order(Fix.Session, Closer, false);
				FEICoopPurseScope Found(Fix.Session, Speaker, true);
				Fix.GS->Bag.FindOrAdd(Arrows) += 5;
			}
			Purses(Label + TEXT(" (items)"), 0, 5);
		}
	return !HasAnyErrors();
}

#endif
