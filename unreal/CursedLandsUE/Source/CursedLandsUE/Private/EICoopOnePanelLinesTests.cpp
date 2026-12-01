#if WITH_DEV_AUTOMATION_TESTS
// CL-514: the unit panel's own lines (name, the parts view's labels, health and stamina) were written twice, in the
// host's DrawUnitPanel and the guest's DrawCoopPanel. The guest truncated the health (12.6 HP showed 12, the host's
// shown_hp 13) and drew no part label the text table lacked. Both now hand their unit's facts to AEIHUD::DrawPanelLines.
#include "EIGameData.h"
#include "EICoopGuestTypes.h"
#include "EIFormats_spells.h"
#include "EIUnit.h"
#include "EIUnitPanelDetails.h"
#include "EIHUD.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOnePanelLinesTest, "CursedLands.Coop.Architecture.OnePanelLines",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopOnePanelLinesTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIHUD* Hud = World->SpawnActor<AEIHUD>(Spawn);
	if (!TestNotNull(TEXT("a HUD"), Hud)) return false;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);

	TArray<FString> Drawn;
	const auto Paint = [&Drawn](const ei::hud::Rect&, const FString& S, FLinearColor, bool, bool) { if (!S.IsEmpty()) Drawn.Add(S); };
	AEIHUD::FPanelLines Lines;
	Lines.Name = TEXT("Zak");
	Lines.Health = 12.6f;
	Lines.Stamina = 7.9f;
	Lines.bParty = true;
	Hud->Panel.view = ei::hud::PanelTab::General;
	Hud->DrawPanelLines(Lines, Data, Paint);
	TestTrue(TEXT("the name"), Drawn.Contains(TEXT("Zak")));
	TestTrue(TEXT("12.6 HP shows 13 on every seat (shown_hp; before: a guest showed 12)"), Drawn.Contains(TEXT("13")) && !Drawn.Contains(TEXT("12")));
	TestTrue(TEXT("the party's stamina, whole"), Drawn.Contains(TEXT("7")));
	Drawn.Reset();
	Lines.bParty = false;
	Lines.Health = -3.0f;
	Hud->DrawPanelLines(Lines, Data, Paint);
	TestTrue(TEXT("no stamina outside the party; no negative health"), Drawn.Num() == 2 && Drawn.Contains(TEXT("0")));

	// The parts view: each present part labelled from the text table, else the key's own word.
	Drawn.Reset();
	Hud->Panel.view = ei::hud::PanelTab::Parts;
	Lines.bParts = true;
	Lines.PartState[0] = 2;Lines.PartType[0] = 0;
	Lines.PartState[1] = 1;Lines.PartType[1] = 3;Lines.PartLost[1] = true;
	Hud->DrawPanelLines(Lines, Data, Paint);
	if (Data && Data->IsOpen())
		TestEqual(TEXT("two part labels, the name and the health"), Drawn.Num(), 4);
	else
		AddWarning(TEXT("no game data: the part labels are not drawn here"));
	Drawn.Reset();
	Hud->Panel.view = ei::hud::PanelTab::Attributes;
	Hud->DrawPanelLines(Lines, Data, Paint);
	TestTrue(TEXT("a details tab: only the name"), Drawn.Num() == 1 && Drawn[0] == TEXT("Zak"));
	// The details every seat's panel draws (EIBuildPanelDetails; DrawPanel): every running effect for the icons and
	// the count for the effects view's mark. Before, they stopped at six, so a guest showed six icons and no mark.
	if (!Data || !Data->IsOpen() || !Data->Game().db)
	{
		AddWarning(TEXT("no game data: the effects are not built here"));
		return !HasAnyErrors();
	}
	AEIUnit* Unit = World->SpawnActor<AEIUnit>(Spawn);
	if (!TestNotNull(TEXT("a unit"), Unit)) return false;
	int32 Running = 0;
	for (const char* Code : {"strength", "speed", "regeneration", "eagle_sight", "invisibility", "vision", "clairvoyence",
		"detect_life", "fear", "blindness"})
		if (ei::spells::parse(*Data->Game().db, Code).proto) {Unit->Buffs[Code].ticks = 300;++Running;}
	if (!TestTrue(TEXT("more than six effects to run"), Running > 6)) return false;
	const FEICoopPanelDetails Details = EIBuildPanelDetails(*Unit, true);
	TestEqual(TEXT("every running effect for the icons (before: six)"), Details.Effects.Num(), Running);
	TestEqual(TEXT("the effects view counts them all"), Details.EffectCount, Running);
	FEICoopPanelDetails Sent = Details;
	Sent.Entity = Sent.Epoch = Sent.Baseline = 1;
	TestTrue(TEXT("the details a guest receives stay valid"), Sent.IsValid());
	return !HasAnyErrors();
}
#endif
