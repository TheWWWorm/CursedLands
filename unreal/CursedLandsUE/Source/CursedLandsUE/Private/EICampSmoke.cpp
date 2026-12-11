// -EIPlayCamp: the camp screen's dressing mode driven by clicks, then the
// trader's screens of record 3 (-EIShopSeed=<n> seeds its goods).
// -EIPlayCampItems=<item>[/<item>...] (spaces as +) puts those items in the
// bag first, e.g. enchanted ones for the pulse (camp_pulse_*);
// -EIPlayCampPulse=<phase> holds every pulse at that phase for the shots.
#include "EICamp.h"

#include "Dom/JsonObject.h"
#include "EICampScreen.h"
#include "EIFormats_shops.h"
#include "EIFormats_training.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIPlayGameState.h"
#include "EIPortraits.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"

// CampView.item_info_text (the remake prints it with ei_hud_shot.gd
// --shot-item-info): the name, the rows, then after a blank line each of the
// description, the trailing rows and a spell's runes.
static FString ItemInfoText(const ei::GameData& Game, const FString& Id)
{
	const ei::play::ItemText T = ei::play::itemText(Game, TCHAR_TO_UTF8(*Id));
	FString Out = UTF8_TO_TCHAR(T.name.c_str());
	for (const std::string& R : T.rows)
	{
		Out += TEXT("\n") + FString(UTF8_TO_TCHAR(R.c_str()));
	}
	const FString Desc = FString(UTF8_TO_TCHAR(T.desc.c_str())).TrimStartAndEnd();
	if (!Desc.IsEmpty())
	{
		Out += TEXT("\n\n") + Desc;
	}
	if (!T.tail.empty())
	{
		Out += TEXT("\n");
		for (const std::string& R : T.tail)
		{
			Out += TEXT("\n") + FString(UTF8_TO_TCHAR(R.c_str()));
		}
	}
	if (!T.wrap.empty())
	{
		Out += TEXT("\n\n") + FString(UTF8_TO_TCHAR(T.wrap.c_str()));
	}
	return Out;
}

// The camp smoke's steps (the step times below, one per case).
constexpr int32 CampSmokeSteps = 33;

