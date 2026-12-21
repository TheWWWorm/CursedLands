#pragma once
#include "CoreMinimal.h"
#include "EIFormats_gyro.h"
#include "EIFormats_gamepad.h"
#include "EIFormats_hud.h"
#include "InputCoreTypes.h"
#include "UObject/StrongObjectPtr.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIGamepadSubsystem.generated.h"

class SEIOptions;
class SWidget;
struct FInputKeyEventArgs;
// World-owned input preprocessor: also works in the signpost menu, whose PC
// deliberately is not AEIPlayerController. Devices are never inferred from a
// simulated event. All field actions are routed through the existing commands.
UCLASS()
class CURSEDLANDSUE_API UEIGamepadSubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()
  public:
    friend class FEIPadWheelModifierTest;
    friend class FEIPadWheelTapTest;  // CursedLands.Coop.Player.PadWheelTapKeepsTheRing (AUD-8467cc2, AUD-b428dee)
    friend class FEICoopOneFieldCursorTest;  // AUD-3fefdea: the pad's edge rule on both seats
    friend class FEICoopOnePadExamineTest;  // AUD-d83bb06: leaving the pad ends the examination
    friend class FEITutorialWheelGateTest;  // AUD-f35284f
    friend class FEICoopOnePadFieldStepTest;
    friend class FEICoopOnePadFieldGateTest;  // PAR-ccccfe5: the D-pad in every view
    friend class FEICoopOnePadInteractTest;  // CL-501: the spell point
    friend class FEICoopOneFieldOpenTest;
    friend class FEICoopPadDisconnectNoticeTest;  // PAR-9c5613f: the notice on every seat
    friend class FEIPadWheelPageMemoryTest;  // CursedLands.Coop.Player.PadWheelRemembersItsPage (PAR-a6e0e27)
    friend class FEIPadWheelButtonsTest;  // CursedLands.Coop.Player.PadWheelButtons (PAR-2b7917d, PAR-cb7b965)
    // PadField._confirm: the modifier as it was when the wheel was confirmed, while the picked entry runs (closing
    // clears the held input); otherwise the held modifier now. Both seats' spell and belt use ask this (AUD-a0a5146).
    bool ActionModifier() const { return bWheelRunning ? bWheelModifier : State.down("mod"); }
    // -EIPadWheelShots: each wheel page opened in turn with its first entry picked, a screenshot of each.
    void WheelShotsSmoke();
    double PadTargetDue = 0.0;
    bool TargetRefreshDue(double Now)
    {
        if (Now < PadTargetDue) return false;
        PadTargetDue = Now + 0.12;
        return true;
    }
    FString WheelShotLog;
    int32 WheelShotStep = 0;
    double WheelShotNext = -1.0;
    bool bWheelShotsDrive = false;  // the smoke draws the wheel as a pad user sees it
    // The pad's presentation (wheels, hints, the target marker) is drawn: the pad drives, or a smoke shows it.
    bool PadPresentation() const { return Driving() || bWheelShotsDrive; }
    virtual bool DoesSupportWorldType(EWorldType::Type Type) const override;
    virtual void Initialize(FSubsystemCollectionBase &Collection) override;
    virtual void Deinitialize() override;
    virtual void Tick(float DeltaTime) override;
    virtual bool IsTickableWhenPaused() const override
    {
        return true;
    }
    virtual TStatId GetStatId() const override;
    static UEIGamepadSubsystem *Get(const UObject *Context);
    bool Input(const FInputKeyEventArgs &Args);
    bool Key(FKey Key, bool Down, int32 Device, bool Simulated = false);
    bool Axis(FKey Key, float Value, int32 Device, bool Simulated = false);
    void Mouse(FVector2D Delta);
    bool ObservingPointer() const { return Observer.IsValid(); }
    void Keyboard();
    void SuspendForLoading();
    void ReadDirectTrigger(AActor& Subject, bool bTargeting, bool& bHeld, bool& bPressed);
    FVector2D DirectStickStep(ei::pad::Vec Move, bool bFirstPerson, float Dt, float& Heading, float& Tilt) const;
    void SetOptions(TSharedPtr<SEIOptions> Panel);
    void Reload();
    ei::pad::State State;
    static ei::pad::Bindings LoadBindings();
    static bool SaveBindings(const ei::pad::Bindings &Map);
    static FString BindingsPath();
    static FString Button(FKey Key);
    FString Glyph(const char *Action) const;
    // PadInput.label: a button or stick ("LS", "RS", "UP") in the pad's glyph family.
    FString ButtonLabel(const char *Button) const;
    // The button bound to an action ("A", "LB"; "—" unbound): a hint's key, drawn as its family's glyph.
    FString PadButton(const char *Action) const;
    // HudDial.gait_icon's figures (ei::hud::gaitIcon on "battle00"), made once.
    class UTexture2D *GaitTexture(int32 Gait);
    TStrongObjectPtr<class UTexture2D> GaitTextures[4];
    // PadWheel._place_items: each item cell's model (AEIPortraits::ItemView), the picked one turning.
    void WheelItemViews(float Dt);
    TMap<int32, ei::hud::ItemSpin> WheelSpins;
    static constexpr int32 WheelSlotBase = 1200;  // AEIPortraits item cells (AEIPortraits::WheelSlotBase: its own range)
    int32 WheelModels = 0;
    // Tactical spell targeting belongs to the local input device. Only confirmation sends a game action.
    const TOptional<FVector>& SpellPoint() const { return Reticle; }
    void ClearSpellPoint() { Reticle.Reset(); }
    bool AimingSpell() const { return AimCaster.IsValid(); }
    bool bWorldInfo = false;
    bool bWorldLabelsSmoke = false;  // -EIPadWheelShots holds world_info itself
    bool Driving() const
    {
        return State.driving && State.config.enabled;
    }
    bool Field() const;
    bool WheelOpen() const;
    bool Pointer() const;
    // pad_field.gd rig.pad_no_edge (pad and not cursor_mode): while the pad drives without the seat's pad pointer,
    // the hidden mouse neither edge-scrolls the camera nor shows the edge arrows (AUD-3fefdea).
    static bool NoEdgeScroll(const APlayerController* Seat);
    // unit_panel.gd ignore_hover, the same rule: while the pad drives without the seat's pad pointer the hidden mouse
    // names no unit to the unit panel (AUD-d83bb06).
    static bool IgnoresHover(const APlayerController* Seat) { return NoEdgeScroll(Seat); }
    // pad_field.gd _on_mode, once a frame for the seat: input leaving the pad ends its examination (AUD-d83bb06).
    void NoteDriving(APlayerController* Seat);
    // The glyph family a pad_glyphs choice shows with this pad (Auto: the connected hardware, a Steam Deck), for the
    // options' draft value as for the game's (AUD-a4f379d: the binding page passed no hardware and showed Xbox).
    std::string FamilyFor(int32 Glyphs) const;
    static std::string FamilyFor(const UObject* Context, int32 Glyphs);
    bool bWasDriving = false;  // Driving() at the last NoteDriving (every build: NoteDriving reads it)
