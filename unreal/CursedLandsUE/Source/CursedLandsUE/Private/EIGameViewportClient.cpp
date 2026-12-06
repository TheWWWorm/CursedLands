#include "EIGameViewportClient.h"

#include "EICameraPawn.h"
#include "EICampaignViewController.h"
#include "EIHUD.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "HAL/PlatformApplicationMisc.h"
#include "HAL/PlatformTime.h"
#include "InputKeyEventArgs.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Misc/CommandLine.h"
#include "UObject/UObjectGlobals.h"
#include "Widgets/SWidget.h"
#include "Slate/SceneViewport.h"
#include "Misc/CoreDelegates.h"
#include <atomic>
#if PLATFORM_ANDROID
#include <android/input.h>
#include <android_native_app_glue.h>
extern struct android_app* GNativeAndroidApp;
#endif

namespace
{
// AMOTION_EVENT_ACTION_* (android/input.h), also on desktop for the tests.
constexpr int32 TouchActionDown = 0, TouchActionCancel = 3, TouchActionPointerDown = 5;
#if PLATFORM_ANDROID
static_assert(TouchActionDown == AMOTION_EVENT_ACTION_DOWN && TouchActionCancel == AMOTION_EVENT_ACTION_CANCEL &&
	TouchActionPointerDown == AMOTION_EVENT_ACTION_POINTER_DOWN, "Android motion actions");
#endif
// Fingers whose touch the system cancelled, by pointer id (0-31). Written on the input thread, read on the game thread.
std::atomic<uint32> CancelledFingers{0};

#if PLATFORM_ANDROID
// The engine's input callback (LaunchAndroid HandleInputCB). Ours sees each event first: the cancel bit does not
// survive the engine's mapping to TouchEnded.
int32_t (*EngineInputEvent)(struct android_app*, AInputEvent*) = nullptr;
int32_t InputEventWithCancel(struct android_app* App, AInputEvent* Event)
{
	if (AInputEvent_getType(Event) == AINPUT_EVENT_TYPE_MOTION)
	{
		const int32 Action = AMotionEvent_getAction(Event);
		const int32 Masked = Action & AMOTION_EVENT_ACTION_MASK;
		TArray<int32, TInlineAllocator<10>> Pointers;
		if (Masked == AMOTION_EVENT_ACTION_POINTER_DOWN)
		{
			Pointers.Add(AMotionEvent_getPointerId(Event, (Action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >> AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT));
		}
		else
		{
			for (size_t I = 0, Count = AMotionEvent_getPointerCount(Event); I < Count; ++I)
			{
				Pointers.Add(AMotionEvent_getPointerId(Event, I));
			}
		}
		UEIGameViewportClient::NoteSystemTouch(Masked, Pointers);
	}
	return EngineInputEvent ? EngineInputEvent(App, Event) : 0;
}
// Once the engine runs (the viewport's first tick): its callback was set when the input thread started.
void HookSystemCancel()
{
	static bool bHooked = false;
	if (bHooked || !GNativeAndroidApp || !GNativeAndroidApp->onInputEvent) return;
	bHooked = true;
	EngineInputEvent = GNativeAndroidApp->onInputEvent;
	GNativeAndroidApp->onInputEvent = &InputEventWithCancel;
}
#endif

APlayerController* FirstController(const UGameViewportClient* Client)
{
	UWorld* World = Client ? Client->GetWorld() : nullptr;
	return World ? World->GetFirstPlayerController() : nullptr;
}
AEICameraPawn* PlayCamera(const UGameViewportClient* Client)
{
	APlayerController* PC = FirstController(Client);
	if (!PC)
	{
		return nullptr;
	}
	if (AEICameraPawn* Possessed = Cast<AEICameraPawn>(PC->GetPawn()))
	{
		return Possessed;
	}
	// A co-op guest views its own camera without possessing it (AEICoopPlayerController::TickHUD).
	return Cast<AEICameraPawn>(PC->GetViewTarget());
}
// A hit-testable Slate widget over the game viewport at this point (a screen, a button): its touch is left to Slate,
// which replays it as the mouse (TouchInput leaves Controls their own clicks).
bool SlateAbove(const FVector2D& Screen)
{
	if (!FSlateApplication::IsInitialized())
	{
		return false;
	}
	FSlateApplication& App = FSlateApplication::Get();
	const FWidgetPath Path = App.LocateWindowUnderMouse(Screen, App.GetInteractiveTopLevelWindows(), true);
	if (!Path.IsValid())
	{
		return false;
	}
	static const FName Viewport(TEXT("SViewport"));
	for (int32 I = Path.Widgets.Num() - 1; I >= 0; --I)
	{
		if (Path.Widgets[I].Widget->GetType() == Viewport)
		{
			return I < Path.Widgets.Num() - 1;
		}
	}
	return false;
}
}

void UEIGameViewportClient::BeginWorldGesture(int32 Dpi)
{
	Gesture.setTarget(ei::touch::targetPixels(float(Dpi)));
}

bool UEIGameViewportClient::InputTouch(FViewport* const InViewport, const FTouchId TouchId, const ETouchType::Type Type, const FVector2D& TouchLocation, const float Force, const uint64 Timestamp)
{
#if PLATFORM_ANDROID
	const int32 Finger = int32(TouchId.GetIndex());
	const ei::touch::Point At{float(TouchLocation.X), float(TouchLocation.Y)};
	// A played world (its camera pawn): TouchInput owns the gesture until its intent is known.
	if (Type == ETouchType::Began && Gesture.fingers() == 0)
	{
		bGestureWorld = PlayCamera(this) != nullptr && !SlateAbove(TouchLocation);
		if (bGestureWorld)
		{
			// TouchInput.target_pixels: the screen's own density (the Retroid reports about 400 dpi); 160 if unknown.
			int32 Dpi = 160;
			if (FPlatformApplicationMisc::GetPhysicalScreenDensity(Dpi) == EScreenPhysicalAccuracy::Unknown) Dpi = 160;
			BeginWorldGesture(Dpi);
		}
	}
	if (bGestureWorld)
	{
		bool bOverUi = false;
		if (Type == ETouchType::Began)
		{
			APlayerController* PC = FirstController(this);
			const AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
			FVector2D Size;
			GetViewportSize(Size);
			bOverUi = Hud && Hud->CursorOverHud(At.x, At.y, float(Size.X), float(Size.Y));
		}
		Carry(TouchStep(Finger, Type, At, bOverUi, int32(FPlatformTime::Seconds() * 1000.0)));
		if (Gesture.fingers() == 0)
		{
			bGestureWorld = false;
		}
		return true;
	}
	// Elsewhere (the menu) unconsumed: FSceneViewport answers Unhandled and Slate replays the touch as the mouse. Its
	// point is kept for GetMousePosition (the first finger, in viewport pixels).
	if (TouchId.GetIndex() == ETouchIndex::Touch1)
	{
		LastTouch = TouchLocation;
	}
	return false;
#else
	return Super::InputTouch(InViewport, TouchId, Type, TouchLocation, Force, Timestamp);
#endif
}

void UEIGameViewportClient::NoteSystemTouch(const int32 MaskedAction, const TConstArrayView<int32> Pointers)
{
	for (const int32 Pointer : Pointers)
	{
		if (Pointer < 0 || Pointer > 31) continue;
		const uint32 Bit = 1u << Pointer;
		if (MaskedAction == TouchActionCancel) CancelledFingers.fetch_or(Bit);
		else if (MaskedAction == TouchActionDown || MaskedAction == TouchActionPointerDown) CancelledFingers.fetch_and(~Bit);
	}
}

bool UEIGameViewportClient::TakeCancelled(const int32 Finger)
{
	if (Finger < 0 || Finger > 31) return false;
	const uint32 Bit = 1u << Finger;
	return (CancelledFingers.fetch_and(~Bit) & Bit) != 0;
}

std::vector<ei::touch::Event> UEIGameViewportClient::TouchStep(const int32 Finger, const ETouchType::Type Type, const ei::touch::Point At, const bool bOverUi, const int32 NowMs)
{
	switch (Type)
	{
	case ETouchType::Began: return Gesture.press(Finger, At, bOverUi);
	case ETouchType::Moved: return Gesture.move(Finger, At);
	// A cancelled finger lets go without clicking, as Godot's TouchInput drops a canceled release.
	case ETouchType::Ended: return Gesture.release(Finger, At, NowMs, TakeCancelled(Finger));
	default: return {};
	}
}

void UEIGameViewportClient::CancelGesture()
{
	Carry(Gesture.cancel());
}

void UEIGameViewportClient::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
#if PLATFORM_ANDROID
	HookSystemCancel();
#endif
	if (!DeactivateHandle.IsValid())
	{
		DeactivateHandle = FCoreDelegates::ApplicationWillDeactivateDelegate.AddUObject(this, &UEIGameViewportClient::CancelGesture);
	}
	Gesture.tick(DeltaTime);  // a still finger becomes a hold
	static const bool bCursorProbe = FParse::Param(FCommandLine::Get(), TEXT("EIViewportCursorProbe"));
	if (bCursorProbe && Viewport)
	{
		Viewport->SetSoftwareCursorPosition(FVector2D(Viewport->GetSizeXY()) * 0.5);
		Viewport->ShowSoftwareCursor(true);
	}
	SweepOrphans();
}

