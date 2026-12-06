#if WITH_DEV_AUTOMATION_TESTS
// AUD-5a24868: the snow track texture holds a 64 m window round the camera, and a recentre only shifted it, so a step
// left behind by a 40 m pan was gone when the camera came back. Godot keeps each 32 m sector's image until it is
// retired (soft_ground_field.gd, soft_ground_deform.gd _make_room, at most 8). The port keeps its texels in world
// sectors too and fills a new window from them; a recentre over blank ground uploads nothing. zone11.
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISnowTrackPanTest, "CursedLands.Rendering.Snow.TracksSurviveACameraPan",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISnowTrackPanTest::RunTest(const FString& Parameters)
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
	const auto NewMarks = [&]() -> AEIGroundMarks*
	{
		auto* Marks = World->SpawnActor<AEIGroundMarks>();
		if (!Marks) return nullptr;
		Marks->Map = Map;
		Marks->TrackTexture = UTexture2D::CreateTransient(Marks->TrackTexels, Marks->TrackTexels, PF_FloatRGBA);
		Marks->TrackTexture->UpdateResource();
		Marks->Track.Init(FFloat16Color(FLinearColor(0, 0, -1000, 0)), Marks->TrackTexels * Marks->TrackTexels);
		return Marks;
	};
	AEIGroundMarks* Marks = NewMarks();
	if (!TestNotNull(TEXT("marks actor"), Marks)) return false;
	const auto Camera = [](float X, float Y) { return FVector(X * 100.0f, -Y * 100.0f, 0.0f); };

	// A snow point where a step marks.
	const ei::Terrain* T = Map->TerrainData();
	float X = -1.0f, Y = -1.0f;
	for (int32 TY = 8; TY < T->sectorsY * 16 - 8 && X < 0.0f; ++TY)
		for (int32 TX = 8; TX < T->sectorsX * 16 - 8; ++TX)
		{
			const float PX = TX * 2.0f + 1.0f, PY = TY * 2.0f + 1.0f;
			if (Marks->SnowGroundAt(PX, PY) >= 0 && Marks->SnowAllowed(PX, PY, Map->HeightAtEI(PX, PY))) { X = PX; Y = PY; break; }
		}
	if (!TestTrue(TEXT("a snow point"), X >= 0.0f)) return false;
	ei::marks::Sole Sole;
	Sole.valid = true;
	Sole.x = X;
	Sole.y = Y;
	Sole.w = 0.1f;
	Sole.h = 0.2f;
	Sole.height = Map->HeightAtEI(X, Y);

	Marks->RecentreTrack(Camera(X, Y));
	const auto TexelAtSole = [&]() -> FLinearColor
	{
		const int32 IX = FMath::FloorToInt((X - Marks->TrackOrigin.X) * Marks->TrackPerMetre), IY = FMath::FloorToInt((Y - Marks->TrackOrigin.Y) * Marks->TrackPerMetre);
		if (IX < 0 || IY < 0 || IX >= Marks->TrackTexels || IY >= Marks->TrackTexels) return FLinearColor(0, 0, -1000, 0);
		return Marks->Track[IY * Marks->TrackTexels + IX].GetFloats();
	};
	const int32 Stamps = Marks->SnowStamps;
	Marks->StampSnow(Sole, 1);
	const FLinearColor Stamped = TexelAtSole();
	AddInfo(FString::Printf(TEXT("step at %.1f, %.1f: texel %.3f %.3f %.1f %.2f"), X, Y, Stamped.R, Stamped.G, Stamped.B, Stamped.A));
	if (!TestTrue(TEXT("the step marks the track under the sole"), Marks->SnowStamps > Stamps && Stamped.B > -999.0f)) return false;

	// 40 m away (the window recentres; the step is outside it) and back, the unit standing still.
	Marks->RecentreTrack(Camera(X + 40.0f, Y));
	TestTrue(TEXT("the pan moved the window off the step"), (X - Marks->TrackOrigin.X) < 0.0f || (X - Marks->TrackOrigin.X) * Marks->TrackPerMetre >= Marks->TrackTexels);
	Marks->RecentreTrack(Camera(X, Y));
	const FLinearColor Back = TexelAtSole();
	AddInfo(FString::Printf(TEXT("after the pan back: texel %.3f %.3f %.1f %.2f"), Back.R, Back.G, Back.B, Back.A));
	TestTrue(TEXT("panning back shows the step again (before: the texel was blank)"), Back.Equals(Stamped, 1e-3f));

	// A window over blank ground: recentres upload nothing after the first.
	AEIGroundMarks* Blank = NewMarks();
	if (!TestNotNull(TEXT("second marks actor"), Blank)) return false;
	Blank->RecentreTrack(Camera(X, Y));
	const int32 First = Blank->TrackFullUploads;
	Blank->RecentreTrack(Camera(X + 40.0f, Y));
	Blank->RecentreTrack(Camera(X, Y + 40.0f));
	TestEqual(TEXT("the first recentre uploads the blank window"), First, 1);
	TestEqual(TEXT("recentres over blank ground upload no texture (before: 8 MiB each)"), Blank->TrackFullUploads, First);

	// The store keeps at most 8 sectors and retires the one stepped on longest ago.
	Blank->TrackOrigin = FIntPoint(0, 0);
	for (int32 I = 0; I < 9; ++I)
	{
		Blank->TrackClock = float(I);
		Blank->TrackOrigin = FIntPoint(I * 32, 0);  // texel 0 of the window is sector (I, 0)'s first
		Blank->StoreTrack(0, 0, 1, 1);
	}
	TestEqual(TEXT("at most 8 sectors"), Blank->TrackSectors.Num(), 8);
	TestFalse(TEXT("the oldest sector is retired"), Blank->TrackSectors.Contains(FIntPoint(0, 0)));
	TestTrue(TEXT("the newest is kept"), Blank->TrackSectors.Contains(FIntPoint(8, 0)));
	TestEqual(TEXT("one retired"), Blank->TrackSectorsRetired, 1);
	return !HasAnyErrors();
}
#endif
