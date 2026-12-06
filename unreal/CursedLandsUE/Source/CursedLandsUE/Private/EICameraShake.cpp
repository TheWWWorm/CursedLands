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
	return ShakeFor(World ? World->GetFirstPlayerController() : nullptr, X, Y, P2, Amp, Decay);
}

bool UEICameraShakeModifier::ShakeFor(APlayerController* PC, float X, float Y, float P2, float Amp, float Decay)
{
	const UObject* WorldContext = PC;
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
	// The rig's position: the point the camera looks at. A view without a rig takes no shake.
	const AEICameraPawn* Rig = RigOf(PC);
	if (!Rig)
	{
		return false;
	}
	const FVector Focus = HeldView(PC) ? Cam->GetCameraLocation() : Rig->GetActorLocation();
	const float Distance = float(FVector2D(Focus.X / 100.0 - X, -Focus.Y / 100.0 - Y).Size());
	if (!Shake->AddShake(Distance, P2, Amp, Decay))
	{
		return false;
	}
	if(auto* Pad=UEIGamepadSubsystem::Get(WorldContext)){const float Strength=Shake->Shakes.back().amp;Pad->Rumble(FMath::Clamp(Strength,.1f,1.f),FMath::Clamp(Strength*.7f,0.f,1.f),.3f);}
	++Shake->Started;
	return true;
}

const AEICameraPawn* UEICameraShakeModifier::RigOf(const APlayerController* PC)
{
	if (!PC) return nullptr;
	if (const auto* Own = Cast<AEICameraPawn>(PC->GetPawn())) return Own;
	return Cast<AEICameraPawn>(PC->GetViewTarget());
}

bool UEICameraShakeModifier::HeldView(const APlayerController* PC)
{
	const AEICameraPawn* Rig = RigOf(PC);
	return Rig && PC->GetViewTarget() != Rig;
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
	// The seat's rig on either seat (a guest views its HUD camera without possessing it).
	const APawn* View = RigOf(PC);
	const float Lift = HeldView(PC) ? 0.0f : Advance(View, DeltaTime) * 100.0f;
	// The Modern rig looks at its pawn's point (the look-at); the Original keeps its pose's rotation.
	const FVector LookAt = View ? View->GetActorLocation() : FVector::ZeroVector;
	ApplyLift(InOutPOV, Lift, Cast<AEICameraPawn>(View) && AEICameraPawn::ModernStyle() ? &LookAt : nullptr);
	return false;
}

void UEICameraShakeModifier::ApplyLift(FMinimalViewInfo& View, float LiftCm, const FVector* LookAt)
{
	if (LiftCm == 0.0f) return;
	View.Location.Z += LiftCm;
	if (!LookAt) return;
	const FVector To = *LookAt - View.Location;
	if (To.SizeSquared() < 1.0) return;
	const float Roll = View.Rotation.Roll;
	View.Rotation = To.Rotation();
	View.Rotation.Roll = Roll;
}
