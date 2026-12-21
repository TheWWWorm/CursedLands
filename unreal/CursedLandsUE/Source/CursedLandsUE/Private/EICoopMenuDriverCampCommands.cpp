// Co-op menu driver: Do's camp, host report, exit, experience, weapon, gift and tutorial duel commands.
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EIUnitAI.h"
#include "EICoopSessionSubsystem.h"
#include "EIScriptSubsystem.h"
#include "EIHostilitySubsystem.h"
#include "EIMusicSubsystem.h"
#include "EIOptions.h"
#include "EILmpWorlds.h"
#include "EILmp.h"
#include "EICampaignSubsystem.h"
#include "EIPlayGameState.h"
#include "EIText.h"
#include "EIUnitFog.h"
#include "EIBriefings.h"
#include "EIGridNav.h"
#include "EICoopPlayerController.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_fog.h"
#include "EIFormats_unit_view.h"
#include "Misc/App.h"
#include <algorithm>
#include "EIPortraits.h"
#include "EngineUtils.h"

namespace EICoopMenuDriver
{
// Do's commands, part 4: the camp, host reports, exits, experience, weapons, gifts and the tutorial duel.
bool RunCampHostCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("camp"))
	{
		// The camp screen's own rects, through a real click: "top N", "armor N", "bag N",
		// "side <id>", "train <row>" (the skills widget's row), "point X Y".
		auto* Camp = UEICampSubsystem::Get(World);
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		const auto Center = [&](const auto& R) {return Camp800(Instance, R.x + R.w * 0.5f, R.y + R.h * 0.5f);};
		if (!Camp || !Camp->IsOpen() || P.IsEmpty()) Result = TEXT("closed");
		else if (P[0] == TEXT("top")) SlateClick(Instance, Center(ei::camp::topRect(FCString::Atoi(*P[1]))));
		else if (P[0] == TEXT("step"))
		{
			// CL-351: the hero plate's arrow, "step 1" or "step -1", at the middle of where the screen takes its click.
			const int32 Dir = P.Num() > 1 ? FCString::Atoi(*P[1]) : 1;
			int32 Points = 0;
			FVector2D Sum = FVector2D::ZeroVector;
			for (int32 X = 0; X < 800; ++X)
				for (int32 Y = 0; Y < 600; ++Y)
					if (ei::camp::heroStepAt(float(X), float(Y)) == Dir) { Sum += FVector2D(X, Y); ++Points; }
			if (Points) SlateClick(Instance, Camp800(Instance, float(Sum.X / Points), float(Sum.Y / Points)));
			else Result = TEXT("no arrow");
		}
		else if (P[0] == TEXT("armor")) SlateClick(Instance, Center(ei::camp::armorRect(FCString::Atoi(*P[1]))));
		else if (P[0] == TEXT("bag")) SlateClick(Instance, Center(ei::camp::bagRect(FCString::Atoi(*P[1]))));
		else if (P[0] == TEXT("goods")) SlateClick(Instance, Camp800(Instance, 100.0f + FCString::Atof(*P[1]) * 100.0f, 50.0f));
		else if (P[0] == TEXT("bagfree"))
		{
			// The first bag cell with a piece left, whose id holds the word when one is given.
			bool bHit = false;
			for (int32 I = 0; I < Camp->Screen->ShownBag.Num() && !bHit; ++I)
			{
				const FString& It = Camp->Screen->ShownBag[I];
				if (!It.IsEmpty() && Camp->Screen->BagLeft(It) > 0 && (P.Num() < 2 || It.Contains(P[1])))
				{
					SlateClick(Instance, Center(ei::camp::bagRect(I)));
					bHit = true;
				}
			}
			if (!bHit) Result = TEXT("no piece");
		}
		else if (P[0] == TEXT("untrainfirst"))
		{
			bool bHit = false;
			for (const ei::camp::SkillLine& L : Camp->Screen->Skills.lines)
			{
				if (L.removable && L.kind == ei::camp::SkillLine::Skill) {SlateClick(Instance, Center(ei::camp::unlearnArea(L)), EKeys::RightMouseButton);bHit = true;break;}
			}
			if (!bHit) Result = TEXT("no row");
		}
		else if (P[0] == TEXT("refundbutton")) SlateClick(Instance, Center(Camp->Screen->Refund.rect));
		else if (P[0] == TEXT("reset"))
		{
			// The reset dialog's row of that action, in window pixels as it was laid out.
			bool bHit = false;
			for (int32 I = 0; I < Camp->Screen->DialogLayout.Num() && I < int32(Camp->Screen->DialogRows.size()); ++I)
			{
				const auto& Row = Camp->Screen->DialogRows[size_t(I)];
				if (Row.kind == ei::camp::DialogRow::Button && Row.action == FCString::Atoi(*P[1]))
				{
					SlateClick(Instance, Camp->Screen->DialogLayout[I].Box.GetCenter());
					bHit = true;
				}
			}
			if (!bHit) Result = TEXT("no row");
		}
		else if (P[0] == TEXT("side"))
		{
			bool bHit = false;
			for (const ei::camp::SideButton& B : ei::camp::sideButtons())
			{
				if (B.id == TCHAR_TO_UTF8(*P[1])) {SlateClick(Instance, Center(B.dest));bHit = true;break;}
			}
			if (!bHit) Result = TEXT("no button");
		}
		else if (P[0] == TEXT("mode")) Camp->Screen->SetMode(P[1]);
		else if (P[0] == TEXT("trainfirst"))
		{
			bool bHit = false;
			for (const ei::camp::SkillLine& L : Camp->Screen->Skills.lines)
			{
				if (!L.command.empty() && L.kind == ei::camp::SkillLine::Skill) {SlateClick(Instance, Center(L.hit));bHit = true;break;}
			}
			if (!bHit) Result = TEXT("no row");
		}
		D.Report->SetStringField(TEXT("camp_last"), Camp ? Camp->LastPress : FString());
	}
	else if (Cmd == TEXT("monitor_music"))
	{
		// Exercise a nonzero stream gain in the mixer while its final output is muted.
		if (!FApp::IsAudioMuted() || !EIOptions::Set("volume_stream", FCString::Atoi(*Rest)))
			Result = TEXT("requires muted audio output and a valid stream volume");
	}
	else if (Cmd == TEXT("musicreport"))
	{
		const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(World);
		if (!Music) { Result = TEXT("no music subsystem"); return true; }
		const auto& Rules = Music->Rules();
		const auto Playlist = ei::music::tracks(Rules.table, Rules.allod, "Constructor");
		auto Row = MakeShared<FJsonObject>();
		Row->SetBoolField(TEXT("shop"), Rules.mode == ei::music::Mode::Constructor);
		Row->SetBoolField(TEXT("zone"), Rules.mode == ei::music::Mode::Zone);
		Row->SetStringField(TEXT("track"), UTF8_TO_TCHAR(Rules.current().c_str()));
		Row->SetBoolField(TEXT("authored_shop_track"), std::find(Playlist.begin(), Playlist.end(), Rules.current()) != Playlist.end());
		Row->SetNumberField(TEXT("switches"), Music->ShopSwitches);
		Row->SetNumberField(TEXT("decodes"), Music->Decodes);
		Row->SetNumberField(TEXT("sample"), Music->DeckPosition());
		D.Report->SetObjectField(Rest, Row);
	}
	else if (Cmd == TEXT("campreport"))
	{
		auto* Camp = UEICampSubsystem::Get(World);
		D.Report->SetBoolField(Rest + TEXT("_open"), Camp && Camp->IsOpen());
		D.Report->SetBoolField(Rest + TEXT("_available"), Camp && Camp->CampAvailable());
		CharacterFields(D, Rest + TEXT("_"), Camp ? Camp->Character() : nullptr, World);
		if (Camp)
		{
			D.Report->SetStringField(Rest + TEXT("_last"), Camp->LastPress);
			D.Report->SetBoolField(Rest + TEXT("_can_step"), Camp->CanStepHero());
			Record(D, Rest + TEXT("_refusals"), Camp->Refusals);
			Record(D, Rest + TEXT("_shop"), Camp->ShopId);
			D.Report->SetStringField(Rest + TEXT("_press_sounds"), FString::Join(Camp->PressSounds, TEXT(",")));
			Record(D, Rest + TEXT("_hero_steps"), Camp->HeroSteps);
			if (Camp->Screen.IsValid())
			{
				D.Report->SetStringField(Rest + TEXT("_constr_ready"), UTF8_TO_TCHAR(Camp->Screen->Constr.ready.c_str()));
				D.Report->SetStringField(Rest + TEXT("_constr_bp"), UTF8_TO_TCHAR(Camp->Screen->Constr.bp.c_str()));
				D.Report->SetStringField(Rest + TEXT("_constr_mat"), UTF8_TO_TCHAR(Camp->Screen->Constr.mat.c_str()));
			}
			if (Camp->Screen.IsValid())
			{
				FString Shown;
				for (const std::string& Side : Camp->Screen->Sides()) Shown += FString(UTF8_TO_TCHAR(Side.c_str())) + TEXT(",");
				D.Report->SetStringField(Rest + TEXT("_sides"), Shown);
				D.Report->SetStringField(Rest + TEXT("_shown_bag"), FString::Join(Camp->Screen->ShownBag, TEXT(",")));
				D.Report->SetStringField(Rest + TEXT("_shown_goods"), FString::Join(Camp->Screen->ShownGoods, TEXT(",")));
				Record(D, Rest + TEXT("_goods_filter"), Camp->Screen->GoodsFilter[Camp->Screen->SpellGoods() ? 1 : 0]);
				Record(D, Rest + TEXT("_bag_filter"), Camp->Screen->Filter);
			}
			D.Report->SetNumberField(Rest + TEXT("_goods"), Camp->ShopGoods().Num());
			if (Camp->Screen.IsValid()) D.Report->SetStringField(Rest + TEXT("_mode"), Camp->Screen->Mode);
			if (Camp->Screen.IsValid())
			{
				Record(D, Rest + TEXT("_figures"), Camp->Screen->Figures);
				D.Report->SetStringField(Rest + TEXT("_red_items"), FString::Join(Camp->Screen->RedItems, TEXT(",")));
				if (Camp->Screen->IsSkills())
				{
					const auto Deal = Camp->Screen->Deal();
					Record(D, Rest + TEXT("_level_cost"), Deal.total);
					D.Report->SetBoolField(Rest + TEXT("_level_ready"), Deal.can && Deal.cancel);
				}
				D.Report->SetStringField(Rest + TEXT("_shown_name"), Camp->Screen->HeroName);
				D.Report->SetStringField(Rest + TEXT("_top0"), Camp->Screen->Top[0]);
				Record(D, Rest + TEXT("_clicks"), Camp->Screen->Clicks);
			}
		}
	}
	else if (Cmd == TEXT("hostreport") && Mode)
	{
		// The host's record of the guest's hero and purse: the authority.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		HeroFields(D, Rest + TEXT("_"), Guests.IsEmpty() ? nullptr : Guests[0], nullptr);
		const auto Position = [&](const TCHAR* Seat, const AEIUnit* Hero)
		{
			if (!Hero) return;
			const FVector At = Hero->LogicLocation();
			Record(D, Rest + Seat + TEXT("_x"), At.X);
			Record(D, Rest + Seat + TEXT("_y"), At.Y);
		};
		Position(TEXT("_host"), AEIPlayGameMode::MainHero(Mode));
		Position(TEXT("_guest"), Guests.IsEmpty() ? nullptr : Guests[0]);
		D.Report->SetNumberField(Rest + TEXT("_world_seconds"), World->GetTimeSeconds());
		if (const auto* Hearing = UEIHostilitySubsystem::Get(World))
		{
			Record(D, Rest + TEXT("_noise_sources"), Hearing->NoisesMade);
			Record(D, Rest + TEXT("_listener_snapshots"), Hearing->NoiseListenerSnapshots);
			Record(D, Rest + TEXT("_noise_diplomacy"), Hearing->NoiseDiplomacyChecks);
			Record(D, Rest + TEXT("_registered_units"), Hearing->RegisteredUnits().Num());
		}
		if (const auto* HostPC = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World)))
		{
			D.Report->SetBoolField(Rest + TEXT("_paused"), HostPC->IsPaused());
			Record(D, Rest + TEXT("_speed"), HostPC->GameSpeed);
		}
		if (const auto* Hud = Cast<AEIHUD>(Instance->GetFirstLocalPlayerController(World)->GetHUD()))
		{
			D.Report->SetStringField(Rest + TEXT("_map_texture"), Hud->MapTexture);
			Record(D, Rest + TEXT("_map_exits"), Hud->MapExits);
			RecordFieldLog(D, Rest + TEXT("_"), *Hud);
		}
		// CL-217: the host's field log and the overlay's last notice line.
		if (const auto* GS = World->GetGameState<AEIPlayGameState>())
		{
			// CL-218: whether a body was taken at all, by either seat, and the host's purse.
			Record(D, Rest + TEXT("_corpses_looted"), GS->CorpsesLooted);
			Record(D, Rest + TEXT("_host_money"), GS->Money);
			if (const AEIUnit* Main = AEIPlayGameMode::MainHero(Mode))
				if (const auto* AI = Cast<AEIUnitAI>(Main->GetController()))
				{
					Record(D, Rest + TEXT("_host_loot_orders"), AI->LootOrders);
					Record(D, Rest + TEXT("_host_loots_taken"), AI->LootsTaken);
				}
			if (const AEIUnit* T = D.HostTarget.Get())
			{
				D.Report->SetBoolField(Rest + TEXT("_host_target_lootable"), T->IsLootable());
				Record(D, Rest + TEXT("_host_target_distance"), FVector::Dist(T->GetActorLocation(), AEIPlayGameMode::MainHero(Mode) ? AEIPlayGameMode::MainHero(Mode)->GetActorLocation() : FVector::ZeroVector));
			}
		}
		if (const auto* Front = UEICoopFrontend::Get(World); Front && Front->Overlay().IsValid())
			D.Report->SetStringField(Rest + TEXT("_overlay_last"), Front->Overlay()->LastLine());
		TArray<FString> SideStates;
		if (const auto* Campaign = UEICampaignSubsystem::Get(World))
		{
			for (const auto& Pair : Campaign->SideQuests) SideStates.Add(Pair.Key + TEXT(":") + Pair.Value);
		}
		D.Report->SetStringField(Rest + TEXT("_side_states"), FString::Join(SideStates, TEXT(",")));
		if (!Guests.IsEmpty())
		{
			D.Report->SetBoolField(Rest + TEXT("_alive"), Guests[0]->IsAlive());
			D.Report->SetStringField(Rest + TEXT("_at"), Guests[0]->GetActorLocation().ToCompactString());
			if (const auto* GuestAI = Cast<AEIUnitAI>(Guests[0]->GetController()))
			{
				D.Report->SetStringField(Rest + TEXT("_ai"), GuestAI->StateName());
				Record(D, Rest + TEXT("_revive_orders"), GuestAI->ReviveOrders);
				Record(D, Rest + TEXT("_revive_phase"), GuestAI->RevivePhase());
				Record(D, Rest + TEXT("_revives_done"), GuestAI->RevivesDone);
			}
		}
		if (Session) Session->GuestFields(*D.Report);
		// The first guest's own purse at this step (GuestFields' guest_money is overwritten each report).
		if (Session && !Guests.IsEmpty())
		{
			const int64 GuestOwner = Session->HeroOwner(Guests[0]);
			const int32* Money = Session->LiveMoney(GuestOwner);
			const TMap<FString, int32>* Bag = Session->LiveBag(GuestOwner);
			int32 Items = 0;
			if (Bag) for (const auto& Item : *Bag) Items += Item.Value;
			Record(D, Rest + TEXT("_guest_purse"), Money ? *Money : -1);
			Record(D, Rest + TEXT("_guest_items"), Bag ? Items : -1);
			Session->CheckpointFields(*D.Report, Rest + TEXT("_"));
		}
		if (const auto* GS = World->GetGameState<AEIPlayGameState>())
		{
			if (!Guests.IsEmpty()) Record(D, Rest + TEXT("_hp"), Guests[0]->HP);
			if (!Guests.IsEmpty()) Record(D, Rest + TEXT("_debt"), Guests[0]->ExperienceDebt);
			if (!Guests.IsEmpty()) Record(D, Rest + TEXT("_total"), Guests[0]->TotalExperience);
			Record(D, Rest + TEXT("_campaign_money"), GS->Money);
			int32 Count = 0;
			for (const auto& Pair : GS->Bag) Count += Pair.Value;
			Record(D, Rest + TEXT("_campaign_bag"), Count);
			TArray<FString> Keys;
			GS->Bag.GetKeys(Keys);
			Keys.Sort();
			D.Report->SetStringField(Rest + TEXT("_campaign_items"), FString::Join(Keys, TEXT(",")));
			if (!Guests.IsEmpty())
			{
				float Worn = 0.0f;
				for (float W : Guests[0]->WeaponWear) Worn += W;
				D.Report->SetNumberField(Rest + TEXT("_wear"), Worn);
				D.Report->SetStringField(Rest + TEXT("_perks"), FString::Join(Guests[0]->TrainedPerks, TEXT(",")));
			}
			if (const auto* HostCamp = UEICampSubsystem::Get(World))
			{
				Record(D, Rest + TEXT("_repairs"), HostCamp->Repairs);
				Record(D, Rest + TEXT("_repairs_refused"), HostCamp->RepairsRefused);
				Record(D, Rest + TEXT("_constructs"), HostCamp->Constructs);
				Record(D, Rest + TEXT("_deconstructs"), HostCamp->Deconstructs);
				Record(D, Rest + TEXT("_constr_refused"), HostCamp->ConstrRefused);
				Record(D, Rest + TEXT("_spell_constructs"), HostCamp->SpellConstructs);
				Record(D, Rest + TEXT("_spell_constr_refused"), HostCamp->SpellConstrRefused);
				Record(D, Rest + TEXT("_spell_learns"), HostCamp->SpellLearns);
				Record(D, Rest + TEXT("_spell_unlearns"), HostCamp->SpellUnlearns);
			}
		}
	}
	else if (Cmd == TEXT("storezone") && Mode)
	{
		// GitHub #314: "storezone ZONE", a test's history: ZONE as the party would leave it (held, stored, let go).
		auto* Campaign = UEICampaignSubsystem::Get(World);
		FString Error;
		UWorld* Held = Campaign && !Rest.IsEmpty() ? EILmpWorlds::Create(*Instance, Rest.ToLower(), Error) : nullptr;
		if (!Held || !EILmpWorlds::Persist(*Held)) Result = TEXT("not stored: ") + Error;
		EILmpWorlds::Release(Held);
	}
	else if (Cmd == TEXT("splitreport"))
	{
		// GitHub #314: "splitreport TAG [BASE]" on either seat: the split's lines in this seat's field log; on the host
		// also who is away, the party's trip held, the base held, frozen and stored, and a quick save (refused while split).
		const auto* GS = World->GetGameState<AEIPlayGameState>();
		FString Tag, Base;
		if (!Rest.Split(TEXT(" "), &Tag, &Base)) Tag = Rest;
		const auto Lines = [GS](const FString& Text)
		{
			// The words around the player's name: what follows it when the line starts with it, else what leads up to it.
			const int32 Name = Text.Find(TEXT("%s"));
			const FString Key = Name < 0 ? Text : Name == 0 ? Text.Mid(2) : Text.Left(Name);
			return GS ? GS->Messages.FilterByPredicate([&](const FEIMessage& M) { return M.Text.Contains(Key); }).Num() : 0;
		};
		D.Report->SetNumberField(Tag + TEXT("_shared_lines"),
			GS ? GS->Messages.FilterByPredicate([](const FEIMessage& M) { return M.Source.IsShared(); }).Num() : 0);
		D.Report->SetBoolField(Tag + TEXT("_history_first"), GS && !GS->Messages.IsEmpty() && GS->Messages[0].Source.IsShared());
		D.Report->SetNumberField(Tag + TEXT("_went_lines"), Lines(EIText::T(TEXT("%s goes back to the base."))));
		D.Report->SetNumberField(Tag + TEXT("_back_lines"), Lines(EIText::T(TEXT("%s comes back to the party."))));
		D.Report->SetNumberField(Tag + TEXT("_hold_lines"), Lines(EIText::T(TEXT("The party cannot leave while %s is at the base."))));
		D.Report->SetNumberField(Tag + TEXT("_save_lines"), Lines(EIText::T(TEXT("The game cannot be saved while a player is away at the base."))));
		// On a guest: the exits the host says its own hero leads out of (GuestLeadsExit) and whether each shows white.
		if (const auto* Seat = Cast<AEICoopSessionPlayerController>(World->GetFirstPlayerController()))
		{
			const TArray<int32>& Leads = Seat->GuestRecord().LeadExits;
			D.Report->SetNumberField(Tag + TEXT("_lead_exits"), Leads.Num());
			D.Report->SetBoolField(Tag + TEXT("_lead_white"), Leads.Num() > 0 && Leads.FilterByPredicate([Seat](int32 E) { return Seat->FieldExitShown(E) == 0; }).Num() == Leads.Num());
		}
		if (Mode)
		{
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const auto* Lmp = UEILmpSubsystem::Get(World);
			const auto* Campaign = UEICampaignSubsystem::Get(World);
			const FString Away = Session ? Session->AwayAtBase() : FString();
			AEIPlayGameMode* Held = Lmp && !Base.IsEmpty() ? EILmpWorlds::ModeOf(Lmp->HeldWorld(Base)) : nullptr;
			const auto* Script = Held ? UEIScriptSubsystem::Get(Held) : nullptr;
			D.Report->SetStringField(Tag + TEXT("_away"), Away);
			D.Report->SetBoolField(Tag + TEXT("_trip_held"), EILmp::TripHeld(*Mode, false));
			D.Report->SetBoolField(Tag + TEXT("_held"), Held != nullptr);
			D.Report->SetBoolField(Tag + TEXT("_frozen"), Script && Script->StoryFrozen());
			D.Report->SetBoolField(Tag + TEXT("_stored"), Campaign && !Base.IsEmpty() && Campaign->HasZone(Base.ToLower()));
			D.Report->SetNumberField(Tag + TEXT("_guest_heroes_there"), Session && !Base.IsEmpty() ? Session->GuestHeroes(Base.ToLower()).Num() : 0);
			// The first guest's hero in this world: where it stands, the exit under it and what the trip rule says there.
			const TArray<AEIUnit*> Here = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			const auto* Day = UEIDaylightSubsystem::Get(World);
			if (!Here.IsEmpty() && Here[0] && Day)
			{
				const FVector At = Here[0]->GetActorLocation();
				const int32 Exit = ei::controls::exitAt(Day->Zone, float(At.X) / 100.0f, -float(At.Y) / 100.0f);
				D.Report->SetStringField(Tag + TEXT("_guest_at"), FString::Printf(TEXT("%.1f,%.1f"), At.X / 100.0, -At.Y / 100.0));
				D.Report->SetNumberField(Tag + TEXT("_guest_exit"), Exit);
				if (Exit >= 0)
					D.Report->SetNumberField(Tag + TEXT("_guest_trip"), int32(Session->SoloTripAt(*Mode, Session->HeroOwner(Here[0]), Here[0],
						UTF8_TO_TCHAR(Day->Zone.exits[size_t(Exit)].to.c_str()), EILmp::ExitOpen(Mode, Day->Zone, Exit))));
			}
			// Only while split: elsewhere this would write the test profile's quick save.
			if (!Away.IsEmpty()) D.Report->SetBoolField(Tag + TEXT("_saved"), Mode->QuickSave());
		}
	}
	else if (Cmd == TEXT("openexits") && Mode)
	{
		// The story's locks off the zone's exits (a test's shortcut: z.<to> to 0).
		auto* Script = UEIScriptSubsystem::Get(World);
		const auto* Day = UEIDaylightSubsystem::Get(World);
		if (Script && Day) for (const ei::daylight::ZoneExit& E : Day->Zone.exits) if (E.to != "none") Script->SetVar("z." + E.to, 0.0f);
	}
	else if (Cmd == TEXT("stickexit"))
	{
		// Use the base's real removal trigger. Only the approach is staged. The guest sends
		// a held left stick through the controller, navigation and per-player travel checks.
		// With a base id, set up the same approach in the independently held campaign world.
		const bool bPrivate = !Rest.IsEmpty();
		auto* Session = UEICoopSessionSubsystem::Get(World);
		if (bPrivate && Mode)
		{
			const auto* Lmp = UEILmpSubsystem::Get(World);
			World = Lmp ? Lmp->HeldWorld(Rest.ToLower()) : nullptr;
			Mode = EILmpWorlds::ModeOf(World);
			if (!Mode) { Result = TEXT("no private base"); return true; }
		}
		const auto* Day = UEIDaylightSubsystem::Get(World);
		if (!Day || Day->Zone.type != "brief" || Day->Zone.exits.empty() || (!bPrivate && EIOptions::Get("auto_exit") != 0))
		{ Result = TEXT("expected a village with auto exit off"); return true; }
		const auto& Exit = Day->Zone.exits.front();
		const FVector Centre = Exit.hasRemove
			? FVector((Exit.removeRect[0] + Exit.removeRect[2]) * 50., -(Exit.removeRect[1] + Exit.removeRect[3]) * 50., 0)
			: FVector((Exit.x0 + Exit.x1) * 50., -(Exit.y0 + Exit.y1) * 50., 0);
		const auto Trigger = [&](const FVector& At) { return ei::controls::exitAt(Day->Zone, float(At.X / 100.), float(-At.Y / 100.)); };
		if (PC)
		{
			const int64 Id = OwnHeroEntity(PC);
			const AActor* Own = PC->HUDSubject(Id);
			auto* Cam = Cast<AEICameraPawn>(PC->GetViewTarget());
			auto* Pad = UEIGamepadSubsystem::Get(World);
			if (!Own || !Cam || !Pad || Trigger(Own->GetActorLocation()) >= 0 || !PC->SelectHUD(Id))
			{ Result = TEXT("expected the guest hero outside the exit"); return true; }
			if (bPrivate)
			{
				D.Report->SetBoolField(TEXT("stickexit_closed"), !PC->GuestRecord().OpenExits.Contains(0));
				D.Report->SetBoolField(TEXT("stickexit_personal"), PC->GuestRecord().LeadExits.Contains(0));
			}
			const FVector Aim = (Centre - Own->GetActorLocation()).GetSafeNormal2D();
			Cam->SetYaw(Aim.Rotation().Yaw);
			Pad->Axis(EKeys::Gamepad_LeftY, 0.f, 0, true);
			Pad->Tick(0);
			const int32 Before = PC->FieldPadMoves();
			Pad->Axis(EKeys::Gamepad_LeftY, 1.f, 0, true);
			Pad->Tick(0);
			D.Report->SetNumberField(TEXT("stickexit_requests"), PC->FieldPadMoves() - Before);
			return true;
		}
		const auto Guests = Session ? Session->GuestHeroes(Rest) : TArray<AEIUnit*>();
		AEIUnit* Hero = Guests.IsEmpty() ? nullptr : Guests[0];
		auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		if (bPrivate)
		{
			if (auto* Script = UEIScriptSubsystem::Get(World)) Script->SetVar(EILmp::ExitVar(World, Exit.to), 1.f);
			D.Report->SetBoolField(TEXT("stickexit_closed"), !EILmp::ExitOpen(World, Day->Zone, 0));
		}
		if (!Mode || !Mode->Map || !AI || (!bPrivate && !EILmp::ExitOpen(Mode, Day->Zone, 0)))
		{ Result = TEXT("expected a guest and an available exit"); return true; }
		AI->ScriptStop();
		const auto Circle = ei::controls::villageCircle(Day->Zone);
		const FVector2D Mid = Mode->Map->SizeEI() * 0.5;
		const FVector Home = Circle.r > 0 ? FVector(Circle.x * 100., -Circle.y * 100., 0) : FVector(Mid.X * 100., -Mid.Y * 100., 0);
		const FVector Inward = (Home - Centre).GetSafeNormal2D();
		for (const float Angle : {0.f, 15.f, -15.f, 30.f, -30.f, 45.f, -45.f})
		{
			const FVector Back = Inward.RotateAngleAxis(Angle, FVector::UpVector);
			double Edge = 0;
			while (Edge < 4000 && Trigger(Centre + Back * Edge) == 0) Edge += 10;
			FVector At = Centre + Back * (Edge + 120);
			if (Trigger(At) >= 0 || Trigger(At - Back * 300) != 0) continue;
			At.Z = Mode->Map->HeightAtEI(At.X / 100., -At.Y / 100.) * 100. + Hero->GetSimpleCollisionHalfHeight();
			FVector Projected;
			if (!EINavQuery::Project(World, Hero, At, 0.f, Projected, FVector(70, 70, 250), AI)) continue;
			Hero->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
			if (auto* Grid = UEIGridNav::Get(World)) Grid->SyncPlacedUnit(Hero);
			if (!EINavQuery::LineClear(World, Hero, At, At - Back * 300, true, AI->GetDefaultNavigationFilterClass(), AI)) continue;
			D.Report->SetStringField(TEXT("stickexit_gate"), UTF8_TO_TCHAR(Exit.to.c_str()));
			return true;
		}
		Result = TEXT("no clear stick approach to the exit");
	}
	else if (Cmd == TEXT("placeguest") && Mode)
	{
		// A shortcut for the long walk: the guest's hero into the zone's first open exit, or with "X Y" to that EI point.
		const auto* Day = UEIDaylightSubsystem::Get(World);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIPlayGameMode* Where = Mode;
		// "to ZONE": into the exit that leads to ZONE. "base ZONE [away]": the guest's party alone in the campaign's
		// base ZONE held beside this world (GitHub #314), as "held [away]" for the LMP quest.
		TArray<FString> Words;
		Rest.ParseIntoArrayWS(Words);
		const FString ExitTo = Words.Num() == 2 && Words[0] == TEXT("to") ? Words[1].ToLower() : FString();
		const bool bBase = Words.Num() >= 2 && Words[0] == TEXT("base");
		const bool bAway = Rest == TEXT("held away") || (bBase && Words.Num() == 3 && Words[2] == TEXT("away"));
		// "held": the guest's party alone in the quest held beside this world (AUD-039769e); no host hero is there.
		if (Rest == TEXT("held") || Rest == TEXT("held away") || bBase)
		{
			const auto* Lmp = UEILmpSubsystem::Get(World);
			const FString Quest = bBase ? Words[1].ToLower() : Lmp ? FString(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str())) : FString();
			Where = Lmp ? EILmpWorlds::ModeOf(Lmp->HeldWorld(Quest)) : nullptr;
			Day = Where ? UEIDaylightSubsystem::Get(Where) : nullptr;
			Guests = Session && !Quest.IsEmpty() ? Session->GuestHeroes(Quest) : TArray<AEIUnit*>();
			// "held away": out of the exit it arrived in, so walking back into one is a new entry.
			if (bAway && Where && Where->Map && !Guests.IsEmpty())
			{
				const FVector2D Mid = Where->Map->SizeEI() * 0.5;
				if (const auto* AI = Cast<AEIUnitAI>(Guests[0]->GetController())) const_cast<AEIUnitAI*>(AI)->ScriptStop();
				Guests[0]->SetActorLocation(FVector(Mid.X * 100.0, -Mid.Y * 100.0, Where->Map->HeightAtEI(Mid.X, Mid.Y) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
				D.Report->SetStringField(TEXT("placed_at"), FString::Printf(TEXT("%.1f,%.1f"), Mid.X, Mid.Y));
				Result = TEXT("ok");
				return true;
			}
		}
		bool bDone = false;
		FString At, AtY;
		if (ExitTo.IsEmpty() && !bBase && Rest.Split(TEXT(" "), &At, &AtY) && !Guests.IsEmpty() && Where && Where->Map)
		{
			const float X = FCString::Atof(*At), Y = FCString::Atof(*AtY);
			if (const auto* AI = Cast<AEIUnitAI>(Guests[0]->GetController())) const_cast<AEIUnitAI*>(AI)->ScriptStop();
			Guests[0]->SetActorLocation(FVector(X * 100.0f, -Y * 100.0f, Where->Map->HeightAtEI(X, Y) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
			D.Report->SetStringField(TEXT("placed_at"), FString::Printf(TEXT("%.1f,%.1f"), X, Y));
			bDone = true;
		}
		else if (Day && Where && Where->Map && !Guests.IsEmpty())
		{
			for (const ei::daylight::ZoneExit& E : Day->Zone.exits)
			{
				if (E.to == "none" || (!ExitTo.IsEmpty() && FString(UTF8_TO_TCHAR(E.to.c_str())) != ExitTo)) continue;
				const float X = E.hasRemove ? (E.removeRect[0] + E.removeRect[2]) * 0.5f : (E.x0 + E.x1) * 0.5f, Y = E.hasRemove ? (E.removeRect[1] + E.removeRect[3]) * 0.5f : (E.y0 + E.y1) * 0.5f;
				if (const auto* AI = Cast<AEIUnitAI>(Guests[0]->GetController())) const_cast<AEIUnitAI*>(AI)->ScriptStop();
				Guests[0]->SetActorLocation(FVector(X * 100.0f, -Y * 100.0f, Where->Map->HeightAtEI(X, Y) * 100.0f + 100.0f), false, nullptr, ETeleportType::TeleportPhysics);
				D.Report->SetStringField(TEXT("placed_exit"), UTF8_TO_TCHAR(E.to.c_str()));
				bDone = true;
				break;
			}
		}
		if (!bDone) Result = TEXT("no exit");
	}
	else if (Cmd == TEXT("networkxp") && Mode)
	{
		const auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->ConnectedGuestHeroes() : TArray<AEIUnit*>();
		auto* Lead = AEIPlayGameMode::MainHero(Mode);
		auto* Script = UEIScriptSubsystem::Get(World);
		if (!Lead || !Script || Guests.Num() != 1) Result = TEXT("XP fixture needs two attached heroes");
		else if (Rest.StartsWith(TEXT("seed ")))
		{
			EIOptions::Set("coop_full_xp", FCString::Atoi(*Rest.RightChop(5)));
			Lead->Stats.Intel = Guests[0]->Stats.Intel = 25.0f;
			Lead->Experience = Lead->TotalExperience = 100.0f;
			Lead->ExperienceDebt = 0.0f;
			Guests[0]->Experience = Guests[0]->TotalExperience = 1000.0f;
			Guests[0]->ExperienceDebt = 100.0f;
		}
		else if (Rest == TEXT("kill"))
		{
			const auto* AI = Cast<AEIUnitAI>(Lead->GetController());
			const auto Victim = Mode->Units.FindByPredicate([AI](const AEIUnit* Unit)
			{
				return AI && Unit && Unit->IsAlive() && !Unit->bPlayerUnit && AI->IsHostile(Unit);
			});
			if (!Victim) Result = TEXT("XP fixture needs a live hostile");
			else
			{
				(*Victim)->Stats.KillExperience = 120.0f;
				(*Victim)->KillBy(Lead);
			}
		}
		else if (Rest == TEXT("quest") || Rest == TEXT("side"))
		{
			Script->GivePartyExperience(120.0f, Rest == TEXT("quest") ? "quest" : "side");
		}
		else if (Rest.StartsWith(TEXT("report ")))
		{
			const auto Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("host_total"), Lead->TotalExperience);
			Row->SetNumberField(TEXT("guest_total"), Guests[0]->TotalExperience);
			Row->SetNumberField(TEXT("guest_debt"), Guests[0]->ExperienceDebt);
			Row->SetBoolField(TEXT("guest_alive"), Guests[0]->IsAlive());
			D.Report->SetObjectField(TEXT("network_xp_") + Rest.RightChop(7), Row);
		}
		else Result = TEXT("unknown network XP fixture step");
	}
	else if (Cmd == TEXT("givexp") && Mode)
	{
		// A test's experience to spend (shortcut), through the unit's own gain. "givexp N ZONE": the guest's hero in that
		// zone held beside this world (a guest's own base trip, GitHub #314).
		auto* Session = UEICoopSessionSubsystem::Get(World);
		FString Amount = Rest, Zone;
		Rest.Split(TEXT(" "), &Amount, &Zone);
		const TArray<AEIUnit*> Guests = !Session ? TArray<AEIUnit*>() : Zone.IsEmpty() ? Session->GuestHeroes() : Session->GuestHeroes(Zone.ToLower());
		if (Guests.IsEmpty()) Result = TEXT("no guest");else Guests[0]->GainExperience(FCString::Atof(*Amount));
	}
	else if (Cmd == TEXT("weaponauthority") && Mode)
	{
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* Hero = Rest == TEXT("seedhost") ? AEIPlayGameMode::MainHero(Mode) : (Guests.IsEmpty() ? nullptr : Guests[0]);
		if (!Hero) Result = TEXT("weapon fixture hero unavailable");
		else if (Rest == TEXT("seedhost") || Rest == TEXT("seed"))
		{
			const auto* Db = UEIGameDataSubsystem::Db(Mode);
			const FString Full = TEXT("unique sword.steel|weak{it}");
			const FString Axe = TEXT("stone axe.rock");
			const float Charge = Db ? ei::shops::charge(*Db, TCHAR_TO_UTF8(*Full)) : 0.0f;
			if (Charge <= 0.0f) Result = TEXT("original fixture blade has no charge");
			else
			{
				// Own one normal RechargeQuick call while the outgoing HUD order is held.
				Hero->SetActorTickEnabled(false);
				if (auto* OtherOwner = AEIPlayGameMode::MainHero(Mode)) OtherOwner->SetActorTickEnabled(false);
				const FString Drained = UTF8_TO_TCHAR(ei::shops::withCharge(*Db, TCHAR_TO_UTF8(*Full), Charge * 0.5f).c_str());
				Hero->Weapons = {Drained, Axe, Full};
				Hero->WeaponSlots = Hero->Weapons;
				Hero->WeaponWear = {10.0f, 5.0f, 25.0f};
				Hero->WeaponInstances.Reset();
				Hero->WeaponCellInstances.Reset();
				Hero->RefreshEquipment();
				Hero->EnsureWeaponCellInstances();
				if (!Hero->WeaponCellInstances.IsValidIndex(2) || !Hero->SelectWeaponInstance(Hero->WeaponCellInstances[2]))
					Result = TEXT("could not select the full-charge duplicate");
			}
		}
		else if (Rest == TEXT("recharge")) Hero->RechargeQuick();
		else if (!Hero->WeaponCellInstances.IsValidIndex(2)) Result = TEXT("weapon cells unavailable");
		else if (Rest == TEXT("readyreplace"))
		{
			if (!Hero->SelectWeaponInstance(Hero->WeaponCellInstances[1])) Result = TEXT("could not select the axe");
		}
		else if (Rest == TEXT("replace"))
		{
			const FGuid Old = Hero->WeaponCellInstances[2];
			const FGuid Axe = Hero->WeaponCellInstances[1];
			if (!Hero->SelectWeaponInstance(Old)) Result = TEXT("could not select the duplicate to replace");
			else
			{
				const FString SameText = Hero->Weapons[0];
				const float SameWear = Hero->WeaponWear[0];
				Hero->WearWeapon(1000000.0f);
				if (Hero->WeaponInstances.Contains(Old) || Hero->Weapons.Num() != 2) Result = TEXT("duplicate did not break");
				else
				{
					Hero->AppendEquippedWeapon(SameText, SameWear);
					Hero->RefreshEquipment();
					Hero->EnsureWeaponCellInstances();
					Hero->SelectWeaponInstance(Axe);
					if (!Hero->WeaponCellInstances.IsValidIndex(2) || Hero->WeaponCellInstances[2] == Old || Hero->WeaponActiveCell() != 1)
						Result = TEXT("same-text replacement did not gain a new identity");
				}
			}
		}
		else Result = TEXT("unknown weapon fixture stage");
	}
	else if (Cmd == TEXT("holdweapon") && PC)
	{
		auto* Hud = Cast<AEIHUD>(PC->GetHUD());
		const auto Equipment=EIEquipmentView::Read(PC);
		const int32 Cell = FCString::Atoi(*Rest);
		const TArray<FString> Cells = Equipment.Weapons;
		if (!Hud || !Equipment.Ready || !Cells.IsValidIndex(Cell) || !Equipment.Instances.IsValidIndex(Cell)
			|| Hud->WeaponActive == Cell || D.HeldWeaponOrder.IsSet())
		{
			Result = TEXT("weapon click unavailable");
		}
		else
		{
			D.CachedWeaponText = Cells[Cell];
			D.CachedWeaponId = Equipment.Instances[Cell];
			D.bHoldWeaponOrder = true;
			const auto Rect = ei::hud::weaponCell(Cell, Hud->DialSize, float(ViewportSize(Instance).Y));
			SlateClick(Instance, FVector2D(Rect.x + Rect.w * 0.5f, Rect.y + Rect.h * 0.5f));
		}
	}
	else if (Cmd == TEXT("releaseweapon") && PC)
	{
		if (!D.HeldWeaponOrder.IsSet()) Result = TEXT("no held weapon order");
		else
		{
			FEICoopGuestOrder Order = MoveTemp(D.HeldWeaponOrder.GetValue());
			D.HeldWeaponOrder.Reset();
			D.Report->SetStringField(Rest + TEXT("_request"), Order.A);
			PC->SendGuestOrder(Order);
			D.SentWeaponSequence = Order.Sequence;
			Record(D, Rest + TEXT("_sent"), Order.Sequence);
		}
	}
	else if (Cmd == TEXT("legacyweapon") && PC)
	{
		if (!D.HeldWeaponOrder.IsSet() || D.CachedWeaponText.IsEmpty()) Result = TEXT("no cached weapon key");
		else
		{
			FEICoopGuestOrder Order;
			Order.Kind = uint8(ei::coopguest::Order::Weapon);
			Order.Character = D.HeldWeaponOrder->Character;
			Order.A = D.CachedWeaponText;
			D.Report->SetStringField(TEXT("legacy_order_request"), Order.A);
			PC->SendGuestOrder(Order);
			D.SentWeaponSequence = Order.Sequence;
			Record(D, TEXT("legacy_order_sent"), Order.Sequence);
		}
	}
	else if (Cmd == TEXT("weaponreport"))
	{
		const auto WriteWeapons = [&](const FString& Pre, const FEIEquipmentView& Equipment, const TArray<float>& Wear)
		{
			if (!Equipment.Ready) return;
			TArray<FString> Ids;
			for (const FGuid& Id : Equipment.Instances) Ids.Add(Id.ToString(EGuidFormats::Digits));
			D.Report->SetStringField(Pre + TEXT("_ids"), FString::Join(Ids, TEXT(",")));
			D.Report->SetStringField(Pre + TEXT("_items"), FString::Join(Equipment.Weapons, TEXT("\n")));
			Record(D, Pre + TEXT("_active"), Equipment.Active);
			Record(D, Pre + TEXT("_wear"), Wear.IsEmpty() ? -1.0f : Wear[0]);
		};
		if (Mode)
		{
			auto* Session = UEICoopSessionSubsystem::Get(World);
			const auto Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
			if (auto* OtherOwner = AEIPlayGameMode::MainHero(Mode)) OtherOwner->EnsureWeaponCellInstances();
			if(auto* Other=AEIPlayGameMode::MainHero(Mode)) WriteWeapons(Rest + TEXT("_other"), EIEquipmentView::FromNative(Other), Other->WeaponWear);
			if(!Guests.IsEmpty()) WriteWeapons(Rest, EIEquipmentView::FromNative(Guests[0]), Guests[0]->WeaponWear);
		}
		else if (PC)
		{
			WriteWeapons(Rest, EIEquipmentView::Read(PC), PC->GuestRecord().Hero.WeaponWear);
			Record(D, Rest + TEXT("_ack"), PC->GuestRecord().Acknowledged);
		}
	}
	else if (Cmd == TEXT("clearfoes") && Mode)
	{
		// A quiet place for the next check (shortcut): the monsters near the heroes die.
		const float Range = FCString::Atof(*Rest) * 100.0f;
		AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		TArray<AEIUnit*> Heroes = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (Main) Heroes.Add(Main);
		const auto* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
		for (AEIUnit* U : TArray<AEIUnit*>(Mode->Units))
		{
			if (!U || U->bPlayerUnit || !U->IsAlive() || !AI || !AI->IsHostile(U)) continue;
			for (const AEIUnit* H : Heroes)
			{
				if (FVector::Dist2D(U->GetActorLocation(), H->GetActorLocation()) < Range) {U->Kill(ei::anim::BlowSide::Front);break;}
			}
		}
	}
	else if (Cmd == TEXT("god") && Mode)
	{
		// The script's GodMode (a test's shortcut): monsters leave the heroes standing
		// through the long script; deaths here are this script's own `kill`.
		Mode->GodMode = FCString::Atoi(*Rest);
	}
	else if (Cmd == TEXT("guestshop") && Mode)
	{
		// AUD-5677a6b (host): "guestshop NAME" records NAME_open_shop, the shop the host holds open for the first guest.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		const int64 Owner = Guests.IsEmpty() ? -1 : Session->HeroOwner(Guests[0]);
		if (Owner <= 0) Result = TEXT("no guest hero");
		else Record(D, Rest + TEXT("_open_shop"), double(Session->GuestOpenShop(Owner)));
	}
	else if (Cmd == TEXT("topicrows"))
	{
		// AUD-990c23b (guest): "topicrows NAME" records NAME_rows, the rows the open topic list shows (topicwhich writes one fixed key).
		auto* Talk = UEIBriefingSubsystem::Get(World);
		if (Talk && Talk->Box()) Record(D, Rest + TEXT("_rows"), double(Talk->Box()->TopicRows.Num()));
		else Result = TEXT("no list");
	}
	else if (Cmd == TEXT("give") && Mode)
	{
		// A test's starting goods, a shortcut: "give money N" or "give <item> N".
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		auto* GS = World->GetGameState<AEIPlayGameState>();
		if (!GS || P.Num() < 2) Result = TEXT("refused");
		else if (P[0] == TEXT("money")) GS->Money += FCString::Atoi(*P[1]);
		else
		{
			// An item's name may hold spaces: the count is the last word.
			const int32 Count = FCString::Atoi(*P.Last());
			P.Pop();
			GS->Bag.FindOrAdd(FString::Join(P, TEXT(" "))) += Count;
		}
	}
	else if (Cmd == TEXT("wear") && Mode)
	{
		// A shortcut: wear on the guest's weapon in hand, what fights leave ("wear 0.5").
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (Guests.IsEmpty() || Guests[0]->Weapons.IsEmpty()) Result = TEXT("no weapon");
		else
		{
			Guests[0]->WeaponWear.SetNum(Guests[0]->Weapons.Num());
			Guests[0]->WeaponWear[0] = FCString::Atof(*Rest);
		}
	}
	else if (Cmd == TEXT("guesthp") && Mode)
	{
		// A test's fixed health pool for the guest's hero ("guesthp 200"), whole and without regeneration changes:
		// GodMode keeps only the host's hero standing, and a new class hero starts with its campaign level's health.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* Hero = Guests.IsEmpty() ? nullptr : Guests[0];
		if (!Hero || !Hero->IsAlive()) Result = TEXT("no living guest hero");
		else
		{
			Hero->Stats.MaxHP = FMath::Max(Hero->Stats.MaxHP, FCString::Atof(*Rest));
			if (!Hero->Body.empty)
			{
				ei::play::setBodyMaxHp(Hero->Body, Hero->Stats.MaxHP);  // the parts hold the pool
				ei::play::riseBody(Hero->Body, Hero->Stats.MaxHP);
			}
			Hero->HP = Hero->Body.empty ? Hero->Stats.MaxHP : ei::play::bodyHp(Hero->Body);
			Record(D, TEXT("guesthp"), Hero->HP);
		}
	}
	else if (Cmd == TEXT("givewear") && Mode)
	{
		// A shortcut: a worn piece in the shared bag ("givewear <item> 0.4").
		TArray<FString> P;
		Rest.ParseIntoArray(P, TEXT(" "), true);
		auto* GS = World->GetGameState<AEIPlayGameState>();
		if (!GS || P.Num() < 2) Result = TEXT("refused");
		else
		{
			const float Lost = FCString::Atof(*P.Last());
			P.Pop();
			GS->Bag.FindOrAdd(UTF8_TO_TCHAR(ei::camp::withWear(TCHAR_TO_UTF8(*FString::Join(P, TEXT(" "))), Lost).c_str())) += 1;
		}
	}
	else if (Cmd == TEXT("tutorialduel") && Mode)
	{
		// Arrange a repeatable wound in a real fight using the installed world's figures.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		auto* Own = Guests.IsEmpty() ? nullptr : Guests[0];
		auto* OwnAI = Own ? Cast<AEIUnitAI>(Own->GetController()) : nullptr;
		auto* Opponent = D.TutorialOpponent.Get();
		if (!OwnAI || !Own->IsAlive()) Result = TEXT("no living guest hero");
		else if (Rest == TEXT("begin"))
		{
			const auto* Db = UEIGameDataSubsystem::Db(Mode);
			const auto Heal = Db ? ei::spells::parse(*Db, "healing") : ei::spells::Spell();
			float BestDistance = TNumericLimits<float>::Max();
			for (AEIUnit* Unit : Mode->Units)
			{
				if (!Unit || !Unit->IsAlive() || Unit->bPlayerUnit || !OwnAI->IsHostile(Unit)
					|| !Cast<AEIUnitAI>(Unit->GetController())) continue;
				const float Distance = FVector::DistSquared2D(Unit->GetActorLocation(), Own->GetActorLocation());
				if (Distance < BestDistance) {BestDistance = Distance;Opponent = Unit;}
			}
			if (!Opponent || !Heal.proto) Result = TEXT("no opponent or healing spell");
			else
			{
				Own->Spells = {TEXT("healing")};
				for (int32& Skill : Own->Skills) Skill = FMath::Max(Skill, int32(Heal.complex) + 1);
				Own->Stats.Intel = 50;
				Own->Stats.MaxMana = FMath::Max(Own->Stats.MaxMana, float(Heal.mana) * 3.0f);
				Own->Mana = float(Heal.mana) * 0.75f;  // affordable at Intel 50
				Own->Stats.HealthRegen = Own->Stats.RegenHpPercent = 0;
				Own->Stats.ManaRegen = Own->Stats.RegenManaPercent = 0;
				Own->bAggressive = false;
				if (!Own->CanUseSpell(TEXT("healing"))) Result = TEXT("healing requirements not met");
				else
				{
					D.TutorialOpponent = Opponent;
					Opponent->Stats.DamageMin = Opponent->Stats.DamageMax = 0;
					Opponent->SetActorLocation(Own->GetActorLocation() + FVector(400, 0, 0), false, nullptr, ETeleportType::TeleportPhysics);
					CastChecked<AEIUnitAI>(Opponent->GetController())->OrderAttack(Own);
					Record(D, TEXT("tutorial_opponent"), Session->EntityOf(Opponent));
				}
			}
		}
		else if (!Opponent || !Opponent->IsAlive()) Result = TEXT("no live duel opponent");
		else if (Rest == TEXT("wound"))
		{
			const float Before = Own->HP;
			Own->TakeDamage(Own->Stats.MaxHP * 0.35f, FDamageEvent(), Opponent->GetController(), Opponent);
			Record(D, TEXT("tutorial_wound"), Before - Own->HP);
		}
		else if (Rest == TEXT("finish"))
		{
			Opponent->Kill(ei::anim::BlowSide::Front);
			OwnAI->ScriptStop();
			D.Report->SetBoolField(TEXT("tutorial_opponent_dead"), !Opponent->IsAlive());
		}
		else Result = TEXT("unknown duel stage");
	}
	else if (Cmd == TEXT("tutorialcontext") && PC)
	{
		const auto* Hud = Cast<AEIHUD>(PC->GetHUD());
		const auto& View = PC->GuestRecord();
		const FString Pre = Rest + TEXT("_");
		const auto* HeroView = PC->HUDView(PC->GuestOwnEntity());  // the hero's health is its view's (CL-36)
		Record(D, Pre + TEXT("hp"), HeroView && HeroView->alive ? FMath::RoundToFloat(HeroView->health) : 0.0f);
		Record(D, Pre + TEXT("opponents"), View.TutorialOpponents.Num());
		Record(D, Pre + TEXT("authored_requests"), Hud ? Hud->TutorialRequests : -1);
		if (Hud)
		{
			Record(D, Pre + TEXT("samples"), Hud->TutorialSamples);
			Record(D, Pre + TEXT("combat_samples"), Hud->TutorialCombatSamples);
			D.Report->SetBoolField(Pre + TEXT("combat"), Hud->Tutorial.combat);
			D.Report->SetBoolField(Pre + TEXT("painted"), Hud->TutorialHintShown());
			D.Report->SetBoolField(Pre + TEXT("cue"), bool(Hud->TutorialCue.bIsValid));
			D.Report->SetStringField(Pre + TEXT("topic"), UTF8_TO_TCHAR(Hud->Tutorial.current.c_str()));
			D.Report->SetStringField(Pre + TEXT("heal"), Hud->TutorialHealSpell);
		}
	}
	else return false;
	return true;
}

// CL-630: a fight in sight for a real-input run on either seat.
bool RunFoeStageCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result)
{
	if (Cmd == TEXT("quickpick"))
	{
		// CL-344: the enemy a quick cast of this seat's hero goes to. The host also says what its own rule picks for the
		// guest's hero, from the units themselves.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		if (Mode && Session)
		{
			const auto Pick = [&](AEIUnit* Hero) { return Hero ? double(Session->EntityOf(AEIPlayerController::NearestEnemy(Hero))) : -1.0; };
			Record(D, Rest + TEXT("_pick"), Pick(Mode->Party.IsEmpty() ? nullptr : Mode->Party[0].Get()));
			Record(D, Rest + TEXT("_guest_pick"), Pick(Session->GuestHeroes().IsEmpty() ? nullptr : Session->GuestHeroes()[0]));
		}
		else if (const auto* View = PC ? PC->HUDView(PC->GuestOwnEntity()) : nullptr)
		{
			Record(D, Rest + TEXT("_pick"), double(PC->HUDQuickCastTarget(*View)));
			const auto* Enemies = PC->GuestRecord().QuickCastEnemies.Find(PC->GuestOwnEntity());
			Record(D, Rest + TEXT("_enemies"), Enemies ? Enemies->Ids.Num() : 0);
		}
		else Result = TEXT("no hero");
		return true;
	}
	if (Cmd == TEXT("bringfoe") && Mode)
	{
		// CL-630 (host): "bringfoe host|guest M" puts the nearest living foe of that seat's hero M metres from it, made
		// sturdy (10000 HP), so a real-input run has a fight in sight on that seat; the foe's entity goes to the report.
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		// "bringfoe back" puts the last one where it came from.
		static TWeakObjectPtr<AEIUnit> Brought;
		static FVector BroughtFrom;
		if (Args.Num() > 0 && Args[0] == TEXT("back"))
		{
			AEIUnit* U = Brought.Get();
			if (!U) { Result = TEXT("no foe was brought"); return true; }
			U->SetActorLocation(BroughtFrom, false, nullptr, ETeleportType::TeleportPhysics);
			U->SetLogicSpot(BroughtFrom);
			U->NoteLogicDrawn(BroughtFrom);
			return true;
		}
		AEIUnit* Hero = nullptr;
		if (Args.Num() > 0 && Args[0] == TEXT("guest")) { if (Session && !Session->GuestHeroes().IsEmpty()) Hero = Session->GuestHeroes()[0]; }
		else if (!Mode->Party.IsEmpty()) Hero = Mode->Party[0];
		auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		if (!AI || !Mode->Map) { Result = TEXT("no hero"); return true; }
		AEIUnit* Foe = nullptr;
		double Best = 1e30;
		for (AEIUnit* U : Mode->Units)
		{
			if (!U || !U->IsAlive() || U->bPlayerUnit || U->MercNumber >= 0 || U->HP >= 10000.0f || !AI->IsHostile(U)) continue;
			const double Dist = FVector::DistSquared2D(U->GetActorLocation(), Hero->GetActorLocation());
			if (Dist < Best) { Best = Dist; Foe = U; }
		}
		if (!Foe) { Result = TEXT("no foe"); return true; }
		const double Metres = Args.Num() > 1 ? FCString::Atod(*Args[1]) : 5.0;
		FVector At = Hero->GetActorLocation() + Hero->GetActorForwardVector().GetSafeNormal2D() * Metres * 100.0;
		At.Z = Mode->Map->HeightAtEI(At.X / 100.0, -At.Y / 100.0) * 100.0 + Foe->GetSimpleCollisionHalfHeight();
		Brought = Foe;
		BroughtFrom = Foe->GetActorLocation();
		Foe->HP = Foe->Stats.MaxHP = 10000.0f;
		Foe->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
		Foe->SetLogicSpot(At);
		Foe->NoteLogicDrawn(At);
		// Optional fixture for chain spells. Keep all recipients in range through
		// the initial fog refresh and the delayed jumps, using normal stun logic.
		if (Args.Num() > 2 && Args[2] == TEXT("hold"))
		{
			ei::spells::Buff Hold;
			Hold.ticks = 120;
			Hold.stun = true;
			Foe->AddBuff("stun", Hold);
		}
		Foe->SetScriptHidden(false);
		Record(D, (Args.IsEmpty() ? FString(TEXT("host")) : Args[0]) + TEXT("_foe"), Session ? double(Session->EntityOf(Foe)) : 0.0);
		return true;
	}
	if (Cmd == TEXT("farpursuer") && Mode)
	{
		// CL-560 (host): "farpursuer LABEL M" puts a foe that fights the host's hero, and which that hero has noticed, M
		// metres beyond the fog's relevance radius (inside it when negative) with a clear line of sight to it, and holds
		// it there. Every other foe dies, so it is the one red dot a minimap can show. "farpursuer LABEL" reads it again:
		// its distance to the nearest hero, the radius, whether it is still noticed, in clear sight, and fogged.
		static TWeakObjectPtr<AEIUnit> Pursuer;
		TArray<FString> Args;
		Rest.ParseIntoArrayWS(Args);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const auto* Fog = UEIUnitFogSubsystem::Get(World);
		AEIUnit* Hero = AEIPlayGameMode::MainHero(Mode);
		auto* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		if (Args.IsEmpty() || !Session || !Fog || !AI || !Mode->Map) { Result = TEXT("no hero or fog"); return true; }
		TArray<AEIUnit*> Heroes = Session->GuestHeroes();
		Heroes.AddUnique(Hero);
		const float Relevance = ei::fog::relevance(Fog->FirstRange);
		const auto Nearest = [&](const FVector& At)
		{
			double Best = TNumericLimits<double>::Max();
			for (const AEIUnit* H : Heroes) if (H) Best = FMath::Min(Best, FVector::Dist2D(At, H->GetActorLocation()) / 100.0);
			return Best;
		};
		// The fog's own eye ray (UEIUnitFogSubsystem::TickAuthority): its two bodies, the map's crowns and trunks.
		const auto ClearSight = [&](const AEIUnit* To)
		{
			FVector From, Feet;
			float EyeZ, TargetZ, Radius;
			UEIUnitFogSubsystem::FogBody(Hero, false, From, EyeZ, Radius);
			UEIUnitFogSubsystem::FogBody(To, true, Feet, TargetZ, Radius);
			const FVector A(From.X, From.Y, EyeZ * 100.0), B(Feet.X, Feet.Y, TargetZ * 100.0);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(EIFarPursuer), false);
			Mode->Map->IgnoreSightPass(Params);
			Params.AddIgnoredActor(Hero);
			Params.AddIgnoredActor(To);
			return !World->LineTraceTestByObjectType(A, B, FCollisionObjectQueryParams(ECC_WorldStatic), Params)
				&& Mode->Map->SightRay(A, B) > 0.0001f;
		};
		if (Args.Num() > 1)
		{
			AEIUnit* Foe = Pursuer.Get();
			if (!Foe || !Foe->IsAlive() || Foe->GetWorld() != World)
			{
				Foe = nullptr;
				double Best = TNumericLimits<double>::Max();
				for (AEIUnit* U : Mode->Units)
				{
					if (!U || !U->IsAlive() || U->bPlayerUnit || U->MercNumber >= 0 || U->bScriptHidden || !AI->IsHostile(U) || !Cast<AEIUnitAI>(U->GetController())) continue;
					const double Dist = FVector::DistSquared2D(U->GetActorLocation(), Hero->GetActorLocation());
					if (Dist < Best) { Best = Dist; Foe = U; }
				}
			}
			if (!Foe) { Result = TEXT("no foe"); return true; }
			Pursuer = Foe;
			Foe->HP = Foe->Stats.MaxHP = 10000.0f;
			for (AEIUnit* U : TArray<AEIUnit*>(Mode->Units))
				if (U && U != Foe && U->IsAlive() && !U->bPlayerUnit && AI->IsHostile(U)) U->Kill(ei::anim::BlowSide::Front);
			const double Offset = FCString::Atod(*Args[1]);
			const FVector2D Size = Mode->Map->SizeEI();
			bool bPlaced = false;
			for (int32 I = 0; I < 72 * 5 && !bPlaced; ++I)
			{
				// Every 5 degrees, then farther out in 4 m steps (nearer in for a place inside the radius).
				const double Metres = Relevance + Offset + (Offset < 0.0 ? -4.0 : 4.0) * double(I / 72);
				const double Angle = FMath::DegreesToRadians(double(I % 72) * 5.0);
				FVector At = Hero->GetActorLocation() + FVector(FMath::Cos(Angle), FMath::Sin(Angle), 0.0) * Metres * 100.0;
				const double X = At.X / 100.0, Y = -At.Y / 100.0;
				if (Metres < 5.0 || X < 4.0 || Y < 4.0 || X > Size.X - 4.0 || Y > Size.Y - 4.0) continue;
				if (Offset >= 0.0 && Nearest(At) < Relevance + Offset - 10.0) continue;  // beyond the guest's eye too
				At.Z = Mode->Map->HeightAtEI(float(X), float(Y)) * 100.0 + Foe->GetSimpleCollisionHalfHeight();
				Foe->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
				Foe->SetLogicSpot(At);
				Foe->NoteLogicDrawn(At);
				bPlaced = ClearSight(Foe);
			}
			if (!bPlaced) { Result = TEXT("no clear line of sight at that distance"); return true; }
			CastChecked<AEIUnitAI>(Foe->GetController())->OrderAttack(Hero);
			ei::spells::Buff Hold;
			Hold.ticks = 1200;
			Hold.stun = true;
			Foe->AddBuff("stun", Hold);
			AI->RestoreNoticed(Foe);
		}
		const AEIUnit* Foe = Pursuer.Get();
		if (!Foe) { Result = TEXT("no pursuer"); return true; }
		const FString Pre = Args[0] + TEXT("_pursuer_");
		Record(D, Pre + TEXT("metres"), Nearest(Foe->GetActorLocation()));
		Record(D, Pre + TEXT("relevance"), Relevance);
		Record(D, Pre + TEXT("entity"), double(Session->EntityOf(Foe)));
		D.Report->SetBoolField(Pre + TEXT("noticed"), AI->HasNoticed(Foe));
		D.Report->SetBoolField(Pre + TEXT("clear"), ClearSight(Foe));
		D.Report->SetBoolField(Pre + TEXT("fogged"), Foe->FoggedForPeers());
		return true;
	}
	if (Cmd == TEXT("foescreen"))
	{
		// CL-630 drags and clicks this pixel on the Windows desktop. A missed retry must not reuse it.
		APlayerController* Local = Instance ? Instance->GetFirstLocalPlayerController(World) : nullptr;
		const FNearProbe Foe = NearestProbeUnit(Local, ENearProbe::ScreenFoe);
		if (!Foe.Body)
		{
			D.Report->RemoveField(Rest + TEXT("_x"));
			D.Report->RemoveField(Rest + TEXT("_y"));
			D.Report->RemoveField(Rest + TEXT("_entity"));
			Result = TEXT("no foe on screen");
			return true;
		}
		Record(D, Rest + TEXT("_x"), Foe.Pixel.X);
		Record(D, Rest + TEXT("_y"), Foe.Pixel.Y);
		Record(D, Rest + TEXT("_entity"), double(Foe.Entity));
		return true;
	}
	return false;
}
}  // namespace EICoopMenuDriver
