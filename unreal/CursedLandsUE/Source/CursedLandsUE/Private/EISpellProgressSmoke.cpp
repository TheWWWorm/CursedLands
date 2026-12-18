// -EIPlayProgress[=<edge>]: the spell, item and progression rules driven through
// the real classes in a play run with a party of at least 3, from 6 s on:
//   camp: the field refuses equipment, the edge's travel map (default
//     gz1g_bz1g) allows it; a discharged weapon keeps its spent charge going on
//     and comes off with it, its wear apart (Session "equip" / "unequip").
//   xp: the fog of the first hero kills a unit on a later strike (owner_only):
//     the party gets the experience.
//   dead caster: a companion's filtered fog goes on after its death: the fe rune
//     still spares friends, the kill still pays, the dead companion still shares
//     while revivable; the camp's roster still counts it.
//   owner only, provoke, theft, robbed corpse, vision fog: see the fields.
// Each stage logs fields progress_*; traps_awake comes from any run. Compare
// handoff/records/spell-progress-compare.txt.
// -EIPlayProgressLever: instead, the zone's first moving drawbridge (template
// stbr9) lowered and raised, its drawn and collision morph t read along the way.
#include "Dom/JsonObject.h"
#include "EICameraPawn.h"
#include "EICamp.h"
#include "EIFormats_camp.h"
#include "EIGameplaySettings.h"
#include "EIHostilitySubsystem.h"
#include "EILever.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EISpells.h"
#include "EITravelMap.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"

struct UEISpellSubsystem::FEIProgressSmoke
{
	int32 Stage = 0;
	float Clock = 0.0f, StageAt = 0.0f;
	FString Edge;
	TSet<TWeakObjectPtr<AEIUnit>> Used;
	TWeakObjectPtr<AEIUnit> Foe;
	int32 Strikes = 0, Struck = 0, OwnerOnly = 0;
	float XpBefore = 0.0f;
	TArray<TPair<FString, FString>> Text;
	TArray<TPair<FString, double>> Numbers;
	void Say(const FString& K, const FString& V) { Text.Add({K, V}); }
	void Num(const FString& K, double V) { Numbers.Add({K, V}); }
};

namespace
{
TArray<AEIUnit*> ProgressParty(const UObject* Context)
{
	TArray<AEIUnit*> Out;
	if (const AEIPlayerController* PC = Cast<AEIPlayerController>(Context->GetWorld()->GetFirstPlayerController()))
	{
		for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
		{
			if (U.IsValid() && U->IsPartyHero())
			{
				Out.Add(U.Get());
			}
		}
	}
	return Out;
}

float ProgressXp(const TArray<AEIUnit*>& Party)
{
	float Sum = 0.0f;
	for (const AEIUnit* U : Party)
	{
		Sum += U->TotalExperience;
	}
	return Sum;
}

// The nearest living unit outside the party not used yet, on the ground;
// relation 2 asks for a diplomacy enemy, 1 for anything else, 0 for either.
AEIUnit* ProgressPick(UEISpellSubsystem::FEIProgressSmoke& S, const AEIUnit* From, int32 Want)
{
	AEIUnit* Best = nullptr;
	for (TActorIterator<AEIUnit> It(From->GetWorld()); It; ++It)
	{
		AEIUnit* U = *It;
		if (!U->IsAlive() || U->bPlayerUnit || U->bScriptHidden || U->bScriptControlled || S.Used.Contains(U)
			|| ei::spells::areaFlyer(U->MoveClass(), U->Stats.Altitude))
		{
			continue;
		}
		const int32 Relation = U->RelationToSide(From->Side);
		if ((Want == 2 && Relation != 2) || (Want == 1 && Relation == 2))
		{
			continue;
		}
		if (!Best || FVector::DistSquared2D(U->GetActorLocation(), From->GetActorLocation()) < FVector::DistSquared2D(Best->GetActorLocation(), From->GetActorLocation()))
		{
			Best = U;
		}
	}
	if (Best)
	{
		S.Used.Add(Best);
	}
	return Best;
}
}  // namespace

