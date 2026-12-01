#include "EICameraShake.h"
#include "EICameraPawn.h"
#include "EIGamepadSubsystem.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"

bool UEICameraShakeModifier::ShakeAt(const UObject* WorldContext, float X, float Y, float P2, float Amp, float Decay)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	if (!Cam)
	{
		return false;
	}
	UEICameraShakeModifier* Shake = Cast<UEICameraShakeModifier>(Cam->FindCameraModifierByClass(UEICameraShakeModifier::StaticClass()));
	if (!Shake)
	{
		Shake = Cast<UEICameraShakeModifier>(Cam->AddNewCameraModifier(UEICameraShakeModifier::StaticClass()));
	}
	if (!Shake)
	{
		return false;
	}
	// The rig's position: the point the camera looks at (the pawn), else the eye.
	const FVector Focus = PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : Cam->GetCameraLocation();
	const float Distance = float(FVector2D(Focus.X / 100.0 - X, -Focus.Y / 100.0 - Y).Size());
	if (!Shake->AddShake(Distance, P2, Amp, Decay))
	{
		return false;
	}
	if(auto* Pad=UEIGamepadSubsystem::Get(WorldContext)){const float Strength=Shake->Shakes.back().amp;Pad->Rumble(FMath::Clamp(Strength,.1f,1.f),FMath::Clamp(Strength*.7f,0.f,1.f),.3f);}
	++Shake->Started;
	return true;
}

bool UEICameraShakeModifier::AddShake(float Distance, float P2, float Amp, float Decay)
{
	return ei::gfx::addShake(Shakes, Distance, P2, Amp, Decay);
}

bool UEICameraShakeModifier::ShakesView(const APawn* View)
{
	const auto* Camera = Cast<AEICameraPawn>(View);
	return !Camera || !Camera->HasDirectSubject();
}

float UEICameraShakeModifier::Advance(const APawn* View, float DeltaTime)
{
	if (Shakes.empty() || !ShakesView(View))
	{
		return 0.0f;
	}
	const float Lift = ei::gfx::advanceShakes(Shakes, DeltaTime);
	PeakLift = FMath::Max(PeakLift, FMath::Abs(Lift));
	return Lift;
}

bool UEICameraShakeModifier::ModifyCamera(float DeltaTime, FMinimalViewInfo& InOutPOV)
{
	Super::ModifyCamera(DeltaTime, InOutPOV);
	const APlayerController* PC = CameraOwner ? CameraOwner->GetOwningPlayerController() : nullptr;
	InOutPOV.Location.Z += Advance(PC ? PC->GetPawn() : nullptr, DeltaTime) * 100.0f;
	return false;
}
