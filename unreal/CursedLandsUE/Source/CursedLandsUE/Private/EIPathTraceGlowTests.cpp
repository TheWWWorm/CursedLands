#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITORONLY_DATA
// AUD-fa77ba0: the sampled modes' AgX material ran before the engine's bloom and returned the curved, display-range
// scene (at most 1/E, about 0.83), which never reached the bloom threshold of 1: path-traced lava, fire and magic did
// not glow. The cooked curve now replaces the engine's tonemapper and adds the engine's HDR bloom (the replacing
// tonemapper's input 2) to the scene before the curve, as Godot adds its glow, and encodes the result for the display.
#include "Materials/Material.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPathTraceGlowTest, "CursedLands.Development.Rendering.PathTraceCurveTakesBloom",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPathTraceGlowTest::RunTest(const FString& Parameters)
{
	UMaterial* AgX = LoadObject<UMaterial>(nullptr, TEXT("/Game/EI/M_EIPathTraceTonemap.M_EIPathTraceTonemap"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!TestNotNull(TEXT("the AgX curve (create_assets.py pt_tonemap)"), AgX)) return false;
	TestEqual(TEXT("it replaces the engine's tonemapper, after the bloom (before: BL_SceneColorBeforeBloom)"),
		int32(AgX->BlendableLocation.GetValue()), int32(BL_ReplacingTonemapper));
	const UMaterialExpressionCustom* Curve = nullptr;
	for (UMaterialExpression* Expression : AgX->GetExpressions())
		if (const auto* Custom = Cast<UMaterialExpressionCustom>(Expression)) Curve = Custom;
	if (!TestNotNull(TEXT("its curve node"), Curve)) return false;
	const auto Source = [Curve](FName Name) -> int32
	{
		for (const FCustomInput& Input : Curve->Inputs)
			if (Input.InputName == Name)
				if (const auto* Scene = Cast<UMaterialExpressionSceneTexture>(Input.Input.Expression)) return int32(Scene->SceneTextureId.GetValue());
		return -1;
	};
	TestEqual(TEXT("In is the HDR scene"), Source(TEXT("In")), int32(PPI_PostProcessInput0));
	TestEqual(TEXT("B is the engine's combined bloom"), Source(TEXT("B")), int32(PPI_PostProcessInput2));
	TestTrue(TEXT("the bloom is added before the curve, at the pre-exposed scale of the approved picture"),
		Curve->Code.Contains(TEXT("max((In + B) * E, 0.0)")));
	TestTrue(TEXT("and the output is display-encoded sRGB, as the engine's tonemapper would write it"),
		Curve->Code.Contains(TEXT("1.055 * pow(c, 1.0 / 2.4) - 0.055")));
	return !HasAnyErrors();
}
#endif
