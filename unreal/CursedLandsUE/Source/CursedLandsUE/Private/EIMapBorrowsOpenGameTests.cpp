#if WITH_DEV_AUTOMATION_TESTS
// LDP-565106b / LDP-09f133d: a map load borrows the open game's archives and database; before, each LoadMap opened its own.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMapBorrowsOpenGameTest, "CursedLands.Campaign.Load.MapBorrowsTheOpenGame",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMapBorrowsOpenGameTest::RunTest(const FString& Parameters)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("EIMapOriginalArchives")))
	{
		AddInfo(TEXT("-EIMapOriginalArchives is the control run: maps open their own archives"));
		return true;
	}
	UEIGameDataSubsystem* Data = nullptr;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), Data && GI)) return false;
	const FString Root = Data->CampaignRoot();
	if (!TestTrue(TEXT("the open game can be shared with a map (same root, no multiplayer swap)"), Data->CanShareMapData(Root))) return false;

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };

	const ei::GameData& Open = Data->Game();
	for (int32 Load = 0; Load < 2; ++Load)  // two maps, as two courtyards or a zone and its next
	{
		AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
		if (!TestNotNull(TEXT("map actor"), Map)) return false;
		Map->bWind = false;
		Map->SceneryFactory = [] { return ei::Mob(); };
		FString Failure;
		if (!Map->LoadMap(Root, TEXT("zone8"), TEXT("zone8"), false, false, Failure)) { AddError(Failure); return false; }
		const ei::GameData* Owned = Map->OwnedGameDataForTest();
		if (!TestNotNull(TEXT("the map's game data"), Owned)) return false;
		const FString Label = FString::Printf(TEXT("load %d: "), Load + 1);
		TestTrue(Label + TEXT("textures archive is the open game's (before: a second open)"), Owned->textures == Open.textures);
		TestTrue(Label + TEXT("figures archive is the open game's"), Owned->figures == Open.figures);
		TestTrue(Label + TEXT("redress archive is the open game's"), Owned->redress == Open.redress);
		TestTrue(Label + TEXT("texts archive is the open game's"), Owned->texts == Open.texts);
		TestTrue(Label + TEXT("database is the open game's"), Owned->db == Open.db && Open.db != nullptr);
		AddInfo(FString::Printf(TEXT("%sarchives_ms %.2f"), *Label, Map->Stats.FindRef(TEXT("archives_ms"))));
	}
	return !HasAnyErrors();
}
#endif
