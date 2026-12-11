#include "EIWikiScene.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"

namespace
{
// The capture's view: unshaded scenery as Godot's flat preview light shows it, no fog, sky, shadows or post effects.
const TCHAR* const SceneFlagsOff[] = {
	TEXT("Fog"), TEXT("VolumetricFog"), TEXT("Atmosphere"), TEXT("Cloud"), TEXT("DynamicShadows"), TEXT("ContactShadows"),
	TEXT("CapsuleShadows"), TEXT("GlobalIllumination"), TEXT("LumenGlobalIllumination"), TEXT("LumenReflections"),
	TEXT("ReflectionEnvironment"), TEXT("ScreenSpaceReflections"), TEXT("AmbientOcclusion"), TEXT("ScreenSpaceAO"),
	TEXT("DistanceFieldAO"), TEXT("SkyLighting"), TEXT("LightShafts"), TEXT("MotionBlur"), TEXT("Bloom"),
	TEXT("EyeAdaptation"), TEXT("LocalExposure"), TEXT("Particles"), TEXT("Decals")};
}

bool FEIWikiScene::Open(UGameInstance& Game, const FString& Root, const ei::daylight::Zone& Record, FString& Error)
{
	Release();
	if (!GEngine || Record.mpr.empty())
	{
		Error = TEXT("no location scene");
		return false;
	}
	// EILmpWorlds' world, without a game mode: nothing in it begins play or ticks, and it is appended after the
	// player's, so first-world lookups and every map search of the player's world never see it.
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false)
		.ShouldSimulatePhysics(false).SetTransactional(false);
	World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!World)
	{
		Error = TEXT("world creation failed");
		return false;
	}
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.SetCurrentWorld(World);
	World->SetGameInstance(&Game);
	World->SetShouldTick(false);
	bool bBuilt = false;
	ON_SCOPE_EXIT { if (!bBuilt) Release(); };
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Map = World->SpawnActor<AEIMapActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (!Map)
	{
		Error = TEXT("no map actor");
		return false;
	}
	Map->bReferenceOnly = true;
	// load_map(mpr, mob) with spawn_units: the .mob's units stand as figures; no navigation, no collision.
	const FString Mob = UTF8_TO_TCHAR((Record.mob.empty() ? Record.mpr : Record.mob).c_str());
	if (!Map->LoadMap(Root, UTF8_TO_TCHAR(Record.mpr.c_str()), Mob, true, false, Error)) return false;
	// WikiScenePreview: the authored village centre (#restrict x y r), else the map's middle at 20 m; the camera
	// above it and to the south, (0, 1.6 r, 0.85 r) in Godot's space, which is (0, +0.85 r, 1.6 r) here.
	const FVector2D Size = Map->SizeEI();
	const float X = Record.hasRestrict ? Record.restrict[0] : float(Size.X * .5);
	const float Y = Record.hasRestrict ? Record.restrict[1] : float(Size.Y * .5);
	const double Radius = FMath::Clamp(double(Record.hasRestrict ? Record.restrict[2] : 20.0f), 10.0, 26.0) * 100.0;
	Centre = FVector(X * 100.0, -Y * 100.0, Map->HeightAtEI(X, Y) * 100.0);
	Eye = Centre + FVector(0.0, Radius * .85, Radius * 1.6);
	Target = NewObject<UTextureRenderTarget2D>(GetTransientPackage());
	Target->RenderTargetFormat = RTF_RGBA16f;
	// WikiScenePreview's background, #26332c.
	Target->ClearColor = FLinearColor(FColor(0x26, 0x33, 0x2c));
	Capture = NewObject<USceneCaptureComponent2D>(Map);
	Capture->bCaptureEveryFrame = false;
	Capture->bCaptureOnMovement = false;
	Capture->bAlwaysPersistRenderingState = false;
	Capture->bRenderInMainRenderer = false;
	// WikiScenePreview's light: a flat white ambient of 0.8 and one directional light of 0.7 at (-50, -30, 0) degrees,
	// no shadows. This world has no sky to give the ambient, so a light straight down stands for it; a lit surface
	// returns base colour x intensity / pi, so each intensity is Godot's energy x pi.
	const auto AddLight = [this](const FVector& Towards, float Energy)
	{
		UDirectionalLightComponent* Light = NewObject<UDirectionalLightComponent>(Map);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensity(Energy * PI);
		Light->SetLightColor(FLinearColor::White);
		Light->SetCastShadows(false);
		Light->bAffectsWorld = true;
		Light->SetupAttachment(Map->GetRootComponent());
		Light->RegisterComponent();
		Light->SetWorldRotation(Towards.Rotation());
	};
	AddLight(FVector(0, 0, -1), .8f);
	// Godot's -Z turned -30 degrees about up and pitched 50 down, (0.32, -0.77, -0.56) there, in this space's axes.
	AddLight(FVector(FMath::Sin(FMath::DegreesToRadians(30.0)) * FMath::Cos(FMath::DegreesToRadians(50.0)),
		-FMath::Cos(FMath::DegreesToRadians(30.0)) * FMath::Cos(FMath::DegreesToRadians(50.0)),
		-FMath::Sin(FMath::DegreesToRadians(50.0))), .7f);
	Capture->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	Capture->ShowFlags.SetPostProcessing(false);
	for (const TCHAR* Off : SceneFlagsOff)
		if (const int32 Index = FEngineShowFlags::FindIndexByName(Off); Index >= 0) Capture->ShowFlags.SetSingleFlag(uint32(Index), false);
	Capture->TextureTarget = Target;
	Capture->SetupAttachment(Map->GetRootComponent());
	Capture->RegisterComponent();
	Capture->SetWorldLocationAndRotation(Eye, (Centre - Eye).Rotation());
	Zone = UTF8_TO_TCHAR(Record.id.c_str());
	bBuilt = true;
	return true;
}

