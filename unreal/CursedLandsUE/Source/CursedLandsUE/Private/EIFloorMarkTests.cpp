#if WITH_DEV_AUTOMATION_TESTS
// CL-529 (split from AUD-0f2e908): blood and scorch marks on a raised floor (a bridge deck, a platform) were placed at
// the land under it, and no scenery took decals, so the mark was lost under the deck. ground_marks.gd _place puts a mark
// on world.ground_at (terrain, then the BASE planes) and ground_mark_projection.gd projects it on the floor triangles.
// The port keeps each "BASE*" floor part in a component of its own that takes the decals; walls and the rest do not.
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Components/DecalComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFloorMarkTest, "CursedLands.Campaign.GroundMarks.MarksOnRaisedFloors",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFloorMarkTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const FString Root = Data->CampaignRoot();
	const int32 OldMarks = EIOptions::Get("marks");
	ON_SCOPE_EXIT { EIOptions::Set("marks", OldMarks); };
	EIOptions::Set("marks", 1);

	for (const TCHAR* Zone : {TEXT("zone1"), TEXT("zone8"), TEXT("zone19"), TEXT("zone12")})
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
			.CreateNavigation(false).CreateAISystem(false);
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(GI);
		ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
		AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
		if (!TestNotNull(TEXT("map actor"), Map)) return false;
		Map->bWind = false;
		Map->bCollision = true;
		FString Failure;
		if (!TestTrue(FString::Printf(TEXT("%s loads (%s)"), Zone, *Failure), Map->LoadMap(Root, Zone, Zone, false, false, Failure))) return false;

		AEIGroundMarks* Marks = World->SpawnActor<AEIGroundMarks>();
		if (!TestNotNull(TEXT("marks"), Marks)) return false;
		Marks->Map = Map;
		Marks->BloodRows = ei::marks::printRows(*Data->Game().db, "blood_prints");
		Marks->BloodTexture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
		// A point on a floor at least 0.5 m over dry land (the mark takes its ground row from the terrain, as
		// ground_marks.gd mark_ground: none over water), with the floor the first thing a ray down meets there.
		const FVector2D Size = Map->SizeEI();
		FCollisionQueryParams Params(SCENE_QUERY_STAT(EIFloorMarkTest), true);
		const UStaticMeshComponent* Floor = nullptr;
		FVector2f At(0, 0);
		float FloorZ = 0.0f;
		for (float Y = 1.0f; Y < Size.Y && !Floor; Y += 0.5f)
			for (float X = 1.0f; X < Size.X && !Floor; X += 0.5f)
			{
				const float Top = Map->StandableHeightAtEI(X, Y);
				if (Top < Map->HeightAtEI(X, Y) + 0.5f) continue;
				const int32 Row = Marks->MarkGroundAt(X, Y);
				if (Row < 0 || Row >= int32(Marks->BloodRows.size()) || !Marks->BloodRows[size_t(Row)].valid()) continue;
				FHitResult Hit;
				if (!World->LineTraceSingleByChannel(Hit, FVector(X * 100.0, -Y * 100.0, Top * 100.0 + 30.0), FVector(X * 100.0, -Y * 100.0, Top * 100.0 - 30.0), ECC_WorldStatic, Params)) continue;
				if (const auto* C = Cast<UStaticMeshComponent>(Hit.GetComponent()); C && Hit.GetActor() == Map)
				{
					Floor = C;
					At = FVector2f(X, Y);
					FloorZ = Top;
				}
			}
		if (!Floor) continue;
		AddInfo(FString::Printf(TEXT("%s: a floor at (%.1f, %.1f), %.2f m over the land at %.2f m"), Zone, At.X, At.Y, FloorZ - Map->HeightAtEI(At.X, At.Y), FloorZ));
		TestTrue(TEXT("the floor takes the ground marks (before: no scenery did)"), Floor->bReceivesDecals);
		// The land and the floors take them; walls, roofs and trees do not.
		int32 Scenery = 0, Taking = 0;
		for (const UActorComponent* Component : Map->GetComponents())
			if (const auto* C = Cast<UStaticMeshComponent>(Component); C && C->GetStaticMesh())
			{
				++Scenery;
				Taking += C->bReceivesDecals ? 1 : 0;
			}
		TestTrue(FString::Printf(TEXT("the land and the floors take marks, the rest not (%d of %d)"), Taking, Scenery), Taking > 0 && Taking < Scenery);

		const int32 Before = Marks->Blood.Num();
		if (!TestTrue(TEXT("a splash on the floor"), Marks->AddBlood(At.X, At.Y, 0.3f, 0.6f, 1, true) && Marks->Blood.Num() > Before)) return false;
		const float DecalZ = float(Marks->Blood.Last().Decal->GetComponentLocation().Z / 100.0);
		TestTrue(FString::Printf(TEXT("the mark lies on the floor, %.2f m (before: the land under it, %.2f)"), DecalZ, Map->HeightAtEI(At.X, At.Y)),
			FMath::IsNearlyEqual(DecalZ, FloorZ, 0.01f));
		return !HasAnyErrors();
	}
	AddError(TEXT("no raised floor found in the zones tried"));
	return false;
}
#endif