void UEIGameViewportClient::AddViewportWidgetContent(TSharedRef<SWidget> ViewportContent, const int32 ZOrder)
{
	Super::AddViewportWidgetContent(ViewportContent, ZOrder);
	if (!PostCollectHandle.IsValid())
	{
		PostCollectHandle = FCoreUObjectDelegates::GetPostGarbageCollect().AddUObject(this, &UEIGameViewportClient::AfterCollect);
	}
	const SWidget* Added = &ViewportContent.Get();
	AddedWidgets.RemoveAll([Added](const FAddedWidget& E) { return !E.Widget.IsValid() || E.Widget.HasSameObject(Added); });
	FAddedWidget Entry;
	Entry.Widget = ViewportContent;
	Entry.World = GetWorld();
	Entry.bHadWorld = GetWorld() != nullptr;
	AddedWidgets.Add(Entry);
}

void UEIGameViewportClient::RemoveViewportWidgetContent(TSharedRef<SWidget> ViewportContent)
{
	const SWidget* Removed = &ViewportContent.Get();
	AddedWidgets.RemoveAll([Removed](const FAddedWidget& E) { return !E.Widget.IsValid() || E.Widget.HasSameObject(Removed); });
	Super::RemoveViewportWidgetContent(ViewportContent);
}

void UEIGameViewportClient::BeginDestroy()
{
	if (PostCollectHandle.IsValid())
	{
		FCoreUObjectDelegates::GetPostGarbageCollect().Remove(PostCollectHandle);
		PostCollectHandle.Reset();
	}
	if (DeactivateHandle.IsValid())
	{
		FCoreDelegates::ApplicationWillDeactivateDelegate.Remove(DeactivateHandle);
		DeactivateHandle.Reset();
	}
	AddedWidgets.Empty();
	Super::BeginDestroy();
}

