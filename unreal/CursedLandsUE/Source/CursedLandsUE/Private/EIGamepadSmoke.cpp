#include "EIGamepadSmoke.h"
#include "EIPadLight.h"
#include "EIGamepadWheel.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "EIGamepadSubsystem.h"
#include "EIHUD.h"
#include "EIDeathNotice.h"
#include "EIPadPanel.h"
#include "EIMessageBox.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EIUnit.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/IInputProcessor.h"
#include "Framework/Application/SlateApplication.h"
#include "Misc/ScopeExit.h"
#include "InputKeyEventArgs.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"
#include "Widgets/SViewport.h"

namespace EIGamepadProbe
{
struct FProbe
{
    TWeakObjectPtr<UEIGamepadSubsystem> Pad;
    FString Output;
    double Start = FPlatformTime::Seconds(), At = 0;
    int32 Step = 0;
    TArray<uint8> BeforeOptions, BeforeBindings;
    TSharedRef<FJsonObject> Json = MakeShared<FJsonObject>();
    TArray<TSharedPtr<FJsonValue>> Stages, Rows;
    FVector Origin;
    TSharedPtr<SEIOptions> Options;
    bool Reload = false;
};
class FViewportOwnershipSpy : public IInputProcessor
{
public:
    int32 Downs=0,Ups=0;
    void Tick(float,FSlateApplication&,TSharedRef<ICursor>)override{}
    bool HandleKeyDownEvent(FSlateApplication&,const FKeyEvent& E)override{if(E.GetKey()!=EKeys::Gamepad_DPad_Up)return false;++Downs;return true;}
    bool HandleKeyUpEvent(FSlateApplication&,const FKeyEvent& E)override{if(E.GetKey()!=EKeys::Gamepad_DPad_Up)return false;++Ups;return true;}
};
bool InactiveWorldProbe(UEIGamepadSubsystem* Active,FJsonObject& Json)
{
    UWorld* World=Active?Active->GetWorld():nullptr;if(!GEngine || !World || !World->GetGameViewport() || !FSlateApplication::IsInitialized())return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* Temporary=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!Temporary)return false;
    ON_SCOPE_EXIT{GEngine->DestroyWorldContext(Temporary);Temporary->DestroyWorld(false);};
    auto& Context=GEngine->CreateNewWorldContext(EWorldType::Game);Context.SetCurrentWorld(Temporary);
    Context.OwningGameInstance=World->GetGameInstance();Context.GameViewport=World->GetGameViewport();Temporary->SetGameInstance(World->GetGameInstance());
    auto* Other=Temporary->GetSubsystem<UEIGamepadSubsystem>();if(!Other)return false;
    // The temporary world's newly registered preprocessor is at index0.
    // A spy at1 consumes injected Slate events before they reach the actual
    // playing world. No synthetic event is interpreted as a hardware pad.
    auto Spy=MakeShared<FViewportOwnershipSpy>();auto& App=FSlateApplication::Get();
    if(!App.RegisterInputPreProcessor(Spy,1))return false;
    ON_SCOPE_EXIT{App.UnregisterInputPreProcessor(Spy);};
    const FKeyEvent Event(EKeys::Gamepad_DPad_Up,FModifierKeysState(),0,false,0,0);
    App.ProcessKeyDownEvent(Event);App.ProcessKeyUpEvent(Event);
    const bool Rejected=!Other->Input(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftX,IE_Axis,1,1,FInputDeviceId::CreateFromInternalId(99)));
    Json.SetBoolField(TEXT("inactive_world_rejected"),Rejected && !Other->Driving());
    Json.SetBoolField(TEXT("inactive_observer_passed"),Spy->Downs==1 && Spy->Ups==1);
    Json.SetBoolField(TEXT("current_world_retained"),World->GetGameViewport()->GetWorld()==World && Active->GetWorld()==World);
    return true;
}
bool Binding(const ei::pad::Bindings& Map,const char* Button,const char* Action)
{
    const auto It=Map.find(Button);return It!=Map.end() && It->second==Action;
}
// The Gamepad page's rows. Two of them lead a key without a row (ei::options::followers), which takes their value.
const char *Names[] = {"pad_enabled", "pad_rumble", "pad_deadzone", "pad_cursor_speed", "pad_wheel_pause",
                       "pad_glyphs",  "pad_swap_sticks", "direct_pad_x", "direct_pad_curve"};
