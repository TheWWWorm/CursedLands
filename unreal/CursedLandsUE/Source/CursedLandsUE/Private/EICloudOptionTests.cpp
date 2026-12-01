#if WITH_DEV_AUTOMATION_TESTS
#include "EIGraphicsSettings.h"
#include "EIFormats_graphics_options.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// AUD-9e21752: Options blocked the Clouds row when the renderer had no cloud volumes (r.VolumetricCloud 0), though Off
// and Moving layer need none and the volume choices fall back to the moving layer (clouds.gd mode). The row now stays
// selectable there. A GPU renderer is needed: without one every graphics row is blocked for that reason.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICloudOptionWithoutVolumesTest, "CursedLands.Options.Graphics.CloudsWithoutVolumes",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEICloudOptionWithoutVolumesTest::RunTest(const FString& Parameters)
{
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance())
            {
                World = W;
                break;
            }
    if (!TestNotNull(TEXT("game world"), World)) return false;
    IConsoleVariable* Volumes = IConsoleManager::Get().FindConsoleVariable(TEXT("r.VolumetricCloud"));
    if (!TestNotNull(TEXT("r.VolumetricCloud"), Volumes)) return false;
    const int32 Was = Volumes->GetInt();
    ON_SCOPE_EXIT { Volumes->SetWithCurrentPriority(Was); };
    Volumes->SetWithCurrentPriority(0);
    // Before: "Cloud volumes are unavailable or disabled in the current renderer."
    const TCHAR* Block = EIGraphicsSettings::SelectionBlock(TEXT("gfx_clouds"), World);
    TestNull(TEXT("the Clouds row can be changed without cloud volumes"), Block);
    if (Block) AddInfo(Block);
    // What the choices then draw outdoors: Off, the moving layer, and the moving layer for both volume choices.
    TestEqual(TEXT("Off"), ei::graphics_options::effectiveCloudMode(0, false, true, false), 0);
    TestEqual(TEXT("Moving layer"), ei::graphics_options::effectiveCloudMode(1, false, true, false), 1);
    TestEqual(TEXT("a volume choice falls back"), ei::graphics_options::effectiveCloudMode(3, false, true, false), 1);
    return true;
}
#endif
