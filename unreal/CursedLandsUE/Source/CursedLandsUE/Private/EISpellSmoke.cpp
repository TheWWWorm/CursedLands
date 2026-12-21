// -EIPlaySpells: the spell column and a cast by the first party hero with
// spells (-EIPlaySpellGive=<spell> puts that spell first and lets the hero
// use it). At 30 % the hero is selected and its first usable spell picked
// with the mouse over its cell; a -spells.png follows at 35 %; at 40 % (once
// no script blocks the hero) the spell is cast at once: an offensive one at
// the nearest hostile unit the party sees, another on the wounded hero (the
// play smoke's party move is left out; -EIPlaySpellHold keeps the target in
// place). -EIPlayElectricalCue frames the victim and takes a second shot while
// its attached electrical sparks are visible, with the delivery bolt hidden.
// The log records the cast order, its plan, the stamina paid and what
// the spell did. -EIPlaySightProbe then places the unit nearest the target in
// front of it at 6, 3 and 1.2 m and records whether it sees the target there;
// a target with a life sense (detect_life) is asked instead whether it senses
// that unit 2, 5 and 10 m behind it and sees it 12, 8 and 4 m in front.
// -EIPlayBelt=<item> (spaces as +) puts the item first on the hero's belt and,
// at 40 %, uses it instead of a spell: at once with -EIPlayBeltNow (BeltStrip
// with Ctrl), else picked and cast at the target (the hero, or the nearest
// hostile unit for an offensive spell).
// -EIPlayEnchant=<spell> and -EIPlayEnchantArmor=<spell>[/<spell>...] put
// those spells (with the "it" rune) on the first hero's weapon in hand and
// worn pieces in order, as an enchanter would, before the fight smoke's
// order ("<item>|<spell>", spaces as +, replaces the piece); the fields
// record the casts and the charges spent. -EIPlayEnchantBag=<item> (spaces
// as +, its charge spent with "@0~<spent>") goes into the bag to recharge.
// -EIPlayWound=<hp> takes that health from the hero at the start.
// -EIPlayArmor=<item>[/<item>...] (spaces as +) dresses the first hero in
// those pieces instead of its own (the armour formula's runs).
// -EIPlayPerks=<code>[,<code>...] trains those perks on the first hero (its
// stats rebuilt); the log keeps its night sight and sight factor before and after.
// -EIPlayShopRecord=<id> makes that trader's record as an opened one (not
// flagged to restock) for -EIPlayScript's QuestComplete; the field
// shop_records lists each record's id and restock flag.
// -EIPlayHandWeapon=<item> (spaces as +) replaces the first hero's weapon in
// hand before the fight smoke's order, its stats and figure rebuilt (a bow
// for the aimed shots).
// -EIPlayNearCaster puts the hero 8 m from the nearest hostile unit with AI
// spell options at 25 % (before -EIPlayFight's order at 30 %), once that
// point is on the navmesh.
// -EIPlayAiHeal gives the nearest hostile unit with AI spell options the
// Healing spell at 20 % and takes half its health (its calm tick heals it).
#include "EIPlayGameMode.h"
#include "EIGridNav.h"
#include "EIObjectActivity.h"
#include "EIOptions.h"

#include "EIFormats_spells.h"
#include "EIFormats_shops.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EIHUD.h"
#include "EICameraPawn.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIPortraits.h"
#include "EIPlayGameState.h"
#include "EISpells.h"
#include "EIScriptSubsystem.h"
#include "EICampaignSubsystem.h"
#include "EITraps.h"
#include "EIAudioSubsystem.h"
#include "EIFigureComponent.h"
#include "EIParticles.h"
#include "EILightning.h"
#include "Components/CapsuleComponent.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Dom/JsonObject.h"
#include "InputAction.h"
#include "InputMappingContext.h"
#include "Navigation/PathFollowingComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "Engine/DamageEvents.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "EITornadoes.h"
#include "UnrealClient.h"

namespace
{
// The item with `Spell` in place of any spell it had (no charge spent yet);
// "<item>|<spell>" (spaces as +) replaces the item itself.
FString Enchanted(const FString& Item, const FString& Spell)
{
	if (Spell.Contains(TEXT("|")))
	{
		return Spell.Replace(TEXT("+"), TEXT(" "));
	}
	FString Base = Item;
	int32 Bar = INDEX_NONE;
	if (Base.FindChar(TEXT('|'), Bar))
	{
		Base.LeftInline(Bar);
	}
	return Base + TEXT("|") + Spell;
}
}

void AEIPlayGameMode::MeleeGapSmoke(AEIUnit* Target)
{
	if (Target && !Party.IsEmpty() && FParse::Param(FCommandLine::Get(), TEXT("EIPlayMeleeGap")))
	{
		// A stationary live enemy just beyond attack reach but inside the
		// old navigation acceptance radius. The ordinary attack order follows.
		const AEIUnit* Hero = Party[0];
		if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
		{
			const FVector Spot = Hero->GetActorLocation() + Hero->GetActorForwardVector() * (AI->Reach(Target) + 5.0f);
			const float GroundZ = Map->HeightAtEI(Spot.X / 100.0f, -Spot.Y / 100.0f) * 100.0f + Target->GetSimpleCollisionHalfHeight();
			Target->SetActorLocation(FVector(Spot.X, Spot.Y, GroundZ), false, nullptr, ETeleportType::TeleportPhysics);
			Target->GetCharacterMovement()->DisableMovement();
		}
	}
}

