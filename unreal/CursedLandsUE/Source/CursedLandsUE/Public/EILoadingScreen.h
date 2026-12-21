#pragma once

#include "CoreMinimal.h"
#include "Containers/Ticker.h"
#include "EIFormats_bink.h"
#include "EIFormats_loading.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "EILoadingScreen.generated.h"

class FJsonObject;
class FEILoadingInput;
class SEILoadingView;
class SWindow;
class UTexture2D;
class UWorld;

// The zone load's progress picture (ui/loading_screen.gd): movies/progres*.bik
// by the zone's allod, 12 frames stepped by the load's stages and drawn at once,
// because the load holds the game thread. The picture sits on the window's own
// overlay, above the game view, so it outlives the level change. It stays over
// the finished world for the first frames, as the remake's does.
//
// Stages in the port's load order (AEIPlayGameMode::StartPlay): 0 begin, 1 terrain
// read (saved zone), 2 terrain built, 3 objects placed, 4 objects built, 5 units
// made, 6 parties deployed, 7 zone scripts started, 8 world actors, 9 zone state
// restored, 10 play started, 11 at the end. The remake's order differs (it restores
// the state before deploying), so these are its frames with the port's stages.
UCLASS()
class CURSEDLANDSUE_API UEILoadingScreen : public UGameInstanceSubsystem
{
	GENERATED_BODY()

public:
	static UEILoadingScreen* Get(const UObject* WorldContext);
	// CL-184: a switch between the main menu and Autochess reloads the level (Godot swaps its screens at once), which
	// held the last frame on screen through the load and the new world's first hitching frames. The loading picture goes
	// up at the click and stays until those frames settle (MapLoaded -> End -> TickCover); then the level opens.
	// Every seat's switch goes through here.
	static void OpenModeLevel(UObject* WorldContext, const FString& Options);
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// LoadingScreen.prepare, asked before OpenLevel so the old zone never shows
	// through: the zone's picture when it is known, else black until Begin.
	void Prepare(const FString& Zone, const FString& Allod, ei::loading::Kind InKind);
	// A saved game's zone from its info file.
	void PrepareSave(const FString& Slot);
	// LoadingScreen.begin, at the load's start: keeps a Prepare for the same movie.
	void Begin(const FString& Zone, const FString& Allod, ei::loading::Kind InKind);
	void BeginZone(const FString& Zone, ei::loading::Kind InKind);
	void Step(int32 Frame);
	void MapRead();
	// StartupScreen: the launch picture, over the menu while it builds; End plays its
	// remaining frames at 25 a second, each one presented.
	void Splash();
	// LoadingScreen.end: the last frame, then the cover goes after the first frames.
	void End();
	// Hold the last incomplete frame until the recovery world is ready.
	void AbortForRecovery(UWorld* World);
	bool IsUp() const { return bUp; }
	bool BlocksGameplayInput() const { return bUp && !bSplash && View.IsValid() && Window.IsValid(); }

	void Fields(FJsonObject& J) const;

	// The stages shown ("0 1 2 ..."), the load count and the last load's movie.
	FString FramesShown, LastMovie;
	int32 Loads = 0, Shots = 0, CoverFrames = 0, Removed = 0;
	// AUD-80685b7: the cover counts the game viewport's presented draws (UGameViewportClient::OnViewportRendered),
	// as loading_screen.gd waits for frame_post_draw, not core ticks; ticks while it waited, and whether it fell back
	// to ticks because no viewport drew at all (a run without one).
	int32 CoverTicks = 0;
	bool bCoverTickFallback = false;
	float ShotLuma = -1.0f;

private:
	TSharedPtr<FEILoadingInput> Input;
	TSharedPtr<SEILoadingView> View;
	TWeakPtr<SWindow> Window;
	TUniquePtr<ei::bink::Movie> Movie;
	UPROPERTY()
	TObjectPtr<UTexture2D> Texture;
	TArray<uint8> Pixels;
	FTSTicker::FDelegateHandle TickHandle;
	// CL-160: a co-op session's play world waits for its seat's activation (EICoopBroadcast::GuestLoadEnd) after
	// the map load; the deadline ends the cover if the session never activates.
	FTSTicker::FDelegateHandle SessionHandle;
	double SessionDeadline = 0.0;
	int32 SessionLoad = 0;
	FDelegateHandle PostLoadHandle;
	TWeakObjectPtr<UWorld> FailedWorld;
	FString MovieName;
	ei::loading::Kind Kind = ei::loading::Kind::NewZone;
	int32 Decoded = -1;
	int32 StartupFilmsEnded = 0;
	int32 Drawn = 0, Stable = 0;
	FDelegateHandle ViewportDrawn;
	double LastViewportDraw = 0.0;
	void OnViewportDrawn(class FViewport* Viewport);
	bool bUp = false, bFinishing = false, bSplash = false, bSplashDone = false;
	double SplashNext = 0.0;
	bool Attach();
	void OpenMovie(const FString& Name);
	void Show(int32 Frame);
	void Draw();
	void Remove();
	void Shot(int32 Frame);
	bool TickCover(float Delta);
	friend class FEILoadingCoverStallTest;  // CL-692
	bool TickSessionCover(float Delta);
	void MapLoaded(UWorld* World);
};
