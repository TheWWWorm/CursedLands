#if WITH_DEV_AUTOMATION_TESTS
// AUD-e6c8893: the original's Attributes view ends a party hero's lines with its current experience in a network game
// (FUN_00647000, Godot unit_panel.gd); the port had no such row, the host's local hero included. The row is in the
// details every seat draws (EIBuildPanelDetails, AEIHUD::DrawPanelDetails), so a guest shows it the same way.
#include "EICoopFrontend.h"
#include "EICoopGuestTypes.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIFormats_audio.h"
#include "EIUnit.h"
#include "EIUnitPanelDetails.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPanelExperienceTest, "CursedLands.Coop.Panel.NetworkExperienceRow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPanelExperienceTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEICoopFrontend* Coop = GI->GetSubsystem<UEICoopFrontend>();
	if (!TestNotNull(TEXT("the co-op frontend"), Coop) || !TestFalse(TEXT("no session running"), Coop->InGame())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {Coop->SetInGameForTest(false); World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!Data || !Data->IsOpen())
	{
		AddWarning(TEXT("no game data: the panel's lines are not drawn here"));
		return true;
	}
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIHUD* Hud = World->SpawnActor<AEIHUD>(Spawn);
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(Spawn);
	AEIUnit* Stranger = World->SpawnActor<AEIUnit>(Spawn);
	if (!TestTrue(TEXT("a HUD and two units"), Hud && Hero && Stranger)) return false;
	Hero->bPlayerUnit = true;
	Hero->Experience = 1234.6f;
	if (!TestTrue(TEXT("a party hero"), Hero->IsPartyHero())) return false;
	Hud->Panel.view = ei::hud::PanelTab::Attributes;
	FString Label = Data->TextLine(TEXT("string camp_current_exp"));
	if (Label.IsEmpty()) Label = TEXT("camp_current_exp");  // DrawPanelDetails' fallback: the key's word
	const auto Row = [&](const AEIUnit& Unit, bool bParty)
	{
		TArray<FString> Drawn;
		const auto Paint = [&Drawn](const ei::hud::Rect&, const FString& S, FLinearColor, bool, bool) { if (!S.IsEmpty()) Drawn.Add(S); };
		Hud->DrawPanelDetails(EIBuildPanelDetails(Unit, bParty), bParty, false, *Data, 1.0f, Paint);
		const FString* Found = Drawn.FindByPredicate([&](const FString& S) { return S.StartsWith(Label); });
		return Found ? *Found : FString();
	};
	TestTrue(TEXT("solo: no experience row"), Row(*Hero, true).IsEmpty());
	Coop->SetInGameForTest(true);
	// Before: no row in a network game either.
	TestEqual(TEXT("a network game: the hero's unspent experience"), Row(*Hero, true), FString::Printf(TEXT("%s %d"), *Label, 1234));
	Hero->Experience = 34.0f;  // spent at the camp
	TestEqual(TEXT("it follows the unspent pool"), Row(*Hero, true), FString::Printf(TEXT("%s %d"), *Label, 34));
	TestTrue(TEXT("not for a unit outside the party"), Row(*Stranger, false).IsEmpty());
	return !HasAnyErrors();
}

