#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EIBackgroundMode.generated.h"

class APlayerController;

// CL-544 (the EID3D renderer's background limit and pause): the background_mode option, applied when the game's
// window goes behind another one and undone when it comes back. ei::options::background decides; this only caps the
// engine's frame rate and holds the campaign's pause. A pause the player or the game set itself is left alone.
UCLASS()
class CURSEDLANDSUE_API UEIBackgroundSubsystem : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	// The window's activation changed (Slate's application activation).
	void OnActivation(bool bActive);
	// The same for a given world and player (automation: an isolated world).
	void ApplyTo(UWorld* World, APlayerController* PC, bool bActive);
	bool IsCapped() const { return bCapped; }
	bool HoldsPause() const { return bPaused; }

private:
	FDelegateHandle ActivationHandle;
	bool bCapped = false, bPaused = false;
	float SavedMaxFps = 0.0f;
	// The cap this put on the engine; a different one found later was set by someone else (the options' limit).
	float AppliedMaxFps = 0.0f;
	TWeakObjectPtr<APlayerController> PausedBy;
};
