// Co-op menu driver: Do's unit, talk, map, belt, HUD and session commands (the camp's in EICoopMenuDriverCampCommands.cpp).
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EIFormats_audio.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "EIZoneObjectives.h"
#include "EICoopSessionSubsystem.h"
#include "EIText.h"
#include "EIGameplaySettings.h"
#include "EIScriptSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EIMusicSubsystem.h"
#include "EIOptions.h"
#include "EILmpWorlds.h"
#include "EILmp.h"
#include "EIUnitFog.h"
#include "EISpells.h"
#include "EIBriefings.h"
#include "EIGridNav.h"
#include "EICoopPlayerController.h"
#include "EIFormats_unit_view.h"
#include "Misc/App.h"
#include <algorithm>
#include "EIPortraits.h"
#include "EISandStorm.h"
#include "EngineUtils.h"

namespace EICoopMenuDriver
{
static bool RunPartyTravelCommands(FCoopMenuDriverState& D, UWorld* World, const FString& Cmd, const FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if ((Cmd == TEXT("partycontrol") || Cmd == TEXT("movecompanion")) && PC)
	{
		// Read and command companions through the actual guest HUD. When
		// connected to a headless campaign one seat also commands Zak.
		const auto Context = PC->HUDContext();
		int32 Controlled = 0;
		int64 Companion = 0;
		for (const int64 Id : PC->HUDSubjects())
		{
			const auto* View = PC->HUDView(Id);
			if (!View || !ei::unitview::canSelectOwned(*View, Context.player, Context.epoch)) continue;
			++Controlled;
			if (Id != PC->GuestOwnEntity() && (!Companion || Id < Companion)) Companion = Id;
		}
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		const FString Label = Args.Num() ? Args[0] : Cmd;
		Record(D, Label + TEXT("_controlled"), Controlled);
		// The second placed unit in the opening zone is a goblin. Read its
		// real maximum HP as the player count changes.
		if (const auto* View = PC->HUDView(2))
		{
			D.Report->SetNumberField(Label + TEXT("_unit_2_max_hp"), View->maxHealth);
			D.Report->SetStringField(Label + TEXT("_unit_2_prototype"), UTF8_TO_TCHAR(View->appearance.prototype.c_str()));
		}
		const auto* Body = Companion ? PC->HUDSubject(Companion) : nullptr;
		if (Body)
		{
			const FVector At = Body->GetActorLocation();
			D.Report->SetNumberField(Label + TEXT("_companion_x"), At.X);
			D.Report->SetNumberField(Label + TEXT("_companion_y"), At.Y);
			const auto* View = PC->HUDView(Companion);
			D.Report->SetBoolField(Label + TEXT("_move_enabled"), View && ei::unitview::canRequest(*View, Context.player, Context.epoch, ei::unitview::Action::Move));
			if (View) D.Report->SetNumberField(Label + TEXT("_companion_hp"), View->health);
			if (Cmd == TEXT("movecompanion"))
			{
				ei::coop::Command Move;
				Move.action = ei::coop::Action::Move;
				Move.actor = uint64(Companion);
				Move.x = Args.Num() == 3 ? FCString::Atod(*Args[1]) : At.X / 100. + 4.;
				Move.y = Args.Num() == 3 ? FCString::Atod(*Args[2]) : -At.Y / 100.;
				Move.run = true;
				if (!PC->SelectHUD(Companion)) Result = TEXT("selection refused");
				else if (PC->SubmitHUD(Move))
				{
					// CL-1011: an order given during a roster refresh waits for it.
					D.Report->SetBoolField(Label + TEXT("_held"), PC->HoldingOrder());
					if (PC->HoldingOrder()) Result = TEXT("ok (held)");
				}
				else
				{
					// Name the check that refused: the HUD's own request, or the seat's live gameplay.
					const auto* Actor = PC->HUDView(Companion);
					const bool bRequest = Actor && PC->HUDSelection().request(*Actor, Move.action, nullptr, Move.x, Move.y, Move.run).has_value();
					D.Report->SetBoolField(Label + TEXT("_refused_request"), !bRequest);
					D.Report->SetBoolField(Label + TEXT("_refused_baseline"), !PC->HasGameplayBaseline());
					D.Report->SetBoolField(Label + TEXT("_refused_active"), !PC->LocalGameplayActive());
					Result = FString::Printf(TEXT("move refused (request %d, baseline %d, active %d)"),
						int32(bRequest), int32(PC->HasGameplayBaseline()), int32(PC->LocalGameplayActive()));
				}
			}
		}
		else if (Cmd == TEXT("movecompanion")) Result = TEXT("no companion");
	}
	else if (Cmd == TEXT("mapreport"))
	{
		const auto* MapSeat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
		const AEITravelMap* Map = MapSeat ? MapSeat->FieldTravelMap() : nullptr;
		D.Report->SetBoolField(Rest + TEXT("_map_open"), Map && Map->IsOpen());
		D.Report->SetBoolField(Rest + TEXT("_map_readonly"), Map && Map->bReadOnly);
		if (Map)
		{
			Record(D, Rest + TEXT("_map_pieces"), Map->Pieces);
			Record(D, Rest + TEXT("_map_picks"), Map->Picks);
			D.Report->SetStringField(Rest + TEXT("_map_picked"), Map->Picked);
			D.Report->SetStringField(Rest + TEXT("_map_allod"), Map->Allod);
			const auto Page = Map->CoverPage.Pin();
			D.Report->SetBoolField(Rest + TEXT("_map_objectives"), Page && Page->IsUp());
			D.Report->SetBoolField(Rest + TEXT("_map_may_confirm"), Page && Page->IsUp() && Page->bMayConfirm);
		}
	}
	else if (Cmd == TEXT("mapobjectives") || Cmd == TEXT("mapconfirm"))
	{
		const auto* MapSeat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
		AEITravelMap* Map = MapSeat ? MapSeat->FieldTravelMap() : nullptr;
		if (!Map || !Map->IsOpen()) Result = TEXT("no map");
		else if (Cmd == TEXT("mapobjectives") && Map->OnObjectives) Map->OnObjectives(Rest);
		else if (const auto Page = Map->CoverPage.Pin(); Page && Page->IsUp()) Page->ClickAt(Page->ControlPoint(0));
		else Result = TEXT("no page");
	}
	else if (Cmd == TEXT("mapclick") && (PC || Mode))
	{
		// A press on the first offered piece uses the map's own permission check.
		const auto* MapSeat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
		AEITravelMap* Map = MapSeat ? MapSeat->FieldTravelMap() : nullptr;
		if (Map && Map->IsOpen())
		{
			Map->SmokePressFirst();
		}
		else Result = TEXT("no map");
	}
	else if (Cmd == TEXT("mapcamp") && PC)
	{
		AEITravelMap* Map = PC->FieldTravelMap();
		if (Map && Map->OnCamp) Map->OnCamp();else Result = TEXT("no map");
	}
	else if (Cmd == TEXT("walkexit") && PC)
	{
		// The own hero to the first open exit area, the HUD's checked move.
		const auto* Day = UEIDaylightSubsystem::Get(World);
		const int64 Self = PC->GuestOwnEntity();
		bool bSent = false;
		D.Report->SetStringField(TEXT("guest_zone_type"), Day ? UTF8_TO_TCHAR(Day->Zone.type.c_str()) : TEXT("none"));
		if (Day && Self > 0)
		{
			for (const ei::daylight::ZoneExit& E : Day->Zone.exits)
			{
				if (!E.hasRemove || E.to == "none") continue;
				PC->SelectHUD(Self);
				ei::coop::Command Command;
				Command.action = ei::coop::Action::Move;
				Command.actor = uint64(Self);
				// SeatInteractExit tags the exit. A plain ground order is
				// clamped to the village circle before it can reach the gate.
				Command.aim = int32(&E - Day->Zone.exits.data());
				Command.x = (E.removeRect[0] + E.removeRect[2]) * 0.5f;
				Command.y = (E.removeRect[1] + E.removeRect[3]) * 0.5f;
				Command.run = true;
				bSent = PC->SubmitHUD(Command);
				D.Report->SetStringField(TEXT("walk_exit"), UTF8_TO_TCHAR(E.to.c_str()));
				break;
			}
		}
		if (!bSent) Result = TEXT("refused");
	}
	else return false;
	return true;
}

static bool RunFieldLogCommands(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World,
	const TSharedPtr<SEICoopOverlay>& Overlay, const FString& Cmd, const FString& Rest, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("closing_log_line"))
	{
		auto* Seat = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		auto* Hud = Seat ? Cast<AEIHUD>(Seat->GetHUD()) : nullptr;
		if (!Hud || !Overlay.IsValid() || !Hud->MessageLog().open || !Hud->IsFieldLogShown()) Result = TEXT("open Messages first");
		else
		{
			// A message can arrive in the frame that the player starts closing the window.
			Hud->KeyLog(0);
			D.Report->SetBoolField(TEXT("closing_log_visible"), Hud->IsFieldLogShown() && !Hud->MessageLog().open);
			Seat->FieldSeatMessage(Rest);
			D.Report->SetStringField(TEXT("closing_overlay"), Overlay->LastLine());
			const auto* GS = World->GetGameState<AEIPlayGameState>();
			Record(D, TEXT("closing_lines"), GS ? GS->Messages.FilterByPredicate([&](const FEIMessage& M) { return M.Text == Rest; }).Num() : 0);
		}
	}
	else if (Cmd == TEXT("quickreport"))
	{
		const auto* GS = World->GetGameState<AEIPlayGameState>();
		if (!GS) Result = TEXT("no game state");
		else
		{
			const auto Count = [GS](const TCHAR* Key)
			{
				const FString Text = EIText::T(Key);
				return GS->Messages.FilterByPredicate([&](const FEIMessage& M) { return M.Text == Text; }).Num();
			};
			Record(D, Rest + TEXT("_missing"), Count(TEXT("No quick save.")));
			Record(D, Rest + TEXT("_failed"), Count(TEXT("Could not load the game.")));
		}
	}
	else if (Cmd == TEXT("fieldlog") || (Cmd == TEXT("hostlog") && Mode))
	{
		// The message window key on this seat (0: Messages, 1: Collected Items).
		if (auto* Hud = Cast<AEIHUD>(Instance->GetFirstLocalPlayerController(World)->GetHUD())) Hud->KeyLog(FCString::Atoi(*Rest));
		else Result = TEXT("no hud");
	}
	else return false;
	return true;
}

