#include "EIDaylightSubsystem.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "EIRenderLighting.h"
#include "EIDlss.h"
#include "EIGraphicsSettings.h"
#include "EIGraphicsOptionsSmoke.h"
#include "EIPTPresetSmoke.h"
#include "EIFormats_graphics_options.h"
#include "EIOptions.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SkyLightComponent.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "EIMapActor.h"
#include "Engine/PostProcessVolume.h"
#include "EIScriptSubsystem.h"
#include "EISkyDome.h"
#include "EIUnrealConvert.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/ExponentialHeightFog.h"
#include "EIFormats_gfx.h"
#include "Misc/CommandLine.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIWindSubsystem.h"
#include "EIRainSnow.h"
#include "EISandStorm.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EISkyGround.h"

namespace
{
// The file's values as a light multiplier (not gamma-converted, as the original).
FLinearColor Scale(const ei::daylight::Rgb& C)
{
	return FLinearColor(FMath::Max(C.r, 0.0f), FMath::Max(C.g, 0.0f), FMath::Max(C.b, 0.0f));
}

// The sun's light colour (ei::gfx::sunLight). -EISunMultiplier: the file's values
// as a multiplier over the sky light, as before (for development comparisons).
FLinearColor SunLightColour(const ei::daylight::Rgb& Sun, const ei::daylight::Rgb& Ambient)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("EISunMultiplier")))
	{
		return Scale(Sun);
	}
	const std::array<float, 3> L = ei::gfx::sunLight({Sun.r, Sun.g, Sun.b}, {Ambient.r, Ambient.g, Ambient.b});
	return FLinearColor(L[0], L[1], L[2]);
}

// A displayed colour (the fog's), converted from sRGB.
FLinearColor Linear(const ei::daylight::Rgb& C)
{
	return FLinearColor::FromSRGBColor(FColor(uint8(FMath::RoundToInt(FMath::Clamp(C.r, 0.0f, 1.0f) * 255.0f)),
		uint8(FMath::RoundToInt(FMath::Clamp(C.g, 0.0f, 1.0f) * 255.0f)), uint8(FMath::RoundToInt(FMath::Clamp(C.b, 0.0f, 1.0f) * 255.0f))));
}

// A sun turn moves every shadow; small steps would invalidate the cached
// virtual shadow map pages every frame (15 degrees an hour is 0.3 a second).
constexpr float SunStepDegrees = 0.25f;
}  // namespace

UEIDaylightSubsystem* UEIDaylightSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIDaylightSubsystem>() : nullptr;
}

bool UEIDaylightSubsystem::Start(const FString& MapName)
{
    SceneOverride.Reset();return StartImpl(MapName);
}
bool UEIDaylightSubsystem::StartScene(const FString& MapName,const FEIDaylightScene& Scene)
{
    SceneOverride=Scene;return StartImpl(MapName);
}
void UEIDaylightSubsystem::SetSceneFogRange(float StartM,float EndM)
{
    if(!SceneOverride.IsSet()||(FMath::IsNearlyEqual(SceneOverride->FogStartM,StartM)&&FMath::IsNearlyEqual(SceneOverride->FogEndM,EndM)))return;
    SceneOverride->FogStartM=StartM;SceneOverride->FogEndM=EndM;if(bStarted)Apply(CurrentHour());
}
bool UEIDaylightSubsystem::StartReplica(const FString& Id, const FString& MapName, const FVector2D& MapSize)
{
	if (MapSize.X <= 0.0 || MapSize.Y <= 0.0) return bStarted && bReplicaPresentation;
	if (bStarted)
	{
		if (!bReplicaPresentation || Id == ZoneId) return bReplicaPresentation;
		// An LMP guest's party went to another zone of this world (AUD-039769e): that zone's record, lights and sky.
		if (AEISkyDome* D = SkyDome.Get()) D->Destroy();
		SkyDome.Reset();
		if (SunFill) SunFill->DestroyComponent();
		SunFill = nullptr;
		bStarted = false;
	}
	ZoneId = Id;
	BorderSize = MapSize;
	Start(MapName);
	bReplicaPresentation = bStarted;
	return bReplicaPresentation;
}

void UEIDaylightSubsystem::SyncReplicaHour(float HostHour)
{
	if (bReplicaPresentation && FMath::IsFinite(HostHour) && !FMath::IsNearlyEqual(ShownHour, HostHour))
	{
		Apply(HostHour);
	}
}