void AEIPlayGameMode::SpellSmokeTick()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySpells"));
	static const bool bElectricalCue = FParse::Param(FCommandLine::Get(), TEXT("EIPlayElectricalCue"));
	static bool bEnchanted = false;
	static const bool bNearCaster = FParse::Param(FCommandLine::Get(), TEXT("EIPlayNearCaster"));
	static bool bNearDone = false;
	static const bool bAiHeal = FParse::Param(FCommandLine::Get(), TEXT("EIPlayAiHeal"));
	static bool bAiHealDone = false;
	if (bAiHeal && !bAiHealDone && !Party.IsEmpty() && Party[0] && Elapsed >= PlaySeconds * 0.2f && Map)
	{
		bAiHealDone = true;
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Units)
		{
			AEIUnitAI* AI = U && !U->bPlayerUnit && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (AI && AI->HasAiSpells() && Map->Relation(U->Side, 0) == 2
				&& (!Best || FVector::Dist2D(U->GetActorLocation(), Party[0]->GetActorLocation()) < FVector::Dist2D(Best->GetActorLocation(), Party[0]->GetActorLocation())))
			{
				Best = U;
			}
		}
		if (AEIUnitAI* AI = Best ? Cast<AEIUnitAI>(Best->GetController()) : nullptr)
		{
			Best->Stats.ProtoSpells.Add(TEXT("healing"));
			AI->ResetAiOptions();
			// Half its health off its body (no hit: it stays calm).
			if (!Best->Body.empty)
			{
				ei::play::bodyDamage(Best->Body, Best->HP * 0.5f);
				Best->HP = ei::play::bodyHp(Best->Body);
			}
			else
			{
				Best->HP *= 0.5f;
			}
			SpellSmokeLog.Emplace(TEXT("ai_heal_unit"), Best->DisplayName);
			SpellSmokeLog.Emplace(TEXT("ai_heal_hp_before"), FString::SanitizeFloat(Best->HP));
			AiHealUnit = Best;
		}
	}
	if (bNearCaster && !bNearDone && !Party.IsEmpty() && Party[0] && Elapsed >= PlaySeconds * 0.25f && Map)
	{
		bNearDone = true;
		AEIUnit* Hero = Party[0];
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Units)
		{
			AEIUnitAI* AI = U && !U->bPlayerUnit && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (AI && AI->HasAiSpells() && Map->Relation(U->Side, 0) == 2
				&& (!Best || FVector::Dist2D(U->GetActorLocation(), Hero->GetActorLocation()) < FVector::Dist2D(Best->GetActorLocation(), Hero->GetActorLocation())))
			{
				Best = U;
			}
		}
		if (Best)
		{
			FVector Dir = Hero->GetActorLocation() - Best->GetActorLocation();
			Dir.Z = 0.0;
			Dir = Dir.GetSafeNormal(UE_SMALL_NUMBER, FVector::ForwardVector);
			FVector At = Best->GetActorLocation() + Dir * 800.0;
			const UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
			FNavLocation Loc;
			if (!Nav || !Nav->ProjectPointToNavigation(At, Loc, FVector(300.0f, 300.0f, 2000.0f)))
			{
				bNearDone = Elapsed >= PlaySeconds * 0.5f;  // the navmesh may still be building: again next frame
				return;
			}
			At = Loc.Location + FVector(0.0, 0.0, Hero->GetSimpleCollisionHalfHeight());
			for (AEIUnit* P : Party)
			{
				if (P && P != Hero)
				{
					P->SetActorLocation(At + (P->GetActorLocation() - Hero->GetActorLocation()).GetClampedToMaxSize(300.0), false, nullptr, ETeleportType::TeleportPhysics);
				}
			}
			Hero->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
			Hero->SetActorRotation((-Dir).Rotation());
			SpellSmokeLog.Emplace(TEXT("ai_near_caster"), Best->DisplayName);
		}
	}
	if (!bEnchanted && !Party.IsEmpty() && Party[0] && !LoadedSave)
	{
		bEnchanted = true;
		FString Weapon, Armor;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayEnchant="), Weapon, false);
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayEnchantArmor="), Armor, false);
		AEIUnit* Hero = Party[0];
		int32 ShopRecord = 0;
		if (AEIPlayGameState* State = GetGameState<AEIPlayGameState>(); State && FParse::Value(FCommandLine::Get(), TEXT("EIPlayShopRecord="), ShopRecord))
		{
			FEIShopRecord R;
			R.bRestock = false;
			State->Shops.Add(ShopRecord, R);
		}
		FString PerkList;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayPerks="), PerkList, false) && Hero->HasTraining())
		{
			TArray<FString> Codes;
			PerkList.ToLower().ParseIntoArray(Codes, TEXT(","));
			SpellSmokeLog.Emplace(TEXT("perks_night_before"), FString::Printf(TEXT("%.2f factor %.4f"), Hero->NightSight(), Hero->SightFactor()));
			for (const FString& C : Codes)
			{
				Hero->TrainedPerks.AddUnique(C);
			}
			Hero->RefreshEquipment();
			SpellSmokeLog.Emplace(TEXT("perks_trained"), FString::Join(Hero->TrainedPerks, TEXT(",")));
			SpellSmokeLog.Emplace(TEXT("perks_night_after"), FString::Printf(TEXT("%.2f factor %.4f"), Hero->NightSight(), Hero->SightFactor()));
		}
		FString Dress;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayArmor="), Dress, false) && !Dress.IsEmpty())
		{
			TArray<FString> Pieces;
			Dress.Replace(TEXT("+"), TEXT(" ")).ParseIntoArray(Pieces, TEXT("/"));
			Hero->Armors = Pieces;
			Hero->ArmorWear.Init(0.0f, Pieces.Num());
			Hero->RefreshEquipment();
			SpellSmokeLog.Emplace(TEXT("hero_armor"), FString::Join(Hero->Armors, TEXT(",")));
		}
		FString Hand;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayHandWeapon="), Hand, false) && !Hand.IsEmpty() && !Hero->Weapons.IsEmpty())
		{
			Hero->Weapons[0] = Hand.Replace(TEXT("+"), TEXT(" "));
			Hero->WeaponSlots = Hero->WeaponCells();
			Hero->RefreshEquipment();
			SpellSmokeLog.Emplace(TEXT("hand_weapon"), FString::Printf(TEXT("%s ranged=%d"), *Hero->Weapons[0], Hero->Stats.bRanged ? 1 : 0));
		}
		if (!Weapon.IsEmpty() && !Hero->Weapons.IsEmpty())
		{
			Hero->Weapons[0] = Enchanted(Hero->Weapons[0], Weapon);
			Hero->WeaponSlots = Hero->WeaponCells();
			SpellSmokeLog.Emplace(TEXT("charged_weapon_before"), Hero->Weapons[0]);
		}
		TArray<FString> Spells;
		Armor.ParseIntoArray(Spells, TEXT("/"));
		for (int32 I = 0; I < Spells.Num() && I < Hero->Armors.Num(); ++I)
		{
			Hero->Armors[I] = Enchanted(Hero->Armors[I], Spells[I]);
		}
		if (!Spells.IsEmpty())
		{
			SpellSmokeLog.Emplace(TEXT("charged_armor_before"), FString::Join(Hero->Armors, TEXT(",")));
		}
		FString BagItem;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayEnchantBag="), BagItem, false);
		AEIPlayGameState* GS = GetGameState<AEIPlayGameState>();
		if (!BagItem.IsEmpty() && GS)
		{
			BagItem = BagItem.Replace(TEXT("+"), TEXT(" "));
			GS->Bag.FindOrAdd(BagItem) += 1;
			SpellSmokeLog.Emplace(TEXT("charged_bag_before"), BagItem);
		}
		float Wound = 0.0f;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayWound="), Wound) && Wound > 0.0f)
		{
			Hero->HP = FMath::Max(1.0f, Hero->HP - Wound);
			SpellSmokeLog.Emplace(TEXT("charged_wounded_to"), FString::SanitizeFloat(Hero->HP));
		}
		if (!Weapon.IsEmpty() || !Spells.IsEmpty() || !BagItem.IsEmpty())
		{
			SpellSmokeHero = Hero;
		}
	}
	if (bOn && bElectricalCue && SpellSmokeStep >= 3 && !bSpellSmokeCastShot)
	{
		const AEIUnit* Target = SpellSmokeTarget.Get();
		const AEIParticles* CueParticles = AEIParticles::Find(this);
		if (Target && CueParticles)
		{
			const int32 Count = CueParticles->AttachedVisibleParticles(0x2043, Target->GetCapsuleComponent());
			// Nine sparks are born first. Wait for the central one-tick flash as well.
			if (Count == 10)
			{
				int32 HiddenActors = 0;
				for (TActorIterator<AEILightning> It(GetWorld()); It; ++It)
				{
					It->SetActorHiddenInGame(true);
					++HiddenActors;
				}
				SpellSmokeLog.Emplace(TEXT("electrical_cue_particles"), FString::FromInt(Count));
				SpellSmokeLog.Emplace(TEXT("electrical_cue_bolt_actors_hidden"), FString::FromInt(HiddenActors));
				SpellSmokeLog.Emplace(TEXT("electrical_cue_hits_at_capture"), FString::FromInt(Target->ElectricalHits));
				SpellSmokeLog.Emplace(TEXT("electrical_cue_hp_at_capture"), FString::SanitizeFloat(Target->HP));
				const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-body-cue.png");
				FScreenshotRequest::RequestScreenshot(Shot, false, false);
				bSpellSmokeCastShot = true;
			}
		}
	}
	if (bOn && !bElectricalCue && SpellSmokeStep >= 3 && !bSpellSmokeCastShot)
	{
		// A -cast.png of the visuals 0.5 s after the spell applies.
		const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
		if (Spells && Spells->Applied > 0)
		{
			bSpellSmokeCastShot = true;
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-cast.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { FScreenshotRequest::RequestScreenshot(Shot, false, false); }, 0.5f, false);
			// -EIPlayLightAB: the same view with the spell lights hidden 0.5 s later
			// (-cast-nolight.png), then shown again.
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayLightAB")))
			{
				TWeakObjectPtr<UEISpellSubsystem> Weak = UEISpellSubsystem::Get(this);
				const FString Off = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-cast-nolight.png");
				FTimerHandle Hide, ShotOff, Show;
				GetWorldTimerManager().SetTimer(Hide, [Weak] { if (Weak.IsValid()) Weak->ShowSpellLights(false); }, 0.6f, false);
				GetWorldTimerManager().SetTimer(ShotOff, [Off] { FScreenshotRequest::RequestScreenshot(Off, false, false); }, 1.1f, false);
				GetWorldTimerManager().SetTimer(Show, [Weak] { if (Weak.IsValid()) Weak->ShowSpellLights(true); }, 1.3f, false);
			}
		}
	}
	static const bool bProbe = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySightProbe"));
	if (bOn && bProbe && SpellSmokeStep >= 3 && !bSpellSmokeSightProbed)
	{
		const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
		if (Spells && Spells->BuffsApplied > 0)
		{
			bSpellSmokeSightProbed = true;
			SpellSmokeSightProbe();
		}
	}
	if (!bOn || SpellSmokeStep >= 3)
	{
		return;
	}
	const float Steps[3] = {0.3f, 0.35f, 0.4f};
	if (Elapsed < PlaySeconds * Steps[SpellSmokeStep])
	{
		return;
	}
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!PC || !Hud || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	AEIUnit* Hero = SpellSmokeHero.Get();
	if (SpellSmokeStep == 2 && Hero && Hero->bScriptBlocked)
	{
		++SpellSmokeBlockedFrames;  // the cast waits while a script blocks the hero
		return;
	}
	if (SpellSmokeStep == 0 && LoadedSave)
	{
		// -EIPlaySave's loaded world: the restored effects and belt are read, nothing is cast.
		SpellSmokeStep = 3;
		return;
	}
	if (SpellSmokeStep == 0)
	{
		FString Give;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlaySpellGive="), Give);
		for (AEIUnit* U : Party)
		{
			if (U && U->IsAlive() && U->HasTraining() && (!U->Spells.IsEmpty() || !Give.IsEmpty()))
			{
				Hero = U;
				break;
			}
		}
		SpellSmokeHero = Hero;
		bOrdered = true;  // not the plain play smoke's party move at 40 %
		if (!Hero)
		{
			SpellSmokeStep = 3;
			return;
		}
		FString Belt;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayBelt="), Belt))
		{
			Belt = Belt.Replace(TEXT("+"), TEXT(" ")).ToLower();
			Hero->QuickItems.Insert(Belt, 0);
			SpellSmokeLog.Emplace(TEXT("belt_quick_before"), FString::Join(Hero->QuickItems, TEXT(",")));
		}
		if (!Give.IsEmpty())
		{
			// The fixture: the spell first, the schools' skills and the stamina it needs
			// (+ for a space: "lightning+{e2;t2}").
			Give = Give.Replace(TEXT("+"), TEXT(" ")).ToLower();
			Hero->Spells.Remove(Give);
			Hero->Spells.Insert(Give, 0);
			const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*Give));
			for (int32& Level : Hero->Skills)
			{
				Level = FMath::Max(Level, int32(P.complex) + 1);
			}
			Hero->Stats.MaxMana = FMath::Max(Hero->Stats.MaxMana, float(P.mana) * 2.0f);
			Hero->Mana = Hero->Stats.MaxMana;
		}
		PC->SelectOnly(Hero);
		TArray<FString> Usable;
		for (int32 I = 0; I < FMath::Min(Hero->Spells.Num(), 8); ++I)
		{
			const bool bUsable = Hero->CanUseSpell(Hero->Spells[I]);
			Usable.Add(bUsable ? TEXT("1") : TEXT("0"));
			SpellSmokeSlot = SpellSmokeSlot < 0 && bUsable ? I : SpellSmokeSlot;
		}
		SpellSmokeLog.Emplace(TEXT("spells_hero"), Hero->DisplayName);
		SpellSmokeLog.Emplace(TEXT("spells_list"), FString::Join(Hero->Spells, TEXT(",")));
		SpellSmokeLog.Emplace(TEXT("spells_usable"), FString::Join(Usable, TEXT(",")));
		SpellSmokeLog.Emplace(TEXT("spells_slot"), FString::FromInt(SpellSmokeSlot));
		if (SpellSmokeSlot < 0)
		{
			SpellSmokeStep = 3;
			return;
		}
		PC->UseSpell(SpellSmokeSlot, false);
		SpellSmokeLog.Emplace(TEXT("spells_picked"), PC->PendingSpell);
		int32 W = 0, H = 0;
		PC->GetViewportSize(W, H);
		const ei::hud::Rect R = ei::hud::spellCell(SpellSmokeSlot, FMath::Min(Hero->Spells.Num(), 8), float(W), float(H));
		PC->PlaceCursor(FMath::RoundToInt(R.x + R.w * 0.5f), FMath::RoundToInt(R.y + R.h * 0.5f));
	}
	else if (SpellSmokeStep == 1)
	{
		const bool bShortcutCheck = FParse::Param(FCommandLine::Get(), TEXT("EIPlayShortcutTipCheck"));
		FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-spells.png"), bShortcutCheck, false);
	}
	else if (Hero && Hero->IsAlive())
	{
		SpellSmokeLog.Emplace(TEXT("spells_tiles"), FString::FromInt(Hud->SpellTiles));
		SpellSmokeLog.Emplace(TEXT("spells_glows"), FString::FromInt(Hud->SpellGlows));
		SpellSmokeLog.Emplace(TEXT("spells_dimmed"), FString::FromInt(Hud->SpellDimmed));
		SpellSmokeLog.Emplace(TEXT("spells_runes"), FString::FromInt(Hud->SpellRunes));
		SpellSmokeLog.Emplace(TEXT("spells_tip"), Hud->SpellTip.Replace(TEXT("\n"), TEXT(" | ")));
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayShortcutTipCheck")))
		{
			const UInputMappingContext* Mapping = PC->MappingContext();
			SpellSmokeLog.Emplace(TEXT("shortcut_tip_mapping"), Mapping ? Mapping->GetName() : FString());
			SpellSmokeLog.Emplace(TEXT("shortcut_tip_profile"), EIOptions::Path());
			SpellSmokeLog.Emplace(TEXT("shortcut_tip_layout"), AEIPlayerController::ClassicKeyLayout() ? TEXT("classic") : TEXT("wasd"));
			SpellSmokeLog.Emplace(TEXT("shortcut_tip_direct"), PC->HasDirectView() ? TEXT("1") : TEXT("0"));
			SpellSmokeLog.Emplace(TEXT("shortcut_tip_badge"), Hud->SpellShortcutLabels.IsEmpty() ? FString() : Hud->SpellShortcutLabels[0]);
			const auto RecordBinding = [&](const FName Action, const TCHAR* Prefix)
			{
				TArray<FString> Keys, Labels;
				if (Mapping)
				{
					for (const FEnhancedActionKeyMapping& Row : Mapping->GetMappings())
					{
						if (Row.Action && Row.Action->GetFName() == Action)
						{
							Keys.Add(Row.Key.GetFName().ToString());
							Labels.Add(Row.Key.GetDisplayName(false).ToString());
						}
					}
				}
				SpellSmokeLog.Emplace(FString(Prefix) + TEXT("_keys"), FString::Join(Keys, TEXT(",")));
				SpellSmokeLog.Emplace(FString(Prefix) + TEXT("_labels"), FString::Join(Labels, TEXT(",")));
			};
			RecordBinding(FName(TEXT("IA_Spell1")), TEXT("shortcut_tip_spell1"));
			RecordBinding(FName(TEXT("IA_Item1")), TEXT("shortcut_tip_item1"));
		}
		FString Belt;
		const bool bBelt = FParse::Value(FCommandLine::Get(), TEXT("EIPlayBelt="), Belt) && !Hero->QuickItems.IsEmpty();
		const FString Spell = bBelt ? FString(UTF8_TO_TCHAR(ei::shops::beltSpell(*Data->Game().db, TCHAR_TO_UTF8(*Hero->QuickItems[0])).c_str()))
			: Hero->Spells[SpellSmokeSlot];
		const bool bOffensive = ei::spells::offensive(*Data->Game().db, TCHAR_TO_UTF8(*Spell));
		// -EIPlaySpellSelf: the hero picks the spell and clicks itself (an offensive one too).
		const bool bSelf = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySpellSelf"));
		AEIUnit* Target = bOffensive && !bSelf ? PC->NearestEnemy(Hero) : Hero;
		if (Hero)
		{
			SpellSmokeLog.Emplace(TEXT("spells_hero_armor_wear_before"), FString::JoinBy(Hero->ArmorWear, TEXT(","), [](float W) { return FString::Printf(TEXT("%.4f"), W); }));
			SpellSmokeLog.Emplace(TEXT("spells_hero_weapon_wear_before"), FString::JoinBy(Hero->WeaponWear, TEXT(","), [](float W) { return FString::Printf(TEXT("%.4f"), W); }));
		}
		if (Target == Hero)
		{
			// A wound for the healing to restore (the remake's --shot-cast wounds a hero target).
			Hero->TakeDamage(10.0f, FDamageEvent(), nullptr, nullptr);
		}
		SpellSmokeTarget = Target;
		if (bElectricalCue && Target)
		{
			Hud->bShowHUD = false;
			if (AEICameraPawn* Camera = Cast<AEICameraPawn>(PC->GetPawn()))
			{
				Camera->Follow(nullptr);
				Camera->Focus(Target->FeetLocation());
				Camera->SetDistance(450.0f);
			}
			SpellSmokeLog.Emplace(TEXT("electrical_cue_hits_before"), FString::FromInt(Target->ElectricalHits));
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-body-before.png");
			FScreenshotRequest::RequestScreenshot(Shot, false, false);
		}
		if (Target && Target != Hero && FParse::Param(FCommandLine::Get(), TEXT("EIPlaySpellHold")))
		{
			// -EIPlaySpellHold: the target stays where it is (as in the remake's
			// --shot-cast, which applies at once), so a delayed area lands on it.
			Target->GetCharacterMovement()->DisableMovement();
			SpellSmokeLog.Emplace(TEXT("spells_target_held"), TEXT("1"));
		}
		SpellSmokeHeroFrom = Hero->GetActorLocation();
		SpellSmokeLog.Emplace(TEXT("spells_offensive"), bOffensive ? TEXT("1") : TEXT("0"));
		SpellSmokeLog.Emplace(TEXT("spells_target"), Target ? Target->DisplayName : FString());
		SpellSmokeLog.Emplace(TEXT("spells_target_hp_before"), Target ? FString::SanitizeFloat(Target->HP) : FString());
		SpellSmokeLog.Emplace(TEXT("spells_target_actions_before"), Target ? FString::SanitizeFloat(Target->Actions()) : FString());
		SpellSmokeLog.Emplace(TEXT("spells_target_max_hp_before"), Target ? FString::SanitizeFloat(Target->Stats.MaxHP) : FString());
		SpellSmokeLog.Emplace(TEXT("spells_target_dist_m"), Target ? FString::SanitizeFloat(FVector::Dist2D(Target->GetActorLocation(), Hero->GetActorLocation()) / 100.0f) : FString());
		SpellSmokeLog.Emplace(TEXT("spells_mana_before"), FString::SanitizeFloat(Hero->Mana));
		if (Target)
		{
			const FVector C = Target->FigureComplexion();
			SpellSmokeLog.Emplace(TEXT("spells_target_complexion_before"), FString::Printf(TEXT("%.4f,%.4f,%.4f"), C.X, C.Y, C.Z));
			SpellSmokeLog.Emplace(TEXT("spells_target_height_k_before"), FString::SanitizeFloat(Target->Figure->HeightK()));
		}
		// The unit nearest the target and the radius it notices the target within.
		AEIUnit* Observer = nullptr;
		for (TActorIterator<AEIUnit> It(GetWorld()); It && Target; ++It)
		{
			if (*It != Target && *It != Hero && It->IsAlive() && (!Observer
				|| FVector::DistSquared(It->GetActorLocation(), Target->GetActorLocation()) < FVector::DistSquared(Observer->GetActorLocation(), Target->GetActorLocation())))
			{
				Observer = *It;
			}
		}
		SpellSmokeObserver = Observer;
		if (const AEIUnitAI* OAI = Observer ? Cast<AEIUnitAI>(Observer->GetController()) : nullptr)
		{
			SpellSmokeLog.Emplace(TEXT("spells_notice_observer"), Observer->DisplayName);
			SpellSmokeLog.Emplace(TEXT("spells_notice_radius_before_m"), FString::SanitizeFloat(OAI->NoticeRadius(Target, false) / 100.0f));
			SpellSmokeLog.Emplace(TEXT("spells_notice_peripheral_m"), FString::SanitizeFloat(Observer->Stats.Peripheral / 100.0f));
			SpellSmokeLog.Emplace(TEXT("spells_target_sight_detect_before"), FString::SanitizeFloat(Target->SightDetect()));
		}
		SpellSmokeLog.Emplace(TEXT("spells_obeys"), AEIPlayerController::Obeys(Hero, "cast") ? TEXT("1") : TEXT("0"));
		PC->PendingSpell.Reset();
		if (bBelt)
		{
			SpellSmokeLog.Emplace(TEXT("belt_spell"), Spell);
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayBeltNow")))
			{
				PC->FieldBeltUse(0, true);
			}
			else
			{
				PC->FieldBeltUse(0, false);
				SpellSmokeLog.Emplace(TEXT("belt_picked"), PC->PendingBelt);
				PC->CastOn(Target, nullptr);
			}
			SpellSmokeLog.Emplace(TEXT("belt_quick_at_order"), FString::Join(Hero->QuickItems, TEXT(",")));
		}
		else if (bSelf)
		{
			PC->UseSpell(SpellSmokeSlot, false);
			PC->CastOn(Hero, nullptr);
		}
		else
		{
			PC->UseSpell(SpellSmokeSlot, true);
		}
		SpellSmokeLog.Emplace(TEXT("spells_casts_issued"), FString::FromInt(PC->SpellCasts));
	}
	++SpellSmokeStep;
}