#if WITH_DEV_AUTOMATION_TESTS
    FString HardwareForTest;  // stands in for the connected pad's hardware identifier
#endif
    bool IgnoreMouse() const
    {
        return FPlatformTime::Seconds() < State.ignoreMouseUntil;
    }
    bool Simulated() const
    {
        return bSimulated;
    }
    bool HardwareAttached() const;
    bool IsCurrentViewportWorld()const;
    bool OwnsViewportInput()const;
    bool OwnerDeviceConnected()const;
    void Rumble(float Weak, float Strong, float Seconds);
    bool ApplyFeedback(class IInputInterface *Output, int32 DefaultController);
    void Fields(class FJsonObject &Json) const;
    // Synthetic UI key delivery must not change the input mode back to keyboard.
    static bool KeyBridge();
    // An original cursor's 32 x 32 strip (GameCursor.frames), keyed like the game cursor; null without the data.
    class UTexture2D *CursorStrip(const std::string &Name, int32 &Frames);

  private:
    TSharedPtr<class IInputProcessor> Observer;
  public:
    // PadGyro: the last motion event (its pad and time) and the owning pad's calibration (AUD-2fa8c59: one slot,
    // whatever sent it, read on long after the stream stopped).
    ei::gyro::Sample GyroSample;
    ei::gyro::State Gyro;
    // A motion event has arrived: this device has a gyroscope (PadGyro._source).
    bool bGyroSeen = false;
    // PadGyro.calibrate, the Gamepad page's row: false without a gyroscope.
    bool CalibrateGyro()
    {
        if (!bGyroSeen)
        {
            return false;
        }
        ei::gyro::select(Gyro, State.device);
        ei::gyro::calibrate(Gyro);
        return true;
    }
  private:
    FDelegateHandle ConnectionHandle;
  public:
    // PadField._on_connection: a dropped pad in use is logged and pauses a single-player game.
    void OnConnection(EInputDeviceConnectionState NewState, FPlatformUserId User, FInputDeviceId Device);
    int32 DisconnectNotices = 0;
  private:
    TWeakPtr<SEIOptions> Options;
    TSharedPtr<class SEIGamepadWheel> Wheel;
    uint64 RouteToken = 1;
    ei::pad::Route LastRoute = ei::pad::Route::Ui;
    const SWidget *LastFocus = nullptr;
    TSet<FString> SwitchChords;
    int32 LogMode = 0;  // PadField._log_mode: LT + View cycles the message log
    // PadUI: on screens the pointer shows after the stick moved it, hides after a D-pad move; R3 toggles it.
    // While the pad drives with no pointer shown, the system cursor is hidden (_hidden_by_pad).
    bool bUiPointerShown = false, bPadHidCursor = false;
    double UiWheelDue = 0.0;
    void UiWheel(bool bUp);
    void SnapPanel(const TArray<FBox2D> &Targets, const std::string &Dir);
    bool PanelDispatch(const ei::pad::Event &E);
    FVector2D PanelFocus = FVector2D::ZeroVector;
    bool bPanelFocus = false;
  public:
    bool UiPointerShown() const { return bUiPointerShown; }
    // Where the pad last put the pointer (snaps and stick moves).
    TOptional<FVector2D> PadPointer;
  private:
    TMap<FString, TStrongObjectPtr<class UTexture2D>> CursorStrips;
    TMap<FString, int32> CursorStripFrames;
    bool bSimulated = false, bActive = true, bWheelPaused = false;
    bool bWheelRunning = false, bWheelModifier = false;
    double LastTime = 0, PointerAcceleration = 0, RumbleUntil = 0;
    float OldHealth = -1;
    uint64 FeedbackLeader = 0;
    int32 OldLevel = -1;