bool UEIDaylightSubsystem::StartImpl(const FString& MapName)
{
	UWorld* World = GetWorld();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!World || !Data || !Data->IsOpen())
	{
		return false;
	}
	ei::GameData& Game = Data->Game();
	const ei::Bytes MapTxt = Game.texts ? Game.texts->read("map.txt") : ei::Bytes();
	const std::string MapText = ei::text::toUtf8(MapTxt, Game.codePage);
	Zone = ZoneId.IsEmpty() ? ei::daylight::zoneOfMap(MapText, TCHAR_TO_UTF8(*MapName)) : ei::daylight::zoneById(MapText, TCHAR_TO_UTF8(*ZoneId));
	if (!Zone.found)
	{
		Zone = ei::daylight::zoneOfMap(MapText, TCHAR_TO_UTF8(*MapName));
	}
	bCave = Zone.sky == "cave";
	const std::string Path = ei::daylight::lightsFile(Zone.allod, bCave);
	LightsPath = UTF8_TO_TCHAR(Path.c_str());
	const ei::Bytes Ini = Game.readFile(Path);
	bLightsFound = !Ini.empty();
	if (!bLightsFound)
	{
		// AUD-9554195: reported, and the zone keeps the level's own lights (Apply).
		UE_LOG(LogTemp, Warning, TEXT("EIDaylight: the zone's lights file %s is missing; the level's own lights stay"), *LightsPath);
	}
	Lights = ei::daylight::parseLights(std::string(Ini.begin(), Ini.end()));
	NoonAmbient = Lights.sample("ambient", bCave ? 0.0f : 12.0f);
	// The day sky is decoded once for its horizon row and the dome (load audit LDP: it was decoded twice).
	ei::Image SkyImage;
	if (!bCave)
	{
		SkyImage = Game.loadImage("sky00");
		SkyRow = ei::gfx::skyHorizon(SkyImage);
	}
	for (TActorIterator<ADirectionalLight> It(World); It && !Sun.IsValid(); ++It)
	{
		Sun = *It;
	}
	for (TActorIterator<ASkyLight> It(World); It && !Sky.IsValid(); ++It)
	{
		Sky = *It;
	}
	for (TActorIterator<AExponentialHeightFog> It(World); It && !Fog.IsValid(); ++It)
	{
		Fog = *It;
	}
	BaseSunIntensity = Sun.IsValid() ? Sun->GetLightComponent()->Intensity : EIFullLight();
	// The remake's sun shadow halves the light: a shadowed and an unshadowed
	// share of the same sun (-EISunShadowAmount=<0..1> for development).
	ShadowShare = ei::gfx::SunShadowAmount;
	FParse::Value(FCommandLine::Get(), TEXT("EISunShadowAmount="), ShadowShare);
	ShadowShare = FMath::Clamp(ShadowShare, 0.0f, 1.0f);
	if (ADirectionalLight* S = Sun.Get(); S && ShadowShare < 1.0f)
	{
		const UDirectionalLightComponent* Main = Cast<UDirectionalLightComponent>(S->GetLightComponent());
		SunFill = NewObject<UDirectionalLightComponent>(S, TEXT("EISunFill"));
		SunFill->SetMobility(EComponentMobility::Movable);
		SunFill->SetupAttachment(S->GetRootComponent());
		SunFill->SetCastShadows(false);
		SunFill->SetSpecularScale(Main ? Main->SpecularScale : 0.0f);
		SunFill->SetAtmosphereSunLight(false);
		// The sun proper stays the forward-shading, translucency and fog light.
		SunFill->SetForwardShadingPriority(0);
		SunFill->RegisterComponent();
	}
	SkyMode = TEXT("dome");
	FParse::Value(FCommandLine::Get(), TEXT("EISky="), SkyMode);
	SkyMode = !SceneOverride.IsSet() && SkyMode.ToLower() == TEXT("atmosphere") ? TEXT("atmosphere") : TEXT("dome");
	if (SkyMode == TEXT("dome"))
	{
		// The dome is the sky: no atmosphere behind it (it would also tint the fog).
		for (TActorIterator<ASkyAtmosphere> It(World); It; ++It)
		{
			It->Destroy();
		}
		float Brightness = 1.0f;
		FParse::Value(FCommandLine::Get(), TEXT("EISkyBrightness="), Brightness);
		if (bCave) SkyImage = Game.loadImage("sky01");
		const ei::Image& Image = SkyImage;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (AEISkyDome* D = World->SpawnActor<AEISkyDome>(FVector::ZeroVector, FRotator::ZeroRotator, Params))
		{
			DomeTexture = EIUnreal::MakeTexture(Image, true, false);
			// A displayed colour c is the radiance c x full light / pi under
			// the fixed exposure (a Lambert face at full light shows albedo).
			D->Setup(DomeTexture, bCave, Brightness * EIFullLight() / UE_PI);
            D->SetFlatBackground(SceneOverride.IsSet());
			SkyDome = D;
		}
		// The sky light captures the dome as scenery beyond its sky distance
		// (the dome is 10 km out): the real-time capture, which draws only the
		// atmosphere, clouds and sky-material meshes, left it black. Recaptured
		// when the dome's colours change (Apply).
		if (ASkyLight* K = Sky.Get())
		{
			USkyLightComponent* L = K->GetLightComponent();
			L->SourceType = SLS_CapturedScene;
			L->SetRealTimeCapture(false);
		}
		// The fog stops short of the dome (the remake: fog_sky_affect 0); the
		// largest map is 512 m across.
		if (AExponentialHeightFog* F = Fog.Get())
		{
			F->GetComponent()->SetFogCutoffDistance(2000.0f * 100.0f);
		}
	}
	// gfx_volumetric: the engine's volumetric fog as the remake's mist (lit by
	// the sun and the torches; its density follows the hour in Apply).
	if (AExponentialHeightFog* F = Fog.Get())
	{
		UExponentialHeightFogComponent* C = F->GetComponent();
		C->SetVolumetricFog(EIGraphicsSettings::On("gfx_volumetric"));
		C->SetVolumetricFogScatteringDistribution(ei::gfx::MistAnisotropy);
		C->SetVolumetricFogAlbedo(FLinearColor(ei::gfx::MistAlbedo[0], ei::gfx::MistAlbedo[1], ei::gfx::MistAlbedo[2]).ToFColor(true));
		C->SetVolumetricFogDistance(ei::gfx::MistLength * 100.0f);
	}
	if (ASkyLight* K = Sky.Get())
	{
		K->GetLightComponent()->SetVolumetricScatteringIntensity(ei::gfx::MistAmbientInject);
	}
	// BORDER_FOG and the lower sky (ei::gfx::borderFog, lowerSkyFog): a
	// post-process pass in the hour's fog colour (Apply).
	if (!BorderMaterial)
	{
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/EI/M_EIBorderFog.M_EIBorderFog")))
		{
			for (TActorIterator<APostProcessVolume> It(World); It; ++It)
			{
                if(It->Tags.Contains(TEXT("EIGraphicsQuality")))continue;
				BorderMaterial = UMaterialInstanceDynamic::Create(Base, this);
				It->Settings.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, BorderMaterial));
				break;
			}
		}
	}
	bStarted = true;
	// The Lumen tier follows the zone: a cave takes one less, and the next open zone has it back.
	EIGraphicsSettings::ApplyRenderer(World);
    RefreshGraphics();
	ShownHour = -1.0f;
	bHourShown = false;
	Apply(CurrentHour());
	return bLightsFound;
}