// Do's commands, part 5: kills, clicks on units, talks, the travel map, merged saves, the journal and variables.
bool RunUnitTalkMapCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (RunPartyTravelCommands(D, World, Cmd, Rest, PC, Mode, Result)) return true;
	if (RunFieldLogCommands(D, Instance, World, Overlay, Cmd, Rest, Mode, Result)) return true;
	if (Cmd == TEXT("kill") && Mode)
	{
		// A test's quick death through the normal death path: "kill guest" / "kill host" / "kill merc2" (a hired
		// mercenary by its number: Kel in Lost in Astral, CL-562). "kill host 3": the random stream seeded first, so
		// the death clip (picked at random among the race's, 0.6 to 6.2 s, and the fall counts when it ends, GH-304)
		// is the same every run (CL-599: a 6.2 s clip let the guest's respawn deadline pass first).
		FString Who, Seed;
		if (Rest.Split(TEXT(" "), &Who, &Seed))
		{
			FMath::RandInit(FCString::Atoi(*Seed));
			Rest = Who;
		}
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* U = Rest == TEXT("guest") ? (Guests.IsEmpty() ? nullptr : Guests[0]) : AEIPlayGameMode::MainHero(Mode);
		if (Rest.StartsWith(TEXT("merc")))
		{
			U = nullptr;
			const int32 Number = FCString::Atoi(*Rest.Mid(4));
			for (AEIUnit* Candidate : Mode->Units) if (Candidate && Candidate->MercNumber == Number && Candidate->IsAlive()) { U = Candidate; break; }
		}
		if (U) U->Kill(ei::anim::BlowSide::Front);else Result = TEXT("no unit");
	}
	else if (Cmd == TEXT("raiseguest") && Mode)
	{
		// GH-314: the guest's fallen hero respawned explicitly (the session's RespawnHero, as a trip's rise did).
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (Guests.IsEmpty() || !Guests[0] || Guests[0]->IsAlive()) Result = TEXT("no fallen guest");
		else Session->RespawnHero(*Mode, *Guests[0]);
	}
	else if (Cmd == TEXT("exitheld"))
	{
		// GH-314 (Q-85): "exitheld TAG" on either seat: the held-trip lines in this seat's field log (a session notice
		// lands there on both seats in a game); on the host also its leave box, zone and the shared hold.
		const auto* GS = World->GetGameState<AEIPlayGameState>();
		const FString Held = EIText::T(TEXT("A fallen hero must be helped up before the party can leave."));
		D.Report->SetNumberField(Rest + TEXT("_held_lines"), GS ? GS->Messages.FilterByPredicate([&](const FEIMessage& M) { return M.Text == Held; }).Num() : 0);
		if (Mode)
		{
			const auto* Host = Cast<AEIPlayerController>(World->GetFirstPlayerController());
			const auto* Session = UEICoopSessionSubsystem::Get(World);
			D.Report->SetBoolField(Rest + TEXT("_box_up"), Host && Host->IsLeaveBoxUp());
			D.Report->SetStringField(Rest + TEXT("_zone"), Mode->CurrentZone);
			D.Report->SetBoolField(Rest + TEXT("_holds"), Session && Session->FallenHoldsTrip(*Mode));
			D.Report->SetBoolField(Rest + TEXT("_revive"), UEIGameplaySettings::FieldReviveAllowed(Mode));
		}
	}
	else if (Cmd == TEXT("storyfail") && Mode)
	{
		// CL-562: "storyfail TAG": the host's hero, Kel (merc2), the guest's hero, the defeat and the script's Heroes.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		const AEIUnit* Host = AEIPlayGameMode::MainHero(Mode);
		const AEIUnit* Kel = nullptr;
		for (const AEIUnit* Candidate : Mode->Units) if (Candidate && Candidate->MercNumber == 2) { Kel = Candidate; break; }
		auto* Script = UEIScriptSubsystem::Get(World);
		D.Report->SetBoolField(Rest + TEXT("_host_alive"), Host && Host->IsAlive());
		D.Report->SetBoolField(Rest + TEXT("_kel"), Kel != nullptr);
		D.Report->SetBoolField(Rest + TEXT("_kel_alive"), Kel && Kel->IsAlive());
		D.Report->SetBoolField(Rest + TEXT("_guest_alive"), !Guests.IsEmpty() && Guests[0] && Guests[0]->IsAlive());
		D.Report->SetBoolField(Rest + TEXT("_game_over"), Mode->IsGameOver());
		D.Report->SetBoolField(Rest + TEXT("_recovers"), Script && Script->CoopPartyRecovers());
		D.Report->SetStringField(Rest + TEXT("_heroes"), Script ? Script->HeroesGroup() : FString());
	}
	else if (Cmd == TEXT("lmpfog"))
	{
		// AUD-142d01a: under LMP each player sees by its own units. "setup" (host): the NPC farthest from the host's
		// hero, held, the guest's hero 4 m from it; "read" (host): each player's verdict on it and their circles;
		// "guest" (guest): whether its view of the nearest other body to its own hero is shown.
		static TWeakObjectPtr<AEIUnit> Watched;
		if (Rest == TEXT("mark"))
		{
			// CL-602 (guest): the subjects it has now, so "until lmpnewseen" finds the host's mid-game spawn.
			if (!PC) { Result = TEXT("no guest controller"); return true; }
			D.KnownSubjects = TSet<int64>(PC->HUDSubjects());
			D.Report->SetNumberField(TEXT("lmpfog_known"), D.KnownSubjects.Num());
			return true;
		}
		if (Rest == TEXT("guest"))
		{
			if (!PC) { Result = TEXT("no guest controller"); return true; }
			const auto Context = PC->HUDContext();
			const AActor* Own = nullptr;
			const TArray<int64> Subjects = PC->HUDSubjects();
			for (const int64 Id : Subjects)
				if (const auto* View = PC->HUDView(Id); View && ei::unitview::canSelectOwned(*View, Context.player, Context.epoch)) { Own = PC->HUDSubject(Id); break; }
			if (!Own) { Result = TEXT("no own hero"); return true; }
			const ei::unitview::Record* Nearest = nullptr;
			double Best = 0.0;
			for (const int64 Id : Subjects)
			{
				const AActor* Body = PC->HUDSubject(Id);
				const auto* View = Body && Body != Own ? PC->HUDView(Id) : nullptr;
				if (!View || View->party) continue;
				EIUnitView::Presentation Presentation;
				if (View->visible && EIUnitView::ReadPresentation(PC->HUDSubject(Id), Presentation) && Presentation.Silenced)
					D.Report->SetNumberField(TEXT("lmpfog_silenced"), Id);
				const double Dist = FVector::Dist2D(Body->GetActorLocation(), Own->GetActorLocation());
				if (Dist < 1500.0 && (!Nearest || Dist < Best)) { Nearest = View; Best = Dist; }
			}
			if (!Nearest) { Result = TEXT("no body near the own hero"); return true; }
			D.Report->SetBoolField(TEXT("lmpfog_guest_sees"), Nearest->visible);
			D.Report->SetNumberField(TEXT("lmpfog_guest_m"), Best / 100.0);
			return true;
		}
		if (!Mode) { Result = TEXT("no host mode"); return true; }
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* Host = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Body = Guests.IsEmpty() ? nullptr : Guests[0];
		if (!Body || !Host || !Mode->Map) { Result = TEXT("no guest hero"); return true; }
		auto* Hostility = UEIHostilitySubsystem::Get(World);
		if (!Hostility) { Result = TEXT("no hostility service"); return true; }
		// The watched NPC and the later spawns are enemies of both heroes. Only
		// the observing player differs. Stop any previous combat orders.
		const auto Enemy = [&](AEIUnit& Unit)
		{
			Unit.PeaceSides.Remove(Body->Side);
			Unit.PeaceSides.Remove(Host->Side);
			Hostility->Register(&Unit);
			Hostility->RestoreMask(&Unit, {Body->Side, Host->Side});
			if (auto* AI = Cast<AEIUnitAI>(Unit.GetController()))
			{
				AI->ScriptStop();
				AI->SetActorTickEnabled(false);
			}
		};
		if (Rest == TEXT("setup"))
		{
			AEIUnit* Far = nullptr;
			double FarD = 0.0;
			for (AEIUnit* U : Mode->Units)
			{
				if (!U || U->bPlayerUnit || !U->IsAlive() || U->bScriptHidden
					|| U->Side < 0 || U->Side >= 32 || !Cast<AEIUnitAI>(U->GetController())) continue;
				const double Dist = FVector::Dist2D(U->GetActorLocation(), Host->GetActorLocation());
				if (!Far || Dist > FarD) { Far = U; FarD = Dist; }
			}
			const ei::Terrain* Land = Mode->Map->TerrainData();
			if (!Far || !Land) { Result = TEXT("no npc"); return true; }
			Watched = Far;
			// Isolate a single enemy. The normal fog pass still decides who sees it.
			for (AEIUnit* U : Mode->Units)
				if (U && U != Far && U != Body && U != Host)
				{
					U->PeaceSides.AddUnique(Body->Side);
					U->PeaceSides.AddUnique(Host->Side);
				}
			Host->bAggressive = Body->bAggressive = false;
			Far->Buffs["silence"].ticks = 3600;
			D.Report->SetNumberField(TEXT("lmpfog_watched"), Session->EntityOf(Far));
			Enemy(*Far);
			if (auto* AI = Cast<AEIUnitAI>(Body->GetController())) AI->ScriptStop();
			if (auto* AI = Cast<AEIUnitAI>(Host->GetController())) AI->ScriptStop();
			const float SizeX = float(Land->sectorsX * ei::Terrain::SECTOR), SizeY = float(Land->sectorsY * ei::Terrain::SECTOR);
			const auto Place = [&](AEIUnit* Unit, const FVector& At)
			{
				const float X = float(At.X / 100.0), Y = float(-At.Y / 100.0);
				Unit->SetActorLocation(FVector(At.X, At.Y, Mode->Map->HeightAtEI(X, Y) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
				if (UEIGridNav* Grid = UEIGridNav::Get(World)) Grid->SyncPlacedUnit(Unit);
			};
			// The host's hero 45 m or more from it, on the map (the first of eight ways that fits).
			if (FarD < 4500.0)
			{
				bool bPlaced = false;
				for (int32 Way = 0; Way < 8 && !bPlaced; ++Way)
				{
					const FVector At = Far->GetActorLocation() + FRotator(0.0, 45.0 * Way, 0.0).Vector() * 4500.0;
					const float X = float(At.X / 100.0), Y = float(-At.Y / 100.0);
					if (X < 8.0f || Y < 8.0f || X > SizeX - 8.0f || Y > SizeY - 8.0f) continue;
					Place(Host, At);
					bPlaced = true;
				}
				if (!bPlaced) { Result = TEXT("no room 45 m from the npc"); return true; }
			}
			const FVector Toward = (Host->GetActorLocation() - Far->GetActorLocation()).GetSafeNormal2D();
			Place(Body, Far->GetActorLocation() + Toward * 400.0);
			D.Report->SetNumberField(TEXT("lmpfog_host_m"), FVector::Dist2D(Far->GetActorLocation(), Host->GetActorLocation()) / 100.0);
			D.Report->SetStringField(TEXT("lmpfog_npc"), Far->Prototype);
			return true;
		}
		if (Rest == TEXT("spawn"))
		{
			// CL-602 (host): 24 new units mid-game within 4 m of the host's hero, 40 m or more from the guest's: the
			// host's party sees them, the guest's does not, so their spawn rows must reach the guest fogged. Lane 8
			// sends 8 rows a call, so the later ones go out after a fog pass has judged them.
			const AEIUnit* Model = Watched.Get();
			if (!Model || Model->SpawnRecord.Prototype.IsEmpty()) { Result = TEXT("no npc to copy"); return true; }
			int32 Made = 0;
			double GuestM = 1e9, HostM = 0.0;
			for (int32 I = 0; I < 24; ++I)
			{
				FEIUnitSpawn Spawn = Model->SpawnRecord;
				Spawn.Nid = 0;
				const double Angle = 2.0 * PI * I / 24.0;
				FVector At = Host->GetActorLocation() + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * (250.0 + 50.0 * (I % 3));
				At.Z = Mode->Map->HeightAtEI(At.X / 100.0, -At.Y / 100.0) * 100.0;
				Spawn.Location = At;
				AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, false);
				if (!Unit) continue;
				Mode->Units.Add(Unit);  // as AEIPlayGameMode::SpawnUnit: the zone's units, sent to the guests
				Enemy(*Unit);
				++Made;
				GuestM = FMath::Min(GuestM, FVector::Dist2D(Unit->GetActorLocation(), Body->GetActorLocation()) / 100.0);
				HostM = FMath::Max(HostM, FVector::Dist2D(Unit->GetActorLocation(), Host->GetActorLocation()) / 100.0);
			}
			D.Report->SetNumberField(TEXT("lmpfog_spawned"), Made);
			D.Report->SetNumberField(TEXT("lmpfog_spawn_guest_m"), GuestM);
			D.Report->SetNumberField(TEXT("lmpfog_spawn_host_m"), HostM);
			return true;
		}
		const AEIUnit* N = Watched.Get();
		const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(World);
		if (!N || !Fog) { Result = TEXT("no npc"); return true; }
		if (Rest == TEXT("speaker"))
		{
			// Use precisely the body that this player's fog has just admitted.
			D.ImmediateCaster = Body;
			D.ImmediateTarget = Watched.Get();
			D.ImmediateDecoy = Watched.Get();
			return true;
		}
		const int64 GuestOwner = Session->GuestOwnerOf(Body);
		TArray<FVector> HostCircles, GuestCircles;
		Fog->SightCirclesFor(0, HostCircles);
		Fog->SightCirclesFor(GuestOwner, GuestCircles);
		if (Rest == TEXT("armed") || Rest == TEXT("pursue") || Rest == TEXT("lost"))
		{
			// A real belt double click, then the state of an attack whose target
			// is in the host's sight alone. Skip the click gate for the latter
			// so the combat tick must decide whether to keep the target.
			auto* AI = Cast<AEIUnitAI>(Body->GetController());
			if (!AI) { Result = TEXT("no guest AI"); return true; }
			const FString Pre = Rest + TEXT("_");
			Record(D, Pre + TEXT("hp"), N->HP);
			Record(D, Pre + TEXT("x"), N->LogicLocation().X);
			Record(D, Pre + TEXT("y"), N->LogicLocation().Y);
			if (auto* Magic = UEISpellSubsystem::Get(World))
			{
				Record(D, Pre + TEXT("missiles"), Magic->MissilesLaunched);
				Record(D, Pre + TEXT("arrived"), Magic->MissileHits);
				Record(D, Pre + TEXT("expired"), Magic->MissilesExpired);
				Record(D, Pre + TEXT("hits"), Magic->Hits);
				Record(D, Pre + TEXT("blanks"), Magic->BlankHits);
			}
			Record(D, Pre + TEXT("casts"), AI->CastsStarted);
			Record(D, Pre + TEXT("orders"), AI->CastOrders);
			Record(D, Pre + TEXT("losses"), AI->PartyTargetsLost);
			if (Rest == TEXT("pursue"))
			{
				AEIUnit* Other = AEIPlayerController::NearestEnemy(Host);
				if (!Other || Other == N) { Result = TEXT("no host-only foe"); return true; }
				Record(D, Pre + TEXT("target"), Session->EntityOf(Other));
				D.Report->SetBoolField(Pre + TEXT("fogged"), Fog->FoggedFor(Other, GuestOwner));
				D.Report->SetBoolField(Pre + TEXT("known"), AI->PartyKnows(Other));
				AI->OrderAttack(Other);
				D.Report->SetBoolField(Pre + TEXT("ordered"), AI->CurrentTarget() == Other);
			}
			else if (Rest == TEXT("lost"))
				D.Report->SetBoolField(Pre + TEXT("released"), !AI->CurrentTarget());
			return true;
		}
		const auto* WatchedAI = Cast<AEIUnitAI>(N->GetController());
		D.Report->SetBoolField(TEXT("lmpfog_hostile_to_both"), WatchedAI && WatchedAI->IsHostile(Host) && WatchedAI->IsHostile(Body));
		D.Report->SetBoolField(TEXT("lmpfog_lmp"), Fog->LmpFog());
		D.Report->SetNumberField(TEXT("lmpfog_first_range_m"), Fog->FirstRange);
		D.Report->SetBoolField(TEXT("lmpfog_active"), Fog->IsActive());
		D.Report->SetBoolField(TEXT("lmpfog_village"), UEIBriefingSubsystem::IsVillage(World));
		D.Report->SetNumberField(TEXT("lmpfog_option"), EIOptions::Get("unit_fog"));
		D.Report->SetNumberField(TEXT("lmpfog_refreshes"), Fog->Refreshes);
		D.Report->SetBoolField(TEXT("lmpfog_lmp_mode"), EILmp::Active(World));
		D.Report->SetBoolField(TEXT("lmpfog_host_seat_fogged"), N->bFogged);
		D.Report->SetBoolField(TEXT("lmpfog_host_fogged"), Fog->FoggedFor(N, 0));
		D.Report->SetBoolField(TEXT("lmpfog_guest_fogged"), Fog->FoggedFor(N, GuestOwner));
		D.Report->SetNumberField(TEXT("lmpfog_host_circles"), HostCircles.Num());
		D.Report->SetNumberField(TEXT("lmpfog_guest_circles"), GuestCircles.Num());
		D.Report->SetNumberField(TEXT("lmpfog_guest_npc_m"), FVector::Dist2D(N->GetActorLocation(), Body->GetActorLocation()) / 100.0);
	}
	else if (Cmd == TEXT("killnearest") && Mode)
	{
		// A monster's own loot unless the test asks for particular stacks after the placement.
		TArray<FString> Stacks;
		Rest.ParseIntoArrayWS(Stacks);
		const FString Placement = Stacks.IsEmpty() ? FString() : Stacks[0];
		if (!Stacks.IsEmpty()) Stacks.RemoveAt(0);
		AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Best = nullptr;
		const auto* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
		for (AEIUnit* U : Mode->Units)
		{
			if (U && !U->bPlayerUnit && U->IsAlive() && AI && AI->IsHostile(U) && (!Best || FVector::DistSquared(U->GetActorLocation(), Main->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Main->GetActorLocation()))) Best = U;
		}
		if (Best)
		{
			auto* KillSession = UEICoopSessionSubsystem::Get(World);
			const TArray<AEIUnit*> KillGuests = KillSession ? KillSession->GuestHeroes() : TArray<AEIUnit*>();
			const bool bRobbed = Placement == TEXT("robbed");
			const bool bHost = Placement == TEXT("host") || bRobbed;
			AEIUnit* Taker = bHost ? Main : KillGuests.IsEmpty() ? nullptr : KillGuests[0];
			const bool bBeside = bHost || Placement == TEXT("beside");
			if (Taker)
			{
				// Test the pickup itself without a path around the other player or through the ruins.
				const auto* Looter = Cast<AEIUnitAI>(Taker->GetController());
				const float Offset = bBeside && Looter ? Looter->LootApproachRadius(Best) : 300.f;
				const FVector At = Taker->LogicLocation() + FVector(Offset, 0, 0);
				Best->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
				if (bBeside)
				{
					// The next grid tick also publishes a corpse's position. Move its row before killing it,
					// or a body drawn beside the looter keeps the pathfinding destination it had in the wild.
					Best->SetScriptHidden(false);
					Best->SetLogicSpot(At);
					Best->NoteLogicDrawn(At);
					if (auto* Grid = UEIGridNav::Get(Best)) Grid->SyncPlacedUnit(Best);
				}
				// CL-945: empty pockets from a completed theft. The body can still be collected (Session.lootable).
				if (bRobbed)
				{
					Best->Loot.Reset();
					Best->bLooted = true;
				}
				else if (bHost && Best->Loot.IsEmpty()) Best->Loot.Add(TEXT("money[25]"));
			}
			Best->Kill(ei::anim::BlowSide::Front);
			// Kill fills Loot from the pockets. Fix only the test's requested contents after it.
			if (!Stacks.IsEmpty() && !bRobbed) Best->Loot = MoveTemp(Stacks);
			Record(D, TEXT("killed_entity"), double(UEICoopSessionSubsystem::Get(World)->EntityOf(Best)));
		}
		else Result = TEXT("no enemy");
	}
	else if (Cmd == TEXT("givetopic") && Mode)
	{
		// A test's conversation or trader row on a unit (shortcut): "givetopic elder s1".
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		auto* Script = UEIScriptSubsystem::Get(World);
		if (Script && P.Num() == 2) Script->SetVar(TCHAR_TO_UTF8(*FString::Printf(TEXT("b.%s.%s"), *P[0], *P[1])), 1.0f);
		else Result = TEXT("refused");
	}
	else if (Cmd == TEXT("talker") && Mode)
	{
		// A unit with topics in this village: the chat tells the guest which ("talk <entity>").
		auto* Talk = UEIBriefingSubsystem::Get(World);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		for (AEIUnit* U : Mode->Units)
		{
			const auto Rows = U && !U->bPlayerUnit && U->IsAlive() && Talk ? Talk->Topics(U) : TArray<TPair<FString, FString>>();
			bool bWanted = Rest.IsEmpty();
			for (const auto& Row : Rows) bWanted = bWanted || Row.Key.Contains(Rest);
			if (Rows.IsEmpty() || !bWanted) continue;
			const int64 Entity = Session->EntityOf(U);
			D.Report->SetStringField(TEXT("talker"), U->MobName);
			D.Report->SetStringField(TEXT("talker_topics"), Rows[0].Key);
			Session->HostSay(FString::Printf(TEXT("npc %lld"), Entity));
			break;
		}
		if (!D.Report->HasField(TEXT("talker"))) Result = TEXT("nobody");
	}
	else if (Cmd == TEXT("directready"))
	{
		// CL-555: what F6 (direct_tactical) asks on this seat (FieldDirectSwitchReady and its parts).
		const auto* Seat = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		if (Seat)
		{
			D.Report->SetBoolField(Rest + TEXT("_direct_ready"), Seat->FieldDirectSwitchReady());
			D.Report->SetNumberField(Rest + TEXT("_direct_leader"), double(Seat->FieldDirectLeader()));
			D.Report->SetBoolField(Rest + TEXT("_direct_takes_input"), Seat->FieldTakesInput());
			// What F6 did: the view the seat now has, and how many times it changed (CL-555).
			D.Report->SetBoolField(Rest + TEXT("_direct_view"), Seat->FieldDirectView());
			D.Report->SetNumberField(Rest + TEXT("_direct_changes"), Seat->FieldDirectViewChanges);
		}
		else Result = TEXT("no seat");
	}
	else if (Cmd == TEXT("hosttalk") && Mode)
	{
		// The host's own pick of a unit's topic (shortcut for the list's click): "hosttalk s1" (GitHub #315).
		auto* Talk = UEIBriefingSubsystem::Get(World);
		const auto* Script = UEIScriptSubsystem::Get(World);
		Result = TEXT("nobody");
		for (AEIUnit* U : Mode->Units)
		{
			// A hired companion still offers its dismissal dialogue.
			if (!U || (U->bPlayerUnit && U->MercNumber < 0) || !U->IsAlive() || !Talk || !Script) continue;
			for (const auto& Row : Talk->Topics(U))
			{
				int32 Shop = -1;
				if (!Row.Key.Contains(Rest)) continue;
				Result = Talk->TopicBy(0, Script->Hero(), U, Row.Key, Shop) ? TEXT("ok") : TEXT("refused");
				break;
			}
			if (Result != TEXT("nobody")) break;
		}
	}
	else if (Cmd == TEXT("storyfaces") && World)
	{
		// Read the actual figure and the name used by the local HUD. Do not refresh either one here.
		const auto* Local = World->GetFirstPlayerController();
		if (const auto* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr)
			D.Report->SetStringField(Rest + TEXT("_label"), Hud->VillageNameShown);
		TArray<TSharedPtr<FJsonValue>> Rows;
		EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& P)
		{
			if (P.Prototype() != TEXT("Human Mercenary Thief") || !P.Figure) return;
			const auto* Native = Cast<AEIUnit>(P.Actor);
			const auto* Replica = Cast<AEICoopReplica>(P.Actor);
			const auto* View = Replica ? Replica->ReadView() : nullptr;
			if (!Native && !View) return;
			const auto& Portrait = Native ? EIUnitView::ReadLocalPortrait(*Native) : *View;
			auto Row = MakeShared<FJsonObject>();
			Row->SetBoolField(TEXT("hero"), P.PlayerUnit);
			Row->SetStringField(TEXT("shown"), EIUnitView::LocalizedName(Portrait, World));
			Row->SetStringField(TEXT("face"), P.Figure->PortraitTexture);
			Row->SetStringField(TEXT("template"), P.Figure->Template());
			Row->SetNumberField(TEXT("skin"), Portrait.appearance.skin);
			Row->SetBoolField(TEXT("visible"), P.Visible);
			if (Native) Row->SetStringField(TEXT("script"), Native->MobName);
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		});
		D.Report->SetArrayField(Rest, Rows);
	}
	else if (Cmd == TEXT("storyhover") && World)
	{
		auto* Seat = Cast<AEICampaignViewController>(World->GetFirstPlayerController());
		EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& P)
		{
			if (!Seat || P.PlayerUnit != (Rest == TEXT("hero")) || P.Prototype() != TEXT("Human Mercenary Thief")) return;
			FVector2D Pixel;
			if (Seat->ProjectWorldLocationToScreen(P.Centre(), Pixel))
				Seat->PlaceCursor(FMath::RoundToInt(Pixel.X), FMath::RoundToInt(Pixel.Y));
		});
	}
	else if (Cmd == TEXT("storypair") && World)
	{
		// Place our guest beside the original merc3 for inspection. Leave the story actor untouched.
		EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& P)
		{
			if (P.PlayerUnit || P.Prototype() != TEXT("Human Mercenary Thief")) return;
			if (PC) PC->FieldLookAt(P.Centre());
			else if (Mode)
			{
				const auto* Session = UEICoopSessionSubsystem::Get(World);
				const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
				if (Guests.IsEmpty()) return;
				AEIUnit* Hero = Guests[0];
				if (auto* AI = Cast<AEIUnitAI>(Hero->GetController())) AI->ScriptResetTarget();
				const FVector At = P.Feet + FVector(130, 0, Hero->GetSimpleCollisionHalfHeight());
				Hero->SetActorLocationAndRotation(At, P.Actor->GetActorRotation(), false, nullptr, ETeleportType::TeleportPhysics);
				Hero->SetLogicSpot(At);
				Hero->NoteLogicDrawn(At);
				if (auto* Camera = Cast<AEICameraPawn>(World->GetFirstPlayerController()->GetPawn()))
				{
					Camera->Follow(nullptr);
					Camera->Focus(P.Centre());
				}
			}
		});
	}
	else if (Cmd == TEXT("villagereport") && Mode)
	{
		TArray<TSharedPtr<FJsonValue>> Rows;
		for (AEIUnit* U : Mode->Units)
		{
			auto* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (!AI) continue;
			auto Row = MakeShared<FJsonObject>();
			Row->SetStringField(TEXT("name"), U->MobName);
			Row->SetNumberField(TEXT("side"), U->Side);
			Row->SetNumberField(TEXT("spawn"), U->SpawnIndex);
			Row->SetBoolField(TEXT("party"), U->bPlayerUnit);
			Row->SetBoolField(TEXT("hates_home_side"), U->VillageSide >= 0 && AI->HatesSide(U->VillageSide));
			Row->SetBoolField(TEXT("alive"), U->IsAlive());
			Row->SetStringField(TEXT("logic"), AI->MotivationsText());
			Row->SetStringField(TEXT("target"), AI->CurrentTarget() ? AI->CurrentTarget()->Prototype : FString());
			TArray<FString> Enemies;
			for (const AEIUnit* Other : Mode->Units)
				if (Other && AI->IsHostile(Other)) Enemies.Add(Other->Prototype);
			Row->SetStringField(TEXT("enemies"), FString::Join(Enemies, TEXT("|")));
			Rows.Add(MakeShared<FJsonValueObject>(Row));
		}
		D.Report->SetArrayField(Rest, Rows);
	}
	else if (Cmd == TEXT("look") && PC)
	{
		// The camera over a unit (a pan), so that a click can find it on the screen.
		const int64 Entity = PickEntity(D, Fe, Rest, PC);
		const AActor* A = PC->HUDSubject(Entity);
		if (A) PC->FieldLookAt(A->GetActorLocation());else Result = TEXT("no unit");
		Record(D, TEXT("look_entity"), double(Entity));
	}
	else if (Cmd == TEXT("clickunit") && PC)
	{
		const int64 Entity = PickEntity(D, Fe, Rest, PC);
		FVector2D Pixel;
		// The clicked row's facts as this seat reads them (its own unit, alive, lootable for this player).
		if (const auto* View = PC->HUDView(Entity))
		{
			Record(D, TEXT("clicked_owner"), double(View->identity.owner));
			D.Report->SetStringField(TEXT("clicked_prototype"), UTF8_TO_TCHAR(View->appearance.prototype.c_str()));
			Record(D, TEXT("clicked_player"), double(PC->HUDContext().player));
			Record(D, TEXT("clicked_party"), View->party ? 1.0 : 0.0);
			Record(D, TEXT("clicked_alive"), View->alive ? 1.0 : 0.0);
			Record(D, TEXT("clicked_lootable"), ei::unitview::hasTrait(View->targetTraits, ei::unitview::TargetTrait::Lootable) ? 1.0 : 0.0);
		}
		if (ClickUnitPixel(PC, PC->HUDSubject(Entity), uint64(Entity), Pixel))
		{
			Record(D, TEXT("clicked_pick"), double(PC->FieldUnitAtScreen(Pixel)));
			SlateClick(Instance, Pixel);D.Target = Entity;Record(D, TEXT("clicked_entity"), double(Entity));
		}
		else Result = TEXT("off screen");
	}
	else if (Cmd == TEXT("questvar") && Mode)
	{
		// A quest variable set as a script sets it ("questvar q.gz3g.cl253 1"): its note on every seat (CL-253).
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		auto* Script = UEIScriptSubsystem::Get(World);
		if (Script && P.Num() == 2) Script->SetVar(TCHAR_TO_UTF8(*P[0]), FCString::Atof(*P[1]));
		else Result = TEXT("refused");
	}
	else if (Cmd == TEXT("guestsight") && Mode)
	{
		// GH-305: a non-party NPC 40 m from the host's party, held, with the guest's hero put 4 m in front of it facing it
		// ("setup"); later ("read") whether story scripts count it as seen by player 0 (PlayerSee(0), the host's
		// story player, which every co-op hero serves) and by the guest's hero itself (UnitSee).
		static TWeakObjectPtr<AEIUnit> Seen;
		auto* Session = UEICoopSessionSubsystem::Get(World);
		auto* Script = UEIScriptSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* Host = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Body = Guests.IsEmpty() ? nullptr : Guests[0];
		if (!Body || !Host || !Script || !Mode->Map) { Result = TEXT("no guest hero"); return true; }
		if (Rest == TEXT("setup"))
		{
			AEIUnit* Best = nullptr;
			double BestD = 0.0;
			for (AEIUnit* U : Mode->Units)
			{
				if (!U || U->bPlayerUnit || !U->IsAlive() || U->bScriptHidden || U->ScriptId <= 0) continue;
				const auto* AI = Cast<AEIUnitAI>(U->GetController());
				if (!AI || AI->IsHostile(Body)) continue;
				const double D2 = FVector::Dist2D(U->GetActorLocation(), Host->GetActorLocation());
				if (D2 < 4000.0 || (Best && D2 >= BestD)) continue;
				Best = U;
				BestD = D2;
			}
			if (!Best) { Result = TEXT("no npc far from the host"); return true; }
			Seen = Best;
			if (auto* NpcAI = Cast<AEIUnitAI>(Best->GetController())) NpcAI->ScriptStop();  // stands while it is read
			const FVector Ahead = Best->GetActorLocation() + Best->GetActorForwardVector().GetSafeNormal2D() * 400.0;
			if (auto* AI = Cast<AEIUnitAI>(Body->GetController())) AI->ScriptStop();
			const float X = float(Ahead.X / 100.0), Y = float(-Ahead.Y / 100.0);
			Body->SetActorLocation(FVector(Ahead.X, Ahead.Y, Mode->Map->HeightAtEI(X, Y) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
			Body->SetActorRotation((Best->GetActorLocation() - Ahead).GetSafeNormal2D().Rotation());
			D.Report->SetNumberField(TEXT("sight_npc"), double(Best->ScriptId));
			D.Report->SetStringField(TEXT("sight_npc_proto"), Best->Prototype);
			D.Report->SetNumberField(TEXT("sight_host_m"), BestD / 100.0);
			return true;
		}
		AEIUnit* N = Seen.Get();
		if (!N) { Result = TEXT("no npc"); return true; }
		const FString Npc = FString::Printf(TEXT("GetObjectByID(\"%lld\")"), int64(N->ScriptId));
		const FString Guest = FString::Printf(TEXT("GetObjectByID(\"%lld\")"), int64(Body->ScriptId));
		const FString HostBody = FString::Printf(TEXT("GetObjectByID(\"%lld\")"), int64(Host->ScriptId));
		auto Read = [&](const FString& Name, const FString& Expression)
		{
			double Value = -1;
			FString Error;
			Script->RecordedEval(Expression, true, Value, Error);
			D.Report->SetNumberField(TEXT("sight_") + Name, Value);
		};
		Read(TEXT("player0"), TEXT("GroupHas(PlayerSee(0),") + Npc + TEXT(")"));
		Read(TEXT("guest_unit"), TEXT("GroupHas(UnitSee(") + Guest + TEXT("),") + Npc + TEXT(")"));
		Read(TEXT("host_unit"), TEXT("GroupHas(UnitSee(") + HostBody + TEXT("),") + Npc + TEXT(")"));
		D.Report->SetNumberField(TEXT("sight_m"), FVector::Dist2D(N->GetActorLocation(), Body->GetActorLocation()) / 100.0);
		if (const auto* AI = Cast<AEIUnitAI>(Body->GetController())) D.Report->SetBoolField(TEXT("sight_guest_noticed"), AI->HasNoticed(N));
	}
	else if (Cmd == TEXT("guestnear") && Mode)
	{
		// GH-305: "guestnear ID" puts the guest's hero 3 m from the script object ID (zone1's DgunDragon, 1873) and
		// reports whether that hero is in the story group Heroes and each hero's script distance to the object.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		auto* Script = UEIScriptSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* Host = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Body = Guests.IsEmpty() ? nullptr : Guests[0];
		if (!Body || !Host || !Script || !Mode->Map) { Result = TEXT("no guest hero"); return true; }
		const FString Target = FString::Printf(TEXT("GetObjectByID(\"%s\")"), *Rest);
		auto Read = [&](const FString& Name, const FString& Expression)
		{
			double Value = -1;
			FString Error;
			Script->RecordedEval(Expression, true, Value, Error);
			D.Report->SetNumberField(TEXT("near_") + Name, Value);
			return Value;
		};
		const auto Id = [](const AEIUnit* U) { return FString::Printf(TEXT("GetObjectByID(\"%lld\")"), int64(U->ScriptId)); };
		Read(TEXT("guest_in_heroes"), TEXT("GroupHas(Heroes,") + Id(Body) + TEXT(")"));
		Read(TEXT("heroes"), TEXT("GroupSize(Heroes)"));
		Read(TEXT("host_m"), TEXT("DistanceUnitUnit(") + Id(Host) + TEXT(",") + Target + TEXT(")"));
		const double X = Read(TEXT("x"), TEXT("GetX(") + Target + TEXT(")")) + 3.0;
		const double Y = Read(TEXT("y"), TEXT("GetY(") + Target + TEXT(")"));
		if (auto* AI = Cast<AEIUnitAI>(Body->GetController())) AI->ScriptStop();
		Body->SetActorLocation(FVector(X * 100.0, -Y * 100.0, Mode->Map->HeightAtEI(float(X), float(Y)) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
		Read(TEXT("guest_m"), TEXT("DistanceUnitUnit(") + Id(Body) + TEXT(",") + Target + TEXT(")"));
	}
	else if (Cmd == TEXT("guestnotice") && Rest.StartsWith(TEXT("remark ")))
	{
		const FString Step = Rest.RightChop(7);
		auto* Audio = UEIAudioSubsystem::Get(World);
		if (!Audio) { Result = TEXT("no mixer"); return true; }
		if (Step.StartsWith(TEXT("read_")))
		{
			// SayLine admits a request before the voice table's random chance to play.
			Record(D, Step + TEXT("_notice"), Audio->AcksByCode.FindRef(ei::acks::NPC_AGGRESSION));
			Record(D, Step + TEXT("_kill"), Audio->AcksByCode.FindRef(ei::acks::NPC_KILL));
			Record(D, Step + TEXT("_played"), Audio->AcksPlayed);
			Record(D, Step + TEXT("_silent"), Audio->AcksSilent);
			D.Report->SetStringField(Step + TEXT("_last"), Audio->LastAck);
			return true;
		}
		auto* Hero = D.ImmediateCaster.Get();
		auto* Guard = D.ImmediateTarget.Get();
		auto* Killer = D.ImmediateDecoy.Get();
		auto* Observer = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		if (!Mode || !Observer || !Guard || !Killer) { Result = TEXT("no remark fixture"); return true; }
		if (Step == TEXT("setup"))
		{
			// Give each staged NPC a real section 2 voice for its line. Only the
			// authority needs the guest hero's senses to establish party notice.
			auto* Data = UEIGameDataSubsystem::Get(World);
			if (!Data) { Result = TEXT("no game data"); return true; }
			const auto& Game = Data->Game();
			if (!Game.database || !Game.database->has("acks.db")) { Result = TEXT("no voice table"); return true; }
			const auto Table = ei::acks::parse(Game.database->read("acks.db"), Game.codePage);
			const auto Voice = [&](int32 Code) -> FString
			{
				FString First;
				for (const auto& [Section, Names] : Table.sets)
					for (const auto& [Name, Fields] : Names)
						if (const auto* Lines = ei::acks::lines(Table, {Name}, Code); Lines && !Lines->empty())
						{
							if (ei::acks::pick(*Lines, 99, 0)) return UTF8_TO_TCHAR(Name.c_str());
							if (First.IsEmpty()) First = UTF8_TO_TCHAR(Name.c_str());
						}
				return First;
			};
			Guard->SpawnRecord.Voice = Voice(ei::acks::NPC_AGGRESSION);
			Killer->SpawnRecord.Voice = Voice(ei::acks::NPC_KILL);
			Hero->Stats.LifeSense = 20.f;
			Guard->Stats.LifeDetect = Killer->Stats.LifeDetect = 1.f;
			D.Report->SetBoolField(TEXT("remark_voices"), !Guard->SpawnRecord.Voice.IsEmpty() && !Killer->SpawnRecord.Voice.IsEmpty());
		}
		else if (Step == TEXT("personal"))
		{
			// A hero uses the very same kill code, privately on the commanding seat.
			UEIAudioSubsystem::Ack(Hero, ei::acks::NPC_KILL);
		}
		else
		{
			const bool bKill = Step == TEXT("kill");
			auto* Speaker = bKill ? Killer : Guard;
			auto* Mind = Cast<AEIUnitAI>(Speaker->GetController());
			if (!Mind || !Speaker->IsAlive() || Speaker->bPlayerUnit) { Result = TEXT("no NPC speaker"); return true; }
			TGuardValue<bool> Hidden(Speaker->bScriptHidden, Step == TEXT("unseen"));
			TGuardValue<ei::acks::Remarks> Pending(Mind->Remarks, ei::acks::Remarks{});
			// A script-hidden actor can still be in the remembered set for this tick.
			D.Report->SetBoolField(Step + TEXT("_noticed"), Observer->Sees(Speaker));
			D.Report->SetBoolField(Step + TEXT("_remembered"), Observer->HasNoticed(Speaker));
			if (auto* LocalHero = AEIPlayGameMode::MainHero(Mode))
				if (const auto* LocalAI = Cast<AEIUnitAI>(LocalHero->GetController()))
					D.Report->SetBoolField(Step + TEXT("_host_noticed"), LocalAI->Sees(Speaker) || LocalAI->HasNoticed(Speaker));
			const int32 Before = Mind->RemarksSaid;
			UEIAudioSubsystem::React(Speaker, bKill ? ei::acks::NPC_KILL : ei::acks::NPC_AGGRESSION);
			Mind->StepRemarks();
			Record(D, Step + TEXT("_said"), Mind->RemarksSaid - Before);
		}
	}
	else if (Cmd == TEXT("guestnotice") && Mode)
	{
		// GH-302: a hostile NPC far from the host's party, with the guest's hero put 6 m in front of it facing it
		// ("setup"); later ("read") what the NPC made of the guest: noticed, its target, its state. "hostsetup" puts
		// the host's own hero there instead, the control.
		static TWeakObjectPtr<AEIUnit> Watcher;
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* Host = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Body = Rest.StartsWith(TEXT("host")) ? Host : (Guests.IsEmpty() ? nullptr : Guests[0]);
		if (Rest == TEXT("setup") || Rest == TEXT("hostsetup"))
		{
			AEIUnit* Best = nullptr;
			double BestD = 0.0;
			for (AEIUnit* U : Mode->Units)
			{
				const auto* AI = U && Body && Host ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
				if (!AI || U->bPlayerUnit || !U->IsAlive() || U->bScriptHidden || !AI->IsHostile(Body) || !AI->CanFight()) continue;
				const double D2 = FVector::Dist2D(U->GetActorLocation(), Host->GetActorLocation());
				if (D2 < 4000.0 || (Best && D2 >= BestD)) continue;  // 40 m from the host, the nearest such
				Best = U;
				BestD = D2;
			}
			if (!Best || !Body || !Mode->Map) { Result = TEXT("no hostile far from the host"); return true; }
			Watcher = Best;
			const FVector Ahead = Best->GetActorLocation() + Best->GetActorForwardVector().GetSafeNormal2D() * 600.0;
			if (const auto* AI = Cast<AEIUnitAI>(Body->GetController())) const_cast<AEIUnitAI*>(AI)->ScriptStop();
			const float X = float(Ahead.X / 100.0), Y = float(-Ahead.Y / 100.0);
			Body->SetActorLocation(FVector(Ahead.X, Ahead.Y, Mode->Map->HeightAtEI(X, Y) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
			Body->SetActorRotation((Best->GetActorLocation() - Ahead).GetSafeNormal2D().Rotation());
			D.Report->SetNumberField(Rest + TEXT("_watcher"), double(Best->ScriptId));
			D.Report->SetStringField(Rest + TEXT("_watcher_proto"), Best->Prototype);
			D.Report->SetNumberField(Rest + TEXT("_host_m"), BestD / 100.0);
			D.Report->SetStringField(Rest + TEXT("_at"), FString::Printf(TEXT("%.1f,%.1f"), X, Y));
		}
		else
		{
			AEIUnit* W = Watcher.Get();
			const auto* AI = W ? Cast<AEIUnitAI>(W->GetController()) : nullptr;
			if (!AI || !Body) { Result = TEXT("no watcher"); return true; }
			D.Report->SetBoolField(Rest + TEXT("_noticed"), AI->HasNoticed(Body));
			D.Report->SetBoolField(Rest + TEXT("_hostile"), AI->IsHostile(Body));
			D.Report->SetBoolField(Rest + TEXT("_target"), AI->ActTarget() == Body || AI->CurrentTarget() == Body);
			D.Report->SetStringField(Rest + TEXT("_state"), AI->StateName());
			D.Report->SetNumberField(Rest + TEXT("_m"), FVector::Dist2D(W->GetActorLocation(), Body->GetActorLocation()) / 100.0);
			D.Report->SetBoolField(Rest + TEXT("_watcher_alive"), W->IsAlive());
			D.Report->SetBoolField(Rest + TEXT("_body_alive"), Body->IsAlive());
			D.Report->SetBoolField(Rest + TEXT("_body_party"), Body->bPlayerUnit);
			D.Report->SetNumberField(Rest + TEXT("_body_side"), Body->Side);
			D.Report->SetBoolField(Rest + TEXT("_body_hidden"), Body->bScriptHidden);
		}
	}
	else if (Cmd == TEXT("horrorcover") && Mode && Mode->CurrentZone == TEXT("gz1h"))
	{
		auto* Kir = AEIPlayGameMode::MainHero(Mode);
		auto* Kel = Mode->PartyMerc(2);
		auto* Grid = UEIGridNav::Get(World);
		AEIUnit* Horror = nullptr;
		for (AEIUnit* Unit : Mode->Units) if (Unit && Unit->ScriptId == 666666) { Horror = Unit; break; }
		const auto* AI = Horror ? Cast<AEIUnitAI>(Horror->GetController()) : nullptr;
		D.Report->SetBoolField(Rest + TEXT("_horror_present"), Horror != nullptr);
		D.Report->SetBoolField(Rest + TEXT("_horror_alive"), Horror && Horror->IsAlive());
		D.Report->SetBoolField(Rest + TEXT("_kir_present"), Kir != nullptr);
		D.Report->SetBoolField(Rest + TEXT("_kel_present"), Kel != nullptr);
		if (auto* Script = UEIScriptSubsystem::Get(World))
			D.Report->SetNumberField(Rest + TEXT("_escape_objective"), Script->Var("q.gz1h.q02h.2"));
		if (!AI || !Kir || !Kel || !Grid || !Grid->AppliesTo(Horror)) Result = TEXT("missing encounter or sight grid");
		else
		{
			FVector Eye = Horror->LogicLocation();
			Eye.Z = Horror->EyeZ(false);
			const auto* Target = AI->ActTarget();
			D.Report->SetNumberField(Rest + TEXT("_target_side"), Target ? Target->Side : -1);
			D.Report->SetNumberField(Rest + TEXT("_target_id"), Target ? Target->ScriptId : 0);
			D.Report->SetNumberField(Rest + TEXT("_seconds"), World->GetTimeSeconds());
			D.Report->SetNumberField(Rest + TEXT("_relation"), AEIMapActor::ReadRelation(Mode->Map, Horror->Side, Kir->Side));
			int32 GuardsAlive = 0;
			for (int64 GuardId : {980429, 997051, 997058, 997057, 997048, 997047, 997056, 997055})
				for (const AEIUnit* U : Mode->Units)
					if (U && U->ScriptId == GuardId && U->IsAlive()) { ++GuardsAlive; break; }
			D.Report->SetNumberField(Rest + TEXT("_guards_alive"), GuardsAlive);
			for (auto* Body : {Kir, Kel})
			{
				const FString Key = Rest + (Body == Kir ? TEXT("_kir_") : TEXT("_kel_"));
				FVector At = Body->LogicLocation(), Projected;
				D.Report->SetBoolField(Key + TEXT("walkable"), EINavQuery::Project(World, Body, At, 0.f, Projected, FVector::ZeroVector));
				D.Report->SetBoolField(Key + TEXT("prone"), Body->Stance == ei::play::StanceCrawl);
				D.Report->SetNumberField(Key + TEXT("x"), At.X / 100.);
				D.Report->SetNumberField(Key + TEXT("y"), -At.Y / 100.);
				At.Z = Body->EyeZ(true);
				D.Report->SetNumberField(Key + TEXT("sight_ray"), Grid->SightRay(Eye, At));
				D.Report->SetBoolField(Key + TEXT("noticed"), AI->HasNoticed(Body));
				D.Report->SetBoolField(Key + TEXT("target"), Target == Body);
				const auto* BodyAI = Cast<AEIUnitAI>(Body->GetController());
				D.Report->SetBoolField(Key + TEXT("alive"), Body->IsAlive());
				D.Report->SetBoolField(Key + TEXT("aggressive"), Body->bAggressive);
				D.Report->SetBoolField(Key + TEXT("pursuing"), BodyAI && BodyAI->ActTarget() == Horror);
			}
		}
	}
	else if (Cmd == TEXT("scriptdo") && Mode)
	{
		// An authored command run as the zone's script runs it, on the script host
		// ("scriptdo KillUnit(GetObject(1001009))" starts the LiA camp's escape, CL-152).
		auto* Script = UEIScriptSubsystem::Get(World);
		double Ignored = 0;
		FString Error;
		if (!Script) Result = TEXT("no script");
		else if (!Script->RecordedEval(Rest, false, Ignored, Error)) Result = Error.IsEmpty() ? FString(TEXT("refused")) : Error;
	}
	else if (Cmd == TEXT("scriptvalue") && Mode)
	{
		// "scriptvalue NAME EXPR": an authored expression's value (read only) as NAME, or its error as NAME_error.
		FString Name, Expression;
		auto* Script = UEIScriptSubsystem::Get(World);
		double Number = 0;
		FString Error;
		if (!Rest.Split(TEXT(" "), &Name, &Expression) || !Script) Result = TEXT("scriptvalue NAME EXPR");
		else if (Script->RecordedEval(Expression, true, Number, Error)) D.Report->SetNumberField(Name, Number);
		else D.Report->SetStringField(Name + TEXT("_error"), Error);
	}
	else if (Cmd == TEXT("hostclick") && Mode)
	{
		// The host's own mouse on a unit: "hostclick nearest" or "hostclick guest".
		auto* Session = UEICoopSessionSubsystem::Get(World);
		AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
		auto* HostPC = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
		AEIUnit* Best = nullptr;
		if (Rest == TEXT("self")) Best = Main;
		else if (Rest == TEXT("target")) Best = D.HostTarget.Get();
		else if (Rest == TEXT("body"))
		{
			for (AEIUnit* U : Mode->Units) if (U && U->LmpBodyOwner > 0) Best = U;
		}
		else if (Rest == TEXT("guest"))
		{
			const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			Best = Guests.IsEmpty() ? nullptr : Guests[0];
		}
		else
		{
			const auto Kind = Rest == TEXT("corpse") ? ENearProbe::Corpse : ENearProbe::Foe;
			Best = Cast<AEIUnit>(NearestProbeUnit(HostPC, Kind).Body);
		}
		Record(D, TEXT("host_click_entity"), Session && Best ? double(Session->EntityOf(Best)) : 0.0);
		if (!Best || !HostPC) Result = TEXT("no unit");
		else if (Rest == TEXT("corpse"))
		{
			// CL-218: the figure can be behind the ruins. Give the resolved body to the same field
			// click as the guest, without a pointer that might pick a lever beside it.
			D.HostTarget = Best;
			if (!HostPC->FieldOrderOn(uint64(Best->GetUniqueID()), Best, false, false, false)) Result = TEXT("refused");
		}
		else
		{
			// The camera over it, the way the player pans there.
			if (auto* Camera = Cast<AEICameraPawn>(HostPC->GetPawn())) {Camera->Follow(nullptr);Camera->Focus(Best->GetActorLocation());}
			D.HostTarget = Best;
			D.HostClickPending = 3;
		}
	}
	else if (Cmd == TEXT("hostfight") && Mode)
	{
		// What the host's fight did to its target.
		const AEIUnit* T = D.HostTarget.Get();
		const AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
		const AEIUnitAI* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
		// CL-952. A later revival must not overwrite the opponent's damage with the guest's health.
		const FString Prefix = Rest.IsEmpty() ? TEXT("host_target_") : Rest + TEXT("_");
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		Record(D, Prefix + TEXT("entity"), Session && T ? double(Session->EntityOf(T)) : 0.0);
		Record(D, Prefix + TEXT("hp"), T ? T->HP : -1.0);
		Record(D, Prefix + TEXT("max"), T ? T->Stats.MaxHP : -1.0);
		D.Report->SetBoolField(Prefix + TEXT("alive"), T && T->IsAlive());
		Record(D, TEXT("host_experience"), Main ? Main->Experience : -1.0);
		Record(D, TEXT("host_total_experience"), Main ? Main->TotalExperience : -1.0);
		D.Report->SetBoolField(TEXT("host_fighting"), AI && AI->HostileAct());
		if (AI)
		{
			D.Report->SetStringField(TEXT("host_ai"), AI->StateName());
			Record(D, TEXT("host_revive_orders"), AI->ReviveOrders);
			Record(D, TEXT("host_revives_done"), AI->RevivesDone);
			Record(D, TEXT("host_revives_stopped"), AI->RevivesStopped);
		}
		D.Report->SetStringField(TEXT("host_at"), Main ? Main->GetActorLocation().ToCompactString() : FString());
		if (const auto* HostPC = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World)))
		{
			Record(D, TEXT("host_selected"), HostPC->Selection().Num());
			Record(D, TEXT("host_revives_ordered"), HostPC->RevivesOrdered);
			D.Report->SetBoolField(TEXT("host_revive_target"), T && HostPC->ReviveTarget(const_cast<AEIUnit*>(T)) != nullptr);
			const AEIUnit* Hovered = HostPC->HoveredUnit();
			D.Report->SetStringField(TEXT("host_hovered"), Hovered ? Hovered->DisplayName : FString());
			float CX = 0, CY = 0;
			HostPC->FieldPointerAt(CX, CY);
			D.Report->SetStringField(TEXT("host_cursor"), FString::Printf(TEXT("%.0f,%.0f"), CX, CY));
			FVector2D TargetAt;
			if (T && HostPC->ProjectWorldLocationToScreen(T->GetActorLocation(), TargetAt)) D.Report->SetStringField(TEXT("host_target_at"), TargetAt.ToString());
		}
		if (T && Main) Record(D, TEXT("host_target_m"), FVector::Dist2D(T->GetActorLocation(), Main->GetActorLocation()) / 100.0);
	}
	else if (Cmd == TEXT("topic"))
	{
		auto* Talk = UEIBriefingSubsystem::Get(World);
		// "last": the row above Goodbye, where a trader's row stands (ei::talk::pending).
		const int32 Row = Rest == TEXT("last") && Talk && Talk->Box() ? Talk->Box()->TopicRows.Num() - 2 : FCString::Atoi(*Rest);
		if (Talk && Talk->Box() && Talk->Box()->Mode == SEIDialogBox::EMode::Topics && Talk->Box()->TopicRows.IsValidIndex(Row))
		{
			D.Report->SetStringField(TEXT("topic_row"), Talk->Box()->TopicRows[Row]);
			Talk->Box()->PickTopic(Row);
		}
		else Result = TEXT("no list");
	}
	else if (Cmd == TEXT("topicwhich"))
	{
		// The row whose title the host's list named, by its variable.
		auto* Talk = UEIBriefingSubsystem::Get(World);
		if (Talk && Talk->Box()) D.Report->SetNumberField(TEXT("topic_rows"), Talk->Box()->TopicRows.Num());
	}
	else if (Cmd == TEXT("talkmouth"))
	{
		TArray<TSharedPtr<FJsonValue>> Mouths;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			auto* Unit = Cast<AEIUnit>(*It);
			auto* Replica = Cast<AEICoopReplica>(*It);
			const auto* Figure = Unit ? Unit->Figure.Get() : Replica ? Replica->Figure.Get() : nullptr;
			if (!Figure || !Figure->HasMouth() || It->IsHidden()) continue;
			auto Row = MakeShared<FJsonObject>();
			const auto* View = Replica ? Replica->ReadView() : nullptr;
			Row->SetStringField(TEXT("prototype"), Unit ? Unit->Prototype : View ? UTF8_TO_TCHAR(View->appearance.prototype.c_str()) : TEXT(""));
			Row->SetBoolField(TEXT("replica"), Replica != nullptr);
			Row->SetBoolField(TEXT("speaking"), Figure->IsSpeaking());
			Row->SetNumberField(TEXT("toggles"), Figure->MouthToggles);
			Row->SetNumberField(TEXT("shown"), Figure->MouthShown());
			Mouths.Add(MakeShared<FJsonValueObject>(Row));
		}
		D.Report->SetArrayField(Rest, Mouths);
	}
	else if (Cmd == TEXT("talkreport"))
	{
		auto* Talk = UEIBriefingSubsystem::Get(World);
		if (Talk)
		{
			Record(D, Rest + TEXT("_started"), Talk->Started);
			Record(D, Rest + TEXT("_completed"), Talk->Completed);
			D.Report->SetStringField(Rest + TEXT("_last"), Talk->LastCompleted);
			Record(D, Rest + TEXT("_guest_dialogs"), Talk->GuestDialogsShown);
			D.Report->SetStringField(Rest + TEXT("_dialog_id"), Talk->ActiveVar());
			Record(D, Rest + TEXT("_guest_topics"), Talk->GuestTopicsShown);
			Record(D, Rest + TEXT("_shots"), Talk->Shots);
			Record(D, Rest + TEXT("_fallbacks"), Talk->ShotFallbacks);
			Record(D, Rest + TEXT("_cuts"), Talk->ShotCuts);  // CL-485
			Record(D, Rest + TEXT("_holds"), Talk->ShotHolds);  // CL-569
			Record(D, Rest + TEXT("_hold_presents"), UEIBriefingSubsystem::ShotHoldPresents.load());
			D.Report->SetStringField(Rest + TEXT("_luma"), FString::Join(Talk->CutLuma, TEXT(" ")));  // CL-558, -EICutLuma
			if (const AEIMapActor* Map = AEIMapActor::Find(World); Map && Talk->IsActive() && Talk->Shots > 0)
			{
				const FVector Eye = Talk->LastEye;
				D.Report->SetStringField(Rest + TEXT("_eye"), Eye.ToString());
				D.Report->SetStringField(Rest + TEXT("_target"), Talk->LastTarget.ToString());
				D.Report->SetNumberField(Rest + TEXT("_tries"), Talk->ShotTries);
				const double Ground = Map->HeightAtEI(Eye.X / 100, -Eye.Y / 100) * 100;
				D.Report->SetNumberField(Rest + TEXT("_eye_above_ground_cm"), Eye.Z - Ground);
			}
			D.Report->SetBoolField(Rest + TEXT("_active"), Talk->IsActive());
			if (Talk->Box()) D.Report->SetBoolField(Rest + TEXT("_voiced"), Talk->Box()->bVoiced);
			if (Talk->Box()) D.Report->SetNumberField(Rest + TEXT("_phrases"), Talk->Box()->PhraseCount());
			if (Talk->Box()) D.Report->SetStringField(Rest + TEXT("_box"), FString::Join(Talk->Box()->LineTexts(), TEXT("\n")));  // CL-353
			// CL-162: the third actor's spot and how far it faces from the midpoint of the other two (FaceCast).
			const AEIUnit* A = Talk->CastUnit(0);
			const AEIUnit* B = Talk->CastUnit(1);
			if (const AEIUnit* C = Talk->CastUnit(2); A && B && C && Talk->IsActive())
			{
				const FVector Mid = (A->GetActorLocation() + B->GetActorLocation()) * 0.5, At = C->GetActorLocation();
				const double Want = FMath::RadiansToDegrees(FMath::Atan2(Mid.Y - At.Y, Mid.X - At.X));
				D.Report->SetStringField(Rest + TEXT("_third"), C->MobName);
				D.Report->SetStringField(Rest + TEXT("_third_at"), FString::Printf(TEXT("%.2f,%.2f"), At.X / 100.0, -At.Y / 100.0));
				D.Report->SetNumberField(Rest + TEXT("_third_error_deg"), FMath::Abs(FMath::FindDeltaAngleDegrees(C->GetActorRotation().Yaw, Want)));
			}
			Record(D, Rest + TEXT("_zone_start_pass"), Talk->ZoneStartPass);
			Record(D, Rest + TEXT("_zone_start_rotations"), Talk->ZoneStartRotations);
			if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World))
			{
				Record(D, Rest + TEXT("_script_passes"), Script->PassesRun());
				Record(D, Rest + TEXT("_script_rotations"), Script->Rotations);
				Record(D, Rest + TEXT("_script_turns_done"), Script->TurnsDone);
				Record(D, Rest + TEXT("_script_steps_dropped"), Script->QueuedStepsDropped);
				Record(D, Rest + TEXT("_script_steps_held"), Script->CastStepsHeld);
			}
		}
	}
	else if (Cmd == TEXT("dialognext"))
	{
		auto* Talk = UEIBriefingSubsystem::Get(World);
		// The last phrase's close, as Enter then a click does.
		// A staging box has no conversation of its own yet (CL-392: a close ends the running one only): Space first.
		if (Talk && Talk->IsStaging()) Talk->SkipStaging();
		if (Talk && Talk->Box() && Talk->Box()->Mode != SEIDialogBox::EMode::Hidden) {Talk->Box()->Finish();}
		else Result = TEXT("no box");
	}
	else if (Cmd == TEXT("leave") && Mode)
	{
		// Session.leave_zone as the leave box's check sends it.
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		if (P[0] == TEXT("first"))
		{
			// The zone's first exit that leads somewhere.
			const auto* Day = UEIDaylightSubsystem::Get(World);
			FString To;
			int32 Entrance = 1;
			// An edge: the global map, as Session.leave_zone opens it.
			auto* Data = UEIGameDataSubsystem::Get(World);
			const ei::daylight::Campaign Map = Data && Data->IsOpen() ? ei::daylight::parseCampaign(Data->Game().text("map.txt")) : ei::daylight::Campaign();
			if (Day) for (const ei::daylight::ZoneExit& E : Day->Zone.exits)
			{
				const ei::daylight::Zone* Z = Map.zone(E.to);
				if (E.to != "none" && To.IsEmpty() && Z && Z->type == "edge") {To = UTF8_TO_TCHAR(E.to.c_str());Entrance = E.toExit;}
			}
			D.Report->SetStringField(TEXT("leave_to"), To);
			if (To.IsEmpty()) Result = TEXT("no exit");else Mode->LeaveToZone(To, Entrance);
		}
		else Mode->LeaveToZone(P[0], P.Num() > 1 ? FCString::Atoi(*P[1]) : 1);
	}
	else if (Cmd == TEXT("savehere") && Mode)
	{
		D.Report->SetBoolField(TEXT("saved"), Mode->SaveToSlot(*Rest));
	}
	else if (Cmd == TEXT("heroeffects") && Mode)
	{
		if (const AEIUnit* Hero = AEIPlayGameMode::MainHero(Mode))
		{
			auto Durations = MakeShared<FJsonObject>();
			for (const auto& [Name, Buff] : Hero->Buffs)
				Durations->SetNumberField(UTF8_TO_TCHAR(Name.c_str()), Buff.ticks);
			D.Report->SetObjectField(Rest + TEXT("_hero_effect_ticks"), Durations);
			D.Report->SetStringField(Rest + TEXT("_zone"), Mode->CurrentZone);
		}
	}
	else if (Cmd == TEXT("mergedreport"))
	{
        // After disconnect the frontend clears its live slot. The isolated driver
        // may still inspect the newest persisted co-op save without changing UI state.
        FString ProgressSlot=Fe->MergedSlot;
        if(ProgressSlot.IsEmpty())for(const auto& Entry:EISaves::List())
            if(Entry.Slot.StartsWith(TEXT("coop_"))){ProgressSlot=Entry.Slot;break;}
        D.Report->SetStringField(TEXT("merged_slot"),ProgressSlot);
		Record(D, TEXT("merged_count"), Fe->MergedCount);
		Record(D, TEXT("merge_seconds_max"), Fe->MergeSecondsMax);
		Record(D, TEXT("merge_seconds_total"), Fe->MergeSecondsTotal);
		Record(D, TEXT("merge_read_seconds_max"), Fe->MergeStepSecondsMax[0]);
		Record(D, TEXT("merge_apply_seconds_max"), Fe->MergeStepSecondsMax[1]);
		Record(D, TEXT("merge_write_seconds_max"), Fe->MergeStepSecondsMax[2]);
		Record(D, TEXT("merge_written_seconds_max"), Fe->MergeStepSecondsMax[3]);  // queued to on disk, off the game thread
		Record(D, TEXT("merge_base_reads"), Fe->MergeBaseReads);
		if (!ProgressSlot.IsEmpty())
		{
			if (const auto* Save = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(ProgressSlot), 0)))
			{
				Record(D, TEXT("merged_money"), Save->Money);
				int32 MergedItems = 0;
				for (const auto& Pair : Save->Bag) MergedItems += Pair.Value;
				Record(D, TEXT("merged_bag"), MergedItems);
				Record(D, TEXT("merged_vars"), Save->ScriptVars.Num());
				// coop_progress.gd credits.zones: the zones shared as they were left, in this save.
				Record(D, TEXT("merged_zones"), Save->Zones.Num());
				TArray<FString> ZoneIds;
				for (const FEISavedZone& Z : Save->Zones) ZoneIds.Add(Z.Id.ToLower());
				D.Report->SetStringField(TEXT("merged_zone_ids"), FString::Join(ZoneIds, TEXT(",")));
				Record(D, TEXT("merged_applied"), Save->CoopApplied.Num());
                int64 AppliedSequence=0;for(const auto& Row:Save->CoopApplied)AppliedSequence=FMath::Max(AppliedSequence,Row.Value);
                D.Report->SetNumberField(TEXT("merged_sequence"),double(AppliedSequence));
				if (!Save->Party.IsEmpty())
				{
					D.Report->SetStringField(TEXT("merged_hero"), Save->Party[0].Prototype);
					Record(D, TEXT("merged_experience"), Save->Party[0].Experience);
					D.Report->SetStringField(TEXT("merged_armors"), FString::Join(Save->Party[0].Armors, TEXT(",")));
				}
			}
		}
	}
	else if (Cmd == TEXT("questcuereport") && World)
	{
		const APlayerController* Local = World->GetFirstPlayerController();
		const AEIHUD* Hud = Local ? Cast<AEIHUD>(Local->GetHUD()) : nullptr;
		const auto* Audio = UEIAudioSubsystem::Get(World);
		const auto* Script = UEIScriptSubsystem::Get(World);
		if (!Hud || !Audio || !Script) Result = TEXT("quest presentation unavailable");
		else
		{
			D.Report->SetBoolField(Rest + TEXT("_pulse"), Hud->ClockDial.pulse);
			const auto* QuestSeat = Cast<AEICampaignViewController>(Local);
			D.Report->SetBoolField(Rest + TEXT("_objectives"), QuestSeat && QuestSeat->SeatObjectivesUp());
			Record(D, Rest + TEXT("_quest_sounds"), Script->QuestSounds);
			D.Report->SetStringField(Rest + TEXT("_ui_log"), FString::Join(Audio->UiLog, TEXT("|")));
		}
	}
	else if (Cmd == TEXT("journalreport"))
	{
		// What the journal shows on this process: the titles of the quests, from the same call.
		auto* Script = UEIScriptSubsystem::Get(World);
		TArray<FString> Titles;
		int32 Done = 0;
		if (Script)
		{
			const ei::play::JournalEntries E = Script->Journal();
			for (const std::string& Q : E.active) if (!Script->QuestDoc(Q).title.empty()) Titles.Add(UTF8_TO_TCHAR(Script->QuestDoc(Q).title.c_str()));
			Done = int32(E.done.size());
		}
		D.Report->SetStringField(Rest + TEXT("_journal_titles"), FString::Join(Titles, TEXT("|")));
		Record(D, Rest + TEXT("_journal_done"), Done);
	}
	else if (Cmd == TEXT("visitquestzones") && Mode)
	{
		// A test's history (shortcut): every side quest's zone counts as visited, as a long campaign has them.
		auto* Campaign = UEICampaignSubsystem::Get(World);
		for (const ei::sidequests::Quest& Q : EISideQuests::All(World))
		{
			const FString Zone = EISideQuests::ZoneOf(World, Q);
			if (Campaign && !Zone.IsEmpty()) Campaign->GuestZones.Add(Zone.ToLower());
		}
	}
	else if (Cmd == TEXT("sideoffers") && Mode)
	{
		bool bBusy = false;
		TArray<FString> Offered;
		for (const ei::sidequests::Quest* Q : EISideQuests::Offers(World, bBusy)) Offered.Add(UTF8_TO_TCHAR(Q->id.c_str()));
		D.Report->SetStringField(Rest + TEXT("_offers"), FString::Join(Offered, TEXT(",")));
	}
	else if (Cmd == TEXT("setvar") && Mode)
	{
		// A test's quest state (shortcut): "setvar q.gz1g.q1 1".
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		auto* Script = UEIScriptSubsystem::Get(World);
		if (Script && P.Num() == 2) Script->SetVar(TCHAR_TO_UTF8(*P[0]), FCString::Atof(*P[1]));
		else Result = TEXT("refused");
	}
	else return false;
	return true;
}

