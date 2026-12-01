// Port audit AUD-f0320fd: the figure materials (FigureMaterial, LayeredMaterial) outlive a zone, and gfx_sharp_units
// and gfx_materials were applied only when a material missed the cache, whose keys left them out. A change "on the
// next zone" kept the old look on every figure whose texture and gear had been seen before. The settings are part of
// the key now.
#include "EIGameData.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureMaterialSettingsTest, "CursedLands.Figure.MaterialsFollowTheSettings",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFigureMaterialSettingsTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Data = Open;
				break;
			}
	if (!TestNotNull(TEXT("open game data"), Data)) return false;
	const int32 OldSharp = EIOptions::Get("gfx_sharp_units"), OldSurfaces = EIOptions::Get("gfx_materials");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_sharp_units", OldSharp);
		EIOptions::Set("gfx_materials", OldSurfaces);
	};
	const auto Sharp = [](UMaterialInstanceDynamic* M)
	{
		float V = -1.0f;
		return M && M->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Sharp")), V) ? V : -1.0f;
	};
	const auto Surfaced = [](UMaterialInstanceDynamic* M)
	{
		float V = -1.0f;
		return M && M->GetScalarParameterValue(FMaterialParameterInfo(TEXT("SurfaceOn")), V) && V > 0.5f;
	};

	// A plain figure texture, made with sharp units on, then asked for again after the option is turned off.
	EIOptions::Set("gfx_sharp_units", 1);
	UMaterialInstanceDynamic* SharpOn = Data->FigureMaterial(TEXT("unhuma"));
	if (!TestNotNull(TEXT("a figure material"), SharpOn)) return false;
	TestEqual(TEXT("sharp units on: Sharp 1"), Sharp(SharpOn), 1.0f);
	EIOptions::Set("gfx_sharp_units", 0);
	UMaterialInstanceDynamic* SharpOff = Data->FigureMaterial(TEXT("unhuma"));
	TestTrue(TEXT("the next figure after the change is not the old material"), SharpOff && SharpOff != SharpOn);
	TestEqual(TEXT("sharp units off: Sharp 0"), Sharp(SharpOff), 0.0f);
	EIOptions::Set("gfx_sharp_units", 1);
	TestTrue(TEXT("back on: the material of those settings again"), Data->FigureMaterial(TEXT("unhuma")) == SharpOn);

	// A geared figure's layered material with surfaces, made with gfx_materials on, then off.
	const std::vector<std::array<float, 3>> Surfaces = {{0.5f, 0.5f, 0.5f}};
	EIOptions::Set("gfx_materials", 1);
	UMaterialInstanceDynamic* SurfacesOn = Cast<UMaterialInstanceDynamic>(Data->LayeredMaterial(TEXT("unhuma"), {TEXT("pl_08.st.0")}, &Surfaces));
	if (!TestNotNull(TEXT("a layered material"), SurfacesOn)) return false;
	EIOptions::Set("gfx_materials", 0);
	UMaterialInstanceDynamic* SurfacesOff = Cast<UMaterialInstanceDynamic>(Data->LayeredMaterial(TEXT("unhuma"), {TEXT("pl_08.st.0")}, &Surfaces));
	TestTrue(TEXT("materials off: a new layered material"), SurfacesOff && SurfacesOff != SurfacesOn);
	TestFalse(TEXT("materials off: no surface texture"), Surfaced(SurfacesOff));
	return !HasAnyErrors();
}

#endif