void UEIDaylightSubsystem::RefreshGraphics()
{
 if(!bStarted || !GetWorld() || GetWorld()->bIsTearingDown)return;
 UWorld* World=GetWorld();
 const int32 DesiredCloudMode=EIGraphicsSettings::CloudMode(World,!bCave && !SceneOverride.IsSet());
 if(DesiredCloudMode<2){if(auto* ExistingCloud=Clouds.Get())ExistingCloud->Destroy();Clouds.Reset();CloudMaterial=nullptr;}
 RefreshCloudSheet(DesiredCloudMode);
    if (DesiredCloudMode>=2 && !Clouds.IsValid())
	{
		FActorSpawnParameters CloudParams;
		CloudParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		if (AVolumetricCloud* C = World->SpawnActor<AVolumetricCloud>(FVector::ZeroVector, FRotator::ZeroRotator, CloudParams))
		{
			UVolumetricCloudComponent* V = C->FindComponentByClass<UVolumetricCloudComponent>();
			UMaterialInterface* Stock = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/EI/MI_EICloud.MI_EICloud"), nullptr, LOAD_NoWarn);
			if (!Stock)
			{
				// Existing editor checkouts can still use the engine asset before regenerating Content.
				Stock = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineSky/VolumetricClouds/m_SimpleVolumetricCloud_Inst.m_SimpleVolumetricCloud_Inst"));
			}
			if (V && Stock)
			{
				V->SetLayerBottomAltitude(ei::gfx::CloudBase / 1000.0f);
				V->SetLayerHeight((ei::gfx::CloudTop - ei::gfx::CloudBase) / 1000.0f);
				CloudMaterial = UMaterialInstanceDynamic::Create(Stock, this);
				V->SetMaterial(CloudMaterial);
				// The remake's ambient is the zone's [ambient] colour, not the
				// sky above: the dimly sunlit cloud deck in the real-time sky
				// capture took nearly all of the sky light (black shadows at
				// noon). Storms darken through the storm weight instead.
				V->SetVisibleInRealTimeSkyCaptures(false);
				Clouds = C;
				bClouds = true;
			}
		}
		if (ADirectionalLight* S = Sun.Get())
		{
			if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(S->GetLightComponent()))
			{
				L->bCastCloudShadows = !FParse::Param(FCommandLine::Get(), TEXT("EINoCloudShadows")) && EIGraphicsSettings::On("gfx_cloud_shadows");
				L->MarkRenderStateDirty();
			}
		}
	}

 if(auto* ExistingCloud=Clouds.Get())if(auto* Component=ExistingCloud->FindComponentByClass<UVolumetricCloudComponent>()){
  if(GraphicsCloudMode!=DesiredCloudMode){
   const auto Samples=ei::graphics_options::cloudSamples(DesiredCloudMode);
   Component->SetViewSampleCountScale(Samples.view);
   Component->SetReflectionViewSampleCountScale(Samples.reflection);
   Component->SetShadowViewSampleCountScale(Samples.shadow);
   Component->SetShadowReflectionViewSampleCountScale(Samples.shadowReflection);
  }
 }
 bClouds=Clouds.IsValid();GraphicsCloudMode=bClouds || DesiredCloudMode==1?DesiredCloudMode:0;
 // A live change of the fog and cloud-shadow rows (the spawn above sets them only once).
 if(auto* FogActor=Fog.Get())if(auto* FogComponent=FogActor->GetComponent()){const bool WantFog=EIGraphicsSettings::On("gfx_volumetric");if(FogComponent->bEnableVolumetricFog!=WantFog)FogComponent->SetVolumetricFog(WantFog);}
 if(auto* SunActor=Sun.Get())if(auto* SunLight=Cast<UDirectionalLightComponent>(SunActor->GetLightComponent())){const bool WantShadow=!FParse::Param(FCommandLine::Get(),TEXT("EINoCloudShadows")) && EIGraphicsSettings::On("gfx_cloud_shadows");if(SunLight->bCastCloudShadows!=WantShadow){SunLight->bCastCloudShadows=WantShadow;SunLight->MarkRenderStateDirty();}}
 // A disabled layer leaves all existing scene/camera AO settings untouched.
 // Only our explicit Off/RT-GI suppression contributes zero-intensity overrides.
 const bool SuppressAO=!EIGraphicsSettings::AllowAmbientOcclusion(World);
 if(SuppressAO && !GraphicsAOVolume.IsValid()){
  FActorSpawnParameters Parameters;Parameters.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
  if(auto* Volume=World->SpawnActor<APostProcessVolume>(Parameters)){
   Volume->Tags.Add(TEXT("EIGraphicsQuality"));Volume->bUnbound=true;Volume->Priority=990.0f;GraphicsAOVolume=Volume;
  }
 }
 if(auto* Volume=GraphicsAOVolume.Get()){
  Volume->bEnabled=SuppressAO;
  Volume->Settings.bOverride_AmbientOcclusionIntensity=SuppressAO;
  Volume->Settings.bOverride_LumenAmbientOcclusionIntensity=SuppressAO;
  Volume->Settings.AmbientOcclusionIntensity=0.0f;
  Volume->Settings.LumenAmbientOcclusionIntensity=0.0f;
 }
}

// CL-708: a local light must sample the height channel along its own ray. Give each
// shadow caster a separate instance so moving a torch never changes the sun or its peers.
void UEIDaylightSubsystem::UpdateLandShadow(UPointLightComponent& Light, bool bSampled)
{
	UMaterialInstanceDynamic* M = Cast<UMaterialInstanceDynamic>(Light.LightFunctionMaterial);
	const bool bWanted = bSampled && LandSunField && CloudSheetShadow && Light.CastShadows;
	if (Light.LightFunctionMaterial && (!M || M->GetOuter() != &Light || !M->Parent || M->Parent->GetFName() != FName(TEXT("M_EICloudSheetShadow")))) return;
	if (!bWanted)
	{
		if (M) Light.SetLightFunctionMaterial(nullptr);
		return;
	}
	if (!M)
	{
		FLinearColor Default;
		// Pre-CL-708 cooked content only understands sun rays.
		if (!CloudSheetShadow->GetVectorParameterValue(FName(TEXT("LocalLamp")), Default)) return;
		M = UMaterialInstanceDynamic::Create(CloudSheetShadow->Parent, &Light);
		if (!M) return;
	}
	UTexture* Previous = nullptr;
	M->GetTextureParameterValue(FName(TEXT("LandSun")), Previous);
	if (Previous != LandSunField.Get()) M->SetTextureParameterValue(TEXT("LandSun"), LandSunField);
	FLinearColor Size;
	if (!M->GetVectorParameterValue(FName(TEXT("LandSunSize")), Size) || Size != LandSunFieldSize)
		M->SetVectorParameterValue(TEXT("LandSunSize"), LandSunFieldSize);
	const FVector P = Light.GetComponentLocation();
	const FLinearColor Position(float(P.X), float(P.Y), float(P.Z), 1.f);
	FLinearColor Last;
	if (!M->GetVectorParameterValue(FName(TEXT("LocalLamp")), Last) || Last != Position)
		M->SetVectorParameterValue(TEXT("LocalLamp"), Position);
	if (!Light.LightFunctionMaterial) Light.SetLightFunctionMaterial(M);
}