bool UEIGameViewportClient::IsOrphan(const FAddedWidget& Entry) const
{
	if (!Entry.bHadWorld)
	{
		return false;
	}
	const UWorld* Was = Entry.World.Get();
	if (Was && Was == GetWorld())
	{
		return false;
	}
	// The viewport's slot and this pin: its owner went with the level.
	const TSharedPtr<SWidget> Widget = Entry.Widget.Pin();
	return Widget.IsValid() && Widget.GetSharedReferenceCount() <= 2;
}

int32 UEIGameViewportClient::Orphans(bool bVisibleOnly) const
{
	int32 Count = 0;
	for (const FAddedWidget& Entry : AddedWidgets)
	{
		if (IsOrphan(Entry))
		{
			const TSharedPtr<SWidget> Widget = Entry.Widget.Pin();
			Count += !bVisibleOnly || (Widget.IsValid() && Widget->GetVisibility().IsVisible()) ? 1 : 0;
		}
	}
	return Count;
}

int32 UEIGameViewportClient::SweepOrphans()
{
	static const bool bKeep = FParse::Param(FCommandLine::Get(), TEXT("EIKeepWorldWidgets"));
	if (bKeep || AddedWidgets.IsEmpty())
	{
		return 0;
	}
	// Collected first: a widget's destructor may remove others from the viewport.
	TArray<TSharedRef<SWidget>> Gone;
	for (const FAddedWidget& Entry : AddedWidgets)
	{
		if (IsOrphan(Entry))
		{
			Gone.Add(Entry.Widget.Pin().ToSharedRef());
		}
	}
	for (const TSharedRef<SWidget>& Widget : Gone)
	{
		RemoveViewportWidgetContent(Widget);
	}
	AddedWidgets.RemoveAll([](const FAddedWidget& E) { return !E.Widget.IsValid(); });
	OrphansRemoved += Gone.Num();
	return Gone.Num();
}

