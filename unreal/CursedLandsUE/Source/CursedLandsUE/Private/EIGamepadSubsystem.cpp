#include "EIGamepadSubsystem.h"
#include "EIEquipmentView.h"
#include "EIGamepadRing.h"
#include "EICameraPawn.h"
#include "EIMapActor.h"
#include "EILoadingScreen.h"
#include "EIPadLight.h"
#include "EIFormats_gyro.h"
#include "EIPadPanel.h"
#include "EISaveScreens.h"
#include "EIDialogBox.h"
#include "EIBriefings.h"
#include "EIHUD.h"
#include "EICoopSessionPlayerController.h"
#include "Engine/Texture2D.h"
#include "EIGameData.h"
#include "EITipPaint.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIFormats_talk.h"
#include "EIFormats_hud.h"
#include "EIFormats_camp.h"
#include "EIPortraits.h"
#include "EIUnrealConvert.h"
#include "EIFormats_cursor.h"
#include "Dom/JsonObject.h"
#include "EIControlGuide.h"
#include "EIGamepadSmoke.h"
#include "EIGamepadWheel.h"
#include "EIMenuGameMode.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIText.h"
#include "EIUnit.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/InputDeviceSubsystem.h"
#include "GameFramework/InputSettings.h"
#include "GenericPlatform/GenericApplication.h"
#include "GenericPlatform/GenericPlatformInputDeviceMapper.h"
#include "GenericPlatform/IInputInterface.h"
#include "HAL/FileManager.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Widgets/SViewport.h"