void UEIDaylightSubsystem::RefreshCloudSheet(int32 Mode)
{
	const bool bWant = Mode == 1;
	if (bWant && !CloudSheetNoise)
	{
		// clouds.gd's ei_cloud_noise: tiling fractal noise, its height in the alpha.
		ei::Image Image = ei::gfx::noiseNormalMap(256, ei::gfx::noiseCells(256, 0.02f), 5, 1.0f, 0x636c6f75);
		ei::mmp::generateMips(Image);
		CloudSheetNoise = EIUnreal::MakeTexture(Image, false, false);
	}
	AEISkyDome* Dome = SkyDome.Get();
	if (Dome && bWant != bCloudSheet)
	{
		Dome->SetCloudSheet(bWant ? CloudSheetNoise.Get() : nullptr, FVector4f(1.0f, 0.0f, ei::clouds::Height, bWant ? 1.0f : 0.0f), FVector4f(0.0f, 0.0f, 0.0f, 0.0f));
	}
	bCloudSheet = bWant;
	// The sheet's ground shadow: the sun's light function samples the same two layers.
	ADirectionalLight* SunActor = Sun.Get();
	UDirectionalLightComponent* Light = SunActor ? Cast<UDirectionalLightComponent>(SunActor->GetLightComponent()) : nullptr;
	const bool bShadow = bWant && Light && EIGraphicsSettings::On("gfx_cloud_shadows") && !FParse::Param(FCommandLine::Get(), TEXT("EINoCloudShadows"));
	const bool bLandSun = LandSunField != nullptr && Light;
	if ((bShadow || bLandSun) && !CloudSheetShadow)
	{
		if (UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/EI/M_EICloudSheetShadow.M_EICloudSheetShadow"), nullptr, LOAD_NoWarn | LOAD_Quiet))
		{
			CloudSheetShadow = UMaterialInstanceDynamic::Create(Base, this);
			if (CloudSheetNoise)
			{
				CloudSheetShadow->SetTextureParameterValue(TEXT("SheetNoise"), CloudSheetNoise);
			}
		}
	}
	// The sheet's noise also reaches a material the land's sun shadow made before the moving layer was chosen
	// (AUD-ecd4155: it was bound only at creation, so the cloud pattern never showed there).
	if (CloudSheetShadow && CloudSheetNoise)
	{
		CloudSheetShadow->SetTextureParameterValue(TEXT("SheetNoise"), CloudSheetNoise);
	}
	if (CloudSheetShadow && !bLandSunBound)
	{
		bLandSunBound = true;
		if (LandSunField)
		{
			CloudSheetShadow->SetTextureParameterValue(TEXT("LandSun"), LandSunField);
		}
		CloudSheetShadow->SetVectorParameterValue(TEXT("LandSunSize"), LandSunFieldSize);
	}
	// clouds.gd: the sheet's shadow only with Cloud shadows; the land's own sun shadow keeps the material.
	if (CloudSheetShadow && !bShadow)
	{
		CloudSheetShadow->SetScalarParameterValue(TEXT("SheetShadow"), 0.0f);
	}
	UMaterialInterface* Wanted = bShadow || bLandSun ? CloudSheetShadow.Get() : nullptr;
	if (Light && Light->LightFunctionMaterial != Wanted)
	{
		Light->SetLightFunctionMaterial(Wanted);
	}
}

void UEIDaylightSubsystem::TickCloudSheet(float DeltaTime)
{
	if (!bCloudSheet)
	{
		return;
	}
	float Rain = 0.0f, Snow = 0.0f;
	if (const AEIRainSnow* W = AEIRainSnow::Find(this))
	{
		Rain = W->Precipitation(1);
		Snow = W->Precipitation(2);
	}
	const UEIWindSubsystem* Wind = UEIWindSubsystem::Get(this);
	const float Force = Wind && Wind->IsRunning() ? Wind->Force : 0.4f;
	const FVector2D Dir = Wind && Wind->IsRunning() ? FVector2D(Wind->Frame.dirX, Wind->Frame.dirY) : FVector2D(1.0, 0.0);
	CloudSheet.advance(DeltaTime, float(Dir.X), float(Dir.Y), Force, Rain, Snow, CurrentHour(), Zone.allod);
	CloudSheetSteps += DeltaTime > 0.0f ? 1 : 0;
	const FVector4f State(CloudSheet.threshold, CloudSheet.shadow, ei::clouds::Height, 1.0f);
	const FVector4f Phases(CloudSheet.phaseX, CloudSheet.phaseZ, CloudSheet.detailX, CloudSheet.detailZ);
	if (AEISkyDome* Dome = SkyDome.Get())
	{
		Dome->SetCloudSheet(nullptr, State, Phases);
	}
	if (CloudSheetShadow)
	{
		const ei::Vec3 ToSun = ei::daylight::sunDirection(CurrentHour(), bCave);
		// The sun casts cloud shadows only with the row (RefreshGraphics keeps bCastCloudShadows on it).
		const ADirectionalLight* SunActor = Sun.Get();
		const UDirectionalLightComponent* Light = SunActor ? Cast<UDirectionalLightComponent>(SunActor->GetLightComponent()) : nullptr;
		CloudSheetShadow->SetScalarParameterValue(TEXT("SheetShadow"), Light && Light->bCastCloudShadows ? State.Y : 0.0f);
		CloudSheetShadow->SetScalarParameterValue(TEXT("SheetThreshold"), State.X);
		CloudSheetShadow->SetScalarParameterValue(TEXT("PhaseX"), Phases.X);
		CloudSheetShadow->SetScalarParameterValue(TEXT("PhaseZ"), Phases.Y);
		CloudSheetShadow->SetScalarParameterValue(TEXT("DetailX"), Phases.Z);
		CloudSheetShadow->SetScalarParameterValue(TEXT("DetailZ"), Phases.W);
		CloudSheetShadow->SetVectorParameterValue(TEXT("ToSun"), FLinearColor(-ToSun.x, ToSun.y, -ToSun.z));
	}
}

float UEIDaylightSubsystem::CurrentHour() const
{
	const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	return Script ? Script->WorldHour : 12.0f;
}

void UEIDaylightSubsystem::SetSceneFogColour(const std::array<float, 3>& Colour)
{
	if (AExponentialHeightFog* F = Fog.Get())
		F->GetComponent()->SetFogInscatteringColor(Linear({Colour[0], Colour[1], Colour[2]}) * (EIFullLight() / UE_PI));
	if (BorderMaterial)
		BorderMaterial->SetVectorParameterValue(TEXT("FogColour"), FLinearColor(Colour[0], Colour[1], Colour[2], EIFullLight() / UE_PI));
}

FColor UEIDaylightSubsystem::SceneFogColour() const
{
	if (const auto* F = Fog.Get())
	{
		auto Colour = F->GetComponent()->FogInscatteringLuminance * (UE_PI / EIFullLight());
		Colour.A = 1.f;
		return Colour.ToFColorSRGB();
	}
	return FColor::Transparent;
}

void UEIDaylightSubsystem::SetBackgroundColor(float R, float G, float B)
{
	// ScriptArgs::Colour and SceneRenderer::SetFogColour use byte channels.
	if (!bStarted || !FMath::IsFinite(R) || !FMath::IsFinite(G) || !FMath::IsFinite(B)) return;
	const auto Channel = [](float C) { return FMath::RoundToFloat(FMath::Clamp(C, 0.f, 255.f)) / 255.f; };
	SetSceneFogColour({Channel(R), Channel(G), Channel(B)});
	LastScriptFog = SceneFogColour();
	bScriptFog = true;
}

void UEIDaylightSubsystem::Tick(float DeltaTime)
{
	if (!bStarted)
	{
		return;
	}
	// WorldClient::UpdateLighting restores the scene fog on the next draw,
	// even under a fixed clock. Leave the zone palette and storm intact.
	if (bScriptFog)
	{
		SetSceneFogColour(FogColor);
		if (AppliedSand > 0.f) ApplySandHaze(AppliedSand);
		bScriptFog = false;
	}
    RefreshGraphics();
	// GitHub #293 (Q-95): figure_lighting's coefficient on the units' and map objects' sun and character light
	// (MPC_EIArena ObjectsLightingCoeff, read by the figure materials' raster light), at once when the row changes.
	static TWeakObjectPtr<UMaterialParameterCollection> FigureCollection;
	if (!FigureCollection.IsValid())
		FigureCollection = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/EI/MPC_EIArena.MPC_EIArena"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	// A collection without the parameter (assets older than the row) keeps its compiled-in look and logs nothing.
	if (UMaterialParameterCollection* Figures = FigureCollection.Get(); Figures && Figures->GetScalarParameterByName(TEXT("ObjectsLightingCoeff")))
	{
		const float Coeff = ei::graphics_options::objectsLightingCoeff(EIOptions::Get("figure_lighting"));
		if (UKismetMaterialLibrary::GetScalarParameterValue(GetWorld(), Figures, TEXT("ObjectsLightingCoeff")) != Coeff)
			UKismetMaterialLibrary::SetScalarParameterValue(GetWorld(), Figures, TEXT("ObjectsLightingCoeff"), Coeff);
	}
	// The saved lighting mode arrives after Start (AEIPlayGameMode::StartPlay) and can change in
	// play. Under a fixed hour the clock below would never apply the sampled light.
	if ((EIRenderLighting::EffectiveMode() > 0) != bAppliedSampled || TunedSkyLeaking(-1.0f) != AppliedSkyTuning
		|| (bAppliedSampled && EIDlss::RayReconstructionEnabled()) != bAppliedReconstruction)
	{
		Apply(bReplicaPresentation ? ShownHour : CurrentHour());
	}
	// The weather changes the sampled palette (AUD-ac192ee), also under a fixed clock.
	if (bAppliedSampled && !bCave && !SceneOverride.IsSet() && FMath::Abs(StormNow() - AppliedStorm) >= 0.01f)
	{
		Apply(bReplicaPresentation ? ShownHour : CurrentHour());
	}
	// CL-547: the sand storm's haze follows its fade on the fog alone (no new palette, no sky capture).
	{
		const AEISandStorm* Sand = AEISandStorm::Find(this);
		const float Shown = Sand && !bCave && !SceneOverride.IsSet() ? Sand->ShownStrength() : 0.0f;
		if (FMath::Abs(Shown - AppliedSand) >= 0.01f || (Shown == 0.0f && AppliedSand > 0.0f)) ApplySandHaze(Shown);
	}
	// Far view changes the fog at once (Gfx.apply_env), also under a fixed clock, where no new hour applies it
	// (AUD-78eb969). The fog's end is the row's alone: 100 m or 260 m.
	if (!SceneOverride.IsSet() && FogEndM > 0.0f)
	{
		const float Hour = bReplicaPresentation ? ShownHour : CurrentHour();
		const ei::gfx::FogRange Range = ei::gfx::fogRange(ei::daylight::fogStart(Hour, bCave), EIGraphicsSettings::On("gfx_far_view"), bCave);
		if (!FMath::IsNearlyEqual(Range.end, FogEndM, 0.01f)) Apply(Hour);
	}
    EIGraphicsOptionsSmoke::Start(this);
    EIPTPresetSmoke::Start(this);
	if (CloudMaterial)
	{
		// The weather's precipitation (0..1, terrain.gd's
		// WeatherWind.precipitation) thickens the cover into storm clouds.
		float Rain = 0.0f, Snow = 0.0f;
		if (const AEIRainSnow* W = AEIRainSnow::Find(this))
		{
			Rain = W->Precipitation(1);
			Snow = W->Precipitation(2);
		}
		const float Storm = ei::gfx::cloudStorm(Rain, Snow);
		CloudCoverage = ei::gfx::cloudCoverage(Zone.allod, Rain, Snow);
		// The stock material's coverage bias: its default -0.2 for the fair 0.62.
		CloudMaterial->SetScalarParameterValue(TEXT("Cloud_GlobalCoverage"), -0.2f + (CloudCoverage - 0.62f) * 2.0f);
		CloudMaterial->SetScalarParameterValue(TEXT("StormClouds"), ei::gfx::cloudStormWeight(Storm));
		if (ADirectionalLight* S = Sun.Get())
		{
			UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(S->GetLightComponent());
			const float Shade = ei::gfx::cloudShadowOnSurface(Storm);
			if (L && !FMath::IsNearlyEqual(L->CloudShadowOnSurfaceStrength, Shade, 0.01f))
			{
				L->CloudShadowOnSurfaceStrength = Shade;
				L->MarkRenderStateDirty();
			}
		}
		const UEIWindSubsystem* Wind = UEIWindSubsystem::Get(this);
		const float Force = Wind && Wind->IsRunning() ? Wind->Force : 0.4f;
		const FVector2D Dir = Wind && Wind->IsRunning() ? FVector2D(Wind->Frame.dirX, Wind->Frame.dirY) : FVector2D(1.0, 0.0);
		// Its wind controls: direction, then speed (stock 0.5 for the fair 12.4 m/s).
		CloudMaterial->SetVectorParameterValue(TEXT("Layout_WindControls"),
			FLinearColor(float(Dir.X), float(Dir.Y), 0.5f * ei::gfx::cloudSpeed(Force, Storm) / 12.4f, 0.333333f));
	}
	TickCloudSheet(DeltaTime);
	if (bReplicaPresentation) return; // host supplies the hour; local graphics still refresh
	const float Hour = CurrentHour();
	// At most once per logic tick of the clock (1/900 hour).
	if (!FMath::IsNearlyEqual(Hour, ShownHour, 1.0f / 900.0f - 1e-6f))
	{
		Apply(Hour);
	}
}

void UEIDaylightSubsystem::ApplySandHaze(float Strength)
{
	// CL-547: the hour's depth fog pulled in, thickened and tinted by the sand (ei::weather::sand::haze).
	AppliedSand = Strength;
	const ei::weather::sand::Haze H = ei::weather::sand::haze(FogStartM, FogDensity, FogColor, Strength);
	SandFogStartM = H.startM;
	SandFogDensity = H.density;
	SandFogColor = H.colour;
	if (AExponentialHeightFog* F = Fog.Get())
	{
		UExponentialHeightFogComponent* C = F->GetComponent();
		C->SetFogInscatteringColor(Linear({H.colour[0], H.colour[1], H.colour[2]}) * (EIFullLight() / UE_PI));
		C->SetStartDistance(H.startM * 100.0f);
		C->SetFogDensity(H.density);
	}
}

float UEIDaylightSubsystem::StormNow() const
{
	const AEIRainSnow* W = AEIRainSnow::Find(this);
	return W ? ei::gfx::cloudStorm(W->Precipitation(1), W->Precipitation(2)) : 0.0f;
}

static TAutoConsoleVariable<float> CVarEISkyLeaking(
	TEXT("ei.SkyLeaking"), -1.0f,
	TEXT("Share of the sky Lumen gives back on blocked rays under the raster light, 0..1. Below 0: the built-in value."), ECVF_Default);

float UEIDaylightSubsystem::TunedSkyLeaking(float Default)
{
	const float Tuned = CVarEISkyLeaking.GetValueOnGameThread();
	return Tuned >= 0.0f ? FMath::Min(Tuned, 1.0f) : Default;
}

void UEIDaylightSubsystem::Apply(float Hour)
{
	ShownHour = Hour;
	bHourShown = true;
	// Before the missing-lights return below: Tick asks for an Apply while this differs from ei.SkyLeaking, and a
	// zone that keeps its level's lights would be asked every frame.
	AppliedSkyTuning = TunedSkyLeaking(-1.0f);
	// AUD-9554195: game.gd _process returns before the authored colour update when the zone's lights file did not load
	// (EILights.load_for null); the level's own sun, sky and fog stay. Before, the empty table's white sun, ambient and
	// sky lit the zone.
	if (!bLightsFound && !SceneOverride.IsSet())
	{
		++SkippedApplies;
		return;
	}
	++Applies;
	bAppliedSampled = EIRenderLighting::EffectiveMode() > 0;
	bAppliedReconstruction = bAppliedSampled && EIDlss::RayReconstructionEnabled();
	// Caves: the hour-0 colours under a fixed light (gfx.gd update_original).
	const float ColourHour = bCave ? 0.0f : Hour;
	SunColor = SceneOverride.IsSet()?SceneOverride->Sun:Lights.sample("sunlight", ColourHour);
    AmbientColor = SceneOverride.IsSet()?SceneOverride->Ambient:Lights.sample("ambient", ColourHour);
    SkyColor = SceneOverride.IsSet()?SceneOverride->Background:Lights.sample("sky", ColourHour);
	if (AmbientColor.r == 0.0f && AmbientColor.g == 0.0f && AmbientColor.b == 0.0f)
	{
		AmbientColor = {SunColor.r * 0.8f, SunColor.g * 0.8f, SunColor.b * 0.8f};
	}
	// AUD-ac192ee: gfx.gd update_original under path tracing (game.gd's overcast): rain closes the sky, so the palette
	// the sampled light shares loses the storm's energy first; a missed ray would otherwise show a clear day in a storm.
	// -EINoStormDim: the clear-day palette through a storm, as before AUD-ac192ee (a same-build control for the look).
	static const bool bNoStormDim = FParse::Param(FCommandLine::Get(), TEXT("EINoStormDim"));
	AppliedStorm = bAppliedSampled && !bCave && !SceneOverride.IsSet() && !bNoStormDim ? StormNow() : 0.0f;
	AppliedDiffuseShare = 1.0f;
	if (AppliedStorm > 0.0f)
	{
		const ei::gfx::OvercastLight Dim = ei::gfx::overcast({AmbientColor.r, AmbientColor.g, AmbientColor.b}, {SunColor.r, SunColor.g, SunColor.b}, AppliedStorm, bCave);
		// The ambient's linear loss, on its brightest channel (overcast scales every channel alike).
		const float Was[3] = {AmbientColor.r, AmbientColor.g, AmbientColor.b};
		const int32 Channel = Was[0] >= Was[1] && Was[0] >= Was[2] ? 0 : Was[1] >= Was[2] ? 1 : 2;
		const auto Linear = [](float C) { return C <= 0.04045f ? C / 12.92f : FMath::Pow((C + 0.055f) / 1.055f, 2.4f); };
		const float Clear = Linear(Was[Channel]);
		if (Clear > 0.0f) AppliedDiffuseShare = FMath::Clamp(Linear(Dim.ambient[Channel]) / Clear, 0.0f, 1.0f);
		AmbientColor = {Dim.ambient[0], Dim.ambient[1], Dim.ambient[2]};
		SunColor = {Dim.sun[0], Dim.sun[1], Dim.sun[2]};
	}
	// Under sampled lighting the outdoor light is the remake's path tracer's (ei::gfx::pathSky).
	// Caves keep their ambient floor, which that tracer also keeps apart from sky transport.
	// Lumen's sum of lights never showed Godot's raster picture: a shadow took only the sun's share off the ambient, so
	// rock in shade stood at 92 where the remake has 45 and every shadow looked washed. A project without the
	// assets keeps the old sum. Path tracing has its own light (ei::gfx::pathSky).
	UMaterialParameterCollection* ArenaCollection = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/EI/MPC_EIArena.MPC_EIArena"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	static const bool bNoRasterLight = FParse::Param(FCommandLine::Get(), TEXT("EINoRasterLight"));
	// gfx.gd update_original's cave branch only picks colours and a fixed light: the same light_code. On the summed light a
	// snow cave stood 95 109 117 against 78 88 93.
	bRasterLit = SceneOverride.IsSet() || (ArenaCollection && !bNoRasterLight && EIRenderLighting::EffectiveMode() == 0);
	const bool bFiguresRaster = ei::gfx::figuresRasterLit(bRasterLit, SceneOverride.IsSet(), EIRenderLighting::EffectiveMode());
	FiguresRasterLit = bFiguresRaster;
	if (ArenaCollection)
	{
		UKismetMaterialLibrary::SetScalarParameterValue(GetWorld(), ArenaCollection, TEXT("ReconstructedFigureNormals"),
			bAppliedReconstruction && !bFiguresRaster ? 1.0f : 0.0f);
	}
	// The raster's ambient is flat: part of the sky Lumen occludes comes back (ei::gfx::LumenSkyLeaking). The arena's open
	// snow has little of it to give back and went 189 204 216 to 198 212 224 against 186 199 212.
	float SkyLeaking = bRasterLit && !SceneOverride.IsSet() ? ei::gfx::LumenSkyLeaking : 0.0f;
	if (bRasterLit && !SceneOverride.IsSet()) SkyLeaking = TunedSkyLeaking(SkyLeaking);
	FParse::Value(FCommandLine::Get(), TEXT("EISkyLeaking="), SkyLeaking);
	AppliedSkyLeaking = FMath::Clamp(SkyLeaking, 0.0f, 1.0f);
	for (TActorIterator<APostProcessVolume> It(GetWorld()); It; ++It)
	{
		if (It->Settings.bOverride_LumenSkylightLeaking)
		{
			It->Settings.LumenSkylightLeaking = FMath::Clamp(SkyLeaking, 0.0f, 1.0f);
		}
	}
	const ei::Vec3 RasterTravel = ei::daylight::sunDirection(Hour, bCave);
	RasterUp = SceneOverride.IsSet() ? SceneOverride->ToSun[2] : FMath::Max(-RasterTravel.z, 0.05f);
	RasterShadow = SceneOverride.IsSet() ? ei::gfx::ArenaShadow : 0.5f;
	const ei::gfx::ArenaLight ArenaLit = bRasterLit ? ei::gfx::arenaLight({SunColor.r, SunColor.g, SunColor.b}, {AmbientColor.r, AmbientColor.g, AmbientColor.b}, RasterUp, RasterShadow) : ei::gfx::ArenaLight{};
	// What lights the land from the sky; otherwise it is [ambient].
	const ei::daylight::Rgb SkyLit = bRasterLit ? ei::daylight::Rgb{ArenaLit.skyDisplay[0], ArenaLit.skyDisplay[1], ArenaLit.skyDisplay[2]} : AmbientColor;
	const bool bPathSky = !bCave && !SceneOverride.IsSet() && SkyDome.IsValid() && EIRenderLighting::EffectiveMode() > 0
		&& !FParse::Param(FCommandLine::Get(), TEXT("EISunMultiplier"));
	const ei::gfx::PathSky PathLight = ei::gfx::pathSky({SunColor.r, SunColor.g, SunColor.b}, {AmbientColor.r, AmbientColor.g, AmbientColor.b}, {SkyColor.r, SkyColor.g, SkyColor.b});
	if (ADirectionalLight* S = Sun.Get())
	{
		UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(S->GetLightComponent());
		const ei::Vec3 D = SceneOverride.IsSet() ? ei::Vec3{-SceneOverride->ToSun[0], -SceneOverride->ToSun[1], -SceneOverride->ToSun[2]}
			: ei::daylight::sunDirection(Hour, bCave);
		const FRotator Want = FVector(D.x, -D.y, D.z).Rotation();
		if (Applies == 1 || FMath::Abs(FRotator::NormalizeAxis(Want.Pitch - SunRotation.Pitch)) >= SunStepDegrees
			|| FMath::Abs(FRotator::NormalizeAxis(Want.Yaw - SunRotation.Yaw)) >= SunStepDegrees)
		{
			SunRotation = Want;
			S->SetActorRotation(Want);
			++SunTurns;
		}
		SunIntensity = BaseSunIntensity;
		const FLinearColor SunLight = bRasterLit ? FLinearColor(ArenaLit.sun[0], ArenaLit.sun[1], ArenaLit.sun[2])
			: bPathSky ? FLinearColor(PathLight.sun[0], PathLight.sun[1], PathLight.sun[2]) : SunLightColour(SunColor, AmbientColor);
		// The mode can change in play, so this is read at each apply. -EISunShadowAmount= still decides.
		static const bool bShareForced = FString(FCommandLine::Get()).Contains(TEXT("EISunShadowAmount="));
		// The arena's sky already is its shadow (ei::gfx::arenaLight), and it has no sun's disc on water.
		// A zone's Lumen world keeps a sliver of fill for the sun's disc on water.
		const float NowShare = SceneOverride.IsSet() ? 1.0f : bShareForced ? ShadowShare : bRasterLit ? 0.98f : SunFill && EIRenderLighting::EffectiveMode() > 0 ? ei::gfx::SampledSunShadowAmount : ShadowShare;
		if (L)
		{
			// The light stores a byte it decodes as sRGB, so the false form reads this colour as display values.
			// The raster light's and path tracing's are linear; decoded twice, an evening sun went purer (saturation 212 against 191).
			L->SetLightColor(SunLight, bRasterLit || bPathSky);
			// Grass stands on channel 1 under Lumen, away from map and hero lights (AEIGrass::Build).
			L->SetLightingChannels(true, bRasterLit, false);
			L->SetIntensity(SunIntensity * NowShare);
			// game.gd: the raster sun's shadow_blur 1.5 over its filter (the disc's width would draw it hard edged).
			if (bRasterLit)
			{
				L->SetLightSourceAngle(SceneOverride.IsSet() ? ei::gfx::ArenaSunSourceAngle : ei::gfx::RasterSunSourceAngle);
			}
			else if (bRasterAngle)
			{
				L->SetLightSourceAngle(FMath::RadiansToDegrees(2.0f * ei::gfx::RaySunHalfAngle));
			}
			bRasterAngle = bRasterLit;
			if (SceneOverride.IsSet())
			{
			}
			if (ArenaCollection)
			{
				// All 0 while another renderer's light is on: the materials leave figures alone.
				const FLinearColor ToSun = !bFiguresRaster ? FLinearColor::Transparent : SceneOverride.IsSet() ? FLinearColor(SceneOverride->ToSun[0], -SceneOverride->ToSun[1], SceneOverride->ToSun[2], RasterUp)
					: FLinearColor(-RasterTravel.x, RasterTravel.y, -RasterTravel.z, RasterUp);
				UKismetMaterialLibrary::SetVectorParameterValue(GetWorld(), ArenaCollection, TEXT("Fill"), bFiguresRaster ? FLinearColor(ArenaLit.fill[0], ArenaLit.fill[1], ArenaLit.fill[2]) * (EIFullLight() / UE_PI) : FLinearColor::Transparent);
				UKismetMaterialLibrary::SetVectorParameterValue(GetWorld(), ArenaCollection, TEXT("ToSun"), ToSun);
				UKismetMaterialLibrary::SetVectorParameterValue(GetWorld(), ArenaCollection, TEXT("SunLight"), bFiguresRaster ? FLinearColor(SunColor.r, SunColor.g, SunColor.b) : FLinearColor::Transparent);
				UKismetMaterialLibrary::SetVectorParameterValue(GetWorld(), ArenaCollection, TEXT("AmbientLight"), bFiguresRaster ? FLinearColor(AmbientColor.r, AmbientColor.g, AmbientColor.b, RasterShadow) : FLinearColor::Transparent);
			}
			// path_trace.hlsl sun_light: the tracer's bsdf has a specular lobe at every hit, and on
			// rough land that is what keeps its greens from going pure (F0 0.04 x sun in all channels).
			L->SetSpecularScale(bPathSky ? 1.0f : 0.0f);
		}
		if (SunFill)
		{
			// AUD-6208a87: the same encoding as the sun's own share. With false a linear raster or path-traced colour
			// was read back as display values (0.5 became 0.216), so the fill's tint and energy left the sun's.
			SunFill->SetLightColor(SunLight, bRasterLit || bPathSky);
			SunFill->SetLightingChannels(true, bRasterLit, false);
			SunFill->SetIntensity(SunIntensity * (1.0f - NowShare));
			// The sun or moon disc on the water (the remake's ray-traced
			// reflections of gfx_sky's disc): the unshadowed fill's specular,
			// from a source the disc's size carrying the disc's energy. The
			// shadowed share keeps no specular (the original light model).
			const bool bNight = ei::gfx::sunDay(SunColor.r, SunColor.g, SunColor.b) < 0.25f;
			const float FillLuminance = SunLight.GetLuminance() * (1.0f - NowShare) * SunIntensity / EIFullLight();
			Disc = ei::gfx::discLight({SkyColor.r, SkyColor.g, SkyColor.b}, {SunColor.r, SunColor.g, SunColor.b}, bNight, FillLuminance);
			if (bCave || FParse::Param(FCommandLine::Get(), TEXT("EINoDiscReflection")))
			{
				Disc.specularScale = 0.0f;
			}
			SunFill->SetSpecularScale(Disc.specularScale);
			SunFill->SetLightSourceAngle(Disc.sourceAngle);
		}
	}
	if (AEISkyDome* D = SkyDome.Get())
	{
		// sky.gd update: caves light the dome with black ambient and sunlight,
		// so it fades from black into the cave's sky colour.
		const ei::daylight::Rgb Black{0.0f, 0.0f, 0.0f};
		D->SetColours(SkyColor, bCave ? Black : SceneOverride.IsSet()?AmbientColor:Lights.sample("ambient", ColourHour), bCave ? Black : SunColor, ei::daylight::sunDirection(Hour, bCave));
		const FLinearColor NowAmbient = Linear(SkyLit), ThenAmbient = Linear(CapturedAmbient);
		ASkyLight* K = Sky.Get();
		const std::array<float, 3> GroundShare = EISkyGround::Share(PathLight);
		if (K && !K->GetLightComponent()->bRealTimeCapture && EISkyGround::Recapture(SkyCaptures, bCapturedPathSky != bPathSky,
			{ThenAmbient.R, ThenAmbient.G, ThenAmbient.B}, {NowAmbient.R, NowAmbient.G, NowAmbient.B}, bPathSky, CapturedGroundShare, GroundShare))
		{
			CapturedAmbient = SkyLit;
			bCapturedPathSky = bPathSky;
			CapturedGroundShare = GroundShare;
			// The capture sees [ambient] in every direction, the lower
			// hemisphere included: the remake lights each normal by the same
			// flat ambient (the dome stays visible as the sky).
			const FLinearColor Ambient = Linear(SkyLit) * (EIFullLight() / UE_PI) * ei::gfx::SkyCaptureHeadroom;
			D->SetCaptureColour(Ambient);
			// The tint below scales everything by fill, so the ground's share is relative to it.
			K->GetLightComponent()->SetLowerHemisphereColor(!bPathSky ? Ambient : Ambient * FLinearColor(
				PathLight.ground[0] / FMath::Max(PathLight.fill[0], 1e-4f), PathLight.ground[1] / FMath::Max(PathLight.fill[1], 1e-4f), PathLight.ground[2] / FMath::Max(PathLight.fill[2], 1e-4f)));
			K->GetLightComponent()->RecaptureSky();
			++SkyCaptures;
		}
	}
	if (ASkyLight* K = Sky.Get())
	{
		// [ambient] tints and scales the captured sky's light: relative to noon
		// for the atmosphere, relative to the last capture for the dome, whose
		// colours already carry [ambient] (Sky00 x [ambient]; dividing by noon
		// darkened the night twice).
		const ei::daylight::Rgb& Ref = SkyDome.IsValid() ? CapturedAmbient : NoonAmbient;
		auto Ratio = [](float A, float R) { return R > 0.0f ? FMath::Clamp(A / R, 0.0f, 2.0f) : 1.0f; };
		const FLinearColor Now = Linear(SkyLit), Then = Linear(Ref);
		const FLinearColor Tint(Ratio(Now.R, Then.R), Ratio(Now.G, Then.G), Ratio(Now.B, Then.B));
		SkyLightScale = Tint.GetLuminance();
		// [ambient] x the tint below is what the capture holds now.
		const FLinearColor Reflected = bPathSky ? FLinearColor(PathLight.fill[0], PathLight.fill[1], PathLight.fill[2]) : Linear(AmbientColor);
		WaterSkyReflection = (Linear(SkyColor) - Reflected) * (EIFullLight() / UE_PI);
		// The dome's capture carries headroom for a rising ambient; see skyTint.
		// The capture holds [ambient]; the path tracer's sky is a part of it (fill / ambient, under 1).
		const auto Fill = [&](int32 C, float A) { return bPathSky && A > 0.0f ? FMath::Min(PathLight.fill[C] / A, 1.0f) : 1.0f; };
		K->GetLightComponent()->SetLightColor(SkyDome.IsValid() ? FLinearColor(ei::gfx::skyTint(Now.R, Then.R) * Fill(0, Now.R), ei::gfx::skyTint(Now.G, Then.G) * Fill(1, Now.G), ei::gfx::skyTint(Now.B, Then.B) * Fill(2, Now.B)) : Tint);
	}
	// gfx_far_view: the fog from 1.4 x the original's start (its far plane at 260 m).
	const ei::gfx::FogRange Range = ei::gfx::fogRange(ei::daylight::fogStart(Hour, bCave), EIGraphicsSettings::On("gfx_far_view"), bCave);
	FogStartM = SceneOverride.IsSet()?SceneOverride->FogStartM:Range.start;
    FogEndM = SceneOverride.IsSet()?SceneOverride->FogEndM:Range.end;
	MistDensity = ei::gfx::mistDensity(SunColor.r, SunColor.g, SunColor.b, bCave);
	// The depth fog fades into the dome's horizon (caves: the plain [sky]).
	FogColor = {SkyColor.r, SkyColor.g, SkyColor.b};
	if (!bCave && !SceneOverride.IsSet())
	{
		FogColor = ei::gfx::horizonFog(FogColor, SkyRow, {AmbientColor.r, AmbientColor.g, AmbientColor.b});
	}
	FogDensity = ei::gfx::depthFogDensity(FogStartM, FogEndM);
	if (AExponentialHeightFog* F = Fog.Get())
	{
		UExponentialHeightFogComponent* C = F->GetComponent();
		// The colour is displayed as is: luminance x the manual exposure
		// (pi / EIFullLight()) gives it back.
		C->SetFogInscatteringColor(Linear({FogColor[0], FogColor[1], FogColor[2]}) * (EIFullLight() / UE_PI));
		C->SetStartDistance(FogStartM * 100.0f);
		// Depth fog: the same at every height.
		C->SetFogDensity(FogDensity);
		C->SetFogHeightFalloff(0.001f);
		// The remake's 0.0005 (noon) .. 0.0045 (dusk in a cave) per metre.
		C->SetVolumetricFogExtinctionScale(ei::gfx::mistExtinctionScale(MistDensity, FogDensity));
		const std::array<float, 3> Albedo = ei::gfx::mistAlbedo(FogColor);
		C->SetVolumetricFogAlbedo(FLinearColor(Albedo[0], Albedo[1], Albedo[2]).ToFColor(false));
	}
	// A new hour keeps the sand storm's haze over its own fog (CL-547).
	if (AppliedSand > 0.0f) ApplySandHaze(AppliedSand);
	if (BorderMaterial)
	{
		if (BorderSize.IsZero())
		{
			for (TActorIterator<AEIMapActor> It(GetWorld()); It && BorderSize.IsZero(); ++It)
			{
				BorderSize = It->SizeEI();
			}
		}
		const bool bMenuBorder = MenuBorderM > 0.0f;
		BorderMaterial->SetVectorParameterValue(TEXT("FogColour"), FLinearColor(FogColor[0], FogColor[1], FogColor[2], EIFullLight() / UE_PI));
		BorderMaterial->SetVectorParameterValue(TEXT("MapSize"), FLinearColor(BorderSize.X, BorderSize.Y, bMenuBorder ? MenuBorderM : ei::gfx::BorderFog, bMenuBorder ? 0.0f : 1.0f));
		BorderMaterial->SetScalarParameterValue(TEXT("Enable"), SceneOverride.IsSet() || BorderSize.IsZero() ? 0.0f : 1.0f);
	}
}
