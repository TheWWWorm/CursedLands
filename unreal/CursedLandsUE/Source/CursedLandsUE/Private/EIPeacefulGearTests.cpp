// Port audit AUD-d1e0c1b: the gear planner can draw a peaceful figure (no helmet layer, no weapon), but field setup
// never asked for it; only a bust preview set the flag. unit.gd peaceful_gear asks for it for a player's own hero in a
// briefing village (village605da0), not for a hire or an authored unit; the inventory is unchanged. The host's figure
// decides, and a guest's replica draws the same look from the view the host sends.
#include "EICoopReplica.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EICoopViewWire.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPeacefulVillageGearTest, "CursedLands.Campaign.Village.PeacefulGear",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIPeacefulVillageGearTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance())
			{
				GI = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("open game data"), Data && Data->IsOpen())) return false;
	const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("the protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestNotNull(TEXT("the zone's daylight record"), Day)) return false;
	Day->Zone.type = "game";

	AEIUnit* Hero = World->SpawnActor<AEIUnit>();
	if (!TestNotNull(TEXT("a hero"), Hero)) return false;
	Hero->Prototype = TEXT("Human Hero");
	Hero->ApplyStats(Stats);
	FEIUnitSpawn Look;
	Look.Prototype = Hero->Prototype;
	Look.Template = Stats.Figure;
	Look.Complexion = Stats.Complexion;
	if (!TestTrue(TEXT("the hero's figure"), Hero->SetupGear(Look))) return false;
	// The party's flags are set after its spawn (SpawnUnit, then the deployment): the next tick's refresh follows them.
	Hero->bPlayerUnit = true;
	Hero->MercNumber = -1;
	Hero->RefreshPeacefulGear();
	TestFalse(TEXT("a hero in a game zone wears its gear"), Hero->Figure->bPeacefulGear);
	const TArray<FString> Armors = Hero->Armors, Weapons = Hero->Weapons;

	Day->Zone.type = "brief";
	TestTrue(TEXT("a player's own hero in a briefing village is peaceful"), Hero->PeacefulGear());
	Hero->RefreshPeacefulGear();
	TestTrue(TEXT("its figure is rebuilt peaceful"), Hero->Figure->bPeacefulGear);
	TestTrue(TEXT("the inventory is unchanged"), Hero->Armors == Armors && Hero->Weapons == Weapons);

	// A guest's seat: the view the host sends carries the look, and the replica's figure is planned the same way.
	const FEICoopViewMetadata Sent = EICoopViewWire::Capture(*Hero, 7, 1);
	TestTrue(TEXT("the host's view carries the peaceful look"), Sent.Look.Peaceful);
	TestTrue(TEXT("the decoded view keeps it"), EICoopViewWire::Decode(Sent, 1).appearance.peaceful);
	AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>();
	if (!TestNotNull(TEXT("a replica"), Replica)) return false;
	UEIFigureComponent* Shown = Replica->PrepareFigure(Sent.Look);
	TestTrue(TEXT("the guest's replica draws the peaceful figure"), Shown && Shown->bPeacefulGear);

	// A hire keeps its equipment, on both seats.
	Hero->MercNumber = 1;
	TestFalse(TEXT("a hired companion is not peaceful"), Hero->PeacefulGear());
	Hero->RefreshPeacefulGear();
	TestFalse(TEXT("its figure is rebuilt with its gear"), Hero->Figure->bPeacefulGear);
	const FEICoopViewMetadata Hired = EICoopViewWire::Capture(*Hero, 7, 1);
	TestFalse(TEXT("the host's view of a hire is not peaceful"), Hired.Look.Peaceful);
	UEIFigureComponent* HiredShown = Replica->PrepareFigure(Hired.Look);
	TestTrue(TEXT("the guest's replica draws the hire with its gear"), HiredShown && !HiredShown->bPeacefulGear);

	// An authored unit in the village keeps its gear.
	Hero->MercNumber = -1;
	Hero->bPlayerUnit = false;
	TestFalse(TEXT("an authored unit is not peaceful"), Hero->PeacefulGear());
	return !HasAnyErrors();
}

#endif
