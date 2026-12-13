#if WITH_DEV_AUTOMATION_TESTS
// AUD-1e10b08: the message log fitted a height-only transform, so at 360 x 800 both tabs lay outside the screen and
// could not be tapped. ClickLog now maps through the drawn layout (ei::hud::logLayout).
#include "EIFormats_hud.h"
#include "EIHUD.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILogPortraitClickTest, "CursedLands.Campaign.Hud.LogTabsReachablePortrait",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILogPortraitClickTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const ei::hud::MessageLog SavedWas = AEIHUD::SavedLog;  // ClickLog writes the static the next zone starts from
	ON_SCOPE_EXIT { AEIHUD::SavedLog = SavedWas; World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIHUD* Hud = World->SpawnActor<AEIHUD>();
	if (!TestNotNull(TEXT("a HUD"), Hud)) return false;

	// Is there a point on the W x H screen where a tap switches the log from StartMode to the other tab?
	const auto Reachable = [&](int32 W, int32 H, int32 StartMode)
	{
		for (int32 Y = 0; Y < H / 2; Y += 3)
			for (int32 X = 0; X < W; X += 3)
			{
				Hud->Log = ei::hud::MessageLog();
				Hud->Log.mode = StartMode;
				if (Hud->ClickLog(float(X), float(Y), float(W), float(H)) && Hud->Log.mode == 1 - StartMode) return true;
			}
		return false;
	};
	TestTrue(TEXT("landscape: the Collected Items tab can be tapped"), Reachable(800, 600, 0));
	TestTrue(TEXT("landscape: the Messages tab can be tapped"), Reachable(800, 600, 1));
	TestTrue(TEXT("portrait 360 x 800: the Collected Items tab can be tapped (before: its box was off-screen)"), Reachable(360, 800, 0));
	TestTrue(TEXT("portrait 360 x 800: the Messages tab can be tapped"), Reachable(360, 800, 1));
	return !HasAnyErrors();
}
#endif
