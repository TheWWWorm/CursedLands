#if WITH_DEV_AUTOMATION_TESTS
// AUD-039769e step 3: LmpTravel.contexts on the session authority. A zone held headless beside the session's world
// gets its own gameplay context: its units are its entities, its own ticks run its input and publication with that
// context installed as the session's Gameplay (Godot's _with_context), and the session's world's context is in
// place again afterwards and untouched.
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_netstatus.h"
#include "EIText.h"
#include "EITextKeyed.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EILmpWorlds.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

bool EICheckHeldArrivalViews(FAutomationTestBase& Test, const TArray<FEICoopSessionBaseline>& Headers);

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHeldGameplayTest, "CursedLands.Coop.Lmp.HeldGameplayContext",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopHeldGameplayTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with campaign data"), Game)) return false;
	auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
	if (!TestTrue(TEXT("no session running"), Session && !Session->Authority)) return false;
	UWorld* World = Game->GetWorld();
	AEIPlayGameMode* WorldMode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	if (!TestNotNull(TEXT("the session's world and its mode"), WorldMode)) return false;
	const bool bMenuWas = EICoopSessionIdentity::MenuSession();
	FString Error;
	UWorld* Sub = EILmpWorlds::Create(*Game, TEXT("gz1g"), Error);
	if (!TestNotNull(*FString::Printf(TEXT("held zone built (%s)"), *Error), Sub)) return false;
	ON_SCOPE_EXIT
	{
		if (Session->Authority) Session->ReleaseHeldGameplay(TEXT("gz1g"));
		Session->Authority.Reset();
		EICoopSessionIdentity::SetMenuSession(bMenuWas);
		EILmpWorlds::Release(Sub);
	};
	AEIPlayGameMode* Held = EILmpWorlds::ModeOf(Sub);

	// The session as the menu runs it, over the player's world.
	EICoopSessionIdentity::SetMenuSession(true);
	auto State = MakeShared<FEICoopSessionAuthority>();
	Session->Authority = State;

	// Display names on a held trip and permissions must agree across controller replacement.
	{
		const FString HostName = Session->OwnerLabelOf(0);
		State->KnownLabels[0] = "saved host";
		TestEqual(TEXT("the live host keeps the frontend label"), Session->OwnerLabelOf(0), HostName);
		TestEqual(TEXT("the roster keeps the stored host"), State->KnownLabel(0), FString(TEXT("saved host")));
		State->KnownLabels.erase(0);
		TestFalse(TEXT("a missing name cannot replace an identity"), State->FindLabel(2).IsSet());
		TestTrue(TEXT("an unknown player has no display label"), Session->OwnerLabelOf(2).IsEmpty());
		TestEqual(TEXT("an unknown player has no save permission"), Session->PermissionMask(2), 0);
		const FString GuestName = TEXT("M\u00fcller");
		State->KnownLabels[2] = TCHAR_TO_UTF8(*GuestName);
		TestEqual(TEXT("the guest's name survives the roster encoding"), Session->OwnerLabelOf(2), GuestName);
		Session->TogglePermission(2, ei::netmenu::PermSave);
		State->KnownLabels[3] = State->KnownLabels[2];
		TestTrue(TEXT("the same returning name retains permission"), (Session->PermissionMask(3) & ei::netmenu::PermSave) != 0);
		State->KnownLabels[3] = "Other";
		TestEqual(TEXT("a different name receives no grant"), Session->PermissionMask(3), 0);
		State->KnownLabels.erase(3);
		State->Permissions = {};
	}
	State->World = World;
	State->Started = true;
	const uint64 WorldId = EICoopWorldKey(World);
	if (!TestTrue(TEXT("loaded session world"), State->WorldLease.begin(WorldId + 1000, 1) &&
		State->WorldLease.adopt(1, WorldId + 1000, WorldId) && State->WorldLease.complete(WorldId))) return false;
	auto Primary = MakeShared<FEICoopSessionGameplayState>();
	Primary->Mode = WorldMode;
	Primary->Ready = true;
	State->Gameplay = Primary;
	if (!TestTrue(TEXT("session gameplay ready"), Session->GameplayReady())) return false;

	TestFalse(TEXT("only a held world is held"), Session->HoldGameplay(WorldMode, Error));
	if (!TestTrue(*FString::Printf(TEXT("the held zone's gameplay (%s)"), *Error), Session->HoldGameplay(Held, Error))) return false;
	const auto Context = State->HeldGameplay.FindRef(TEXT("gz1g"));
	if (!TestTrue(TEXT("its own context"), Context.IsValid() && Context != Primary)) return false;
	TestEqual(TEXT("its units are its entities"), Context->Entities.Num(), Held->Units.Num());
	TestTrue(TEXT("no host hero in it"), Context->Host == 0 && !Context->OwnerEntity.Contains(0));
	TestEqual(TEXT("it names its zone"), Context->HeldZone, FString(TEXT("gz1g")));
	TestFalse(TEXT("held once"), Session->HoldGameplay(Held, Error));
	TestTrue(TEXT("the session's world keeps its context"), State->Gameplay == Primary);
	{
		FEICoopGameplayScope Scope(*State, Context);
		TestEqual(TEXT("in its scope, the session answers for the held zone"), Session->GameplaySubjects().Num(), Held->Units.Num());
	}
	TestTrue(TEXT("after the scope the session's world's context again"), State->Gameplay == Primary && Session->GameplaySubjects().IsEmpty());

	// Its own ticks run its publication under its context; the session's world's context is left as it was.
	const int64 HeldSerial = Context->Serial, PrimarySerial = Primary->Serial;
	for (int32 I = 0; I < 20; ++I) EILmpWorlds::Step(*Sub, ei::play::LogicTick);
	TestTrue(*FString::Printf(TEXT("the held zone published on its ticks (%lld -> %lld)"), HeldSerial, Context->Serial), Context->Serial > HeldSerial);
	TestEqual(TEXT("the session's world's context did not run"), Primary->Serial, PrimarySerial);
	TestTrue(TEXT("its context is not left installed"), State->Gameplay == Primary);
	TestTrue(TEXT("it did not fail"), Context->Ready && !Context->Failed && Primary->Ready && !Primary->Failed);

	// CL-402, LmpTravel.quest_taken: a held quest stays while a party is in it, and is dropped once it is empty and
	// another quest is taken. Before, nothing dropped it: a stale world was stepped beside the next quest's.
	State->LmpOwners.base = "bz1mpg";
	State->LmpOwners.adopt("bz1mpg", 1, {0, 2});
	State->LmpOwners.loaded(2, "bz1mpg", 1);
	TestTrue(TEXT("the guest's party goes to the held quest"), State->LmpOwners.perform(2, "gz1g", 1, 1) == 2);
	// Two parties can reach the same held zone by different entrances. Its mode
	// never travelled and cannot supply either player's arrival view.
	{
		TGuardValue<ei::lmp::Owners> SavedOwners(State->LmpOwners, ei::lmp::Owners(State->LmpOwners));
		TGuardValue<TMap<int64, int64>> SavedEntities(Context->OwnerEntity, {});
		auto& Owners = State->LmpOwners;
		Owners.join(1, "bz1mpg", 1);
		Owners.loaded(1, "bz1mpg", 1);
		if (!TestTrue(TEXT("the other guest arrives from the village"), Owners.perform(1, "gz1g", 2, 1) == 2 &&
			Context->EntityIds.Num() >= 2)) return false;
		TArray<FEICoopSessionBaseline> Headers;
		for (int64 Owner : {1, 2})
		{
			const int64 Hero = int64(Context->EntityIds[int32(Owner - 1)]);
			Context->OwnerEntity.Add(Owner, Hero);
			const auto& H = Headers.Add_GetRef(Context->BaselineFor(*State, Owner, Owner));
			TestTrue(TEXT("each player receives its own actor in the hostless zone"),
				H.Zone == Context->HeldZone && H.Host == 0 && H.LocalOwner == Owner && H.Owned == Hero);
			TestEqual(TEXT("the baseline names the entrance this party used"), H.Entrance, Owners.entranceOf(Owner));
			Owners.loaded(Owner, "gz1g", Owners.generationOf(Owner));
			TestEqual(TEXT("a later refresh is not a second arrival"), Context->BaselineFor(*State, Owner, Owner + 2).Entrance, 0);
		}
		if (!EICheckHeldArrivalViews(*this, Headers)) return false;
	}
	TestFalse(TEXT("a quest taken while a party is in the held one keeps it"), Session->LmpQuestTaken(TEXT("z3q3")));
	TestTrue(TEXT("still held"), State->HeldGameplay.Contains(TEXT("gz1g")));
	TestEqual(TEXT("the taken quest is the next destination"), FString(UTF8_TO_TCHAR(State->LmpOwners.quest.c_str())), FString(TEXT("z3q3")));
	TestTrue(TEXT("the party back at the base"), State->LmpOwners.perform(2, "bz1mpg", 1, 2) == 3);
	TestTrue(TEXT("a quest taken with the held one empty drops it"), Session->LmpQuestTaken(TEXT("z3q3")));
	TestFalse(TEXT("released"), State->HeldGameplay.Contains(TEXT("gz1g")));
	TestTrue(TEXT("nothing is held"), State->LmpOwners.questHeld().empty());

	// CL-402, LmpTravel._detach_party: a guest's party leaving the held quest with its hero fallen pays the LMP
	// toll and leaves its body there, as its own way back to a base of its own does. Before, DepartIndependent
	// took the campaign respawn: the campaign toll, no body.
	if (!TestTrue(TEXT("held again"), Session->HoldGameplay(Held, Error))) return false;
	const auto Again = State->HeldGameplay.FindRef(TEXT("gz1g"));
	auto* Lmp = Game->GetSubsystem<UEILmpSubsystem>();
	AEIUnit* Fallen = nullptr;
	for (AEIUnit* U : Held->Units) if (U && U->IsAlive() && !U->bPet) {Fallen = U;break;}
	if (!TestTrue(TEXT("a unit to stand for the guest's hero"), Lmp && Again.IsValid() && Fallen)) return false;
	const auto CycleWas = Lmp->Cycle;
	const bool bActiveWas = Lmp->bActive;
	ON_SCOPE_EXIT {Lmp->Cycle = CycleWas; Lmp->bActive = bActiveWas;};
	// An LMP game: its own departure rule (outside LMP a guest's party leaves only for the base, GitHub #314).
	Lmp->bActive = true;
	// The base is the session's world (its zone named as the LMP base; the test world is gz1g itself).
	const FString ZoneWas = WorldMode->CurrentZone;
	ON_SCOPE_EXIT {WorldMode->CurrentZone = ZoneWas;};
	WorldMode->CurrentZone = TEXT("bz1mpg");
	Lmp->Cycle.base = "bz1mpg";
	Lmp->Cycle.quest = "gz1g";
	State->LmpOwners = ei::lmp::Owners();
	State->LmpOwners.base = Lmp->Cycle.base;
	State->LmpOwners.quest = "gz1g";
	State->LmpOwners.adopt(Lmp->Cycle.base, 1, {0, 2});
	State->LmpOwners.loaded(2, Lmp->Cycle.base, 1);
	TestTrue(TEXT("the guest's party in the held quest"), State->LmpOwners.perform(2, "gz1g", 1, 1) == 2);
	State->LmpOwners.loaded(2, "gz1g", 2);
	Again->OwnerEntity.Add(2, Again->EntityForUnit.FindRef(Fallen));
	int32& Purse = Lmp->GuestPurse(2);
	Purse = 1000;
	Fallen->Kill();
	const int32 BodiesBefore = Lmp->BodiesLeft, TollsBefore = Lmp->Tolls;
	TestEqual(TEXT("the guest's hero is its entity"), Again->OwnerEntity.FindRef(2), Again->EntityForUnit.FindRef(Fallen));
	// PAR-c495fb8: the away player's own bag recharges with the session's tick (_recharge_items over every present
	// player), as the other players' do; before, only a player in the session world's context was stepped.
	{
		auto& Away = State->Guests.FindOrAdd(2);
		TGuardValue<bool> OwnPurse(Away.bOwnPurse, true);
		const int32 StepsBefore = State->GuestBagSteps;
		Session->RechargeGuestBags(3);
		TestTrue(TEXT("the away player is in the held quest, not the session's world"), State->Gameplay == Primary && !Primary->OwnerEntity.Contains(2) && Again->OwnerEntity.Contains(2));
		TestEqual(TEXT("its own bag recharges while it is away (before: none)"), State->GuestBagSteps, StepsBefore + 3);
	}
	// PAR-d63a308: the strip's status follows each player's own zone and context (net_status.gd player_zone): a guest
	// loaded in the held quest is playing there, not connecting (before: the session world's peers and the host's
	// zone for everyone); and a swap request to a player in another zone is ignored (player_swap.gd _request).
	{
		constexpr uint64 AwayHandle = 77;
		auto Away = MakeUnique<FEICoopSessionAuthority::FPeer>();
		Away->Handle = ei::cooprost::Connection{AwayHandle};
		Away->Owner = ei::cooprost::Owner{2};
		Away->Admitted = true;
		State->Peers.Add(MoveTemp(Away));
		Again->Peers.FindOrAdd(AwayHandle).Ready = true;
		ON_SCOPE_EXIT
		{
			State->Peers.RemoveAll([](const TUniquePtr<FEICoopSessionAuthority::FPeer>& P) { return P && P->Handle.value == AwayHandle; });
			Again->Peers.Remove(AwayHandle);
		};
		Session->TickStatus(*WorldMode, true);
		const uint8* Status = Session->PlayerStates.Find(2);
		TestTrue(TEXT("a guest playing in its held zone is not connecting (before: Connect)"), Status && *Status != uint8(ei::netstatus::State::Connect));
		TestTrue(TEXT("its status is its quest zone's"), Status && *Status == uint8(ei::netstatus::State::Zone));
		Session->SwapCommand(2, 0, 0, {}, 0);
		TestTrue(TEXT("its swap request to the host in another zone is ignored"), State->SwapOffers.empty());
	}
	// PAR-102335a: it leaves by the guest's own exit order (GuestLeaveExit's held-zone branch), through a one-exit
	// zone to the base around its hero, and its "goes back to the base" line goes to every seat (NoticeAll), the
	// traveller's own copy after its next baseline. Before, Frontend->Notice showed it on the host alone.
	auto* HeldDay = UEIDaylightSubsystem::Get(Held);
	if (!TestNotNull(TEXT("the held zone's exits"), HeldDay)) return false;
	ei::daylight::Zone ToBase;
	{
		ei::daylight::ZoneExit E;
		E.to = "bz1mpg";
		E.toExit = 1;
		E.hasRemove = true;
		const float X = float(Fallen->GetActorLocation().X) / 100.0f, Y = -float(Fallen->GetActorLocation().Y) / 100.0f;
		E.removeRect[0] = X - 5.0f; E.removeRect[1] = Y - 5.0f; E.removeRect[2] = X + 5.0f; E.removeRect[3] = Y + 5.0f;
		ToBase.exits.push_back(E);
	}
	TGuardValue<ei::daylight::Zone> HeldExits(HeldDay->Zone, ToBase);
	const int32 TakenBefore = State->LmpExitsTaken;
	// In LMP the confirmation survives a death, but the party's living members must still be in the exit.
	// An off-site hire must not spend its fallen hero's toll or leave a body behind.
	{
		FEICoopGameplayScope Scope(*State, Again);
		constexpr uint64 Handle = 78;
		auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
		Peer->Handle = ei::cooprost::Connection{Handle};
		Peer->Owner = ei::cooprost::Owner{2};
		Peer->Admitted = true;
		State->Peers.Add(MoveTemp(Peer));
		Again->Peers.FindOrAdd(Handle).Ready = true;
		FActorSpawnParameters HireSpawn;
		HireSpawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* Hire = Sub->SpawnActor<AEIUnit>(Fallen->GetActorLocation() + FVector(1500, 0, 0), FRotator::ZeroRotator, HireSpawn);
		if (!TestNotNull(TEXT("the guest's hire in the quest"), Hire)) return false;
		Hire->HP = Hire->Stats.MaxHP = 50;
		Hire->bPlayerUnit = true;
		Hire->MercNumber = 7;
		Held->Party.Add(Hire);
		State->MercOwners.Add(7, 2);
		const int64 HireId = Again->NextEntity++;
		Again->Entities.Add(HireId, Hire);
		Again->EntityForUnit.Add(Hire, HireId);
		ON_SCOPE_EXIT
		{
			Again->Peers.Remove(Handle);
			State->Peers.RemoveAll([](const TUniquePtr<FEICoopSessionAuthority::FPeer>& P) { return P && P->Handle.value == Handle; });
			Again->Entities.Remove(HireId);
			Again->EntityForUnit.Remove(Hire);
			State->MercOwners.Remove(7);
			Held->Party.Remove(Hire);
			if (IsValid(Hire)) Hire->Destroy();
		};
		if (!TestEqual(TEXT("a living hire under the guest's command"), Session->FollowerCommanderOf(Hire), int64(2))) return false;
		const FVector Inside = Fallen->GetActorLocation() + FVector(150, 0, 0);
		const FVector Outside = Inside + FVector(1500, 0, 0);
		auto& Exit = State->Guests.FindChecked(2).LmpExit;
		Exit = ei::lmp::PlayerExit();
		Exit.armed = 0;
		Hire->SetActorLocation(Outside);
		Session->CheckLmpExits(*Held);
		TestEqual(TEXT("no living member in the exit, no box"), Exit.pending, -1);
		Hire->SetActorLocation(Inside);
		Session->CheckLmpExits(*Held);
		TestEqual(TEXT("the last living member entered the armed exit"), Exit.pending, 0);
		Hire->SetActorLocation(Outside);
		// Recheck the authority's confirmation separately from the opening of the box.
		Exit = ei::lmp::PlayerExit();
		Session->GuestLeaveExit(*Held, 2, *Fallen, 0);
		if (!TestTrue(TEXT("the hire left the exit before confirmation, so the party stays without a toll"),
			State->LmpExitsTaken == TakenBefore && Again->OwnerEntity.Contains(2) &&
			Lmp->Tolls == TollsBefore && Lmp->BodiesLeft == BodiesBefore && !Fallen->IsAlive())) return false;
	}
	if (auto* Record = State->Guests.Find(2)) Record->AfterBaseline.Reset();
	{
		FEICoopGameplayScope Scope(*State, Again);
		Session->GuestLeaveExit(*Held, 2, *Fallen, 0);
	}
	const bool bDeparted = State->LmpExitsTaken == TakenBefore + 1;
	TestTrue(TEXT("its party leaves the held quest for the base"), bDeparted);
	const FString Line = EIText::Keyed(TEXT("%s goes back to the base."), Session->OwnerLabelOf(2));
	const auto* Traveller = State->Guests.Find(2);
	TestTrue(*FString::Printf(TEXT("its departure line waits for its baseline (%s)"), *Line), Traveller && Traveller->AfterBaseline.Contains(Line));
	TestTrue(TEXT("its hero rose to travel"), Fallen->IsAlive());
	TestEqual(TEXT("the LMP toll was taken once"), Lmp->Tolls, TollsBefore + 1);
	TestEqual(TEXT("one body left"), Lmp->BodiesLeft, BodiesBefore + 1);
	int32 Bodies = 0;
	for (const AEIUnit* U : Held->Units) Bodies += U && U->LmpBodyOwner == 2 ? 1 : 0;
	TestEqual(TEXT("the body lies in the held quest it left"), Bodies, 1);
	TestEqual(TEXT("its own purse paid the LMP toll"), Lmp->PurseOf(2), 1000 - FMath::RoundToInt(1000 * 0.05f));
	const int64 Released = Context->Serial;
	for (int32 I = 0; I < 5; ++I) EILmpWorlds::Step(*Sub, ei::play::LogicTick);
	TestEqual(TEXT("a released context no longer runs"), Context->Serial, Released);
	return true;
}
#endif
