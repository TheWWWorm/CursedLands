#if WITH_DEV_AUTOMATION_TESTS
// AUD-d3073e4 (second half): a snow step installed its dense terrain tiles before its stamp was clipped to the track
// window (the 64 m round the camera that the track texture holds), so a unit walking beyond the window sank the land
// into a patch with no track texels to draw. Now the install is clipped to the window as the stamp is. zone11.
#include "EIGameData.h"
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISoftTrackWindowTest, "CursedLands.Rendering.Snow.TilesOnlyInsideTheTrackWindow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISoftTrackWindowTest::RunTest(const FString& Parameters)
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
	auto* Marks = World->SpawnActor<AEIGroundMarks>();
	if (!TestTrue(TEXT("map and marks actors"), Map && Marks)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };  // the snowfield's land, no objects
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone11"), TEXT("zone11"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	Marks->Map = Map;
	Marks->TrackTexture = UTexture2D::CreateTransient(Marks->TrackTexels, Marks->TrackTexels, PF_FloatRGBA);
	if (!TestNotNull(TEXT("the track texture"), Marks->TrackTexture.Get())) return false;
	Marks->TrackTexture->UpdateResource();
	Marks->Track.Init(FFloat16Color(FLinearColor(0, 0, -1000, 0)), Marks->TrackTexels * Marks->TrackTexels);

	// A point of the snowfield where a step marks and the land takes a dense patch: the centre of a dense tile.
	const ei::Terrain* T = Map->TerrainData();
	const int32 TileW = T->sectorsX * 16, TileH = T->sectorsY * 16;
	float X = -1.0f, Y = -1.0f;
	for (int32 TY = 0; TY < TileH && X < 0.0f; ++TY)
		for (int32 TX = 0; TX < TileW; ++TX)
		{
			const float PX = TX * 2.0f + 1.0f, PY = TY * 2.0f + 1.0f;
			if (Marks->SnowGroundAt(PX, PY) >= 0 && Marks->SnowAllowed(PX, PY, Map->HeightAtEI(PX, PY)))
			{
				const int32 Before = Map->SoftInstalledNow;
				Map->InstallSoftTiles(PX - 0.2f, PY - 0.2f, PX + 0.2f, PY + 0.2f);
				if (Map->SoftInstalledNow > Before)
				{
					X = PX;
					Y = PY;
					break;
				}
			}
		}
	if (!TestTrue(TEXT("a snow point with a dense tile"), X >= 0.0f)) return false;
	Map->RetireSoftTiles(1e9);  // back to no installed tiles
	if (!TestEqual(TEXT("no tiles installed"), Map->SoftInstalledNow, 0)) return false;
	ei::marks::Sole Sole;
	Sole.valid = true;
	Sole.x = X;
	Sole.y = Y;
	Sole.w = 0.1f;
	Sole.h = 0.2f;
	Sole.height = Map->HeightAtEI(X, Y);

	// The track window 100 m away: the step is beyond it.
	Marks->TrackOrigin = FIntPoint(int32(X) + 100, int32(Y) + 100);
	const int32 Stamps = Marks->SnowStamps;
	Marks->StampSnow(Sole, 1);
	AddInfo(FString::Printf(TEXT("beyond the window: %d stamps, %d tiles installed"), Marks->SnowStamps - Stamps, Map->SoftInstalledNow));
	TestEqual(TEXT("a step beyond the track window installs no dense tile (before: it did)"), Map->SoftInstalledNow, 0);

	// The window round the step: its tile takes the patch.
	Marks->TrackOrigin = FIntPoint(int32(X) - 32, int32(Y) - 32);
	Marks->StampSnow(Sole, 2);
	AddInfo(FString::Printf(TEXT("inside the window: %d tiles installed"), Map->SoftInstalledNow));
	TestTrue(TEXT("a step inside the window installs its tiles"), Map->SoftInstalledNow > 0);
	return !HasAnyErrors();
}
#endif
