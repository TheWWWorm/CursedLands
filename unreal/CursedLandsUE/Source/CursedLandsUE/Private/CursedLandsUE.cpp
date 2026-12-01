#include "Modules/ModuleManager.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "Misc/CoreDelegates.h"
#include "EIArtUpscale.h"

// EIBackground.cpp: the background-throttling opt-out (Alt+Tab).
bool EIDisableBackgroundThrottling();

// A cooked Development build (what the project packages) would still draw the engine's developer lines over the game:
// texture pool warnings, on-screen debug messages and the 'DisableAllScreenMessages' hint. The editor binary
// keeps them (its "Preparing Shaders" lines come from managers a cooked build does not have).
class FEIGameModule : public FDefaultGameModuleImpl
{
	FDelegateHandle ArtPreExit;

	virtual void StartupModule() override
	{
		ArtPreExit = FCoreDelegates::OnEnginePreExit.AddStatic(&EIArtUpscale::Shutdown);
		const bool bUnthrottled = EIDisableBackgroundThrottling();
		UE_LOG(LogTemp, Display, TEXT("EIBackground: power throttling %s"), bUnthrottled ? TEXT("off") : TEXT("unchanged"));
#if !WITH_EDITOR
		GAreScreenMessagesEnabled = false;
		// LaunchEngineLoop can restore the global display flag after module startup. Once the engine exists,
		// disable its debug-message queue as well, including the ray tracing geometry budget warning.
		FCoreDelegates::GetOnPostEngineInit().AddLambda([]
		{
			if (GEngine) GEngine->bEnableOnScreenDebugMessages = false;
		});
#endif
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEnginePreExit.Remove(ArtPreExit);
		EIArtUpscale::Shutdown();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FEIGameModule, CursedLandsUE, "CursedLandsUE");
