#if WITH_DEV_AUTOMATION_TESTS
// AUD-1cb919c: every zone's rain actor built its own snow sway table (a 128 x 5 float texture) and its own 81 x 81
// drop grid (19,683 vertices) at startup, dry villages included. Godot shares the immutable grid and curve texture
// across instances; now every AEIRainSnow uses one rooted copy of each, built by the first.
#include "EIGameData.h"
#include "EIRainSnow.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRainSharedGridTest, "CursedLands.Campaign.Weather.ZonesShareTheRainGrid",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRainSharedGridTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	// Three zones' rain actors: a dry village, a rain zone and a snow zone.
	TArray<AEIRainSnow*> Zones;
	for (int32 Type : {0, 1, 2})
	{
		AEIRainSnow* R = World->SpawnActor<AEIRainSnow>();
		if (!TestNotNull(TEXT("a rain actor"), R)) return false;
		R->Setup(Type, true);
		Zones.Add(R);
	}
	const UStaticMesh* Mesh = Zones[0]->Grid ? Zones[0]->Grid->GetStaticMesh() : nullptr;
	if (!TestTrue(TEXT("the first zone has its grid and curves"), Mesh && Zones[0]->Curves)) return false;
	const int32 Vertices = Mesh->GetRenderData() && Mesh->GetRenderData()->LODResources.Num() > 0
		? Mesh->GetRenderData()->LODResources[0].GetNumVertices() : 0;
	AddInfo(FString::Printf(TEXT("grid %s, %d vertices"), *Mesh->GetName(), Vertices));
	TestEqual(TEXT("the original's 81 x 81 drops"), Vertices, 81 * 81 * 3);
	for (int32 I = 1; I < Zones.Num(); ++I)
	{
		TestTrue(FString::Printf(TEXT("zone %d draws the same grid (before: its own)"), I),
			Zones[I]->Grid && Zones[I]->Grid->GetStaticMesh() == Mesh);
		TestTrue(FString::Printf(TEXT("zone %d samples the same curve table (before: its own)"), I), Zones[I]->Curves == Zones[0]->Curves);
		TestTrue(FString::Printf(TEXT("zone %d keeps its own material"), I), Zones[I]->Material && Zones[I]->Material != Zones[0]->Material);
	}
	// The shared grid outlives the actors that used it, for the next zone.
	TWeakObjectPtr<const UStaticMesh> Kept(Mesh);
	for (AEIRainSnow* R : Zones) R->Destroy();
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestTrue(TEXT("the grid stays for the next zone"), Kept.IsValid());
	return !HasAnyErrors();
}
#endif
