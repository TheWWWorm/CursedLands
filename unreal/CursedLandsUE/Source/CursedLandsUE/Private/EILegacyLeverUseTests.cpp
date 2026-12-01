#if WITH_DEV_AUTOMATION_TESTS
// AUD-5b3fb82: an older Godot save's lever row has no marker telling exact permission from inferred exhaustion; the
// port took its missing or true flag as usable, so a used chest came back usable. A legacy row now resolves its
// flag against the mechanism (levers.gd restore_row); an exact row keeps its own.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGameplaySettings.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EIScriptSubsystem.h"
#include "EISaveGame.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <cstring>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILegacyLeverUseTest, "CursedLands.Campaign.Lever.LegacyGodotUseExhausted",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEILegacyLeverUseTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("open campaign supplies the native save profile"), Game)) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign mechanism world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};

	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestTrue(TEXT("native save authority and query map"), Mode && Map)) return false;
	Mode->Map = Map;
	Mode->CurrentMap = Mode->CurrentMob = TEXT("zone7");
	Mode->CurrentZone = TEXT("gz7g");

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (8 * Index));
	};
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	ei::MobObject Chest;
	Chest.kind = "LEVER";
	Chest.templ = "legacy_chest";
	Chest.nid = 51;
	Chest.position = {32, 38, 0};
	Chest.leverStates = 2;
	ei::MobObject Switch = Chest;
	Switch.nid = 52;
	Switch.position = {40, 38, 0};
	Switch.leverCycled = true;
	ei::Mob Mob;
	Mob.objects = {Chest, Switch};
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	const auto Spawn = [&](const ei::MobObject& Spec)
	{
		FActorSpawnParameters Params;
		Params.Owner = Map;
		auto* Lever = World->SpawnActor<AEILever>(AEILever::StaticClass(), FTransform::Identity, Params);
		if (Lever)
		{
			Lever->Setup(Spec, FVector(Spec.position.x, Spec.position.y, Spec.position.z), {}, {}, 10);
			Map->Levers.Add(Spec.nid, Lever);
		}
		return Lever;
	};
	AEILever* C = Spawn(Chest);
	AEILever* W = Spawn(Switch);
	if (!TestTrue(TEXT("two mechanisms"), C && W)) return false;
	const auto Row = [](int32 State, bool bEnabled, bool bLegacy)
	{
		FEISavedLever S;
		S.State = State;
		S.T = float(State);
		S.bEnabled = bEnabled;
		S.bLegacyUse = bLegacy;
		return S;
	};
	C->Apply(Row(1, true, true));
	TestFalse(TEXT("a legacy chest at its last state is used up (before: usable again)"), C->Rules.enabled);
	TestEqual(TEXT("at its saved state"), C->State(), 1);
	C->Apply(Row(0, true, true));
	TestTrue(TEXT("a legacy chest not at its end keeps its flag"), C->Rules.enabled);
	C->Apply(Row(1, true, false));
	TestTrue(TEXT("an exact row a script re-enabled at its end stays usable"), C->Rules.enabled);
	C->Apply(Row(1, false, false));
	TestFalse(TEXT("an exact used row stays used"), C->Rules.enabled);
	W->Apply(Row(1, true, true));
	TestTrue(TEXT("a legacy cycling switch at its last state still turns"), W->Rules.enabled);
	TestFalse(TEXT("the fixture is not the Catacombs recall switch"), UEIScriptSubsystem::IsCatacombRecallShape(C));
	// The next native save keeps the resolved flag exactly.
	C->Apply(Row(1, true, true));
	FEISavedLever Again;
	C->Capture(Again);
	TestTrue(TEXT("saved again as exact and used"), !Again.bLegacyUse && !Again.bEnabled);
	return !HasAnyErrors();
}
#endif