// Do's commands, part 6: belts, dials, faces, the minimap and boards, party roles, bodies, the guest HUD and the session's end.
bool RunBeltHudSessionCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("givebelt") && Mode)
	{
		// A test's item on the guest's belt (shortcut): an item id, or "wand" for the first
		// wand of the data whose spell is offensive and aimed at a unit; "... companion": on the guest's hire.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const bool bCompanion = Rest.EndsWith(TEXT(" companion"));
		const bool bHost = Rest.EndsWith(TEXT(" host"));
        const FString Spec = bCompanion ? Rest.LeftChop(10) : bHost ? Rest.LeftChop(5) : Rest;
		TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (bHost) Guests = {AEIPlayGameMode::MainHero(Mode)};
		if (bCompanion) Guests = Mode->PartyMerc(1) ? TArray<AEIUnit*>{Mode->PartyMerc(1)} : TArray<AEIUnit*>();
		auto* Data = UEIGameDataSubsystem::Get(World);
		FString Item = Spec;
		if ((Spec == TEXT("wand") || Spec == TEXT("groundwand")) && Data && Data->IsOpen())
		{
			Item.Reset();
			const ei::Database& Db = *Data->Game().db;
			// A wand as the constructor makes one: "<base>.<material>|<spell>".
			const std::string Spell = Spec == TEXT("groundwand") ? "fireball" : "arrow";
			const float Mana = float(ei::spells::parse(Db, Spell).mana);
			for (const ei::DbRow& Row : Db.table("quick_items"))
			{
				const std::string Base = ei::lower(ei::Database::text(Row, "name"));
				for (const ei::DbRow& Material : Db.table("materials"))
				{
					const std::string Id = Base + "." + ei::lower(ei::Database::text(Material, "name")) + "|" + Spell;
					if (Item.IsEmpty() && ei::shops::isWand(Db, Id) && ei::shops::charge(Db, Id) >= Mana) Item = UTF8_TO_TCHAR(Id.c_str());
				}
			}
		}
		if (Guests.IsEmpty() || !Guests[0] || Item.IsEmpty()) Result = TEXT("no item");
		else
		{
			Guests[0]->QuickItems.Insert(Item, 0);
			Guests[0]->RefreshLoad();
			D.Report->SetStringField(TEXT("given_belt"), Item);
		}
	}
	else if (Cmd == TEXT("wandchoice"))
    {
        // Recreate an already-armed choice to exercise village confirmation independently of the belt UI.
        const auto Choice = [&](auto* Seat)
        {
            uint64 Holder = 0;
            FString Item;
            if (!Seat || !Seat->FieldBeltItem(0, Item, Holder)) { Result = TEXT("no equipped wand"); return; }
            auto* Data = UEIGameDataSubsystem::Get(World);
            if (!Data || !Data->IsOpen() || !Data->Game().db) { Result = TEXT("no spell database"); return; }
            const FString Spell = UTF8_TO_TCHAR(ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*Item)).c_str());
            if (Spell != TEXT("fireball")) { Result = TEXT("expected the staged fireball wand"); return; }
            if (Rest == TEXT("arm")) Seat->SeatArmBelt(Holder, Item, Spell, 0);
            D.Report->SetBoolField(Rest + TEXT("_wand_armed"), Seat->FieldArmedBeltSlot() == 0);
        };
        if (PC) Choice(PC);
        else Choice(Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World)));
    }
	else if (Cmd == TEXT("beltreport"))
	{
		auto* Seat = Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World));
		const AEIHUD* Hud = Seat ? Cast<AEIHUD>(Seat->GetHUD()) : nullptr;
		if (!Hud) { Result = TEXT("no field HUD"); return true; }
		FString Item;
		uint64 Holder = 0;
		const bool bFilled = Seat->FieldBeltItem(0, Item, Holder);
		D.Report->SetNumberField(Rest + TEXT("_clicks"), Hud->BeltClicks);
		D.Report->SetNumberField(Rest + TEXT("_uses"), Seat->BeltUses);
		D.Report->SetStringField(Rest + TEXT("_item"), bFilled ? Item : FString());
	}
	else if (Cmd == TEXT("belt"))
	{
		// Both down/up pairs of "double" reach Slate before the next game frame.
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		const FVector2D Size = ViewportSize(Instance);
		const ei::hud::ItemPlace Place = ei::hud::beltPlace(FCString::Atoi(*P[0]), false, ei::hud::dialSize(float(Size.Y)), float(Size.X), float(Size.Y));
		const FVector2D At(Place.pixels.x + Place.pixels.w * 0.5f, Place.pixels.y + Place.pixels.h * 0.5f);
		SlateClick(Instance, At);
		if (P.Num() > 1) SlateClick(Instance, At);
	}
	else if (Cmd == TEXT("dial") && PC)
	{
		// A press on a dial's part, the real click: "dial move 3", "dial move -1", "dial clock 0".
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		const FVector2D Size = ViewportSize(Instance);
		const float Dial = ei::hud::dialSize(float(Size.Y));
		const float S = Dial / ei::hud::DialR;
		const bool bMove = P[0] == TEXT("move");
		const ei::hud::DialKind Kind = bMove ? ei::hud::DialKind::Move : ei::hud::DialKind::Clock;
		const int32 Want = FCString::Atoi(*P[1]);
		FVector2D Sum = FVector2D::ZeroVector;
		TArray<FVector2D> Hits;
		for (float Y = float(Size.Y) - Dial * 1.1f; Y < float(Size.Y); Y += 2.0f)
		{
			for (float X = bMove ? 0.0f : float(Size.X) - Dial * 1.1f; X < (bMove ? Dial * 1.1f : float(Size.X)); X += 2.0f)
			{
				if (ei::hud::dialHit(Kind, bMove ? X : X - float(Size.X), Y - float(Size.Y), S) == Want) {Hits.Add(FVector2D(X, Y));Sum += FVector2D(X, Y);}
			}
		}
		if (Hits.IsEmpty()) Result = TEXT("no part");
		else
		{
			// The part's own pixel nearest its middle: a sector's mean can lie outside it.
			const FVector2D Mean = Sum / double(Hits.Num());
			FVector2D Best = Hits[0];
			for (const FVector2D& H : Hits) if (FVector2D::DistSquared(H, Mean) < FVector2D::DistSquared(Best, Mean)) Best = H;
			SlateClick(Instance, Best);
		}
	}
	else if (Cmd == TEXT("clickface") && PC)
	{
		// The own hero's face on the guest's HUD, the real click.
		const FVector2D Size = ViewportSize(Instance);
		bool bHit = false;
		for (const auto& Face : AEIHUD::DrawnPartyFaces(*PC))
		{
			if (!Face.own) continue;
			const auto R = ei::coophud::pixels(Face.cell, float(Size.X), float(Size.Y));
			SlateClick(Instance, FVector2D(R.x + R.w * 0.5f, R.y + R.h * 0.5f));
			bHit = true;
			break;
		}
		if (!bHit) Result = TEXT("no face");
	}
	else if (Cmd == TEXT("minimapclick") && PC)
	{
		// A press on the minimap's picture, right of its centre.
		const FVector2D Size = ViewportSize(Instance);
		ei::hud::MapLayout L;
		L.width = float(Size.X);
		L.height = float(Size.Y);
		SlateClick(Instance, FVector2D(L.x(ei::hud::MinimapView.x + ei::hud::MinimapView.w * 0.7f), L.y(ei::hud::MinimapView.h * 0.5f)));
	}
	else if (Cmd == TEXT("escboard") && (Mode || PC))
	{
		// A board of this seat's Esc menu by its action, through the real click.
		auto* MenuSeat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
		const auto Menu = MenuSeat ? MenuSeat->FieldEscMenu() : nullptr;
		bool bHit = false;
		for (int32 I = 0; Menu.IsValid() && I < int32(ei::esc::Boards.size()) && !bHit; ++I)
		{
			if (Rest != UTF8_TO_TCHAR(ei::esc::Boards[size_t(I)].action) || I >= int32(Menu->BoardRects().size())) continue;
			const auto& R = Menu->BoardRects()[size_t(I)];
			SlateClick(Instance, Camp800(Instance, (R[0] + R[2]) * 0.5f, (R[1] + R[3]) * 0.5f));
			bHit = true;
		}
		if (!bHit) Result = TEXT("no board");
	}
	else if (Cmd == TEXT("lootoffer") && (Mode || PC))
	{
		// "lootoffer TAG" (AUD-2f31b03): this seat's loot rule and its shown loot marks, the facts its reticle, pad and
		// marks offer Loot by. TAG_player (this seat), TAG_may_none / _may_self / _may_other (FieldMayLoot for no
		// player's body, its own, the other player's), TAG_shown (marks shown), TAG_shown_foreign (host: of them, bodies
		// of another player).
		AEICampaignViewController* Seat = Mode ? Cast<AEICampaignViewController>(Instance->GetFirstLocalPlayerController(World))
			: static_cast<AEICampaignViewController*>(PC);
		if (!Seat) Result = TEXT("no seat");
		else
		{
			const int64 Me = Seat->FieldLocalPlayer();
			int64 Other = 0;
			if (Mode)
				if (const auto* Session = UEICoopSessionSubsystem::Get(World); Session && !Session->GuestHeroes().IsEmpty())
					Other = Session->HeroOwner(Session->GuestHeroes()[0]);
			D.Report->SetNumberField(Rest + TEXT("_player"), double(Me));
			D.Report->SetBoolField(Rest + TEXT("_may_none"), Seat->FieldMayLootFor(-1));
			D.Report->SetBoolField(Rest + TEXT("_may_self"), Seat->FieldMayLootFor(Me));
			D.Report->SetBoolField(Rest + TEXT("_may_other"), Seat->FieldMayLootFor(Other));
			TArray<FEISeatInteractUnit> Shown;
			Seat->FieldShownLoot(Shown);
			int32 Foreign = 0;
			for (const FEISeatInteractUnit& S : Shown)
				if (const AEIUnit* U = Cast<AEIUnit>(S.Body); U && U->LmpBodyOwner >= 0 && U->LmpBodyOwner != Me) ++Foreign;
			D.Report->SetNumberField(Rest + TEXT("_shown"), Shown.Num());
			D.Report->SetNumberField(Rest + TEXT("_shown_foreign"), Foreign);
		}
	}
	else if (Cmd == TEXT("sandstorm") && (Mode || PC))
	{
		// "sandstorm TAG [STATE]" (CL-547): this seat's storm; with STATE the host holds its storm there (Force), and
		// a guest shows what the host's view carries through the same ShowStorm. TAG_desert, TAG_state,
		// TAG_strength (the faded strength), TAG_shown (after the seat's option), TAG_streaks (last frame's).
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		AEISandStorm* Storm = AEISandStorm::Find(Mode ? static_cast<const UObject*>(Mode) : PC);
		if (P.Num() < 1 || !Storm) Result = TEXT("no storm");
		else
		{
			if (P.Num() > 1 && Mode) Storm->Force(FCString::Atoi(*P[1]));
			D.Report->SetBoolField(P[0] + TEXT("_desert"), Storm->bDesert);
			D.Report->SetNumberField(P[0] + TEXT("_state"), Storm->State());
			D.Report->SetNumberField(P[0] + TEXT("_strength"), Storm->Strength());
			D.Report->SetNumberField(P[0] + TEXT("_shown"), Storm->ShownStrength());
			D.Report->SetNumberField(P[0] + TEXT("_streaks"), Storm->StreaksDrawn);
		}
	}
	else if (Cmd == TEXT("escpad") && (Mode || PC))
	{
		// "escpad TAG BUTTON [hold]" (CL-360): a pad button on this seat's Esc signpost through its shared PadPress,
		// as the gamepad sends it; TAG_taken, and TAG_up / TAG_up_after: the menu before and a moment after.
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		auto* MenuSeat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
		const auto Menu = MenuSeat ? MenuSeat->FieldEscMenu() : nullptr;
		if (P.Num() < 2 || !Menu.IsValid()) Result = TEXT("no menu");
		else
		{
			const bool bHold = P.Num() > 2 && P[2] == TEXT("hold");
			D.Report->SetBoolField(P[0] + TEXT("_up"), Menu->IsUp());
			D.Report->SetBoolField(P[0] + TEXT("_taken"), Menu->PadPress(P[1], !bHold, bHold));
			D.Report->SetBoolField(P[0] + TEXT("_up_after"), Menu->IsUp());
		}
	}
	else if (Cmd == TEXT("optionscancel") && PC)
	{
		if (auto Options = PC->FieldOptions(); Options.IsValid() && Options->IsUp()) Options->Close();else Result = TEXT("not up");
	}
	else if (Cmd == TEXT("sideclick"))
	{
		// The panel's own rects, the real click: "sideclick close" or "sideclick <id>".
		SEISideQuests* Panel = World ? EISideQuests::Panel(World) : nullptr;
		if (!Panel || !Panel->IsUp()) Result = TEXT("not up");
		else if (Rest == TEXT("close")) SlateClick(Instance, FVector2D((Panel->CloseRect.Min + Panel->CloseRect.Max) * 0.5f));
		else
		{
			const int32 Row = Rest == TEXT("first") ? 0 : Panel->Offered.IndexOfByKey(Rest.ToLower());
			if (!Panel->AcceptRects.IsValidIndex(Row)) Result = TEXT("no offer");
			else
			{
				D.Report->SetStringField(TEXT("side_clicked"), Panel->Offered[Row]);
				SlateClick(Instance, FVector2D((Panel->AcceptRects[Row].Min + Panel->AcceptRects[Row].Max) * 0.5f));
			}
		}
	}
	else if (Cmd == TEXT("partyrole") && Mode)
	{
		// The script's party operations (shortcut): "partyrole HeroAlone", "partyrole Pretty",
		// "partyrole JunParty", "partyrole back", as the story's chapters run them.
		if (Rest == TEXT("back")) Mode->SetCurrentParty(FString());
		else
		{
			const ei::coopguest::Role Role = ei::coopguest::seedRole(TCHAR_TO_UTF8(*Rest));
			const FString Unit = UTF8_TO_TCHAR(Role.unit.c_str());
			Mode->CreateParty(Rest);
			Mode->AddPartyRecord(Rest + TEXT("::") + Unit, UTF8_TO_TCHAR(Role.prototype.c_str()));
			if (Role.copyStats) Mode->CopyPartyStats(TEXT("Hero"), Rest + TEXT("::") + Unit);
			if (Role.copyItems) Mode->CopyPartyItems(TEXT("Hero"), Rest + TEXT("::") + Unit);
			Mode->SetCurrentParty(Rest);
		}
		Mode->RedeployParty();
		D.Report->SetStringField(TEXT("current_party"), Mode->CurrentParty);
	}
	else if (Cmd == TEXT("charfigure"))
	{
		// The character screen's figure: "charfigure <name>".
		Record(D, Rest + TEXT("_frames"), Screen.IsValid() ? Screen->CharDollFrames : -1);
		D.Report->SetStringField(Rest + TEXT("_proto"), Screen.IsValid() ? Screen->CharDollProto : FString());
		D.Report->SetNumberField(Rest + TEXT("_turn"), Screen.IsValid() ? Screen->CharTurn : 0.0f);
	}
	else if (Cmd == TEXT("stagefigures"))
	{
		// "stagefigures <tag>": each portrait-stage figure's drawn part names and, in stage centimetres, the centre of its
		// hips and body parts ("hp", "bd") and of all its shown parts, as PlaceDoll measures them (CL-54).
		int32 N = 0;
		if (AEIPortraits* Stage = World ? AEIPortraits::Find(World) : nullptr)
		{
			TArray<UEIFigureComponent*> Figures;
			Stage->GetComponents(Figures);
			for (UEIFigureComponent* Figure : Figures)
			{
				const TArray<FString> Names = Figure->PartNames();
				const auto& Drawn = Figure->Parts();
				FBox Torso(ForceInit), All(ForceInit);
				TArray<FString> Shown;
				for (int32 I = 0; I < Drawn.Num(); ++I)
				{
					const UStaticMeshComponent* P = Drawn[I];
					if (!P || !P->IsVisible()) continue;
					const FBox B = P->CalcBounds(P->GetComponentTransform()).GetBox();
					All += B;
					const FString Name = Names.IsValidIndex(I) ? Names[I] : TEXT("?");
					Shown.Add(Name);
					if (Name == TEXT("hp") || Name == TEXT("bd")) Torso += B;
				}
				const FString Key = FString::Printf(TEXT("%s_f%d_"), *Rest, N++);
				D.Report->SetStringField(Key + TEXT("parts"), FString::Join(Shown, TEXT(",")));
				D.Report->SetNumberField(Key + TEXT("torso_x"), Torso.IsValid ? Torso.GetCenter().X : 0.0);
				D.Report->SetNumberField(Key + TEXT("torso_y"), Torso.IsValid ? Torso.GetCenter().Y : 0.0);
				D.Report->SetNumberField(Key + TEXT("torso_z"), Torso.IsValid ? Torso.GetCenter().Z : 0.0);
				D.Report->SetNumberField(Key + TEXT("all_x"), All.IsValid ? All.GetCenter().X : 0.0);
				D.Report->SetNumberField(Key + TEXT("all_y"), All.IsValid ? All.GetCenter().Y : 0.0);
				D.Report->SetNumberField(Key + TEXT("origin_x"), Figure->GetComponentLocation().X);
				D.Report->SetNumberField(Key + TEXT("origin_y"), Figure->GetComponentLocation().Y);
			}
			D.Report->SetNumberField(Rest + TEXT("_pivot_cm"), Stage->DollPivotCm);
		}
		D.Report->SetNumberField(Rest + TEXT("_figures"), N);
	}
	else if (Cmd == TEXT("stagehold"))
	{
		// "stagehold 1|0": the preview figures on the portrait stage (the character screen's doll among them) hold their
		// clip's time, so shots taken while the doll turns differ by the turn alone, not by the idle's sway (CL-54).
		const bool bHold = Rest != TEXT("0");
		int32 Held = 0;
		if (AEIPortraits* Stage = World ? AEIPortraits::Find(World) : nullptr)
		{
			TArray<UEIFigureComponent*> Figures;
			Stage->GetComponents(Figures);
			for (UEIFigureComponent* Figure : Figures)
			{
				Figure->HoldTime(bHold);
				++Held;
			}
		}
		D.Report->SetNumberField(TEXT("stage_held"), Held);
		if (Held == 0) Result = TEXT("no stage figures");
	}
	else if (Cmd == TEXT("bodysay") && Mode)
	{
		// The chat names the guest's body in this zone ("body <entity>"): only its owner may loot it.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		bool bFound = false;
		for (const AEIUnit* U : Mode->Units)
		{
			if (U && U->LmpBodyOwner > 0 && !U->IsAlive() && Session)
			{
				D.Report->SetStringField(TEXT("body_loot"), FString::Join(U->Loot, TEXT(",")));
				D.Report->SetStringField(TEXT("body_name"), U->DisplayName);
				Session->HostSay(FString::Printf(TEXT("body %lld"), Session->EntityOf(U)));
				bFound = true;
				break;
			}
		}
		if (!bFound) Result = TEXT("no body");
	}
	else if (Cmd == TEXT("lmp_give_guest") && Mode)
	{
		// Host: one item into the first guest's own bag (a find of its own; audit 2026-11-10 LMP purse).
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const int64 Owner = Session && !Session->GuestHeroes().IsEmpty() ? Session->HeroOwner(Session->GuestHeroes()[0]) : -1;
		TMap<FString, int32>* Bag = Session && Owner > 0 ? Session->LiveBag(Owner) : nullptr;
		if (Bag && !Rest.IsEmpty()) {Bag->FindOrAdd(Rest) += 1;GivenGuestItem() = Rest;}
		else Result = TEXT("no guest purse");
	}
	else if (Cmd == TEXT("bodyreport") && Mode)
	{
		const auto* Lmp = UEILmpSubsystem::Get(World);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		// The item lmp_give_guest gave: in the guest's own bag, the host's, and a body's loot.
		if (const FString& Item = GivenGuestItem(); !Item.IsEmpty())
		{
			const int64 Owner = Session && !Session->GuestHeroes().IsEmpty() ? Session->HeroOwner(Session->GuestHeroes()[0]) : -1;
			const TMap<FString, int32>* Bag = Session && Owner > 0 ? Session->LiveBag(Owner) : nullptr;
			Record(D, Rest + TEXT("_guest_item"), Bag ? Bag->FindRef(Item) : -1);
			const auto* HostGS = World->GetGameState<AEIPlayGameState>();
			// Outside a purse scope the game state holds the host's own bag.
			Record(D, Rest + TEXT("_host_item"), HostGS ? HostGS->Bag.FindRef(Item) : -1);
			int32 InBody = 0;
			for (const AEIUnit* U : Mode->Units)
				if (U && U->LmpBodyOwner >= 0)
					for (const FString& Spec : U->Loot) InBody += Spec.StartsWith(Item) ? 1 : 0;
			Record(D, Rest + TEXT("_body_item"), InBody);
		}
		int32 Bodies = 0;
		for (const AEIUnit* U : Mode->Units) Bodies += U && U->LmpBodyOwner >= 0 ? 1 : 0;
		Record(D, Rest + TEXT("_bodies"), Bodies);
		if (Lmp)
		{
			Record(D, Rest + TEXT("_bodies_left"), Lmp->BodiesLeft);
			Record(D, Rest + TEXT("_bodies_looted"), Lmp->BodiesLooted);
			Record(D, Rest + TEXT("_tolls"), Lmp->Tolls);
			if (Session && !Session->GuestHeroes().IsEmpty()) Record(D, Rest + TEXT("_guest_purse"), Lmp->PurseOf(Session->HeroOwner(Session->GuestHeroes()[0])));
		}
		if (const auto* GS = World->GetGameState<AEIPlayGameState>()) Record(D, Rest + TEXT("_host_money"), GS->Money);
		// AUD-33ac017: the host's minimap marks only its own bodies (the guest's body is not its).
		if (const auto* HostPC = World->GetFirstPlayerController(); const auto* HostHud = HostPC ? Cast<AEIHUD>(HostPC->GetHUD()) : nullptr)
		{
			Record(D, Rest + TEXT("_minimap_bodies"), HostHud->MapBodies);
			Record(D, Rest + TEXT("_minimap_feeds"), HostHud->MapFeeds);
		}
		if (Session) Session->GuestFields(*D.Report);
	}
	else if (Cmd == TEXT("leaveanswer") && PC)
	{
		// The leave box's own answer: "leaveanswer 1" for yes.
		if (PC->IsLeaveBoxUp()) PC->AnswerLeaveBox(FCString::Atoi(*Rest) != 0);
		else Result = TEXT("no box");
	}
	else if (Cmd == TEXT("guesthud") && PC)
	{
		// What a guest's field shows, under the name given.
		const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
		const FEICoopGuestView& R = PC->GuestRecord();
		const FString Pre = Rest + TEXT("_");
		Record(D, Pre + TEXT("shared_clock"), R.Clock);
		if (Overlay.IsValid()) Record(D, Pre + TEXT("player_names"), Overlay->NamesDrawn());
		D.Report->SetStringField(Pre + TEXT("belt_pending"), PC->GuestBeltPending());
		D.Report->SetStringField(Pre + TEXT("spell_pending"), PC->SeatArmedSpell());
		Record(D, Pre + TEXT("spell_double_taps"), PC->SpellDoubleTaps);
		Record(D, Pre + TEXT("spell_refusals"), PC->SpellRefusals);
		D.Report->SetBoolField(Pre + TEXT("aim_wheel_up"), PC->FieldAimWheelUp());
		D.Report->SetBoolField(Pre + TEXT("menu_up"), PC->FieldEscMenuUp());
		D.Report->SetStringField(Pre + TEXT("spell_refusal"), PC->LastSpellRefusal);
		if (const auto* Own = PC->HUDView(OwnHeroEntity(PC)); Own && !Own->spells.empty())
		{
			FString Needs;
			for (const auto& Need : Own->spells[0].needs) Needs += FString::Printf(TEXT("%d %d "), Need.have, Need.need);
			D.Report->SetStringField(Pre + TEXT("spell0_needs"), Needs.TrimEnd());
		}
		Record(D, Pre + TEXT("belt_picks"), PC->BeltPicks);
		Record(D, Pre + TEXT("belt_aims"), PC->GuestBeltAims);
		Record(D, Pre + TEXT("belt_refused"), PC->BeltRefusals);
		// game.gd "ack" to this player and its own selections said here (EICoopGuestAcks.cpp).
		Record(D, Pre + TEXT("acks"), PC->GuestAcks());
		Record(D, Pre + TEXT("acks_refused"), PC->GuestAcksRefused);
		Record(D, Pre + TEXT("quick_sent"), PC->GuestQuickSent);
		Record(D, Pre + TEXT("quick_refused"), PC->FieldQuicksRefused);
		const auto* HeroView = PC->HUDView(PC->GuestOwnEntity());  // gait and mode are the hero view's (CL-36)
		Record(D, Pre + TEXT("gait"), HeroView ? ei::unitview::gait(*HeroView) : -1);
		D.Report->SetBoolField(Pre + TEXT("aggressive"), HeroView && HeroView->aggressive);
		Record(D, Pre + TEXT("clock"), R.Clock);
		Record(D, Pre + TEXT("permissions"), R.Permissions);
		Record(D, Pre + TEXT("money"), R.Money);
		Record(D, Pre + TEXT("hostile"), R.Hostile.Num());
		D.Report->SetBoolField(Pre + TEXT("menu_up"), PC->FieldEscMenuUp());
		const auto QuitBox = PC->FieldEscQuestion();
		const auto Options = PC->FieldOptions();
		D.Report->SetBoolField(Pre + TEXT("box_up"), QuitBox && QuitBox->IsUp());
		D.Report->SetBoolField(Pre + TEXT("leave_up"), PC->IsLeaveBoxUp());
		D.Report->SetBoolField(Pre + TEXT("options_up"), Options && Options->IsUp());
		D.Report->SetBoolField(Pre + TEXT("objectives_up"), PC->SeatObjectivesUp());
		Record(D, Pre + TEXT("selection_size"), double(PC->HUDSelection().selected().size()));
		if (const auto* Camera = PC->HUDCameraPawn())
		{
			D.Report->SetStringField(Pre + TEXT("camera"), Camera->GetActorLocation().ToCompactString());
			D.Report->SetBoolField(Pre + TEXT("camera_active"), PC->GetViewTarget() == Camera);
			if (const AActor* Hero = PC->HUDSubject(PC->GuestOwnEntity()))
				Record(D, Pre + TEXT("camera_hero_distance"), FVector::Dist2D(Camera->GetActorLocation(), Hero->GetActorLocation()));
		}
		if (Hud)
		{
			// AUD-33ac017: the guest's own LMP bodies on its minimap (the original's multiplayer diamonds).
			Record(D, Pre + TEXT("minimap_bodies"), Hud->MapBodies);
			Record(D, Pre + TEXT("minimap_feeds"), Hud->MapFeeds);
			Record(D, Pre + TEXT("field_faces"), Hud->FacesDrawn);
			Record(D, Pre + TEXT("field_spells"), Hud->SpellTiles);
			Record(D, Pre + TEXT("field_strip"), Hud->StripShown);
			D.Report->SetBoolField(Pre + TEXT("field_visible"), Hud->FieldWidgetsVisible());
			Record(D, Pre + TEXT("tutorial_received"), EICoopBroadcast::Counts().Tutorials);
			Record(D, Pre + TEXT("movies"), EICoopBroadcast::Counts().Movies);
			Record(D, Pre + TEXT("movies_done"), EICoopBroadcast::Counts().Acks);
			Record(D, Pre + TEXT("movies_released"), EICoopBroadcast::Counts().Releases);
			Record(D, Pre + TEXT("endings"), EICoopBroadcast::Counts().Endings);
			Record(D, Pre + TEXT("tutorial_requests"), Hud->TutorialRequests);
			Record(D, Pre + TEXT("tutorial_cues"), Hud->TutorialCues);
			Record(D, Pre + TEXT("tutorial_guide_opens"), Hud->GuideOpens);
			D.Report->SetStringField(Pre + TEXT("tutorial_topic"), UTF8_TO_TCHAR(Hud->Tutorial.current.c_str()));
			D.Report->SetBoolField(Pre + TEXT("tutorial_expanded"), Hud->Tutorial.expanded);
			D.Report->SetBoolField(Pre + TEXT("tutorial_guide"), Hud->IsGuideUp());
			const auto ReportBounds = [&](const TCHAR* Name, const FBox2D& Box)
			{
				TArray<TSharedPtr<FJsonValue>> Bounds;
				if (Box.bIsValid)
				{
					for (const double Edge : {Box.Min.X, Box.Min.Y, Box.Max.X, Box.Max.Y})
						Bounds.Add(MakeShared<FJsonValueNumber>(Edge));
				}
				D.Report->SetArrayField(Pre + Name, Bounds);
			};
			ReportBounds(TEXT("tutorial_card"), Hud->TutorialCard);
			ReportBounds(TEXT("tutorial_cue"), Hud->TutorialCue);
			ReportBounds(TEXT("tutorial_book"), Hud->TutorialBook);
			FJsonObject Input;
			PC->HUDFields(Input);
			Record(D, Pre + TEXT("tutorial_orders"), Input.GetNumberField(TEXT("hud_move_requests")) + Input.GetNumberField(TEXT("hud_stop_requests"))
				+ Input.GetNumberField(TEXT("hud_attack_requests")) + Input.GetNumberField(TEXT("hud_cast_requests")));
			RecordFieldLog(D, Pre, *Hud);
			D.Report->SetBoolField(Pre + TEXT("journal_open"), Hud->IsJournalOpen());
			Record(D, Pre + TEXT("journal_total"), Hud->JournalTotal);
			Record(D, Pre + TEXT("journal_drawn"), Hud->JournalLinesDrawn);
			D.Report->SetStringField(Pre + TEXT("map_texture"), Hud->MapTexture);
			Record(D, Pre + TEXT("map_tris"), Hud->MapTris);
			Record(D, Pre + TEXT("map_marks"), Hud->MapMarks);
			Record(D, Pre + TEXT("map_units"), Hud->MapUnits);
			Record(D, Pre + TEXT("map_hostile"), Hud->MapHostile);
			Record(D, Pre + TEXT("map_exits"), Hud->MapExits);
			Record(D, Pre + TEXT("map_gotos"), Hud->MapGotos);
			Record(D, Pre + TEXT("map_clicks"), Hud->MapClicks);
			D.Report->SetBoolField(Pre + TEXT("map_open"), Hud->MinimapState().open);
			Record(D, Pre + TEXT("dial_tris"), Hud->DialTris);
			Record(D, Pre + TEXT("dial_clicks"), Hud->DialClicks);
			Record(D, Pre + TEXT("move_selected"), Hud->MoveDial.selected);
			Record(D, Pre + TEXT("move_aggression"), Hud->MoveDial.aggression);
			Record(D, Pre + TEXT("clock_selected"), Hud->ClockDial.selected);
			D.Report->SetBoolField(Pre + TEXT("clock_pulse"), Hud->ClockDial.pulse);
		}
		if (SEISideQuests* Panel = World ? EISideQuests::Panel(World) : nullptr)
		{
			D.Report->SetBoolField(Pre + TEXT("side_up"), Panel->IsUp());
			D.Report->SetStringField(Pre + TEXT("side_offers"), FString::Join(Panel->Offered, TEXT(",")));
			D.Report->SetStringField(Pre + TEXT("side_lines"), FString::Join(Panel->ShownLines, TEXT("|")).Left(400));
		}
		if (Overlay.IsValid()) D.Report->SetStringField(Pre + TEXT("last_line"), Overlay->LastLine());
	}
	else if (Cmd == TEXT("noticeload") && PC)
	{
		if (auto Notice = PC->FieldDeathNotice(); Notice.IsValid())
		{
			D.Report->SetBoolField(TEXT("notice_may_load"), Notice->bAllowLoad);
			Notice->Choose(Rest == TEXT("load") ? SEIDeathNotice::Load : SEIDeathNotice::Hide);
		}
		else Result = TEXT("no notice");
	}
	else if (Cmd == TEXT("tomenu")) Fe->LeaveToMenu();
	// The Multiplayer screen's "Start from" / "Bring" choices by slot (the cycling order changes as saves appear).
	else if (Cmd == TEXT("startslot")) {Fe->RefreshStartSaves();if (Fe->StartSlots.Contains(Rest)) Fe->StartSlot = Rest;else Result = TEXT("no such save");}
	else if (Cmd == TEXT("bringslot"))
	{
		// "merged": the newest "Co-op: <host>" save (coop_<host>_<time>).
		Fe->RefreshStartSaves();
		FString Slot = Rest;
		if (Rest == TEXT("merged"))
		{
			Slot.Reset();
			for (const FString& S : Fe->StartSlots) if (S.StartsWith(TEXT("coop_")) && S > Slot) Slot = S;
		}
		if (!Slot.IsEmpty() && Fe->StartSlots.Contains(Slot)) Fe->BringSlot = Slot;else Result = TEXT("no such save");
	}
	else if (Cmd == TEXT("quit")) {Finish(D, TEXT("PASS"));FPlatformMisc::RequestExit(false);}
	else if (Cmd == TEXT("fail")) {Finish(D, Rest);FPlatformMisc::RequestExit(false);}
	else return false;
	return true;
}
}  // namespace EICoopMenuDriver
