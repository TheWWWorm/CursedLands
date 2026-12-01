#include "EIPlayerController.h"

#include "EIUnit.h"
#include "EIGamepadSubsystem.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "InputKeyEventArgs.h"

namespace
{
// Observe without consuming input, including keys handled by menu widgets.
// Owned by the controller and unregistered at EndPlay; no process-global Slate
// pointer survives application teardown.
class FEIBarInputObserver : public IInputProcessor
{
public:
	explicit FEIBarInputObserver(AEIPlayerController* InOwner) : Owner(InOwner) {}
	void Tick(float, FSlateApplication&, TSharedRef<ICursor>) override {}
	bool HandleKeyDownEvent(FSlateApplication&, const FKeyEvent& E) override
	{
		if (AEIPlayerController* PC = Owner.Get()) PC->RecordInputDeviceKey(E.GetKey(), E.IsRepeat() ? IE_Repeat : IE_Pressed, 1);
		return false;
	}
	bool HandleAnalogInputEvent(FSlateApplication&, const FAnalogInputEvent& E) override
	{
		if (AEIPlayerController* PC = Owner.Get()) PC->RecordInputDeviceKey(E.GetKey(), IE_Axis, E.GetAnalogValue());
		return false;
	}
	bool HandleMouseMoveEvent(FSlateApplication&, const FPointerEvent& E) override
	{
		if (AEIPlayerController* PC = Owner.Get()) PC->RecordInputDeviceMouse(E.GetCursorDelta(), E.IsTouchEvent());
		return false;
	}
	bool HandleMouseButtonDownEvent(FSlateApplication&, const FPointerEvent& E) override
	{
		if (AEIPlayerController* PC = Owner.Get()) PC->RecordInputDeviceKey(E.GetEffectingButton(), IE_Pressed, 1, E.IsTouchEvent());
		return false;
	}
	bool HandleMouseButtonUpEvent(FSlateApplication&, const FPointerEvent& E) override
	{
		if (E.IsTouchEvent()) if (AEIPlayerController* PC = Owner.Get()) PC->RecordInputDeviceKey(E.GetEffectingButton(), IE_Released, 0, true);
		return false;
	}
private:
	TWeakObjectPtr<AEIPlayerController> Owner;
};
}

void AEIPlayerController::RegisterInputDeviceObserver()
{
	if (FSlateApplication::IsInitialized() && !InputDeviceObserver.IsValid())
	{
		InputDeviceObserver = MakeShared<FEIBarInputObserver>(this);
		FSlateApplication::Get().RegisterInputPreProcessor(InputDeviceObserver);
	}
}

void AEIPlayerController::ReleaseInputDeviceObserver()
{
	if (FSlateApplication::IsInitialized() && InputDeviceObserver.IsValid()) FSlateApplication::Get().UnregisterInputPreProcessor(InputDeviceObserver);
	InputDeviceObserver.Reset();
}

void AEIPlayerController::RecordInputDeviceKey(const FKey& Key, EInputEvent Event, float Value, bool bTouch)
{
	if (UEIGamepadSubsystem::KeyBridge())return;
 if (bTouch) { DeviceInput.touching(FPlatformTime::Seconds()); return; }
	if (Key.IsGamepadKey())
	{
		// PadInput._input: a disabled pad's events never make it the input in use (pad_input.gd:149-152), as a guest's
		// feed reads it (UEIGamepadSubsystem::Driving; CL-448: the host's Auto view followed a disabled pad).
		if (const auto* Pad = UEIGamepadSubsystem::Get(this); Pad && !Pad->State.config.enabled) return;
		const bool bTrigger = Key == EKeys::Gamepad_LeftTriggerAxis || Key == EKeys::Gamepad_RightTriggerAxis;
		if (Event == IE_Pressed || (Event == IE_Axis && FMath::Abs(Value) >= (bTrigger ? 0.5f : 0.3f))) DeviceInput.gamepad();
	}
	else if (Event == IE_Pressed) DeviceInput.key();
}

void AEIPlayerController::RecordInputDeviceMouse(const FVector2D& Delta, bool bTouch)
{
 if(!bTouch)if(const auto* Pad=UEIGamepadSubsystem::Get(this);Pad && Pad->IgnoreMouse())return;
	if (UEIGamepadSubsystem::KeyBridge())return;
 if (bTouch) DeviceInput.touching(FPlatformTime::Seconds());
	else DeviceInput.mouse(Delta.X, Delta.Y, FPlatformTime::Seconds());
}

void AEIPlayerController::FlushInputDeviceMouse()
{
	if (!PendingDeviceMouse.IsNearlyZero()) RecordInputDeviceMouse(PendingDeviceMouse);
	PendingDeviceMouse = FVector2D::ZeroVector;
}

bool AEIPlayerController::InputKey(const FInputKeyEventArgs& Args)
{
	if(Args.Key.IsGamepadKey() && Args.IsSimulatedInput())if(auto* Pad=UEIGamepadSubsystem::Get(this))return Pad->Input(Args);
 if(Args.IsSimulatedInput() && !Args.Key.IsGamepadKey() && Args.Event==IE_Pressed && !UEIGamepadSubsystem::KeyBridge())if(auto* Pad=UEIGamepadSubsystem::Get(this))Pad->Keyboard();
 if (Args.Key == EKeys::MouseX || Args.Key == EKeys::MouseY)
	{
		// Real mouse vectors come from Slate once, rather than counting X+Y
		// separately. Simulated/NullRHI inputs use the same vector path at tick.
		if (Args.IsSimulatedInput() || !InputDeviceObserver.IsValid())
		{
			if (Args.Key == EKeys::MouseX) PendingDeviceMouse.X += Args.AmountDepressed;
			else PendingDeviceMouse.Y += Args.AmountDepressed;
		}
	}
	else RecordInputDeviceKey(Args.Key, Args.Event, Args.AmountDepressed, Args.bIsTouchEvent);
	return Super::InputKey(Args);
}

bool AEIPlayerController::InputTouch(FTouchId TouchId, ETouchType::Type Type, const FVector2D& Location, float Force, uint64 Timestamp)
{
	DeviceInput.touching(FPlatformTime::Seconds());
	return Super::InputTouch(TouchId, Type, Location, Force, Timestamp);
}

AEIUnit* AEIPlayerController::DirectLeader() const
{
	// The seats' one leader (FieldDirectLeader: direct_control.gd and pad_field.gd leader(), CL-431), resolved to the
	// selected unit; a guest's GuestPadLeader resolves the same key to its record. Presentation still has a selected
	// leader when a modal/pause makes direct input unusable: DirectControl.leader() does not depend on usable().
	if (const uint64 Key = FieldDirectLeader())
		for (const TWeakObjectPtr<AEIUnit>& W : Selected)
			if (AEIUnit* U = W.Get(); U && uint64(U->GetUniqueID()) == Key) return U;
	return nullptr;
}
