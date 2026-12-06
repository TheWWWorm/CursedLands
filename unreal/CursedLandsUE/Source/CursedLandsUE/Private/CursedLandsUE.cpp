#include "Modules/ModuleManager.h"
#include "CoreGlobals.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/CoreDelegates.h"
#include "EIArtUpscale.h"

// EIBackground.cpp: the background-throttling opt-out (Alt+Tab).
bool EIDisableBackgroundThrottling();

// A cooked Development build (what the project packages) would still draw the engine's developer lines over the game:
// texture pool warnings, on-screen debug messages and the 'DisableAllScreenMessages' hint. The editor keeps them
// (its "Preparing Shaders" lines come from managers a cooked build does not have); -EIScreenMessages shows them in a
// game, as does the engine's EnableAllScreenMessages command.
// GitHub #318: 'TEXTURE STREAMING POOL OVER ... BUDGET' and 'Video memory has been exhausted' still showed in 2.0.0.
// FEngineLoop::Init turns the screen messages back on after the module's startup and after OnPostEngineInit
// (LaunchEngineLoop.cpp: GAreScreenMessagesEnabled = !GIsDumpingMovie && !GIsDemoMode), so they are turned off
// again when the engine loop's start completes; the renderer's video memory line has a switch of its own
// (r.DemotedLocalMemoryWarning).
namespace EIScreenMessages
{
bool Hidden()
{
	return !GIsEditor && !FParse::Param(FCommandLine::Get(), TEXT("EIScreenMessages"));
}

void Hide()
{
	if (!Hidden()) return;
	GAreScreenMessagesEnabled = false;
	if (GEngine) GEngine->bEnableOnScreenDebugMessages = false;
	if (IConsoleVariable* Demoted = IConsoleManager::Get().FindConsoleVariable(TEXT("r.DemotedLocalMemoryWarning")))
		Demoted->Set(0, ECVF_SetByCode);
}
}

class FEIGameModule : public FDefaultGameModuleImpl
{
	FDelegateHandle ArtPreExit;

	virtual void StartupModule() override
	{
		ArtPreExit = FCoreDelegates::OnEnginePreExit.AddStatic(&EIArtUpscale::Shutdown);
		const bool bUnthrottled = EIDisableBackgroundThrottling();
		UE_LOG(LogTemp, Display, TEXT("EIBackground: power throttling %s"), bUnthrottled ? TEXT("off") : TEXT("unchanged"));
		// Each stage of the engine's start that can turn them on again: the module's startup, the engine's creation
		// (its debug-message queue, the ray tracing geometry budget warning) and the end of FEngineLoop::Init.
		EIScreenMessages::Hide();
		FCoreDelegates::GetOnPostEngineInit().AddStatic(&EIScreenMessages::Hide);
		FCoreDelegates::OnFEngineLoopInitComplete.AddStatic(&EIScreenMessages::Hide);
	}

	virtual void ShutdownModule() override
	{
		FCoreDelegates::OnEnginePreExit.Remove(ArtPreExit);
		EIArtUpscale::Shutdown();
	}
};

IMPLEMENT_PRIMARY_GAME_MODULE(FEIGameModule, CursedLandsUE, "CursedLandsUE");
