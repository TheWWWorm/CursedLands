#if WITH_DEV_AUTOMATION_TESTS
// CL-546: fish schools in the zone's water that scatter from the party (ei::fish, the owner's fish prototype). On the
// Canyon of Death's real land and water: schools start only where the water is deep, never swim into the shallows,
// are drawn as one mesh, and scatter when a party unit comes near.
#include "EIAmbientLife.h"
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientFishTest, "CursedLands.Campaign.Ambient.FishSchoolInDeepWater",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAmbientFishTest::RunTest(const FString& Parameters)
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
	const int32 OldWildlife = EIOptions::Get("gfx_ambient_wildlife");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_ambient_wildlife", OldWildlife); };
	EIOptions::Set("gfx_ambient_wildlife", 1);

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
	Map->SceneryFactory = [] { return ei::Mob(); };
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone8"), TEXT("zone8"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("the zone's daylight record"), Day && Day->Start(TEXT("zone8")))) return false;
	auto* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestNotNull(TEXT("the ambient layer"), Life)) return false;
	Life->Setup(Map, TEXT("zone8"));

	// The deepest water cell: the camera stands over it.
	const ei::Terrain* T = Map->TerrainData();
	if (!TestTrue(TEXT("the canyon has water"), T && !T->water.empty())) return false;
	const int32 W = T->sectorsX * 32, H = T->sectorsY * 32;
	// Inland, away from the map's border sea.
	ei::Vec2 Deep{-1.0f, -1.0f};
	float Deepest = 0.0f;
	for (int32 Y = 48; Y < H - 48; Y += 2)
		for (int32 X = 48; X < W - 48; X += 2)
		{
			const float D = Life->WaterDepthAt({X + 0.5f, Y + 0.5f});
			if (D > Deepest) {Deepest = D;Deep = {X + 0.5f, Y + 0.5f};}
		}
	if (!TestTrue(FString::Printf(TEXT("deep water to swim in (%.2f m)"), Deepest), Deepest >= ei::fish::SpawnDepth)) return false;
	TestEqual(TEXT("the border sea under the edge fog holds none"), Life->WaterDepthAt({4.0f, float(H) * 0.5f}), 0.0f);
	// Inland ponds for a look (a game run's -EIPlayFocusAt).
	for (int32 Y = 64, Shown = 0; Y < H - 64 && Shown < 6; Y += 8)
		for (int32 X = 64; X < W - 64 && Shown < 6; X += 8)
			if (const float D = Life->WaterDepthAt({X + 0.5f, Y + 0.5f}); D > 1.0f && D < 3.0f)
			{
				AddInfo(FString::Printf(TEXT("pond %.1f %.1f depth %.2f"), X + 0.5f, Y + 0.5f, D));
				++Shown;
				Y += 24;
			}
	// Walk the camera around the deep water until a school is admitted.
	for (int32 I = 0; I < 9 && Life->Fish().schools.empty(); ++I)
	{
		const ei::Vec2 Centre{Deep.x + float(I % 3 - 1) * 24.0f, Deep.y + float(I / 3 - 1) * 24.0f};
		Life->StepFish(Centre, 1.0f / 30.0f, 0.0);
	}
	const auto& Schools = Life->Fish().schools;
	AddInfo(FString::Printf(TEXT("deepest %.2f m at %.1f %.1f; schools %d, cells tried %d"), Deepest, Deep.x, Deep.y,
		int32(Schools.size()), int32(Life->Fish().tried.size())));
	if (!TestTrue(TEXT("a school in the canyon's water"), !Schools.empty())) return false;
	TestTrue(TEXT("at most the cap"), int32(Schools.size()) <= ei::fish::MaxSchools);
	for (const auto& S : Schools) TestTrue(TEXT("each school starts in deep water"), Life->WaterDepthAt({S.home.x, S.home.y}) >= ei::fish::SpawnDepth);
	// 20 s of swimming: never into the shallows or onto land.
	const ei::Vec2 Over{Schools[0].home.x, Schools[0].home.y};
	int32 Shallow = 0;
	for (int32 I = 0; I < 600; ++I)
	{
		Life->StepFish(Over, 1.0f / 30.0f, I / 30.0);
		for (const auto& S : Life->Fish().schools)
			for (const auto& F : S.fish) Shallow += Life->WaterDepthAt({F.pos.x, F.pos.y}) < ei::fish::HardDepth;
	}
	TestEqual(TEXT("no fish in water shallower than the hard limit"), Shallow, 0);
	TestTrue(TEXT("the fish are drawn"), Life->FishShown > 0);
	if (UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFish.M_EIFish")))
	{
		const FProcMeshSection* Section = Life->FishComponent ? Life->FishComponent->GetProcMeshSection(0) : nullptr;
		TestTrue(TEXT("one mesh holds every fish"), Section && Section->ProcVertexBuffer.Num() == Life->FishShown * int32(Life->FishBodies[0].vertices.size()));
	}
	else AddWarning(TEXT("M_EIFish is not built (unreal/tools/harness/rebuild_fish.py): the mesh is not checked"));
	// A party unit walks to the water's edge beside the school: it scatters.
	const auto& First = Life->Fish().schools[0];
	float Mx = 0, My = 0;
	for (const auto& F : First.fish) {Mx += F.pos.x / First.fish.size();My += F.pos.y / First.fish.size();}
	Life->LifeThreats = {{{Mx + 2.5f, My}, 0.0f, 3.5f}};
	for (int32 I = 0; I < 20; ++I) Life->StepFish(Over, 1.0f / 30.0f, 20.0 + I / 30.0);
	TestTrue(TEXT("the school scatters from the party"), Life->Fish().schools[0].mood != ei::fish::Mood::Calm);
	return !HasAnyErrors();
}
#endif
