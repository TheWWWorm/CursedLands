#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-a21dc30: a unit's load is game.exe's CUnit total (0x5307b0, read by the stat refresh 0x524560 against the
// capacity for running): its 4 weapon, 4 belt, 8 spell and 7 armour slots, each item's weight once. A belt stack's
// count (item +0x48) is never read, and every spell is a spell container in a spell slot. Ours multiplied a belt stack
// by its count and left the spells out, so five potions in one slot weighed five and a caster's scrolls nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIUnitLoadTest, "CursedLands.Campaign.Items.LoadCountsSlotsOnce",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIUnitLoadTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
			{
				GI = Context.World()->GetGameInstance();
				Db = Data->Game().db.get();
				break;
			}
	if (!TestTrue(TEXT("base campaign data"), GI && Db)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	const float Potion = ei::play::itemWeight(*Db, "tiny potion 2");
	const float Container = ei::play::itemWeight(*Db, "spell container");
	if (!TestTrue(TEXT("stock weights"), Potion > 0.0f && Container > 0.0f)) return false;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
	AEIUnit* Monster = World->SpawnActor<AEIUnit>(FVector(500, 0, 200), FRotator::ZeroRotator, Spawn);
	if (!TestTrue(TEXT("units"), Hero && Monster)) return false;

	Hero->bPlayerUnit = true;
	Hero->QuickItems = {TEXT("tiny potion 2 [5]")};
	Hero->RefreshLoad();
	TestEqual(TEXT("five potions in one belt slot weigh one potion (before: five)"), Hero->Stats.Load, Potion);
	Hero->Spells = {TEXT("fireball"), TEXT("lightning")};
	Hero->RefreshLoad();
	TestEqual(TEXT("each spell adds its spell container"), Hero->Stats.Load, Potion + 2.0f * Container);
	Hero->Spells.Reset();
	Hero->Stats.ProtoSpells = {TEXT("healing")};
	Hero->RefreshLoad();
	TestEqual(TEXT("a party unit holds its own spells, not its prototype's"), Hero->Stats.Load, Potion);

	Monster->Stats.ProtoSpells = {TEXT("fireball"), TEXT("acid_ray"), TEXT("healing")};
	Monster->RefreshLoad();
	TestEqual(TEXT("a monster holds its prototype's spells"), Monster->Stats.Load, 3.0f * Container);
	return !HasAnyErrors();
}

// GAP-2834760: a refused spell says what is missing (spell_slots.gd use with Spells.unmet): "<School>: 0 of 6 needed." and
// "Stamina: 7 of 8 needed.", under the titles of the game's own "perk <skill>" texts.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellLackTest, "CursedLands.Campaign.Combat.RefusedSpellNamesWhatIsMissing",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellLackTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands") && Open->Game().db)
			{
				GI = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("base campaign data"), GI && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>();
	AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>();
	if (!TestTrue(TEXT("a hero, the field's state and the seat"), Hero && GS && PC)) return false;
	World->SetGameState(GS);

	// Intelligence 25: the school's knowledge is the skill itself and a cast costs the spell's own mana.
	const FString Spell = TEXT("fireball");
	const ei::spells::Spell Stock = ei::spells::parse(*Data->Game().db, "fireball");
	const int32 NeedSkill = FMath::CeilToInt(float(Stock.complex)), NeedMana = int32(Stock.mana);
	if (!TestTrue(TEXT("the stock fireball asks for elemental magic and stamina"), Stock.proto && Stock.subtype == "fire" && NeedSkill > 1 && NeedMana > 1)) return false;
	const auto Line = [Data](const TCHAR* Key, int32 Have, int32 Need)
	{
		TArray<FString> Rows;
		Data->TextLine(Key).ParseIntoArrayLines(Rows);
		FString Text = EIText::T(TEXT("%s: %d of %d needed.")).Replace(TEXT("%s"), Rows.IsEmpty() ? TEXT("") : *Rows[0].TrimStartAndEnd());
		int32 At = Text.Find(TEXT("%d"));
		Text = Text.Left(At) + FString::FromInt(Have) + Text.Mid(At + 2);
		At = Text.Find(TEXT("%d"));
		return Text.Left(At) + FString::FromInt(Need) + Text.Mid(At + 2);
	};
	if (!TestFalse(TEXT("the game names the school"), Data->TextLine(TEXT("perk elemental")).IsEmpty())
		|| !TestFalse(TEXT("and the stamina"), Data->TextLine(TEXT("perk mana")).IsEmpty())) return false;
	Hero->bPlayerUnit = true;
	Hero->Prototype = TEXT("Human Hero");
	Hero->Skills = {0, 0, 0, 1, 0, 0};  // melee, archery, science, elemental, sense, astral
	Hero->Spells = {Spell};
	Hero->Stats.Intel = 25.0f;
	Hero->Stats.MaxMana = 100000.0f;
	const FString Skill = Line(TEXT("perk elemental"), 1, NeedSkill);
	TestFalse(TEXT("the hero cannot use the spell"), Hero->CanUseSpell(Spell));
	TestEqual(TEXT("too little elemental magic"), Hero->SpellLack(Spell), Skill);
	Hero->Stats.MaxMana = float(NeedMana - 1);
	const FString Stamina = Line(TEXT("perk mana"), NeedMana - 1, NeedMana);
	TestEqual(TEXT("and too little stamina: both, the skill first"), Hero->SpellLack(Spell), Skill + TEXT(" ") + Stamina);
	Hero->Skills[3] = 100;
	TestEqual(TEXT("the stamina alone"), Hero->SpellLack(Spell), Stamina);
	// The refused press says it in the seat's log (before: only that the requirements are not met).
	PC->FieldSpellRefused(Spell, Hero->SpellNeeds(Spell));
	TestTrue(TEXT("the refusal's message names what is missing"),
		GS->Messages.Num() == 1 && GS->Messages[0].Text.EndsWith(EIText::T(TEXT("Spell requirements are not met.")) + TEXT(" ") + Stamina));
	TestTrue(TEXT("a refused spell stays with the player who pressed it after a reload"),
		GS->Messages.Num() == 1 && !GS->Messages[0].Source.IsShared());
	Hero->Stats.MaxMana = float(NeedMana);
	TestTrue(TEXT("nothing is missing once both are met"), Hero->CanUseSpell(Spell) && Hero->SpellLack(Spell).IsEmpty());
	return !HasAnyErrors();
}
#endif
