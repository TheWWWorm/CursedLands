#if WITH_DEV_AUTOMATION_TESTS
// AUD-99f648e: a TORCH object's fire light, halo, flame and heat haze were made from its .mob record and bound to
// nothing, so a script's SetCP or RemoveObject moved or removed the torch post and left its fire burning at the
// authored place, and a reload, which replays the script's scene changes, did the same. They now follow the object
// through ApplySceneryChanges (the one path of a live change, a save's replay and a guest's copy), and a map built
// or a fire started after the replay takes the object's place now. Stock zone1 torch 1844 on a flat fixture terrain.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIWorldPresentation.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITorchFollowsSceneryTest, "CursedLands.Campaign.Scenery.TorchFollowsItsObject",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITorchFollowsSceneryTest::RunTest(const FString& Parameters)
{
	FString Root;
	ei::MobObject Torch;
	UGameInstance* GI = nullptr;  // its game data draws the particles
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				for (const auto& Object : ei::Mob::load(Data->Game().readFile("maps/zone1.mob")).objects)
					if (Object.nid == 1844 && Object.kind == "TORCH")
					{
						Torch = Object;
						break;
					}
				break;
			}
	if (!TestTrue(TEXT("stock zone1 torch 1844"), !Root.IsEmpty() && Torch.nid == 1844 && Torch.torchStrength > 0.0f)) return false;
	Torch.position = {28, 28, 0};
	ei::Mob Fixture;
	Fixture.objects.push_back(Torch);
	const auto Flame = [&](const ei::Vec3& P) { return ei::Vec3{P.x + Torch.torchOffset.x, P.y + Torch.torchOffset.y, P.z + Torch.torchOffset.z}; };
	const ei::Vec3 Authored = Flame(Torch.position), Moved = Flame({36, 30, 0});

	// One world and map: Changes replayed first (a reload's RestoreQuerySceneChanges), then the fires started.
	struct FScene { UWorld* World = nullptr; AEIMapActor* Map = nullptr; AEIParticles* Fx = nullptr; };
	TArray<UWorld*> Worlds;
	ON_SCOPE_EXIT
	{
		for (UWorld* World : Worlds)
		{
			World->DestroyWorld(false);
			GEngine->DestroyWorldContext(World);
		}
	};
	const auto Build = [&](const std::vector<ei::navheight::ObjectChange>& Changes) -> FScene
	{
		FScene S;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
		S.World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!S.World) return S;
		Worlds.Add(S.World);
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(S.World);
		S.World->SetGameInstance(GI);
		S.Map = S.World->SpawnActor<AEIMapActor>();
		if (!S.Map) return S;
		S.Map->bCollision = true;
		S.Map->bWind = false;
		S.Map->SceneryFactory = [Fixture] { return Fixture; };
		S.Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
		{
			auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
			if (Terrain)
			{
				Terrain->texturesCount = 0;
				Terrain->textureSize = Terrain->tileSize = 1;
				std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
				std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), uint16(0));
			}
			return Terrain;
		};
		FString Failure;
		if (!S.Map->LoadMap(Root, TEXT("zone1"), TEXT("zone1"), false, false, Failure))
		{
			AddError(Failure);
			S.Map = nullptr;
			return S;
		}
		if (!Changes.empty() && !S.Map->RestoreQuerySceneChanges(Changes)) AddError(TEXT("the scene replay was refused"));
		S.Fx = S.World->SpawnActor<AEIParticles>();
		if (S.Fx) EIWorldPresentation::SpawnTorchFires(*S.Fx, *S.Map, Fixture);
		return S;
	};
	const auto Check = [&](const TCHAR* What, const AEIMapActor* Map, bool bLitWanted, const ei::Vec3& At)
	{
		FVector Light;
		ei::Vec3 Fire;
		bool bLit = false, bBurning = false;
		if (!TestTrue(*FString::Printf(TEXT("%s: the torch has its light"), What), Map->TorchStateForTest(1844, Light, bLit, Fire, bBurning))) return;
		TestEqual(*FString::Printf(TEXT("%s: the light is lit"), What), bLit, bLitWanted);
		TestEqual(*FString::Printf(TEXT("%s: the fire burns"), What), bBurning, bLitWanted);
		if (!bLitWanted) return;
		AddInfo(FString::Printf(TEXT("%s: light %s, fire %.2f %.2f %.2f"), What, *Light.ToString(), Fire.x, Fire.y, Fire.z));
		TestTrue(*FString::Printf(TEXT("%s: the light is at the object's fire"), What), Light.Equals(EIUnreal::PosD(At), 1.0));
		TestTrue(*FString::Printf(TEXT("%s: so is the flame"), What), FMath::Abs(Fire.x - At.x) < 0.01f && FMath::Abs(Fire.y - At.y) < 0.01f && FMath::Abs(Fire.z - At.z) < 0.01f);
	};
	ei::navheight::ObjectChange Move, Remove;
	Move.nid = Remove.nid = 1844;
	Move.position = ei::Vec3{36, 30, 0};
	Remove.removed = true;

	// Live: SetCP moves the post and its fire goes with it; RemoveObject puts the fire out.
	FScene Live = Build({});
	if (!TestTrue(TEXT("the fixture map and its particles"), Live.Map && Live.Fx)) return false;
	ei::Vec3 Here;
	if (!TestTrue(TEXT("the torch post is scenery"), Live.Map->SceneryPositionForTest(1844, Here))) return false;
	Check(TEXT("as authored"), Live.Map, true, Authored);
	const int32 Hazes = Live.Fx->NumHazes();
	TestEqual(TEXT("its heat haze"), Hazes, 1);
	TestTrue(TEXT("a script's move"), Live.Map->SetQueryObjectPosition(1844, *Move.position));
	Check(TEXT("moved live (before: left at the authored place)"), Live.Map, true, Moved);
	TestTrue(TEXT("a script's removal"), Live.Map->RemoveQueryObject(1844));
	Check(TEXT("removed live (before: still burning)"), Live.Map, false, Moved);
	TestEqual(TEXT("its haze is gone"), Live.Fx->NumHazes(), Hazes - 1);

	// Reload: the save's scene changes are replayed before the fires start.
	FScene MovedLoad = Build({Move});
	if (MovedLoad.Map) Check(TEXT("a reload of the move (before: the authored place)"), MovedLoad.Map, true, Moved);
	FScene RemovedLoad = Build({Remove});
	if (RemovedLoad.Map)
	{
		Check(TEXT("a reload of the removal (before: burning on an empty patch)"), RemovedLoad.Map, false, Authored);
		TestEqual(TEXT("no haze over the removed torch"), RemovedLoad.Fx ? RemovedLoad.Fx->NumHazes() : -1, 0);
	}
	return !HasAnyErrors();
}
#endif