void UEISpellSubsystem::ProgressSmoke(float DeltaTime)
{
	if (!Progress.IsValid())
	{
		static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayProgress")) || FCString::Strifind(FCommandLine::Get(), TEXT("-EIPlayProgress="));
		if (!bOn)
		{
			return;
		}
		Progress = MakeShared<FEIProgressSmoke>();
		Progress->StageAt = 6.0f;
		if (!FParse::Value(FCommandLine::Get(), TEXT("EIPlayProgress="), Progress->Edge) || Progress->Edge.IsEmpty())
		{
			Progress->Edge = TEXT("gz1g_bz1g");
		}
	}
	FEIProgressSmoke& S = *Progress;
	S.Clock += DeltaTime;
	if (S.Clock < S.StageAt || S.Stage < 0)
	{
		return;
	}
	UWorld* World = GetWorld();
	static const bool bLever = FParse::Param(FCommandLine::Get(), TEXT("EIPlayProgressLever"));
	if (bLever)
	{
		AEILever* Bridge = nullptr;
		int32 Bridges = 0;
		for (TActorIterator<AEILever> It(World); It; ++It)
		{
			if (It->Template == TEXT("stbr9"))
			{
				Bridge = Bridge ? Bridge : *It;
				++Bridges;
			}
		}
		S.Num(TEXT("progress_lever_bridges"), Bridges);
		if (!Bridge)
		{
			S.Stage = -1;
			return;
		}
		const FString Tag = FString::Printf(TEXT("progress_lever_%d_"), S.Stage);
		if (S.Stage == 0 || S.Stage == 3)
		{
			S.Say(Tag + TEXT("before"), FString::Printf(TEXT("state %d t %.3f shape %.3f"), Bridge->State(), Bridge->FigureT(), Bridge->CollisionT()));
			Bridge->SetState(Bridge->State() == 0 ? 1 : 0);
		}
		S.Say(Tag + TEXT("now"), FString::Printf(TEXT("state %d ticks %.1f fast %d moving %d t %.3f shape %.3f"), Bridge->State(), Bridge->LastSwitchTicks(),
			Bridge->IsFastMoving() ? 1 : 0, Bridge->IsMoving() ? 1 : 0, Bridge->FigureT(), Bridge->CollisionT()));
		S.StageAt = S.Clock + (S.Stage == 1 || S.Stage == 4 ? 0.5f : 0.11f);
		S.Stage = S.Stage < 5 ? S.Stage + 1 : -1;
		return;
	}
	const TArray<AEIUnit*> Party = ProgressParty(this);
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	AEIPlayGameState* GS = World->GetGameState<AEIPlayGameState>();
	UEICampSubsystem* Camp = UEICampSubsystem::Get(this);
	UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	if (Party.Num() < 3 || !Mode || !GS || !Camp || !Net)
	{
		return;
	}
	AEIUnit* Hero = Party[0];
	AEIUnit* Comp = Party[1];
	const ei::Database* Db = UEIGameDataSubsystem::Db(this);
	auto After = [&S](float Seconds) { S.StageAt = S.Clock + Seconds; ++S.Stage; };
	switch (S.Stage)
	{
	case 0:
	{
		// The camp: read-only in the field, open on the map; the charge stays on the item.
		const FString Item = TEXT("cheat dagger.bronze|weak{it}@2.5~4.0");
		GS->Bag.FindOrAdd(Item) += 1;
		const int32 WeaponsBefore = Hero->Weapons.Num();
		S.Say(TEXT("progress_camp_field_available"), Camp->CampAvailable() ? TEXT("yes") : TEXT("no"));
		Camp->Press(Item, TEXT("bag"));
		S.Say(TEXT("progress_camp_field_press"), Camp->LastPress);
		S.Num(TEXT("progress_camp_field_weapons_delta"), Hero->Weapons.Num() - WeaponsBefore);
		Mode->OpenTravelMap(S.Edge);
		S.Say(TEXT("progress_camp_map_open"), Mode->TravelMap && Mode->TravelMap->IsOpen() ? TEXT("yes") : TEXT("no"));
		S.Say(TEXT("progress_camp_map_available"), Camp->CampAvailable() ? TEXT("yes") : TEXT("no"));
		const AEIUnit* Who = Camp->Hero();
		AEIUnit* U = const_cast<AEIUnit*>(Who);
		const int32 Before = U ? U->Weapons.Num() : 0;
		Camp->Press(Item, TEXT("bag"));
		S.Say(TEXT("progress_camp_map_press"), Camp->LastPress);
		if (U)
		{
			S.Num(TEXT("progress_camp_map_weapons_delta"), U->Weapons.Num() - Before);
			const int32 At = U->Weapons.Num() - 1;
			S.Say(TEXT("progress_camp_worn_entry"), U->Weapons.IsValidIndex(At) ? U->Weapons[At] : FString());
			S.Num(TEXT("progress_camp_worn_wear"), U->WeaponWear.IsValidIndex(At) ? U->WeaponWear[At] : -1.0f);
			if (U->Weapons.IsValidIndex(At))
			{
				const FString Worn = U->Weapons[At];
				Camp->Press(Worn, TEXT("top"));
				S.Say(TEXT("progress_camp_unequip_press"), Camp->LastPress);
				S.Num(TEXT("progress_camp_unequip_weapons_delta"), U->Weapons.Num() - Before);
				S.Say(TEXT("progress_camp_back_in_bag"), GS->Bag.Contains(Item) ? Item : FString());
			}
		}
		if (Mode->TravelMap)
		{
			Mode->TravelMap->Close();
		}
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			PC->SetPause(false);
		}
		GS->Bag.Remove(Item);
		S.Say(TEXT("progress_camp_after_map_available"), Camp->CampAvailable() ? TEXT("yes") : TEXT("no"));
		After(0.3f);
		break;
	}
	case 1:
	{
		// A kill on a lasting spell's later strike pays the owner's party.
		AEIUnit* Foe = ProgressPick(S, Hero, 0);
		if (!Foe)
		{
			S.Stage = -1;
			break;
		}
		S.Foe = Foe;
		Foe->Stats.Armour.Init(0.0f, Foe->Stats.Armour.Num());
		S.Say(TEXT("progress_fog_target"), Foe->Prototype);
		S.Strikes = LastingStrikes;
		S.OwnerOnly = LastingOwnerOnly;
		Apply(Hero, TEXT("acid_fog"), nullptr, Foe->GetActorLocation());
		After(0.0f);
		break;
	}
	case 2:
	{
		AEIUnit* Foe = S.Foe.Get();
		if (!Foe || !Foe->IsAlive())
		{
			S.Say(TEXT("progress_fog_error"), TEXT("target gone before its later strike"));
			After(0.0f);
			break;
		}
		if (LastingOwnerOnly > S.OwnerOnly || LastingStrikes == S.Strikes)
		{
			S.OwnerOnly = LastingOwnerOnly;
			S.StageAt = S.Clock;
			break;
		}
		// The first strike landed: the next ones name no attacker. Almost dead now.
		FEISpellDamageEvent Wound;
		Foe->TakeDamage(FMath::Max(Foe->HP - 0.55f, 0.0f), Wound, nullptr, nullptr);  // dying at 0.5
		S.XpBefore = ProgressXp(Party);
		S.Num(TEXT("progress_fog_kill_experience"), Foe->Stats.KillExperience);
		S.Say(TEXT("progress_fog_alive_before_strike"), Foe->IsAlive() ? TEXT("yes") : TEXT("no"));
		S.OwnerOnly = LastingOwnerOnly;
		// Hold it on the spot for the later strike.
		After(0.0f);
		break;
	}
	case 3:
	{
		AEIUnit* Foe = S.Foe.Get();
		if (Foe && Foe->IsAlive() && S.Clock < S.StageAt + 4.0f && LastingOwnerOnly < S.OwnerOnly + 2)
		{
			Foe->SetActorLocation(FVector(Foe->GetActorLocation()));
			return;
		}
		S.Num(TEXT("progress_fog_owner_only_strikes"), LastingOwnerOnly - S.OwnerOnly);
		S.Say(TEXT("progress_fog_target_dead"), !Foe || !Foe->IsAlive() ? TEXT("yes") : TEXT("no"));
		S.Num(TEXT("progress_fog_party_xp_gain"), ProgressXp(Party) - S.XpBefore);
		After(0.3f);
		break;
	}
	case 4:
	{
		// A dead caster's fog: credit and filter go on.
		AEIUnit* Foe = ProgressPick(S, Hero, 2);
		if (!Foe)
		{
			Foe = ProgressPick(S, Hero, 0);
		}
		if (!Foe)
		{
			S.Stage = -1;
			break;
		}
		S.Foe = Foe;
		Foe->Stats.Armour.Init(0.0f, Foe->Stats.Armour.Num());
		S.Say(TEXT("progress_dead_caster_target"), Foe->Prototype);
		S.Strikes = LastingStrikes;
		S.Num(TEXT("progress_limits_roster_before"), Camp->Roster().Num());
		// A friend in the fog: the fe rune (only the caster's enemies) spares it.
		Party[2]->SetActorLocation(Foe->GetActorLocation() + FVector(120.0, 0.0, 0.0));
		Apply(Comp, TEXT("acid_fog{fe}"), nullptr, Foe->GetActorLocation());
		After(0.0f);
		break;
	}
	case 5:
	{
		AEIUnit* Foe = S.Foe.Get();
		if (LastingStrikes == S.Strikes)
		{
			S.StageAt = S.Clock;
			break;
		}
		Comp->Kill(ei::anim::BlowSide::Front);
		S.Num(TEXT("progress_limits_roster_after"), Camp->Roster().Num());
		S.Num(TEXT("progress_limits_heroes_after"), Camp->Heroes().Num());
		S.Say(TEXT("progress_dead_caster_shares"), Comp->SharesExperience() ? TEXT("yes") : TEXT("no"));
		S.Strikes = LastingStrikes;
		S.Struck = LastingStruck;
		ProgressStruck.Reset();
		S.Say(TEXT("progress_dead_caster_friend"), Party[2]->Prototype);
		S.Num(TEXT("progress_dead_caster_friend_hp_before"), Party[2]->HP);
		S.XpBefore = ProgressXp(Party);
		S.Num(TEXT("progress_dead_caster_comp_xp_before"), Comp->TotalExperience);
		S.Num(TEXT("progress_dead_caster_hero_xp_before"), Hero->TotalExperience);
		if (Foe && Foe->IsAlive())
		{
			FEISpellDamageEvent Wound;
			Foe->TakeDamage(FMath::Max(Foe->HP - 0.55f, 0.0f), Wound, nullptr, nullptr);
			S.Num(TEXT("progress_dead_caster_kill_experience"), Foe->Stats.KillExperience);
			S.Say(TEXT("progress_dead_caster_alive_before_strike"), Foe->IsAlive() ? TEXT("yes") : TEXT("no"));
		}
		After(0.0f);
		break;
	}
	case 6:
	{
		AEIUnit* Foe = S.Foe.Get();
		if (LastingStrikes < S.Strikes + 3 && S.Clock < S.StageAt + 4.0f)
		{
			return;
		}
		S.Num(TEXT("progress_dead_caster_strikes"), LastingStrikes - S.Strikes);
		S.Num(TEXT("progress_dead_caster_struck"), LastingStruck - S.Struck);
		S.Say(TEXT("progress_dead_caster_struck_units"), FString::Join(ProgressStruck, TEXT(",")));
		S.Num(TEXT("progress_dead_caster_friend_hp_after"), Party[2]->HP);
		S.Say(TEXT("progress_dead_caster_target_dead"), !Foe || !Foe->IsAlive() ? TEXT("yes") : TEXT("no"));
		S.Num(TEXT("progress_dead_caster_hero_xp_after"), Hero->TotalExperience);
		S.Num(TEXT("progress_dead_caster_comp_xp_after"), Comp->TotalExperience);
		After(0.1f);
		break;
	}
	case 7:
	{
		// A later strike with no attacker: no hit clip, hate or answer, a call for help.
		AEIUnit* T = ProgressPick(S, Hero, 1);
		// One standing free and not at odds with the party yet.
		for (int32 I = 0; I < 12 && T; ++I)
		{
			const AEIUnitAI* Free = Cast<AEIUnitAI>(T->GetController());
			if (!T->InAction() && Free && !Free->HatesSide(Hero->Side))
			{
				break;
			}
			T = ProgressPick(S, Hero, 1);
		}
		S.Say(TEXT("progress_owner_only_target"), T ? T->Prototype : FString());
		if (T)
		{
			AEIUnitAI* AI = Cast<AEIUnitAI>(T->GetController());
			const int32 Calls = Net->HelpCalls;
			S.Say(TEXT("progress_owner_only_action_before"), T->InAction() ? TEXT("yes") : TEXT("no"));
			S.Say(TEXT("progress_owner_only_hates_before"), AI && AI->HatesSide(Hero->Side) ? TEXT("yes") : TEXT("no"));
			FEISpellDamageEvent Event;
			Event.bOwnerOnly = true;
			Event.Type = 4;
			T->TakeDamage(0.01f, Event, nullptr, Hero);
			S.Say(TEXT("progress_owner_only_action"), T->InAction() ? TEXT("yes") : TEXT("no"));
			S.Say(TEXT("progress_owner_only_hates"), AI && AI->HatesSide(Hero->Side) ? TEXT("yes") : TEXT("no"));
			S.Num(TEXT("progress_owner_only_help_calls"), Net->HelpCalls - Calls);
		}
		After(0.1f);
		break;
	}
	case 8:
	{
		// A debuff provokes; a helpful effect does not.
		AEIUnit* T = ProgressPick(S, Hero, 1);
		S.Say(TEXT("progress_provoke_target"), T ? T->Prototype : FString());
		if (T)
		{
			AEIUnitAI* AI = Cast<AEIUnitAI>(T->GetController());
			S.Num(TEXT("progress_provoke_relation"), T->RelationToSide(Hero->Side));
			S.Say(TEXT("progress_provoke_hates_before"), AI && AI->HatesSide(Hero->Side) ? TEXT("yes") : TEXT("no"));
			const int32 Before = Provoked;
			CastUnit(Hero, TEXT("speed"), T, T->GetActorLocation());
			S.Num(TEXT("progress_provoke_speed"), Provoked - Before);
			S.Say(TEXT("progress_provoke_hates_speed"), AI && AI->HatesSide(Hero->Side) ? TEXT("yes") : TEXT("no"));
			CastUnit(Hero, TEXT("weak"), T, T->GetActorLocation());
			S.Num(TEXT("progress_provoke_weak"), Provoked - Before);
			S.Say(TEXT("progress_provoke_hates_weak"), AI && AI->HatesSide(Hero->Side) ? TEXT("yes") : TEXT("no"));
		}
		After(0.1f);
		break;
	}
	case 9:
	{
		// A failed theft: the mark only, none between diplomacy enemies.
		AEIUnit* Neutral = ProgressPick(S, Hero, 1);
		AEIUnit* Enemy = ProgressPick(S, Hero, 2);
		const float Skill = Hero->Stats.StealValue;
		Hero->Stats.StealValue = 0.0f;
		if (Neutral)
		{
			Neutral->Stats.StealValue = 1000.0f;
			const AEIUnitAI* AI = Cast<AEIUnitAI>(Neutral->GetController());
			S.Say(TEXT("progress_theft_neutral"), Neutral->Prototype);
			GS->TakeTheft(Hero, Neutral);
			S.Say(TEXT("progress_theft_neutral_hates"), AI && AI->HatesSide(Hero->Side) ? TEXT("yes") : TEXT("no"));
		}
		if (Enemy)
		{
			Enemy->Stats.StealValue = 1000.0f;
			const AEIUnitAI* AI = Cast<AEIUnitAI>(Enemy->GetController());
			S.Say(TEXT("progress_theft_enemy"), Enemy->Prototype);
			const bool bBefore = AI && AI->HatesSide(Hero->Side);
			GS->TakeTheft(Hero, Enemy);
			S.Say(TEXT("progress_theft_enemy_new_hate"), AI && AI->HatesSide(Hero->Side) && !bBefore ? TEXT("yes") : TEXT("no"));
		}
		Hero->Stats.StealValue = Skill;
		After(0.1f);
		break;
	}
	case 10:
	{
		// A robbed corpse stays lootable, gives nothing, and goes on the click.
		AEIUnit* T = ProgressPick(S, Hero, 0);
		S.Say(TEXT("progress_robbed_target"), T ? T->Prototype : FString());
		if (T)
		{
			const float Skill = Hero->Stats.StealValue;
			Hero->Stats.StealValue = 1000.0f;
			T->Stats.StealValue = 0.0f;
			for (int32 I = 0; I < 8 && !T->bLooted; ++I)
			{
				GS->TakeTheft(Hero, T);
			}
			Hero->Stats.StealValue = Skill;
			S.Say(TEXT("progress_robbed_looted"), T->bLooted ? TEXT("yes") : TEXT("no"));
			T->Kill(ei::anim::BlowSide::Front);
			S.Say(TEXT("progress_robbed_lootable"), T->IsLootable() ? TEXT("yes") : TEXT("no"));
			const int32 Got = GS->CorpsesLooted, Items = GS->ItemsLooted;
			GS->TakeLoot(Hero, T);
			S.Num(TEXT("progress_robbed_corpses_looted"), GS->CorpsesLooted - Got);
			S.Num(TEXT("progress_robbed_items"), GS->ItemsLooted - Items);
		}
		After(0.1f);
		break;
	}
	case 11:
	{
		// Field of vision: the overlay follows what the target sees.
		AEIUnit* T = ProgressPick(S, Hero, 0);
		S.Say(TEXT("progress_vision_target"), T ? T->Prototype : FString());
		S.Foe = T;
		if (T && Db)
		{
			const ei::spells::Spell Fog = ei::spells::parse(*Db, "vision_fog");
			S.Num(TEXT("progress_vision_duration_ticks"), Fog.duration);
			if (AEICameraPawn* Cam = Cast<AEICameraPawn>(World->GetFirstPlayerController()->GetPawn()))
			{
				Cam->Follow(nullptr);
				Cam->Focus(T->GetActorLocation());
				Cam->SetDistance(1800.0f);
			}
			CastUnit(Hero, TEXT("vision_fog"), T, T->GetActorLocation());
			S.Num(TEXT("progress_vision_started"), VisionFogsStarted);
		}
		After(1.0f);
		break;
	}
	case 12:
	{
		S.Num(TEXT("progress_vision_cells"), VisionFogCells);
		if (const FVisionFogState* VisionFogHost = VisionFogs.Find(0); VisionFogHost && VisionFogHost->Mesh.IsValid())
		{
			const FBox Box = VisionFogHost->Mesh->Bounds.GetBox();
			S.Say(TEXT("progress_vision_bounds"), Box.ToString());
			S.Say(TEXT("progress_vision_material"), VisionFogHost->Mesh->GetMaterial(0) ? VisionFogHost->Mesh->GetMaterial(0)->GetPathName() : FString());
			if (const AEIUnit* T = S.Foe.Get())
			{
				S.Say(TEXT("progress_vision_target_at"), T->GetActorLocation().ToString());
			}
		}
		FString Log;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log))
		{
			FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(Log, false) + TEXT("-vision.png"), false, false);
		}
		After(0.5f);
		break;
	}
	case 13:
		if (AEIUnit* T = S.Foe.Get())
		{
			T->Kill(ei::anim::BlowSide::Front);  // the target's death ends it
		}
		After(0.5f);
		break;
	case 14:
		S.Num(TEXT("progress_vision_cells_after_target_death"), VisionFogCells);
		S.Num(TEXT("progress_vision_ended"), VisionFogsEnded);
		S.Say(TEXT("progress_done"), TEXT("yes"));
		S.Stage = -1;
		break;
	default:
		S.Stage = -1;
		break;
	}
}

void UEISpellSubsystem::ProgressFields(FJsonObject& J) const
{
	if (const UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("traps_awake"), Traps->AwakeCount());
		J.SetNumberField(TEXT("traps_total"), Traps->Count());
	}
	J.SetNumberField(TEXT("spells_provoked"), Provoked);
	J.SetNumberField(TEXT("spells_vision_fogs"), VisionFogsStarted);
	J.SetNumberField(TEXT("spells_vision_fog_peak_cells"), VisionFogPeakCells);
	if (Progress.IsValid())
	{
		J.SetNumberField(TEXT("progress_stage"), Progress->Stage);
		for (const TPair<FString, FString>& T : Progress->Text)
		{
			J.SetStringField(T.Key, T.Value);
		}
		for (const TPair<FString, double>& N : Progress->Numbers)
		{
			J.SetNumberField(N.Key, N.Value);
		}
	}
}