namespace EIGamepadRuntime
{
bool Bridging = false;
// PadUI warps the pointer and Godot delivers the motion to the game window even when another window is in front.
// Slate drops a synthesized move while the application is inactive and the OS cursor is off its windows, so the
// pad's own simulated pointer moves and clicks (smoke and test input; a real pad is refused while inactive) are
// handled as device input for their duration.
struct FPadPointerScope
{
    FSlateApplication &App;
    const bool bPrevious;
    FPadPointerScope(FSlateApplication &InApp, bool bSimulated)
        : App(InApp), bPrevious(InApp.GetHandleDeviceInputWhenApplicationNotActive())
    {
        if (bSimulated)
            App.SetHandleDeviceInputWhenApplicationNotActive(true);
    }
    ~FPadPointerScope() { App.SetHandleDeviceInputWhenApplicationNotActive(bPrevious); }
};
class FObserver : public IInputProcessor
{
  public:
    TWeakObjectPtr<UEIGamepadSubsystem> Owner;
    explicit FObserver(UEIGamepadSubsystem *In) : Owner(In) {}
    void Tick(float, FSlateApplication &, TSharedRef<ICursor>) override {}
    bool HandleKeyDownEvent(FSlateApplication &, const FKeyEvent &E) override
    {
        if (!E.GetKey().IsGamepadKey())
            EITip::NotePress();  // TipLayer._input: a key press hides the tip
        if (auto *P = Owner.Get();P && P->OwnsViewportInput())
        {
            if (E.GetKey().IsGamepadKey())
                return E.IsRepeat() || P->Key(E.GetKey(), true, E.GetInputDeviceId().GetId());
            if (!Bridging)
                P->Keyboard();
        }
        return false;
    }
    bool HandleKeyUpEvent(FSlateApplication &, const FKeyEvent &E) override
    {
        if (auto *P = Owner.Get(); P && P->OwnsViewportInput() && E.GetKey().IsGamepadKey())
            return P->Key(E.GetKey(), false, E.GetInputDeviceId().GetId());
        return false;
    }
    bool HandleAnalogInputEvent(FSlateApplication &, const FAnalogInputEvent &E) override
    {
        if (auto *P = Owner.Get(); P && P->OwnsViewportInput() && E.GetKey().IsGamepadKey())
            return P->Axis(E.GetKey(), E.GetAnalogValue(), E.GetInputDeviceId().GetId());
        return false;
    }
    bool HandleMotionDetectedEvent(FSlateApplication &, const FMotionEvent &E) override
    {
        // PadGyro: the controller's angular velocity, read once a frame by the pointer.
        if (auto *P = Owner.Get())
        {
            const FVector Rate = E.GetRotationRate();
            ei::gyro::sample(P->GyroSample, E.GetInputDeviceId().GetId(), {float(Rate.X), float(Rate.Y), float(Rate.Z)}, FPlatformTime::Seconds());
            P->bGyroSeen = true;
        }
        return false;
    }
    bool HandleMouseMoveEvent(FSlateApplication &, const FPointerEvent &E) override
    {
        if (auto *P = Owner.Get(); P && P->OwnsViewportInput() && !Bridging && !E.IsTouchEvent())
            P->Mouse(E.GetCursorDelta());
        return false;
    }
    bool HandleMouseButtonDownEvent(FSlateApplication &, const FPointerEvent &) override
    {
        EITip::NotePress();  // TipLayer._input: a mouse press hides the tip
        if (auto *P = Owner.Get(); P && P->OwnsViewportInput() && !Bridging)
            P->Keyboard();
        return false;
    }
};
ei::pad::Config Config()
{
    ei::pad::Config C;
    C.enabled = EIOptions::Get("pad_enabled") != 0;
    C.rumble = EIOptions::Get("pad_rumble");
    C.movementDeadzone = EIOptions::Get("pad_deadzone");
    C.cursorSpeed = EIOptions::Get("pad_cursor_speed");
    C.targetRadius = EIOptions::Get("pad_target_radius");
    C.wheelPause = EIOptions::Get("pad_wheel_pause") != 0;
    C.glyphs = EIOptions::Get("pad_glyphs");
    C.swap = EIOptions::Get("pad_swap_sticks") != 0;
    C.lookX = EIOptions::Get("direct_pad_x");
    C.lookY = EIOptions::Get("direct_pad_y");
    C.aimDeadzone = EIOptions::Get("direct_pad_deadzone");
    C.curve = EIOptions::Get("direct_pad_curve");
    C.invertX = EIOptions::Get("direct_pad_invert_x") != 0;
    C.invertY = EIOptions::Get("direct_pad_invert_y") != 0;
    return C;
}
} // namespace EIGamepadRuntime
namespace EIGamepadRing
{
TSharedPtr<SEIEscMenu> SeatEscMenu(UWorld *World)
{
    if (!World)
        return nullptr;
    if (const auto *Play = World->GetAuthGameMode<AEIPlayGameMode>())
        return Play->EscMenu;
    const auto *Guest = Cast<AEICoopSessionPlayerController>(World->GetFirstPlayerController());
    return Guest ? Guest->GuestEscMenu() : nullptr;
}
}
namespace
{
using EIGamepadRing::SeatEscMenu;
}
bool EIGamepadRing::EscHints(UWorld *World, const UEIGamepadSubsystem &Pad, TArray<TPair<FString, FString>> &Out)
{
    // Before (PAR-f7c5a0f) the host mode's EscMenu only, so a guest's signpost never had them.
    const auto Esc = SeatEscMenu(World);
    if (!Esc.IsValid() || !Esc->IsUp())
        return false;
    Out.Add({Pad.PadButton("interact"), EIText::T(TEXT("Select"))});
    Out.Add({Pad.PadButton("cancel"), EIText::T(TEXT("Resume"))});
    Out.Add({Pad.PadButton("pause"), EIText::T(TEXT("Quick save"))});
    Out.Add({Pad.PadButton("context"), EIText::T(TEXT("Quick load")) + TEXT(" (") + EIText::T(TEXT("hold")) + TEXT(")")});
    return true;
}
bool UEIGamepadSubsystem::KeyBridge()
{
    return EIGamepadRuntime::Bridging;
}
bool UEIGamepadSubsystem::DoesSupportWorldType(EWorldType::Type Type) const
{
    return Type == EWorldType::Game || Type == EWorldType::PIE;
}
UEIGamepadSubsystem *UEIGamepadSubsystem::Get(const UObject *C)
{
    return C && C->GetWorld() ? C->GetWorld()->GetSubsystem<UEIGamepadSubsystem>() : nullptr;
}
TStatId UEIGamepadSubsystem::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(UEIGamepadSubsystem, STATGROUP_Tickables);
}
void UEIGamepadSubsystem::Initialize(FSubsystemCollectionBase &Collection)
{
    Super::Initialize(Collection);
    Reload();
    LastTime = FPlatformTime::Seconds();
    if (FSlateApplication::IsInitialized())
    {
        Observer = MakeShared<EIGamepadRuntime::FObserver>(this);
        FSlateApplication::Get().RegisterInputPreProcessor(Observer, 0);
    }
    ConnectionHandle = IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().AddUObject(this, &UEIGamepadSubsystem::OnConnection);
}
void UEIGamepadSubsystem::OnConnection(EInputDeviceConnectionState NewState, FPlatformUserId, FInputDeviceId Device)
{
    // pad_field.gd _on_connection on every peer with a world (game.world != null): the line goes to the seat's own
    // log (game.hud.log_msg). Before (PAR-9c5613f) it needed the host's AEIPlayerController and AEIPlayGameMode,
    // so a co-op guest's seat never said it.
    UWorld *World = GetWorld();
    auto *Seat = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr;
    if (!ei::pad::disconnectNotice(NewState == EInputDeviceConnectionState::Connected, Device.GetId(), State.device, Driving(),
                                   Seat && !World->bIsTearingDown))
        return;
    ++DisconnectNotices;
    Seat->FieldSeatMessage(EIText::T(TEXT("Controller disconnected")));
    // Only a single-player game pauses (disconnectPauses: never in multiplayer), and only the campaign seat has the
    // clock. The wheel's temporary pause is not the player's: the owner's loss closes the wheel and lifts it next tick.
    auto *PC = Cast<AEIPlayerController>(Seat);
    if (!PC || !ei::pad::disconnectPauses(World->GetNetMode() != NM_Standalone, PC->IsPaused(), bWheelPaused))
        return;
    if (bWheelPaused && PC->IsPaused())
        bWheelPaused = false;  // AUD-28a3b7b: the wheel's pause becomes the game's; the clock's pause is a toggle
    else
        PC->SetClockSector(0);  // Game.set_speed(0)
}
void UEIGamepadSubsystem::Deinitialize()
{
    IPlatformInputDeviceMapper::Get().GetOnInputDeviceConnectionChange().Remove(ConnectionHandle);
    if (bPadHidCursor && FSlateApplication::IsInitialized())
        if (const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor())
            Cursor->Show(true);
    bPadHidCursor = false;
    CloseWheel(false);
    StopFeedback();
    State.deactivate();
    if (FSlateApplication::IsInitialized() && Observer.IsValid())
        FSlateApplication::Get().UnregisterInputPreProcessor(Observer);
    if (Wheel.IsValid() && GetWorld() && GetWorld()->GetGameViewport())
        GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Wheel.ToSharedRef());
    Wheel.Reset();
    Observer.Reset();
    Options.Reset();
    Super::Deinitialize();
}
FString UEIGamepadSubsystem::BindingsPath()
{
    return FPaths::Combine(FPaths::GetPath(EIOptions::Path()), TEXT("gamepad.ini"));
}
ei::pad::Bindings UEIGamepadSubsystem::LoadBindings()
{
    FString Text;
    return FFileHelper::LoadFileToString(Text, *BindingsPath()) ? ei::pad::parse(TCHAR_TO_UTF8(*Text))
                                                                : ei::pad::defaults();
}
bool UEIGamepadSubsystem::SaveBindings(const ei::pad::Bindings &Map)
{
    return FFileHelper::SaveStringToFile(UTF8_TO_TCHAR(ei::pad::serialize(Map).c_str()), *BindingsPath(),
                                         FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
void UEIGamepadSubsystem::Reload()
{
    State.clear();
    State.config = EIGamepadRuntime::Config();
    State.bindings = LoadBindings();
    ++RouteToken;
}
void UEIGamepadSubsystem::SetOptions(TSharedPtr<SEIOptions> Panel)
{
    Options = Panel;
    State.clear();
    ++RouteToken;
}
FString UEIGamepadSubsystem::Button(FKey K)
{
    const TPair<FKey, const TCHAR *> Map[] = {
        {EKeys::Gamepad_FaceButton_Bottom, TEXT("A")}, {EKeys::Gamepad_FaceButton_Right, TEXT("B")},
        {EKeys::Gamepad_FaceButton_Left, TEXT("X")},   {EKeys::Gamepad_FaceButton_Top, TEXT("Y")},
        {EKeys::Gamepad_LeftShoulder, TEXT("LB")},     {EKeys::Gamepad_RightShoulder, TEXT("RB")},
        {EKeys::Gamepad_LeftThumbstick, TEXT("L3")},   {EKeys::Gamepad_RightThumbstick, TEXT("R3")},
        {EKeys::Gamepad_LeftTrigger, TEXT("LT")},      {EKeys::Gamepad_RightTrigger, TEXT("RT")},
        {EKeys::Gamepad_Special_Left, TEXT("VIEW")},   {EKeys::Gamepad_Special_Right, TEXT("MENU")},
        {EKeys::Gamepad_DPad_Up, TEXT("UP")},          {EKeys::Gamepad_DPad_Down, TEXT("DOWN")},
        {EKeys::Gamepad_DPad_Left, TEXT("LEFT")},      {EKeys::Gamepad_DPad_Right, TEXT("RIGHT")}};
    for (const auto &Row : Map)
        if (Row.Key == K)
            return Row.Value;
    return {};
}
bool UEIGamepadSubsystem::Input(const FInputKeyEventArgs &A)
{
    if(!IsCurrentViewportWorld())return false;
    if (!A.Key.IsGamepadKey())
        return false;
    const int32 Id = A.InputDevice.IsValid() ? A.InputDevice.GetId() : 0;
    return A.Event == IE_Axis
               ? Axis(A.Key, A.AmountDepressed, Id, A.IsSimulatedInput())
               : A.Event == IE_Repeat || Key(A.Key, A.Event == IE_Pressed, Id, A.IsSimulatedInput());
}
bool UEIGamepadSubsystem::Key(FKey K, bool Down, int32 Device, bool Simulated)
{
    if(!IsCurrentViewportWorld())return false;
    if (const auto* Loading = UEILoadingScreen::Get(this); Loading && Loading->BlocksGameplayInput()) return true;
    if(!Simulated && !OwnsViewportInput()){State.deactivate();CloseWheel(false);StopFeedback();return false;}
    if(!Simulated && (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsActive())){State.deactivate();CloseWheel(false);StopFeedback();return true;}
    const FString B = Button(K);
    const bool bDigitalTrigger = K == EKeys::Gamepad_LeftTrigger || K == EKeys::Gamepad_RightTrigger;
    // A GameInput pad with button-only triggers (Switch Pro ZL / ZR) drives the trigger axis fully, as SDL does in Godot.
    if (bDigitalTrigger && ei::pad::digitalTriggers(TCHAR_TO_UTF8(*Hardware(Device))))
        return Axis(K == EKeys::Gamepad_LeftTrigger ? EKeys::Gamepad_LeftTriggerAxis : EKeys::Gamepad_RightTriggerAxis,
                    Down ? 1.0f : 0.0f, Device, Simulated);
    if (B.IsEmpty() || bDigitalTrigger)
        return true;
    State.config = EIGamepadRuntime::Config();
    if (Device != State.device && Down && State.config.enabled)
    {
        CloseWheel(false);
        StopFeedback();
    }
    const auto R = Wheel.IsValid() && Wheel->bOpen ? ei::pad::Route::Wheel
                   : Field()                       ? ei::pad::Route::Field
                                                   : ei::pad::Route::Ui;
    ++ButtonEvents;
    if (const auto Panel = Options.Pin(); Panel && Panel->IsUp() && Panel->bWaiting)
    {
        State.clear();
        if (Down && State.config.enabled && Panel->Group == ei::options::PadButtonsGroup)
            Panel->PadButton(B);
        return true;
    }
    const int32 BeforeDevice = State.device;
    const bool Accepted =
        State.button(Device, TCHAR_TO_UTF8(*B), Down, FPlatformTime::Seconds(), R, RouteToken);
    if (Accepted)
    {
        if (BeforeDevice != State.device)
            StopFeedback();
        bSimulated = Simulated;
    }
    if (Driving())
        if (auto *PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
            PC->RecordInputDeviceKey(K, Down ? IE_Pressed : IE_Released, Down ? 1 : 0);
    for (const auto &E : State.take())
        Dispatch(E);
    return true;
}
bool UEIGamepadSubsystem::Axis(FKey K, float Value, int32 Device, bool Simulated)
{
    if(!IsCurrentViewportWorld())return false;
    if (const auto* Loading = UEILoadingScreen::Get(this); Loading && Loading->BlocksGameplayInput()) return true;
    if(!Simulated && !OwnsViewportInput()){State.deactivate();CloseWheel(false);StopFeedback();return false;}
    if(!Simulated && (!FSlateApplication::IsInitialized() || !FSlateApplication::Get().IsActive())){State.deactivate();CloseWheel(false);StopFeedback();return true;}
    const FKey Axes[] = {EKeys::Gamepad_LeftX,           EKeys::Gamepad_LeftY,
                         EKeys::Gamepad_RightX,          EKeys::Gamepad_RightY,
                         EKeys::Gamepad_LeftTriggerAxis, EKeys::Gamepad_RightTriggerAxis};
    int32 Index = INDEX_NONE;
    for (int32 I = 0; I < 6; ++I)
        if (K == Axes[I])
            Index = I;
    if (Index < 0)
        return true;
    State.config = EIGamepadRuntime::Config();
    const bool Meaningful =
        FMath::Abs(Value) >= FMath::Max(ei::pad::deadzone(State.config.movementDeadzone), .3) &&
        (Index < 4 || Value >= ei::pad::TriggerOn);
    if (Device != State.device && Meaningful && State.config.enabled)
    {
        CloseWheel(false);
        StopFeedback();
    }
    const auto R = Wheel.IsValid() && Wheel->bOpen ? ei::pad::Route::Wheel
                   : Field()                       ? ei::pad::Route::Field
                                                   : ei::pad::Route::Ui;
    if (const auto Panel = Options.Pin(); Panel && Panel->IsUp() && Panel->bWaiting)
    {
        if (State.config.enabled && Panel->Group == ei::options::PadButtonsGroup && Index >= 4 &&
            Value >= ei::pad::TriggerOn)
            Panel->PadButton(Index == 4 ? TEXT("LT") : TEXT("RT"));
        return true;
    }
    // Unreal Y is up; the Godot portable core uses screen-down Y.
    ++AnalogEvents;
    const int32 BeforeDevice = State.device;
    const bool Accepted = State.axis(Device, Index, (Index == 1 || Index == 3) ? -Value : Value,
                                     FPlatformTime::Seconds(), R, RouteToken);
    if (Accepted)
    {
        if (BeforeDevice != State.device)
            StopFeedback();
        bSimulated = Simulated;
    }
    if (Driving())
        if (auto *PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
            PC->RecordInputDeviceKey(K, IE_Axis, Value);
    for (const auto &E : State.take())
        Dispatch(E);
    return true;
}
bool UEIGamepadSubsystem::HardwareAttached() const
{
    return FSlateApplication::IsInitialized() &&
           FSlateApplication::Get().GetPlatformApplication()->IsGamepadAttached();
}
bool UEIGamepadSubsystem::IsCurrentViewportWorld()const
{
    const UWorld* World=GetWorld();const UGameViewportClient* Viewport=World?World->GetGameViewport():nullptr;
    return ei::pad::currentWorld(World,Viewport?Viewport->GetWorld():nullptr);
}
bool UEIGamepadSubsystem::OwnsViewportInput()const
{
    if(!IsCurrentViewportWorld() || !FSlateApplication::IsInitialized())return false;
    const auto View=GetWorld()->GetGameViewport()->GetGameViewportWidget();if(!View.IsValid())return false;
    auto& App=FSlateApplication::Get();
    if(!App.IsActive())return false; // cached SWindow identity can survive Alt-Tab
    const auto OwnerWindow=App.FindWidgetWindow(View.ToSharedRef());
    if(!OwnerWindow.IsValid())return false;
    // Native popup windows retain their parent viewport's ownership.
    for(auto Window=App.GetActiveTopLevelWindow();Window.IsValid();Window=Window->GetParentWindow())if(Window==OwnerWindow)return true;
    return false;
}
bool UEIGamepadSubsystem::OwnerDeviceConnected()const
{
    if(bSimulated || State.device<0)return false;
    return IPlatformInputDeviceMapper::Get().GetInputDeviceConnectionState(FInputDeviceId::CreateFromInternalId(State.device))==EInputDeviceConnectionState::Connected;
}

void UEIGamepadSubsystem::Mouse(FVector2D D)
{
    State.mouse(D.X, D.Y, FPlatformTime::Seconds());
    if (!Driving())
    {
        CloseWheel(false);
        StopFeedback();
    }
}
void UEIGamepadSubsystem::SuspendForLoading()
{
    CloseWheel(false);
    State.clear();
    State.take();
    SwitchChords.Reset();
    StopFeedback();
    bWorldInfo = false;
    UpdateSpellPoint(nullptr, 0);
    StopFieldSteering();
}
void UEIGamepadSubsystem::StopFieldSteering()
{
    DirectTriggerSubject.Reset();
    const auto* World = GetWorld();
    if (auto* PC = World ? Cast<AEICampaignViewController>(World->GetFirstPlayerController()) : nullptr)
        PC->GamepadStopSteering();
}
void UEIGamepadSubsystem::Keyboard()
{
    StopFieldSteering();
    State.deactivate();
    CloseWheel(false);
    StopFeedback();
}
bool UEIGamepadSubsystem::WheelOpen() const
{
    return Wheel.IsValid() && Wheel->bOpen;
}
bool UEIGamepadSubsystem::Field() const
{
    const auto* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
    return PC && EIControlGuide::Available(*PC);
}

static bool FieldPointer(const APlayerController* Owner)
{
    const auto* Field = Cast<AEICampaignViewController>(Owner);
    return Field && Field->GamepadPointer();
}

void UEIGamepadSubsystem::NoteDriving(APlayerController* Seat)
{
    const bool bNow = Driving();
    if (bWasDriving && !bNow)
        if (auto* Field = Cast<AEICampaignViewController>(Seat)) Field->FieldPadModeLeft();
    bWasDriving = bNow;
}
bool UEIGamepadSubsystem::NoEdgeScroll(const APlayerController* Seat)
{
    const UEIGamepadSubsystem* Pad = Seat ? Get(Seat) : nullptr;
    return Pad && Pad->Driving() && !FieldPointer(Seat);
}
bool UEIGamepadSubsystem::Pointer() const
{
    return !Field() || FieldPointer(GetWorld()->GetFirstPlayerController());
}
FString UEIGamepadSubsystem::PadButton(const char *Action) const
{
    const auto Name = ei::pad::buttonOf(State.bindings, Action);
    return Name.empty() ? FString(TEXT("—")) : FString(UTF8_TO_TCHAR(Name.c_str()));
}
FString UEIGamepadSubsystem::Glyph(const char *Action) const
{
    const auto Name = ei::pad::buttonOf(State.bindings, Action);
    const auto GlyphFamily = Family();
    return Name.empty() ? FString(TEXT("—"))
                        : FString(UTF8_TO_TCHAR(ei::pad::label(Name, TCHAR_TO_UTF8(*GlyphFamily)).c_str()));
}
FString UEIGamepadSubsystem::ButtonLabel(const char *Button) const
{
    return UTF8_TO_TCHAR(ei::pad::label(Button, TCHAR_TO_UTF8(*Family())).c_str());
}
void UEIGamepadSubsystem::BridgeKey(FKey K, bool Down)
{
    if (!FSlateApplication::IsInitialized())
        return;
    State.ignoreMouseUntil = FPlatformTime::Seconds() + .15;
    TGuardValue<bool> Guard(EIGamepadRuntime::Bridging, true);
    FKeyEvent E(K, FModifierKeysState(), 0, false, 0, 0);
    if (Down)
        FSlateApplication::Get().ProcessKeyDownEvent(E);
    else
        FSlateApplication::Get().ProcessKeyUpEvent(E);
    ++UiEvents;
}
void UEIGamepadSubsystem::Dispatch(const ei::pad::Event &E)
{
    using namespace ei::pad;
    if (E.action == "system" && (E.cancelled || E.phase == Phase::Up))
        bDirectTriggerHeld = false;
    if (E.cancelled)
    {
        SwitchChords.Remove(UTF8_TO_TCHAR(E.action.c_str()));
        return;
    }
    if (E.token != RouteToken)
        return;
    const bool Down = E.phase == Phase::Down, Tap = E.phase == Phase::Tap, Repeat = E.phase == Phase::Repeat;
    if (Wheel.IsValid() && Wheel->bOpen)
    {
        // pad_field.gd _wheel_action, one rule (ei::pad::wheelButton; PAR-2b7917d: L3, Menu and LB / RB on the rings).
        switch (wheelButton(Wheel->Opener, E.action, E.phase, Wheel->Selected >= 0 && Wheel->bFlicked))
        {
        case WheelButton::Cycle:
            if (Wheel->Items.Num() > 0)
            {
                const int32 D = E.action == "up" || E.action == "left" ? -1 : 1;
                Wheel->Selected = (Wheel->Selected + D + Wheel->Items.Num()) % Wheel->Items.Num();
                Wheel->bNeutral = true;
                Wheel->bFlicked = true;
            }
            return;
        case WheelButton::Turn:
            OpenWheel(E.action);  // the pages (actions, items) or the system wheel's tabs
            return;
        case WheelButton::Reopen:
            CloseWheel(false);
            OpenWheel(E.action);
            return;
        case WheelButton::Close:
            CloseWheel(false);
            return;
        case WheelButton::Confirm:
            CloseWheel(true);
            return;
        case WheelButton::CloseMenu:
        {
            CloseWheel(false);
            // The field's Menu (hud.toggle_menu), on the seat the field's own Act reaches.
            APlayerController* Seat = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
            if (auto* Host = Cast<AEIPlayerController>(Seat)) Host->GamepadAction(TEXT("menu"));
            else if (auto* Peer = Cast<AEICoopSessionPlayerController>(Seat)) Peer->GuestPadAction(TEXT("menu"), INDEX_NONE, false);
            return;
        }
        case WheelButton::Ignore:
            return;
        }
        return;
    }
    if (E.route == Route::Ui)
    {
        const auto Panel = Options.Pin();
        if (Panel && Panel->IsUp())
        {
            if (Down && E.action == "pause")
            {
                Panel->Accept();
                return;
            }
            if (Down && E.action == "menu")
            {
                Panel->Cancel();
                return;
            }
        }
        // The panels that take the pad themselves (pad_press): the dialogue box, the Esc signpost.
        if (UEIBriefingSubsystem *Talk = UEIBriefingSubsystem::Get(this))
            if (SEIDialogBox *Box = Talk->Box(); Box && Box->Mode != SEIDialogBox::EMode::Hidden &&
                Box->PadPress(UTF8_TO_TCHAR(E.action.c_str()), Down, Repeat))
                return;
        // EscSignpost.pad_press on every seat's Esc menu (GameHUD._on_esc_board): the signpost maps the button and
        // sends its own action to the seat (CL-360).
        if (const auto Esc = SeatEscMenu(GetWorld()); Esc && Esc->PadPress(UTF8_TO_TCHAR(E.action.c_str()), Down, E.phase == Phase::Hold))
            return;
        if (PanelDispatch(E))
            return;
        // PadUI._on_action: A clicks at a shown pointer; B is always Escape; X right-clicks there; LT / RT turn
        // the wheel; R3 shows or hides the pointer.
        if (Down && bUiPointerShown && E.action == "interact" && !(Panel && Panel->IsUp()))
        {
            PointerClick(EKeys::LeftMouseButton);
            return;
        }
        if (Down && bUiPointerShown && E.action == "context")
        {
            PointerClick(EKeys::RightMouseButton);
            return;
        }
        if (Down && (E.action == "mod" || E.action == "system"))
        {
            UiWheel(E.action == "mod");
            return;
        }
        if (Tap && E.action == "cursor")
        {
            bUiPointerShown = !bUiPointerShown;
            return;
        }
        if (Down && (E.action == "up" || E.action == "down" || E.action == "left" || E.action == "right"))
            bUiPointerShown = false;  // a D-pad move puts the pointer away
        FKey K;
        if (E.action == "up")
            K = EKeys::Up;
        if (E.action == "down")
            K = EKeys::Down;
        if (E.action == "left")
            K = EKeys::Left;
        if (E.action == "right")
            K = EKeys::Right;
        if (E.action == "interact")
            K = EKeys::Enter;
        if (E.action == "cancel" || E.action == "menu")
            K = EKeys::Escape;
        if (E.action == "actions")
            K = EKeys::PageUp;
        if (E.action == "items")
            K = EKeys::PageDown;
        if (K.IsValid() && (Down || Repeat))
        {
            State.ignoreMouseUntil = FPlatformTime::Seconds() + .15;
            if (auto *Menu = GetWorld()->GetAuthGameMode<AEIMenuGameMode>(); Menu && Menu->GamepadNavigate(K))
                return;
            BridgeKey(K, true);
            BridgeKey(K, false);
        }
        return;
    }
    if (!Field())
        return;
    auto* Owner = GetWorld()->GetFirstPlayerController();
    auto* PC = Cast<AEIPlayerController>(Owner);
    auto* Guest = Cast<AEICoopSessionPlayerController>(Owner);
    if (!PC && !Guest) return;
    if (PanelDispatch(E))  // a notice over the field (the death notice) takes the pad first
        return;
    ++FieldEvents;
    const bool Mod = State.down("mod") && E.action != "mod";
    // direct_control.gd active() on either seat (CL-361): the chosen view, a usable leader or not.
    const bool Direct = CastChecked<AEICampaignViewController>(Owner)->FieldDirectView();
    const bool ShowPointer = FieldPointer(Owner);
    const bool Tactical = !Direct && !ShowPointer;
    auto* Hud = Cast<AEIHUD>(Owner->GetHUD());
    const auto Act = [&](const TCHAR* Name) {
        if (PC) PC->GamepadAction(Name);
        else Guest->GuestPadAction(Name, INDEX_NONE, Mod);
    };
    const auto Force = [&](bool Alt) {
        const auto Stick = State.movement();
        if (PC) PC->PadForced(Alt, PC->PadStickGround(Stick));
        else Guest->GuestPadForced(Alt, Guest->GuestPadStickGround(Stick.x, Stick.y));
    };
    const auto CycleParty = [&](int32 Step) {
        if (auto* Seat = Cast<AEICampaignViewController>(Owner)) Seat->FieldCycleParty(Step);  // ONE-cycle
    };
    const FString Action = UTF8_TO_TCHAR(E.action.c_str());
    if (Down)
        SwitchChords.Remove(Action);
    else if (SwitchChords.Contains(Action))
        return;
    // Pin the whole chord at button-down, including modifier-first release.
    // Switching from tactical restores the source's last perspective (initially third person).
    if (Down && State.down("mod") && (E.action == "cursor" || E.action == "view"))
    {
        SwitchChords.Add(Action);
        Act(E.action == "cursor" ? TEXT("perspective") : TEXT("tactical"));
        return;
    }
    // RT is direct attack; its ordinary field role remains the game wheel.
    if (Down && E.action == "system" && Direct && !ShowPointer && !Mod)
    {
        auto* Seat = CastChecked<AEICampaignViewController>(Owner);
        DirectTriggerSubject = Seat->DirectViewSubject();
        // direct_control.gd handle_pad's "down" sets _fire and calls attack(), which a pause or the stick's hold
        // refuses there and then. The press kept here until it was read struck once the clock ran again.
        bDirectTriggerPressed = Seat->FieldDirectStrikeAllowed();
        bDirectTriggerHeld = true;
        return;
    }
    // X: a friendly spell on oneself, LT + X the forced move, else the ring.
    if (Down && E.action == "context" && !Direct)
    {
        // One rule on every seat (FieldPadContextChoice, CL-354).
        auto* Field = CastChecked<AEICampaignViewController>(Owner);
        switch (Field->FieldPadContextChoice(State.down("mod")))
        {
        case EIPadContext::CastSelf: Field->FieldPadCastSelf(); break;
        case EIPadContext::Forced: Force(true); break;
        default: OpenWheel(E.action); break;
        }
        return;
    }
    if (Down &&
        (E.action == "actions" || E.action == "items" || E.action == "context" || E.action == "system"))
    {
        OpenWheel(E.action);
        return;
    }
    // PadField._on_action: LT (mod) chords, the D-pad and the forced orders in the tactical field.
    // PadField: ["gait", "hold"] (no LT) shows the world labels, ["gait", "up"] hides them.
    if (E.action == "gait" && E.phase == Phase::Hold && !Mod)
    {
        bWorldInfo = true;
        return;
    }
    if (E.action == "gait" && E.phase == Phase::Up)
        bWorldInfo = false;
    if (Tap && E.action == "gait")
    {
        if (Mod)
        {
            if (Hud) Hud->MinimapNorth();
        }
        else
            OpenWheel(E.action);
        return;
    }
    if (Tap && E.action == "interact")
    {
        if (Mod && Tactical)
            Force(false);
        else
            Act(TEXT("interact"));
    }
    // pad_field.gd: A held is the forced attack with or without LT, B and Menu act on the press (ei::pad::fieldPress).
    switch (fieldPress(E.action, E.phase, Mod))
    {
    case FieldPress::Forced:
        if (Tactical) Force(false);
        break;
    case FieldPress::Minimap:
        if (Hud)
            Hud->ToggleMinimap();
        return;
    case FieldPress::Cancel:
        Act(TEXT("cancel"));
        break;
    case FieldPress::Menu:
        Act(TEXT("menu"));
        return;
    default:
        break;
    }
    if (Tap && E.action == "pause")
    {
        if (Mod)
            Act(TEXT("aggression"));
        else
            CastChecked<AEICampaignViewController>(Owner)->FieldClock(0);  // game.set_speed(0) on either seat (CL-355)
    }
    if (E.phase == Phase::Hold && E.action == "pause" && !Mod)
        CastChecked<AEICampaignViewController>(Owner)->FieldPadSpeedHold();
    // pad_field.gd:650-669: the D-pad keeps its field actions in every view (PAR-ccccfe5: before, only the tactical one);
    // direct_control.gd pad_action and _cursor_action take no D-pad press. The forced orders above stay tactical.
    if (Down && (E.action == "left" || E.action == "right"))
    {
        const int32 Step = E.action == "right" ? 1 : -1;
        if (Mod) { if (Hud) Hud->CyclePadPanelView(Step); }
        else if (PC) PC->CyclePadTarget(Step);
        else Guest->CycleGuestPadTarget(Step);
    }
    if (Tap && E.action == "up")
        CycleParty(Mod ? -1 : 1);
    if (E.phase == Phase::Hold && E.action == "up" && !Mod)
    {
        if (PC) PC->SelectAll();
        else Guest->SelectAllKey();
    }
    if (Tap && E.action == "down")
    {
        if (Mod)
            CycleParty(1);
        else
            Act(TEXT("examine"));
    }
    if (E.phase == Phase::Hold && E.action == "down" && !Mod)
        Act(TEXT("sneak"));
    if (Tap && E.action == "view" && Mod)
    {
        LogMode = (LogMode + 1) % 2;
        if (Hud)
            Hud->KeyLog(LogMode);
        return;
    }
    if (Tap && E.action == "view")
        Act(TEXT("quests"));
    if (E.phase == Phase::Hold && E.action == "view")
        Act(TEXT("journal"));
    if (Tap && E.action == "cursor")
        Act(TEXT("pointer"));
}
void UEIGamepadSubsystem::ReadDirectTrigger(AActor& Subject, bool bTargeting, bool& bHeld, bool& bPressed)
{
    if (DirectTriggerSubject.Get() != &Subject) return;
    bPressed |= std::exchange(bDirectTriggerPressed, false);
    // DirectControl.attack consumes a cast confirmation until the next physical press.
    if (bTargeting) bDirectTriggerHeld = false;
    bHeld |= bDirectTriggerHeld && State.down("system") && !State.down("mod");
    if (!bDirectTriggerHeld) DirectTriggerSubject.Reset();
}

void UEIGamepadSubsystem::UpdateSpellPoint(APlayerController* Owner, float Dt)
{
    // The seat's armed spell or belt item (ONE-aim): one read for either seat.
    const auto* Seat = Cast<AEICampaignViewController>(Owner);
    const AEICameraPawn* Camera = nullptr;
    AActor* Caster = nullptr;
    FString Spell;
    TOptional<FVector> Target;
    if (Seat && Seat->SeatPadAimSource(Caster, Spell, Target)) Camera = Seat->SeatCamera();
    if (!Caster || Caster != AimCaster.Get() || Spell != AimSpell) Reticle.Reset();
    AimCaster = Caster;
    AimSpell = MoveTemp(Spell);
    const auto Stick = State.movement();
    if (!Caster || !Camera || Stick.length() < .01 || Dt <= 0) return;

    const FVector Origin = Caster->GetActorLocation();
    const FVector Start = Reticle.IsSet() ? *Reticle : Target.Get(Origin + EIGamepadRing::GroundDirection(Camera,{0,-1}) * 400.);
    const FVector Moved = Start + EIGamepadRing::GroundDirection(Camera,Stick) * (900. * Stick.length() * Dt);
    FVector Offset = Moved - Origin;
    Offset.Z = 0;
    FVector Point = Origin + Offset.GetClampedToMaxSize(3000.);
    if (const auto* Map = AEIMapActor::Find(Owner->GetWorld()))
        Point.Z = 100. * Map->StandableHeightAtEI(Point.X / 100., -Point.Y / 100.);
    Reticle = Point;
}

void UEIGamepadSubsystem::PointerStep(float Dt)
{
    if (!FSlateApplication::IsInitialized() || !GetWorld()->GetGameViewport())
        return;
    auto &App = FSlateApplication::Get();
    auto *PC = GetWorld()->GetFirstPlayerController();
    if (!PC)
        return;
    int32 W, H;
    PC->GetViewportSize(W, H);
    auto Delta = ei::pad::pointerDelta(State.movement(), Dt, H, State.config, PointerAcceleration);
    // PadGyro.delta: the tilt moves the pointer too (pad_gyro, calibrated on first use).
    // PadGyro.update on the pad that owns the input: a takeover stops the old sensor (pad_input.gd _owns).
    ei::gyro::select(Gyro, State.device);
    ei::gyro::update(Gyro, ei::gyro::reading(GyroSample, State.device, FPlatformTime::Seconds()), Dt, EIOptions::Get("pad_gyro") != 0);
    const ei::gyro::Delta Tilt = ei::gyro::delta(Gyro, Dt, float(H), float(EIOptions::Get("pad_gyro_sensitivity")));
    Delta.x += Tilt.x;
    Delta.y += Tilt.y;
    if (!Delta.x && !Delta.y)
        return;
    const FVector2D Old = App.GetCursorPos();
    FVector2D P = Old + FVector2D(Delta.x, Delta.y);
    if (auto View = GetWorld()->GetGameViewport()->GetGameViewportWidget())
    {
        const FGeometry G = View->GetCachedGeometry();
        const FVector2D Low = G.GetAbsolutePosition(), High = Low + G.GetLocalSize() * G.Scale;
        P.X = FMath::Clamp(P.X, Low.X + 1, High.X - 1);
        P.Y = FMath::Clamp(P.Y, Low.Y + 1, High.Y - 1);
    }
    State.ignoreMouseUntil = FPlatformTime::Seconds() + .1;
    bUiPointerShown = true;  // move_pointer: the pointer is on
    TGuardValue<bool> Guard(EIGamepadRuntime::Bridging, true);
    const EIGamepadRuntime::FPadPointerScope Scope(App, bSimulated);
    PadPointer = P;
    App.SetCursorPos(P);
    App.ProcessMouseMoveEvent(FPointerEvent(0, P, Old, TSet<FKey>(), EKeys::Invalid, 0, FModifierKeysState()),
                              true);
}
FVector2D UEIGamepadSubsystem::DirectStickStep(ei::pad::Vec Move, bool bFirstPerson, float Dt, float& Heading, float& Tilt) const
{
    const auto Look = ei::pad::lookDelta(State.aiming(), State.config, Dt);
    Heading = FRotator::NormalizeAxis(Heading - float(FMath::RadiansToDegrees(Look.x)));
    Tilt = FMath::Clamp(Tilt + float(FMath::RadiansToDegrees(Look.y)),
                        bFirstPerson ? -83.1f : -63.f, bFirstPerson ? 77.35f : 45.84f);
    return FVector2D(Move.x, -Move.y);
}

void UEIGamepadSubsystem::Tick(float)
{
    if (!GetWorld() || GetWorld()->bIsTearingDown || !FSlateApplication::IsInitialized())
        return;
    if(!IsCurrentViewportWorld()){
        State.deactivate();CloseWheel(false);StopFeedback();
        if(Wheel.IsValid()){Wheel->bDriving=false;Wheel->Bounds.Reset();}
        return;
    }
    if (const auto* Loading = UEILoadingScreen::Get(this); Loading && Loading->BlocksGameplayInput())
    {
        LastTime = FPlatformTime::Seconds();
        return;
    }
    EIGamepadSmoke::Start(this); // current viewport only; Start also waits for the playing PC
    WheelShotsSmoke();
    auto &App = FSlateApplication::Get();
    const double Now = FPlatformTime::Seconds(), Dt = FMath::Clamp(Now - LastTime, 0., .1);
    LastTime = Now;
    State.config = EIGamepadRuntime::Config();
    const bool Active=OwnsViewportInput() || bWheelShotsDrive;  // the wheel smoke drives itself, focused or not
    const bool OwnerAlive=State.ownerConnection(OwnerDeviceConnected(),bSimulated);
    if (!Active || !OwnerAlive || !State.config.enabled)
    {
        State.deactivate();
        ei::gyro::stop(Gyro);  // focus or the owner lost: no rate is left for the pointer's return
        CloseWheel(false);
        StopFeedback();
    }
    bActive = Active;
    if (!Wheel.IsValid() && GetWorld()->GetGameViewport())
    {
        SAssignNew(Wheel, SEIGamepadWheel);
        GetWorld()->GetGameViewport()->AddViewportWidgetContent(Wheel.ToSharedRef(), 70);
    }
    const auto Route = Wheel.IsValid() && Wheel->bOpen ? ei::pad::Route::Wheel
                       : Field()                       ? ei::pad::Route::Field
                                                       : ei::pad::Route::Ui;
    const auto Focus = App.GetKeyboardFocusedWidget();
    const SWidget *FocusPtr = Focus.Get();
    // Cancel across modal ownership changes. No delayed tap from a closed menu
    // can attack or confirm a target in the world behind it.
    if (Route != LastRoute || (Route == ei::pad::Route::Ui && FocusPtr != LastFocus))
    {
        State.clear();
        ++RouteToken;
        LastRoute = Route;
        LastFocus = FocusPtr;
    }
    State.tick(Now, Dt);
    for (const auto &E : State.take())
        Dispatch(E);
    auto* Owner = GetWorld()->GetFirstPlayerController();
    NoteDriving(Owner);
    const bool bSteer = Driving() && Field() && !FieldPointer(Owner);
    if (DirectTriggerSubject.IsValid())
    {
        const auto* Controller = Cast<AEICampaignViewController>(Owner);
        if (!bSteer || State.down("mod") || !Controller || DirectTriggerSubject.Get() != Controller->DirectViewSubject())
            DirectTriggerSubject.Reset();
    }
    UpdateSpellPoint(bSteer ? Owner : nullptr, float(Dt));
    // PadField._process's tactical frame, one function for either seat (CL-381): the soft target's refresh and the
    // right stick's turn and zoom, a living leader or not.
    if (auto* Seat = Cast<AEICampaignViewController>(Owner))
        Seat->FieldPadTacticalStep(*this, bSteer, float(Dt));
    // PadField on a guest: the movement stick walks and steers its own units (the host's GamepadStep's roles).
    if (auto *Guest = Cast<AEICoopSessionPlayerController>(Owner))
    {
        if (bSteer || Guest->PadWalk.actor() || Guest->bGuestPadSteering)
        {
            Guest->GamepadFieldStep(*this, bSteer, float(Dt));
        }
    }
    if (auto *PC = Cast<AEIPlayerController>(Owner))
        PC->GamepadStep(*this, float(Dt));
    if (const auto *Seat = Cast<AEICampaignViewController>(Owner))
    {
        // PadField._rumble_poll / _light_poll on either seat (ONE-d4aec7c): an own unit falling, the leader's damage
        // and its health on the light; the seat supplies its units and leader.
        TArray<TPair<uint64, bool>> Units;
        uint64 Leader = 0;
        float Health = 0, MaxHealth = 0;
        int32 Level = 0;
        Seat->SeatPadFeedback(Units, Leader, Health, MaxHealth, Level);
        for (const auto &Unit : Units)
        {
            const bool Dead = !Unit.Value;
            if (const bool *Before = PartyDeaths.Find(Unit.Key); Before && !*Before && Dead)
                Rumble(.8f, 1.f, .4f);
            PartyDeaths.Add(Unit.Key, Dead);
        }
        if (FeedbackLeader != Leader)
        {
            FeedbackLeader = Leader;
            OldHealth = Leader ? Health : -1;
            OldLevel = -1;
        }
        if (Leader)
        {
            const auto V = ei::pad::damageRumble(OldHealth, Health, MaxHealth, State.config, Driving());
            OldHealth = Health;
            if (V.seconds > 0 && State.config.rumble > 0)
                Rumble(float(V.weak * 100 / State.config.rumble),float(V.strong * 100 / State.config.rumble),float(V.seconds));
            // _rumble_poll's level-up, on either seat from its leader's level (PAR-740417a: before, no pulse).
            if (const auto Up = ei::pad::levelRumble(OldLevel, Level); Up.seconds > 0)
            {
                Rumble(Up.weak, Up.strong, Up.seconds);
                ++LevelPulses;
            }
            OldLevel = Level;
        }
        // PadField._light_poll (option pad_light): the leader's health, green to red; no leader, dim bronze.
        if (OwnerAlive && State.config.enabled && EIOptions::Get("pad_light") != 0)
            EIPadLight::Set(Leader ? ei::padlight::healthColour(Health / FMath::Max(MaxHealth, 1.f)) : ei::padlight::noLeader());
    }
    if (Driving() && Active && (!Wheel.IsValid() || !Wheel->bOpen) && Pointer())
        PointerStep(float(Dt));
    else
        PointerAcceleration = 0;
    {
        // PadUI._process: the system cursor hidden while the pad drives without a pointer shown.
        const bool bPointerShown = Field() ? FieldPointer(GetWorld()->GetFirstPlayerController()) : bUiPointerShown;
        const bool bHide = Driving() && Active && !bPointerShown;
        if (bHide != bPadHidCursor)
        {
            if (const TSharedPtr<ICursor> Cursor = FSlateApplication::Get().GetPlatformCursor())
                Cursor->Show(!bHide);
            bPadHidCursor = bHide;
        }
        // The right stick scrolls a screen: a wheel step each 0.12 s / |y|.
        if (Driving() && Active && !Field())
        {
            const auto Right = ei::pad::stick(State.axes[0], State.axes[1], false, State.config);
            SEIDialogBox *Box = nullptr;
            if (UEIBriefingSubsystem *Talk = UEIBriefingSubsystem::Get(this))
                Box = Talk->Box();
            IEIPadPanel *Top = IEIPadPanel::Top();
            if (Box && Box->Mode != SEIDialogBox::EMode::Hidden)
                Box->PadRightStick(float(Right.y), float(Dt));
            else if (Top && Top->PadRightStick(float(Right.x), float(Right.y), float(Dt)))
                ;
            else if (FMath::Abs(Right.y) > 0.5)
            {
                if (FPlatformTime::Seconds() >= UiWheelDue)
                {
                    UiWheelDue = FPlatformTime::Seconds() + 0.12 / FMath::Abs(Right.y);
                    UiWheel(Right.y < 0.0);
                }
            }
            else
                UiWheelDue = 0.0;
        }
    }
    if (RumbleUntil > 0 && Now >= RumbleUntil)
        StopFeedback();
    if (Wheel.IsValid())
    {
        Wheel->bDriving = (Driving() && Active) || bWheelShotsDrive;
        Wheel->bUi = !Field();
        Wheel->Prompts.Reset();
        Wheel->PromptsOff.Reset();
        Wheel->GlyphFamily = Family();
        // world_info without L3 held: the release went to a menu, or the pad was unplugged.
        if (bWorldInfo && !State.down("gait") && !bWorldLabelsSmoke)
            bWorldInfo = false;
        WheelItemViews(float(Dt));
        if (Wheel->bOpen)
            {const auto Right=ei::pad::stick(State.axes[0],State.axes[1],false,State.config);Wheel->Choose(Right.length()>.1?Right:State.movement());}
        else if (PadPresentation() && Field())
        {
            EIGamepadRing::FieldHints(*GetWorld()->GetFirstPlayerController(), *this, Wheel->Prompts, &Wheel->PromptsOff);
        }
        Wheel->HintsFromBottom = 128.0f;
        if (!Wheel->bOpen && PadPresentation() && !Field() && EIGamepadRing::EscHints(GetWorld(), *this, Wheel->Prompts))
            Wheel->HintsFromBottom = 14.0f;
        if (Wheel->bOpen)
        {
            const auto Add = [&](const FString &B, const TCHAR *Label) { Wheel->Prompts.Add({B, EIText::T(Label)}); };
            Add(PadButton("interact"), TEXT("Select"));
            Add(PadButton("cancel"), TEXT("Close"));
            if (Wheel->Opener == "actions" || Wheel->Opener == "items" || Wheel->Opener == "system")
            {
                Add(PadButton("actions"), TEXT("Previous page"));
                Add(PadButton("items"), TEXT("Next page"));
                if (Wheel->Opener != "system")
                    Add(PadButton("mod"), TEXT("Use at once"));
                else if (Wheel->Page % 2)
                    Add(PadButton("mod"), TEXT("Store view"));
            }
            else if (Wheel->Opener == "context")
                Add(TEXT("DPAD_LR"), TEXT("Select"));
        }
    }
}
void UEIGamepadSubsystem::Rumble(float Weak, float Strong, float Seconds)
{
    LastRumble = ei::pad::rumble(Weak, Strong, Seconds, State.config, Driving());
    if (LastRumble.seconds <= 0)
        return;
    RumbleUntil = FPlatformTime::Seconds() + LastRumble.seconds;
}
bool UEIGamepadSubsystem::ApplyFeedback(IInputInterface *Output, int32 DefaultController)
{
    // Merge through the PC's normal force-feedback update, so its following
    // zero/default update cannot immediately cancel a one-shot motor request.
    if (bSimulated || !HardwareAttached() || State.device < 0)
        return false;
    if (!Driving() || RumbleUntil <= FPlatformTime::Seconds() || !Output)
        return false;
    const FInputDeviceId Device = FInputDeviceId::CreateFromInternalId(State.device);
    auto &Mapper = IPlatformInputDeviceMapper::Get();
    int32 Controller = INDEX_NONE;
    if (Mapper.GetInputDeviceConnectionState(Device) != EInputDeviceConnectionState::Connected ||
        !Mapper.RemapUserAndDeviceToControllerId(Mapper.GetUserForInputDevice(Device), Controller, Device))
        return false;
    FForceFeedbackValues V;
    V.LeftLarge = V.RightLarge = float(LastRumble.strong);
    V.LeftSmall = V.RightSmall = float(LastRumble.weak);
    Output->SetForceFeedbackChannelValues(Controller, V);
    FeedbackController = Controller;
    ++MotorCalls;
    return Controller == DefaultController;
}

void UEIGamepadSubsystem::StopFeedback()
{
    RumbleUntil = 0;
    if (FeedbackController >= 0 && FSlateApplication::IsInitialized())
        if (auto *Output = FSlateApplication::Get().GetInputInterface())
        {
            Output->SetForceFeedbackChannelValues(FeedbackController, FForceFeedbackValues());
            ++MotorCalls;
        }
    FeedbackController = -1;
}
FString UEIGamepadSubsystem::Hardware(int32 Device)
{
    // "<input class>::<hardware id>": XInput's pads, or GameInput's configured ones ("GameInput::DualSense").
    if (Device >= 0)
        if (const auto *Devices = UInputDeviceSubsystem::Get())
            return Devices->GetInputDeviceHardwareIdentifier(FInputDeviceId::CreateFromInternalId(Device)).ToString();
    return FString();
}
FString UEIGamepadSubsystem::Family() const
{
    return UTF8_TO_TCHAR(FamilyFor(State.config.glyphs).c_str());
}
std::string UEIGamepadSubsystem::FamilyFor(int32 Glyphs) const
{
    FString Name = bSimulated ? FString() : Hardware(State.device);
#if WITH_DEV_AUTOMATION_TESTS
    if (!HardwareForTest.IsEmpty()) Name = HardwareForTest;
#endif
    return ei::pad::family(Glyphs, 0, TCHAR_TO_UTF8(*Name), FPlatformMisc::GetEnvironmentVariable(TEXT("SteamDeck")) == TEXT("1"));
}
std::string UEIGamepadSubsystem::FamilyFor(const UObject* Context, int32 Glyphs)
{
    if (const UEIGamepadSubsystem* Pad = Context ? Get(Context) : nullptr) return Pad->FamilyFor(Glyphs);
    return ei::pad::family(Glyphs, 0, "", FPlatformMisc::GetEnvironmentVariable(TEXT("SteamDeck")) == TEXT("1"));
}
void UEIGamepadSubsystem::PointerClick(FKey Button)
{
    if (!FSlateApplication::IsInitialized())
        return;
    auto &App = FSlateApplication::Get();
    // A simulated pad clicks where it put the pointer, whether or not the OS cursor followed.
    const FVector2D P = bSimulated && PadPointer.IsSet() ? PadPointer.GetValue() : App.GetCursorPos();
    TGuardValue<bool> Guard(EIGamepadRuntime::Bridging, true);
    const EIGamepadRuntime::FPadPointerScope Scope(App, bSimulated);
    TSet<FKey> Pressed;
    Pressed.Add(Button);
    App.ProcessMouseButtonDownEvent(nullptr,
                                    FPointerEvent(0, P, P, Pressed, Button, 0, FModifierKeysState()));
    App.ProcessMouseButtonUpEvent(FPointerEvent(0, P, P, TSet<FKey>(), Button, 0, FModifierKeysState()));
    ++UiEvents;
}
void UEIGamepadSubsystem::OpenWheel(const std::string &Action)
{
    if (!Wheel.IsValid() || (!Wheel->bOpen && !Field()))
        return;
    auto *PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
    // A co-op guest's wheel: its own pages and ring (EICoopGuestPadWheel.cpp).
    auto *Guest = PC ? nullptr : Cast<AEICoopSessionPlayerController>(GetWorld()->GetFirstPlayerController());
    if (!PC && !Guest)
        return;
    APlayerController *Owner = PC ? static_cast<APlayerController *>(PC) : Guest;
    const bool WasOpen = Wheel->bOpen;
    if (WasOpen)
    {
        // PadField._turn_page: LB / RB step through all four pages (spells, actions | belt, weapons);
        // RT on the game wheel and L3 on the gait ring close them again.
        if ((Action == "system" && Wheel->Opener == "system") || (Action == "gait" && Wheel->Opener == "gait"))
        {
            CloseWheel(false);
            return;
        }
        if ((Action == "actions" || Action == "items") && (Wheel->Opener == "actions" || Wheel->Opener == "items"))
        {
            const int32 At = (Wheel->Opener == "items" ? 2 : 0) + Wheel->Page % 2;
            const int32 Next = (At + (Action == "actions" ? -1 : 1) + 4) % 4;
            Wheel->Opener = Next < 2 ? "actions" : "items";
            Wheel->Page = Next % 2;
            ei::pad::keepWheelPage(Wheel->KeptPages, Wheel->Opener, Wheel->Page);
        }
        // LB / RB on the system wheel step between its Game and Camera tabs (pad_field.gd, AUD-b428dee).
        if ((Action == "actions" || Action == "items") && Wheel->Opener == "system")
        {
            Wheel->Page = (Wheel->Page + 1) % 2;
            ei::pad::keepWheelPage(Wheel->KeptPages, Wheel->Opener, Wheel->Page);
        }
    }
    else
    {
        Wheel->Opener = Action;
        Wheel->Page = ei::pad::wheelPage(Wheel->KeptPages, Action);  // PAR-a6e0e27: before, page 0 every time
        Wheel->bNeutral = false;
        Wheel->bFlicked = false;
    }
    if (!WasOpen && Action == "context")
    {
        // open_ring: the soft target and the ground ahead
        if (PC) PC->PadOpenRing(PC->PadStickGround(State.movement()));
        else Guest->GuestPadOpenRing(Guest->GuestPadStickGround(State.movement().x, State.movement().y));
    }
    const FString Kind = UTF8_TO_TCHAR(Wheel->Opener.c_str());
    TArray<FString> Labels, Commands;
    TArray<int32> Indices;
    TArray<AEIPlayerController::FPadEntryInfo> Info;
    if (PC) PC->GamepadEntries(UTF8_TO_TCHAR(Wheel->Opener.c_str()), Wheel->Page, Labels, Commands, Indices, &Info);
    else Guest->GuestPadEntries(UTF8_TO_TCHAR(Wheel->Opener.c_str()), Wheel->Page, Labels, Commands, Indices, &Info);
    Wheel->Items.Reset();
    Wheel->Selected = -1;
    for (int32 I = 0; I < Labels.Num(); ++I)
    {
        TWeakObjectPtr<AEIPlayerController> HostOwner = PC;
        TWeakObjectPtr<AEICoopSessionPlayerController> GuestOwner = Guest;
        const FString Command = Commands[I];
        const int32 Index = Indices[I];
        const auto Equipment = Info.IsValidIndex(I) ? Info[I].Equipment : nullptr;
        Wheel->Items.Add({Labels[I], [HostOwner, GuestOwner, Command, Index, Equipment]
                          {
                              auto* Host = HostOwner.Get();
                              auto* Guest = GuestOwner.Get();
                              APlayerController* Controller = Host ? static_cast<APlayerController*>(Host) : Guest;
                              if (!Controller) return;
                              int32 Cell = Index;
                              if (Command == TEXT("weapon") && Equipment)
                              {
                                  if (auto* Hud = Cast<AEIHUD>(Controller->GetHUD())) Hud->KeySelectWeapon(*Equipment, Cell);
                                  return;
                              }
                              if (Command == TEXT("belt") && Equipment)
                              {
                                  Cell = EIEquipmentView::ResolveQuick(*Equipment, EIEquipmentView::Read(Controller), Index);
                                  if (Cell == INDEX_NONE) return;
                              }
                              if (Guest)
                              {
                                  const auto* Pad = UEIGamepadSubsystem::Get(Guest);
                                  Guest->GuestPadAction(Command, Cell, Pad && Pad->ActionModifier());
                              }
                              else Host->GamepadAction(Command, Cell);
                          }});
        if (Info.IsValidIndex(I))
        {
            SEIGamepadWheel::FItem &Item = Wheel->Items.Last();
            if (!Info[I].Icon.empty())
            {
                int32 Frames = 1;
                Item.Icon = CursorStrip(Info[I].Icon, Frames);
                Item.IconFrames = Frames;
                Item.bCaption = Info[I].Icon.rfind("cursor_attack_", 0) == 0;  // an aimed part: its name under the strip
            }
            else if (Info[I].Gait >= 0)
                Item.Icon = GaitTexture(Info[I].Gait);
            else if (!Info[I].Item.IsEmpty())
                Item.ItemId = Info[I].Item;
            else if (Info[I].SpellTexture >= 0)
                if (AEIHUD *Hud = Cast<AEIHUD>(Owner->GetHUD()))
                    Item.Icon = Hud->WheelSpellIcon(Info[I].SpellTexture);
            Item.Short = Info[I].Short;
            Item.Tip = Info[I].Tip;
            Item.bEnabled = Info[I].bEnabled;
            Item.bOn = Info[I].bOn;
            Item.Angle = Info[I].Angle;
        }
    }
    // _fill_wheel: the page's name as the title, every page of the opener's family over the wheel.
    Wheel->Pages.Reset();
    if (Wheel->Opener == "actions" || Wheel->Opener == "items")
    {
        for (const TCHAR *Name : {TEXT("Spells"), TEXT("Actions"), TEXT("Belt"), TEXT("Weapons")})
            Wheel->Pages.Add(EIText::T(Name));
    }
    else if (Wheel->Opener == "system")
    {
        Wheel->Pages.Add(EIText::T(TEXT("Game")));
        Wheel->Pages.Add(EIText::T(TEXT("Camera")));
    }
    const int32 PageAt = (Wheel->Opener == "items" ? 2 : 0) + Wheel->Page % 2;
    // The ring's and the gait's preselection (_ring_entries, _gait_entries).
    const int32 Preselect = PC ? PC->PadWheelPreselect : Guest->GuestPadPreselect;
    if (Wheel->Opener == "context" || Wheel->Opener == "gait")
        Wheel->Selected = Wheel->Items.IsValidIndex(Preselect) ? Preselect : -1;
    if (!WasOpen)
        Wheel->OpenedAt = FPlatformTime::Seconds();
    Wheel->Title = Wheel->Opener == "context" ? (PC ? PC->PadRingTitle : Guest->GuestPadRingTitle)
                   : Wheel->Pages.IsValidIndex(PageAt) && Wheel->Opener != "system" ? Wheel->Pages[PageAt]
                   : Wheel->Opener == "system" ? Wheel->Pages[Wheel->Page % 2]
                   : EIText::T(Wheel->Opener == "gait" ? TEXT("Movement mode") : TEXT("Target ring"));
    // The page index the list brackets (PadWheel.page): within the four, or the system's two.
    Wheel->PageShown = Wheel->Opener == "system" ? Wheel->Page % 2 : PageAt;
    Wheel->bOpen = true;
    LastRoute = ei::pad::Route::Wheel;
    // Preserve a pause that predated this wheel. Multiplayer never pauses.
    if (!WasOpen && State.config.wheelPause && GetWorld()->GetNetMode() == NM_Standalone &&
        !UGameplayStatics::IsGamePaused(GetWorld()))
        bWheelPaused = UGameplayStatics::SetGamePaused(GetWorld(), true);
}
void UEIGamepadSubsystem::CloseWheel(bool Confirm)
{
    if (!Wheel.IsValid() || !Wheel->bOpen)
        return;
    TFunction<void()> Run;
    // PadField: a greyed entry does nothing when picked.
    if (Confirm && Wheel->Items.IsValidIndex(Wheel->Selected) && Wheel->Items[Wheel->Selected].bEnabled)
        Run = Wheel->Items[Wheel->Selected].Run;
    // AUD-a0a5146: PadField._confirm reads the modifier before close_wheel; State.clear() below drops it.
    const bool bModifier = State.down("mod");
    Wheel->bOpen = false;
    Wheel->Items.Reset();
    Wheel->Selected = -1;
    if (bWheelPaused)
    {
        UGameplayStatics::SetGamePaused(GetWorld(), false);
        bWheelPaused = false;
    }
    State.clear();
    ++RouteToken;
    LastRoute = Field() ? ei::pad::Route::Field : ei::pad::Route::Ui;
    if (Run)
    {
        TGuardValue<bool> Running(bWheelRunning, true);
        TGuardValue<bool> Modifier(bWheelModifier, bModifier);
        Run();
    }
}
void UEIGamepadSubsystem::Fields(FJsonObject &J) const
{
    if (Reticle.IsSet())
    {
        J.SetNumberField(TEXT("pad_reticle_x"), Reticle->X);
        J.SetNumberField(TEXT("pad_reticle_y"), Reticle->Y);
    }
    J.SetStringField(TEXT("pad_wheel_shots"), WheelShotLog);
    J.SetBoolField(TEXT("pad_pointer"), Pointer());
    J.SetBoolField(TEXT("pad_cursor_hidden"), bPadHidCursor);
    J.SetBoolField(TEXT("pad_driving"), Driving());
    J.SetBoolField(TEXT("pad_simulated"), bSimulated);
    J.SetBoolField(TEXT("pad_hardware_attached"), HardwareAttached());
    J.SetBoolField(TEXT("pad_owner_device_connected"),OwnerDeviceConnected());
    J.SetBoolField(TEXT("pad_current_viewport_world"),IsCurrentViewportWorld());
    J.SetNumberField(TEXT("pad_device"), State.device);
    J.SetNumberField(TEXT("pad_analog_events"), AnalogEvents);
    J.SetNumberField(TEXT("pad_button_events"), ButtonEvents);
    J.SetNumberField(TEXT("pad_ui_events"), UiEvents);
    J.SetNumberField(TEXT("pad_field_events"), FieldEvents);
    J.SetNumberField(TEXT("pad_motor_calls"), MotorCalls);
    J.SetNumberField(TEXT("pad_rumble_weak"), LastRumble.weak);
    J.SetNumberField(TEXT("pad_rumble_strong"), LastRumble.strong);
    J.SetNumberField(TEXT("pad_route_token"), double(RouteToken));
    J.SetNumberField(TEXT("pad_move_x"), State.movement().x);
    J.SetNumberField(TEXT("pad_move_y"), State.movement().y);
    J.SetNumberField(TEXT("pad_aim_x"), State.aiming().x);
    J.SetNumberField(TEXT("pad_aim_y"), State.aiming().y);
    J.SetBoolField(TEXT("pad_wheel_open"), Wheel.IsValid() && Wheel->bOpen);
    J.SetNumberField(TEXT("pad_paint_frame"), Wheel.IsValid() ? double(Wheel->PaintedFrame) : 0);
    TArray<TSharedPtr<FJsonValue>> Labels, Bounds;
    if (Wheel.IsValid())
    {
        for (int32 I = 0; I < Wheel->Prompts.Num(); ++I)
            Labels.Add(MakeShared<FJsonValueString>(Wheel->Prompts[I].Key + TEXT(" ") + Wheel->Prompts[I].Value + (Wheel->PromptsOff.Contains(I) ? TEXT(" (off)") : TEXT(""))));
        for (const auto &B : Wheel->Bounds)
        {
            TArray<TSharedPtr<FJsonValue>> R;
            for (double V : {B.Min.X, B.Min.Y, B.Max.X, B.Max.Y})
                R.Add(MakeShared<FJsonValueNumber>(V));
            Bounds.Add(MakeShared<FJsonValueArray>(R));
        }
    }
    J.SetArrayField(TEXT("pad_prompt_labels"), Labels);
    J.SetArrayField(TEXT("pad_paint_bounds"), Bounds);
}

UTexture2D *UEIGamepadSubsystem::CursorStrip(const std::string &Name, int32 &Frames)
{
    const FString Key = UTF8_TO_TCHAR(Name.c_str());
    if (const TStrongObjectPtr<UTexture2D> *Found = CursorStrips.Find(Key))
    {
        Frames = CursorStripFrames.FindRef(Key);
        return Found->Get();
    }
    UEIGameDataSubsystem *Data = UEIGameDataSubsystem::Get(this);
    if (!Data || !Data->IsOpen())
        return nullptr;
    ei::Image Image = Data->Game().loadImage(Name);
    UTexture2D *T = nullptr;
    Frames = 1;
    if (ei::cursor::prepareStrip(Image))
    {
        Frames = FMath::Max(1, Image.width / 32);
        T = EIUnreal::MakeTexture(Image, true, true);
    }
    CursorStrips.Add(Key, TStrongObjectPtr<UTexture2D>(T));
    CursorStripFrames.Add(Key, Frames);
    return T;
}

void UEIGamepadSubsystem::UiWheel(bool bUp)
{
    // PadUI.wheel: one mouse-wheel step at the pointer.
    if (!FSlateApplication::IsInitialized())
        return;
    auto &App = FSlateApplication::Get();
    const FVector2D P = App.GetCursorPos();
    TGuardValue<bool> Guard(EIGamepadRuntime::Bridging, true);
    App.ProcessMouseWheelOrGestureEvent(FPointerEvent(0, P, P, TSet<FKey>(), EKeys::MouseWheelAxis, bUp ? 1.0f : -1.0f, FModifierKeysState()), nullptr);
    ++UiEvents;
}

void UEIGamepadSubsystem::SnapPanel(const TArray<FBox2D> &Targets, const std::string &Dir)
{
    // PadUI._snap on the panel's targets: from the focused one (its centre) by the direction, else the one nearest
    // the pointer; the pointer goes to its centre and shows.
    if (!FSlateApplication::IsInitialized())
        return;
    auto &App = FSlateApplication::Get();
    std::vector<ei::pad::SnapRect> Rects;
    int32 Current = -1;
    for (int32 I = 0; I < Targets.Num(); ++I)
    {
        const FBox2D &B = Targets[I];
        Rects.push_back({float(B.Min.X), float(B.Min.Y), float(B.Max.X), float(B.Max.Y)});
        if (bPanelFocus && FVector2D::Distance(B.GetCenter(), PanelFocus) < 2.0)
            Current = I;
    }
    const int32 D = Dir == "up" ? 1 : Dir == "down" ? 2 : Dir == "left" ? 3 : Dir == "right" ? 4 : 0;
    const FVector2D From = bSimulated && PadPointer.IsSet() ? PadPointer.GetValue() : App.GetCursorPos();
    const int32 Next = ei::pad::snap(Rects, Current, D, float(From.X), float(From.Y));
    if (Next < 0)
        return;
    const FVector2D To = Targets[Next].GetCenter();
    PanelFocus = To;
    bPanelFocus = true;
    bUiPointerShown = true;
    State.ignoreMouseUntil = FPlatformTime::Seconds() + .15;
    TGuardValue<bool> Guard(EIGamepadRuntime::Bridging, true);
    const EIGamepadRuntime::FPadPointerScope Scope(App, bSimulated);
    PadPointer = To;
    App.SetCursorPos(To);
    App.ProcessMouseMoveEvent(FPointerEvent(0, To, From, TSet<FKey>(), EKeys::Invalid, 0, FModifierKeysState()), true);
    ++UiEvents;
}

bool UEIGamepadSubsystem::PanelDispatch(const ei::pad::Event &E)
{
    using namespace ei::pad;
    const bool Down = E.phase == Phase::Down, Repeat = E.phase == Phase::Repeat;
    // PadUI's top "pad_panel": its own presses, then its snap targets (the D-pad moves between them, A clicks).
    if (IEIPadPanel *Top = IEIPadPanel::Top())
    {
        if ((Down || E.phase == Phase::Hold) && Top->PadPress(UTF8_TO_TCHAR(E.action.c_str()), Down))
            return true;
        TArray<FBox2D> Targets;
        Top->PadTargets(Targets);
        const bool bDpad = E.action == "up" || E.action == "down" || E.action == "left" || E.action == "right";
        if (!Targets.IsEmpty() && ((bDpad && (Down || Repeat)) || (E.action == "interact" && Down)))
        {
            SnapPanel(Targets, bDpad ? E.action : std::string());
            if (E.action == "interact")
                PointerClick(EKeys::LeftMouseButton);
            return true;
        }
    }
    return false;
}

UTexture2D *UEIGamepadSubsystem::GaitTexture(int32 Gait)
{
    if (Gait < 0 || Gait > 3)
        return nullptr;
    if (!GaitTextures[Gait].IsValid())
        if (UEIGameDataSubsystem *Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
        {
            const ei::Image Icon = ei::hud::gaitIcon(Data->Game().loadImage("battle00"), Gait);
            if (Icon.valid())
                GaitTextures[Gait] = TStrongObjectPtr<UTexture2D>(EIUnreal::MakeTexture(Icon, true, true));
        }
    return GaitTextures[Gait].Get();
}

void UEIGamepadSubsystem::WheelItemViews(float Dt)
{
    AEIPortraits *Stage = AEIPortraits::Get(GetWorld());
    UEIGameDataSubsystem *Data = UEIGameDataSubsystem::Get(this);
    TSet<int32> Shown;
    if (Stage && Data && Data->IsOpen() && Wheel.IsValid() && Wheel->bOpen && Wheel->CellPixels > 0.0f)
    {
        // The view as the camp's fitted cell (ItemView.fit_slot), its pixels 1.7 cells across.
        const float Extent = FMath::Min(240.0f, ei::camp::FitCell);
        ei::talk::Frame Frame;
        Frame.k = Wheel->CellPixels * 1.7f / Extent;
        for (int32 I = 0; I < Wheel->Items.Num(); ++I)
        {
            SEIGamepadWheel::FItem &Item = Wheel->Items[I];
            if (Item.ItemId.IsEmpty())
                continue;
            const std::string Id = TCHAR_TO_UTF8(*Item.ItemId);
            ei::hud::ItemPlace Place = ei::camp::slotPlace({0, 0, Extent, Extent}, false, Frame, true, ei::camp::bagKind(*Data->Game().db, Id));
            ei::hud::ItemSpin &Spin = WheelSpins.FindOrAdd(WheelSlotBase + I);
            const bool bTurns = Place.spin.x != 0.0f || Place.spin.y != 0.0f || Place.spin.z != 0.0f;
            ei::hud::spinStep(Spin, bTurns && I == Wheel->Selected, Dt);  // v.spin = i == selected
            Place.angle = Spin.angle;
            Shown.Add(WheelSlotBase + I);
            UMaterialInstanceDynamic *View = Stage->ItemView(WheelSlotBase + I, Item.ItemId, Place, Frame.k);
            Item.Model = View;
            WheelModels += View ? 1 : 0;
        }
    }
    if (Stage)
        Stage->RetainItems(WheelSlotBase, WheelSlotBase + 16, Shown);
}