void AEIPlayGameMode::SpellSmokeSightProbe()
{
	AEIUnit* Target = SpellSmokeTarget.Get();
	AEIUnit* Observer = SpellSmokeObserver.Get();
	if (!Target || !Observer)
	{
		return;
	}
	Observer->GetCharacterMovement()->DisableMovement();
	const FVector From = Target->GetActorLocation();
	const FVector Ahead = Target->GetActorForwardVector().GetSafeNormal2D();
	TArray<FString> Seen;
	if (Target->LifeSense() > 0.0f)
	{
		// Life sense: the observer behind the target (then in front: the target's
		// own sight with its darkness factor), the target asked.
		SpellSmokeLog.Emplace(TEXT("spells_life_sense"), FString::SanitizeFloat(Target->LifeSense()));
		TArray<FString> Blocks;
		for (const float M : {-2.0f, -5.0f, -10.0f, 12.0f, 8.0f, 4.0f})
		{
			Observer->SetActorLocation(From + Ahead * (M * 100.0f) + FVector(0.0, 0.0, Observer->GetActorLocation().Z - From.Z), false, nullptr,
				ETeleportType::TeleportPhysics);
			FVector Eyes;
			FRotator Dir;
			Target->GetActorEyesViewPoint(Eyes, Dir);
			FCanBeSeenFromContext Ctx;
			Ctx.ObserverLocation = Eyes;
			Ctx.IgnoreActor = Target;
			FVector At;
			int32 LoS = 0, Async = 0;
			float Strength = 0.0f;
			const bool bSensed = Observer->CanBeSeenFrom(Ctx, At, LoS, Async, Strength) == UAISense_Sight::EVisibilityResult::Visible;
			Seen.Add(FString::Printf(TEXT("%.1f:%d"), M, bSensed ? 1 : 0));
			if (M > 0.0f)
			{
				// What lies on the line from the eyes to the unit's middle (any static object).
				FHitResult Hit;
				FCollisionQueryParams Params(SCENE_QUERY_STAT(EIProbe), true, Target);
				Params.AddIgnoredActor(Observer);
				const bool bHit = GetWorld()->LineTraceSingleByObjectType(Hit, Eyes, Observer->GetActorLocation(),
					FCollisionObjectQueryParams(ECC_WorldStatic), Params);
				Blocks.Add(FString::Printf(TEXT("%.0f:%s"), M, bHit && Hit.GetComponent() ? *FString::Printf(TEXT("%s/%s@%.1f"),
					*GetNameSafe(Hit.GetActor()), *Hit.GetComponent()->GetName(), Hit.Distance / 100.0f) : TEXT("-")));
			}
		}
		SpellSmokeLog.Emplace(TEXT("spells_life_probe"), FString::Join(Seen, TEXT(" ")));
		SpellSmokeLog.Emplace(TEXT("spells_life_probe_static"), FString::Join(Blocks, TEXT(" ")));
		// Where (EI metres) and which way (EI radians) the target looked.
		SpellSmokeLog.Emplace(TEXT("spells_probe_from"), FString::Printf(TEXT("%.2f,%.2f facing %.3f"), From.X / 100.0, -From.Y / 100.0,
			FMath::Atan2(-Ahead.Y, Ahead.X)));
		return;
	}
	for (const float M : {6.0f, 3.0f, 1.2f})
	{
		// The observer M metres in front of the target, facing it.
		Observer->SetActorLocation(From + Ahead * (M * 100.0f) + FVector(0.0, 0.0, Observer->GetActorLocation().Z - From.Z), false, nullptr,
			ETeleportType::TeleportPhysics);
		Observer->SetActorRotation((-Ahead).Rotation());
		FVector Eyes;
		FRotator Dir;
		Observer->GetActorEyesViewPoint(Eyes, Dir);
		FCanBeSeenFromContext Ctx;
		Ctx.ObserverLocation = Eyes;
		Ctx.IgnoreActor = Observer;
		FVector At;
		int32 LoS = 0, Async = 0;
		float Strength = 0.0f;
		const bool bSeen = Target->CanBeSeenFrom(Ctx, At, LoS, Async, Strength) == UAISense_Sight::EVisibilityResult::Visible;
		Seen.Add(FString::Printf(TEXT("%.1f:%d"), M, bSeen ? 1 : 0));
	}
	SpellSmokeLog.Emplace(TEXT("spells_sight_probe"), FString::Join(Seen, TEXT(" ")));
}

