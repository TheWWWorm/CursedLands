#include "EIPlayerController.h"

#include "EIUnit.h"
#include "EIGamepadSubsystem.h"
#include "InputKeyEventArgs.h"

void AEICampaignViewController::RecordInputDeviceMouse(const FVector2D& Delta, bool bTouch)
{
	if (UEIGamepadSubsystem::KeyBridge()) return;
	auto* Pad = UEIGamepadSubsystem::Get(this);
	if (bTouch)
	{
		PendingDeviceMouse = FVector2D::ZeroVector;
		if (Pad && Pad->Driving()) Pad->Keyboard();
		DeviceInput.touching(FPlatformTime::Seconds());
		return;
	}
	if (Pad) Pad->Mouse(Delta);
	DeviceInput.mouse(Delta.X, Delta.Y, FPlatformTime::Seconds(), Pad && Pad->IgnoreMouse());
}

void AEICampaignViewController::RecordInputDevicePad()
{
	// A real press or stick movement resets the mouse run, including axes waiting for their other component.
	PendingDeviceMouse = FVector2D::ZeroVector;
	DeviceInput.gamepad();
}

void AEICampaignViewController::FlushInputDeviceMouse()
{
	if (!PendingDeviceMouse.IsNearlyZero()) RecordInputDeviceMouse(PendingDeviceMouse);
	PendingDeviceMouse = FVector2D::ZeroVector;
}

bool AEICampaignViewController::InputKey(const FInputKeyEventArgs& Args)
{
	auto* Pad = UEIGamepadSubsystem::Get(this);
	if (Args.Key.IsGamepadKey() && Args.IsSimulatedInput() && Pad) return Pad->Input(Args);
	if (Args.bIsTouchEvent) RecordInputDeviceMouse(FVector2D::ZeroVector, true);
	else if (Args.Key == EKeys::MouseX || Args.Key == EKeys::MouseY)
	{
		// Slate already delivered the real vector. Combine simulated and headless axes before measuring it.
		if (!Pad || (!Pad->IgnoreMouse() && (Args.IsSimulatedInput() || !Pad->ObservingPointer())))
		{
			if (Args.Key == EKeys::MouseX) PendingDeviceMouse.X += Args.AmountDepressed;
			else PendingDeviceMouse.Y += Args.AmountDepressed;
		}
	}
	else if (Pad && Args.IsSimulatedInput() && ei::pad::keyboardTakesOver(
		Args.Event == IE_Pressed, Args.Event == IE_Repeat, UEIGamepadSubsystem::KeyBridge()))
	{
		Pad->Keyboard();
	}
	return Super::InputKey(Args);
}

bool AEICampaignViewController::InputTouch(FTouchId TouchId, ETouchType::Type Type, const FVector2D& Location, float Force, uint64 Timestamp)
{
	RecordInputDeviceMouse(FVector2D::ZeroVector, true);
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