void UEIGameViewportClient::AfterCollect()
{
	if (IsInGameThread())
	{
		SweepOrphans();
	}
}

void UEIGameViewportClient::Button(EInputEvent Event)
{
	InputKey(FInputKeyEventArgs(Viewport, IPlatformInputDeviceMapper::Get().GetDefaultInputDevice(), EKeys::LeftMouseButton, Event, FPlatformTime::Cycles64()));
}

bool UEIGameViewportClient::TouchCameraAllowed(const APlayerController* PC)
{
	const auto* Seat = Cast<AEICampaignViewController>(PC);
	return !Seat || !Seat->FieldCameraBlocked();
}

void UEIGameViewportClient::Carry(const std::vector<ei::touch::Event>& Events)
{
	using ei::touch::Kind;
	for (const ei::touch::Event& E : Events)
	{
		const FVector2D At(E.at.x, E.at.y);
		switch (E.kind)
		{
		case Kind::Hover: LastTouch = At; break;
		case Kind::Down: LastTouch = At; Button(IE_Pressed); break;
		case Kind::Move: LastTouch = At; break;
		case Kind::Up: LastTouch = At; Button(IE_Released); break;
		case Kind::Click:
			LastTouch = At;
			++TouchClicks;
			Button(IE_Pressed);
			if (E.twice) Button(IE_DoubleClick);
			Button(IE_Released);
			break;
		case Kind::Pan:
			if (!TouchCameraAllowed(FirstController(this))) {++TouchCameraHeld; break;}
			if (AEICameraPawn* Camera = PlayCamera(this))
			{
				++TouchPans;
				const FVector2D From(E.from.x, E.from.y);
				const FVector2D Before[2] = {From, From}, After[2] = {At, At};
				Camera->TouchGesture(FirstController(this), Before, After);
			}
			break;
		case Kind::Pair:
			if (!TouchCameraAllowed(FirstController(this))) {++TouchCameraHeld; break;}
			if (AEICameraPawn* Camera = PlayCamera(this))
			{
				++TouchPairs;
				const FVector2D Before[2] = {FVector2D(E.before[0].x, E.before[0].y), FVector2D(E.before[1].x, E.before[1].y)};
				const FVector2D After[2] = {FVector2D(E.after[0].x, E.after[0].y), FVector2D(E.after[1].x, E.after[1].y)};
				Camera->TouchGesture(FirstController(this), Before, After);
			}
			break;
		}
	}
}

bool UEIGameViewportClient::GetMousePosition(FVector2D& MousePosition) const
{
#if PLATFORM_ANDROID || PLATFORM_IOS
	// The finger's point only: the engine's own answer on the Retroid was an attached mouse at 0,0, which hovered the
	// top-left panel before any touch (Godot: no pointer until a touch).
	if (LastTouch.X >= 0.0 && LastTouch.Y >= 0.0)
	{
		MousePosition = LastTouch;
		return true;
	}
	return false;
#endif
	return Super::GetMousePosition(MousePosition);
}
