#if WITH_DEV_AUTOMATION_TESTS
// The raster light's sky leaking (ei::gfx::LumenSkyLeaking) was rebuilt for twice, 0 -> 0.5 -> 1 (GitHub #178). It is
// tuned without a build now: the console variable ei.SkyLeaking, read by UEIDaylightSubsystem::TunedSkyLeaking for
// the play scene's daylight and the bare map mode alike. Unset (below 0) the built-in value stays, bit for bit.
#include "EIDaylightSubsystem.h"
#include "EIFormats_gfx.h"
#include "Engine/Engine.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISkyLeakingTuneTest, "CursedLands.Rendering.Daylight.SkyLeakingTunedWithoutBuild",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEISkyLeakingTuneTest::RunTest(const FString& Parameters)
{
	IConsoleVariable* Tune = IConsoleManager::Get().FindConsoleVariable(TEXT("ei.SkyLeaking"));
	if (!TestNotNull(TEXT("the console variable ei.SkyLeaking"), Tune) || !TestNotNull(TEXT("engine"), GEngine)) return false;
	const float Before = Tune->GetFloat();
	ON_SCOPE_EXIT { Tune->Set(Before, ECVF_SetByCode); };

	// The rule both modes read.
	Tune->Set(-1.0f, ECVF_SetByCode);
	TestEqual(TEXT("unset: the built-in value"), UEIDaylightSubsystem::TunedSkyLeaking(ei::gfx::LumenSkyLeaking), ei::gfx::LumenSkyLeaking);
	TestEqual(TEXT("unset: whatever default the caller has"), UEIDaylightSubsystem::TunedSkyLeaking(0.37f), 0.37f);
	Tune->Set(0.25f, ECVF_SetByCode);
	TestEqual(TEXT("set: the tuned value"), UEIDaylightSubsystem::TunedSkyLeaking(ei::gfx::LumenSkyLeaking), 0.25f);
	Tune->Set(0.0f, ECVF_SetByCode);
	TestEqual(TEXT("0 is a value, not unset"), UEIDaylightSubsystem::TunedSkyLeaking(ei::gfx::LumenSkyLeaking), 0.0f);
	Tune->Set(7.0f, ECVF_SetByCode);
	TestEqual(TEXT("above 1 is 1"), UEIDaylightSubsystem::TunedSkyLeaking(0.5f), 1.0f);

	// The daylight gives it to the level's post volumes. Whether this world is raster lit depends on the saved
	// lighting mode and the assets; the leaking follows it either way (0 outside the raster light).
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	APostProcessVolume* Post = World->SpawnActor<APostProcessVolume>();
	if (!TestTrue(TEXT("daylight and a post volume"), Day && Post)) return false;
	Post->bUnbound = true;
	Post->Settings.bOverride_LumenSkylightLeaking = true;
	Post->Settings.LumenSkylightLeaking = 0.9f;
	Day->Zone.allod = "gipat";
	Day->Lights = ei::daylight::parseLights(std::string());
	Day->bLightsFound = true;

	Tune->Set(0.25f, ECVF_SetByCode);
	Day->Apply(12.0f);
	const bool bRaster = Day->bRasterLit && !Day->HasSceneOverride();
	AddInfo(FString::Printf(TEXT("raster lit: %d"), bRaster ? 1 : 0));
	TestEqual(TEXT("the tuned leaking is applied"), Day->AppliedSkyLeaking, bRaster ? 0.25f : 0.0f);
	TestEqual(TEXT("the post volume has it"), Post->Settings.LumenSkylightLeaking, Day->AppliedSkyLeaking);
	TestEqual(TEXT("the daylight remembers the tuning it applied"), Day->AppliedSkyTuning, 0.25f);

	Tune->Set(-1.0f, ECVF_SetByCode);
	Day->Apply(12.0f);
	TestEqual(TEXT("unset again: the built-in value is back"), Day->AppliedSkyLeaking, bRaster ? ei::gfx::LumenSkyLeaking : 0.0f);
	TestEqual(TEXT("the post volume follows"), Post->Settings.LumenSkylightLeaking, Day->AppliedSkyLeaking);
	TestEqual(TEXT("no tuning remembered"), Day->AppliedSkyTuning, -1.0f);

	// A zone without a lights file keeps its level's lights (AUD-9554195) and still remembers the tuning it saw:
	// otherwise Tick would ask for an Apply every frame while ei.SkyLeaking is set.
	Day->bLightsFound = false;
	Tune->Set(0.5f, ECVF_SetByCode);
	const int32 Applies = Day->Applies;
	Day->Apply(12.0f);
	TestEqual(TEXT("the level's lights stay"), Day->Applies, Applies);
	TestEqual(TEXT("the skipped Apply remembers the tuning"), Day->AppliedSkyTuning, 0.5f);
	return !HasAnyErrors();
}
#endif