void AEIPlayGameMode::SpellSmokeFields(FJsonObject& J) const
{
	if (!Party.IsEmpty() && Party[0] && Party[0]->Figure)
	{
		J.SetNumberField(TEXT("hero_model_facing_dot"), FVector::DotProduct(Party[0]->GetActorForwardVector(), Party[0]->Figure->GetRightVector()));
	}
	// The AI's spell options (EIUnitAIChoose.cpp): units with them, their casts.
	int32 AiUnits = 0, Casts = 0, Calm = 0, Fear = 0, Switches = 0, Ignores = 0, WeaponSwitches = 0, WeaponIgnores = 0;
	TArray<FString> AiLog, AiKinds;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController());
		if (!AI || It->bPlayerUnit)
		{
			continue;
		}
		if (!AI->HasAiSpells())
		{
			// The weapon-only units' scored choice: target changes and refused targets.
			WeaponSwitches += AI->AiTargetSwitches;
			WeaponIgnores += AI->AiIgnores;
			continue;
		}
		++AiUnits;
		// Each kind once: its spells as listed.
		const FString Kind = It->DisplayName + TEXT(" [") + FString::Join(It->Stats.ProtoSpells, TEXT(",")) + TEXT("]");
		AiKinds.AddUnique(Kind);
		Casts += AI->AiCasts;
		Calm += AI->AiCalmCasts;
		Fear += AI->AiFearCasts;
		Switches += AI->AiTargetSwitches;
		Ignores += AI->AiIgnores;
		if (!AI->AiCastLog.IsEmpty())
		{
			AiLog.Add(It->DisplayName + TEXT(": ") + AI->AiCastLog);
		}
	}
	J.SetNumberField(TEXT("ai_weapon_switches"), WeaponSwitches);
	J.SetNumberField(TEXT("ai_weapon_ignores"), WeaponIgnores);
	if (AiUnits > 0)
	{
		J.SetNumberField(TEXT("ai_spell_units"), AiUnits);
		J.SetNumberField(TEXT("ai_casts"), Casts);
		J.SetNumberField(TEXT("ai_calm_casts"), Calm);
		J.SetNumberField(TEXT("ai_fear_casts"), Fear);
		J.SetNumberField(TEXT("ai_target_switches"), Switches);
		J.SetNumberField(TEXT("ai_ignores"), Ignores);
		J.SetStringField(TEXT("ai_cast_log"), FString::Join(AiLog, TEXT(" | ")));
		J.SetStringField(TEXT("ai_spell_kinds"), FString::Join(AiKinds, TEXT(" | ")));
	}
	if (SpellSmokeLog.IsEmpty())
	{
		return;
	}
	for (const TPair<FString, FString>& F : SpellSmokeLog)
	{
		J.SetStringField(F.Key, F.Value);
	}
	J.SetNumberField(TEXT("spells_blocked_frames"), SpellSmokeBlockedFrames);
	if (const AEIUnit* H = AiHealUnit.Get())
	{
		J.SetNumberField(TEXT("ai_heal_hp_after"), H->HP);
		J.SetNumberField(TEXT("ai_heal_max_hp"), H->Stats.MaxHP);
	}
	if (const AEIUnit* Hero = SpellSmokeHero.Get())
	{
		J.SetNumberField(TEXT("charged_weapon_casts"), Hero->WeaponSpellCasts);
		J.SetNumberField(TEXT("charged_armor_casts"), Hero->ArmorSpellCasts);
		J.SetStringField(TEXT("charged_weapon_after"), Hero->Weapons.IsEmpty() ? FString() : Hero->Weapons[0]);
		J.SetStringField(TEXT("charged_armor_after"), FString::Join(Hero->Armors, TEXT(",")));
		J.SetNumberField(TEXT("charged_hero_health"), Hero->HP);
		J.SetNumberField(TEXT("charged_hero_max_health"), Hero->Stats.MaxHP);
		J.SetNumberField(TEXT("charged_constant_casts"), Hero->ConstantSpellCasts);
		if (const UEISpellSubsystem* Sys = UEISpellSubsystem::Get(this))
		{
			J.SetNumberField(TEXT("charged_village_refused"), Sys->VillageRefused);
			J.SetNumberField(TEXT("charged_auto_heals_silent"), Sys->AutoHealsSilent);
			J.SetNumberField(TEXT("charged_effect_warnings"), Sys->EffectWarnings);
		}
		if (const AEIPlayGameState* GS = GetGameState<AEIPlayGameState>())
		{
			TArray<FString> Charged;
			for (const TPair<FString, int32>& B : GS->Bag)
			{
				if (B.Key.Contains(TEXT("|")))
				{
					Charged.Add(FString::Printf(TEXT("%s x%d"), *B.Key, B.Value));
				}
			}
			J.SetStringField(TEXT("charged_bag_after"), FString::Join(Charged, TEXT(",")));
			J.SetNumberField(TEXT("charged_bag_recharges"), GS->BagRecharges);
		}
		J.SetNumberField(TEXT("spells_mana_after"), Hero->Mana);
		J.SetStringField(TEXT("belt_quick_after"), FString::Join(Hero->QuickItems, TEXT(",")));
		J.SetNumberField(TEXT("belt_quick_uses"), Hero->QuickUses);
		J.SetStringField(TEXT("belt_last_spell"), Hero->LastQuickSpell);
		if (const AEIPlayerController* PCB = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			J.SetNumberField(TEXT("belt_uses"), PCB->BeltUses);
			J.SetNumberField(TEXT("belt_picks"), PCB->BeltPicks);
			J.SetNumberField(TEXT("belt_casts"), PCB->BeltCasts);
			J.SetNumberField(TEXT("belt_refusals"), PCB->BeltRefusals);
		}
		if (UEIGameDataSubsystem* BeltData = UEIGameDataSubsystem::Get(this); BeltData && BeltData->IsOpen() && BeltData->Game().db
			&& !Hero->QuickItems.IsEmpty())
		{
			J.SetNumberField(TEXT("belt_first_charge"), ei::shops::charge(*BeltData->Game().db, TCHAR_TO_UTF8(*Hero->QuickItems[0])));
		}
		J.SetNumberField(TEXT("spells_cast_holds"), Hero->CastHolds);
		J.SetNumberField(TEXT("spells_cast_holds_done"), Hero->CastHoldsDone);
		if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
		{
			J.SetNumberField(TEXT("spells_cast_orders"), AI->CastOrders);
			J.SetNumberField(TEXT("spells_cast_ticks"), AI->CastTicks);
			J.SetNumberField(TEXT("spells_script_stops"), AI->ScriptStops);
			J.SetNumberField(TEXT("spells_ai_ticks"), AI->AiTicks);
			J.SetNumberField(TEXT("spells_casts_started"), AI->CastsStarted);
			J.SetNumberField(TEXT("spells_cast_posture"), AI->LastCastPose);
			J.SetStringField(TEXT("spells_cast_clip"), AI->LastCastClip);
			J.SetNumberField(TEXT("spells_cast_waits"), AI->CastWaits);
			J.SetNumberField(TEXT("spells_cast_lost"), AI->CastsLost);
			J.SetNumberField(TEXT("spells_cast_no_path"), AI->CastNoPath);
			J.SetNumberField(TEXT("spells_cast_fire"), AI->LastCastFire);
			J.SetNumberField(TEXT("spells_cast_hold"), AI->LastCastHold);
			J.SetNumberField(TEXT("spells_cast_c"), AI->LastCastC);
			J.SetNumberField(TEXT("spells_cast_cost"), AI->LastCastCost);
			J.SetNumberField(TEXT("spells_cast_mana_left"), AI->LastCastManaLeft);
			J.SetStringField(TEXT("spells_ai_state"), AI->StateName());
			J.SetNumberField(TEXT("spells_cast_phase"), AI->CastPhaseNow());
			J.SetBoolField(TEXT("spells_in_action"), Hero->InAction());
			J.SetNumberField(TEXT("spells_move_status"), int32(AI->GetMoveStatus()));
			if (const UPathFollowingComponent* PF = AI->GetPathFollowingComponent())
			{
				const FNavPathSharedPtr Path = PF->GetPath();
				J.SetNumberField(TEXT("spells_path_points"), Path.IsValid() ? Path->GetPathPoints().Num() : -1);
				J.SetBoolField(TEXT("spells_path_partial"), Path.IsValid() && Path->IsPartial());
				J.SetBoolField(TEXT("spells_path_valid"), Path.IsValid() && Path->IsValid());
				J.SetBoolField(TEXT("spells_path_repath"), Path.IsValid() && Path->IsWaitingForRepath());
				J.SetNumberField(TEXT("spells_path_segment"), int32(PF->GetCurrentPathIndex()));
				J.SetNumberField(TEXT("spells_path_status_now"), int32(PF->GetStatus()));
				J.SetNumberField(TEXT("spells_path_goal_m"), FVector::Dist2D(PF->GetCurrentTargetLocation(), Hero->GetActorLocation()) / 100.0f);
			}
			if (const UCharacterMovementComponent* M = Hero->GetCharacterMovement())
			{
				J.SetNumberField(TEXT("spells_move_mode"), int32(M->MovementMode.GetValue()));
				J.SetNumberField(TEXT("spells_max_walk"), M->MaxWalkSpeed);
				J.SetNumberField(TEXT("spells_accel"), M->GetCurrentAcceleration().Size());
				J.SetBoolField(TEXT("spells_move_active"), M->IsActive() && M->IsComponentTickEnabled());
				J.SetNumberField(TEXT("spells_hero_z"), Hero->GetActorLocation().Z);
			}
		}
		if (const AEIUnit* Target = SpellSmokeTarget.Get())
		{
			J.SetNumberField(TEXT("spells_hero_moved_m"), FVector::Dist2D(SpellSmokeHeroFrom, Hero->GetActorLocation()) / 100.0f);
			J.SetNumberField(TEXT("spells_hero_speed"), Hero->GetVelocity().Size2D());
			J.SetNumberField(TEXT("spells_end_dist_m"), FVector::Dist2D(Target->GetActorLocation(), Hero->GetActorLocation()) / 100.0f);
		}
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (Data && Data->IsOpen() && Data->Game().db && SpellSmokeSlot >= 0 && SpellSmokeSlot < Hero->Spells.Num())
		{
			const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*Hero->Spells[SpellSmokeSlot]));
			J.SetNumberField(TEXT("spells_range_m"), P.range);
			J.SetNumberField(TEXT("spells_radius_m"), P.radius);
			J.SetNumberField(TEXT("spells_filter"), double(P.filter));
		}
	}
	if (const AEIUnit* Target = SpellSmokeTarget.Get())
	{
		J.SetNumberField(TEXT("spells_target_hp_after"), Target->HP);
		J.SetBoolField(TEXT("spells_target_alive"), Target->IsAlive());
		TArray<FString> Effects;
		for (const auto& [Name, B] : Target->Buffs)
		{
			Effects.Add(FString::Printf(TEXT("%s:%d"), UTF8_TO_TCHAR(Name.c_str()), B.ticks));
		}
		J.SetStringField(TEXT("spells_target_buffs"), FString::Join(Effects, TEXT(" ")));
		J.SetNumberField(TEXT("spells_target_actions"), Target->Actions());
		J.SetNumberField(TEXT("spells_target_max_hp"), Target->Stats.MaxHP);
		J.SetNumberField(TEXT("spells_target_damage_mul"), Target->BuffDamageMul());
		J.SetNumberField(TEXT("spells_target_sight_cm"), Target->SightCm());
		J.SetBoolField(TEXT("spells_target_cannot_cast"), Target->CannotCast());
		J.SetNumberField(TEXT("spells_target_sight_detect"), Target->SightDetect());
		J.SetStringField(TEXT("spells_target_complexion"), FString::Printf(TEXT("%.4f,%.4f,%.4f"),
			Target->ShownComplexion.X, Target->ShownComplexion.Y, Target->ShownComplexion.Z));
		J.SetNumberField(TEXT("spells_target_height_k"), Target->Figure->HeightK());
		J.SetNumberField(TEXT("spells_target_figure_rebuilds"), Target->FigureRebuilds);
		J.SetStringField(TEXT("spells_target_clip"), Target->Figure->CurrentClip());
		J.SetBoolField(TEXT("spells_target_invisible"), Target->IsInvisible());
		// unit_model.gd set_invisible: the parts on the screen-door material.
		J.SetNumberField(TEXT("spells_target_stealth"), Target->Figure->GetStealth());
		J.SetNumberField(TEXT("spells_target_stealth_parts"), Target->Figure->StealthParts());
		J.SetNumberField(TEXT("spells_target_parts"), Target->Figure->PartCount());
		// Fear's area-spell danger: the target in the wall's or fog's cells, its
		// danger thinks and walks away, and how far it ended from the spell.
		if (const UEISpellSubsystem* Dz = UEISpellSubsystem::Get(this); Dz && Dz->DangersAdded > 0)
		{
			J.SetNumberField(TEXT("spells_dangers_added"), Dz->DangersAdded);
			J.SetBoolField(TEXT("spells_target_in_danger_end"), Dz->DangerAt(Target->GetActorLocation()));
			J.SetNumberField(TEXT("spells_target_from_lasting_m"), FVector::Dist2D(Target->GetActorLocation(), Dz->LastLastingPoint) / 100.0f);
			if (const AEIUnitAI* TAI = Cast<AEIUnitAI>(Target->GetController()))
			{
				J.SetNumberField(TEXT("spells_target_fear_dangers"), TAI->FearDangers);
				J.SetNumberField(TEXT("spells_target_fear_danger_walks"), TAI->FearDangerWalks);
				J.SetNumberField(TEXT("spells_target_fears_entered"), TAI->FearsEntered);
				J.SetNumberField(TEXT("spells_target_fear_walks"), TAI->FearWalks);
			}
		}
		if (const AEIUnit* Observer = SpellSmokeObserver.Get())
		{
			if (const AEIUnitAI* OAI = Cast<AEIUnitAI>(Observer->GetController()))
			{
				J.SetNumberField(TEXT("spells_notice_radius_m"), OAI->NoticeRadius(Target, false) / 100.0f);
			}
		}
		J.SetNumberField(TEXT("sight_hidden_by_detect"), AEIUnit::HiddenByDetect);
		J.SetNumberField(TEXT("sight_peripheral"), AEIUnit::PeripheralSights);
		J.SetNumberField(TEXT("sight_life"), AEIUnit::LifeSights);
		J.SetNumberField(TEXT("spells_target_sight_factor"), Target->SightFactor());
		if (const AEIUnit* Observer = SpellSmokeObserver.Get())
		{
			J.SetNumberField(TEXT("spells_observer_sight_factor"), Observer->SightFactor());
		}
		if (const AEIUnitAI* TAI = Cast<AEIUnitAI>(Target->GetController()))
		{
			J.SetNumberField(TEXT("spells_target_cast_refusals"), TAI->CastRefusals);
		}
	}
	if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("spells_applied"), Spells->Applied);
		J.SetNumberField(TEXT("spells_heals"), Spells->Heals);
		J.SetNumberField(TEXT("spells_hits"), Spells->Hits);
		J.SetNumberField(TEXT("spells_blank_hits"), Spells->BlankHits);
		J.SetNumberField(TEXT("spells_missiles"), Spells->MissilesLaunched);
		J.SetNumberField(TEXT("spells_missile_hits"), Spells->MissileHits);
		J.SetNumberField(TEXT("spells_unported"), Spells->Unported);
		J.SetNumberField(TEXT("spells_areas_landed"), Spells->AreasLanded);
		J.SetNumberField(TEXT("spells_area_struck"), Spells->AreaStruck);
		J.SetNumberField(TEXT("spells_area_ticks"), Spells->LastAreaTicks);
		J.SetNumberField(TEXT("spells_lasting_started"), Spells->LastingStarted);
		J.SetNumberField(TEXT("spells_lasting_strikes"), Spells->LastingStrikes);
		J.SetNumberField(TEXT("spells_lasting_owner_only"), Spells->LastingOwnerOnly);
		J.SetNumberField(TEXT("spells_lasting_struck"), Spells->LastingStruck);
		J.SetNumberField(TEXT("spells_lasting_ended"), Spells->LastingEnded);
		J.SetNumberField(TEXT("spells_lasting_live"), Spells->LastingLive());
		J.SetNumberField(TEXT("spells_fx_spawns"), Spells->FxSpawns);
		J.SetNumberField(TEXT("spells_fx_bolts"), Spells->FxBolts);
		J.SetNumberField(TEXT("spells_fx_unported"), Spells->FxUnported);
		J.SetNumberField(TEXT("spells_fx_flights"), Spells->FxFlights);
		J.SetNumberField(TEXT("spells_lights_flight"), Spells->LightsFlight);
		J.SetNumberField(TEXT("spells_lights_hit"), Spells->LightsHit);
		J.SetNumberField(TEXT("spells_lights_stationary"), Spells->LightsStationary);
		J.SetNumberField(TEXT("spells_lights_restored"), Spells->LightsRestored);
		J.SetNumberField(TEXT("spells_lights_peak"), Spells->LightsPeak);
		J.SetNumberField(TEXT("spells_lights_live"), Spells->LightsLive());
		J.SetStringField(TEXT("spells_light_last"), Spells->LastLight);
		J.SetStringField(TEXT("spells_light_log"), FString::Join(Spells->LightLog, TEXT(" | ")));
		J.SetNumberField(TEXT("spells_fx_flights_landed"), Spells->FxFlightsLanded);
		J.SetNumberField(TEXT("spells_fx_flight_ticks"), Spells->FxLastFlightTicks);
		J.SetNumberField(TEXT("spells_fx_cast_starts"), Spells->FxCastStarts);
		J.SetNumberField(TEXT("spells_buffs_applied"), Spells->BuffsApplied);
		J.SetNumberField(TEXT("spells_buffs_ended"), Spells->BuffsEnded);
		J.SetNumberField(TEXT("spells_effect_warnings"), Spells->EffectWarnings);
		J.SetStringField(TEXT("spells_last_buff"), Spells->LastBuff);
		J.SetStringField(TEXT("spells_last_buff_ended"), Spells->LastBuffEnded);
		J.SetStringField(TEXT("spells_last_buff_state"), Spells->LastBuffState);
		J.SetNumberField(TEXT("spells_sound_starts"), Spells->SoundStarts);
		J.SetNumberField(TEXT("spells_sounds_found"), Spells->SoundsFound);
		J.SetNumberField(TEXT("spells_sound_loops"), Spells->SoundLoops);
		J.SetNumberField(TEXT("spells_sound_ends"), Spells->SoundEnds);
		J.SetNumberField(TEXT("spells_sound_ticks"), Spells->LastSoundTicks);
		J.SetStringField(TEXT("spells_sound_log"), FString::Join(Spells->SoundLog, TEXT(" ")));
		if (const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this))
		{
			J.SetNumberField(TEXT("spells_sound_loops_found"), Audio->SpellLoopsStarted);
		}
		TArray<FString> Losses;
		for (const float L : Spells->HpLosses)
		{
			Losses.Add(FString::Printf(TEXT("%.4f"), L));
		}
		J.SetStringField(TEXT("spells_hp_losses"), FString::Join(Losses, TEXT(" ")));
		J.SetNumberField(TEXT("spells_dropped"), Spells->Dropped);
		J.SetStringField(TEXT("spells_last"), Spells->LastSpell);
		J.SetNumberField(TEXT("spells_last_power"), Spells->LastPower);
		J.SetNumberField(TEXT("spells_last_damage"), Spells->LastDamage);
		J.SetNumberField(TEXT("spells_last_healed"), Spells->LastHealed);
		J.SetNumberField(TEXT("spells_multi_casts"), Spells->MultiCasts);
		J.SetNumberField(TEXT("spells_armour_wear"), Spells->SpellArmourWear);
		J.SetNumberField(TEXT("spells_weapon_wear"), Spells->SpellWeaponWear);
		if (const AEIUnit* WearHero = SpellSmokeHero.Get())
		{
			J.SetStringField(TEXT("spells_hero_armors"), FString::Join(WearHero->Armors, TEXT(",")));
			J.SetStringField(TEXT("spells_hero_armor_wear"), FString::JoinBy(WearHero->ArmorWear, TEXT(","), [](float W) { return FString::Printf(TEXT("%.4f"), W); }));
			J.SetStringField(TEXT("spells_hero_weapons"), FString::Join(WearHero->Weapons, TEXT(",")));
			J.SetStringField(TEXT("spells_hero_weapon_wear"), FString::JoinBy(WearHero->WeaponWear, TEXT(","), [](float W) { return FString::Printf(TEXT("%.4f"), W); }));
		}
		J.SetNumberField(TEXT("spells_multi_applied"), Spells->MultiApplied);
		J.SetNumberField(TEXT("spells_multi_refused"), Spells->MultiRefused);
		J.SetStringField(TEXT("spells_multi_targets"), FString::Join(Spells->MultiTargets, TEXT(",")));
	}
}

