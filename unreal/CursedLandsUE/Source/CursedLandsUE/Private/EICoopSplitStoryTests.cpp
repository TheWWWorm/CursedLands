#if WITH_DEV_AUTOMATION_TESTS
// GitHub #314 stage 2 (owner Q-93): while a guest visits the base alone, the base's story scripts stay frozen: no
// script pass, no story event, no snippet, so no quest step or briefing happens there. Thawed, the script runs as it
// would have (the start statement once, on its first pass).
#include "EICampaignSubsystem.h"
#include "EICoopInternal.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EILmp.h"
#include "EIGameEngine.h"
#include "Misc/App.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EILmpWorlds.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIBriefings.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
std::unique_ptr<ei::Terrain> SplitStoryTerrain()
{
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(24, 0); Put(28, 64);
	return ei::arena::courtyardHeader(std::move(Header), false);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSplitStoryFrozenTest, "CursedLands.Coop.Split.StoryFrozen",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopSplitStoryFrozenTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Script = World->GetSubsystem<UEIScriptSubsystem>();
	if (!TestTrue(TEXT("map and script"), Map && Script)) return false;
	ei::Mob Mob;
	// The zone's start: a story variable set on the script's first pass.
	Mob.scriptText = "WorldScript\n(\nGSSetVar(0,\"gh314.started\",1)\n)\n";
	Map->InitializeQueryFixture(SplitStoryTerrain(), Mob, {});
	if (!TestTrue(TEXT("a level script loads"), Script->Start(Map, {}, {}))) return false;
	Script->SetStoryFrozen(true);
	for (int32 I = 0; I < 5; ++I) Script->Tick(0.055f);
	Script->RunDeploySteps();  // a zone entry's five script steps (CL-610)
	TestFalse(TEXT("a frozen base's script does not start"), Script->HasStarted());
	TestEqual(TEXT("and runs no pass"), Script->PassesRun(), 0);
	TestEqual(TEXT("its start-up story stays unplayed"), Script->Var("gh314.started"), 0.0f);
	FString Errors;
	TestFalse(TEXT("a snippet is refused"), Script->RunSnippet(TEXT("GSSetVar(0,\"gh314.snippet\",1)"), &Errors, true));
	TestEqual(TEXT("and writes nothing"), Script->Var("gh314.snippet"), 0.0f);
	Script->FireEvent("#OnBriefingComplete", 0.0f, "gh314");
	TestEqual(TEXT("an event changes nothing"), Script->Var("gh314.started"), 0.0f);
	// Control: thawed (the party together again), the same script starts and plays its start once.
	Script->SetStoryFrozen(false);
	for (int32 I = 0; I < 3; ++I) Script->Tick(0.055f);
	TestTrue(TEXT("thawed, the script starts"), Script->HasStarted());
	TestTrue(TEXT("and runs its passes"), Script->PassesRun() > 0);
	TestEqual(TEXT("its start-up story plays"), Script->Var("gh314.started"), 1.0f);
	TestTrue(TEXT("snippets run again"), Script->RunSnippet(TEXT("GSSetVar(0,\"gh314.snippet\",1)"), nullptr, true));
	TestEqual(TEXT("and write"), Script->Var("gh314.snippet"), 1.0f);
	return !HasAnyErrors();
}
// GitHub #314 stage 2, step 3's ground: a guest's base is held beside the host's zone the way LmpTravel holds its
// bases (EILmpWorlds). Every base village of the open campaign (bz*, not LMP's *mpg) builds headless with its units
// and script, steps on its own and is released, the player's world untouched.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSplitHeldCampaignBaseTest, "CursedLands.Coop.Split.HeldCampaignBase",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopSplitHeldCampaignBaseTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	UWorld* Player = Game->GetWorld();
	const int32 Contexts = GEngine->GetWorldContexts().Num();
	TArray<FString> Bases;
	for (const ei::daylight::Zone& Z : ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones)
	{
		const FString Id = UTF8_TO_TCHAR(Z.id.c_str());
		if (Id.StartsWith(TEXT("bz"), ESearchCase::IgnoreCase) && !Id.EndsWith(TEXT("mpg"), ESearchCase::IgnoreCase)) Bases.AddUnique(Id.ToLower());
	}
	if (!TestTrue(*FString::Printf(TEXT("the campaign has base villages (%d)"), Bases.Num()), Bases.Num() > 0)) return false;
	for (const FString& Base : Bases)
	{
		FString Error;
		UWorld* Sub = EILmpWorlds::Create(*Game, Base, Error);
		if (!TestNotNull(*FString::Printf(TEXT("%s held (%s)"), *Base, *Error), Sub)) continue;
		ON_SCOPE_EXIT { EILmpWorlds::Release(Sub); };
		AEIPlayGameMode* Mode = EILmpWorlds::ModeOf(Sub);
		if (!TestTrue(*FString::Printf(TEXT("%s: its map and units"), *Base), Mode && Mode->Map && Mode->Units.Num() > 0)) continue;
		int64 Before = -1, After = -1;
		for (const AEIUnit* U : Mode->Units)
			if (U) Before = FMath::Max(Before, U->LastNotedStep());
		for (int32 I = 0; I < 120; ++I) EILmpWorlds::Step(*Sub, ei::play::LogicTick);
		for (const AEIUnit* U : Mode->Units)
			if (U) After = FMath::Max(After, U->LastNotedStep());
		AddInfo(FString::Printf(TEXT("%s: %d units, steps %lld -> %lld"), *Base, Mode->Units.Num(), Before, After));
		TestTrue(*FString::Printf(TEXT("%s: its units step"), *Base), After > Before);
		const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(Mode);
		TestTrue(*FString::Printf(TEXT("%s: its script started"), *Base), Script && Script->HasStarted());
		TestTrue(*FString::Printf(TEXT("%s: the player's world is still the game's"), *Base), Game->GetWorld() == Player);
		EILmpWorlds::Release(Sub);
		TestEqual(*FString::Printf(TEXT("%s: released"), *Base), GEngine->GetWorldContexts().Num(), Contexts);
	}
	return !HasAnyErrors();
}
// GitHub #314 stage 2, step 3: the base a guest visits alone is the campaign's base as the party left it. A held base
// is stored like a zone the party leaves (EILmpWorlds::Persist), rebuilt from that stored state (CreateStored) with
// its residents where they were, frozen: no script pass, the session's hour. A thawed rebuild runs its script again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignHeldBaseRoundTripTest, "CursedLands.Campaign.Travel.HeldBaseRoundTrip",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignHeldBaseRoundTripTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	UWorld* Session = Game->GetWorld();
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(Session);
	const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(Session);
	if (!TestTrue(TEXT("the session's campaign and clock"), Campaign && Clock)) return false;
	// A base the campaign has not stored yet; the test forgets what it stores.
	FString Base;
	for (const ei::daylight::Zone& Z : ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones)
	{
		const FString Id = FString(UTF8_TO_TCHAR(Z.id.c_str())).ToLower();
		if (Base.IsEmpty() && Id.StartsWith(TEXT("bz")) && !Id.EndsWith(TEXT("mpg")) && !Campaign->HasZone(Id)) Base = Id;
	}
	if (!TestFalse(TEXT("an unstored base village"), Base.IsEmpty())) return false;
	ON_SCOPE_EXIT { Campaign->ForgetZone(Base); };

	FString Error;
	UWorld* Fresh = EILmpWorlds::Create(*Game, Base, Error);
	if (!TestNotNull(*FString::Printf(TEXT("%s held fresh (%s)"), *Base, *Error), Fresh)) return false;
	ON_SCOPE_EXIT { EILmpWorlds::Release(Fresh); };
	AEIPlayGameMode* Mode = EILmpWorlds::ModeOf(Fresh);
	AEIUnit* Resident = nullptr;
	for (AEIUnit* U : Mode ? Mode->Units : TArray<TObjectPtr<AEIUnit>>())
		if (!Resident && U && !U->bPlayerUnit && U->IsAlive() && U->SpawnIndex >= 0 && U->MercNumber < 0 && !U->bRosterUnit) Resident = U;
	if (!TestNotNull(TEXT("a resident"), Resident)) return false;
	const int32 Index = Resident->SpawnIndex;
	const int32 Residents = Mode->Units.Num();
	Resident->TeleportTo(Resident->GetActorLocation() + FVector(400.0f, 250.0f, 0.0f), Resident->GetActorRotation(), false, true);
	const FVector Moved = Resident->GetActorLocation();
	if (!TestTrue(TEXT("the held base is stored as the party would leave it"), EILmpWorlds::Persist(*Fresh))) return false;
	EILmpWorlds::Release(Fresh);
	TestTrue(TEXT("the campaign has it"), Campaign->HasZone(Base));

	const auto Rebuild = [&](bool bFrozen) -> UWorld*
	{
		UEISaveGame* Stored = Campaign->StoredZone(Base);
		if (!TestNotNull(TEXT("its stored state"), Stored)) return nullptr;
		UWorld* Held = EILmpWorlds::CreateStored(*Game, Base, *Stored, bFrozen, Error);
		TestNotNull(*FString::Printf(TEXT("%s rebuilt %s (%s)"), *Base, bFrozen ? TEXT("frozen") : TEXT("thawed"), *Error), Held);
		return Held;
	};
	UWorld* Held = Rebuild(true);
	if (!Held) return false;
	ON_SCOPE_EXIT { EILmpWorlds::Release(Held); };
	AEIPlayGameMode* HeldMode = EILmpWorlds::ModeOf(Held);
	const AEIUnit* Back = nullptr;
	for (const AEIUnit* U : HeldMode ? HeldMode->Units : TArray<TObjectPtr<AEIUnit>>())
		if (U && U->SpawnIndex == Index) Back = U;
	if (!TestNotNull(TEXT("the resident is there again"), Back)) return false;
	TestTrue(*FString::Printf(TEXT("where it was left (%.0f cm away)"), FVector::Dist2D(Back->GetActorLocation(), Moved)),
		FVector::Dist2D(Back->GetActorLocation(), Moved) < 50.0f);
	TestEqual(TEXT("no resident doubled or lost"), HeldMode->Units.Num(), Residents);
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(HeldMode);
	if (!TestNotNull(TEXT("its script"), Script)) return false;
	TestTrue(TEXT("its story frozen"), Script->StoryFrozen());
	const int32 Passes = Script->PassesRun();
	for (int32 I = 0; I < 30; ++I) EILmpWorlds::Step(*Held, ei::play::LogicTick);
	TestEqual(TEXT("a frozen base runs no script pass"), Script->PassesRun(), Passes);
	TestEqual(TEXT("its hour is the session's"), Script->WorldHour, Clock->WorldHour);
	TestTrue(TEXT("stored again when the guest leaves"), EILmpWorlds::Persist(*Held));
	EILmpWorlds::Release(Held);

	// Control: the same stored base thawed (the whole party there) runs its script.
	UWorld* Thawed = Rebuild(false);
	if (!Thawed) return false;
	ON_SCOPE_EXIT { EILmpWorlds::Release(Thawed); };
	UEIScriptSubsystem* Running = UEIScriptSubsystem::Get(EILmpWorlds::ModeOf(Thawed));
	const int32 Before = Running ? Running->PassesRun() : 0;
	for (int32 I = 0; I < 30; ++I) EILmpWorlds::Step(*Thawed, ei::play::LogicTick);
	TestTrue(TEXT("thawed, its script runs"), Running && !Running->StoryFrozen() && Running->PassesRun() > Before);
	return !HasAnyErrors();
}
// GitHub #314 stage 2, step 4 (owner, Q-86/Q-93): outside LMP a guest goes alone from the host's zone to the allod's
// stored base and back, the host staying. To the base: its hero leaves the session's world, the base is rebuilt from
// its stored state with its story frozen and stepped beside it (UEILmpSubsystem::Tick outside LMP), the party is
// split, so nothing is saved and the party's exits wait. Back: the guest is in the host's zone again, the base is
// stored as it is (no guest hero in it) and let go after the frame's steps.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSplitLoadForgetsAbandonedTest, "CursedLands.Coop.Split.LoadForgetsAbandonedHeroes",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopSplitLoadForgetsAbandonedTest::RunTest(const FString& Parameters)
{
	// Owner Q-97: loading a save restores it exactly. Every guest carries its hero into the load (CarryGuestHeroes);
	// a guest the save knows takes nothing of it, whichever kind its row is: matched (the row's hero), the other purse
	// kind or no hero in the row (before: both kept the abandoned hero, which also blocked the save's offer).
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen()) {Game = Context.World()->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
	if (!TestTrue(TEXT("no session running"), Session && !Session->Authority)) return false;
	const bool bMenuWas = EICoopSessionIdentity::MenuSession();
	EICoopSessionIdentity::SetMenuSession(true);
	auto State = MakeShared<FEICoopSessionAuthority>();
	Session->Authority = State;
	ON_SCOPE_EXIT
	{
		Session->Authority.Reset();
		EICoopSessionIdentity::SetMenuSession(bMenuWas);
	};
	auto* Save = NewObject<UEISaveGame>();
	const auto Guest = [&](int64 Owner, const TCHAR* Name, bool bOwnPurse, bool bInSave, bool bRowCampaign, bool bRowHero)
	{
		auto& G = State->Guests.Add(Owner);
		G.Name = Name;
		G.bOwnPurse = bOwnPurse;
		FEISavedUnit Abandoned;
		Abandoned.MaxHP = 13.0f;  // the abandoned timeline's hero
		State->CarriedHeroes.Add(Owner, Abandoned);
		if (!bInSave) return;
		auto& Row = Save->CoopGuests.AddDefaulted_GetRef();
		Row.Key = FString(Name).ToLower();
		Row.Name = Name;
		Row.bCampaignPurse = bRowCampaign;
		Row.bHero = bRowHero;
		Row.Hero.MaxHP = 77.0f;  // the save's
	};
	Guest(1, TEXT("Matched"), true, true, false, true);
	Guest(2, TEXT("OtherPurse"), true, true, true, true);
	Guest(3, TEXT("NoHero"), false, true, true, false);
	Guest(4, TEXT("Stranger"), true, false, false, false);
	Session->RestoreGuestCheckpoints(*Save);
	const FEISavedUnit* Matched = State->CarriedHeroes.Find(1);
	TestTrue(TEXT("a matched guest gets the save's hero"), Matched && Matched->MaxHP == 77.0f);
	TestFalse(TEXT("a guest whose row is the other purse kind keeps nothing of the abandoned timeline"), State->CarriedHeroes.Contains(2));
	TestTrue(TEXT("and its saved row waits for the offer"), State->SavedGuests.Contains(TEXT("otherpurse")));
	TestFalse(TEXT("a guest whose row has no hero keeps nothing of it either"), State->CarriedHeroes.Contains(3));
	const FEISavedUnit* Stranger = State->CarriedHeroes.Find(4);
	TestTrue(TEXT("a player the save does not know keeps what it has"), Stranger && Stranger->MaxHP == 13.0f);
	// AUD-087e870: the other direction. A guest with its own purse goes into the host's save with what it holds, and
	// the row of the player the load did not find goes along for its rejoin.
	State->Guests.Reset();
	State->CarriedHeroes.Reset();
	auto& Own = State->Guests.Add(5);
	Own.Name = TEXT("Writer");
	Own.bOwnPurse = true;
	Own.Money = 321;
	Own.Bag.Add(TEXT("potion"), 2);
	Own.Credits.Add(TEXT("q.gz1g.writer"), 1.0f);
	auto* Written = NewObject<UEISaveGame>();
	Session->SaveGuestCheckpoints(*Written);
	const FEISavedCoopGuest* Own2 = Written->CoopGuests.FindByPredicate([](const FEISavedCoopGuest& R) { return R.Key == TEXT("writer"); });
	if (TestNotNull(TEXT("the connected guest has a row in the host's save (before: none)"), Own2))
	{
		TestEqual(TEXT("its purse"), Own2->Money, 321);
		TestEqual(TEXT("its bag"), Own2->Bag.FindRef(TEXT("potion")), 2);
		TestEqual(TEXT("its credits"), Own2->Credits.FindRef(TEXT("q.gz1g.writer")), 1.0f);
	}
	// CL-1070: a class hero's player owns its companion and pet too. Its row ended before them, so after a load they
	// were the host's. Both kinds of guest, connected at the load and coming back later.
	State->SavedGuests.Reset();
	const FGuid Pets[] = {FGuid(1, 0, 0, 70), FGuid(2, 0, 0, 70)};
	for (int64 Owner : {int64(6), int64(7)})
	{
		auto& G = State->Guests.Add(Owner);
		G.Name = Owner == 6 ? TEXT("PurseGuest") : TEXT("ClassGuest");
		G.bOwnPurse = Owner == 6;
		auto& Hero = State->CarriedHeroes.Add(Owner);
		Hero.Prototype = TEXT("Human Hero");
		Hero.MaxHP = 50.0f;
		State->MercOwners.Add(int32(Owner) + 10, Owner);
		State->PetOwners.Add(Pets[Owner - 6], Owner);
	}
	auto* Followed = NewObject<UEISaveGame>();
	Session->SaveGuestCheckpoints(*Followed);
	const auto Owners = [&](const TCHAR* When)
	{
		for (int64 Owner : {int64(6), int64(7)})
		{
			const FString Who = FString(Owner == 6 ? TEXT("own purse, ") : TEXT("class hero, ")) + When;
			TestEqual(Who + TEXT(": its companion is its own (class hero before: the host's)"), State->MercOwners.FindRef(int32(Owner) + 10), Owner);
			TestEqual(Who + TEXT(": its pet too"), State->PetOwners.FindRef(Pets[Owner - 6]), Owner);
		}
	};
	Session->RestoreGuestCheckpoints(*Followed);
	Owners(TEXT("connected at the load"));
	State->Guests.Reset();
	State->CarriedHeroes.Reset();
	Session->RestoreGuestCheckpoints(*Followed);
	TestTrue(TEXT("nobody is here: the followers are lent to the host"), State->MercOwners.IsEmpty() && State->PetOwners.IsEmpty());
	Session->AdoptSavedClassHero(7, TEXT("classguest"), TEXT("ClassGuest"), false);
	TestTrue(TEXT("the class hero is taken up again"), State->CarriedHeroes.Contains(7));
	FEICoopSessionAuthority::FPeer Back;
	Back.Owner = ei::cooprost::Owner{6};
	Back.Brought = MakeShared<FEICoopGuestBring>();
	Session->ApplyBring(Back, 6, TEXT("PurseGuest"));
	Owners(TEXT("back after the load"));
	TestNotNull(TEXT("the absent player's row stays for its rejoin"),
		Written->CoopGuests.FindByPredicate([](const FEISavedCoopGuest& R) { return R.Key == TEXT("otherpurse"); }));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopSplitGuestBaseTripTest, "CursedLands.Coop.Split.GuestBaseTrip",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopSplitGuestBaseTripTest::RunTest(const FString& Parameters)
{
	using ei::coopguest::SoloTrip;
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
	auto* Lmp = Game->GetSubsystem<UEILmpSubsystem>();
	if (!TestTrue(TEXT("no session running, no LMP"), Session && !Session->Authority && Lmp && !Lmp->Active())) return false;
	UWorld* World = Game->GetWorld();
	AEIPlayGameMode* WorldMode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(World);
	if (!TestTrue(TEXT("the session's world, its mode and campaign"), WorldMode && WorldMode->Map && Campaign)) return false;
	const FString HostZone = WorldMode->CurrentZone.ToLower();
	// A base village (a "brief" zone) the campaign has not stored yet; the test forgets what it stores.
	FString Base;
	for (const ei::daylight::Zone& Z : ei::daylight::parseCampaign(Data->Game().text("map.txt")).zones)
	{
		const FString Id = FString(UTF8_TO_TCHAR(Z.id.c_str())).ToLower();
		if (Base.IsEmpty() && Z.type == "brief" && Id != HostZone && !Campaign->HasZone(Id)) Base = Id;
	}
	if (!TestFalse(TEXT("an unstored base village"), Base.IsEmpty())) return false;
	ON_SCOPE_EXIT { Campaign->ForgetZone(Base); };
	FString Error;
	{
		UWorld* Fresh = EILmpWorlds::Create(*Game, Base, Error);
		if (!TestNotNull(*FString::Printf(TEXT("%s held to store (%s)"), *Base, *Error), Fresh)) return false;
		TestTrue(TEXT("stored as the party would leave it"), EILmpWorlds::Persist(*Fresh));
		EILmpWorlds::Release(Fresh);
	}
	const auto Present = [&]
	{
		const UEISaveGame* S = Campaign->StoredZone(Base);
		int32 N = 0;
		for (const FEISavedUnit& U : S ? S->Units : TArray<FEISavedUnit>()) N += U.bPresent ? 1 : 0;
		return N;
	};
	const int32 Residents = Present();
	TestTrue(TEXT("its residents are stored"), Residents > 0);

	// The session as the menu runs it over the player's world, with one admitted guest (owner 2) whose hero stands here.
	const bool bMenuWas = EICoopSessionIdentity::MenuSession();
	EICoopSessionIdentity::SetMenuSession(true);
	auto State = MakeShared<FEICoopSessionAuthority>();
	Session->Authority = State;
	ON_SCOPE_EXIT
	{
		Lmp->ReleaseHeldWorlds();
		Session->Authority.Reset();
		EICoopSessionIdentity::SetMenuSession(bMenuWas);
	};
	State->World = World;
	State->Started = true;
	const uint64 WorldKey = EICoopWorldKey(World);
	if (!TestTrue(TEXT("loaded session world"), State->WorldLease.begin(WorldKey + 1000, 1) &&
		State->WorldLease.adopt(1, WorldKey + 1000, WorldKey) && State->WorldLease.complete(WorldKey))) return false;
	auto Primary = MakeShared<FEICoopSessionGameplayState>();
	Primary->Mode = WorldMode;
	Primary->Ready = true;
	Primary->Core = MakeUnique<ei::coop::Authority>(EICoopBridge::Portable(State->Manifest));
	if (!TestTrue(TEXT("its gameplay core"), Primary->Core->begin_world(State->Epoch, TCHAR_TO_UTF8(*HostZone), {0, 0, 100, 100}))) return false;
	State->Gameplay = Primary;
	auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
	Peer->Handle = ei::cooprost::Connection{5};
	Peer->Owner = ei::cooprost::Owner{2};
	Peer->Admitted = true;
	State->Peers.Add(MoveTemp(Peer));
	AEIUnit* Hero = WorldMode->SpawnUnit(WorldMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("a unit to stand for the guest's hero"), Hero)) return false;
	ON_SCOPE_EXIT { if (IsValid(Hero) && !Hero->IsActorBeingDestroyed()) Hero->Destroy(); };
	Primary->Entities.Add(7, Hero);
	Primary->EntityForUnit.Add(Hero, 7);
	Primary->OwnerEntity.Add(2, 7);
	Primary->NextEntity = 8;

	// The rule: an open exit straight to the stored base is the guest's own way there; a closed one, another zone,
	// a fallen hero or a never-stored base is the party's ordinary travel.
	TestEqual(TEXT("an open exit to the stored base"), int32(Session->SoloTripAt(*WorldMode, 2, Hero, Base, true)), int32(SoloTrip::ToBase));
	TestEqual(TEXT("a closed exit"), int32(Session->SoloTripAt(*WorldMode, 2, Hero, Base, false)), int32(SoloTrip::None));
	TestEqual(TEXT("the host's own zone"), int32(Session->SoloTripAt(*WorldMode, 2, Hero, HostZone, true)), int32(SoloTrip::None));
	TestEqual(TEXT("not for the host"), int32(Session->SoloTripAt(*WorldMode, 0, Hero, Base, true)), int32(SoloTrip::None));
	// The one answer the guest's exit ticks, click and stars ask (GuestLeadsExit).
	TestTrue(TEXT("the guest leads out of an open exit to the base"), Session->GuestLeadsExit(*WorldMode, 2, Hero, Base, true));
	TestFalse(TEXT("not out of the party's other open exits"), Session->GuestLeadsExit(*WorldMode, 2, Hero, HostZone, true));
	TestTrue(TEXT("not split yet"), Session->AwayAtBase().IsEmpty() && !EILmp::TripHeld(*WorldMode, false));
	// Owner Q-97: the guest's leave box for the base says that its companions stay with the party; without one, nothing.
	TestTrue(TEXT("no companion, no note"), Session->SoloTripNote(*WorldMode, 2, Hero, Base, true).IsEmpty());
	AEIUnit* Companion = WorldMode->SpawnUnit(WorldMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("a companion"), Companion)) return false;
	ON_SCOPE_EXIT { if (IsValid(Companion) && !Companion->IsActorBeingDestroyed()) Companion->Destroy(); };
	{
		Companion->MercNumber = 7;
		State->MercOwners.Add(7, 2);
		Primary->Entities.Add(Primary->NextEntity, Companion);
		Primary->EntityForUnit.Add(Companion, Primary->NextEntity++);
		TestFalse(TEXT("with a companion the box says it stays"), Session->SoloTripNote(*WorldMode, 2, Hero, Base, true).IsEmpty());
		TestTrue(TEXT("not for the party's other exits"), Session->SoloTripNote(*WorldMode, 2, Hero, HostZone, true).IsEmpty());
	}

	// GH-314 deliberately leaves companions behind. Enter by the actual exit confirmation
	// with a living hire outside the rectangle, not by calling the travel backend directly.
	{
		auto* Day = UEIDaylightSubsystem::Get(WorldMode);
		auto* HostScript = UEIScriptSubsystem::Get(WorldMode);
		if (!TestTrue(TEXT("the host's exit rules"), Day && HostScript)) return false;
		ei::daylight::ZoneExit E;
		E.to = TCHAR_TO_UTF8(*Base);
		E.toExit = 1;
		E.hasRemove = true;
		const float X = float(Hero->GetActorLocation().X) / 100.f, Y = -float(Hero->GetActorLocation().Y) / 100.f;
		E.removeRect[0] = X - 5; E.removeRect[1] = Y - 5; E.removeRect[2] = X + 5; E.removeRect[3] = Y + 5;
		auto Field = Day->Zone;
		Field.exits = {E};
		TGuardValue<ei::daylight::Zone> OneExit(Day->Zone, Field);
		const auto Lock = EILmp::ExitVar(WorldMode, E.to);
		const bool bWasLocked = HostScript->Var(Lock) == 1.f;
		if (bWasLocked) HostScript->SetVar(Lock, 0.f);
		ON_SCOPE_EXIT { if (bWasLocked) HostScript->SetVar(Lock, 1.f); };
		Hero->bPlayerUnit = true;
		Companion->bPlayerUnit = true;
		Companion->SetActorLocation(Hero->GetActorLocation() + FVector(1500, 0, 0));
		if (!TestEqual(TEXT("the hire is outside the party exit"),
			EILmp::PartyExit(WorldMode, Day->Zone, {Hero, Companion}), -1)) return false;
		auto& Exit = State->Guests.FindOrAdd(2).LmpExit;
		Exit.armed = 0;
		Exit.autoExit = -1;
		Session->CheckAloneExits(*WorldMode);
		if (!TestTrue(TEXT("the guest may accept the private base trip"), ei::lmp::answerExit(Exit, 0, true))) return false;
		Session->GuestLeaveExit(*WorldMode, 2, *Hero, 0);
		TestTrue(TEXT("the hire stays with the host"), IsValid(Companion) && !Companion->IsActorBeingDestroyed()
			&& Companion->GetWorld() == World);
	}
	UWorld* Held = Lmp->HeldWorld(Base);
	AEIPlayGameMode* HeldMode = EILmpWorlds::ModeOf(Held);
	const auto Context = State->HeldGameplay.FindRef(Base);
	if (!TestTrue(TEXT("the base is held with its own context"), HeldMode && Context.IsValid() && Context != Primary)) return false;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(HeldMode);
	TestTrue(TEXT("its story frozen"), Script && Script->StoryFrozen());
	TestEqual(TEXT("the guest is placed there"), FString(UTF8_TO_TCHAR(State->LmpOwners.zoneOf(2).c_str())), Base);
	TestTrue(TEXT("its hero left the host's world"), !Primary->OwnerEntity.Contains(2) && (!IsValid(Hero) || Hero->IsActorBeingDestroyed()));
	TestTrue(TEXT("its record travels"), State->CarriedHeroes.Contains(2));
	TestFalse(TEXT("the party is split"), Session->AwayAtBase().IsEmpty());
	TestTrue(TEXT("the party's exits wait"), EILmp::TripHeld(*WorldMode, false));
	TestFalse(TEXT("nothing is saved"), WorldMode->QuickSave());
	// CL-994: the host's keys and ring know it as a guest's do (before: they offered the save), and both may load.
	for (const int64 Player : {int64(0), int64(2)})
	{
		FEIQuickFacts Facts = UEICoopSessionSubsystem::QuickFacts(WorldMode, Player);
		Facts.Permissions = 4 | 8;
		TestEqual(TEXT("the split refuses a save on either seat"), FString(AEICampaignViewController::FieldQuickRefusal(true, Facts)),
			FString(TEXT("The game cannot be saved while a player is away at the base.")));
		TestNull(TEXT("and no load"), AEICampaignViewController::FieldQuickRefusal(false, Facts));
	}
	State->LmpOwners.loaded(2, TCHAR_TO_UTF8(*Base), State->LmpOwners.generationOf(2));
	// Stepped with the session's frame outside LMP, its story frozen.
	const int64 Serial = Context->Serial;
	const int32 Passes = Script ? Script->PassesRun() : 0;
	if (Cast<UEIGameEngine>(GEngine))
	{
		const double Was = FApp::GetDeltaTime();
		ON_SCOPE_EXIT { FApp::SetDeltaTime(Was); };
		for (float Full : {.120f, .060f})
		{
			TGuardValue<float> Frame(UEIGameEngine::FrameSeconds, Full);
			FApp::SetDeltaTime(Full > .1f ? .0649 : .033);
			const double Before = Held->GetRealTimeSeconds();
			Lmp->TickFrame(World);
			TestTrue(TEXT("held world receives the whole session frame"), FMath::Abs(Held->GetRealTimeSeconds() - Before - Full) < .001);
		}
	}
	for (int32 I = 0; I < 20; ++I) Lmp->Tick(World, ei::play::LogicTick);
	TestTrue(*FString::Printf(TEXT("the base runs with the session (%lld -> %lld)"), Serial, Context->Serial), Context->Serial > Serial);
	TestEqual(TEXT("no script pass while frozen"), Script ? Script->PassesRun() : -1, Passes);

	// Back: a unit standing for its hero in the base (as admission deploys it) leaves by an exit.
	AEIUnit* Back = HeldMode->SpawnUnit(HeldMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("a unit for the guest's hero in the base"), Back)) return false;
	Context->Entities.Add(Context->NextEntity, Back);
	Context->EntityForUnit.Add(Back, Context->NextEntity);
	Context->OwnerEntity.Add(2, Context->NextEntity++);
	// Held worlds have no local player controller. The real, commanded hero must still be able to
	// start, renew and release the same stick route as a hero beside the host.
	{
		FEICoopGameplayScope Scope(*State, Context);
		TGuardValue<bool> Playable(Back->bPlayerUnit, true);
		auto* AI = Cast<AEIUnitAI>(Back->GetController());
		if (!TestTrue(TEXT("a living, commanded hero in the held world"),
			AI && Back->IsAlive() && Session->GuestOwnerOf(Back) == 2 && !HeldMode->GetWorld()->GetFirstPlayerController())) return false;
		const FVector From = Back->GetActorLocation();
		ON_SCOPE_EXIT { AI->ScriptStop(); Back->SetActorLocation(From); };
		ei::coop::Command Stick;
		Stick.action = ei::coop::Action::PadWalk;
		Stick.actor = Context->OwnerEntity.FindRef(2);
		Stick.x = 1;
		TestTrue(TEXT("the authority accepts steering while away from the host"),
			EICoopCommand::CanExecute(*HeldMode, Back, nullptr, Stick));
		ei::coop::Command Effective = Stick;
		EICoopCommand::Execute(*HeldMode, *Back, nullptr, Stick, false, &Effective, 2);
		TestTrue(TEXT("the route starts on the held unit's grid"),
			Effective.action == ei::coop::Action::Move && AI->StickWalking());
		if (AI->StickWalking())
		{
			const uint32 WalkSerial = AI->PadWalkSerial;
			Back->SetActorLocation(AI->PadWalkGoal - AI->PadWalkDirection * 120.);
			AI->PadWalkTick(Back);
			TestTrue(TEXT("the held walk renews near its goal"), AI->StickWalking() && AI->PadWalkSerial != WalkSerial);
		}
		Stick.action = ei::coop::Action::PadRelease;
		TGuardValue<bool> Hidden(Back->bScriptHidden, true);
		TestTrue(TEXT("the held hero can release even while covered"), EICoopCommand::CanExecute(*HeldMode, Back, nullptr, Stick));
		EICoopCommand::Execute(*HeldMode, *Back, nullptr, Stick, false, nullptr, 2);
		TestFalse(TEXT("the held walk stopped"), AI->StickWalking());
	}
	// PAR-994eeb8 (owner Q-171 / Q-176): everyone in the host's zone fallen, the guest alive at the base keeps the
	// party from a game over (before: 0 living heroes, the wipe); with no hero of its own there it does not.
	{
		const auto HostParty = WorldMode->Party;
		ON_SCOPE_EXIT { WorldMode->Party = HostParty; };
		WorldMode->Party.Reset();
		TestTrue(TEXT("the guest alive at the base is a survivor (before: game over)"), Session->DefeatHasSurvivor(*WorldMode));
		const int64 BackEntity = Context->OwnerEntity.FindRef(2);
		Context->OwnerEntity.Remove(2);
		TestFalse(TEXT("without its hero there, no survivor"), Session->DefeatHasSurvivor(*WorldMode));
		Context->OwnerEntity.Add(2, BackEntity);
	}
	// Step 5 (owner Q-93, Q-97): at the frozen base the guest is offered only the trader; any other conversation (a
	// story row, a hire, a paid offer) waits for the party, and opening it tells the guest so.
	if (UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(HeldMode); TestNotNull(TEXT("the base's conversations"), Talk))
	{
		FEICoopGameplayScope Scope(*State, Context);
		// A visited base's script gave its residents their conversations (b.<unit>.<id> = 1) at its start; this base
		// was stored fresh, its script never run, so two residents get theirs as that start leaves them: a trader's
		// row and a story row whose title the install has. By map name, in lower case as pending() compares it: a
		// fresh base's units have no script ids yet.
		{
			TArray<FString> Names;
			for (AEIUnit* U : HeldMode->Units)
				if (U && U != Back && !U->bPlayerUnit && U->IsAlive() && !U->MobName.IsEmpty() && !Names.Contains(U->MobName.ToLower())) Names.Add(U->MobName.ToLower());
			const UEIBriefingSubsystem::FTopicText Text = UEIBriefingSubsystem::SeatTopicText(HeldMode);
			FString Story;
			for (const TCHAR* Id : {TEXT("M1_1"), TEXT("V1"), TEXT("S4"), TEXT("M4"), TEXT("brief_3")})
				if (!UEIBriefingSubsystem::TopicText(Text, TCHAR_TO_UTF8(*(FString(TEXT("briefing ")) + Id))).empty()) {Story = Id;break;}
			int32 Living = 0;
			for (AEIUnit* U : HeldMode->Units) Living += U && U != Back && !U->bPlayerUnit && U->IsAlive();
			AddInfo(FString::Printf(TEXT("frozen base %s: %d living units, named: %s; story title: '%s'; constr title: '%s'"), *Base, Living,
				*FString::Join(Names, TEXT(",")), *Story, UTF8_TO_TCHAR(UEIBriefingSubsystem::TopicText(Text, "briefing constr").c_str())));
			if (TestTrue(TEXT("two residents and a story title for the fixture"), Names.Num() >= 2 && !Story.IsEmpty()) && Script)
			{
				Script->SetVar(TCHAR_TO_UTF8(*(TEXT("b.") + Names[0] + TEXT(".constr"))), 1.0f);
				Script->SetVar(TCHAR_TO_UTF8(*(TEXT("b.") + Names[1] + TEXT(".") + Story)), 1.0f);
				int32 BVars = 0;
				for (const auto& V : Script->BriefingVars()) BVars += V.second == 1.0f;
				AEIUnit* First = nullptr;
				for (AEIUnit* U : HeldMode->Units) if (U && U->MobName.ToLower() == Names[0]) {First = U;break;}
				AddInfo(FString::Printf(TEXT("fixture: running %d, frozen %d, b. vars at 1: %d, read back %.0f, %s rows as host %d, as guest %d"),
					Script->IsRunning(), Script->StoryFrozen(), BVars, Script->Var(TCHAR_TO_UTF8(*(TEXT("b.") + Names[0] + TEXT(".constr")))),
					*Names[0], First ? Talk->Topics(First, 0).Num() : -1, First ? Talk->Topics(First, 2).Num() : -1));
			}
		}
		int32 TraderRows = 0, Withheld = 0;
		bool bOnlyTrade = true;
		AEIUnit* Waiting = nullptr;
		for (AEIUnit* U : HeldMode->Units)
		{
			if (!U || U == Back || U->bPlayerUnit || !U->IsAlive()) continue;
			bool bWithheld = false;
			for (const auto& Row : Talk->Topics(U, 2, &bWithheld))
			{
				if (Row.Key.Contains(TEXT(".constr"))) ++TraderRows;
				else bOnlyTrade = false;
			}
			if (bWithheld && ++Withheld == 1) Waiting = U;
		}
		AddInfo(FString::Printf(TEXT("frozen base: %d trader rows, %d residents with withheld conversations"), TraderRows, Withheld));
		TestTrue(TEXT("a guest at the frozen base is offered only the trader"), bOnlyTrade);
		TestTrue(TEXT("its trader still trades"), TraderRows > 0);
		if (TestTrue(TEXT("a conversation there waits for the party"), Waiting != nullptr))
		{
			const int32 Before = Talk->FrozenTalkNotices;
			Talk->InteractFor(2, Back, Waiting);
			TestEqual(TEXT("and opening it tells the guest so"), Talk->FrozenTalkNotices, Before + 1);
		}
	}
	// Direct steering in a held village must enforce its own circle without a local controller.
	{
		FEICoopGameplayScope Scope(*State, Context);
		TGuardValue<bool> Playable(Back->bPlayerUnit, true);
		auto* Day = UEIDaylightSubsystem::Get(HeldMode);
		if (!TestNotNull(TEXT("a held village for direct steering"), Day)) return false;
		auto Village = Day->Zone;
		Village.type = "brief";
		Village.hasRestrict = true;
		const FVector Feet = Back->GetNavAgentLocation();
		Village.restrict[0] = float(Feet.X / 100.) - 4.99f;
		Village.restrict[1] = float(-Feet.Y / 100.);
		Village.restrict[2] = 5;
		Village.exits.clear();
		TGuardValue<ei::daylight::Zone> Boundary(Day->Zone, Village);
		ei::coop::Command Move;
		Move.actor = Context->OwnerEntity.FindRef(2);
		Move.action = ei::coop::Action::DirectMove;
		Move.x = -1;
		EICoopCommand::Execute(*HeldMode, *Back, nullptr, Move, false, nullptr, 2);
		TestTrue(TEXT("the held hero can step back into the circle"), Back->DirectSteer.X < -.99);
		Move.x = 1;
		EICoopCommand::Execute(*HeldMode, *Back, nullptr, Move, false, nullptr, 2);
		TestTrue(TEXT("a direct step cannot escape the held village away from a gate"), Back->DirectSteer.IsNearlyZero());
		Move.action = ei::coop::Action::DirectRelease;
		EICoopCommand::Execute(*HeldMode, *Back, nullptr, Move, false, nullptr, 2);
		TestFalse(TEXT("direct steering releases in the held village"), Back->IsDirectSteering());
	}

	TestEqual(TEXT("any exit of the base leads back"), int32(Session->SoloTripAt(*HeldMode, 2, Back, TEXT("zz"), false)), int32(SoloTrip::BackToHost));
	TestTrue(TEXT("and the guest leads out of it, locked or not"), Session->GuestLeadsExit(*HeldMode, 2, Back, TEXT("zz"), false));
	// GH-314: the guest's published star in the frozen base must accept the same tagged move over
	// the command channel. A story lock remains closed for everybody else, including a different actor.
	{
		FEICoopGameplayScope Scope(*State, Context);
		auto* Day = UEIDaylightSubsystem::Get(HeldMode);
		if (!TestTrue(TEXT("a real guest in the held base"), Day && Script && Session->GuestOwnerOf(Back) == 2)) return false;
		TGuardValue<bool> Playable(Back->bPlayerUnit, true);
		auto Village = Day->Zone;
		Village.type = "brief";
		Village.hasRestrict = true;
		Village.restrict[0] = 15;
		Village.restrict[1] = 15;
		Village.restrict[2] = 5;
		ei::daylight::ZoneExit Return;
		Return.to = "zz";
		Return.hasRemove = true;
		Return.removeRect[0] = 4;
		Return.removeRect[1] = 4;
		Return.removeRect[2] = 8;
		Return.removeRect[3] = 8;
		Village.exits = {Return};
		TGuardValue<ei::daylight::Zone> OnlyReturn(Day->Zone, Village);
		const std::string Gate = EILmp::ExitVar(HeldMode, Return.to);
		const float OldLock = Script->Var(Gate);
		ON_SCOPE_EXIT { Script->SetVar(Gate, OldLock); };
		ei::coop::Command Click;
		Click.actor = Context->OwnerEntity.FindRef(2);
		Click.action = ei::coop::Action::Move;
		Click.x = Click.y = 6;
		Click.aim = 0;
		Script->SetVar(Gate, 0.f);
		if (!TestTrue(TEXT("a tagged open return is accepted"), EICoopCommand::CanExecute(*HeldMode, Back, nullptr, Click))) return false;
		Script->SetVar(Gate, 1.f);
		if (!TestTrue(TEXT("the locked exit is offered only for the private return"),
			!EILmp::ExitOpen(HeldMode, Day->Zone, 0) && Session->GuestLeadsExit(*HeldMode, Day->Zone, 2, Back, 0))) return false;
		TestTrue(TEXT("the offered private return also accepts its tagged move"),
			EICoopCommand::CanExecute(*HeldMode, Back, nullptr, Click));
		const FVector GateAt(600, -600, 0);
		TestTrue(TEXT("its private return can cross the village limit"), EICoopCommand::MoveOrderLimit(Back, GateAt, true).r <= 0);
		TestTrue(TEXT("a plain order stays within the village limit"), EICoopCommand::MoveOrderLimit(Back, GateAt, false).r > 0);
		Click.aim = 1;
		TestFalse(TEXT("another exit number cannot use the return gate"), EICoopCommand::CanExecute(*HeldMode, Back, nullptr, Click));
		Click.aim = 0;
		const int64 Entity = Context->OwnerEntity.FindRef(2);
		Context->OwnerEntity.Remove(2);
		TestFalse(TEXT("a different actor cannot use the private return"), EICoopCommand::CanExecute(*HeldMode, Back, nullptr, Click));
		TestTrue(TEXT("a different actor stays inside the village limit"), EICoopCommand::MoveOrderLimit(Back, GateAt, true).r > 0);
		Context->OwnerEntity.Add(2, Entity);
	}

	// The trip's line for the travelling guest waits for its next baseline start, which clears its log (before: sent
	// at once, so its own log lost it while it loaded).
	Session->NoticeAll(TEXT("gh314 comes back"), 2);
	const auto* Record = State->Guests.Find(2);
	TestTrue(TEXT("the traveller's line waits for its baseline"), Record && Record->AfterBaseline.Contains(TEXT("gh314 comes back")));
	if (auto* Waiting = State->Guests.Find(2)) Waiting->AfterBaseline.Reset();
	bool bBack = false;
	{
		FEICoopGameplayScope Scope(*State, Context);
		bBack = Session->DepartIndependent(*HeldMode, 2, *Back, HostZone, 1);
	}
	TestTrue(TEXT("the guest's party comes back"), bBack);
	TestEqual(TEXT("in the host's zone again"), FString(UTF8_TO_TCHAR(State->LmpOwners.zoneOf(2).c_str())), HostZone);
	TestTrue(TEXT("no longer split"), Session->AwayAtBase().IsEmpty() && !EILmp::TripHeld(*WorldMode, false));
	TestNotNull(TEXT("the base goes after the frame, not inside its tick"), Lmp->HeldWorld(Base));
	Lmp->Tick(World, ei::play::LogicTick);
	TestNull(TEXT("then it is let go"), Lmp->HeldWorld(Base));
	TestFalse(TEXT("with its context"), State->HeldGameplay.Contains(Base));
	TestEqual(TEXT("stored again, its residents and no guest hero"), Present(), Residents);

	// Owner Q-97: a guest whose hero falls at the base comes back to the party fallen, as it lies: no rising and no
	// toll on the way (the party's own death rules take it there, at its deployment).
	State->LmpOwners.loaded(2, TCHAR_TO_UTF8(*HostZone), State->LmpOwners.generationOf(2));
	AEIUnit* Again = WorldMode->SpawnUnit(WorldMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("the guest's hero, deployed again"), Again)) return false;
	ON_SCOPE_EXIT { if (IsValid(Again) && !Again->IsActorBeingDestroyed()) Again->Destroy(); };
	Primary->Entities.Add(Primary->NextEntity, Again);
	Primary->EntityForUnit.Add(Again, Primary->NextEntity);
	Primary->OwnerEntity.Add(2, Primary->NextEntity++);
	if (!TestTrue(TEXT("it goes to the base again"), Session->DepartIndependent(*WorldMode, 2, *Again, Base, 1))) return false;
	AEIPlayGameMode* FellMode = EILmpWorlds::ModeOf(Lmp->HeldWorld(Base));
	const auto FellContext = State->HeldGameplay.FindRef(Base);
	if (!TestTrue(TEXT("the base held again"), FellMode && FellContext.IsValid())) return false;
	State->LmpOwners.loaded(2, TCHAR_TO_UTF8(*Base), State->LmpOwners.generationOf(2));
	AEIUnit* Fallen = FellMode->SpawnUnit(FellMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("its hero in the base"), Fallen)) return false;
	FellContext->Entities.Add(FellContext->NextEntity, Fallen);
	FellContext->EntityForUnit.Add(Fallen, FellContext->NextEntity);
	FellContext->OwnerEntity.Add(2, FellContext->NextEntity++);
	State->Guests.FindOrAdd(2).Money = 500;
	State->Guests.FindOrAdd(2).AfterBaseline.Reset();
	Fallen->Kill();
	TestFalse(TEXT("its hero falls at the base"), Fallen->IsAlive());
	FellMode->HeroDied(Fallen);
	TestTrue(TEXT("the fall is taken as a guest's at the base"), State->FallenReturns.Contains(2));
	TestEqual(TEXT("it lies there a moment"), FString(UTF8_TO_TCHAR(State->LmpOwners.zoneOf(2).c_str())), Base);
	Session->ReturnFallenGuests(FPlatformTime::Seconds() + UEICoopSessionSubsystem::FallenReturnDelay + 1.0);
	TestFalse(TEXT("then it is carried back"), State->FallenReturns.Contains(2));
	TestEqual(TEXT("to the host's zone"), FString(UTF8_TO_TCHAR(State->LmpOwners.zoneOf(2).c_str())), HostZone);
	const FEISavedUnit* FellRecord = State->CarriedHeroes.Find(2);
	TestTrue(TEXT("fallen, not risen on the way"), FellRecord && FellRecord->bDead);
	TestEqual(TEXT("no toll taken"), State->Guests.FindOrAdd(2).Money, 500);
	TestEqual(TEXT("its line waits for its baseline"), State->Guests.FindOrAdd(2).AfterBaseline.Num(), 1);
	TestTrue(TEXT("no longer split"), Session->AwayAtBase().IsEmpty());
	Lmp->Tick(World, ei::play::LogicTick);
	TestNull(TEXT("and the base is let go"), Lmp->HeldWorld(Base));

	// A guest that drops out at the base: its connection leaves the held zone's context too, not only the session
	// world's (before: it stayed a current peer there), its hero stays there as its record, and it holds nothing.
	State->LmpOwners.loaded(2, TCHAR_TO_UTF8(*HostZone), State->LmpOwners.generationOf(2));
	AEIUnit* Third = WorldMode->SpawnUnit(WorldMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("the guest's hero for a third trip"), Third)) return false;
	ON_SCOPE_EXIT { if (IsValid(Third) && !Third->IsActorBeingDestroyed()) Third->Destroy(); };
	Primary->Entities.Add(Primary->NextEntity, Third);
	Primary->EntityForUnit.Add(Third, Primary->NextEntity);
	Primary->OwnerEntity.Add(2, Primary->NextEntity++);
	// A session's own edition, so the base's core (built from it at the hold) admits its players.
	State->Manifest.Campaign = TEXT("gh314");
	State->Manifest.Content = TEXT("gh314");
	State->Manifest.Rules = TEXT("gh314");
	if (!TestTrue(TEXT("it goes to the base a third time"), Session->DepartIndependent(*WorldMode, 2, *Third, Base, 1))) return false;
	AEIPlayGameMode* DropMode = EILmpWorlds::ModeOf(Lmp->HeldWorld(Base));
	const auto DropContext = State->HeldGameplay.FindRef(Base);
	if (!TestTrue(TEXT("held again with its core"), DropMode && DropContext.IsValid() && DropContext->Core.IsValid())) return false;
	State->LmpOwners.loaded(2, TCHAR_TO_UTF8(*Base), State->LmpOwners.generationOf(2));
	AEIUnit* Staying = DropMode->SpawnUnit(DropMode->Map->UnitSpawns[0], false);
	if (!TestNotNull(TEXT("its hero at the base"), Staying)) return false;
	DropContext->Entities.Add(DropContext->NextEntity, Staying);
	DropContext->EntityForUnit.Add(Staying, DropContext->NextEntity);
	DropContext->OwnerEntity.Add(2, DropContext->NextEntity++);
	DropContext->Peers.Add(5);
	// Admission feeds it there (PrepareGameplayPeer, once its baseline asks): as that admission leaves the context.
	if (!DropContext->Core->currentPeer(5, 2))
	{
		const auto Status = DropContext->Core->admission_status(5, 2, EICoopBridge::Portable(State->Manifest));
		AddInfo(FString::Printf(TEXT("base core admission: %d"), int32(Status)));
		DropContext->Core->admit(5, 2, EICoopBridge::Portable(State->Manifest));
	}
	if (!TestTrue(TEXT("its connection fed there"), DropContext->Core->currentPeer(5, 2))) return false;
	TestFalse(TEXT("the party waits while it is there"), Session->AwayAtBase().IsEmpty());
	Session->ReleasePeerGameplay(5, 2);
	TestFalse(TEXT("its connection leaves the base's context"), DropContext->Peers.Contains(5));
	TestFalse(TEXT("and is no current peer there"), DropContext->Core->currentPeer(5, 2));
	TestTrue(TEXT("its hero stays at the base as its record"), IsValid(Staying) && DropContext->OwnerEntity.Contains(2));
	State->Peers.Reset();
	TestTrue(TEXT("gone, it holds nothing"), Session->AwayAtBase().IsEmpty() && !EILmp::TripHeld(*WorldMode, false));
	// CL-1027: nothing holds the host's save now, so the hero left at the base goes into it, with its own purse or on the
	// campaign's (before: the save looked in the host's zone only; the first had a row without a hero, the second none).
	auto& Away = State->Guests.FindOrAdd(2);
	Away.Name = TEXT("Dropped");
	Away.Money = 500;
	Staying->TotalExperience = 4321.0f;
	// Its deployment there spent the copy it travelled by (PrepareGameplayPeer): the hero at the base is the one record.
	State->CarriedHeroes.Remove(2);
	State->ArrivingHeroes.Remove(2);
	for (const bool bOwnPurse : {true, false})
	{
		const FString Label = bOwnPurse ? TEXT("own purse") : TEXT("campaign purse");
		Away.bOwnPurse = bOwnPurse;
		auto* Saved = NewObject<UEISaveGame>();
		Session->SaveGuestCheckpoints(*Saved);
		const FEISavedCoopGuest* Row = Saved->CoopGuests.FindByPredicate([](const FEISavedCoopGuest& R) { return R.Key == TEXT("dropped"); });
		if (!TestNotNull(Label + TEXT(": the player that dropped out at the base is in the save"), Row)) continue;
		TestTrue(Label + TEXT(": with its hero"), Row->bHero);
		TestEqual(Label + TEXT(": as it stands at the base"), Row->Hero.TotalExperience, 4321.0f);
		TestTrue(Label + TEXT(": not at the base's spot in the host's zone"), Row->Hero.bImportNoPosition);
		if (bOwnPurse) TestEqual(TEXT("and its own money"), Row->Money, 500);
		// The load gives it back.
		Session->RestoreGuestCheckpoints(*Saved);
		const FEISavedUnit* Returned = State->CarriedHeroes.Find(2);
		TestTrue(Label + TEXT(": a load brings the hero back"), Returned && Returned->TotalExperience == 4321.0f);
		State->CarriedHeroes.Remove(2);
		State->CheckpointBodies.Remove(2);
	}
	return !HasAnyErrors();
}
#endif