public:
    int32 LevelPulses = 0;  // level-up pulses given (PAR-740417a)

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopOnePadRumbleDispatchTest;
    int32 SimulatedFeedbackUpdatesForTest = 0;
#endif
    TMap<uint64, bool> PartyDeaths;
    ei::pad::Rumble LastRumble;
    int32 FeedbackController = -1;
    int32 AnalogEvents = 0, ButtonEvents = 0, MotorCalls = 0, UiEvents = 0, FieldEvents = 0;
    TOptional<FVector> Reticle;
    TWeakObjectPtr<AActor> DirectTriggerSubject;
    bool bDirectTriggerPressed = false;
    bool bDirectTriggerHeld = false;
    TWeakObjectPtr<AActor> AimCaster;
    FString AimSpell;
    void UpdateSpellPoint(APlayerController* Owner, float RealDelta);
    void FinishPadInput(int32 BeforeDevice, ei::pad::InputResult Result, bool Simulated);
    void Dispatch(const ei::pad::Event &Event);
    void BridgeKey(FKey Key, bool Down);
    void PointerClick(FKey Button);
    FString Family() const;
    static FString Hardware(int32 Device);
    void PointerStep(float RealDelta);
    static bool WriteFeedback(IInputInterface& Output, int32 Controller, int32 DefaultController,
                              const ei::pad::Rumble& Pulse);
    void StopFeedback();
    void StopFieldSteering();
    void OpenWheel(const std::string &Action);
    void CloseWheel(bool Confirm);
};
