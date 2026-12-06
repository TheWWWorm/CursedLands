#if WITH_DEV_AUTOMATION_TESTS
// AUD-77f86ba: a snow sector's patch is built by a worker from a snapshot of the installed tiles. When a tile left
// while the worker ran (evicted or retired), the finished patch was still shown: it brought the removed tile back and
// sank the coarse land under it again until the next build. soft_ground_deform checks the sector's revision when it
// publishes; now AEIMapActor drops a patch whose sector changed and builds again from the current set. zone11.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISoftPatchStaleTest, "CursedLands.Rendering.Snow.StalePatchIsNotShown",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISoftPatchStaleTest::RunTest(const FString& Parameters)
{
	FString Root;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), !Root.IsEmpty() && GI)) return false;
	const int32 OldSoft = EIOptions::Get("gfx_soft_ground");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_soft_ground", OldSoft); };
	EIOptions::Set("gfx_soft_ground", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	auto* Map = World->SpawnActor<AEIMapActor>();
	ON_SCOPE_EXIT
	{
		if (Map && Map->SoftPending.IsValid()) Map->SoftPending.Wait();  // no worker outlives the world
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the snowfield's land, no objects
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone11"), TEXT("zone11"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	if (!TestTrue(TEXT("the snowfield has soft sectors"), !Map->SoftSectorList.empty() && Map->SoftLayerData && Map->SoftTileW > 0)) return false;
	const int32 SectorsX = Map->SoftTileW / 16;
	int32 Tile = -1;
	for (int32 TY = 0; TY < Map->SoftTileH && Tile < 0; ++TY)
		for (int32 TX = 0; TX < Map->SoftTileW; ++TX)
			if (Map->SoftLayerData->dense(TX, TY) && Map->SoftSectorAt.Contains((TY / 16) * SectorsX + TX / 16))
			{
				Tile = TY * Map->SoftTileW + TX;
				break;
			}
	if (!TestTrue(TEXT("a dense snow tile"), Tile >= 0)) return false;
	const float X = float(Tile % Map->SoftTileW) * 2.0f + 1.0f, Y = float(Tile / Map->SoftTileW) * 2.0f + 1.0f;
	const int32 Sector = Map->SoftSectorAt[((Tile / Map->SoftTileW) / 16) * SectorsX + (Tile % Map->SoftTileW) / 16];

	// A step installs the tile and its sector's worker starts.
	World->TimeSeconds = 10.0;
	Map->InstallSoftTiles(X - 0.2f, Y - 0.2f, X + 0.2f, Y + 0.2f);
	Map->SoftNextBuild = 0.0;
	Map->UpdateSoftGround();
	if (!TestTrue(TEXT("the sector's patch is being built"), Map->SoftPending.IsValid() && Map->SoftPendingIndex == Sector)) return false;
	// The tile leaves while the worker runs (its track faded), then the worker finishes.
	TestEqual(TEXT("the tile retires"), Map->RetireSoftTiles(10.0 + 240.0), 1);
	Map->SoftPending.Wait();
	Map->UpdateSoftGround();
	const auto& S = Map->SoftSectorList[size_t(Sector)];
	const bool bShown = std::find(S.Shown.begin(), S.Shown.end(), Tile) != S.Shown.end();
	AddInfo(FString::Printf(TEXT("after the worker: %d stale, tile shown %d, patch %s"), Map->SoftStale, bShown, S.PatchMesh ? TEXT("set") : TEXT("none")));
	TestEqual(TEXT("the outdated patch is dropped"), Map->SoftStale, 1);
	TestFalse(TEXT("the removed tile is not shown again (before: the worker's snapshot brought it back)"), bShown);
	TestTrue(TEXT("the sector builds again"), S.bDirty);
	// The rebuild from the current set: no tiles, no patch.
	Map->SoftNextBuild = 0.0;
	Map->UpdateSoftGround();
	TestTrue(TEXT("the sector ends with no patch"), !Map->SoftPending.IsValid() && S.Shown.empty() && S.PatchMesh == nullptr);
	return !HasAnyErrors();
}
#endif
