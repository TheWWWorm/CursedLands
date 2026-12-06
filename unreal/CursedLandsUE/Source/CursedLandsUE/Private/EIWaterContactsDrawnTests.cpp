#if WITH_DEV_AUTOMATION_TESTS
// AUD-6bb614f, AUD-598c66d: a wader's wake was admitted against its integer metre cell's water level (the higher of
// the cell's diagonal liquid vertices) and the capsule's height, so on a sloped shore a hero standing clear of the
// drawn water rippled it, and a body lying under the surface (its capsule still crossing it) did too. Now the drawn
// surface decides, as water_interaction.gd _admit: the highest liquid triangle under the root (ei::falls::Surface,
// the material's level offset and the shader's vertex waves) against the posed figure's bounds (vertical_bounds).
// Stock heroes in zone8's water; vertex waves off (a map actor spawned alone), so the drawn surface is the still one.
#include "EIFigureComponent.h"
#include "EIFormats_water.h"
#include "EIFormats_waterfall.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWaterContactsDrawnTest, "CursedLands.Rendering.Water.ContactsFollowTheDrawnSurface",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIWaterContactsDrawnTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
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
	World->SetGameInstance(Data->GetGameInstance());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	APlayerController* PC = World->SpawnActor<APlayerController>();
	if (PC && !PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
	}
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("the world's player and its camera"), PC && PC->PlayerCameraManager && World->GetFirstPlayerController() == PC)) return false;
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };
	FString Failure;
	if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone8"), TEXT("zone8"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	if (!TestFalse(TEXT("no vertex waves (the still surface)"), Map->bVertexWaves)) return false;

	// The reference: the drawn liquid as the map shows it, at the authored levels.
	const ei::Terrain* T = Map->TerrainData();
	const std::array<bool, 64> NoLava{};
	const ei::falls::Surface Drawn(*T, NoLava, std::vector<float>(64, 0.0f));
	const int32 W = T->sectorsX * 32, H = T->sectorsY * 32;
	// A shore point whose cell level stands 0.4 to 1.2 m over the drawn water there, and the deepest water.
	FVector2D Shore(-1.0), Deep(-1.0);
	float ShoreLevel = 0, ShoreDrawn = 0, DeepDrawn = 0, DeepDepth = 0;
	for (int32 Y = 2; Y < H - 2; ++Y)
		for (int32 X = 2; X < W - 2; ++X)
		{
			const size_t At = size_t(Y) * size_t(W) + size_t(X);
			const int Ground = At < T->liquidGround.size() ? T->liquidGround[At] : 255;
			if (!FMath::IsFinite(T->water[At]) || Ground == ei::water::LavaGround || Ground == ei::water::SwampGround) continue;
			for (const FVector2D P : {FVector2D(X + 0.5, Y + 0.5), FVector2D(X + 0.25, Y + 0.25), FVector2D(X + 0.75, Y + 0.75)})
			{
				const ei::falls::SurfaceHit Hit = Drawn.sample({float(P.X), float(P.Y)});
				if (!Hit.valid) continue;
				if (Shore.X < 0.0 && T->water[At] - Hit.height >= 0.4f && T->water[At] - Hit.height <= 1.2f && Hit.height - T->heightAt(P.X, P.Y) > -0.2f)
				{
					Shore = P;
					ShoreLevel = T->water[At];
					ShoreDrawn = Hit.height;
				}
				const float Depth = Hit.height - T->heightAt(P.X, P.Y);
				if (Depth > DeepDepth && FMath::IsNearlyEqual(Hit.height, T->water[At], 0.01f))
				{
					Deep = P;
					DeepDrawn = Hit.height;
					DeepDepth = Depth;
				}
			}
		}
	AddInfo(FString::Printf(TEXT("shore (%.2f, %.2f): cell level %.2f m, drawn %.2f m; deep (%.2f, %.2f): drawn %.2f m, %.2f m deep"),
		Shore.X, Shore.Y, ShoreLevel, ShoreDrawn, Deep.X, Deep.Y, DeepDrawn, DeepDepth));
	if (!TestTrue(TEXT("a sloped shore point"), Shore.X >= 0.0) || !TestTrue(TEXT("water over 1.5 m deep"), DeepDepth > 1.5f)) return false;

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	AEIUnit* Hero = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	if (!TestTrue(TEXT("a stock hero"), Hero && Hero->Figure)) return false;
	UEIFigureComponent* F = Hero->Figure;
	const float Half = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() / 100.0f;

	// Puts the hero at the EI point with its posed figure's lowest (or highest) part at Z metres; looks at it.
	const auto Place = [&](const FVector2D& P, float Z, bool bTop)
	{
		Hero->SetActorLocation(FVector(P.X * 100.0, -P.Y * 100.0, Z * 100.0));
		FBox Box(ForceInit);
		F->PartBounds(FString(), Box);
		const double Off = Z * 100.0 - (bTop ? Box.Max.Z : Box.Min.Z);
		Hero->SetActorLocation(Hero->GetActorLocation() + FVector(0.0, 0.0, Off));
		FMinimalViewInfo POV;
		POV.FOV = 60.0f;
		POV.Location = Hero->GetActorLocation() + FVector(-2000.0, 0.0, 400.0);
		POV.Rotation = (Hero->GetActorLocation() - POV.Location).Rotation();
		PC->PlayerCameraManager->SetCameraCachePOV(POV);
	};
	const auto Admitted = [&]
	{
		Map->UpdateContacts(0.05f);
		return Map->ContactInputs.Contains(Hero);
	};
	const auto CapsuleCrosses = [&](float Level)
	{
		const float Z = float(Hero->GetActorLocation().Z / 100.0);
		return !(Z - Half > Level + 0.04f || Z + Half < Level - 0.04f);
	};

	// The shore: feet 0.12 m over the drawn water, inside the cell's level (the old rule admitted it).
	Place(Shore, ShoreDrawn + 0.12f, false);
	TestTrue(TEXT("the shore stance: the capsule reaches the cell's level"), CapsuleCrosses(ShoreLevel));
	TestFalse(TEXT("a hero clear of the drawn shore water makes no wake"), Admitted());
	Place(Shore, ShoreDrawn - 0.1f, false);
	TestTrue(TEXT("feet in the drawn shore water make a wake"), Admitted());

	// The deep water: standing, the hero crosses the surface; lying flat (its death pose, still alive) wholly under
	// it, its capsule still crosses but the figure is under water: no wake.
	Place(Deep, DeepDrawn - 1.0f, false);
	TestTrue(TEXT("a hero standing in deep water makes a wake"), Admitted());
	const FString Death = Hero->PickActionClip(TEXT("death"));
	if (!TestTrue(TEXT("a death clip"), !Death.IsEmpty() && F->HasClip(Death))) return false;
	F->Resume(Death, 1.0f, 30.0f);
	Place(Deep, DeepDrawn - 0.25f, true);
	FBox Lying(ForceInit);
	F->PartBounds(FString(), Lying);
	AddInfo(FString::Printf(TEXT("lying figure %.2f..%.2f m, capsule %.2f..%.2f m, surface %.2f m"), Lying.Min.Z / 100.0,
		Lying.Max.Z / 100.0, Hero->GetActorLocation().Z / 100.0 - Half, Hero->GetActorLocation().Z / 100.0 + Half, DeepDrawn));
	TestTrue(TEXT("the lying pose is low (under 1 m tall)"), (Lying.Max.Z - Lying.Min.Z) < 100.0);
	TestTrue(TEXT("lying under water: the capsule still crosses the surface"), CapsuleCrosses(DeepDrawn));
	TestFalse(TEXT("a body lying under the surface makes no wake"), Admitted());
	return !HasAnyErrors();
}
#endif
