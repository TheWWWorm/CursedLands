#include "EIBackgroundMode.h"

#include "EIFormats_options.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"

void UEIBackgroundSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// Slate's activation is the one Windows reports (FCoreDelegates' background pair is mobile only, EIDiagnostics).
	if (FSlateApplication::IsInitialized())
	{
		ActivationHandle = FSlateApplication::Get().OnApplicationActivationStateChanged().AddUObject(this, &UEIBackgroundSubsystem::OnActivation);
	}
}

void UEIBackgroundSubsystem::Deinitialize()
{
	if (ActivationHandle.IsValid() && FSlateApplication::IsInitialized())
	{
		FSlateApplication::Get().OnApplicationActivationStateChanged().Remove(ActivationHandle);
	}
	OnActivation(true);  // a quit from the background leaves no cap or pause behind
	Super::Deinitialize();
}

void UEIBackgroundSubsystem::OnActivation(bool bActive)
{
	UGameInstance* GI = GetGameInstance();
	UWorld* World = GI ? GI->GetWorld() : nullptr;
	ApplyTo(World, World && GI ? GI->GetFirstLocalPlayerController(World) : nullptr, bActive);
}

void UEIBackgroundSubsystem::ApplyTo(UWorld* World, APlayerController* PC, bool bActive)
{
	if (!GEngine)
	{
		return;
	}
	if (bActive)
	{
		if (bCapped)
		{
			// Only the cap this put there: a limit set behind the window (the options applied during an alt-tab) is
			// the front one now, and the saved one is out of date.
			if (GEngine->GetMaxFPS() == AppliedMaxFps) GEngine->SetMaxFPS(SavedMaxFps);
			bCapped = false;
		}
		// Only the pause this held, and only while it still stands (the player may have resumed it from the menu).
		if (bPaused)
		{
			if (APlayerController* By = PausedBy.Get(); By && By->IsPaused()) By->SetPause(false);
			bPaused = false;
			PausedBy.Reset();
		}
		return;
	}
	// A co-op host or guest is a listen server or client: its simulation keeps running for the other players.
	const bool bNetworked = World && World->GetNetMode() != NM_Standalone;
	if (bCapped && GEngine->GetMaxFPS() != AppliedMaxFps) SavedMaxFps = GEngine->GetMaxFPS();  // set while behind
	const float Front = bCapped ? SavedMaxFps : GEngine->GetMaxFPS();
	const ei::options::Background B = ei::options::background(EIOptions::Get("background_mode"), false, bNetworked, int(Front));
	if (B.fps > 0)
	{
		if (!bCapped)
		{
			SavedMaxFps = Front;
			bCapped = true;
		}
		GEngine->SetMaxFPS(float(B.fps));
		AppliedMaxFps = GEngine->GetMaxFPS();
	}
	// The pause is the campaign's (its play mode): the menus, the arena and autochess keep their own clocks.
	if (B.pause && !bPaused && World && World->GetAuthGameMode<AEIPlayGameMode>() && PC && !PC->IsPaused() && PC->SetPause(true))
	{
		bPaused = true;
		PausedBy = PC;
	}
}
