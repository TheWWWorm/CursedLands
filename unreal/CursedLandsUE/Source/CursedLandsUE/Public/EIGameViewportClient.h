#pragma once

#include "CoreMinimal.h"
#include "Engine/GameViewportClient.h"
#include "EIFormats_touch.h"
#include "EIGameViewportClient.generated.h"

class SEIGameCursor;

// The game viewport on every platform (Config/DefaultEngine.ini). On Android the menus, HUD and play controls read the mouse
// (APlayerController::GetMousePosition, EKeys::LeftMouseButton). A touch the viewport client does not consume comes
// back from Slate as a mouse press, move and release at the touched point (FSlateApplication bTouchFallbackToMouse),
// so on a phone one finger is the mouse until the Godot build's touch screens are ported.
UCLASS()
class CURSEDLANDSUE_API UEIGameViewportClient : public UGameViewportClient
{
	GENERATED_BODY()

public:
	virtual TOptional<TSharedRef<SWidget>> MapCursor(FViewport* InViewport, const FCursorReply& CursorReply) override;
	virtual bool InputTouch(FViewport* const InViewport, const FTouchId TouchId, const ETouchType::Type Type, const FVector2D& TouchLocation, const float Force, const uint64 Timestamp) override;
	// The engine answers only while Slate counts a mouse as attached, which on a phone a quick tap never is, and the
	// replayed press does not move the viewport's cached cursor (it read 0,0): the menu's signpost took only a held
	// press. The finger's last point (InputTouch) stands in, as Godot's emulated mouse events carry the touch position.
	virtual bool GetMousePosition(FVector2D& MousePosition) const override;
	virtual void Tick(float DeltaTime) override;
	// Touch gestures in a played world (TouchInput): taps clicked on release, world drags and two fingers move, turn
	// and zoom the camera, a hold never clicks. Counted for the smoke log.
	int32 TouchClicks = 0, TouchPans = 0, TouchPairs = 0, TouchCameraHeld = 0;
	// A pan or pinch moves the camera only while the seat's field camera is free (camera_rig.gd _input_blocked, the
	// seat's FieldCameraBlocked), checked on every event (AUD-969144b: a gesture begun over the world kept moving the
	// camera after the journal or a conversation opened). The same gate on the host and a guest.
	static bool TouchCameraAllowed(const APlayerController* PC);
	// Android hands ACTION_CANCEL to Unreal as an ordinary touch end, and the release clicked when the finger had not
	// moved (AUD-de2ec40; Godot forwards InputEventScreenTouch.canceled). The platform's input callback notes each
	// motion action here first (the masked action and its pointer ids, AMOTION_EVENT_ACTION_*), and the end of a
	// cancelled finger releases as cancelled. A new touch-down of that finger clears an unused note.
	static void NoteSystemTouch(int32 MaskedAction, TConstArrayView<int32> Pointers);
	static bool TakeCancelled(int32 Finger);
	// One touch of a played world through the recognizer (InputTouch on Android); the events it gives are Carried.
	std::vector<ei::touch::Event> TouchStep(int32 Finger, ETouchType::Type Type, ei::touch::Point At, bool bOverUi, int32 NowMs);
	// The app lost focus (TouchInput NOTIFICATION_APPLICATION_FOCUS_OUT -> cancel_gesture): the gesture ends unclicked.
	void CancelGesture();
	// A world gesture begins: the touch target from the screen's density (TouchInput.target_pixels), the recognizer's
	// last tap kept for a double tap.
	void BeginWorldGesture(int32 Dpi);

	// A level change keeps the viewport's widgets (UEngine::LoadMap does not clear them). A widget added during a
	// level that has gone, which nothing but the viewport holds any more, can never be closed again: the Load screen
	// of a game over stayed over the loaded level with the old level's frozen grey frame and took its mouse (issue
	// 174). Those are removed after every collection and every tick. A widget its owner still holds (the console,
	// the co-op overlay, the FPS counter) is left alone.
	virtual void AddViewportWidgetContent(TSharedRef<class SWidget> ViewportContent, const int32 ZOrder = 0) override;
	virtual void RemoveViewportWidgetContent(TSharedRef<class SWidget> ViewportContent) override;
	virtual void BeginDestroy() override;
	// Removes them (not under -EIKeepWorldWidgets, the behaviour before, for the check's control run).
	int32 SweepOrphans();
	// How many are in the viewport now; bVisibleOnly: those that would be painted.
	int32 Orphans(bool bVisibleOnly = false) const;
	int32 OrphansRemoved = 0;

private:
	struct FAddedWidget
	{
		TWeakPtr<class SWidget> Widget;
		TWeakObjectPtr<UWorld> World;
		bool bHadWorld = false;
	};
	TArray<FAddedWidget> AddedWidgets;
	FDelegateHandle PostCollectHandle;
	FDelegateHandle DeactivateHandle;
	bool IsOrphan(const FAddedWidget& Entry) const;
	void AfterCollect();
	TSharedPtr<SEIGameCursor> DefaultGameCursor;
	FString DefaultCursorRoot;
	FVector2D LastTouch = FVector2D(-1.0, -1.0);
	ei::touch::Gesture Gesture;
	bool bGestureWorld = false;  // the gesture began over a played world's camera
	void Carry(const std::vector<ei::touch::Event>& Events);
	void Button(EInputEvent Event);
};
