#include "EIArenaGameMode.h"
#include "EIArenaState.h"
#include "EIArenaScreen.h"
#include "EIUnit.h"
#include "EIMapActor.h"
#include "EIFormats_arena.h"
#include "EIFormats_arena_camera.h"
#include "EIFormats_controls.h"
#include "EIOptions.h"
#include "Misc/App.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "InputCoreTypes.h"

AEIArenaController::AEIArenaController(){bShowMouseCursor=true;bEnableClickEvents=false;PrimaryActorTick.bTickEvenWhenPaused=true;}
void AEIArenaController::SetupInputComponent(){
    Super::SetupInputComponent();
    InputComponent->BindKey(EKeys::LeftMouseButton,IE_Pressed,this,&AEIArenaController::Click);
    InputComponent->BindKey(EKeys::RightMouseButton,IE_Pressed,this,&AEIArenaController::RightPressed).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::RightMouseButton,IE_Released,this,&AEIArenaController::RightReleased).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::Home,IE_Pressed,this,&AEIArenaController::ResetCamera).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::Escape,IE_Pressed,this,&AEIArenaController::Cancel).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::SpaceBar,IE_Pressed,this,&AEIArenaController::Pause).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::MouseScrollUp,IE_Pressed,this,&AEIArenaController::ZoomIn).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::MouseScrollDown,IE_Pressed,this,&AEIArenaController::ZoomOut).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::MiddleMouseButton,IE_Pressed,this,&AEIArenaController::OrbitPressed).bExecuteWhenPaused=true;
    InputComponent->BindKey(EKeys::MiddleMouseButton,IE_Released,this,&AEIArenaController::OrbitReleased).bExecuteWhenPaused=true;
}
void AEIArenaController::ResetCamera(){if(auto M=AEIArenaGameMode::Get(this);M&&M->State()){auto S=M->State();S->CameraYaw=-30;S->CameraPitch=0;S->CameraZoom=float(ei::arena::CameraZoomDefault);S->CameraPan=FVector2D::ZeroVector;}}
void AEIArenaController::PlayerTick(float Delta){Super::PlayerTick(Delta);
    // _process: WASD pans, Q/E turn (ArenaPveField.advance_camera, eased and scaled by the camera options, CL-578);
    // wall time, so double speed does not double the camera.
    if(auto M=AEIArenaGameMode::Get(this);M&&M->State()&&M->State()->Screen&&M->State()->Screen->AllowsCameraInput()&&!M->State()->bOverview){
        const float Real=FMath::Min(.1f,float(FApp::GetDeltaTime()));const float Turn=float(IsInputKeyDown(EKeys::E))-float(IsInputKeyDown(EKeys::Q));
        const FVector2D Move(float(IsInputKeyDown(EKeys::D))-float(IsInputKeyDown(EKeys::A)),float(IsInputKeyDown(EKeys::S))-float(IsInputKeyDown(EKeys::W)));
        const float Yaw=FMath::DegreesToRadians(M->State()->CameraYaw);const FVector2D Right(FMath::Cos(Yaw),FMath::Sin(Yaw)),Back(FMath::Sin(Yaw),-FMath::Cos(Yaw));
        const auto Step=M->State()->CameraKeys.advance(Real,Turn,Move.X,Move.Y,Right.X,Right.Y,Back.X,Back.Y,M->State()->CameraZoom,
            ei::controls::speedFactor(EIOptions::Get("cam_pan_speed")),ei::controls::speedFactor(EIOptions::Get("cam_rotate_speed")),EIOptions::Get("camera_reverse_x")!=0);
        if(Step.yaw!=0)M->CameraInput(0,float(Step.yaw)*57.2958f,0);
        if(Step.panX!=0||Step.panY!=0){auto& Pan=M->State()->CameraPan;Pan+=FVector2D(Step.panX,Step.panY);Pan.X=FMath::Clamp(Pan.X,-16.,16.);Pan.Y=FMath::Clamp(Pan.Y,-16.,16.);}
    }
    else if(auto Stopped=AEIArenaGameMode::Get(this);Stopped&&Stopped->State())Stopped->State()->CameraKeys.stop();  // _clear_camera_input
    // The right button turns the view only once its gesture is a drag (the middle one at once).
    bool bRightTurns=false;
    if(RightButton.held){float X=0,Y=0;if(GetMousePosition(X,Y)){bRightTurns=RightButton.move(X-RightAt.X,Y-RightAt.Y);RightAt=FVector2D(X,Y);}else bRightTurns=RightButton.dragged;}
    if ((bOrbit || bRightTurns) && PlayerInput)
    {
        auto* M = AEIArenaGameMode::Get(this);
        if (M && M->State() && M->State()->Screen && M->State()->Screen->AllowsCameraInput() && !M->State()->bOverview)
        {
            const auto Orbit = ei::arena::mouseOrbitDegrees(PlayerInput->GetRawKeyValue(EKeys::MouseX),
                PlayerInput->GetRawKeyValue(EKeys::MouseY), ei::controls::speedFactor(EIOptions::Get("cam_rotate_speed")),
                EIOptions::Get("camera_reverse_x") != 0, EIOptions::Get("camera_reverse_y") != 0);
            if (Orbit[0] != 0 || Orbit[1] != 0) M->CameraInput(0, Orbit[0], Orbit[1]);
        }
    }
}
void AEIArenaController::Click(){ClickField();auto M=AEIArenaGameMode::Get(this);UE_LOG(LogTemp,Display,TEXT("EIArenaClick: %s, selected %d"),*LastClick,M&&M->State()?M->State()->Selected:-1);}
void AEIArenaController::ClickField(){auto M=AEIArenaGameMode::Get(this);LastClick=TEXT("refused");if(!M||!M->State()||!M->State()->Screen||!M->State()->Screen->AllowsWorldInput())return;float X=0,Y=0;if(GetMousePosition(X,Y))if(auto U=M->PickArenaUnit(X,Y)){LastClick=TEXT("unit ")+U->GetName();M->WorldClick(U->FeetLocation(),U);return;}FHitResult Hit;if(GetHitResultUnderCursor(ECC_Visibility,true,Hit)){LastClick=TEXT("hit ")+GetNameSafe(Hit.GetActor());M->WorldClick(Hit.ImpactPoint,Cast<AEIUnit>(Hit.GetActor()));return;}FVector Start,Direction;if(!DeprojectMousePositionToWorld(Start,Direction)||FMath::Abs(Direction.Z)<SMALL_NUMBER)return;const float T=-Start.Z/Direction.Z;LastClick=TEXT("ground");if(T>0)M->WorldClick(Start+Direction*T,nullptr);}
void AEIArenaController::Cancel(){if(auto M=AEIArenaGameMode::Get(this);M&&M->State()&&M->State()->Screen)M->State()->Screen->CancelPressed();}
// AUD-0252355: the press only starts the gesture; a release that never dragged 3 px clears the selection (before: the
// press cleared it, also when the player only turned the board).
void AEIArenaController::RightPressed(){RightButton.press();float X=0,Y=0;if(GetMousePosition(X,Y))RightAt=FVector2D(X,Y);}
void AEIArenaController::RightReleased(){if(!RightButton.release())return;auto M=AEIArenaGameMode::Get(this);auto S=M?M->State():nullptr;if(!S)return;if(S->Screen)S->Screen->ClearSelectionUi();if(S->PickedItem||S->Selected){S->PickedItem=0;S->Selected=0;S->SelectedPlayer=S->Watched;M->RefreshScreen();}}
void AEIArenaController::Pause(){if(auto M=AEIArenaGameMode::Get(this))if(M->State()&&!M->State()->bLanding&&M->Run()&&M->Run()->stage=="fight"&&!M->State()->bMenu)M->Action(TEXT("pause"));}
void AEIArenaController::ZoomIn(){if(auto M=AEIArenaGameMode::Get(this);M&&M->State()&&M->State()->Screen&&M->State()->Screen->AllowsCameraInput())M->CameraInput(-300,0,0);}
void AEIArenaController::ZoomOut(){if(auto M=AEIArenaGameMode::Get(this);M&&M->State()&&M->State()->Screen&&M->State()->Screen->AllowsCameraInput())M->CameraInput(300,0,0);}
void AEIArenaController::OrbitPressed(){bOrbit=true;}
void AEIArenaController::OrbitReleased(){bOrbit=false;}
