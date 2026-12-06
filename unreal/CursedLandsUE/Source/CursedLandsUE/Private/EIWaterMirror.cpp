#include "EIWaterMirror.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/PlanarReflectionComponent.h"
#include "ConvexVolume.h"
#include "EIFormats.h"
#include "EIFormats_water_mirror.h"
#include "EIGraphicsSettings.h"
#include "EIMapActor.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Kismet/GameplayStatics.h"
#include "SceneManagement.h"
#include "SceneView.h"
#include "UnrealClient.h"

AEIWaterMirror::AEIWaterMirror()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;  // the view moves in a paused world too
	Planar = CreateDefaultSubobject<UPlanarReflectionComponent>(TEXT("Planar"));
	RootComponent = Planar;
	// Mirror's calm reflection (mirror = 1): little ripple distortion, a sharp prefilter,
	// faded within 0.6 m of the plane so a nearby slope does not take the mirror.
	Planar->NormalDistortionStrength = 150.0f;
	Planar->PrefilterRoughness = 0.01f;
	Planar->ScreenPercentage = 50;
	Planar->DistanceFromPlaneFadeoutStart = 30.0f;
	Planar->DistanceFromPlaneFadeoutEnd = 60.0f;
	Planar->bShowPreviewPlane = false;
	Planar->SetVisibility(false);
}

bool AEIWaterMirror::RenderedViewProjection(APlayerController* PC, FViewport* Viewport, FMatrix& OutViewProj, FMatrix* OutProj)
{
	const ULocalPlayer* Player = PC ? PC->GetLocalPlayer() : nullptr;
	FSceneViewProjectionData Data;
	if (!Player || !Viewport || !Player->GetProjectionData(Viewport, Data)) return false;
	OutViewProj = Data.ComputeViewProjectionMatrix();
	if (OutProj) *OutProj = Data.ProjectionMatrix;
	return true;
}

void AEIWaterMirror::Place(UPlanarReflectionComponent* Planar, const FVector& EyeCm, float PlaneM, const FVector2D& MapSizeM)
{
	const float Scale = ei::watermirror::reachScale(float(MapSizeM.X), float(MapSizeM.Y));
	Planar->SetWorldLocationAndRotation(FVector(EyeCm.X, EyeCm.Y, double(PlaneM) * 100.0), FRotator::ZeroRotator);
	// Only x and y: z would stretch the plane-distance fade's bounds, not its rate.
	if (!Planar->GetComponentScale().Equals(FVector(Scale, Scale, 1.0))) Planar->SetWorldScale3D(FVector(Scale, Scale, 1.0));
}

void AEIWaterMirror::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	AEIMapActor* M = Map.Get();
	const ei::Terrain* Terrain = M ? M->TerrainData() : nullptr;
	if (!M || !Terrain || Terrain->water.empty() || M->bArenaCoordinates)
	{
		Planar->SetVisibility(false);
		bMirrorShown = false;
		return;
	}
	// Ray traced draws only while Lumen's front layer runs (EIGraphicsSettings sets it).
	static IConsoleVariable* FrontLayer = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.TranslucencyReflections.FrontLayer.Enable"));
	const ei::watermirror::Style S = ei::watermirror::style(EIGraphicsSettings::Value("gfx_water_reflections"), EIGraphicsSettings::On("gfx_water"),
		FrontLayer && FrontLayer->GetInt() != 0);
	Style = int32(S);
	M->SetWaterScreenSpaceReflections(ei::watermirror::screenSpace(S));
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!ei::watermirror::planar(S) || !PC || !PC->PlayerCameraManager)
	{
		Planar->SetVisibility(false);
		M->SetWaterMirrorStrength(false);
		bMirrorShown = false;
		Plane = ei::watermirror::None;
		// AUD-4315231: back on Mirror it scans on its first frame (the countdown was kept, and the mirror stayed
		// hidden until it ran out).
		Poll = 0.0f;
		bRescan = true;
		return;
	}
	const FMinimalViewInfo View = PC->PlayerCameraManager->GetCameraCacheView();
	const FVector Eye = View.Location / 100.0;
	const float EyeX = float(Eye.X), EyeY = float(-Eye.Y), EyeZ = float(Eye.Z);
	if ((Poll -= DeltaSeconds) <= 0.0f)
	{
		Poll = ei::watermirror::Poll;
		FMatrix ViewM, Proj, ViewProj;
		const ULocalPlayer* Player = PC->GetLocalPlayer();
		FViewport* Viewport = Player && Player->ViewportClient ? Player->ViewportClient->Viewport : nullptr;
		// The camera record alone (no viewport yet) keeps the scan going as before.
		if (!RenderedViewProjection(PC, Viewport, ViewProj)) UGameplayStatics::GetViewProjectionMatrix(View, ViewM, Proj, ViewProj);
		// AUD-a510004 (water_reflection.gd's cache key): the same view over the same water selects the same plane,
		// so a still camera keeps it; a move, a level change (LevelsChanged) or a return to Mirror scans again.
		const bool bSameView = !bRescan && ViewProj.Equals(LastViewProj, 1e-9);
		LastViewProj = ViewProj;
		bRescan = false;
		if (bSameView)
		{
			++KeptScans;
		}
		else
		{
			FConvexVolume Frustum;
			GetViewFrustumBounds(Frustum, ViewProj, false);
			// Unreal (cm, y south) to EI (m, y north): n.(100x, -100y, 100z) - W.
			std::vector<ei::watermirror::Plane> Planes;
			for (const FPlane& P : Frustum.Planes) Planes.push_back({float(P.X), float(-P.Y), float(P.Z), float(-P.W / 100.0)});
			ei::watermirror::Grid G;
			G.width = Terrain->sectorsX * ei::Terrain::SECTOR;
			G.height = Terrain->sectorsY * ei::Terrain::SECTOR;
			G.water = &Terrain->water;
			G.liquidGround = Terrain->liquidGround.empty() ? nullptr : &Terrain->liquidGround;
			G.ground = [Terrain](float X, float Y) { return Terrain->heightAt(X, Y); };
			Plane = ei::watermirror::selectPlane(G, EyeX, EyeY, EyeZ, Planes, Plane);
			++Scans;
		}
	}
	bMirrorShown = ei::watermirror::mirrorActive(Plane, EyeZ);
	if (bMirrorShown) Place(Planar, View.Location, Plane, M->SizeEI());
	Planar->SetVisibility(bMirrorShown);
	// CL-489: the mirror at halfway to Godot's strength. -EIWaterMirrorPhysical: the physical Fresnel alone, as
	// before 2026-11-29 (a same-build control).
	static const bool bPhysical = FParse::Param(FCommandLine::Get(), TEXT("EIWaterMirrorPhysical"));
	M->SetWaterMirrorStrength(bMirrorShown && !bPhysical);
}
