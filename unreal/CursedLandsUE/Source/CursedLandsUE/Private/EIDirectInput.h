#pragma once

#include "EIFormats_direct.h"
#include "EIFormats_input_time.h"
#include "EIOptions.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/PlayerInput.h"

namespace EIDirectInput
{
using FBindings = TMap<FString, TArray<FKey>>;

void SetMouseLook(APlayerController& PC, bool bOn, bool& bCaptured);
// The viewport's lock: mouse look always keeps the pointer in the window (GitHub #238); a free pointer per confine_mouse.
EMouseLockMode LookLockMode(bool bLooking, int32 ConfineMouse);

enum class EKeyState { Held, Pressed, Released };

inline bool Read(const APlayerController& PC, const FBindings& Bindings, const TCHAR* Action, EKeyState State)
{
    const auto* Keys = Bindings.Find(Action);
    if (!Keys) return false;
    return Keys->ContainsByPredicate([&](const FKey& Key)
    {
        if (State == EKeyState::Pressed) return PC.WasInputKeyJustPressed(Key);
        if (State == EKeyState::Released) return PC.WasInputKeyJustReleased(Key);
        return PC.IsInputKeyDown(Key);
    });
}

// The direct attack held: its bound keys, or the left button when the press is the field's (FieldDirectStrike). The
// strike and the aimed enemy bar read it alike (AUD-bfb89ec: the bar read the left button only, not a rebound key).
inline bool AttackHeld(TFunctionRef<bool(const FKey&)> Down, const FBindings& Bindings, bool bMouse)
{
    const auto* Keys = Bindings.Find(TEXT("direct_attack"));
    return (Keys && Keys->ContainsByPredicate([&](const FKey& Key) { return Down(Key); })) || (bMouse && Down(EKeys::LeftMouseButton));
}
inline bool AttackHeld(const APlayerController& PC, const FBindings& Bindings, bool bMouse)
{
    return AttackHeld([&PC](const FKey& Key) { return PC.IsInputKeyDown(Key); }, Bindings, bMouse);
}

inline ei::direct::ControlInput Sample(const APlayerController& PC, const FBindings& Bindings,
    FVector2D Stick, int32 Mode, bool bPointer, bool bAimWheel)
{
    const auto Held = [&](const TCHAR* Action) { return Read(PC, Bindings, Action, EKeyState::Held); };
    ei::direct::ControlInput Input;
    Input.mouseX = PC.PlayerInput ? PC.PlayerInput->GetRawKeyValue(EKeys::MouseX) : 0;
    Input.mouseY = PC.PlayerInput ? PC.PlayerInput->GetRawKeyValue(EKeys::MouseY) : 0;
    Input.right = Stick.X + Held(TEXT("direct_right")) - Held(TEXT("direct_left"));
    Input.forward = Stick.Y + Held(TEXT("direct_forward")) - Held(TEXT("direct_back"));
    Input.mode = Mode;
    Input.sensitivity = EIOptions::Get(Mode == 3 ? "direct_mouse_first" : "direct_mouse_third");
    Input.invertX = EIOptions::Get("direct_invert_x") != 0;
    Input.invertY = EIOptions::Get("direct_invert_y") != 0;
    Input.pointer = bPointer;
    Input.aimWheel = bAimWheel;
    return Input;
}

inline int32 Posture(const APlayerController& PC, const FBindings& Bindings, float& Started, int32 Gait)
{
    const TCHAR* Action = TEXT("direct_posture");
    return ei::controls::postureInput(Started, PC.GetWorld()->GetRealTimeSeconds(),
        Read(PC, Bindings, Action, EKeyState::Pressed), Read(PC, Bindings, Action, EKeyState::Held),
        Read(PC, Bindings, Action, EKeyState::Released), Gait);
}
}