bool AEIPlayGameMode::SaveSmokeDue() const
{
	static const bool bOnSpell = FParse::Param(FCommandLine::Get(), TEXT("EIPlaySaveOnSpell"));
	const UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this);
	const bool bRunning = SpellSystem && SpellSystem->RunningCount() > SpellSystem->PendingCount();
	return Elapsed >= PlaySeconds * 0.75f || (bOnSpell && bRunning && Elapsed >= PlaySeconds * 0.4f);
}

void AEIPlayGameMode::SaveEffectFields(FJsonObject& J) const
{
	// Spells.save_lasting's records and what the load made of them.
	TArray<FString> Running;
	for (const FEISavedSpell& S : LoadedSave->RunningSpells)
	{
		Running.Add(FString::Printf(TEXT("%d:%s:%d:%d:%d:%d:%.3f:%d:%d"), S.Kind, *S.Spell, S.Counter, S.Left, S.bHit ? 1 : 0, S.Ticks, S.Seconds, S.Caster, S.Target));
	}
	J.SetStringField(TEXT("save_running_spells"), FString::Join(Running, TEXT(",")));
	if (const UEISpellSubsystem* Running2 = UEISpellSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("restored_lastings"), Running2->RestoredLastings);
		J.SetNumberField(TEXT("restored_dangers"), Running2->RestoredDangers);
		J.SetNumberField(TEXT("restored_areas"), Running2->RestoredAreas);
		J.SetNumberField(TEXT("restored_missiles"), Running2->RestoredMissiles);
		J.SetNumberField(TEXT("restored_casts"), Running2->RestoredCasts);
		J.SetNumberField(TEXT("restored_running_fx"), Running2->RunningFxReplayed);
		J.SetNumberField(TEXT("restored_spell_lights"), Running2->LightsRestored);
		J.SetStringField(TEXT("restored_spell_light_log"), FString::Join(Running2->LightLog, TEXT(" | ")));
		J.SetNumberField(TEXT("restored_lasting_strikes"), Running2->LastingStrikes);
		J.SetNumberField(TEXT("restored_lasting_struck"), Running2->LastingStruck);
		J.SetNumberField(TEXT("restored_lasting_ended"), Running2->LastingEnded);
		J.SetNumberField(TEXT("restored_areas_landed"), Running2->AreasLanded);
		J.SetNumberField(TEXT("restored_area_struck"), Running2->AreaStruck);
		J.SetNumberField(TEXT("restored_missile_hits"), Running2->MissileHits);
		J.SetNumberField(TEXT("restored_flights_landed"), Running2->FxFlightsLanded);
		J.SetNumberField(TEXT("restored_sound_loops"), Running2->SoundLoops);
		J.SetNumberField(TEXT("restored_sound_ends"), Running2->SoundEnds);
		J.SetNumberField(TEXT("restored_sound_starts"), Running2->SoundStarts);
	}
	// body_state's magic and the hero's belt: the first party record with
	// effects (else a charged wand, else the first) against its unit now.
	int32 Hi = 0;
	for (int32 I = LoadedSave->Party.Num() - 1; I >= 0; --I)
	{
		Hi = LoadedSave->Party[I].QuickItems.ContainsByPredicate([](const FString& Q) { return Q.Contains(TEXT("~")); }) ? I : Hi;
	}
	for (int32 I = LoadedSave->Party.Num() - 1; I >= 0; --I)
	{
		Hi = LoadedSave->Party[I].Effects.IsEmpty() ? Hi : I;
	}
	if (LoadedSave->Party.IsValidIndex(Hi) && Party.IsValidIndex(Hi) && Party[Hi])
	{
		const FEISavedUnit& H = LoadedSave->Party[Hi];
		const AEIUnit* U = Party[Hi];
		TArray<FString> Saved, Now;
		for (const FEISavedEffect& E : H.Effects)
		{
			Saved.Add(FString::Printf(TEXT("%s:%d:%s:%.3f"), *E.Name, E.Ticks, *E.Code, E.K));
		}
		for (const std::pair<const std::string, ei::spells::Buff>& B : U->Buffs)
		{
			const FString Name = UTF8_TO_TCHAR(B.first.c_str());
			const TPair<FString, float>* Shown = U->BuffShown.Find(Name);
			Now.Add(FString::Printf(TEXT("%s:%d:%s:%.3f"), *Name, B.second.ticks, Shown ? *Shown->Key : TEXT(""), Shown ? Shown->Value : -1.0f));
		}
		J.SetNumberField(TEXT("save_effect_hero"), Hi);
		J.SetStringField(TEXT("save_hero_effects"), FString::Join(Saved, TEXT(",")));
		J.SetStringField(TEXT("restored_hero_effects"), FString::Join(Now, TEXT(",")));
		J.SetBoolField(TEXT("save_hero_items"), H.bItems);
		J.SetStringField(TEXT("save_hero_quick"), FString::Join(H.QuickItems, TEXT(",")));
		J.SetStringField(TEXT("restored_hero_quick"), FString::Join(U->QuickItems, TEXT(",")));
		J.SetStringField(TEXT("restored_hero_quest"), FString::Join(U->QuestItems, TEXT(",")));
		J.SetNumberField(TEXT("save_hero_max_hp"), H.MaxHP);
		J.SetNumberField(TEXT("restored_hero_max_hp"), U->Stats.MaxHP);
		J.SetNumberField(TEXT("restored_hero_buff_hp"), U->BuffHpApplied);
		J.SetNumberField(TEXT("restored_hero_damage_mul"), U->BuffDamageMul());
		J.SetNumberField(TEXT("restored_hero_hp"), U->HP);
	}
	if (const UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("restored_buff_units"), SpellSystem->BuffsRestored);
		J.SetNumberField(TEXT("restored_buff_fx"), SpellSystem->BuffFxReplayed);
		J.SetNumberField(TEXT("restored_buffs_ended"), SpellSystem->BuffsEnded);
	}
	if (const AEIParticles* Fx = AEIParticles::Find(this))
	{
		J.SetNumberField(TEXT("restored_fx_prewarm_updates"), Fx->PrewarmUpdates);
	}
}

void AEIPlayGameMode::CorpseQueueSmoke()
{
	AEIUnit* W = CorpseWatcher.Get();
	if (!W || !FParse::Param(FCommandLine::Get(), TEXT("EIPlayCorpses2")))
	{
		return;
	}
	if (!bCorpseSecondTried)
	{
		bCorpseSecondTried = true;
		const AEIUnitAI* WAI = Cast<AEIUnitAI>(W->GetController());
		for (AEIUnit* V : Units)
		{
			if (WAI && V && V != W && V != CorpseFirst.Get() && V->IsAlive() && !V->bPlayerUnit && W->RelationToSide(V->Side) == 0 && WAI->Sees(V))
			{
				CorpseSecond = V;
				V->TakeDamage(1e6f, FDamageEvent(), nullptr, nullptr);
				break;
			}
		}
	}
	const AEIUnit* Bodies[2] = {CorpseFirst.Get(), CorpseSecond.Get()};
	for (int32 I = 0; I < 2; ++I)
	{
		if (Bodies[I])
		{
			const float D = FVector::Dist2D(W->GetActorLocation(), Bodies[I]->GetActorLocation());
			CorpseNearest[I] = CorpseNearest[I] < 0.0f ? D : FMath::Min(CorpseNearest[I], D);
		}
	}
}

