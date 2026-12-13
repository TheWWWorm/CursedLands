#if WITH_DEV_AUTOMATION_TESTS
// AUD-ecd4155: the sun's light function carries both the land's own sun shadow (sampled lighting) and the moving
// cloud layer's shadow. Made first for the land, it never got the layer's noise (bound only at creation), so a later
// Moving layer cast no pattern; with Cloud shadows off the tick kept writing the layer's shadow into it. Godot gates the
// sheet's shadow on its own row (clouds.gd). Now the noise is bound whenever both exist and the shadow follows the row,
// while the land keeps the material.
#include "EIDaylightSubsystem.h"
#include "EIOptions.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICloudSheetShadowTest, "CursedLands.Rendering.Clouds.SheetShadowWithLandSun",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEICloudSheetShadowTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const int32 OldShadows = EIOptions::Get("gfx_cloud_shadows");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_cloud_shadows", OldShadows); };
	EIOptions::Set("gfx_cloud_shadows", 1);

	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	ADirectionalLight* SunActor = World->SpawnActor<ADirectionalLight>();
	UDirectionalLightComponent* Light = SunActor ? Cast<UDirectionalLightComponent>(SunActor->GetLightComponent()) : nullptr;
	if (!TestTrue(TEXT("daylight and sun"), Day && Light)) return false;
	Day->Sun = SunActor;
	Day->Zone.allod = "gipat";
	Light->bCastCloudShadows = true;
	// Sampled lighting's land sun field: the light function is made for it, with no moving layer yet.
	Day->SetLandSun(UTexture2D::CreateTransient(4, 4), FLinearColor(4.0f, 4.0f, 0.0f, 0.0f));
	Day->RefreshCloudSheet(0);
	UMaterialInstanceDynamic* Function = Day->CloudSheetShadow.Get();
	if (!TestNotNull(TEXT("the light function for the land's sun"), Function)) return false;
	TestTrue(TEXT("on the sun"), Light->LightFunctionMaterial == Function);

	FLinearColor Lamp;
	if (Function->GetVectorParameterValue(FName(TEXT("LocalLamp")), Lamp))
	{
		TestEqual(TEXT("directional ray is unchanged"), Lamp.A, 0.f);
		auto* Point = NewObject<UPointLightComponent>(SunActor);
		Point->RegisterComponent();
		Point->SetCastShadows(true);
		Point->SetWorldLocation(FVector(100, 200, 300));
		Day->UpdateLandShadow(*Point, true);
		auto* Local = Cast<UMaterialInstanceDynamic>(Point->LightFunctionMaterial);
		if (!TestNotNull(TEXT("shadowed local light uses the field"), Local)) return false;
		UTexture* Height = nullptr;
		Local->GetTextureParameterValue(FName(TEXT("LandSun")), Height);
		TestTrue(TEXT("same terrain height texture"), Height == Day->LandSunField.Get());
		Point->SetWorldLocation(FVector(210, 220, 320));
		Day->UpdateLandShadow(*Point, true);
		Local->GetVectorParameterValue(FName(TEXT("LocalLamp")), Lamp);
		TestTrue(TEXT("local ray follows the light"), Lamp == FLinearColor(210.f, 220.f, 320.f, 1.f));
		Day->UpdateLandShadow(*Point, false);
		TestNull(TEXT("raster release"), Point->LightFunctionMaterial.Get());
		Point->SetCastShadows(false);
		Day->UpdateLandShadow(*Point, true);
		TestNull(TEXT("no shadow on the unshadowed share"), Point->LightFunctionMaterial.Get());
		AddInfo(TEXT("CL-708 local terrain light function exercised"));
	}
	else AddWarning(TEXT("CL-708 requires regenerated M_EICloudSheetShadow"));

	// Moving layer: the same material now samples the layer. Before: no noise on it.
	Day->RefreshCloudSheet(1);
	UTexture* Noise = nullptr;
	Function->GetTextureParameterValue(FName(TEXT("SheetNoise")), Noise);
	TestTrue(TEXT("the layer's noise reaches the land's material"), Noise != nullptr && Noise == Day->CloudSheetNoise.Get());
	TestTrue(TEXT("same material"), Day->CloudSheetShadow.Get() == Function);
	Day->TickCloudSheet(0.1f);
	float Shadow = -1.0f;
	Function->GetScalarParameterValue(FName(TEXT("SheetShadow")), Shadow);
	TestEqual(TEXT("cloud shadows on: the layer's shadow"), Shadow, Day->CloudSheet.shadow, 0.0001f);
	TestTrue(TEXT("the layer casts a shadow here"), Shadow > 0.0f);

	// Cloud shadows off (RefreshGraphics turns the sun's cloud shadows off): no layer shadow, the land keeps its own.
	EIOptions::Set("gfx_cloud_shadows", 0);
	Light->bCastCloudShadows = false;
	Day->RefreshCloudSheet(1);
	Day->TickCloudSheet(0.1f);
	Function->GetScalarParameterValue(FName(TEXT("SheetShadow")), Shadow);
	TestEqual(TEXT("cloud shadows off: none from the layer (before: its shadow)"), Shadow, 0.0f);
	TestTrue(TEXT("the land's sun shadow keeps the light function"), Light->LightFunctionMaterial == Function);
	return !HasAnyErrors();
}
#endif
