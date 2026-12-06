#if WITH_DEV_AUTOMATION_TESTS
// AUD-54bf0fd: the wading contacts (the water's direct ripples and the wave sources, 16 slots) were ranked by camera
// distance with no view test, so a crowd wading behind the camera took every slot and a unit in plain view got no
// ripple. Godot's water_interaction.gd keeps only units near the screen (u.near_screen()). The contacts now take
// only bodies near this seat's view (EIViewTangents::NearView, the same rule as the ambient threats). Real zone8 water.
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterContactsInViewTest, "CursedLands.Rendering.Water.WadersInViewTakeTheRipples",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterContactsInViewTest::RunTest(const FString& Parameters)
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
	const int32 OldWater = EIOptions::Get("gfx_water"), OldInteraction = EIOptions::Get("gfx_water_interaction");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_water", OldWater);
		EIOptions::Set("gfx_water_interaction", OldInteraction);
	};
	EIOptions::Set("gfx_water", 1);
	EIOptions::Set("gfx_water_interaction", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	APlayerController* PC = World->SpawnActor<APlayerController>();
	// An isolated world starts no camera for its controller (no game mode): give it one.
	if (PC && !PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
	}
	// The world's player list (UWorld::GetFirstPlayerController, which the contacts read) gets it too.
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("the world's player and its camera"), PC && PC->PlayerCameraManager && World->GetFirstPlayerController() == PC)) return false;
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

	// Two wading spots of the canyon's water about 35 m apart.
	const ei::Terrain* T = Map->TerrainData();
	const int32 W = T->sectorsX * 32, H = T->sectorsY * 32;
	TArray<FVector> Wet;  // EI x, y and the water level
	for (int32 Y = 2; Y < H - 2; ++Y)
		for (int32 X = 2; X < W - 2; ++X)
		{
			const size_t At = size_t(Y) * size_t(W) + size_t(X);
			const float Water = T->water[At];
			if (FMath::IsFinite(Water) && T->waterMat[At] != 255 && Water - T->heightAt(X + 0.5f, Y + 0.5f) > 0.5f)
				Wet.Add(FVector(X + 0.5, Y + 0.5, Water));
		}
	FVector A, B;
	bool bPair = false;
	for (int32 I = 0; I < Wet.Num() && !bPair; I += 7)
		for (int32 J = 0; J < Wet.Num(); J += 3)
			if (const double D = FVector2D::Distance(FVector2D(Wet[I]), FVector2D(Wet[J])); D > 33.0 && D < 37.0)
			{
				A = Wet[I];
				B = Wet[J];
				bPair = true;
				break;
			}
	if (!TestTrue(TEXT("two wading spots 35 m apart"), bPair)) return false;
	const auto ToUE = [](const FVector& E) { return FVector(E.X * 100.0, -E.Y * 100.0, E.Z * 100.0); };

	// The camera 10 m from A towards B, 3 m over the water, looking at B: A lies behind it, B 25 m ahead.
	const FVector Dir = (ToUE(B) - ToUE(A)).GetSafeNormal2D();
	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = ToUE(A) + Dir * 1000.0 + FVector(0.0, 0.0, 300.0);
	POV.Rotation = (ToUE(B) - POV.Location).Rotation();
	PC->PlayerCameraManager->SetCameraCachePOV(POV);

	// Stock heroes (the waders are units and a guest's replicas, read through EIUnitView, CL-542).
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	const auto Wader = [&](const FVector& At)
	{
		AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
		if (Unit) Unit->SetActorLocation(At);
		return Unit;
	};
	TArray<AEIUnit*> Behind;
	for (int32 I = 0; I < 16; ++I)
		Behind.Add(Wader(ToUE(A) + FVector(double(I % 4) * 40.0, double(I / 4) * 40.0, 0.0)));
	AEIUnit* Ahead = Wader(ToUE(B));
	if (!TestTrue(TEXT("sixteen waders behind the camera and one ahead"), Ahead && !Behind.Contains(nullptr))) return false;

	Map->UpdateContacts(0.05f);
	int32 BehindIn = 0;
	for (AEIUnit* C : Behind) BehindIn += Map->Contacts.Contains(C) ? 1 : 0;
	AddInfo(FString::Printf(TEXT("A %.1f %.1f, B %.1f %.1f: %d contacts, %d of them behind the camera, the one ahead %s"),
		A.X, A.Y, B.X, B.Y, Map->WaterContacts, BehindIn, Map->Contacts.Contains(Ahead) ? TEXT("in") : TEXT("out")));
	TestTrue(TEXT("the wader in view has its ripple (before: 17th, left out)"), Map->Contacts.Contains(Ahead));
	TestEqual(TEXT("the crowd behind the camera takes no slot"), BehindIn, 0);
	return !HasAnyErrors();
}
#endif