void UEICampSubsystem::SmokeTick()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || Smoke.Step >= CampSmokeSteps)
	{
		return;
	}
	if (!Smoke.bOn)
	{
		Smoke.bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayCamp")) && FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Smoke.Log);
		if (!Smoke.bOn)
		{
			Smoke.Step = CampSmokeSteps;
			return;
		}
		FParse::Value(FCommandLine::Get(), TEXT("EIPlaySeconds="), Smoke.Seconds);
		Smoke.Json = MakeShared<FJsonObject>();
	}
	const float Steps[CampSmokeSteps] = {0.4f, 0.47f, 0.52f, 0.57f, 0.62f, 0.67f, 0.7f, 0.725f, 0.76f, 0.78f, 0.81f, 0.84f, 0.86f, 0.875f, 0.89f,
		0.9f, 0.91f, 0.92f, 0.925f, 0.93f, 0.935f, 0.94f, 0.945f, 0.95f, 0.954f, 0.958f, 0.962f, 0.966f, 0.97f, 0.973f, 0.976f, 0.98f, 0.984f};
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	if (World->GetTimeSeconds() < Smoke.Seconds * Steps[Smoke.Step] || !Script || !Script->IsRunning())
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(Smoke.Log, false);
	FJsonObject& J = *Smoke.Json;
	AEIUnit* U = Hero();
	auto RefundState = [this, U, &J](const TCHAR* Tag)
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (!U || !U->HasTraining() || !Data || !Data->IsOpen() || !Data->Game().db)
		{
			return;
		}
		ei::play::Training T, Start;
		for (int32 I = 0; I < ei::play::SkillCount; ++I)
		{
			T.skills[size_t(I)] = U->Skills[I];
		}
		for (const FString& P : U->TrainedPerks)
		{
			T.perks.push_back(TCHAR_TO_UTF8(*P));
		}
		const bool bStart = U->StartingTraining(Start);
		ei::training::Perks Perks(*Data->Game().db);
		TArray<FString> Levels;
		for (int32 S : U->Skills)
		{
			Levels.Add(FString::FromInt(S));
		}
		J.SetStringField(FString(TEXT("camp_refund_")) + Tag, FString::Printf(TEXT("skills=%s perks=%s exp=%d full=%d partial=%d reason_full=%s reason_partial=%s"),
			*FString::Join(Levels, TEXT(",")), *FString::Join(U->TrainedPerks, TEXT(",")), int32(U->Experience),
			int32(ei::training::refundAmount(Perks, T, T, true)), bStart ? int32(ei::training::refundAmount(Perks, T, Start, false)) : 0,
			UTF8_TO_TCHAR(ei::training::refundReason(Perks, T, U->Experience, bStart ? &Start : nullptr, true).c_str()),
			UTF8_TO_TCHAR(ei::training::refundReason(Perks, T, U->Experience, bStart ? &Start : nullptr, false).c_str())));
	};
	auto Cells = [this]()
	{
		TArray<FString> Out;
		if (Screen.IsValid())
		{
			for (const FString& S : Screen->Top)
			{
				Out.Add(S.IsEmpty() ? TEXT("-") : S);
			}
			Out.Add(TEXT("|"));
			for (const FString& S : Screen->Armor)
			{
				Out.Add(S.IsEmpty() ? TEXT("-") : S);
			}
			Out.Add(TEXT("|"));
			for (int32 I = 0; I < ei::camp::BagCells; ++I)
			{
				Out.Add(Screen->Bag[I].IsEmpty() ? TEXT("-") : FString::Printf(TEXT("%s x%d"), *Screen->Bag[I], Screen->BagCounts[I]));
			}
		}
		return FString::Join(Out, TEXT(" "));
	};
	// A click on the cell showing Item (the bag row scrolled to it first).
	auto Click = [this](const FString& Item, bool bBag, bool bShift = false)
	{
		if (!Screen.IsValid() || Item.IsEmpty())
		{
			return false;
		}
		if (bBag)
		{
			// The row as the screen shows it (through its filter).
			const int32 At = Screen->ShownBag.IndexOfByPredicate([&Item](const FString& S) { return S.Equals(Item, ESearchCase::IgnoreCase); });
			if (At == INDEX_NONE)
			{
				return false;
			}
			Screen->Scroll = FMath::Max(0, At - ei::camp::BagCells + 1);
			const int32 Cell = At - Screen->Scroll;
			Screen->Bag[Cell] = Screen->ShownBag[At];
			const ei::hud::Rect R = ei::camp::bagRect(Cell);
			Screen->ClickAt(R.x + 50, R.y + 50, bShift);
			return true;
		}
		for (int32 I = 0; I < ei::camp::TopCells; ++I)
		{
			if (Screen->Top[I].Equals(Item, ESearchCase::IgnoreCase))
			{
				Screen->ClickAt(ei::camp::topRect(I).x + 50, 50);
				return true;
			}
		}
		for (int32 I = 0; I < ei::camp::ArmorSlots; ++I)
		{
			if (Screen->Armor[I].Equals(Item, ESearchCase::IgnoreCase))
			{
				Screen->ClickAt(ei::camp::ArmorCenter[I][0], ei::camp::ArmorCenter[I][1]);
				return true;
			}
		}
		return false;
	};
	// The bag key holding Item (with or without its wear mark).
	auto BagWith = [this](const FString& Item)
	{
		for (const TPair<FString, int32>& P : BagItems())
		{
			if (P.Key.Equals(Item, ESearchCase::IgnoreCase) || P.Key.StartsWith(Item + TEXT("@"), ESearchCase::IgnoreCase))
			{
				return P.Key;
			}
		}
		return FString();
	};
	// The trade screen's rows as "id xN" (the counts left).
	auto TradeCells = [this]()
	{
		TArray<FString> Out;
		if (Screen.IsValid())
		{
			for (int32 I = 0; I < ei::camp::BagCells; ++I)
			{
				Out.Add(Screen->Goods[I].IsEmpty() ? TEXT("-") : FString::Printf(TEXT("%s x%d"), *Screen->Goods[I], Screen->GoodsCounts[I]));
			}
			Out.Add(TEXT("|"));
			for (int32 I = 0; I < ei::camp::BagCells; ++I)
			{
				Out.Add(Screen->Bag[I].IsEmpty() ? TEXT("-") : FString::Printf(TEXT("%s x%d"), *Screen->Bag[I], Screen->BagCounts[I]));
			}
		}
		return FString::Join(Out, TEXT(" "));
	};
	auto ClickSide = [this](const char* Id)
	{
		for (const ei::camp::SideButton& B : ei::camp::sideButtons())
		{
			if (B.id == Id && Screen.IsValid())
			{
				Screen->ClickAt(B.dest.x + B.dest.w * 0.5f, B.dest.y + B.dest.h * 0.5f);
			}
		}
	};
	auto GoodsWith = [this](const FString& Item)
	{
		for (const TPair<FString, int32>& P : ShopGoods())
		{
			if (P.Key == Item)
			{
				return P.Value;
			}
		}
		return 0;
	};
	AEIPlayGameState* GS = World->GetGameState<AEIPlayGameState>();
	APlayerController* PC = World->GetFirstPlayerController();
	const AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	const bool bTestShopMaterials = FParse::Param(FCommandLine::Get(), TEXT("EIPlayCampShopMaterials"));
	switch (Smoke.Step)
	{
	case 0:
		if (FString Extra; GS && FParse::Value(FCommandLine::Get(), TEXT("EIPlayCampItems="), Extra, false))
		{
			TArray<FString> Items;
			Extra.Replace(TEXT("+"), TEXT(" ")).ParseIntoArray(Items, TEXT("/"));
			for (const FString& Item : Items)
			{
				GS->Bag.FindOrAdd(Item) += 1;
			}
		}
		J.SetBoolField(TEXT("camp_village"), CampAvailable());
		J.SetStringField(TEXT("camp_hero"), U ? U->DisplayName : FString());
		Open();
		if (float Phase = -1.0f; Screen.IsValid() && FParse::Value(FCommandLine::Get(), TEXT("EIPlayCampPulse="), Phase))
		{
			Screen->SmokePulsePhase = Phase;
		}
		if (Screen.IsValid())
		{
			Screen->bPointerHover = false;
		}
		J.SetBoolField(TEXT("camp_open"), IsOpen());
		J.SetBoolField(TEXT("camp_hud_hidden"), Hud && !Hud->bShowHUD);
		J.SetStringField(TEXT("camp_money_text"), Text(TEXT("camp_current_money")));
		J.SetStringField(TEXT("camp_mode_text"), Text(TEXT("mode_weapons")));
		J.SetNumberField(TEXT("camp_textures"), Textures.Num());
		break;
	case 1:
		J.SetStringField(TEXT("camp_cells"), Cells());
		if (Screen.IsValid())
		{
			// The page's first-visit hint (CampView.screen_tutorial).
			const FEIScreenHint& H = Screen->Hint;
			J.SetStringField(TEXT("camp_hint"), FString::Printf(TEXT("%s visible %d cues %d"), UTF8_TO_TCHAR(H.Hints.last.c_str()), H.Hints.visible ? 1 : 0, H.Cues));
		}
		J.SetNumberField(TEXT("camp_figures"), Screen.IsValid() ? Screen->Figures : -1);
		if (const AEIPortraits* Stage = AEIPortraits::Find(World))
		{
			J.SetNumberField(TEXT("camp_items_missing"), Stage->ItemsMissing);
			J.SetStringField(TEXT("camp_doll_key"), Stage->DollKey);
			J.SetStringField(TEXT("camp_doll_clip"), Stage->DollClip);
			J.SetNumberField(TEXT("camp_dolls_built"), Stage->DollsBuilt);
			J.SetNumberField(TEXT("camp_doll_captures"), Stage->DollCaptures);
			J.SetNumberField(TEXT("camp_doll_time"), Stage->DollClipTime());
		}
		J.SetBoolField(TEXT("camp_world_paused"), World->IsPaused());
		J.SetBoolField(TEXT("camp_doll"), Screen.IsValid() && Screen->bDoll);
		J.SetNumberField(TEXT("camp_pulse_cells"), Screen.IsValid() ? Screen->PulseCells : -1);
		J.SetNumberField(TEXT("camp_rune_glyphs"), Screen.IsValid() ? Screen->RuneGlyphs : -1);  // GitHub #239
		J.SetStringField(TEXT("camp_pulse_log"), Screen.IsValid() ? FString::Join(Screen->PulseLog, TEXT(" | ")) : FString());
		if (Screen.IsValid())
		{
			// The hero widget as drawn: "label=value" rows, "!" before a red one.
			TArray<FString> Rows;
			for (const ei::camp::HeroRow& R : Screen->HeroRows)
			{
				Rows.Add(FString::Printf(TEXT("%s%s=%s"), R.red ? TEXT("!") : TEXT(""), *FString(UTF8_TO_TCHAR(R.label.c_str())).TrimStart(),
					UTF8_TO_TCHAR(R.value.c_str())));
			}
			J.SetStringField(TEXT("camp_hero_name"), Screen->HeroName);
			J.SetStringField(TEXT("camp_hero_rows"), FString::Join(Rows, TEXT(" | ")));
			J.SetBoolField(TEXT("camp_can_step_hero"), Screen->bCanStepHero);
			J.SetNumberField(TEXT("camp_hero_load"), U ? U->Stats.Load : -1.0f);
		}
		// The pointer over the worn shirt: its info in the right widget.
		if (Screen.IsValid())
		{
			Screen->UpdateHover(ei::camp::ArmorCenter[3][0], ei::camp::ArmorCenter[3][1]);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-camp.png"), true, false);
		// GitHub #197: a minimised window's skipped ticks while the figures' materials are released and collected;
		// the frames until the next step paint the screen as it stood. Before: the paint read a collected material.
		if (Screen.IsValid() && FParse::Param(FCommandLine::Get(), TEXT("EIPlayCampStale")))
		{
			Screen->SmokeDropFigures(30);
			J.SetBoolField(TEXT("camp_stale_dropped"), true);
		}
		break;
	case 2:
		// GitHub #197: the frames since the drop painted (the run is still here) and skipped the collected figures.
		J.SetNumberField(TEXT("camp_stale_skips"), Screen.IsValid() ? Screen->StaleSkips : -1);
		J.SetNumberField(TEXT("camp_stale_frames_left"), Screen.IsValid() ? Screen->SmokeMinimisedFrames : -1);
		// GitHub #282: the doll's idle a step later.
		if (const AEIPortraits* Stage = AEIPortraits::Find(World)) J.SetNumberField(TEXT("camp_doll_time_2"), Stage->DollClipTime());
		// The pulse a step later (it runs in real time unless held).
		J.SetStringField(TEXT("camp_pulse_log_2"), Screen.IsValid() ? FString::Join(Screen->PulseLog, TEXT(" | ")) : FString());
		if (Screen.IsValid())
		{
			TArray<FString> Rows;
			for (const std::string& R : Screen->Info.rows)
			{
				Rows.Add(UTF8_TO_TCHAR(R.c_str()));
			}
			J.SetStringField(TEXT("camp_info_id"), Screen->InfoId);
			J.SetStringField(TEXT("camp_info_name"), UTF8_TO_TCHAR(Screen->Info.name.c_str()));
			J.SetStringField(TEXT("camp_info_rows"), FString::Join(Rows, TEXT(" | ")));
			J.SetStringField(TEXT("camp_info_desc"), UTF8_TO_TCHAR(Screen->Info.desc.c_str()));
			J.SetNumberField(TEXT("camp_info_tail_rows"), double(Screen->Info.tail.size()));
			J.SetStringField(TEXT("camp_info_wrap"), UTF8_TO_TCHAR(Screen->Info.wrap.c_str()));
			// CampView.item_info_text of the hero's gear (the remake prints the same
			// with ei_hud_shot.gd --shot-item-info): name, rows, a blank line, the description.
			if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
			{
				TArray<FString> Texts;
				for (const FString& Id : U ? TArray<FString>{U->Weapons.IsEmpty() ? FString() : U->Weapons[0], U->Armors.Num() > 2 ? U->Armors[2] : FString()} : TArray<FString>())
				{
					if (Id.IsEmpty())
					{
						continue;
					}
					Texts.Add(Id + TEXT("\n") + ItemInfoText(Data->Game(), Id));
				}
				J.SetStringField(TEXT("camp_item_texts"), FString::Join(Texts, TEXT("\n----\n")));
				// Spell pieces, spell potions and enchanted gear from the edition's
				// tables (the remake prints the same ids with --shot-item-info).
				TArray<FString> Samples;
				for (const TCHAR* Id : {TEXT("rune:e1"), TEXT("rune:ic"), TEXT("keystone:fireball"), TEXT("spell:healing{e1;e1;r1}"), TEXT("potion 2"),
					TEXT("large potion 1"), TEXT("long sword.steel|arrow{it}"), TEXT("jun high pants.diamond|eagle_sight{ic;d1;m2}"), TEXT("wand 2|fireball{e1}")})
				{
					Samples.Add(FString(Id) + TEXT("\n") + ItemInfoText(Data->Game(), Id));
				}
				J.SetStringField(TEXT("camp_sample_texts"), FString::Join(Samples, TEXT("\n----\n")));
			}
			Screen->UpdateHover(-1.0f, -1.0f);
		}
		// The loot filter first (its button on the right of the bag row); the
		// armour then arriving in the bag switches it to "ready".
		if (Screen.IsValid())
		{
			Screen->ClickAt(785, 520);
			J.SetNumberField(TEXT("camp_filter_clicked"), Screen->Filter);
		}
		// The first worn armour piece off: to the bag with its wear.
		if (U && U->Armors.Num() > 0)
		{
			Smoke.Armor = U->Armors[0];
			J.SetStringField(TEXT("camp_armor"), Smoke.Armor);
			J.SetNumberField(TEXT("camp_armor_wear"), U->ArmorWear.IsValidIndex(0) ? U->ArmorWear[0] : -1.0f);
			J.SetBoolField(TEXT("camp_armor_clicked"), Click(Smoke.Armor, false));
		}
		J.SetStringField(TEXT("camp_press_off"), LastPress);
		J.SetNumberField(TEXT("camp_armors_after_off"), U ? U->Armors.Num() : -1);
		J.SetStringField(TEXT("camp_bag_armor"), BagWith(Smoke.Armor));
		J.SetNumberField(TEXT("camp_filter_after_off"), Screen.IsValid() ? Screen->Filter : -1);
		J.SetNumberField(TEXT("camp_filters_kept"), Screen.IsValid() ? Screen->FiltersKept : -1);  // switch_filters off
		break;
	case 3:
		J.SetStringField(TEXT("camp_shown_bag"), Screen.IsValid() ? FString::Join(Screen->ShownBag, TEXT(",")) : FString());
		J.SetBoolField(TEXT("camp_armor_back_clicked"), Click(BagWith(Smoke.Armor), true));
		J.SetStringField(TEXT("camp_press_on"), LastPress);
		J.SetNumberField(TEXT("camp_armors_after_on"), U ? U->Armors.Num() : -1);
		J.SetNumberField(TEXT("camp_armor_wear_after"), U && U->ArmorWear.Num() > 0 ? U->ArmorWear.Last() : -1.0f);
		J.SetStringField(TEXT("camp_bag_armor_after"), BagWith(Smoke.Armor));
		break;
	case 4:
		// The active weapon off, then back on (it comes last among the cells).
		if (U && U->Weapons.Num() > 0)
		{
			Smoke.Weapon = U->Weapons[0];
			J.SetStringField(TEXT("camp_weapon"), Smoke.Weapon);
			J.SetBoolField(TEXT("camp_weapon_clicked"), Click(Smoke.Weapon, false));
		}
		J.SetStringField(TEXT("camp_press_weapon_off"), LastPress);
		J.SetStringField(TEXT("camp_weapons_after_off"), U ? FString::Join(U->Weapons, TEXT(",")) : FString());
		break;
	case 5:
		J.SetBoolField(TEXT("camp_weapon_back_clicked"), Click(BagWith(Smoke.Weapon), true));
		J.SetStringField(TEXT("camp_press_weapon_on"), LastPress);
		J.SetStringField(TEXT("camp_weapons_after_on"), U ? FString::Join(U->Weapons, TEXT(",")) : FString());
		J.SetStringField(TEXT("camp_cells_after"), Cells());
		if (const AEIPortraits* Stage = AEIPortraits::Find(World))
		{
			// The look changed twice and came back: rebuilt each time.
			J.SetNumberField(TEXT("camp_dolls_after_dressing"), Stage->DollsBuilt);
		}
		break;
	case 6:
		// The left arrow held: the figure's front turns to the left.
		J.SetBoolField(TEXT("camp_turn_pressed"), Screen.IsValid() && Screen->ClickAt(315, 485));
		J.SetNumberField(TEXT("camp_turn_dir"), Screen.IsValid() ? Screen->TurnDir : 0);
		break;
	case 7:
		if (Screen.IsValid())
		{
			// The weapon cell's help, then the selected item after a press, then
			// the legs' armour row's help for the second screenshot.
			const ei::hud::Rect W = ei::camp::topRect(1);
			Screen->UpdateHover(W.x + 50, W.y + 50);
			J.SetNumberField(TEXT("camp_hover_help_cell"), Screen->HoverHelp);
			Screen->UpdateHover(-1.0f, -1.0f);
			J.SetStringField(TEXT("camp_selected"), Screen->SelectedId);
			Screen->UpdateHover(30, ei::camp::HeroRowsTop + 4 * ei::camp::HeroRowStep + 5);
			J.SetNumberField(TEXT("camp_hover_row"), Screen->HoverRow);
			Screen->ReleaseTurn();
			J.SetNumberField(TEXT("camp_turn_angle"), Screen->Angle);
			J.SetNumberField(TEXT("camp_turn_presses"), Screen->TurnPresses);
		}
		break;
	case 8:
		if (Screen.IsValid())
		{
			J.SetStringField(TEXT("camp_help_title"), Screen->HelpTitle);
			J.SetStringField(TEXT("camp_help_text"), Screen->HelpText);
			// The legs' armour per damage type (GitHub #132): "label=value" lines.
			TArray<FString> Lines;
			for (const TPair<FString, FString>& L : Screen->HelpLines)
			{
				Lines.Add(L.Key + TEXT("=") + L.Value);
			}
			J.SetStringField(TEXT("camp_help_lines"), FString::Join(Lines, TEXT(" | ")));
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-camp2.png"), true, false);
		break;
	case 9:
		// The pointer rests on the loot filter (tip 21103); the cells' tips.
		if (Screen.IsValid())
		{
			Screen->PointAt(785, 520);
			J.SetBoolField(TEXT("camp_tip_before_wait"), Screen->Tip.shown);
			const ei::hud::Rect W = ei::camp::topRect(0), A = ei::camp::armorRect(3);
			J.SetStringField(TEXT("camp_tip_weapon"), Screen->TipFor(W.x + 50, W.y + 50));
			J.SetStringField(TEXT("camp_tip_armor"), Screen->TipFor(A.x + A.w * 0.5f, A.y + A.h * 0.5f));
			J.SetStringField(TEXT("camp_tip_exit"), Screen->TipFor(760, 475));
			J.SetStringField(TEXT("camp_tip_arrow"), Screen->TipFor(31, 540));
		}
		break;
	case 10:
		// Shown after the rest, at the pointer's lower right.
		if (Screen.IsValid())
		{
			J.SetBoolField(TEXT("camp_tip_shown"), Screen->Tip.shown);
			J.SetStringField(TEXT("camp_tip"), Screen->TipText);
			J.SetNumberField(TEXT("camp_tip_anchor_x"), Screen->TipAnchor.X);
			J.SetNumberField(TEXT("camp_tip_anchor_y"), Screen->TipAnchor.Y);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-tip.png"), true, false);
		break;
	case 11:
		// The skills screen: its button (slot.wav), the bag on spell goods.
		if (Screen.IsValid())
		{
			Screen->PointAt(-1e6f, -1e6f);
			Screen->ClickAt(640, 475);
			J.SetStringField(TEXT("camp_mode"), Screen->Mode);
			J.SetNumberField(TEXT("camp_skills_filter"), Screen->Filter);
		}
		break;
	case 12:
		if (Screen.IsValid() && U)
		{
			// Each row: name | level | cost | command, as laid out; the
			// attribute rows; then experience granted for the training.
			TArray<FString> Rows;
			for (size_t I = 0; I < Screen->Skills.lines.size(); ++I)
			{
				const ei::camp::SkillLine& L = Screen->Skills.lines[I];
				Rows.Add(FString::Printf(TEXT("%s|%s|%d|%s|%s"), UTF8_TO_TCHAR(L.code.c_str()),
					Screen->SkillLabels.IsValidIndex(int32(I)) ? *Screen->SkillLabels[int32(I)] : TEXT(""), L.level,
					L.plate ? UTF8_TO_TCHAR(ei::training::costText(L.cost).c_str()) : TEXT("-"), UTF8_TO_TCHAR(L.command.c_str())));
			}
			J.SetStringField(TEXT("camp_skill_rows"), FString::Join(Rows, TEXT("\n")));
			TArray<FString> Attr;
			for (const ei::camp::HeroRow& R : Screen->HeroRows)
			{
				Attr.Add(FString(UTF8_TO_TCHAR(R.label.c_str())) + TEXT("=") + UTF8_TO_TCHAR(R.value.c_str()));
			}
			J.SetStringField(TEXT("camp_attribute_rows"), FString::Join(Attr, TEXT(" | ")));
			// Mode 1's top row: the hero's spells, their info and tooltip titles.
			J.SetStringField(TEXT("camp_spell_cells"), Cells());
			if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
			{
				TArray<FString> Texts, Titles;
				for (const FString& S : U->Spells)
				{
					Texts.Add(TEXT("spell:") + S + TEXT("\n") + ItemInfoText(Data->Game(), TEXT("spell:") + S));
					Titles.Add(UTF8_TO_TCHAR(ei::play::itemTitle(Data->Game(), TCHAR_TO_UTF8(*(TEXT("spell:") + S))).c_str()));
				}
				J.SetStringField(TEXT("camp_spell_texts"), FString::Join(Texts, TEXT("\n----\n")));
				J.SetStringField(TEXT("camp_spell_titles"), FString::Join(Titles, TEXT(" | ")));
			}
			// GitHub #122: the bag's spells a press would refuse are red.
			J.SetStringField(TEXT("camp_skills_bag"), FString::Join(Screen->ShownBag, TEXT(" | ")));
			J.SetStringField(TEXT("camp_skills_red"), FString::Join(Screen->RedItems, TEXT(" | ")));
			J.SetNumberField(TEXT("camp_exp_before"), U->Experience);
			U->Experience += 3000.0f;
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-skills.png"), true, false);
		break;
	case 13:
		if (Screen.IsValid() && U && U->HasTraining())
		{
			// Melee raised once, the first available ability learnt; the
			// known family's row then describes the ability.
			const int32 Melee = U->Skills[0];
			const float ToHit = U->Stats.ToHit;
				const float Experience = U->Experience;
			Screen->ClickAt(220, 140);
			J.SetBoolField(TEXT("camp_training_pending_only"), Screen->Deal().can && U->Skills[0] == Melee && U->Experience == Experience);
			{
				// GitHub #292: the staged training's experience under the deal's label, as a purchase's price.
				const ei::camp::TradeDeal Staged = Screen->Deal();
				J.SetStringField(TEXT("camp_training_deal_label"), Text(UTF8_TO_TCHAR(Staged.label.c_str())));
				J.SetNumberField(TEXT("camp_training_deal_total"), Staged.total);
			}
			Screen->CancelDeal();
			J.SetBoolField(TEXT("camp_training_cancelled"), !Screen->Deal().can && U->Skills[0] == Melee && U->Experience == Experience);
			Screen->ClickAt(220, 140);
			Screen->HoldSkill.Reset();  // the smoke releases the button at once
			J.SetNumberField(TEXT("camp_melee_before"), Melee);
			J.SetNumberField(TEXT("camp_to_hit_before"), ToHit);
			const int32 Perks = U->TrainedPerks.Num();
			Screen->ClickAt(420, 140);
			Screen->Accept();
			J.SetNumberField(TEXT("camp_melee_after"), U->Skills[0]);
			J.SetNumberField(TEXT("camp_to_hit_after"), U->Stats.ToHit);
			J.SetNumberField(TEXT("camp_perks_before"), Perks);
			J.SetStringField(TEXT("camp_perks_after"), FString::Join(U->TrainedPerks, TEXT(",")));
			J.SetNumberField(TEXT("camp_exp_after"), U->Experience);
			J.SetNumberField(TEXT("camp_trainings"), U->Trainings);
			J.SetNumberField(TEXT("camp_skill_presses"), Screen->SkillPresses);
		}
		break;
	case 14:
		// The learnt family's row (the first known one) describes it.
		if (Screen.IsValid())
		{
			Screen->UpdateHover(220, 335);
			J.SetNumberField(TEXT("camp_hover_skill"), Screen->HoverSkill);
		}
		break;
	case 15:
		if (Screen.IsValid())
		{
			J.SetStringField(TEXT("camp_desc_title"), Screen->DescTitle);
			TArray<FString> Ranks;
			for (const SEICampScreen::FRankText& R : Screen->DescRanks)
			{
				Ranks.Add(R.Title + TEXT(" /") + R.Effect + TEXT(" /") + R.Cost + (R.bKnown ? TEXT(" +") : TEXT("")));
			}
			J.SetStringField(TEXT("camp_desc_ranks"), FString::Join(Ranks, TEXT(" | ")));
			TArray<FString> Rows;
			for (size_t I = 0; I < Screen->Skills.lines.size(); ++I)
			{
				const ei::camp::SkillLine& L = Screen->Skills.lines[I];
				Rows.Add(FString::Printf(TEXT("%s|%d|%s|%s"), UTF8_TO_TCHAR(L.code.c_str()), L.level,
					L.plate ? UTF8_TO_TCHAR(ei::training::costText(L.cost).c_str()) : TEXT("-"), UTF8_TO_TCHAR(L.command.c_str())));
			}
			J.SetStringField(TEXT("camp_skill_rows_after"), FString::Join(Rows, TEXT("\n")));
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-skills2.png"), true, false);
		break;
	case 16:
		if (Screen.IsValid() && U && U->HasTraining())
		{
			// Right-click on melee's and on the learnt family's cost plates
			// (the smoke releases the button at once); melee's row hovered.
			RefundState(TEXT("start"));
			const FString Learnt = U->TrainedPerks.Last();
			const int32 Row = Screen->Skills.lines.size() > 7 ? 7 : 6;
			J.SetBoolField(TEXT("camp_unlearn_skill"), Screen->UnlearnAt(360, 140));
			Screen->HoldSkill.Reset();
			const float Y = Screen->Skills.lines.size() > size_t(Row) ? Screen->Skills.lines[size_t(Row)].rect.y + 5.0f : 0.0f;
			J.SetStringField(TEXT("camp_unlearn_family_row"), Screen->Skills.lines.size() > size_t(Row) ? UTF8_TO_TCHAR(Screen->Skills.lines[size_t(Row)].code.c_str()) : TEXT(""));
			J.SetBoolField(TEXT("camp_unlearn_perk"), Screen->UnlearnAt(360, Y));
			Screen->HoldSkill.Reset();
			J.SetBoolField(TEXT("camp_unlearn_pending_only"), U->TrainedPerks.Contains(Learnt));
			Screen->Accept();
			J.SetStringField(TEXT("camp_unlearnt_perk"), Learnt);
			J.SetNumberField(TEXT("camp_unlearns"), Screen->Unlearns);
			Screen->UpdateHover(220, 140);
		}
		break;
	case 17:
		if (Screen.IsValid() && U)
		{
			RefundState(TEXT("unlearnt"));
			J.SetStringField(TEXT("camp_unlearn_help"), Screen->DescUnlearn);
			// GitHub #322: each attribute row's help on the skills screen, "title=body chars" (the body was empty).
			{
				TArray<FString> Helps;
				for (int32 Row = 0; Row < Screen->HeroRows.Num(); ++Row)
				{
					Screen->UpdateHover(30, ei::camp::HeroRowsTop + Row * ei::camp::HeroRowStep + 5);
					if (Screen->HoverRow != Row) continue;
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
					Helps.Add(FString::Printf(TEXT("%s=%d"), *Screen->HelpTitle, Screen->HelpText.Len()));
				}
				J.SetStringField(TEXT("camp_attribute_helps"), FString::Join(Helps, TEXT(" | ")));
				Screen->UpdateHover(-1.0f, -1.0f);
			}
			// "Reset skills...": its help, then the full reset through the dialog.
			Screen->UpdateHover(Screen->Refund.rect.x + Screen->Refund.rect.w * 0.5f, Screen->Refund.rect.y + Screen->Refund.rect.h * 0.5f);
		}
		break;
	case 18:
		if (Screen.IsValid() && U)
		{
			J.SetStringField(TEXT("camp_refund_help"), Screen->DescBody);
			J.SetBoolField(TEXT("camp_refund_enabled"), Screen->Refund.enabled);
			// GitHub #200: the button stays clear of the skills screen's accept and cancel (it covered both at (20,462)).
			{
				bool bOver = false;
				for (const ei::camp::SideButton& B : ei::camp::sideButtons())
					if (B.id == "accept" || B.id == "cancel")
						for (float Fx : {0.1f, 0.5f, 0.9f})
							for (float Fy : {0.1f, 0.5f, 0.9f})
								bOver |= Screen->Refund.rect.contains(B.dest.x + B.dest.w * Fx, B.dest.y + B.dest.h * Fy);
				J.SetBoolField(TEXT("camp_refund_over_sides"), bOver);
				J.SetNumberField(TEXT("camp_refund_y"), Screen->Refund.rect.y);
			}
			Screen->ClickAt(Screen->Refund.rect.x + Screen->Refund.rect.w * 0.5f, Screen->Refund.rect.y + Screen->Refund.rect.h * 0.5f);
			J.SetBoolField(TEXT("camp_reset_dialog"), Screen->bResetDialog);
			Screen->ChooseReset(1);
			RefundState(TEXT("full"));
			Screen->ClickAt(Screen->Refund.rect.x + Screen->Refund.rect.w * 0.5f, Screen->Refund.rect.y + Screen->Refund.rect.h * 0.5f);
			Screen->ChooseReset(0);
			J.SetNumberField(TEXT("camp_reset_choices"), Screen->ResetChoices);
		}
		break;
	case 19:
		if (Screen.IsValid() && U)
		{
			RefundState(TEXT("restored"));
			// The dialog again for the shot: restoring is now refused.
			Screen->ClickAt(Screen->Refund.rect.x + Screen->Refund.rect.w * 0.5f, Screen->Refund.rect.y + Screen->Refund.rect.h * 0.5f);
			TArray<FString> Rows;
			for (const ei::camp::DialogRow& R : Screen->DialogRows)
			{
				const FString S = EIText::T(UTF8_TO_TCHAR(R.text.c_str()));
				Rows.Add(R.kind == ei::camp::DialogRow::Button ? FString::Printf(TEXT("[%s%s]"), *S, R.enabled ? TEXT("") : TEXT(" off")) : S);
			}
			J.SetStringField(TEXT("camp_reset_dialog_rows"), FString::Join(Rows, TEXT(" | ")));
			J.SetNumberField(TEXT("camp_reset_dialog_focus"), Screen->DialogFocus);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-reset.png"), true, false);
		break;
	case 20:
	{
		if (Screen.IsValid())
		{
			// Esc cancels the dialog (cancel.wav) and keeps the screen open.
			Screen->ChooseReset(2);
			J.SetBoolField(TEXT("camp_reset_dialog_after"), Screen->bResetDialog);
			// The first spell off into the bag (Session "unlearn"), then back
			// from the bag cell that shows it (Session "learn").
			if (U)
			{
				const FString First = U->Spells.IsValidIndex(0) ? TEXT("spell:") + U->Spells[0] : FString();
				Screen->ClickAt(50, 50);
				J.SetStringField(TEXT("camp_spell_unlearn_press"), LastPress);
				J.SetStringField(TEXT("camp_spells_after_unlearn"), FString::Join(U->Spells, TEXT(",")));
				J.SetStringField(TEXT("camp_bag_spell"), BagWith(First));
				Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
				const int32 Cell = Screen->ShownBag.IndexOfByKey(First) - Screen->Scroll;
				J.SetNumberField(TEXT("camp_bag_spell_cell"), Cell);
				if (Cell >= 0 && Cell < ei::camp::BagCells)
				{
					const ei::hud::Rect R = ei::camp::bagRect(Cell);
					Screen->ClickAt(R.x + R.w * 0.5f, R.y + R.h * 0.5f);
				}
				J.SetStringField(TEXT("camp_spell_learn_press"), LastPress);
				J.SetStringField(TEXT("camp_spells_after_learn"), FString::Join(U->Spells, TEXT(",")));
				J.SetStringField(TEXT("camp_bag_spell_after"), BagWith(First));
				J.SetNumberField(TEXT("camp_spell_learns"), SpellLearns);
				J.SetNumberField(TEXT("camp_spell_unlearns"), SpellUnlearns);
				// A spell with runes put in the bag and hovered for the shot: the
				// right widget shows its info with the runes line last.
				AddToBag(TEXT("spell:healing{e1;e1;r1}"));
				Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
				const int32 Sample = Screen->ShownBag.IndexOfByKey(TEXT("spell:healing{e1;e1;r1}")) - Screen->Scroll;
				J.SetNumberField(TEXT("camp_spell_info_cell"), Sample);
				if (Sample >= 0 && Sample < ei::camp::BagCells)
				{
					const ei::hud::Rect R = ei::camp::bagRect(Sample);
					SpellInfoAt = FVector2f(R.x + R.w * 0.5f, R.y + R.h * 0.5f);
					Screen->UpdateHover(SpellInfoAt.X, SpellInfoAt.Y);
				}
			}
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-spellinfo.png"), true, false);
		break;
	}
	case 21:
	{
		if (Screen.IsValid())
		{
			// The right widget and the tooltip of the hovered spell as drawn.
			TArray<FString> Rows;
			for (const std::string& R : Screen->Info.rows)
			{
				Rows.Add(UTF8_TO_TCHAR(R.c_str()));
			}
			J.SetStringField(TEXT("camp_spell_info_id"), Screen->InfoId);
			J.SetStringField(TEXT("camp_spell_info_name"), UTF8_TO_TCHAR(Screen->Info.name.c_str()));
			J.SetStringField(TEXT("camp_spell_info_rows"), FString::Join(Rows, TEXT(" | ")));
			J.SetStringField(TEXT("camp_spell_info_wrap"), UTF8_TO_TCHAR(Screen->Info.wrap.c_str()));
			J.SetStringField(TEXT("camp_spell_tip"), Screen->TipFor(SpellInfoAt.X, SpellInfoAt.Y));
			Screen->UpdateHover(-1.0f, -1.0f);
			TakeFromBag(TEXT("spell:healing{e1;e1;r1}"));
		}
		// Back to the dressing screen (the filter returns to "all").
		if (Screen.IsValid())
		{
			Screen->ClickAt(640, 445);
			J.SetStringField(TEXT("camp_mode_back"), Screen->Mode);
			J.SetNumberField(TEXT("camp_filter_back"), Screen->Filter);
		}
		break;
	}
	case 22:
	{
		// The briefing's "constr3" topic: record 3 (items and spells) restocks
		// and opens on the item trade. The purse and a bronze hammer to sell
		// are fixtures for the deal (ei_hud_shot.gd --shot-trade the same).
		if (GS)
		{
			GS->Money = 50000;
		}
		AddToBag(TEXT("hammer.bronze"));
		J.SetBoolField(TEXT("trade_open"), OpenShop(3));
		if (Screen.IsValid())
		{
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			TArray<FString> Stock, Sides;
			for (const TPair<FString, int32>& P : ShopGoods())
			{
				Stock.Add(FString::Printf(TEXT("%s x%d"), *P.Key, P.Value));
			}
			for (const std::string& S : Screen->Sides())
			{
				Sides.Add(UTF8_TO_TCHAR(S.c_str()));
			}
			J.SetNumberField(TEXT("trade_shop"), ShopId);
			const TMap<FString, float> Vars = Script->Vars();
			const float* Current = Vars.Find(TEXT("constr.current"));
			J.SetNumberField(TEXT("trade_constr_current"), Current ? *Current : -1.0f);
			J.SetNumberField(TEXT("trade_restocks"), Restocks);
			J.SetStringField(TEXT("trade_stock"), FString::Join(Stock, TEXT(", ")));
			J.SetStringField(TEXT("trade_mode"), Screen->Mode);
			J.SetStringField(TEXT("trade_mode_text"), Text(TEXT("mode_itemtrade")));
			J.SetStringField(TEXT("trade_sides"), FString::Join(Sides, TEXT(",")));
			J.SetNumberField(TEXT("trade_bag_filter"), Screen->Filter);
			J.SetNumberField(TEXT("trade_goods_filter"), Screen->GoodsFilter[0]);
			J.SetStringField(TEXT("trade_cells"), TradeCells());
			J.SetStringField(TEXT("trade_help_title"), Screen->ModeHelpTitle);
			J.SetStringField(TEXT("trade_help_text"), Screen->ModeHelpText);
			J.SetStringField(TEXT("trade_tip_goods_filter"), Screen->TipFor(10, 40));
			J.SetStringField(TEXT("trade_tip_goods_arrow"), Screen->TipFor(40, 50));
			J.SetStringField(TEXT("trade_tip_goods"), Screen->TipFor(100, 50));
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-trade.png"), true, false);
		break;
	}
	case 23:
		if (Screen.IsValid())
		{
			// The first goods onto the buy pile twice, the first bag cell (the
			// hammer, the bag's only tradeable item) onto the sell pile, the
			// first bought back.
			const FString Buy = Screen->Goods[0], Sell = Screen->Bag[0];
			J.SetStringField(TEXT("trade_buy_item"), Buy);
			J.SetStringField(TEXT("trade_sell_item"), Sell);
			J.SetNumberField(TEXT("trade_buy_price"), Screen->Price(Buy, true));
			J.SetNumberField(TEXT("trade_sell_price"), Screen->Price(Sell, false));
			Screen->ClickAt(100, 50);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			Screen->ClickAt(100, 50);
			Screen->ClickAt(100, 550);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("trade_buy_pile"), FString::Join(Screen->BuyPile, TEXT(",")));
			J.SetStringField(TEXT("trade_sell_pile"), FString::Join(Screen->SellPile, TEXT(",")));
			Screen->ClickAt(250, 150);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("trade_buy_pile_after_back"), FString::Join(Screen->BuyPile, TEXT(",")));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("trade_deal_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("trade_deal_total"), D.total);
			J.SetStringField(TEXT("trade_deal_amount"), UTF8_TO_TCHAR(ei::camp::dealAmount(D.total).c_str()));
			J.SetBoolField(TEXT("trade_deal_can"), D.can);
			J.SetStringField(TEXT("trade_cells_piled"), TradeCells());
			J.SetStringField(TEXT("trade_tip_pile"), Screen->TipFor(250, 150));
			J.SetNumberField(TEXT("trade_pile_moves"), Screen->PileMoves);
			J.SetNumberField(TEXT("trade_pile_refusals"), Screen->PileRefusals);
			// The sold hammer's pile cell hovered for the shot: the right widget
			// shows it.
			Screen->UpdateHover(250, 350);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-tradepiles.png"), true, false);
		break;
	case 24:
		if (Screen.IsValid())
		{
			const FString Buy = Screen->BuyPile.IsEmpty() ? FString() : Screen->BuyPile[0];
			const FString Sell = Screen->SellPile.IsEmpty() ? FString() : Screen->SellPile[0];
			const int32 GoodsBefore = GoodsWith(Buy);
			Screen->UpdateHover(-1.0f, -1.0f);
			// The goods row on potions (3), which the sold hammer does not pass:
			// its arrival switches the row (switch_filters).
			J.SetNumberField(TEXT("trade_shop_arrivals_before"), Screen->ShopArrivals);
			Screen->GoodsFilter[0] = 3;
			ClickSide("accept");
			J.SetNumberField(TEXT("trade_shop_arrivals"), Screen->ShopArrivals);
			J.SetNumberField(TEXT("trade_shop_switches"), Screen->ShopSwitches);
			J.SetNumberField(TEXT("trade_goods_filter_after_sale"), Screen->GoodsFilter[0]);
			J.SetNumberField(TEXT("trade_money_after"), GS ? GS->Money : -1);
			J.SetNumberField(TEXT("trade_trades"), Trades);
			J.SetNumberField(TEXT("trade_refused"), TradesRefused);
			J.SetBoolField(TEXT("trade_piles_empty"), Screen->BuyPile.IsEmpty() && Screen->SellPile.IsEmpty());
			J.SetStringField(TEXT("trade_bag_bought"), BagWith(Buy));
			J.SetStringField(TEXT("trade_bag_sold"), BagWith(Sell));
			J.SetNumberField(TEXT("trade_goods_bought_before"), GoodsBefore);
			J.SetNumberField(TEXT("trade_goods_bought_after"), GoodsWith(Buy));
			J.SetStringField(TEXT("trade_record_sold"), GS && GS->Shops.Contains(3) ? FString::Join(GS->Shops[3].Sold, TEXT(",")) : FString());
			// The spell trade: its own goods and the spell bag filter.
			ClickSide("spelltrade");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("trade_spell_mode"), Screen->Mode);
			J.SetNumberField(TEXT("trade_spell_bag_filter"), Screen->Filter);
			J.SetStringField(TEXT("trade_spell_cells"), TradeCells());
			J.SetStringField(TEXT("trade_spell_help_title"), Screen->ModeHelpTitle);
			J.SetStringField(TEXT("trade_spell_tip_filter"), Screen->TipFor(10, 40));
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-spelltrade.png"), true, false);
		break;
	case 25:
		if (Screen.IsValid())
		{
			// The repair screen: a worn bronze hammer (a fixture) onto the pile.
			AddToBag(TEXT("hammer.bronze@100"));
			ClickSide("repair");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("repair_mode"), Screen->Mode);
			J.SetStringField(TEXT("repair_mode_text"), Text(TEXT("mode_itemrepair")));
			J.SetNumberField(TEXT("repair_bag_filter"), Screen->Filter);
			J.SetStringField(TEXT("repair_cells"), TradeCells());
			J.SetStringField(TEXT("repair_help_title"), Screen->ModeHelpTitle);
			J.SetStringField(TEXT("repair_tip_filter"), Screen->TipFor(10, 510));
			J.SetStringField(TEXT("repair_tip_filter_damaged"), Screen->TipFor(10, 580));
			Screen->ClickAt(100, 550);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("repair_pile"), FString::Join(Screen->RepairPile, TEXT(",")));
			J.SetNumberField(TEXT("repair_price"), Screen->RepairPile.IsEmpty() ? -1 : Screen->RepairPrice(Screen->RepairPile[0]));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("repair_deal_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("repair_deal_total"), D.total);
			J.SetStringField(TEXT("repair_cells_piled"), TradeCells());
			J.SetStringField(TEXT("repair_tip_pile"), Screen->TipFor(250, 150));
			J.SetNumberField(TEXT("repair_money_before"), GS ? GS->Money : -1);
			Screen->UpdateHover(350, 150);
			J.SetNumberField(TEXT("repair_hover_help"), Screen->HoverHelp);
			Screen->UpdateHover(250, 150);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-repair.png"), true, false);
		break;
	case 26:
		if (Screen.IsValid())
		{
			Screen->UpdateHover(-1.0f, -1.0f);
			ClickSide("accept");
			J.SetNumberField(TEXT("repair_money_after"), GS ? GS->Money : -1);
			J.SetNumberField(TEXT("repair_repairs"), Repairs);
			J.SetBoolField(TEXT("repair_pile_empty"), Screen->RepairPile.IsEmpty());
			J.SetStringField(TEXT("repair_bag_hammer"), BagWith(TEXT("hammer.bronze")));
			// The dressing screen with the trader: "repair all" of the hero's
			// worn weapon (50 lost, a fixture).
			ClickSide("weapons");
			if (U && U->WeaponWear.Num() > 0)
			{
				U->WeaponWear[0] = 50.0f;
			}
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			TArray<FString> Sides;
			for (const std::string& S : Screen->Sides())
			{
				Sides.Add(UTF8_TO_TCHAR(S.c_str()));
			}
			J.SetStringField(TEXT("repair_all_sides"), FString::Join(Sides, TEXT(",")));
			J.SetStringField(TEXT("repair_all_worn"), FString::Join(WornItems(), TEXT(",")));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("repair_all_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("repair_all_total"), D.total);
			J.SetBoolField(TEXT("repair_all_cancel"), D.cancel);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-repairall.png"), true, false);
		break;
	case 27:
	{
		if (Screen.IsValid())
		{
			const int32 Before = GS ? GS->Money : -1;
			ClickSide("accept");
			J.SetNumberField(TEXT("repair_all_paid"), GS ? Before - GS->Money : -1);
			J.SetNumberField(TEXT("repair_all_wear_after"), U && U->WeaponWear.Num() > 0 ? U->WeaponWear[0] : -1.0f);
			J.SetNumberField(TEXT("repair_repairs_after_all"), Repairs);
			// The item constructor: a hammer's blueprint and ten bronze units
			// (fixtures) piled from the bag.
			AddToBag(TEXT("bp:hammer"));
			for (int32 I = 0; I < 10; ++I)
			{
				AddToBag(TEXT("material.bronze"));
			}
			const FString Bronze = TEXT("material.bronze");
			if (FEIShopRecord* Stock = bTestShopMaterials && GS ? GS->Shops.Find(ShopId) : nullptr)
			{
				const int32 At = Stock->Goods.Find(Bronze);
				if (At == INDEX_NONE)
				{
					Stock->Goods.Add(Bronze);
					Stock->Counts.Add(10);
				}
				else
				{
					Stock->Counts[At] = 10;
				}
			}
			ClickSide("itemconstr");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			TArray<FString> Sides;
			for (const std::string& S : Screen->Sides())
			{
				Sides.Add(UTF8_TO_TCHAR(S.c_str()));
			}
			J.SetStringField(TEXT("constr_mode"), Screen->Mode);
			J.SetStringField(TEXT("constr_mode_text"), Text(TEXT("mode_itemconstr")));
			J.SetStringField(TEXT("constr_sides"), FString::Join(Sides, TEXT(",")));
			J.SetNumberField(TEXT("constr_bag_filter"), Screen->Filter);
			J.SetNumberField(TEXT("constr_goods_filter"), Screen->GoodsFilter[0]);
			J.SetStringField(TEXT("constr_cells"), TradeCells());
			J.SetStringField(TEXT("constr_help_title"), Screen->ModeHelpTitle);
			J.SetStringField(TEXT("constr_tip_filter"), Screen->TipFor(10, 510));
			J.SetStringField(TEXT("constr_tip_goods_filter"), Screen->TipFor(785, 80));
			// The goods' "All items" (filter 5) as the constructor shows it (GitHub #136), then the filter as it was.
			{
				const int32 Was = Screen->GoodsFilter[0];
				Screen->GoodsFilter[0] = ei::camp::ConstrGoodsFilter;
				Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
				J.SetStringField(TEXT("constr_goods_all"), TradeCells());
				J.SetStringField(TEXT("constr_tip_goods_all"), Screen->TipFor(785 - 25.0f * float(5 - ei::camp::ConstrGoodsFilter), 80));
				Screen->GoodsFilter[0] = Was;
				Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			}
			// No blueprint yet: every material red, and a material pressed takes no cell (GitHub #131 case 5).
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetNumberField(TEXT("constr_red_rows_empty"), Screen->RedRows);
			const int32 SoundsBefore = Screen->RefusalSounds;
			const int32 RefusalsBefore = Screen->PileRefusals;
			J.SetBoolField(TEXT("constr_material_clicked"), Click(TEXT("material.bone"), true));
			J.SetNumberField(TEXT("constr_material_refusals"), Screen->PileRefusals - RefusalsBefore);
			J.SetStringField(TEXT("constr_mat_without_bp"), UTF8_TO_TCHAR(Screen->Constr.mat.c_str()));
			// GitHub #324 item 7: the refused material played the cancel sound.
			J.SetNumberField(TEXT("constr_refusal_sounds"), Screen->RefusalSounds - SoundsBefore);
			Click(TEXT("bp:hammer"), true);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			// GitHub #324: with the blueprint and no material every material cell it takes is needed.
			J.SetNumberField(TEXT("constr_needed_empty"), Screen->ConstrShown.needed);
			// GitHub #326: the 8 material cells as drawn, F filled, N needed, U unused, . plain.
			{
				FString States;
				for (int32 I = 0; I < ei::camp::ConstrMatCells; ++I)
				{
					static const TCHAR Marks[] = TEXT(".FNU");
					States.AppendChar(Marks[int32(ei::camp::constrCellState(Screen->ConstrShown, I))]);
				}
				J.SetStringField(TEXT("constr_cell_states_empty"), States);
			}
			// GitHub #326's pictures: -EIPlayCampConstrEmpty takes the constructor's shot here, the blueprint piled and
			// no material, its needed cells framed and the others shaded (the smoke then goes on without this step's rest).
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayCampConstrEmpty")))
			{
				FScreenshotRequest::RequestScreenshot(Base + TEXT("-constr.png"), true, false);
				break;
			}
			J.SetNumberField(TEXT("constr_components"), ei::shops::components(*UEIGameDataSubsystem::Get(this)->Game().db, "bp:hammer"));
			// With the blueprint piled and no material yet: the rows it cannot be made of are red (issue 125).
			J.SetNumberField(TEXT("constr_red_rows"), Screen->RedRows);
			J.SetStringField(TEXT("constr_cells_blueprint"), TradeCells());
			Click(Bronze, true);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			if (bTestShopMaterials && GS)
			{
				const int32 At = Screen->ShownGoods.Find(Bronze);
				J.SetBoolField(TEXT("constr_shop_material_shown"), At != INDEX_NONE);
				J.SetNumberField(TEXT("constr_bag_quote"), Screen->Deal().total);
				J.SetNumberField(TEXT("constr_bronze_price"), Screen->Price(Bronze, true));
				J.SetNumberField(TEXT("constr_bag_bronze_before"), GS->Bag.FindRef(Bronze));
				J.SetNumberField(TEXT("constr_shop_bronze_before"), GoodsWith(Bronze));
				if (At != INDEX_NONE)
				{
					Screen->GoodsScroll[0] = FMath::Max(0, At - ei::camp::BagCells + 1);
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
					Screen->ClickAt(100.0f + float(At - Screen->GoodsScroll[0]) * 100.0f, 50.0f);
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
				}
				J.SetNumberField(TEXT("constr_bag_bronze_left"), Screen->BagLeft(Bronze));
				J.SetNumberField(TEXT("constr_shop_bronze_left"), Screen->GoodsLeft(Bronze));
			}
			const ei::camp::ConstrPile& C = Screen->Constr;
			J.SetStringField(TEXT("constr_pile"), FString::Printf(TEXT("%s|%s|%s|%s"), UTF8_TO_TCHAR(C.ready.c_str()), UTF8_TO_TCHAR(C.bp.c_str()),
				UTF8_TO_TCHAR(C.mat.c_str()), UTF8_TO_TCHAR(C.spell.c_str())));
			J.SetStringField(TEXT("constr_result"), UTF8_TO_TCHAR(Screen->ConstrShown.result.c_str()));
			FString CellItem;
			int32 CellHelp = -1;
			const ei::hud::Rect Ready = ei::camp::constrReadyRect();
			Screen->ConstrCellAt(Ready.x + Ready.w * .5f, Ready.y + Ready.h * .5f, CellItem, CellHelp);
			J.SetStringField(TEXT("constr_ready_shown"), CellItem);
			const ei::hud::Rect Preview = ei::camp::constrPreviewRect();
			Screen->ConstrCellAt(Preview.x + Preview.w * .5f, Preview.y + Preview.h * .5f, CellItem, CellHelp);
			J.SetStringField(TEXT("constr_preview_shown"), CellItem);
			J.SetStringField(TEXT("constr_preview_label"), EIText::T(TEXT("Build preview")));
			J.SetNumberField(TEXT("constr_mats"), Screen->ConstrShown.mats);
			J.SetNumberField(TEXT("constr_needed"), Screen->ConstrShown.needed);
			J.SetStringField(TEXT("constr_result_name"), UTF8_TO_TCHAR(Screen->ResultInfo.name.c_str()));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("constr_deal_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("constr_deal_total"), D.total);
			J.SetBoolField(TEXT("constr_deal_can"), D.can);
			J.SetBoolField(TEXT("constr_deal_cancel"), D.cancel);
			J.SetStringField(TEXT("constr_info_models"), Screen->InfoModels[0] + TEXT("|") + Screen->InfoModels[1]);
			J.SetStringField(TEXT("constr_cells_piled"), TradeCells());
			J.SetStringField(TEXT("constr_tip_ready"), Screen->TipFor(250, 300));
			J.SetNumberField(TEXT("constr_money_before"), GS ? GS->Money : -1);
			Screen->UpdateHover(350, 350);
			J.SetNumberField(TEXT("constr_hover_spell_help"), Screen->HoverHelp);
			Screen->UpdateHover(350, 250);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-constr.png"), true, false);
		break;
	}
	case 28:
		if (Screen.IsValid())
		{
			// Built (the hammer goes to the bag), then the new hammer piled to be
			// taken apart.
			const int32* Had = GS ? GS->Bag.Find(TEXT("hammer.bronze")) : nullptr;
			const int32 HammersBefore = Had ? *Had : 0;
			Screen->UpdateHover(-1.0f, -1.0f);
			// GitHub #131 case 4: a click on the previewed hammer builds it, as the accept button does (before: the
			// click cleared the material and nothing was made).
			const ei::hud::Rect Preview = ei::camp::constrPreviewRect();
			Screen->ClickAt(Preview.x + Preview.w * .5f, Preview.y + Preview.h * .5f, false);
			J.SetNumberField(TEXT("constr_ready_builds"), Screen->ReadyBuilds);
			const int32* Has = GS ? GS->Bag.Find(TEXT("hammer.bronze")) : nullptr;
			J.SetNumberField(TEXT("constr_money_after"), GS ? GS->Money : -1);
			if (bTestShopMaterials && GS)
			{
				J.SetNumberField(TEXT("constr_bag_bronze_after"), GS->Bag.FindRef(TEXT("material.bronze")));
				J.SetNumberField(TEXT("constr_shop_bronze_after"), GoodsWith(TEXT("material.bronze")));
			}
			J.SetNumberField(TEXT("constr_constructs"), Constructs);
			J.SetNumberField(TEXT("constr_hammers_made"), (Has ? *Has : 0) - HammersBefore);
			J.SetBoolField(TEXT("constr_pile_empty"), Screen->Constr.empty());
			// GitHub #324 item 4: the built hammer stays in the ready cell.
			J.SetStringField(TEXT("constr_ready_after_build"), UTF8_TO_TCHAR(Screen->Constr.ready.c_str()));
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			Click(TEXT("hammer.bronze"), true);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("deconstr_ready"), UTF8_TO_TCHAR(Screen->Constr.ready.c_str()));
			J.SetStringField(TEXT("deconstr_bp_shown"), UTF8_TO_TCHAR(Screen->ConstrShown.bp.c_str()));
			J.SetNumberField(TEXT("deconstr_materials_shown"), Screen->ConstrShown.mats);
			FString CellItem;
			int32 CellHelp = -1;
			J.SetStringField(TEXT("deconstr_preview_hit"), Screen->ConstrCellAt(
				Preview.x + Preview.w * .5f, Preview.y + Preview.h * .5f, CellItem, CellHelp));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("deconstr_deal_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("deconstr_deal_total"), D.total);
			J.SetBoolField(TEXT("deconstr_deal_can"), D.can);
			J.SetStringField(TEXT("deconstr_cells"), TradeCells());
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-deconstr.png"), true, false);
		break;
	case 29:
	{
		if (Screen.IsValid())
		{
			const int32 Before = GS ? GS->Money : -1;
			ClickSide("accept");
			const int32* Bp = GS ? GS->Bag.Find(TEXT("bp:hammer")) : nullptr;
			const int32* Bronze = GS ? GS->Bag.Find(TEXT("material.bronze")) : nullptr;
			J.SetNumberField(TEXT("deconstr_paid"), GS ? Before - GS->Money : -1);
			J.SetNumberField(TEXT("deconstr_done"), Deconstructs);
			J.SetNumberField(TEXT("deconstr_bag_bp"), Bp ? *Bp : 0);
			J.SetNumberField(TEXT("deconstr_bag_bronze"), Bronze ? *Bronze : 0);
			J.SetNumberField(TEXT("constr_refused"), ConstrRefused);
			// GitHub #324 item 4: the hammer's blueprint and material stay piled to build again; item 6: they stay
			// through another shop page and back.
			auto PileText = [this]() { const ei::camp::ConstrPile& P = Screen->Constr; return FString::Printf(TEXT("%s|%s|%s|%s"),
				UTF8_TO_TCHAR(P.ready.c_str()), UTF8_TO_TCHAR(P.bp.c_str()), UTF8_TO_TCHAR(P.mat.c_str()), UTF8_TO_TCHAR(P.spell.c_str())); };
			J.SetStringField(TEXT("deconstr_pile_after"), PileText());
			const int32 KeptBefore = Screen->PilesKept;
			ClickSide("itemtrade");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("constr_pile_on_trade"), PileText());
			ClickSide("itemconstr");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("constr_pile_back"), PileText());
			J.SetNumberField(TEXT("constr_piles_kept"), Screen->PilesKept - KeptBefore);
			J.SetBoolField(TEXT("constr_back_builds"), ei::camp::constrReadyBuilds(Screen->Constr));
			// GitHub #324 item 5: a trader's ready item (the goods' "All items") is piled, then bought and taken apart
			// in one accepted deal.
			if (GS)
			{
				const int32 Was = Screen->GoodsFilter[0];
				Screen->GoodsFilter[0] = ei::camp::ConstrGoodsFilter;
				Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
				FString Offer;
				int32 At = INDEX_NONE;
				for (int32 I = 0; I < Screen->ShownGoods.Num() && At == INDEX_NONE; ++I)
				{
					if (!Screen->ShownGoods[I].IsEmpty()) {At = I;Offer = Screen->ShownGoods[I];}
				}
				J.SetStringField(TEXT("goods_apart_item"), Offer);
				if (At != INDEX_NONE)
				{
					const ei::Database& GoodsDb = *UEIGameDataSubsystem::Get(this)->Game().db;
					const ei::shops::Coef Rates = ei::shops::coef(ShopId, ShopEdition());
					const std::string OfferId = TCHAR_TO_UTF8(*Offer);
					const int32 StockBefore = GoodsWith(Offer);
					const FString OfferBp = UTF8_TO_TCHAR(ei::shops::blueprintOf(GoodsDb, OfferId).c_str());
					const int32 BpBefore = GS->Bag.FindRef(OfferBp);
					Screen->GoodsScroll[0] = FMath::Max(0, At - ei::camp::BagCells + 1);
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
					Screen->ClickAt(100.0f + float(At - Screen->GoodsScroll[0]) * 100.0f, 50.0f);
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
					J.SetStringField(TEXT("goods_apart_pile"), PileText());
					J.SetBoolField(TEXT("goods_apart_from_shop"), Screen->Constr.readyFromShop);
					const ei::camp::TradeDeal Apart = Screen->Deal();
					J.SetBoolField(TEXT("goods_apart_can"), Apart.can);
					J.SetNumberField(TEXT("goods_apart_total"), Apart.total);
					J.SetNumberField(TEXT("goods_apart_expected"), ei::shops::buyPrice(GoodsDb, OfferId, Rates) + ei::shops::deconstructPrice(GoodsDb, OfferId, Rates));
					const int32 MoneyBefore = GS->Money;
					ClickSide("accept");
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
					J.SetNumberField(TEXT("goods_apart_paid"), MoneyBefore - GS->Money);
					J.SetNumberField(TEXT("goods_apart_stock_taken"), StockBefore - GoodsWith(Offer));
					J.SetNumberField(TEXT("goods_apart_bp_got"), GS->Bag.FindRef(OfferBp) - BpBefore);
					J.SetStringField(TEXT("goods_apart_pile_after"), PileText());
				}
				Screen->GoodsFilter[0] = Was;
				Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			}
			// The spell constructor: the trader's first keystone the party can
			// build with, then its first rune that fits, clicked in the goods row.
			ClickSide("spellconstr");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			TArray<FString> Sides;
			for (const std::string& S : Screen->Sides())
			{
				Sides.Add(UTF8_TO_TCHAR(S.c_str()));
			}
			J.SetStringField(TEXT("spell_mode"), Screen->Mode);
			J.SetStringField(TEXT("spell_mode_text"), Text(TEXT("mode_spellconstr")));
			J.SetStringField(TEXT("spell_sides"), FString::Join(Sides, TEXT(",")));
			J.SetNumberField(TEXT("spell_bag_filter"), Screen->Filter);
			J.SetNumberField(TEXT("spell_goods_filter"), Screen->GoodsFilter[1]);
			J.SetStringField(TEXT("spell_cells"), TradeCells());
			J.SetStringField(TEXT("spell_help_title"), Screen->ModeHelpTitle);
			J.SetStringField(TEXT("spell_tip_filter"), Screen->TipFor(10, 510));
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
			// Through the goods row's filters (the schools' keystones, then the
			// basic and special runes), each clicked.
			auto Pile = [this, Data](const TCHAR* Prefix, std::initializer_list<int32> Filters)
			{
				for (const int32 F : Filters)
				{
					const ei::hud::Rect R = ei::camp::filterRect(F);
					Screen->ClickAt(R.x + R.w * 0.5f, R.y + R.h * 0.5f);
					Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
					for (int32 At = 0; Data && Data->IsOpen() && At < Screen->ShownGoods.Num(); ++At)
					{
						const FString& It = Screen->ShownGoods[At];
						if (!It.StartsWith(Prefix) || !ei::camp::spellAccepts(*Data->Game().db, Screen->Spell, TCHAR_TO_UTF8(*It), Screen->SpellLimitsFor(It)))
						{
							continue;
						}
						Screen->GoodsScroll[1] = FMath::Max(0, At - ei::camp::BagCells + 1);
						Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
						Screen->ClickAt(100.0f + float(At - Screen->GoodsScroll[1]) * 100.0f, 50.0f);
						Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
						return It;
					}
				}
				return FString();
			};
			J.SetStringField(TEXT("spell_key"), Pile(TEXT("keystone:"), {0, 1, 2}));
			J.SetStringField(TEXT("spell_rune"), Pile(TEXT("rune:"), {3, 4}));
			J.SetNumberField(TEXT("spell_goods_filter_after"), Screen->GoodsFilter[1]);
			const ei::camp::SpellPile& S = Screen->Spell;
			FString Runes;
			for (size_t I = 0; I < S.runes.size(); ++I)
			{
				Runes += FString::Printf(TEXT(",%s/%s"), UTF8_TO_TCHAR(S.runes[I].c_str()), UTF8_TO_TCHAR(S.runeFrom[I].c_str()));
			}
			J.SetStringField(TEXT("spell_pile"), FString::Printf(TEXT("%s/%s%s"), UTF8_TO_TCHAR(S.item().c_str()), UTF8_TO_TCHAR(S.from.c_str()), *Runes));
			J.SetStringField(TEXT("spell_result"), Screen->ResultId);
			J.SetStringField(TEXT("spell_result_name"), UTF8_TO_TCHAR(Screen->ResultInfo.name.c_str()));
			const ei::spells::Limits L = Screen->SpellLimits();
			J.SetStringField(TEXT("spell_limits"), FString::Printf(TEXT("%d,%d"), L.know, L.stamina));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("spell_deal_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("spell_deal_total"), D.total);
			J.SetBoolField(TEXT("spell_deal_can"), D.can);
			J.SetBoolField(TEXT("spell_deal_cancel"), D.cancel);
			J.SetStringField(TEXT("spell_cells_piled"), TradeCells());
			J.SetStringField(TEXT("spell_tip_key"), Screen->TipFor(350, 300));
			J.SetNumberField(TEXT("spell_money_before"), GS ? GS->Money : -1);
			Screen->UpdateHover(300, 460);
			J.SetNumberField(TEXT("spell_hover_limit_help"), Screen->HoverHelp);
			Screen->UpdateHover(350, 300);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-spellconstr.png"), true, false);
		break;
	}
	case 30:
		if (Screen.IsValid())
		{
			// Built (the ready spell takes the pile's place); then the pile back
			// and the hero's first known spell piled to be taken apart.
			Screen->UpdateHover(-1.0f, -1.0f);
			ClickSide("accept");
			J.SetNumberField(TEXT("spell_money_after"), GS ? GS->Money : -1);
			J.SetNumberField(TEXT("spell_constructs"), SpellConstructs);
			J.SetStringField(TEXT("spell_pile_built"), FString::Printf(TEXT("%s/%s+%d"), UTF8_TO_TCHAR(Screen->Spell.item().c_str()),
				UTF8_TO_TCHAR(Screen->Spell.from.c_str()), int32(Screen->Spell.runes.size())));
			const int32* Built = GS ? GS->Bag.Find(UTF8_TO_TCHAR(Screen->Spell.item().c_str())) : nullptr;
			J.SetNumberField(TEXT("spell_bag_built"), Built ? *Built : 0);
			Screen->ClickAt(250, 300);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetBoolField(TEXT("spell_pile_back"), Screen->Spell.empty());
			const FString Known = U && U->Spells.Num() > 0 ? TEXT("spell:") + U->Spells[0] : FString();
			J.SetStringField(TEXT("spell_known"), Known);
			Click(Known, true);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetStringField(TEXT("spell_known_pile"), FString::Printf(TEXT("%s/%s"), UTF8_TO_TCHAR(Screen->Spell.item().c_str()), UTF8_TO_TCHAR(Screen->Spell.from.c_str())));
			const ei::camp::TradeDeal D = Screen->Deal();
			J.SetStringField(TEXT("spell_apart_label"), Text(UTF8_TO_TCHAR(D.label.c_str())));
			J.SetNumberField(TEXT("spell_apart_total"), D.total);
			J.SetBoolField(TEXT("spell_apart_can"), D.can);
			J.SetStringField(TEXT("spell_apart_cells"), TradeCells());
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-spellapart.png"), true, false);
		break;
	case 31:
	{
		if (Screen.IsValid())
		{
			const int32 Before = GS ? GS->Money : -1;
			ClickSide("accept");
			J.SetNumberField(TEXT("spell_apart_paid"), GS ? Before - GS->Money : -1);
			FString Runes;
			for (const std::string& R : Screen->Spell.runes)
			{
				Runes += TEXT(",") + FString(UTF8_TO_TCHAR(R.c_str()));
			}
			J.SetStringField(TEXT("spell_apart_pile"), UTF8_TO_TCHAR(Screen->Spell.item().c_str()) + Runes);
			J.SetStringField(TEXT("spell_hero_after"), U ? FString::Join(U->Spells, TEXT(",")) : FString());
			J.SetNumberField(TEXT("spell_constructs_after"), SpellConstructs);
			J.SetNumberField(TEXT("spell_refused"), SpellConstrRefused);
			J.SetStringField(TEXT("spell_info_models"), Screen->InfoModels[0] + TEXT("|") + Screen->InfoModels[1]);
			// The hovered cell's turn: the dressing's first top-row cell under
			// the pointer for half a second (5 x 0.1 s); it keeps turning into
			// the screenshot.
			ClickSide("weapons");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			Screen->PointAt(50, 50);
			Screen->UpdateHover(50, 50);
			for (int32 I = 0; I < 5; ++I)
			{
				Screen->TickScreen(FVector2D(1920, 1080), 0.1f);
			}
			const SEICampScreen::FSpin* S = Screen->Spins.Find(SEICampScreen::CellBase);
			J.SetStringField(TEXT("spin_item"), Screen->Top[0]);
			J.SetNumberField(TEXT("spin_angle"), S ? S->S.angle : -1.0f);
			J.SetNumberField(TEXT("spin_speed"), S ? S->S.speed : -1.0f);
			J.SetStringField(TEXT("spin_info_models"), Screen->InfoModels[0] + TEXT("|") + Screen->InfoModels[1]);
		}
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-spin.png"), true, false);
		break;
	}
	case 32:
	{
		if (Screen.IsValid())
		{
			// Unhovered it eases back and stops at its start.
			Screen->PointAt(-1e6f, -1e6f);
			Screen->UpdateHover(-1e6f, -1e6f);
			int32 Ticks = 0;
			for (const SEICampScreen::FSpin* S = Screen->Spins.Find(SEICampScreen::CellBase); S && S->S.speed > 0.0f && Ticks < 200;
				S = Screen->Spins.Find(SEICampScreen::CellBase))
			{
				Screen->TickScreen(FVector2D(1920, 1080), 0.05f);
				++Ticks;
			}
			const SEICampScreen::FSpin* S = Screen->Spins.Find(SEICampScreen::CellBase);
			J.SetNumberField(TEXT("spin_back_ticks"), Ticks);
			J.SetNumberField(TEXT("spin_angle_after"), S ? S->S.angle : -1.0f);
			J.SetNumberField(TEXT("spin_speed_after"), S ? S->S.speed : -1.0f);
			// Shift and held presses on the trade screen (_move's whole stack,
			// _transfer_hold, scroll_repeat): the bronze stack Shift-clicked
			// onto the sell pile and back, one copy then held 0.5 + 3 x 0.075 s;
			// the goods row's right arrow with Shift, then its left arrow held
			// 0.4 + 0.19 s.
			ClickSide("itemtrade");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			const FString Bronze = TEXT("material.bronze");
			auto Sold = [this, &Bronze]() { return Screen->SellPile.FilterByPredicate([&Bronze](const FString& X) { return X == Bronze; }).Num(); };
			J.SetNumberField(TEXT("stack_bag_left"), Screen->BagLeft(Bronze));
			Click(Bronze, true, true);
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetNumberField(TEXT("stack_sell_whole"), Sold());
			J.SetBoolField(TEXT("stack_hold_after_shift"), Screen->Hold.on);
			for (int32 I = 0; I < ei::camp::PileCells; ++I)
			{
				if (Screen->SellCells[I] == Bronze)
				{
					const ei::hud::Rect R = ei::camp::pileRect(true, I);
					Screen->ClickAt(R.x + R.w * 0.5f, R.y + R.h * 0.5f, true);
					break;
				}
			}
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetNumberField(TEXT("stack_sell_back"), Sold());
			Click(Bronze, true);
			J.SetNumberField(TEXT("stack_sell_one"), Sold());
			J.SetBoolField(TEXT("hold_started"), Screen->Hold.on);
			Screen->bSmokeHeld = true;
			Screen->TickScreen(FVector2D(1920, 1080), 0.5f);
			J.SetNumberField(TEXT("hold_sell_after_delay"), Sold());
			for (int32 I = 0; I < 3; ++I)
			{
				Screen->TickScreen(FVector2D(1920, 1080), 0.075f);
			}
			J.SetNumberField(TEXT("hold_sell"), Sold());
			J.SetNumberField(TEXT("hold_moves"), Screen->HoldMoves);
			Screen->bSmokeHeld = false;
			Screen->TickScreen(FVector2D(1920, 1080), 0.075f);
			J.SetBoolField(TEXT("hold_on_after_release"), Screen->Hold.on);
			J.SetNumberField(TEXT("hold_sell_after_release"), Sold());
			ClickSide("cancel");
			Screen->TickScreen(FVector2D(1920, 1080), 0.0f);
			J.SetNumberField(TEXT("stack_sell_after_cancel"), Sold());
			const int32 Last = FMath::Max(0, Screen->GoodsTotal - ei::camp::BagCells);
			Screen->ClickAt(754, 50, true);
			J.SetNumberField(TEXT("edge_goods_scroll"), Screen->GoodsScroll[0]);
			J.SetNumberField(TEXT("edge_goods_last"), Last);
			J.SetBoolField(TEXT("edge_repeat_on"), Screen->Repeat.active());
			Screen->ClickAt(46, 50);
			J.SetNumberField(TEXT("repeat_first"), Screen->GoodsScroll[0]);
			Screen->bSmokeHeld = true;
			Screen->TickScreen(FVector2D(1920, 1080), 0.4f);
			J.SetNumberField(TEXT("repeat_after_delay"), Screen->GoodsScroll[0]);
			Screen->TickScreen(FVector2D(1920, 1080), 0.19f);
			J.SetNumberField(TEXT("repeat_after_second"), Screen->GoodsScroll[0]);
			Screen->bSmokeHeld = false;
			Screen->TickScreen(FVector2D(1920, 1080), 0.19f);
			J.SetNumberField(TEXT("repeat_after_release"), Screen->GoodsScroll[0]);
			J.SetBoolField(TEXT("repeat_on_after_release"), Screen->Repeat.active());
			Screen->ClickAt(46, 50, true);
			J.SetNumberField(TEXT("edge_goods_start"), Screen->GoodsScroll[0]);
			J.SetNumberField(TEXT("edge_scrolls"), Screen->EdgeScrolls);
			// GitHub #193: the goods row's right arrow held 0.3 s at 60 frames a second slides the row (a fraction of
			// a cell drawn with the next item coming in), then settles two cells along.
			Screen->GlideFrames = 0;
			Screen->GlideMaxFrac = 0.0f;
			Screen->ClickAt(754, 50);
			J.SetNumberField(TEXT("glide_after_press"), Screen->GoodsScroll[0]);
			Screen->bSmokeHeld = true;
			FString Incoming;
			for (int32 I = 0; I < 18; ++I)
			{
				Screen->TickScreen(FVector2D(1920, 1080), 1.0f / 60.0f);
				Incoming = Screen->GoodsNext.IsEmpty() ? Incoming : Screen->GoodsNext;
			}
			// -EIPlayCampGlideShot: the goods row stood half a cell along (cells 1.5 to 8.5), the screen's ticks held so
			// the frame paints it as it stands mid-slide.
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayCampGlideShot")))
			{
				Screen->bSmokeHeld = false;
				Screen->GoodsScroll[0] = 1;
				Screen->GoodsGlide[0].jump(1);
				Screen->GoodsGlide[0].pos = 1.5f;
				FVector2D Size(1920, 1080);
				if (GEngine && GEngine->GameViewport)
				{
					GEngine->GameViewport->GetViewportSize(Size);
				}
				Screen->TickScreen(Size, 0.0f);
				Screen->SmokeMinimisedFrames = 100000;
				J.SetNumberField(TEXT("glide_shot_frac"), Screen->GoodsFrac);
				FScreenshotRequest::RequestScreenshot(Base + TEXT("-glide.png"), true, false);
				break;
			}
			Screen->bSmokeHeld = false;
			for (int32 I = 0; I < 90; ++I)
			{
				Screen->TickScreen(FVector2D(1920, 1080), 1.0f / 60.0f);
			}
			J.SetNumberField(TEXT("glide_frames"), Screen->GlideFrames);
			J.SetNumberField(TEXT("glide_max_frac"), Screen->GlideMaxFrac);
			J.SetStringField(TEXT("glide_incoming"), Incoming);
			J.SetNumberField(TEXT("glide_end"), Screen->GoodsScroll[0]);
			J.SetNumberField(TEXT("glide_end_frac"), Screen->GoodsFrac);
			J.SetNumberField(TEXT("glide_goods_total"), Screen->GoodsTotal);
		}
		Close();
		J.SetNumberField(TEXT("trade_shop_after_close"), ShopId);
		J.SetBoolField(TEXT("camp_open_after"), IsOpen());
		J.SetBoolField(TEXT("camp_hud_restored"), Hud && Hud->bShowHUD);
		J.SetNumberField(TEXT("camp_opens"), Opens);
		J.SetNumberField(TEXT("camp_equips"), Equips);
		J.SetNumberField(TEXT("camp_unequips"), Unequips);
		J.SetNumberField(TEXT("camp_refusals"), Refusals);
		J.SetStringField(TEXT("camp_sounds"), FString::Join(PressSounds, TEXT(",")));
		J.SetNumberField(TEXT("camp_clicks"), Screen.IsValid() ? Screen->Clicks : -1);
		if (const AEIPortraits* Stage = AEIPortraits::Find(World))
		{
			J.SetBoolField(TEXT("camp_doll_released"), Stage->DollKey.IsEmpty());
		}
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-camp.json")), FFileHelper::EEncodingOptions::ForceUnicode);
		break;
	}
	default:
		break;
	}
	++Smoke.Step;
}