const int32 Values[] = {1, 35, 20, 65, 1, 2, 1, 75, 2};
const char *Followers[] = {"direct_pad_deadzone", "direct_pad_y"};
const int32 FollowerValues[] = {20, 75};
bool Stored()
{
    bool Good = true;
    for (int32 I = 0; I < UE_ARRAY_COUNT(Names); ++I)
        Good &= EIOptions::Get(Names[I]) == Values[I];
    for (int32 I = 0; I < UE_ARRAY_COUNT(Followers); ++I)
        Good &= EIOptions::Get(Followers[I]) == FollowerValues[I];
    return Good;
}
} // namespace EIGamepadProbe
void EIGamepadSmoke::Start(UEIGamepadSubsystem *Pad)
{
    static FString Output;
    static const bool Enabled=FParse::Value(FCommandLine::Get(),TEXT("EIGamepadProbe="),Output);
    static bool Started=false;
    if(!Enabled || Started)return;
    // Initialize may run for a bootstrap/temporary Game world before the
    // actual campaign exists. Claim this process only after the current
    // playing viewport, its controller and its leader are ready and active.
    if(!Pad || !Pad->IsCurrentViewportWorld() || !Pad->OwnsViewportInput())return;
    UWorld* ProbeWorld=Pad->GetWorld();
    auto* ProbePC=ProbeWorld?Cast<AEIPlayerController>(ProbeWorld->GetFirstPlayerController()):nullptr;
    auto* ProbeMode=ProbeWorld?ProbeWorld->GetAuthGameMode<AEIPlayGameMode>():nullptr;
    if(!ProbePC || !ProbeMode || !ProbePC->DirectLeader())return;
    Started=true;
    UE_LOG(LogTemp,Display,TEXT("EIGamepadProbe claimed current playing world %s"),*ProbeWorld->GetName());
    const auto S = MakeShared<EIGamepadProbe::FProbe>();
    S->Pad = Pad;
    S->Output = Output;
    S->Json->SetStringField(TEXT("lifecycle_world"),ProbeWorld->GetName());
    S->Json->SetBoolField(TEXT("lifecycle_current_world"),Pad->IsCurrentViewportWorld());
    S->Json->SetBoolField(TEXT("lifecycle_player_ready"),ProbePC->DirectLeader()!=nullptr);
    S->Reload = FParse::Param(FCommandLine::Get(), TEXT("EIGamepadReload"));
    FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda(
        [S](float)
        {
            auto *P = S->Pad.Get();
            UWorld *W = P ? P->GetWorld() : nullptr;
            if (!W || W->bIsTearingDown)
            {
                S->Json->SetStringField(TEXT("error"),TEXT("claimed gamepad probe world ended"));
                S->Json->SetNumberField(TEXT("phase"),S->Step);
                FString Text;FJsonSerializer::Serialize(S->Json,TJsonWriterFactory<>::Create(&Text));
                FFileHelper::SaveStringToFile(Text,*S->Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                S->Options.Reset();FPlatformMisc::RequestExit(false);
                return false;
            }
            const double Now = FPlatformTime::Seconds();
            auto *PC = Cast<AEIPlayerController>(W->GetFirstPlayerController());
            auto *Mode = W->GetAuthGameMode<AEIPlayGameMode>();
            const auto Finish = [&](const TCHAR *Error)
            {
                S->Json->SetStringField(TEXT("error"), Error);
                S->Json->SetNumberField(TEXT("phase"), S->Step);
                S->Json->SetArrayField(TEXT("stages"), S->Stages);
                S->Json->SetArrayField(TEXT("rows"), S->Rows);
                FString Text;
                FJsonSerializer::Serialize(S->Json, TJsonWriterFactory<>::Create(&Text));
                FFileHelper::SaveStringToFile(Text, *S->Output,
                                              FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
                S->Options.Reset();
                FPlatformMisc::RequestExit(false);
            };
            if(Now-S->Start>140)
            {
                S->Json->SetBoolField(TEXT("deadline_controller_ready"),PC!=nullptr);
                S->Json->SetBoolField(TEXT("deadline_mode_ready"),Mode!=nullptr);
                S->Json->SetBoolField(TEXT("deadline_leader_ready"),PC && PC->DirectLeader()!=nullptr);
                Finish(!PC?TEXT("claimed gamepad probe lost controller at deadline"):!Mode?TEXT("claimed gamepad probe lost play mode at deadline"):!PC->DirectLeader()?TEXT("claimed gamepad probe lost leader at deadline"):TEXT("native gamepad probe deadline"));
                return false;
            }
            if (Now < S->At || Now - S->Start < 5)
                return true;
            if (!PC || !Mode || !PC->DirectLeader())
                return true;

            const auto Set = [&](const TCHAR *Key, bool V) { S->Json->SetBoolField(Key, V); };
            const auto Input = [&](FKey K, EInputEvent Event, float Value)
            {
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(K, Event, Value, 1,
                                                                 FInputDeviceId::CreateFromInternalId(7)));
            };
            const auto Tap = [&](FKey K)
            {
                Input(K, IE_Pressed, 1);
                Input(K, IE_Released, 0);
            };
            const auto Axis = [&](FKey K, float Value) { Input(K, IE_Axis, Value); };
            const auto Shot = [&](const TCHAR *Phase)
            {
                FScreenshotRequest::RequestScreenshot(FPaths::ChangeExtension(S->Output, TEXT("")) +
                                                          TEXT("-") + Phase + TEXT(".png"),
                                                      true, false);
            };
            const auto Record = [&](const TCHAR *Phase)
            {
                const auto J = MakeShared<FJsonObject>();
                J->SetStringField(TEXT("phase"), Phase);
                P->Fields(*J);
                PC->DirectFields(*J);
                if(S->Options.IsValid())S->Options->PadBindingFields(*J);
                int32 Width, Height;
                PC->GetViewportSize(Width, Height);
                float MX = 0, MY = 0;
                PC->GetMousePosition(MX, MY);
                J->SetNumberField(TEXT("mouse_x"), MX);
                J->SetNumberField(TEXT("mouse_y"), MY);
                J->SetNumberField(TEXT("width"), Width);
                J->SetNumberField(TEXT("height"), Height);
                const auto At = PC->DirectLeader()->GetActorLocation();
                FVector Eye;
                FRotator Look;
                PC->GetPlayerViewPoint(Eye, Look);
                J->SetNumberField(TEXT("view_yaw"), Look.Yaw);
                J->SetNumberField(TEXT("view_pitch"), Look.Pitch);
                J->SetNumberField(TEXT("leader_x"), At.X);
                J->SetNumberField(TEXT("leader_y"), At.Y);
                const ei::padlight::Rgb Light = EIPadLight::Last();
                J->SetNumberField(TEXT("pad_light_r"), Light.r);
                J->SetNumberField(TEXT("pad_light_g"), Light.g);
                J->SetNumberField(TEXT("pad_light_b"), Light.b);
                J->SetNumberField(TEXT("pad_light_writes"), EIPadLight::Writes());
                S->Stages.Add(MakeShared<FJsonValueObject>(J));
            };
            const auto Rows = [&]
            {
                for (const auto &It : S->Options->Rows)
                {
                    // The page's own rows (the gyro calibration, the buttons with the controller's state): where they stand and what they say.
                    if (It.Value.Name == TEXT("pad_gyro_calibrate") || It.Value.Name == TEXT("pad_buttons"))
                    {
                        const auto Own = MakeShared<FJsonObject>();
                        Own->SetNumberField(TEXT("row"), It.Key);
                        Own->SetStringField(TEXT("label"), It.Value.Label);
                        Own->SetStringField(TEXT("help"), It.Value.Tip);
                        Own->SetStringField(TEXT("status"), It.Value.Keys);
                        S->Json->SetObjectField(It.Value.Name, Own);
                    }
                    if (!ei::options::find(TCHAR_TO_UTF8(*It.Value.Name)))
                        continue;
                    const auto J = MakeShared<FJsonObject>();
                    J->SetStringField(TEXT("name"), It.Value.Name);
                    J->SetNumberField(TEXT("row"), It.Key);
                    J->SetStringField(TEXT("label"), It.Value.Label);
                    J->SetStringField(TEXT("help"), It.Value.Tip);
                    TArray<TSharedPtr<FJsonValue>> Choices;
                    for (const auto &C : It.Value.Choices)
                        Choices.Add(MakeShared<FJsonValueString>(C));
                    J->SetArrayField(TEXT("choices"), Choices);
                    S->Rows.Add(MakeShared<FJsonValueObject>(J));
                }
            };
            const auto Edit = [&]
            {
                for (int32 I = 0; I < UE_ARRAY_COUNT(EIGamepadProbe::Names); ++I)
                {
                    const auto *O = ei::options::find(EIGamepadProbe::Names[I]);
                    S->Options->ShowGroup(O->group);
                    S->Options->Sel = O->row;
                    const int32 Current = S->Options->Values.at(O->name);
                    const int32 Want = EIGamepadProbe::Values[I];
                    for (int32 N = 0; N < FMath::Abs(Want - Current); ++N)
                        Tap(Want >= Current ? EKeys::Gamepad_DPad_Right : EKeys::Gamepad_DPad_Left);
                }
            };
            if (S->Reload)
            {
                bool Good = EIGamepadProbe::Binding(P->State.bindings,"B","interact") && EIGamepadProbe::Binding(P->State.bindings,"A","cancel");
                Good &= EIGamepadProbe::Stored();
                Set(TEXT("reload_values"), Good);
                Tap(EKeys::Gamepad_DPad_Up);
                if (S->Step == 0)
                {
                    ++S->Step;
                    S->At = Now + 1;
                    return true;
                }
                if (S->Step == 1)
                {
                    Record(TEXT("reload-prompts"));
                    Shot(TEXT("reload-prompts"));
                    ++S->Step;
                    S->At = Now + 1;
                    return true;
                }
                Finish(TEXT(""));
                return false;
            }
            switch (S->Step)
            {
            case 0:
                FFileHelper::LoadFileToArray(S->BeforeOptions, *EIOptions::Path());
                FFileHelper::LoadFileToArray(S->BeforeBindings, *UEIGamepadSubsystem::BindingsPath());
                S->Origin = PC->DirectLeader()->GetActorLocation();
                Axis(EKeys::Gamepad_LeftX, .1f);
                break;
            case 1:
                Record(TEXT("deadzone"));
                Axis(EKeys::Gamepad_LeftX, .65f);
                break;
            case 2:
                Record(TEXT("tactical-move"));
                Axis(EKeys::Gamepad_LeftX, 0);
                break;
            case 3:
                Record(TEXT("tactical-neutral"));
                Axis(EKeys::Gamepad_LeftTriggerAxis, .6f);
                Input(EKeys::Gamepad_RightThumbstick, IE_Pressed, 1);
                Axis(EKeys::Gamepad_LeftTriggerAxis, 0);
                Input(EKeys::Gamepad_RightThumbstick, IE_Released, 0);
                break;
            case 4:
                Axis(EKeys::Gamepad_LeftTriggerAxis, 0);
                Record(TEXT("direct"));
                Axis(EKeys::Gamepad_RightX, .7f);
                break;
            case 5:
                Record(TEXT("look"));
                Axis(EKeys::Gamepad_RightX, 0);
                Axis(EKeys::Gamepad_LeftY, .7f);
                break;
            case 6:
                Record(TEXT("direct-move"));
                Axis(EKeys::Gamepad_LeftY, 0);
                break;
            case 7:
                Record(TEXT("direct-neutral"));
                Axis(EKeys::Gamepad_LeftTriggerAxis, .6f);
                Input(EKeys::Gamepad_RightThumbstick, IE_Pressed, 1);
                Axis(EKeys::Gamepad_LeftTriggerAxis, 0);
                Input(EKeys::Gamepad_RightThumbstick, IE_Released, 0);
                break;
            case 8:
                Record(TEXT("first-person"));
                Tap(EKeys::Gamepad_LeftShoulder);
                break;
            case 9:
                Record(TEXT("wheel"));
                Shot(TEXT("wheel"));
                break;
            case 10:
                Tap(EKeys::Gamepad_FaceButton_Right);
                Record(TEXT("wheel-cancel"));
                P->Rumble(.4f, 1.5f, .15f);
                Record(TEXT("feedback"));
                Tap(EKeys::Gamepad_Special_Right);
                break;
            case 11:
            {
                Set(TEXT("ownership_probe_setup"),EIGamepadProbe::InactiveWorldProbe(P,*S->Json));
                if(FParse::Param(FCommandLine::Get(),TEXT("EIGamepadOwnershipOnly"))){Finish(TEXT(""));return false;}

                if (!Mode->EscMenu.IsValid() || !Mode->EscMenu->IsUp())
                {
                    Finish(TEXT("gamepad menu did not open"));
                    return false;
                }
                // The files as the Options screen finds them: the LT + R3 chord saved its view (switch_view's
                // save_settings), and a cancel must leave exactly these bytes.
                FFileHelper::LoadFileToArray(S->BeforeOptions, *EIOptions::Path());
                FFileHelper::LoadFileToArray(S->BeforeBindings, *UEIGamepadSubsystem::BindingsPath());
                // Geometric navigation stops at the end of the signpost.
                // The cursor can start below Options on the Exit board.
                for (const FKey& Direction : {EKeys::Gamepad_DPad_Down, EKeys::Gamepad_DPad_Up})
                {
                    for (int32 I = 0; I < 6 && Mode->EscMenu->Hover != 4; ++I)
                    {
                        const int32 Previous = Mode->EscMenu->Hover;
                        Tap(Direction);
                        if (Mode->EscMenu->Hover == Previous) break;
                    }
                }
                Tap(EKeys::Gamepad_FaceButton_Bottom);
                S->Options = Mode->OptionsPanel;
                if (!S->Options.IsValid() || !S->Options->IsUp())
                {
                    // What the pad met: the signpost's hover and boards, whether it is the top pad panel, its clicks.
                    TArray<FBox2D> Boards;
                    Mode->EscMenu->PadTargets(Boards);
                    S->Json->SetNumberField(TEXT("esc_hover"), Mode->EscMenu->Hover);
                    S->Json->SetNumberField(TEXT("esc_boards"), Boards.Num());
                    S->Json->SetNumberField(TEXT("esc_clicks"), Mode->EscMenu->Clicks);
                    S->Json->SetBoolField(TEXT("esc_top_panel"), IEIPadPanel::Top() == static_cast<IEIPadPanel*>(Mode->EscMenu.Get()));
                    S->Json->SetBoolField(TEXT("esc_covered"), Mode->EscMenu->IsCovered());
                    {
                        // The widgets under the pad's pointer and the boards it snapped between.
                        auto &App = FSlateApplication::Get();
                        const FVector2D At = P->PadPointer.IsSet() ? P->PadPointer.GetValue() : App.GetCursorPos();
                        const FWidgetPath Path = App.LocateWindowUnderMouse(At, App.GetInteractiveTopLevelWindows(), false, 0);
                        FString Under;
                        for (int32 I = 0; I < Path.Widgets.Num(); ++I)
                            Under += Path.Widgets[I].Widget->GetTypeAsString() + TEXT(" ");
                        FString Box;
                        for (const FBox2D &B : Boards)
                            Box += FString::Printf(TEXT("[%.0f,%.0f-%.0f,%.0f] "), B.Min.X, B.Min.Y, B.Max.X, B.Max.Y);
                        for (const TSharedRef<SWindow> &Win : App.GetInteractiveTopLevelWindows())
                            Under += FString::Printf(TEXT("| win %s at %.0f,%.0f size %.0fx%.0f within %d input %d visible %d "), *Win->GetTitle().ToString(),
                                Win->GetPositionInScreen().X, Win->GetPositionInScreen().Y, Win->GetSizeInScreen().X, Win->GetSizeInScreen().Y,
                                Win->IsScreenspaceMouseWithin(At) ? 1 : 0, Win->AcceptsInput() ? 1 : 0, Win->IsVisible() ? 1 : 0);
                        S->Json->SetStringField(TEXT("esc_under"), Under);
                        S->Json->SetStringField(TEXT("esc_board_boxes"), Box);
                        S->Json->SetStringField(TEXT("esc_pointer"), FString::Printf(TEXT("%.0f,%.0f os %.0f,%.0f active %d"), At.X, At.Y,
                            App.GetCursorPos().X, App.GetCursorPos().Y, App.IsActive() ? 1 : 0));
                    }
                    Record(TEXT("options-flow"));
                    Finish(TEXT("normal gamepad options flow failed"));
                    return false;
                }
                S->Options->ShowGroup(ei::options::GamepadGroup);
                Rows();
                break;
            }
            case 12:
                Record(TEXT("gamepad-page"));
                Shot(TEXT("gamepad-page"));
                break;
            case 13:
                // The controller's aim rows stand on the Gamepad page (recorded above); its inverts follow the Controls
                // tab's, which is shown here for the prompts' picture.
                S->Options->ShowGroup(2);
                break;
            case 14:
                Record(TEXT("aim-page"));
                Shot(TEXT("aim-page"));
                break;
            case 15:
                Edit();
                Set(TEXT("pending_not_live"),
                    EIOptions::Get("pad_rumble") == 70 && EIOptions::Get("direct_pad_x") == 50);
                Tap(EKeys::Gamepad_Special_Right);
                break;
            case 16:
                Set(TEXT("cancel_prompt"), Mode->MenuBox.IsValid() && Mode->MenuBox->IsUp());
                Tap(EKeys::Gamepad_FaceButton_Right);
                break;
            case 17:
            {
                // B (Escape) puts only the question away (AUD-3f89202); the cross then drops the edits and closes.
                Set(TEXT("esc_keeps"), !Mode->MenuBox->IsUp() && S->Options->IsUp() && S->Options->Changed());
                S->Options->Cancel();
                Mode->MenuBox->Answer(false);
                TArray<uint8> Options, Bindings;
                FFileHelper::LoadFileToArray(Options, *EIOptions::Path());
                FFileHelper::LoadFileToArray(Bindings, *UEIGamepadSubsystem::BindingsPath());
                Set(TEXT("cancel_bytes"), Options == S->BeforeOptions && Bindings == S->BeforeBindings);
                Set(TEXT("cancel_closed"), !S->Options->IsUp());
                Mode->OpenOptions();
                S->Options = Mode->OptionsPanel;
                break;
            }
            case 18:
                Edit();
                // Keep hover help from hiding bindings in the acceptance frame: after the rows are set, so wherever
                // editing them left the pointer, the buttons page is drawn with nothing over it. This is ordinary
                // Slate pointer input, before the normal pad capture press below restores controller ownership.
                if(auto View=W->GetGameViewport()->GetGameViewportWidget())
                {
                    auto& App=FSlateApplication::Get();const FGeometry G=View->GetCachedGeometry();
                    const FVector2D Old=App.GetCursorPos(),Blank=G.LocalToAbsolute(FVector2D(20,G.GetLocalSize().Y-20));
                    App.SetCursorPos(Blank);
                    App.ProcessMouseMoveEvent(FPointerEvent(0,Blank,Old,TSet<FKey>(),EKeys::Invalid,0,FModifierKeysState()),true);
                }
                S->Options->ShowGroup(ei::options::PadButtonsGroup);
                S->Options->Sel = 0;
                // CL-528 diagnostics: who holds the keys, and whether row 0 can take a binding.
                Set(TEXT("capture_focus_options"), FSlateApplication::IsInitialized() && FSlateApplication::Get().GetKeyboardFocusedWidget() == StaticCastSharedPtr<SWidget>(S->Options));
                Set(TEXT("capture_row_keys"), S->Options->Rows.Contains(0) && S->Options->Rows[0].Kind == ei::options::RowKind::Keys && S->Options->Rows[0].bApplied);
                Tap(EKeys::Gamepad_FaceButton_Bottom);
                Set(TEXT("capture_waiting"), S->Options->bWaiting);
                break;
            case 19:
                Tap(EKeys::Gamepad_FaceButton_Right);
                Set(TEXT("pending_swap"), EIGamepadProbe::Binding(S->Options->PadKeys,"B","interact") &&
                                              EIGamepadProbe::Binding(S->Options->PadKeys,"A","cancel") &&
                                              EIGamepadProbe::Binding(P->State.bindings,"A","interact"));
                break;
            case 20:
                Record(TEXT("buttons-page"));
                Shot(TEXT("buttons-page"));
                break;
            case 21:
                Tap(EKeys::Gamepad_FaceButton_Top);
                break;
            case 22:
            {
                bool Good = EIGamepadProbe::Binding(P->State.bindings,"B","interact");
                Good &= EIGamepadProbe::Stored();
                Set(TEXT("accepted_values"), Good && !S->Options->IsUp());
                Record(TEXT("accepted"));
                Shot(TEXT("accepted"));
                break;
            }
            case 23:
                Tap(EKeys::Gamepad_RightThumbstick);
                break;
            case 24:
                Record(TEXT("pointer-start"));
                Axis(EKeys::Gamepad_RightX, .6f);
                break;
            case 25:
                Axis(EKeys::Gamepad_RightX, 0);
                Record(TEXT("pointer-move"));
                Shot(TEXT("pointer-move"));
                break;
            case 26:
            {
                EIOptions::Set("pad_enabled", 0);
                Axis(EKeys::Gamepad_LeftX, 1);
                Tap(EKeys::Gamepad_FaceButton_Top);
                Record(TEXT("disabled"));
                EIOptions::Set("pad_enabled", 1);
                break;
            }
            case 27:
                Tap(EKeys::Gamepad_FaceButton_Right);
                Tap(EKeys::LeftControl);
                Record(TEXT("keyboard-cancel"));
                break;
            case 28:
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_LeftX, IE_Axis, .05f, 1,
                                                                 FInputDeviceId::CreateFromInternalId(8)));
                Record(TEXT("other-rest"));
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_DPad_Up, IE_Pressed, 1, 1,
                                                                 FInputDeviceId::CreateFromInternalId(8)));
                Record(TEXT("other-owner"));
                PC->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Gamepad_DPad_Up, IE_Released, 0, 1,
                                                                 FInputDeviceId::CreateFromInternalId(8)));
                break;
            case 29:
            {
                auto& App=FSlateApplication::Get();const bool WasActive=App.IsActive();const auto Cached=App.GetActiveTopLevelWindow();
                Axis(EKeys::Gamepad_RightX,.8f);Axis(EKeys::Gamepad_LeftTriggerAxis,.8f);
                App.OnApplicationActivationChanged(false);
                ON_SCOPE_EXIT{App.OnApplicationActivationChanged(WasActive);};
                Set(TEXT("inactive_app_cached_window"),WasActive && Cached.IsValid() && !App.IsActive() && App.GetActiveTopLevelWindow()==Cached);
                // No release/new input is supplied: the ordinary runtime tick
                // must cancel held axes/actions despite its cached SWindow.
                P->Tick(.016f);
                Set(TEXT("inactive_app_cancelled"),!P->Driving() && P->State.movement().length()==0 && P->State.held.empty());
                Record(TEXT("inactive-app"));
                break;
            }
            default:
                Finish(TEXT(""));
                return false;
            }
            ++S->Step;
            S->At = Now + 1;
            return true;
        }));
}