void AEIPlayGameMode::TrapSmoke()
{
	int64 Nid = 0;
	const UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this);
	if (const AEIUnit* B = TrapBait.Get())
	{
		if (B->HP < TrapBaitHp - 0.001f && TrapBaitLosses.Num() < 12)
		{
			TrapBaitLosses.Add(FString::Printf(TEXT("%.2f:%.4f"), Elapsed, TrapBaitHp - B->HP));
		}
		TrapBaitHp = B->HP;
	}
	float BaitAt = 0.0f;
	FParse::Value(FCommandLine::Get(), TEXT("EIPlayTrapBaitAt="), BaitAt);
	if (bTrapBaited || !Traps || Elapsed < BaitAt || !FParse::Value(FCommandLine::Get(), TEXT("EIPlayTrapBait="), Nid))
	{
		return;
	}
	bTrapBaited = true;
	const ei::traps::Trap* T = Traps->Find(Nid);
	const AEIMapActor* Ground = AEIMapActor::Find(this);
	if (!T || T->areas.empty() || !Ground)
	{
		return;
	}
	TArray<AEIUnit*> Order(Party);
	Order.Append(Units);
	for (AEIUnit* U : Order)
	{
		if (U && U->IsAlive() && U->Side >= 0 && U->Side < 32 && (T->mask & (1u << U->Side)))
		{
			ei::Vec3 A = T->areas[0];
			FString Pos;
			if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayTrapBaitPos="), Pos, false) && Pos.Contains(TEXT(",")))
			{
				A.x = FCString::Atof(*Pos.Left(Pos.Find(TEXT(","))));
				A.y = FCString::Atof(*Pos.Mid(Pos.Find(TEXT(",")) + 1));
			}
			U->SetActorLocation(FVector(A.x * 100.0, -A.y * 100.0, Ground->HeightAtEI(A.x, A.y) * 100.0 + U->GetSimpleCollisionHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
			TrapBaitUnit = U->DisplayName;
			TrapBait = U;
			TrapBaitHp = U->HP;
			// The bait stays put: no default party walk (the remake probe orders none).
			bOrdered = true;
			// CastFrom's trace from the trap to the bait's eye: what blocks it, and the crown ray.
			const FVector From(T->pos.x * 100.0, -T->pos.y * 100.0, (T->pos.z + Ground->HeightAtEI(T->pos.x, T->pos.y)) * 100.0);
			FHitResult Hit;
			FCollisionQueryParams Q(SCENE_QUERY_STAT(EITrapBaitRay), false);
			Q.AddIgnoredActor(U);
			Ground->IgnoreSightPass(Q);
			const bool bBlocked = GetWorld()->LineTraceSingleByChannel(Hit, From, U->GetPawnViewLocation(), ECC_WorldStatic, Q);
			TrapBaitRay = FString::Printf(TEXT("blocked=%d hit=%s at=%.2f crowns=%.4f from_z=%.2f eye=%.2f"), bBlocked ? 1 : 0,
				bBlocked && Hit.GetComponent() ? *Hit.GetComponent()->GetName() : TEXT("-"), bBlocked ? Hit.Distance / 100.0f : -1.0f,
				Ground->SightRay(From, U->GetPawnViewLocation()), From.Z / 100.0, U->GetPawnViewLocation().Z / 100.0);
			return;
		}
	}
}

void AEIPlayGameMode::RevengeSmoke()
{
	FString Ids;
	const bool bIds = FParse::Value(FCommandLine::Get(), TEXT("EIPlayRevenge="), Ids, false) && Ids.Contains(TEXT(","));
	if ((!bIds && !FParse::Param(FCommandLine::Get(), TEXT("EIPlayRevenge"))) || RevengeMovedAt >= 0.0f || Elapsed < PlaySeconds * 0.3f)
	{
		return;
	}
	if (RevengeOrderedAt < 0.0f)
	{
		// -EIPlayRevenge=<attacker id>,<target id> (.mob ids), the target then
		// standing 5 m in front of the attacker; else the nearest pair within the
		// attacker's notice radius that it sees.
		const int64 IdA = bIds ? FCString::Atoi64(*Ids.Left(Ids.Find(TEXT(",")))) : -1;
		const int64 IdB = bIds ? FCString::Atoi64(*Ids.Mid(Ids.Find(TEXT(",")) + 1)) : -1;
		float Best = 1e30f;
		for (AEIUnit* A : Units)
		{
			AEIUnitAI* AI = A && A->IsAlive() && !A->bPlayerUnit ? Cast<AEIUnitAI>(A->GetController()) : nullptr;
			if (!AI || (bIds ? A->ScriptId != IdA : (!AI->CanFight() || AI->IsAlert())))
			{
				continue;
			}
			for (AEIUnit* B : Units)
			{
				const float D = B && B != A ? float(FVector::Dist2D(A->GetActorLocation(), B->GetActorLocation())) : 1e30f;
				const bool bPick = bIds ? B && B->ScriptId == IdB
					: D < Best && B->IsAlive() && !B->bPlayerUnit && B->Side != A->Side && !AI->IsHostile(B) && D < AI->NoticeRadius(B, false) && AI->Sees(B);
				if (bPick)
				{
					Best = D;
					RevengeAttacker = A;
					RevengeTarget = B;
				}
			}
		}
		RevengeOrderedAt = Elapsed;
		if (AEIUnit* A = bIds ? RevengeAttacker.Get() : nullptr; A && RevengeTarget.IsValid())
		{
			AEIUnit* B = RevengeTarget.Get();
			const FVector At = A->GetActorLocation() + A->GetActorForwardVector().GetSafeNormal2D() * 500.0;
			B->SetActorLocation(FVector(At.X, At.Y, B->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
			Best = 500.0f;
		}
		if (AEIUnitAI* AI = RevengeAttacker.IsValid() ? Cast<AEIUnitAI>(RevengeAttacker->GetController()) : nullptr)
		{
			RevengeNotice = FString::Printf(TEXT("r=%.2f d=%.2f sight=%.2f factor=%.3f"), AI->NoticeRadius(RevengeTarget.Get(), true) / 100.0f,
				Best / 100.0f, AI->SightRadius() / 100.0f, RevengeAttacker->SightFactor());
			AI->OrderAttack(RevengeTarget.Get());
		}
		return;
	}
	AEIUnit* A = RevengeAttacker.Get();
	AEIUnit* B = RevengeTarget.Get();
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (!A || !B || !Nav || Elapsed < RevengeOrderedAt + 0.5f)
	{
		return;
	}
	// 60 m from the attacker, the first of eight directions with a navmesh point.
	for (int32 K = 0; K < 8; ++K)
	{
		const FVector Dir(FMath::Cos(K * PI / 4.0), FMath::Sin(K * PI / 4.0), 0.0);
		FNavLocation Spot;
		if (Nav->ProjectPointToNavigation(A->GetActorLocation() + Dir * 6000.0, Spot, FVector(500.0, 500.0, 5000.0)))
		{
			RevengeMovedTo = Spot.Location + FVector(0.0, 0.0, B->GetSimpleCollisionHalfHeight());
			B->SetActorLocation(RevengeMovedTo, false, nullptr, ETeleportType::TeleportPhysics);
			RevengeMovedAt = Elapsed;
			return;
		}
	}
	RevengeMovedAt = Elapsed;
}

void AEIPlayGameMode::RevengeFields(FJsonObject& J) const
{
	const AEIUnit* A = RevengeAttacker.Get();
	const AEIUnit* B = RevengeTarget.Get();
	const AEIUnitAI* AI = A ? Cast<AEIUnitAI>(A->GetController()) : nullptr;
	J.SetNumberField(TEXT("revenge_ordered_at"), RevengeOrderedAt);
	if (!AI || !B)
	{
		return;
	}
	J.SetStringField(TEXT("revenge_attacker"), FString::Printf(TEXT("%s #%lld side %d"), *A->DisplayName, A->ScriptId, A->Side));
	J.SetStringField(TEXT("revenge_target"), FString::Printf(TEXT("%s #%lld side %d"), *B->DisplayName, B->ScriptId, B->Side));
	J.SetStringField(TEXT("revenge_notice"), RevengeNotice);
	J.SetNumberField(TEXT("revenge_moved_at"), RevengeMovedAt);
	J.SetStringField(TEXT("revenge_moved_to"), FString::Printf(TEXT("%.2f,%.2f"), RevengeMovedTo.X / 100.0, -RevengeMovedTo.Y / 100.0));
	J.SetNumberField(TEXT("revenge_dropped"), AI->LostTargetsDropped);
	J.SetStringField(TEXT("revenge_state"), AI->StateName());
	J.SetBoolField(TEXT("revenge_still_targets"), AI->CurrentTarget() == B);
	ei::Vec2 P;
	if (AI->SuspicionPoint(P))
	{
		J.SetStringField(TEXT("revenge_suspicion_at"), FString::Printf(TEXT("%.2f,%.2f"), P.x, P.y));
		J.SetNumberField(TEXT("revenge_suspicion_level"), AI->SuspicionLevel());
	}
	J.SetNumberField(TEXT("revenge_target_hp"), B->HP);
}

void AEIPlayGameMode::CorpseQueueFields(FJsonObject& J) const
{
	const AEIUnit* W = CorpseWatcher.Get();
	const AEIUnitAI* AI = W ? Cast<AEIUnitAI>(W->GetController()) : nullptr;
	if (!AI)
	{
		return;
	}
	J.SetNumberField(TEXT("corpse_watcher_queued"), AI->CorpsesQueued);
	J.SetNumberField(TEXT("corpse_watcher_taken"), AI->CorpsesTaken);
	J.SetNumberField(TEXT("corpse_watcher_pending"), AI->PendingCorpses.Num());
	J.SetStringField(TEXT("corpse_second_victim"), CorpseSecond.IsValid() ? CorpseSecond->DisplayName : FString());
	J.SetNumberField(TEXT("corpse_first_nearest_cm"), CorpseNearest[0]);
	J.SetNumberField(TEXT("corpse_second_nearest_cm"), CorpseNearest[1]);
	J.SetNumberField(TEXT("corpse_first_distance_cm"), CorpseFirst.IsValid() ? FVector::Dist2D(W->GetActorLocation(), CorpseFirst->GetActorLocation()) : -1.0);
	J.SetNumberField(TEXT("corpse_second_distance_cm"), CorpseSecond.IsValid() ? FVector::Dist2D(W->GetActorLocation(), CorpseSecond->GetActorLocation()) : -1.0);
}

void AEIPlayGameMode::TravelSmoke()
{
	static FString Legs;
	static const bool bLegs = FParse::Value(FCommandLine::Get(), TEXT("EIPlayTravel="), Legs, false);
	// A refused trip's message line, with the widgets, half a second later.
	if (TravelsRefused > 0 && !bTravelShot && Elapsed >= TravelRefusedAt + 0.5f)
	{
		bTravelShot = true;
		FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(PlayLog, TEXT("")) + TEXT("-travel.png"), true, false);
	}
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	// -EIPlayTravelAt=<fraction of the run>: when each leg leaves (default 0.3).
	static float At = 0.3f;
	static const bool bAt = FParse::Value(FCommandLine::Get(), TEXT("EIPlayTravelAt="), At);
	(void)bAt;
	if (!bLegs || !Campaign || !PendingTravelTo.IsEmpty() || Elapsed < PlaySeconds * At || bTravelSmokeDone)
	{
		return;
	}
	bTravelSmokeDone = true;  // one leg per level
	TArray<FString> List;
	Legs.ParseIntoArray(List, TEXT(","));
	if (!List.IsValidIndex(Campaign->SmokeLegs))
	{
		return;
	}
	const FString Leg = List[Campaign->SmokeLegs++];
	FString Zone, Exit;
	if (Leg == TEXT("reload"))
	{
		// The quick save and its load (the save carries the other zones).
		if (SaveToSlot(UEISaveGame::QuickSlot))
		{
			QuickLoad();
		}
	}
	else if (Leg.Split(TEXT(":"), &Zone, &Exit))
	{
		LeaveToZone(Zone, FCString::Atoi(*Exit) + 1);
	}
}

void AEIPlayGameMode::TravelFields(FJsonObject& J) const
{
	// Zone travel: this level's zone, how it was entered and the campaign's zones.
	TravelMapFields(J);  // the global map (EITravelFlow.cpp)
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	J.SetStringField(TEXT("current_zone"), CurrentZone);
	J.SetStringField(TEXT("current_map"), CurrentMap + TEXT("/") + CurrentMob);
	J.SetBoolField(TEXT("arrived"), bArrival);
	J.SetStringField(TEXT("arrived_from"), ArrivedFrom);
	J.SetNumberField(TEXT("arrival_entrance"), ArrivalEntrance);
	J.SetBoolField(TEXT("revisit"), bRevisit);
	J.SetNumberField(TEXT("travels"), Campaign ? Campaign->Travels : 0);
	J.SetStringField(TEXT("travel_log"), Campaign ? FString::Join(Campaign->TravelLog, TEXT(" | ")) : FString());
	J.SetNumberField(TEXT("zones_stored"), Campaign ? Campaign->NumZones() : 0);
	J.SetNumberField(TEXT("save_zones"), LoadedSave && !bArrival ? LoadedSave->Zones.Num() : -1);
	J.SetStringField(TEXT("save_zone"), LoadedSave ? LoadedSave->Zone : FString());
	J.SetNumberField(TEXT("travels_refused"), TravelsRefused);
	J.SetStringField(TEXT("travel_refusal"), TravelRefusal);
	TArray<FString> At;
	for (const AEIUnit* U : Party)
	{
		if (U)
		{
			const FVector L = U->GetActorLocation();
			At.Add(FString::Printf(TEXT("%.1f,%.1f hp=%.1f/%.1f xp=%.0f"), L.X / 100.0, -L.Y / 100.0, U->HP, U->Stats.MaxHP, U->TotalExperience));
		}
	}
	J.SetStringField(TEXT("party_at"), FString::Join(At, TEXT(" | ")));
}

void AEIPlayGameMode::ControlSmoke()
{
	static const bool bControl = FParse::Param(FCommandLine::Get(), TEXT("EIPlayControl"));
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	if (!bControl || bControlSmokeDone || Elapsed < PlaySeconds * 0.6f || !PC)
	{
		return;
	}
	bControlSmokeDone = true;
	const int32 K = PC->PartyUnits().IndexOfByPredicate([](const TWeakObjectPtr<AEIUnit>& U) { return U.IsValid() && U->bScriptControlled; });
	if (K == INDEX_NONE)
	{
		return;
	}
	ControlSelectedIndex = K;
	PC->SelectMember(K);
	AEIUnit* U = PC->PartyUnits()[K].Get();
	ControlOrderFrom = U->GetActorLocation();
	ControlOrderTo = ControlOrderFrom + FVector(600.0, 0.0, 0.0);
	PC->SmokeOrderMove(ControlOrderTo);
}

void AEIPlayGameMode::ControlFields(FJsonObject& J) const
{
	// Script AddUnitUnderControl: the units taken, the player's list, the
	// script's GetUnitOfPlayer order and the ordered move.
	J.SetNumberField(TEXT("units_taken_under_control"), UnitsTakenUnderControl);
	if (const UEIObjectActivity* Activity = UEIObjectActivity::Get(this))
	{
		J.SetNumberField(TEXT("activity_active"), Activity->ActiveUnits());
		J.SetNumberField(TEXT("activity_frozen"), Activity->FrozenUnits());
		J.SetNumberField(TEXT("activity_wakes"), Activity->Wakes);
		J.SetNumberField(TEXT("activity_freezes"), Activity->Freezes);
	}
	if (const UEIGridNav* GridNav = UEIGridNav::Get(this))
	{
		J.SetBoolField(TEXT("nav_grid_built"), GridNav->IsBuilt());
		J.SetNumberField(TEXT("nav_grid_build_ms"), GridNav->BuildMs);
		J.SetNumberField(TEXT("nav_grid_build_gather_ms"), GridNav->BuildGatherMs);
		J.SetNumberField(TEXT("nav_grid_build_worker_ms"), GridNav->BuildWorkerMs);
		J.SetNumberField(TEXT("nav_grid_build_wait_ms"), GridNav->BuildWaitMs);
		J.SetNumberField(TEXT("nav_grid_build_prepare_ms"), GridNav->BuildPrepareMs);
		J.SetNumberField(TEXT("nav_grid_build_prepare_wait_ms"), GridNav->BuildPrepareWaitMs);
		// The lanes each class's block edges took in the preparation, and those blocks.
		J.SetNumberField(TEXT("nav_grid_prepare_edge_lanes"), GridNav->View() ? double(GridNav->View()->preparedEdgeLanes()) : 0.0);
		J.SetNumberField(TEXT("nav_grid_prepare_edge_blocks"), GridNav->View() ? double(GridNav->View()->preparedEdgeBlocks()) : 0.0);
		J.SetNumberField(TEXT("nav_grid_build_done_s"), GridNav->BuildDoneAtS);
		J.SetNumberField(TEXT("nav_grid_queries"), GridNav->Queries);
		J.SetNumberField(TEXT("nav_grid_blocked_routes"), GridNav->BlockedRoutes);
		J.SetNumberField(TEXT("nav_grid_query_failures"), GridNav->QueryFailures);
		J.SetNumberField(TEXT("nav_grid_recast_tasks_peak"), GridNav->RecastTasksPeak);
		J.SetNumberField(TEXT("nav_grid_recast_invokers_peak"), GridNav->RecastInvokersPeak);
		J.SetNumberField(TEXT("nav_grid_orders"), GridNav->Orders);
		J.SetNumberField(TEXT("nav_grid_arrivals"), GridNav->Arrivals);
		J.SetNumberField(TEXT("nav_grid_failures"), GridNav->Failures);
		J.SetNumberField(TEXT("nav_grid_blocks"), GridNav->Blocks);
		J.SetNumberField(TEXT("nav_grid_replans"), GridNav->Replans);
		J.SetNumberField(TEXT("nav_grid_queues"), GridNav->Queues);
		J.SetNumberField(TEXT("nav_grid_teleports"), GridNav->Teleports);
		J.SetNumberField(TEXT("nav_grid_routes"), GridNav->Routes);
		J.SetNumberField(TEXT("nav_grid_route_ms"), GridNav->RoutesMs);
		FString Refused;
		for (const auto& Pair : GridNav->RouteRefusals)
		{
			Refused += FString::Printf(TEXT("%s:%d "), *Pair.Key, Pair.Value);
		}
		J.SetStringField(TEXT("nav_grid_route_refusals"), Refused);
	}
	if (const AEIUnitAI* Lead = !Party.IsEmpty() && Party[0] ? Cast<AEIUnitAI>(Party[0]->GetController()) : nullptr)
	{
		J.SetNumberField(TEXT("hero_attack_ways_failed"), Lead->AttackWaysFailed);
		J.SetNumberField(TEXT("hero_blows_escaped"), Lead->BlowsEscaped);
		J.SetNumberField(TEXT("hero_blows_detached"), Lead->BlowsDetached);
		J.SetNumberField(TEXT("hero_walk_arrivals_closed"), Lead->WalkArrivalsClosed);
		J.SetNumberField(TEXT("hero_walk_stall_replans"), Lead->WalkStallReplans);
		J.SetNumberField(TEXT("hero_walk_legs_continued"), Lead->WalkLegsContinued);
	}
	J.SetStringField(TEXT("hud_dial_smoke_tip"), DialSmokeTip);  // -EIPlayDial (here for SmokeTick's C4883)
	J.SetNumberField(TEXT("restored_controlled"), RestoredControlled);
	TArray<FString> Taken;
	for (const AEIUnit* U : Units)
	{
		if (U && U->bScriptControlled)
		{
			const FVector P = U->GetActorLocation();
			Taken.Add(FString::Printf(TEXT("%s id=%lld side=%d player=%d alive=%d at %.1f,%.1f"), *U->MobName, U->ScriptId, U->Side,
				U->bPlayerUnit ? 1 : 0, U->IsAlive() ? 1 : 0, P.X / 100.0, -P.Y / 100.0));
		}
	}
	J.SetStringField(TEXT("controlled_units"), FString::Join(Taken, TEXT(" | ")));
	// Mercenaries (apartyn<N>): hired, dismissed, restored, and each one in the party.
	J.SetNumberField(TEXT("mercs_hired"), MercsHired);
	J.SetNumberField(TEXT("mercs_dismissed"), MercsDismissed);
	J.SetNumberField(TEXT("restored_mercs"), RestoredMercs);
	J.SetNumberField(TEXT("mercs_deployed"), MercsDeployed);
	J.SetNumberField(TEXT("mercs_left_zone"), MercsLeftZone);
	J.SetNumberField(TEXT("roster_added"), RosterAdded);
	J.SetNumberField(TEXT("roster_removed"), RosterRemoved);
	J.SetNumberField(TEXT("roster_deployed"), RosterDeployed);
	J.SetNumberField(TEXT("party_refs_refused"), PartyRefsRefused);
	TArray<FString> Waiting, Roster;
	for (const FEISavedUnit& P : PendingRecords)
	{
		Waiting.Add(P.MobName + TEXT(" ") + P.Prototype);
	}
	for (const AEIUnit* U : Party)
	{
		if (U && U->bRosterUnit)
		{
			const FVector P = U->GetActorLocation();
			TArray<FString> Levels;
			for (int32 L : U->Skills)
			{
				Levels.Add(FString::FromInt(L));
			}
			Roster.Add(FString::Printf(TEXT("%s %s id=%lld party=%d side=%d hp=%.2f/%.2f mana=%.2f/%.2f total=%g skills=%s attrs=%g,%g,%g at %.1f,%.1f"),
				*U->MobName, *U->Prototype, U->ScriptId, Party.IndexOfByKey(U), U->Side, U->HP, U->Stats.MaxHP, U->Mana, U->Stats.MaxMana,
				U->TotalExperience, *FString::Join(Levels, TEXT(",")), U->Stats.Str, U->Stats.Dex, U->Stats.Intel, P.X / 100.0, -P.Y / 100.0));
		}
	}
	J.SetStringField(TEXT("pending_records"), FString::Join(Waiting, TEXT(" | ")));
	J.SetStringField(TEXT("roster_units"), FString::Join(Roster, TEXT(" | ")));
	// GetUnitOfPlayer(0, k) for k = 0.. (the script's story roster), by map name.
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		J.SetStringField(TEXT("script_unit_of_player"), FString::Join(Script->PartyNames(), TEXT(",")));
	}
	TArray<FString> Mercs;
	for (const AEIUnit* U : Units)
	{
		if (U && (U->MercNumber >= 0 || U->MobName.StartsWith(TEXT("merc"))))
		{
			TArray<FString> Levels;
			for (int32 L : U->Skills)
			{
				Levels.Add(FString::FromInt(L));
			}
			const FVector P = U->GetActorLocation();
			Mercs.Add(FString::Printf(TEXT("%s id=%lld merc=%d side=%d player=%d party=%d hp=%.2f/%.2f mana=%.2f/%.2f total=%g skills=%s attrs=%g,%g,%g at %.1f,%.1f"),
				*U->MobName, U->ScriptId, U->MercNumber, U->Side, U->bPlayerUnit ? 1 : 0, Party.IndexOfByKey(U), U->HP, U->Stats.MaxHP, U->Mana,
				U->Stats.MaxMana, U->TotalExperience, *FString::Join(Levels, TEXT(",")), U->Stats.Str, U->Stats.Dex, U->Stats.Intel,
				P.X / 100.0, -P.Y / 100.0));
		}
	}
	J.SetStringField(TEXT("merc_units"), FString::Join(Mercs, TEXT(" | ")));
	const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	TArray<FString> List;
	for (const TWeakObjectPtr<AEIUnit>& U : PC ? PC->PartyUnits() : TArray<TWeakObjectPtr<AEIUnit>>())
	{
		List.Add(U.IsValid() ? (U->bScriptControlled ? U->MobName : U->DisplayName) : FString(TEXT("-")));
	}
	J.SetStringField(TEXT("player_list"), FString::Join(List, TEXT(",")));
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	J.SetNumberField(TEXT("script_controlled"), Script ? Script->NumControlled() : 0);
	J.SetStringField(TEXT("script_heroes_group"), Script ? Script->HeroesGroup() : FString());
	if (const AEIPortraits* Faces = AEIPortraits::Find(GetWorld()))
	{
		J.SetStringField(TEXT("portrait_body_faces"), FString::Printf(TEXT("%d/%d"), Faces->BodyFacesBuilt, Faces->BodyFacesFramed));
	}
	J.SetNumberField(TEXT("control_selected_index"), ControlSelectedIndex);
	if (ControlSelectedIndex >= 0 && PC && PC->PartyUnits().IsValidIndex(ControlSelectedIndex) && PC->PartyUnits()[ControlSelectedIndex].IsValid())
	{
		const AEIUnit* U = PC->PartyUnits()[ControlSelectedIndex].Get();
		J.SetNumberField(TEXT("control_selected"), PC->Selection().Num() == 1 && PC->Selection()[0].Get() == U ? 1 : 0);
		J.SetNumberField(TEXT("control_moved_m"), FVector::Dist2D(U->GetActorLocation(), ControlOrderFrom) / 100.0);
		J.SetNumberField(TEXT("control_left_m"), FVector::Dist2D(U->GetActorLocation(), ControlOrderTo) / 100.0);
	}
}

void AEIPlayGameMode::PanelSmoke()
{
	if (PanelSmokeStep >= 12 || !FParse::Param(FCommandLine::Get(), TEXT("EIPlayPanel")))
	{
		return;
	}
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	const float Steps[12] = {0.35f, 0.4f, 0.45f, 0.55f, 0.7f, 0.75f, 0.8f, 0.84f, 0.88f, 0.92f, 0.95f, 0.97f};
	if (!Hud || Elapsed < PlaySeconds * Steps[PanelSmokeStep])
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	int32 W = 0, H = 0;
	PC->GetViewportSize(W, H);
	// The shots include the UI: the panel's texts are a Slate widget.
	switch (PanelSmokeStep)
	{
	case 0:
		// The pointer rests on the hit locations tab: its tip shows in the shot.
		PC->PlaceCursor(10.0f * float(H) / 600.0f, 145.0f * float(H) / 600.0f);
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-panel-general.png"), true, false);
		break;
	case 1:
		PanelSmokeTip = Hud->PanelTip;
		Hud->KeyPanel(1);  // "." : the hit locations
		break;
	case 2:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-panel-parts.png"), true, false);
		break;
	case 3:
	case 5:
		Hud->ClickHud(10.0f * float(H) / 600.0f, 10.0f * float(H) / 600.0f);  // the Open / Close spot
		break;
	case 4:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-panel-closed.png"), true, false);
		break;
	case 6:
		Hud->KeyPanel(2);  // "/" : the attributes
		// -EIPlayPanelUnit=<map name>: that unit examined from here on.
		if (FString Name; FParse::Value(FCommandLine::Get(), TEXT("EIPlayPanelUnit="), Name))
		{
			for (AEIUnit* X : Units)
			{
				if (X && X->MobName.Equals(Name, ESearchCase::IgnoreCase))
				{
					Hud->ExamineUnit(X);
				}
			}
		}
		break;
	case 7:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-panel-attributes.png"), true, false);
		break;
	case 8:
		// The effects view needs an effect: the hero gets strength for 600 ticks.
		if (!Party.IsEmpty() && Party[0])
		{
			ei::spells::Buff B;
			B.ticks = 600;
			B.dmgMul = 1.1f;
			Party[0]->AddBuff("strength", B);
			// Counted down as a cast effect is (the spells' BuffTick).
			if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
			{
				Spells->RestoreBuffs(Party[0], false);
			}
		}
		Hud->KeyPanel(3);  // "'" : the spell effects
		break;
	case 9:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-panel-effects.png"), true, false);
		break;
	case 10:
		// The general view's tab clicked (GitHub #226: it clicks), the strength icon at the top right.
		Hud->ClickHud(10.0f * float(H) / 600.0f, 115.0f * float(H) / 600.0f);
		break;
	default:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-panel-buffs.png"), true, false);
		break;
	}
	++PanelSmokeStep;
}

void AEIPlayGameMode::PanelFields(FJsonObject& J) const
{
	const AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	const AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	if (!Hud)
	{
		return;
	}
	const ei::hud::UnitPanel& P = Hud->UnitPanelState();
	PC->CursorFields(J);
	J.SetNumberField(TEXT("panel_view"), int32(P.view));
	J.SetBoolField(TEXT("panel_open"), P.open);
	J.SetNumberField(TEXT("panel_slide"), P.slide);
	J.SetStringField(TEXT("panel_name"), Hud->PanelName);
	J.SetStringField(TEXT("panel_texts"), FString::Join(Hud->PanelTexts, TEXT(" | ")));
	J.SetStringField(TEXT("panel_attributes"), FString::Join(Hud->PanelAttributes, TEXT(" | ")));
	J.SetNumberField(TEXT("panel_tris"), Hud->PanelTris);
	J.SetNumberField(TEXT("overhead_health_bars"), Hud->OverheadBarsDrawn);
	Hud->EnemyBarFields(J);
	Hud->ControlGuideFields(J);
	J.SetNumberField(TEXT("panel_clicks"), Hud->PanelClicks);
	J.SetNumberField(TEXT("panel_keys"), Hud->PanelKeys);
	J.SetNumberField(TEXT("panel_tab_sounds"), Hud->PanelTabSounds);
	J.SetNumberField(TEXT("panel_smoke_steps"), PanelSmokeStep);
	J.SetStringField(TEXT("panel_tip"), PanelSmokeTip);
	J.SetNumberField(TEXT("panel_buff_icons"), Hud->PanelBuffIcons);
	J.SetStringField(TEXT("panel_buff_seconds"), FString::Join(Hud->PanelBuffSeconds, TEXT(",")));
	ReviveFields(J);
	if (const AEIPortraits* Stage = AEIPortraits::Find(GetWorld()))
	{
		J.SetNumberField(TEXT("panel_figures_built"), Stage->PanelFiguresBuilt);
		J.SetNumberField(TEXT("panel_figure_captures"), Stage->PanelCaptures);
		J.SetNumberField(TEXT("panel_pose_copies"), Stage->PanelPoseCopies);
		J.SetStringField(TEXT("panel_figure_clip"), Stage->PanelClip);
	}
}

void AEIPlayGameMode::FocusAtSmoke(AEICameraPawn* Cam)
{
	FString FocusAt, FX, FY;
	if (Cam && Map && FParse::Value(FCommandLine::Get(), TEXT("EIPlayFocusAt="), FocusAt, false) && FocusAt.Split(TEXT(","), &FX, &FY))
	{
		const float X = FCString::Atof(*FX), Y = FCString::Atof(*FY);
		Cam->Follow(nullptr);
		Cam->Focus(FVector(X * 100.0f, -Y * 100.0f, Map->HeightAtEI(X, Y) * 100.0f));
		SmokeFocus = FString::Printf(TEXT("%.1f %.1f"), X, Y);
	}
}

void AEIPlayGameMode::GrantFields(FJsonObject& J) const
{
	// Script GiveSkill / GiveStrength / GiveDexterity / GiveIntelligence: the
	// first hero's skills, grants, attributes, pools and build.
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	J.SetNumberField(TEXT("script_grants"), Script ? Script->ScriptGrants : 0);
	J.SetNumberField(TEXT("fix_items_calls"), Script ? Script->FixItemsCalls : 0);
	J.SetNumberField(TEXT("items_fixed"), Script ? Script->ItemsFixed : 0);
	J.SetStringField(TEXT("fix_bag_before"), Script ? Script->FixItemsBagBefore : FString());
	const AEIUnit* H = Party.IsEmpty() ? nullptr : Party[0].Get();
	if (!H)
	{
		return;
	}
	TArray<FString> Levels;
	for (int32 L : H->Skills)
	{
		Levels.Add(FString::FromInt(L));
	}
	J.SetStringField(TEXT("grant_hero_skills"), FString::Join(Levels, TEXT(",")));
	J.SetStringField(TEXT("grant_hero_grants"), FString::Printf(TEXT("%d,%d,%d"), H->GrantStr, H->GrantDex, H->GrantInt));
	J.SetStringField(TEXT("grant_hero_attributes"), FString::Printf(TEXT("%g,%g,%g"), H->Stats.Str, H->Stats.Dex, H->Stats.Intel));
	J.SetStringField(TEXT("grant_hero_pools"), FString::Printf(TEXT("%.2f/%.2f,%.2f/%.2f"), H->HP, H->Stats.MaxHP, H->Mana, H->Stats.MaxMana));
	J.SetNumberField(TEXT("grant_hero_total_exp"), H->TotalExperience);
	J.SetNumberField(TEXT("grant_hero_exp"), H->Experience);
	const FVector& C = H->SpawnRecord.Complexion;
	J.SetStringField(TEXT("grant_hero_build"), FString::Printf(TEXT("%.2f,%.2f,%.2f"), C.X, C.Y, C.Z));
	J.SetStringField(TEXT("grant_hero_shown_build"), FString::Printf(TEXT("%.2f,%.2f,%.2f"), H->ShownComplexion.X, H->ShownComplexion.Y, H->ShownComplexion.Z));
	J.SetNumberField(TEXT("grant_hero_rebuilds"), H->FigureRebuilds);
}

void AEIPlayGameMode::AddMobFields(FJsonObject& J) const
{
	// Script AddMob: the files added (a loaded game's restored first), what
	// joined the zone, the quest variables and the bag (a script's rewards).
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	J.SetStringField(TEXT("added_mobs"), Map ? FString::Join(Map->AddedMobs, TEXT(",")) : FString());
	J.SetNumberField(TEXT("restored_added_mobs"), RestoredAddedMobs);
	J.SetNumberField(TEXT("unit_spawns"), Map ? Map->UnitSpawns.Num() : 0);
	J.SetNumberField(TEXT("added_scenery_parts"), Map ? Map->AddedSceneryParts : 0);
	J.SetNumberField(TEXT("renumbered_units"), Map ? Map->RenumberedUnits : 0);
	J.SetNumberField(TEXT("levers_now"), Map ? Map->AllLevers().Num() : 0);
	J.SetNumberField(TEXT("torch_lights"), Map ? Map->NumTorchLights() : 0);
	J.SetNumberField(TEXT("mobs_added"), Script ? Script->MobsAdded : 0);
	J.SetNumberField(TEXT("mob_units_added"), Script ? Script->MobUnitsAdded : 0);
	J.SetNumberField(TEXT("mob_objects_added"), Script ? Script->MobObjectsAdded : 0);
	J.SetStringField(TEXT("add_mob_log"), Script ? FString::Join(Script->AddMobLog, TEXT(" | ")) : FString());
	TArray<FString> Quest;
	for (const auto& [Key, Value] : Script ? Script->VarList() : std::vector<std::pair<std::string, float>>())
	{
		if (Key.rfind("q.", 0) == 0)
		{
			Quest.Add(FString::Printf(TEXT("%s=%g"), UTF8_TO_TCHAR(Key.c_str()), Value));
		}
	}
	J.SetStringField(TEXT("quest_vars"), FString::Join(Quest, TEXT(",")));
	TArray<FString> Bag;
	if (const AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		for (const TPair<FString, int32>& B : GS->Bag)
		{
			Bag.Add(FString::Printf(TEXT("%s:%d"), *B.Key, B.Value));
		}
	}
	J.SetStringField(TEXT("bag_items"), FString::Join(Bag, TEXT(",")));
	// The added units: "<name>#<record> <script id> at <x>,<y>" (EI metres).
	TArray<FString> Added;
	for (const AEIUnit* U : Units)
	{
		if (U && Map && Added.Num() < 12 && U->SpawnIndex >= Map->ZoneUnitSpawns)
		{
			const FVector L = U->GetActorLocation();
			Added.Add(FString::Printf(TEXT("%s#%d %lld at %.1f,%.1f"), *U->MobName, U->SpawnIndex, U->ScriptId, L.X / 100.0, -L.Y / 100.0));
		}
	}
	J.SetStringField(TEXT("added_units"), FString::Join(Added, TEXT(" | ")));
}

void AEIPlayGameMode::SightRayFields(FJsonObject& J) const
{
	// The optional armour formula (UEIGameplaySettings) and where it raised damage.
	J.SetNumberField(TEXT("armor_formula"), UEIGameplaySettings::ArmorFormulaNow());
	J.SetStringField(TEXT("armor_formula_text"), FString::Printf(TEXT("%s: %s | %s"), *UEIGameplaySettings::ArmorFormulaLabel(),
		*UEIGameplaySettings::ArmorFormulaChoice(UEIGameplaySettings::ArmorFormulaNow()), *UEIGameplaySettings::ArmorFormulaHelp()));
	J.SetNumberField(TEXT("armor_floor_blows"), AEIUnitAI::ArmorFloorBlows);
	// The experience option and each party hero's gain this run ("<name>:<gained>").
	const int32 XpOption = UEIGameplaySettings::SpFullXpNow();
	J.SetNumberField(TEXT("sp_full_xp"), XpOption);
	J.SetStringField(TEXT("sp_full_xp_text"), FString::Printf(TEXT("%s: %s | %s"), *UEIGameplaySettings::SpFullXpLabel(),
		*UEIGameplaySettings::SpFullXpChoice(XpOption), *UEIGameplaySettings::SpFullXpHelp()));
	TArray<FString> Gains;
	for (const AEIUnit* M : Party)
	{
		if (M)
		{
			Gains.Add(FString::Printf(TEXT("%s:%.4f"), *M->DisplayName, M->TotalExperience - M->Stats.TotalExperience));
		}
	}
	J.SetStringField(TEXT("party_experience_gained"), FString::Join(Gains, TEXT(",")));
	J.SetNumberField(TEXT("armor_floor_blow_added"), AEIUnitAI::ArmorFloorAdded);
	J.SetStringField(TEXT("armor_floor_blow_log"), FString::Join(AEIUnitAI::ArmorFloorLog, TEXT(" | ")));
	if (const UEISpellSubsystem* Sp = UEISpellSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("armor_floor_spell_hits"), Sp->ArmorFloorHits);
		J.SetNumberField(TEXT("armor_floor_spell_added"), Sp->ArmorFloorAdded);
		J.SetNumberField(TEXT("armor_floor_spell_parts"), Sp->ArmorFloorParts);
		J.SetNumberField(TEXT("armor_floor_spell_power"), Sp->LastPower);
		J.SetNumberField(TEXT("armor_floor_spell_hp_loss"), Sp->LastHpLoss);
	}
	const AEIMapActor* Ground = AEIMapActor::Find(this);
	// NavGrid.ray through crowns: AI sight checks scaled or kept out by it.
	J.SetNumberField(TEXT("sight_crown_rays"), AEIUnit::CrownRays);
	J.SetNumberField(TEXT("sight_crown_hidden"), AEIUnit::CrownHidden);
	J.SetNumberField(TEXT("sight_crown_min_ray"), AEIUnit::MinCrownRay);
	// A loaded world: the CorpseWatcher queues and seen bodies found again.
	int32 CorpseRefs = 0, Pending = 0;
	for (const AEIUnit* U : Units)
	{
		if (const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
		{
			CorpseRefs += AI->RestoredCorpseRefs;
			Pending += AI->PendingCorpses.Num();
		}
	}
	J.SetNumberField(TEXT("restored_corpse_refs"), CorpseRefs);
	J.SetNumberField(TEXT("corpses_pending"), Pending);
	RevengeFields(J);
	if (const AEITornadoes* Tornadoes = AEITornadoes::Find(this))
	{
		// game/tornado.gd: started, running, ended, hits, units struck and their damage.
		J.SetNumberField(TEXT("tornado_started"), Tornadoes->Started);
		J.SetNumberField(TEXT("tornado_running"), Tornadoes->Running());
		J.SetNumberField(TEXT("tornado_ended"), Tornadoes->Ended);
		J.SetNumberField(TEXT("tornado_hits"), Tornadoes->Hits);
		J.SetNumberField(TEXT("tornado_struck"), Tornadoes->Struck);
		J.SetNumberField(TEXT("tornado_damage"), Tornadoes->Damage);
		J.SetNumberField(TEXT("restored_tornadoes"), RestoredTornadoes);
	}
	if (const UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
	{
		// The magic traps, their ticks and casts, ActivateTrap and the restored state.
		J.SetNumberField(TEXT("magic_traps"), Traps->Count());
		J.SetStringField(TEXT("magic_trap_list"), FString::Join(Traps->Describe(), TEXT(" | ")));
		J.SetNumberField(TEXT("trap_ticks"), Traps->Ticks);
		J.SetNumberField(TEXT("trap_casts"), Traps->Casts);
		J.SetNumberField(TEXT("trap_activations"), Traps->Activations);
		J.SetStringField(TEXT("trap_cast_log"), FString::Join(Traps->CastLog, TEXT(" | ")));
		J.SetStringField(TEXT("trap_bait_unit"), TrapBaitUnit);
		J.SetStringField(TEXT("trap_bait_ray"), TrapBaitRay);
		if (const AEIUnit* B = TrapBait.Get())
		{
			J.SetNumberField(TEXT("trap_bait_hp"), B->HP);
			J.SetNumberField(TEXT("trap_bait_max_hp"), B->Stats.MaxHP);
			J.SetBoolField(TEXT("trap_bait_alive"), B->IsAlive());
			J.SetStringField(TEXT("trap_bait_losses"), FString::Join(TrapBaitLosses, TEXT(" ")));
			J.SetStringField(TEXT("trap_bait_at"), FString::Printf(TEXT("%.2f,%.2f"), B->GetActorLocation().X / 100.0, -B->GetActorLocation().Y / 100.0));
		}
		J.SetNumberField(TEXT("restored_traps"), RestoredTraps);
		int64 Bait = 0;
		if (const ei::traps::Trap* T = FParse::Value(FCommandLine::Get(), TEXT("EIPlayTrapBait="), Bait) ? Traps->Find(Bait) : nullptr)
		{
			J.SetNumberField(TEXT("trap_bait_timer"), T->timer);
			J.SetBoolField(TEXT("trap_bait_active"), T->active);
			J.SetNumberField(TEXT("trap_bait_seen"), int32(T->seen.size()));
		}
	}
	if (const UEISpellSubsystem* Casts = UEISpellSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("spell_casts_from"), Casts->CastsFrom);
		J.SetNumberField(TEXT("spell_casts_from_applied"), Casts->CastsFromApplied);
		J.SetNumberField(TEXT("spell_casts_from_last_damage"), Casts->LastDamage);
		J.SetStringField(TEXT("spell_casts_from_targets"), FString::Join(Casts->CastsFromTargets, TEXT(",")));
		J.SetStringField(TEXT("spell_casts_from_traces"), FString::Join(Casts->CastsFromTraces, TEXT(" ")));
		J.SetNumberField(TEXT("spell_casts_from_lasting_strikes"), Casts->LastingStrikes);
		J.SetNumberField(TEXT("spell_casts_from_lasting_struck"), Casts->LastingStruck);
		J.SetStringField(TEXT("spell_casts_from_lasting_point"), FString::Printf(TEXT("%.2f,%.2f"), Casts->LastLastingPoint.X / 100.0, -Casts->LastLastingPoint.Y / 100.0));
	}
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("script_casts_from"), Script->ScriptCastsFrom);
		// QuestComplete's restock flags; the side-quest objective recorder.
		J.SetNumberField(TEXT("script_shop_restocks_flagged"), Script->ShopRestocksFlagged);
		J.SetNumberField(TEXT("script_shop_restocks_kept"), Script->ShopRestocksKept);
		J.SetNumberField(TEXT("script_quests_recorded"), Script->QuestsRecorded());
		J.SetNumberField(TEXT("script_quest_objectives_met"), Script->QuestObjectivesMet());
		J.SetNumberField(TEXT("script_quests_finished"), Script->QuestsFinished());
		J.SetStringField(TEXT("script_quest_trace"), Script->QuestTrace());
	}
	if (const AEIPlayGameState* State = GetGameState<AEIPlayGameState>(); State && !State->Shops.IsEmpty())
	{
		TArray<FString> Records;
		for (const TPair<int32, FEIShopRecord>& R : State->Shops)
		{
			Records.Add(FString::Printf(TEXT("%d:%d"), R.Key, R.Value.bRestock ? 1 : 0));
		}
		J.SetStringField(TEXT("shop_records"), FString::Join(Records, TEXT(",")));
	}
	// -EIPlaySightRays=<x>,<y>,<r>: the AI's sight ray for 40 segments round
	// (x, y) (the remake probe's --shot-sight-rays): segment i from angle 0.7 i
	// to 0.7 i + 2.5 on the circle of radius r, the ends 1.6 m (even i) or 3 m
	// over the ground; 0 when the scenery (crowns left out) blocks the trace.
	FString RaySpec;
	if (Ground && FParse::Value(FCommandLine::Get(), TEXT("EIPlaySightRays="), RaySpec, false))
	{
		TArray<FString> V;
		RaySpec.ParseIntoArray(V, TEXT(","));
		if (V.Num() == 3)
		{
			const float Cx = FCString::Atof(*V[0]), Cy = FCString::Atof(*V[1]), R = FCString::Atof(*V[2]);
			FCollisionQueryParams Params(SCENE_QUERY_STAT(EISightRays), true);
			Ground->IgnoreSightPass(Params);
			TArray<FString> Out;
			for (int32 I = 0; I < 40; ++I)
			{
				const float Ax = Cx + FMath::Cos(I * 0.7f) * R, Ay = Cy + FMath::Sin(I * 0.7f) * R;
				const float Bx = Cx + FMath::Cos(I * 0.7f + 2.5f) * R, By = Cy + FMath::Sin(I * 0.7f + 2.5f) * R;
				const float H = I % 2 == 0 ? 1.6f : 3.0f;
				const FVector A(Ax * 100.0f, -Ay * 100.0f, (Ground->HeightAtEI(Ax, Ay) + H) * 100.0f);
				const FVector B(Bx * 100.0f, -By * 100.0f, (Ground->HeightAtEI(Bx, By) + H) * 100.0f);
				const bool bBlocked = GetWorld()->LineTraceTestByObjectType(A, B, FCollisionObjectQueryParams(ECC_WorldStatic), Params);
				Out.Add(FString::Printf(TEXT("%.4f"), bBlocked ? 0.0f : Ground->SightRay(A, B)));
			}
			J.SetStringField(TEXT("sight_rays"), FString::Join(Out, TEXT(" ")));
		}
	}
}
