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
#include "EIUnitFog.h"
#include "EIBriefings.h"
#include "EIGridNav.h"
#include "EICoopPlayerController.h"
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
}  // namespace EICoopMenuDriver