void UEIGamepadSubsystem::WheelShotsSmoke()
{
    static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPadWheelShots"));
    if (!bOn || !Wheel.IsValid() || (WheelShotNext < 0.0 && !Field()))  // the field only to begin: an open wheel is no field route
        return;
    auto* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
    if (!PC || !PC->DirectLeader())
        return;
    bWheelShotsDrive = true;  // drawn as a pad user sees it (a wheel paints only while the pad drives)
    bSimulated = true;  // no controller or focus needed: the run injects the presses itself
    State.ignoreMouseUntil = FPlatformTime::Seconds() + 0.5;  // the desktop's own mouse does not take the run over
    State.config.wheelPause = false;  // a paused world would hold this sequence and the run's end
    const double Now = FPlatformTime::Seconds();
    if (WheelShotNext < 0.0) { WheelShotNext = Now + 6.0; return; }
    if (Now < WheelShotNext) return;
    WheelShotNext = Now + 1.5;
    FString Log;
    FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Log);
    const FString Base = FPaths::GetBaseFilename(Log, false);
    const auto Shot = [&](const TCHAR* Name)
    {
        if (Wheel->Selected < 0) Wheel->Selected = Wheel->Items.Num() > 0 ? 0 : -1;  // a preselection stays
        WheelShotLog += FString::Printf(TEXT("%s:'%s'[%d] "), Name, *Wheel->Title, Wheel->Items.Num());
        if (!Base.IsEmpty()) FScreenshotRequest::RequestScreenshot(Base + TEXT("-wheel-") + Name + TEXT(".png"), true, false);
    };
    switch (WheelShotStep++)
    {
    case 0: OpenWheel("actions"); break;
    case 1: Shot(TEXT("spells")); break;
    case 2: OpenWheel("items"); break;
    case 3: Shot(TEXT("actions")); break;
    case 4: OpenWheel("items"); break;
    case 5: Shot(TEXT("belt")); break;
    case 6: OpenWheel("items"); break;
    case 7: Shot(TEXT("weapons")); break;
    case 8: CloseWheel(false); OpenWheel("system"); break;
    case 9: Shot(TEXT("game")); break;
    case 10: CloseWheel(false); OpenWheel("gait"); break;
    case 11: Shot(TEXT("gait")); break;
    case 12: CloseWheel(false); OpenWheel("context"); break;
    case 13: Shot(TEXT("ring")); break;
    case 14: CloseWheel(false); break;
    case 15: WheelShotLog += TEXT("field "); if (!Base.IsEmpty()) FScreenshotRequest::RequestScreenshot(Base + TEXT("-wheel-field.png"), true, false); break;
    // A pad panel over the field: the death notice takes the pad (its buttons as snap targets, B hides it).
    case 16:
        if (auto* Play = GetWorld()->GetAuthGameMode<AEIPlayGameMode>())
        {
            Play->bHoldDeathNotice = true;
            Play->ShowDeathNotice(PC->DirectLeader());
        }
        break;
    case 17: break;
    case 18: case 19: case 20:
    {
        IEIPadPanel* Top = IEIPadPanel::Top();
        TArray<FBox2D> Targets;
        if (Top) Top->PadTargets(Targets);
        if (WheelShotStep - 1 < 20)
            Dispatch({WheelShotStep - 1 == 19 ? "left" : "right", ei::pad::Phase::Down, ei::pad::Route::Ui, RouteToken});
        else
            Dispatch({"cancel", ei::pad::Phase::Down, ei::pad::Route::Ui, RouteToken});
        int32 Focus = -1;
        for (int32 I = 0; I < Targets.Num(); ++I)
            if (bPanelFocus && FVector2D::Distance(Targets[I].GetCenter(), PanelFocus) < 2.0) Focus = I;
        WheelShotLog += FString::Printf(TEXT("panel:%d/%d "), Focus, Targets.Num());
        if (WheelShotStep - 1 == 18 && !Base.IsEmpty()) FScreenshotRequest::RequestScreenshot(Base + TEXT("-wheel-panel.png"), true, false);
        break;
    }
    // The Esc signpost as a pad panel: its boards as targets, the D-pad between them.
    case 22:
        if (auto* Play = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Play->OpenEscMenu();
        break;
    case 23: case 24:
    {
        IEIPadPanel* Top = IEIPadPanel::Top();
        TArray<FBox2D> Targets;
        if (Top) Top->PadTargets(Targets);
        Dispatch({WheelShotStep - 1 == 23 ? "down" : "right", ei::pad::Phase::Down, ei::pad::Route::Ui, RouteToken});
        int32 Focus = -1;
        for (int32 I = 0; I < Targets.Num(); ++I)
            if (bPanelFocus && FVector2D::Distance(Targets[I].GetCenter(), PanelFocus) < 2.0) Focus = I;
        WheelShotLog += FString::Printf(TEXT("signpost:%d/%d "), Focus, Targets.Num());
        if (WheelShotStep - 1 == 24 && !Base.IsEmpty()) FScreenshotRequest::RequestScreenshot(Base + TEXT("-wheel-signpost.png"), true, false);
        break;
    }
    case 25:
        if (auto* Play = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Play->CloseEscMenu();
        break;
    // L3 held: the world labels over what lies near the party (the marker loses its cursor and name).
    case 26:
        bWorldLabelsSmoke = true;
        bWorldInfo = true;
        break;
    case 27:
        if (const AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD()))
            WheelShotLog += TEXT("labels:") + FString::Join(Hud->WorldLabelTexts, TEXT("|")) + TEXT(" ");
        if (!Base.IsEmpty()) FScreenshotRequest::RequestScreenshot(Base + TEXT("-wheel-labels.png"), true, false);
        break;
    case 28:
        bWorldInfo = false;
        bWorldLabelsSmoke = false;
        UE_LOG(LogTemp, Display, TEXT("PadWheelShots: %s"), *WheelShotLog);
        break;
    case 21:
        WheelShotLog += FString::Printf(TEXT("panel_after_b:%d "), IEIPadPanel::Top() ? 1 : 0);
        if (auto* Play = GetWorld()->GetAuthGameMode<AEIPlayGameMode>()) Play->bHoldDeathNotice = false;
        UE_LOG(LogTemp, Display, TEXT("PadWheelShots: %s"), *WheelShotLog);
        break;
    default: break;
    }
}
