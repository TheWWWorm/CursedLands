#include "EILocalPlayer.h"

#include "EICoopFrontend.h"
#include "Engine/GameInstance.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "EIFormats_gfx.h"
#include "EIGraphicsSettings.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "SceneView.h"
#include "Dom/JsonObject.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "UnrealClient.h"

FString UEILocalPlayer::GetGameLoginOptions() const
{
	// UE sends these only on the login control channel. The travel address
	// itself goes to the browsing and level loading logs.
	const auto* Instance = GetGameInstance();
	const auto* Frontend = Instance ? Instance->GetSubsystem<UEICoopFrontend>() : nullptr;
	if (Frontend && Frontend->IsJoining() && !Frontend->InGame() && !Frontend->JoinPassword.IsEmpty())
		return TEXT("EIPassword=") + FGenericPlatformHttp::UrlEncode(Frontend->JoinPassword);
	return Super::GetGameLoginOptions();
}

float UEILocalPlayer::FarPlaneCm()
{
	static const bool bUnbounded = FParse::Param(FCommandLine::Get(), TEXT("EINoFarCull"));
	if (bUnbounded) return 0.0f;
	return (EIGraphicsSettings::On("gfx_far_view") ? ei::gfx::FarView : ei::gfx::FarClip) * 100.0f;
}

bool UEILocalPlayer::CalcSceneViewInitOptions(FSceneViewInitOptions& ViewInitOptions, FViewport* Viewport,
	FViewElementDrawer* ViewDrawer, int32 StereoViewIndex)
{
	if (!Super::CalcSceneViewInitOptions(ViewInitOptions, Viewport, ViewDrawer, StereoViewIndex)) return false;
	// The arena's orthographic view keeps its own far plane (EIArenaGameMode).
	const float Far = FarPlaneCm();
	if (Far > 0.0f && ViewInitOptions.IsPerspectiveProjection()) ViewInitOptions.OverrideFarClippingPlaneDistance = Far;
	return true;
}

void UEILocalPlayer::ViewFields(const FSceneView& View, FJsonObject& Out)
{
	const FVector Origin = View.ViewMatrices.GetViewOrigin(), Dir = View.GetViewDirection();
	Out.SetNumberField(TEXT("view_far_plane_cm"), View.SceneViewInitOptions.OverrideFarClippingPlaneDistance);
	Out.SetBoolField(TEXT("view_frustum_50m"), View.ViewFrustum.IntersectPoint(Origin + Dir * 5000.0));
	Out.SetBoolField(TEXT("view_frustum_150m"), View.ViewFrustum.IntersectPoint(Origin + Dir * 15000.0));
	Out.SetBoolField(TEXT("view_frustum_300m"), View.ViewFrustum.IntersectPoint(Origin + Dir * 30000.0));
}

void UEILocalPlayer::ViewFields(UWorld* World, FJsonObject& Out)
{
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	ULocalPlayer* Player = PC ? PC->GetLocalPlayer() : nullptr;
	if (!Player || !Player->ViewportClient || !Player->ViewportClient->Viewport) return;
	Out.SetBoolField(TEXT("view_local_player_ei"), Player->IsA<UEILocalPlayer>());
	FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Player->ViewportClient->Viewport, World->Scene,
		Player->ViewportClient->EngineShowFlags).SetRealtimeUpdate(true));
	FVector Location;
	FRotator Rotation;
	if (const FSceneView* View = Player->CalcSceneView(&Family, Location, Rotation, Player->ViewportClient->Viewport)) ViewFields(*View, Out);
}
