#include "EIViewTangents.h"

#include "EIFormats_ambient.h"

#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "UnrealClient.h"

namespace EIViewTangents
{
void For(const FMinimalViewInfo& View, EAspectRatioAxisConstraint Axis, FIntPoint Size, double& TanX, double& TanY)
{
	FMinimalViewInfo Info = View;
	FSceneViewProjectionData Projection;
	const FIntRect Rect(0, 0, FMath::Max(Size.X, 1), FMath::Max(Size.Y, 1));
	Projection.SetViewRectangle(Rect);
	FMinimalViewInfo::CalculateProjectionMatrixGivenViewRectangle(Info, Axis, Rect, Projection);
	const FMatrix& P = Projection.ProjectionMatrix;
	TanX = P.M[0][0] != 0.0 ? 1.0 / P.M[0][0] : 1.0;
	TanY = P.M[1][1] != 0.0 ? 1.0 / P.M[1][1] : 1.0;
}

void ForPlayer(const APlayerController* PC, const FMinimalViewInfo& View, double& TanX, double& TanY)
{
	const ULocalPlayer* Local = PC ? PC->GetLocalPlayer() : nullptr;
	const UGameViewportClient* Client = Local ? Local->ViewportClient.Get() : nullptr;
	const FViewport* Viewport = Client ? Client->Viewport : nullptr;
	const FIntPoint Size = Viewport ? Viewport->GetSizeXY() : FIntPoint(0, 0);
	if (Local && Size.X > 0 && Size.Y > 0)
	{
		For(View, Local->AspectRatioAxisConstraint, Size, TanX, TanY);
		return;
	}
	TanX = FMath::Tan(FMath::DegreesToRadians(double(FMath::Clamp(View.FOV, 1.0f, 170.0f)) * 0.5));
	TanY = TanX / FMath::Max(double(View.AspectRatio), 0.1);
}
bool NearView(const FMinimalViewInfo& View, double TanX, double TanY, const FVector& CentreCm, double RadiusCm, double HalfHeightCm)
{
	const FVector Local = View.Rotation.UnrotateVector(CentreCm - View.Location) / 100.0;
	const double Reach = FMath::Sqrt(FMath::Square(RadiusCm / 100.0) + FMath::Square(HalfHeightCm / 100.0 + 1.0));
	return ei::ambient::inView(float(Local.X), float(Local.Y), float(Local.Z), float(TanX), float(TanY), float(Reach));
}
}  // namespace EIViewTangents
