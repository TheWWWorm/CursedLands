#if WITH_DEV_AUTOMATION_TESTS
// AUD-2375367: Arena's camera attaches its Filmic curve while the environment's volume, under a saved sampled lighting
// mode, attached AgX at its own exposure and grade, so UE chained both curves on one frame. A world whose view owns
// its curve (EIDisplayTransform::OwnCurve, called by the Arena camera) keeps its volumes on the conventional display.
#include "EIDisplayTransform.h"
#include "EIFormats_gfx.h"
#include "Engine/Engine.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaDisplayCurveTest, "CursedLands.Development.Rendering.ArenaOwnsItsCurve",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaDisplayCurveTest::RunTest(const FString& Parameters)
{
	using namespace EIDisplayTransform;
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	UMaterialInterface* AgX = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/EI/M_EIPathTraceTonemap.M_EIPathTraceTonemap"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!TestNotNull(TEXT("the AgX curve is cooked"), AgX)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* Campaign = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	UWorld* Arena = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestTrue(TEXT("two worlds"), Campaign && Arena)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(Campaign);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(Arena);
	ON_SCOPE_EXIT {for (UWorld* World : {Campaign, Arena}) {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);}};
	APostProcessVolume* Field = Campaign->SpawnActor<APostProcessVolume>();
	APostProcessVolume* Board = Arena->SpawnActor<APostProcessVolume>();
	if (!TestTrue(TEXT("their environment volumes"), Field && Board)) return false;
	Initialize(Field);
	Initialize(Board);
	const auto HasAgX = [AgX](const APostProcessVolume* Post)
	{
		return Post->Settings.WeightedBlendables.Array.ContainsByPredicate([AgX](const FWeightedBlendable& B) {return B.Object == AgX;});
	};
	const FPostProcessSettings Defaults;
	const float Conventional = CalibrationBiasEV - ei::gfx::cameraEV100(Defaults.DepthOfFieldFstop, Defaults.CameraShutterSpeed, Defaults.CameraISO);

	// A saved sampled mode, as the menu applied it before the player entered Arena.
	ApplyToOwnedVolumes(Campaign, true, false, true);
	ApplyToOwnedVolumes(Arena, true, false, true);
	TestTrue(TEXT("the campaign takes AgX"), HasAgX(Field));
	TestTrue(TEXT("Arena too until its camera owns the curve"), HasAgX(Board));

	OwnCurve(Arena);
	TestFalse(TEXT("Arena's volume lets its AgX go (before: chained with Filmic)"), HasAgX(Board));
	TestTrue(TEXT("its conventional exposure"), FMath::IsNearlyEqual(Board->Settings.AutoExposureBias, Conventional, 1.e-5f));
	TestFalse(TEXT("and no sampled grade"), Board->Settings.bOverride_FilmToe && Board->Settings.FilmToe == .52f);
	for (int32 Repeat = 0; Repeat < 3; ++Repeat) ApplyToOwnedVolumes(Arena, true, false, true);
	TestFalse(TEXT("a later refresh in the sampled mode keeps it off"), HasAgX(Board));
	ApplyToOwnedVolumes(Campaign, true, false, true);
	TestTrue(TEXT("the campaign world keeps its AgX"), HasAgX(Field));
	ApplyToOwnedVolumes(Campaign, false, false, false);
	return !HasAnyErrors();
}
#endif