// PAR-7d9c4ba: a hero's level grows with its total experience (CUnitServer::Level 0x556760); the consider line
// (0x647000) and the "too strong" acknowledgement (0x637150) compare a unit's level with it. Before, every party unit
// was level 1: a level 9 monster read "consider_more8" and drew the big-attack line for a hero of 100000 experience.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPanelHeroLevelTest, "CursedLands.Coop.Panel.ConsiderHeroLevel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPanelHeroLevelTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!TestTrue(TEXT("game data"), Data && Data->IsOpen())) return false;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIHUD* Hud = World->SpawnActor<AEIHUD>(Spawn);
	AEIUnit* Hero = World->SpawnActor<AEIUnit>(Spawn);
	AEIUnit* Monster = World->SpawnActor<AEIUnit>(Spawn);
	if (!TestTrue(TEXT("a HUD and two units"), Hud && Hero && Monster)) return false;
	Hero->bPlayerUnit = true;
	Monster->Stats.BaseLevel = 9;
	Hud->Panel.view = ei::hud::PanelTab::Attributes;
	const auto Consider = [&]()
	{
		TArray<FString> Drawn;
		const auto Paint = [&Drawn](const ei::hud::Rect&, const FString& S, FLinearColor, bool, bool) { if (!S.IsEmpty()) Drawn.Add(S); };
		const FEICoopPanelDetails Details = EIBuildPanelDetails(*Monster, false, Hero);
		Hud->DrawPanelDetails(Details, false, true, *Data, 1.0f, Paint);
		return Drawn;
	};
	const auto Shows = [&](const TCHAR* Key)
	{
		FString Line = Data->TextLine(Key);
		if (Line.IsEmpty()) Line = FString(Key).RightChop(7);
		return Consider().ContainsByPredicate([&](const FString& S) { return S.EndsWith(Line); });
	};
	Hero->TotalExperience = 271.0f;
	TestEqual(TEXT("a fresh hero is level 1"), Hero->Level(), 1);
	TestTrue(TEXT("a level 9 monster is 8 above it"), Shows(TEXT("string consider_more8")));
	TestTrue(TEXT("and too strong to attack without the warning"), ei::acks::bigAttack(Monster->Level(), Hero->Level()));
	Hero->TotalExperience = 100000.0f;
	TestEqual(TEXT("100000 experience is level 13"), Hero->Level(), 13);
	TestTrue(TEXT("the monster is now 4 below (before: still 8 above)"), Shows(TEXT("string consider_less4")));
	TestFalse(TEXT("and no longer too strong (before: the warning)"), ei::acks::bigAttack(Monster->Level(), Hero->Level()));
	TestEqual(TEXT("a monster keeps its prototype's level"), Monster->Level(), 9);
	return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPanelMoveKindTest, "CursedLands.Coop.Panel.SpeedMoveKind",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

// PAR-f3da802: the Speed line names the race's locomotion as the original does (0x647000: "move_<kind - 1>" when the
// kind is over 1): a flier "(Levitates)", a rooted unit "(Stands)", a walker nothing. Before: move_3 "(Flies)" by
// altitude and nothing for a rooted unit. Every seat draws these details.
bool FEIPanelMoveKindTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance(); break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!TestTrue(TEXT("game data"), Data && Data->IsOpen())) return false;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIHUD* Hud = World->SpawnActor<AEIHUD>(Spawn);
	AEIUnit* Unit = World->SpawnActor<AEIUnit>(Spawn);
	if (!TestTrue(TEXT("a HUD and a unit"), Hud && Unit)) return false;
	Hud->Panel.view = ei::hud::PanelTab::Attributes;
	FString Label = Data->TextLine(TEXT("string infounit_2"));
	if (Label.IsEmpty()) Label = TEXT("infounit_2");
	const auto Speed = [&]()
	{
		TArray<FString> Drawn;
		const auto Paint = [&Drawn](const ei::hud::Rect&, const FString& S, FLinearColor, bool, bool) { if (!S.IsEmpty()) Drawn.Add(S); };
		Hud->DrawPanelDetails(EIBuildPanelDetails(*Unit, false), false, false, *Data, 1.0f, Paint);
		const FString* Found = Drawn.FindByPredicate([&](const FString& S) { return S.StartsWith(Label); });
		return Found ? *Found : FString();
	};
	const auto Word = [&](const TCHAR* Key)
	{
		const FString Line = Data->TextLine(Key);
		return Line.IsEmpty() ? FString(Key).RightChop(7) : Line;
	};
	Unit->Stats.Locomotion = 1;
	const FString Walker = Speed();
	TestFalse(TEXT("a speed line"), Walker.IsEmpty());
	TestFalse(TEXT("a walker has no suffix"), Walker.EndsWith(TEXT(")")));
	Unit->Stats.Locomotion = 2;
	Unit->Stats.Altitude = 0.0f;
	TestTrue(TEXT("a flier levitates (move_1; before: nothing without altitude, move_3 with it)"), Speed().EndsWith(Word(TEXT("string move_1"))));
	Unit->Stats.Altitude = 300.0f;
	TestTrue(TEXT("whatever its altitude"), Speed().EndsWith(Word(TEXT("string move_1"))));
	Unit->Stats.Locomotion = 3;
	Unit->Stats.Altitude = 0.0f;
	TestTrue(TEXT("a rooted unit stands (move_2; before: nothing)"), Speed().EndsWith(Word(TEXT("string move_2"))));
	return !HasAnyErrors();
}

#endif
