// Co-op menu driver: Do's camp, host, unit, talk, map, belt, HUD and session commands.
#include "EICoopMenuDriver.h"
#include "EICoopMenuDriverInternal.h"
#include "EIHostilitySubsystem.h"
#include "EIMusicSubsystem.h"
#include "EIOptions.h"
#include "EILmpWorlds.h"
#include "EILmp.h"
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
			if (Camp->Screen.IsValid())
			{
				FString Shown;
				for (const std::string& Side : Camp->Screen->Sides()) Shown += FString(UTF8_TO_TCHAR(Side.c_str())) + TEXT(",");
				D.Report->SetStringField(Rest + TEXT("_sides"), Shown);
				D.Report->SetStringField(Rest + TEXT("_shown_bag"), FString::Join(Camp->Screen->ShownBag, TEXT(",")));
			}
			D.Report->SetNumberField(Rest + TEXT("_goods"), Camp->ShopGoods().Num());
			if (Camp->Screen.IsValid()) D.Report->SetStringField(Rest + TEXT("_mode"), Camp->Screen->Mode);
			if (Camp->Screen.IsValid())
			{
				Record(D, Rest + TEXT("_figures"), Camp->Screen->Figures);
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
			D.Report->SetBoolField(Rest + TEXT("_log_visible"), Hud->IsFieldLogShown());
			D.Report->SetBoolField(Rest + TEXT("_log_open"), Hud->MessageLog().open);
			Record(D, Rest + TEXT("_log_mode"), Hud->MessageLog().mode);
		}
		// CL-217: the host's field log and the overlay's last notice line.
		if (const auto* GS = World->GetGameState<AEIPlayGameState>())
		{
			TArray<FString> Messages;
			for (const FEIMessage& Message : GS->Messages) Messages.Add(Message.Text);
			D.Report->SetStringField(Rest + TEXT("_log_messages"), FString::Join(Messages, TEXT("\n")));
			// CL-253: each line's colour (the quest notes' own on every seat).
			TArray<FString> Colours;
			for (const FEIMessage& Message : GS->Messages) Colours.Add(Message.Color.ToFColor(true).ToHex().Left(6));
			D.Report->SetStringField(Rest + TEXT("_log_colors"), FString::Join(Colours, TEXT("\n")));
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
	else if (Cmd == TEXT("openexits") && Mode)
	{
		// The story's locks off the zone's exits (a test's shortcut: z.<to> to 0).
		auto* Script = UEIScriptSubsystem::Get(World);
		const auto* Day = UEIDaylightSubsystem::Get(World);
		if (Script && Day) for (const ei::daylight::ZoneExit& E : Day->Zone.exits) if (E.to != "none") Script->SetVar("z." + E.to, 0.0f);
	}
	else if (Cmd == TEXT("placeguest") && Mode)
	{
		// A shortcut for the long walk: the guest's hero into the zone's first open exit, or with "X Y" to that EI point.
		const auto* Day = UEIDaylightSubsystem::Get(World);
		auto* Session = UEICoopSessionSubsystem::Get(World);
		TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIPlayGameMode* Where = Mode;
		// "held": the guest's party alone in the quest held beside this world (AUD-039769e); no host hero is there.
		if (Rest == TEXT("held") || Rest == TEXT("held away"))
		{
			const auto* Lmp = UEILmpSubsystem::Get(World);
			const FString Quest = Lmp ? FString(UTF8_TO_TCHAR(Lmp->Cycle.quest.c_str())) : FString();
			Where = Lmp ? EILmpWorlds::ModeOf(Lmp->HeldWorld(Quest)) : nullptr;
			Day = Where ? UEIDaylightSubsystem::Get(Where) : nullptr;
			Guests = Session && !Quest.IsEmpty() ? Session->GuestHeroes(Quest) : TArray<AEIUnit*>();
			// "held away": out of the exit it arrived in, so walking back into one is a new entry.
			if (Rest == TEXT("held away") && Where && Where->Map && !Guests.IsEmpty())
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
		if (Rest.Split(TEXT(" "), &At, &AtY) && !Guests.IsEmpty() && Where && Where->Map)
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
				if (E.to == "none") continue;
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
		// A test's experience to spend (shortcut), through the unit's own gain.
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		if (Guests.IsEmpty()) Result = TEXT("no guest");else Guests[0]->GainExperience(FCString::Atof(*Rest));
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
				if (FVector::Dist2D(U->GetActorLocation(), H->GetActorLocation()) < Range) {U->Kill();break;}
			}
		}
	}
	else if (Cmd == TEXT("god") && Mode)
	{
		// The script's GodMode (a test's shortcut): monsters leave the heroes standing
		// through the long script; deaths here are this script's own `kill`.
		Mode->GodMode = FCString::Atoi(*Rest);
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
			Opponent->Kill();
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

// Do's commands, part 5: kills, clicks on units, talks, the travel map, merged saves, the journal and variables.
bool RunUnitTalkMapCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result)
{
	if (Cmd == TEXT("kill") && Mode)
	{
		// A test's quick death through the normal death path: "kill guest" / "kill host".
		auto* Session = UEICoopSessionSubsystem::Get(World);
		const TArray<AEIUnit*> Guests = Session ? Session->GuestHeroes() : TArray<AEIUnit*>();
		AEIUnit* U = Rest == TEXT("guest") ? (Guests.IsEmpty() ? nullptr : Guests[0]) : AEIPlayGameMode::MainHero(Mode);
		if (U) U->Kill();else Result = TEXT("no unit");
	}
	else if (Cmd == TEXT("killnearest") && Mode)
	{
		// A monster's body to loot, its own loot list as dealt.
		AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
		AEIUnit* Best = nullptr;
		const auto* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr;
		for (AEIUnit* U : Mode->Units)
		{
			if (U && !U->bPlayerUnit && U->IsAlive() && AI && AI->IsHostile(U) && (!Best || FVector::DistSquared(U->GetActorLocation(), Main->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Main->GetActorLocation()))) Best = U;
		}
		if (Best)
		{
			// Beside the guest's hero, in its sight: the click below is a player's.
			auto* KillSession = UEICoopSessionSubsystem::Get(World);
			const TArray<AEIUnit*> KillGuests = KillSession ? KillSession->GuestHeroes() : TArray<AEIUnit*>();
			if (Rest == TEXT("host") && Main)
			{
				// CL-218: beside the host's own hero, for the host's own pickup; a body with something to give.
				const FVector At = Main->GetActorLocation() + FVector(120.f, 0, 0);
				Best->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
				Best->SetScriptHidden(false); Best->SetLogicSpot(At); Best->NoteLogicDrawn(At);
				if (Best->Loot.IsEmpty()) Best->Loot.Add(TEXT("money[25]"));
			}
			else if (!KillGuests.IsEmpty())
			{
				const bool Beside = Rest == TEXT("beside");
				const FVector At = KillGuests[0]->GetActorLocation() + FVector(Beside ? 110.f : 300.f, 0, 0);
				Best->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
				if (Beside) { Best->SetScriptHidden(false); Best->SetLogicSpot(At); Best->NoteLogicDrawn(At); }
			}
			Best->Kill();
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
	else if (Cmd == TEXT("look") && PC)
	{
		// The camera over a unit (a pan), so that a click can find it on the screen.
		const int64 Entity = PickEntity(D, Fe, Rest, PC);
		const AActor* A = PC->HUDSubject(Entity);
		if (A) PC->GuestLookAt(A->GetActorLocation());else Result = TEXT("no unit");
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
			Record(D, TEXT("clicked_player"), double(PC->HUDContext().player));
			Record(D, TEXT("clicked_party"), View->party ? 1.0 : 0.0);
			Record(D, TEXT("clicked_alive"), View->alive ? 1.0 : 0.0);
			Record(D, TEXT("clicked_lootable"), (View->targetTraits & ei::unitview::trait(ei::unitview::TargetTrait::Lootable)) ? 1.0 : 0.0);
		}
		if (UnitPixel(PC, PC->HUDSubject(Entity), Pixel))
		{
			// CL-474: another figure standing over the unit's centre takes the click there (a body under a hero that
			// walked onto it). Click a part of the unit the pointer picks, as a player would: the nearest such pixel.
			if (PC->HUDUnitAt(float(Pixel.X), float(Pixel.Y), 0) != Entity)
			{
				bool bFound = false;
				for (int32 R = 6; R <= 60 && !bFound; R += 6)
					for (int32 Step = 0; Step < 16 && !bFound; ++Step)
					{
						const float A = Step * UE_TWO_PI / 16.0f;
						const FVector2D Try = Pixel + FVector2D(FMath::Cos(A), FMath::Sin(A)) * R;
						if (PC->HUDUnitAt(float(Try.X), float(Try.Y), 0) == Entity) {Pixel = Try;bFound = true;}
					}
			}
			Record(D, TEXT("clicked_pick"), double(PC->HUDUnitAt(float(Pixel.X), float(Pixel.Y), 0)));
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
	else if (Cmd == TEXT("closing_log_line"))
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
	else if (Cmd == TEXT("fieldlog") || (Cmd == TEXT("hostlog") && Mode))
	{
		// The message window key on this seat (0: Messages, 1: Collected Items).
		if (auto* Hud = Cast<AEIHUD>(Instance->GetFirstLocalPlayerController(World)->GetHUD())) Hud->KeyLog(FCString::Atoi(*Rest));
		else Result = TEXT("no hud");
	}
	else if (Cmd == TEXT("hostclick") && Mode)
	{
		// The host's own mouse on a unit: "hostclick nearest" or "hostclick guest".
		auto* Session = UEICoopSessionSubsystem::Get(World);
		AEIUnit* Main = AEIPlayGameMode::MainHero(Mode);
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
		else if (Rest == TEXT("corpse") && Main)
		{
			// CL-218: the nearest body not yet looted.
			for (AEIUnit* U : Mode->Units)
			{
				if (U && !U->bPlayerUnit && !U->IsAlive() && !U->bLooted
					&& (!Best || FVector::DistSquared(U->GetActorLocation(), Main->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Main->GetActorLocation()))) Best = U;
			}
		}
		else if (const auto* AI = Main ? Cast<AEIUnitAI>(Main->GetController()) : nullptr)
		{
			for (AEIUnit* U : Mode->Units)
			{
				if (U && !U->bPlayerUnit && U->IsAlive() && AI->IsHostile(U) && (!Best || FVector::DistSquared(U->GetActorLocation(), Main->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Main->GetActorLocation()))) Best = U;
			}
		}
		auto* HostPC = Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World));
		if (!Best || !HostPC) Result = TEXT("no unit");
		else if (Rest == TEXT("corpse"))
		{
			// CL-218: the order a click on the body gives (EIPlayerControls ApplyTargetSelection), without picking its
			// pixel among the ruins.
			D.HostTarget = Best;
			if (auto* LootAI = Cast<AEIUnitAI>(Main->GetController())) LootAI->OrderLoot(Best, false);
			else Result = TEXT("no AI");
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
		Record(D, TEXT("host_target_hp"), T ? T->HP : -1.0);
		Record(D, TEXT("host_target_max"), T ? T->Stats.MaxHP : -1.0);
		D.Report->SetBoolField(TEXT("host_target_alive"), T && T->IsAlive());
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
			HostPC->CursorPosition(CX, CY);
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
			Record(D, Rest + TEXT("_guest_topics"), Talk->GuestTopicsShown);
			Record(D, Rest + TEXT("_shots"), Talk->Shots);
			Record(D, Rest + TEXT("_fallbacks"), Talk->ShotFallbacks);
			Record(D, Rest + TEXT("_cuts"), Talk->ShotCuts);  // CL-485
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
			if (Talk->Box()) D.Report->SetNumberField(Rest + TEXT("_phrases"), Talk->Box()->PhraseCount());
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
	else if (Cmd == TEXT("mapreport"))
	{
		const AEITravelMap* Map = PC ? PC->GuestTravelMap() : Mode ? Mode->TravelMap.Get() : nullptr;
		D.Report->SetBoolField(Rest + TEXT("_map_open"), Map && Map->IsOpen());
		D.Report->SetBoolField(Rest + TEXT("_map_readonly"), Map && Map->bReadOnly);
		if (Map)
		{
			Record(D, Rest + TEXT("_map_pieces"), Map->Pieces);
			Record(D, Rest + TEXT("_map_picks"), Map->Picks);
			D.Report->SetStringField(Rest + TEXT("_map_picked"), Map->Picked);
			D.Report->SetStringField(Rest + TEXT("_map_allod"), Map->Allod);
		}
	}
	else if (Cmd == TEXT("mapclick") && (PC || Mode))
	{
		// The map's own press on the first offered piece: a guest's must do nothing.
		AEITravelMap* Map = PC ? PC->GuestTravelMap() : Mode->TravelMap.Get();
		if (Map && Map->IsOpen())
		{
			Map->SmokePressFirst();
		}
		else Result = TEXT("no map");
	}
	else if (Cmd == TEXT("mapcamp") && PC)
	{
		AEITravelMap* Map = PC->GuestTravelMap();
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
			D.Report->SetBoolField(Rest + TEXT("_objectives"), Mode ? Mode->IsObjectivesOpen()
				: PC && PC->GuestObjectives().IsValid() && PC->GuestObjectives()->IsUp());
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
            if (Rest == TEXT("arm")) Seat->SeatArmBelt(Holder, Item, Spell);
            D.Report->SetBoolField(Rest + TEXT("_wand_armed"), Seat->SeatBeltArmed(Holder, Item, Spell));
        };
        if (PC) Choice(PC);
        else Choice(Cast<AEIPlayerController>(Instance->GetFirstLocalPlayerController(World)));
    }
    else if (Cmd == TEXT("belt") && PC)
	{
		// A press on a belt cell of the guest's HUD, the real click ("belt 0", "belt 0 double").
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
		std::vector<ei::coophud::Subject> Subjects;
		int32 Order = 0;
		for (const int64 Id : PC->HUDParty()) Subjects.push_back({PC->HUDView(Id), PC->HUDShownFace(Id), Order++});
		const FVector2D Size = ViewportSize(Instance);
		bool bHit = false;
		for (const auto& Face : ei::coophud::faces(std::move(Subjects), PC->HUDContext(), AEIHUD::CoopFaceRoom(float(Size.X), float(Size.Y))))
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
		const auto Menu = Mode ? Mode->EscMenu : PC->GuestEscMenu();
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
	else if (Cmd == TEXT("optionscancel") && PC)
	{
		if (auto Options = PC->GuestOptions(); Options.IsValid() && Options->IsUp()) Options->Close();else Result = TEXT("not up");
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
		if (Session) Session->GuestFields(*D.Report);
	}
	else if (Cmd == TEXT("leaveanswer") && PC)
	{
		// The leave box's own answer: "leaveanswer 1" for yes.
		if (PC->GuestLeaveBoxUp()) PC->GuestLeaveAnswer(FCString::Atoi(*Rest) != 0);else Result = TEXT("no box");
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
		D.Report->SetStringField(Pre + TEXT("spell_pending"), UTF8_TO_TCHAR(PC->HUDSelection().pendingSpell().c_str()));
		Record(D, Pre + TEXT("spell_double_taps"), PC->SpellDoubleTaps);
		Record(D, Pre + TEXT("spell_refusals"), PC->SpellRefusals);
		D.Report->SetBoolField(Pre + TEXT("aim_wheel_up"), PC->FieldAimWheelUp());
		D.Report->SetBoolField(Pre + TEXT("menu_up"), PC->GuestMenuUp());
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
		Record(D, Pre + TEXT("acks"), PC->GuestAcks);
		Record(D, Pre + TEXT("acks_refused"), PC->GuestAcksRefused);
		Record(D, Pre + TEXT("quick_sent"), PC->GuestQuickSent);
		Record(D, Pre + TEXT("quick_refused"), PC->GuestQuickRefused);
		const auto* HeroView = PC->HUDView(PC->GuestOwnEntity());  // gait and mode are the hero view's (CL-36)
		Record(D, Pre + TEXT("gait"), HeroView ? ei::unitview::gait(*HeroView) : -1);
		D.Report->SetBoolField(Pre + TEXT("aggressive"), HeroView && HeroView->aggressive);
		Record(D, Pre + TEXT("clock"), R.Clock);
		Record(D, Pre + TEXT("permissions"), R.Permissions);
		Record(D, Pre + TEXT("money"), R.Money);
		Record(D, Pre + TEXT("hostile"), R.Hostile.Num());
		D.Report->SetBoolField(Pre + TEXT("menu_up"), PC->GuestMenuUp());
		D.Report->SetBoolField(Pre + TEXT("box_up"), PC->GuestMessageBox().IsValid() && PC->GuestMessageBox()->IsUp());
		D.Report->SetBoolField(Pre + TEXT("options_up"), PC->GuestOptions().IsValid() && PC->GuestOptions()->IsUp());
		D.Report->SetBoolField(Pre + TEXT("objectives_up"), PC->GuestObjectives().IsValid() && PC->GuestObjectives()->IsUp());
		if (const auto* Camera = PC->HUDCameraPawn()) D.Report->SetStringField(Pre + TEXT("camera"), Camera->GetActorLocation().ToCompactString());
		if (Hud)
		{
			Record(D, Pre + TEXT("field_faces"), Hud->FacesDrawn);
			Record(D, Pre + TEXT("field_spells"), Hud->SpellTiles);
			Record(D, Pre + TEXT("field_strip"), Hud->StripShown);
			D.Report->SetBoolField(Pre + TEXT("field_visible"), Hud->FieldWidgetsVisible());
			Record(D, Pre + TEXT("tutorial_received"), EICoopBroadcast::Counts().Tutorials);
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
			D.Report->SetBoolField(Pre + TEXT("log_visible"), Hud->IsFieldLogShown());
			D.Report->SetBoolField(Pre + TEXT("log_open"), Hud->MessageLog().open);
			Record(D, Pre + TEXT("log_mode"), Hud->MessageLog().mode);
			Record(D, Pre + TEXT("log_message_lines"), Hud->LogLines[0]);
			D.Report->SetStringField(Pre + TEXT("log_listing"), FString::Join(Hud->CollectedItemLines(), TEXT("\n")));
			if (const auto* GS = World->GetGameState<AEIPlayGameState>())
			{
				TArray<FString> Messages;
				for (const FEIMessage& Message : GS->Messages) Messages.Add(Message.Text);
				D.Report->SetStringField(Pre + TEXT("log_messages"), FString::Join(Messages, TEXT("\n")));
				// CL-253: each line's colour (the quest notes' own on every seat).
				TArray<FString> Colours;
				for (const FEIMessage& Message : GS->Messages) Colours.Add(Message.Color.ToFColor(true).ToHex().Left(6));
				D.Report->SetStringField(Pre + TEXT("log_colors"), FString::Join(Colours, TEXT("\n")));
			}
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
		if (auto Notice = PC->GuestDeathNotice(); Notice.IsValid()) Notice->Choose(SEIDeathNotice::Hide);else Result = TEXT("no notice");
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
