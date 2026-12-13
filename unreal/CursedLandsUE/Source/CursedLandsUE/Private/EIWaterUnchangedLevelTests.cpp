#if WITH_DEV_AUTOMATION_TESTS
// AUD-4453371: setting a liquid to the level it already has re-uploaded the ground cells, rebuilt the current and the
// caustic bed, moved the water parts and rebuilt the navigation. A guest applies every material of the host's water
// state whenever one of them moves, and a restore applies them all, so a dam's still channels paid this on each
// update. terrain.gd set_water_offset returns at once for an unchanged level; AEIMapActor::SetWaterOffset now does too.
// Real zone8 terrain (the Canyon of Death's scripted channel).
#include "EIGameData.h"
#include "EIMapActor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterUnchangedLevelTest, "CursedLands.Campaign.Water.UnchangedLevelDoesNothing",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterUnchangedLevelTest::RunTest(const FString& Parameters)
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
	Map->SceneryFactory = [] { return ei::Mob(); };  // the canyon's land and water, no objects
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone8"), TEXT("zone8"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	const ei::Terrain* T = Map->TerrainData();
	if (!TestTrue(TEXT("the canyon has water"), T && !T->waterMat.empty())) return false;
	int32 Material = -1;
	for (const uint8 M : T->waterMat)
		if (M != 255) { Material = M; break; }
	if (!TestTrue(TEXT("a liquid material"), Material >= 0)) return false;

	// CL-709. Keep the same field on the land across raster -> PT -> raster.
	if (!TestTrue(TEXT("water sector and material"), Map->WaterMaterial && Map->WaterParts.Num() > 0)) return false;
	Map->LandSunTexture = UTexture2D::CreateTransient(4,4);
	const FLinearColor Size(4,4,0,0);
	for (bool Sampled : {true,false,true,false})
	{
		Map->UpdateWaterSun(Sampled, true, Size);
		int32 Checked = 0;
		for (const auto& Group : Map->WaterParts)
			for (const auto& Part : Group.Value)
				if (const auto* C = Part.Get())
				{
					++Checked;
					TestTrue(TEXT("water lighting follows mode"), C->LightingChannels.bChannel1 == Sampled &&
						C->LightingChannels.bChannel0 != Sampled && C->LightingChannels.bChannel2 != Sampled);
				}
		TestTrue(TEXT("checked actual shore components"), Checked > 0);
		FLinearColor Bound;
		TestTrue(TEXT("water field size"), Map->WaterMaterial->GetVectorParameterValue(FName(TEXT("LandSunSize")), Bound)
			&& Bound.R == (Sampled ? 4.f : 0.f));
		UTexture* Texture = nullptr;
		if (Sampled) TestTrue(TEXT("water uses the active field"), Map->WaterMaterial->GetTextureParameterValue(FName(TEXT("LandSun")), Texture)
			&& Texture == Map->LandSunTexture.Get());
	}

	struct FWork { int32 Moved, Flows, Beds, Navs; bool operator==(const FWork&) const = default; };
	const auto Work = [Map] { return FWork{Map->WaterPartsMoved, Map->FlowBuilds, Map->CausticBedUploads, Map->WaterNavRebuilds}; };
	const auto Text = [](const FWork& W) { return FString::Printf(TEXT("parts moved %d, currents %d, caustic beds %d, nav rebuilds %d"), W.Moved, W.Flows, W.Beds, W.Navs); };

	// A real change does the work.
	const FWork Start = Work();
	Map->SetWaterOffset(Material, -1.0f, false);
	Map->FlushWaterRebuild();
	const FWork Drained = Work();
	AddInfo(TEXT("drained: ") + Text(Drained));
	TestTrue(TEXT("the level moved"), FMath::IsNearlyEqual(Map->WaterOffset(Material), -1.0f));
	TestTrue(TEXT("a change rebuilds the navigation"), Drained.Navs > Start.Navs);
	TestTrue(TEXT("a change rebuilds the water's look"), Drained.Moved > Start.Moved || Drained.Flows > Start.Flows || Drained.Beds > Start.Beds);

	// The same level again, as a guest's next update applies it: nothing (before: all of it again).
	Map->SetWaterOffset(Material, -1.0f, false);
	Map->FlushWaterRebuild();
	TestTrue(TEXT("the same level does nothing: ") + Text(Work()), Work() == Drained);
	Map->SetWaterOffset(Material, -1.0f, true);
	Map->FlushWaterRebuild();
	TestTrue(TEXT("nor while the channel is moving"), Work() == Drained);
	// A material at its authored level set to 0 is unchanged too (terrain.gd's default offset).
	int32 Other = -1;
	for (int32 M = 0; M < 64 && Other < 0; ++M)
		if (M != Material) Other = M;
	Map->SetWaterOffset(Other, 0.0f, false);
	Map->FlushWaterRebuild();
	TestTrue(TEXT("an unset material at 0 does nothing"), Work() == Drained);

	// A real change still does the work.
	Map->SetWaterOffset(Material, 0.0f, false);
	Map->FlushWaterRebuild();
	TestTrue(TEXT("refilled, the level moved back"), FMath::IsNearlyEqual(Map->WaterOffset(Material), 0.0f));
	TestTrue(TEXT("and the navigation is rebuilt"), Work().Navs > Drained.Navs);
	return !HasAnyErrors();
}
#endif
