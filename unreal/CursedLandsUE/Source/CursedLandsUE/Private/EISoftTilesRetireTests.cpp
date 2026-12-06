#if WITH_DEV_AUTOMATION_TESTS
// AUD-d3073e4: the shader fades a snow track out by 240 s, but its dense terrain tiles stayed installed until newer
// tiles pushed them past the 128-tile cap, so a quiet zone kept the high-density patches after every track had gone.
// soft_ground_deform _process retires a tile no track has touched for LIFE (240 s) and rebuilds its sector. Now
// AEIMapActor::RetireSoftTiles does, once a second from UpdateSoftGround. zone11's snowfield.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISoftTilesRetireTest, "CursedLands.Rendering.Snow.FadedTracksReturnTheirTiles",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISoftTilesRetireTest::RunTest(const FString& Parameters)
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
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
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

	// A dense snow tile in a soft sector.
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
	const auto Clean = [Map] { for (auto& S : Map->SoftSectorList) S.bDirty = false; };

	// A step marks it at 10 s.
	World->TimeSeconds = 10.0;
	Map->InstallSoftTiles(X - 0.2f, Y - 0.2f, X + 0.2f, Y + 0.2f);
	if (!TestTrue(TEXT("the step installs the tile"), Map->SoftInstalled.Contains(Tile))) return false;
	Clean();
	TestEqual(TEXT("before the track has faded, nothing retires"), Map->RetireSoftTiles(10.0 + 239.0), 0);
	TestTrue(TEXT("the tile stays"), Map->SoftInstalled.Contains(Tile));
	// Another step at 100 s keeps it 240 s from then.
	World->TimeSeconds = 100.0;
	Map->InstallSoftTiles(X - 0.2f, Y - 0.2f, X + 0.2f, Y + 0.2f);
	TestEqual(TEXT("a newer step keeps the tile"), Map->RetireSoftTiles(10.0 + 241.0), 0);
	TestEqual(TEXT("its track fades 240 s after the newer step: the tile goes back to the coarse land (before: kept)"),
		Map->RetireSoftTiles(100.0 + 240.0), 1);
	TestFalse(TEXT("the tile is no longer installed"), Map->SoftInstalled.Contains(Tile));
	TestTrue(TEXT("and its sector rebuilds"), Map->SoftSectorList[size_t(Sector)].bDirty);

	// The frame update retires on its own: a step at 500 s, the frame at 741 s.
	World->TimeSeconds = 500.0;
	Map->InstallSoftTiles(X - 0.2f, Y - 0.2f, X + 0.2f, Y + 0.2f);
	World->TimeSeconds = 741.0;
	Map->UpdateSoftGround();
	AddInfo(FString::Printf(TEXT("after the frame at 741 s: %d installed, %d retired, %d evicted"), Map->SoftInstalled.Num(), Map->SoftRetired,
		Map->SoftEvicted));
	TestFalse(TEXT("the frame update retires the faded tile"), Map->SoftInstalled.Contains(Tile));
	TestEqual(TEXT("it was retired, not evicted"), Map->SoftEvicted, 0);
	return !HasAnyErrors();
}
#endif
