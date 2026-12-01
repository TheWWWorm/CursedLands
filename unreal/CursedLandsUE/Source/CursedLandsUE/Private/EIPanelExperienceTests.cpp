#if WITH_DEV_AUTOMATION_TESTS
// AUD-e6c8893: the original's Attributes view ends a party hero's lines with its current experience in a network game
// (FUN_00647000, Godot unit_panel.gd); the port had no such row, the host's local hero included. The row is in the
// details every seat draws (EIBuildPanelDetails, AEIHUD::DrawPanelDetails), so a guest shows it the same way.
#include "EICoopFrontend.h"
#include "EICoopGuestTypes.h"
#include "EIGameData.h"
#include "EIHUD.h"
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
#endif