UTextureRenderTarget2D* FEIWikiScene::Draw(FIntPoint Pixels, float Zoom)
{
	if (!Map || !Capture || !Target) return nullptr;
	const int32 W = FMath::Max(8, Pixels.X), H = FMath::Max(8, Pixels.Y);
	if (Shown == FIntPoint(W, H) && ShownZoom == Zoom) return Target;
	if (Target->SizeX != W || Target->SizeY != H)
	{
		Target->InitAutoFormat(W, H);
		Target->UpdateResourceImmediate(true);
	}
	// Godot's fov is the vertical one (keep height); this capture's is the horizontal one.
	const double Vertical = FMath::DegreesToRadians(double(FieldOfView(Zoom)));
	Capture->FOVAngle = float(FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(Vertical * .5) * double(W) / double(H))));
	// The world never ticks: its components' render state is sent here, then the scene is drawn once.
	World->SendAllEndOfFrameUpdates();
	Capture->CaptureScene();
	++Captures;
	Shown = FIntPoint(W, H);
	ShownZoom = Zoom;
	return Target;
}

void FEIWikiScene::Release()
{
	Capture = nullptr;
	Target = nullptr;
	Shown = FIntPoint::ZeroValue;
	ShownZoom = -1.0f;
	Zone.Reset();
	if (Map && IsValid(Map)) Map->Destroy();
	Map = nullptr;
	if (World)
	{
		// The capture's commands reference the world's scene: they finish before it goes.
		FlushRenderingCommands();
		World->DestroyWorld(false);
		if (GEngine) GEngine->DestroyWorldContext(World);
		World->RemoveFromRoot();
		World = nullptr;
	}
}

void FEIWikiScene::AddReferencedObjects(FReferenceCollector& Collector)
{
	Collector.AddReferencedObject(World);
	Collector.AddReferencedObject(Map);
	Collector.AddReferencedObject(Capture);
	Collector.AddReferencedObject(Target);
}
