#include "EIPortraits.h"
#include "EILightRadius.h"
#include "EICharacterView.h"
#include "EIFormats_arena_ui.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Components/StaticMeshComponent.h"
#include "EIFigureComponent.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_camp.h"
#include "EIFormats_heads.h"
#include "EIFormats_shops.h"
#include "EIDisplayTransform.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIUnrealConvert.h"
#include "Engine/StaticMesh.h"
#include "Engine/TextureRenderTarget2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/CommandLine.h"
#include "ShaderCompiler.h"

AEIPortraits::AEIPortraits()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Stage"));
}

AEIPortraits* AEIPortraits::Get(UWorld* World)
{
	// -EINoPortraits (diagnostics): no stage, the HUD draws its cells without figures.
	static const bool bOff = FParse::Param(FCommandLine::Get(), TEXT("EINoPortraits"));
	if (!World || bOff)
	{
		return nullptr;
	}
	for (TActorIterator<AEIPortraits> It(World); It; ++It)
	{
		return *It;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	return World->SpawnActor<AEIPortraits>(FVector(0.0, 0.0, StageDepthCm), FRotator::ZeroRotator, Params);
}

AEIPortraits* AEIPortraits::Find(const UWorld* World)
{
	for (TActorIterator<AEIPortraits> It(const_cast<UWorld*>(World)); World && It; ++It)
	{
		return *It;
	}
	return nullptr;
}

const TCHAR* const AEIPortraits::CaptureFlagsOff[] = {
	TEXT("Fog"), TEXT("VolumetricFog"), TEXT("Atmosphere"), TEXT("Cloud"), TEXT("DynamicShadows"), TEXT("ContactShadows"),
	TEXT("CapsuleShadows"), TEXT("GlobalIllumination"), TEXT("LumenGlobalIllumination"), TEXT("LumenReflections"),
	TEXT("ReflectionEnvironment"), TEXT("ScreenSpaceReflections"), TEXT("AmbientOcclusion"), TEXT("ScreenSpaceAO"),
	TEXT("DistanceFieldAO"), TEXT("SkyLighting"), TEXT("LightShafts"), TEXT("AntiAliasing"), TEXT("TemporalAA"),
	TEXT("MotionBlur"), TEXT("Bloom"), TEXT("EyeAdaptation"), TEXT("LocalExposure"), TEXT("Particles"), TEXT("Decals")};

void AEIPortraits::Refresh(USceneCaptureComponent2D* Capture, int32& Fresh)
{
	// A change captures over a few frames: a resized target or a material
	// still compiling may miss the first.
	const bool bCompiling = GShaderCompilingManager && GShaderCompilingManager->GetNumRemainingJobs() > 0;
	if (Capture && (Fresh > 0 || bCompiling))
	{
		Fresh = FMath::Max(0, Fresh - 1);
		Capture->CaptureSceneDeferred();
		++Captures;
	}
}

UMaterialInterface* AEIPortraits::Unlit(UMaterialInterface* Lit, bool bItem)
{
	// M_EIFigureUnlit with the figure material's texture, sharpening and tint.
	TMap<TObjectPtr<UMaterialInterface>, TObjectPtr<UMaterialInstanceDynamic>>& Skins = bItem ? ItemUnlitSkins : UnlitSkins;
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = Skins.Find(Lit))
	{
		return *Found;
	}
	// GitHub #139: the original draws figures with back faces culled (D3D cull mode 2). An inventory figure's
	// inner shell, such as the hadagan plate's shoulder pads, is painted black on its layer and showed through.
	const bool bCullBackFaces = bItem || (Lit && !Lit->IsTwoSided());
	UMaterialInterface* Base = bCullBackFaces ? UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureItemUnlit.M_EIFigureItemUnlit")) : nullptr;
	if (!Base)
	{
		Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureUnlit.M_EIFigureUnlit"));
	}
	if (!Lit || !Base)
	{
		return Lit;
	}
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
	UTexture* Tex = nullptr;
	if (Lit->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex) && Tex)
	{
		M->SetTextureParameterValue(TEXT("Tex"), Tex);
	}
	float Sharp = 0.0f;
	if (Lit->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Sharp")), Sharp))
	{
		M->SetScalarParameterValue(TEXT("Sharp"), Sharp);
	}
	FLinearColor Tint;
	if (Lit->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Tint")), Tint))
	{
		M->SetVectorParameterValue(TEXT("Tint"), Tint);
	}
	Skins.Add(Lit, M);
	return M;
}

USceneCaptureComponent2D* AEIPortraits::NewCapture(UPrimitiveComponent* Shown, UTextureRenderTarget2D*& Target, bool bLit)
{
	Target = NewObject<UTextureRenderTarget2D>(this);
	Target->RenderTargetFormat = RTF_RGBA16f;
	Target->ClearColor = FLinearColor(0.0f, 0.0f, 0.0f, 1.0f);
	USceneCaptureComponent2D* C = NewObject<USceneCaptureComponent2D>(this);
	C->PrimitiveRenderMode = ESceneCapturePrimitiveRenderMode::PRM_UseShowOnlyList;
	C->ShowOnlyComponents.Add(Shown);
	// On demand (Refresh): a capture renders a whole scene view, and seven of
	// them every frame doubled the frame's GPU time (judder at 60 Hz).
	C->bCaptureEveryFrame = false;
	C->bCaptureOnMovement = false;
	C->bAlwaysPersistRenderingState = false;
	// Unlit passes of the main renderer, not a renderer of its own (its scene
	// setup, Lumen and shadow passes cost more than the face itself).
	// The figures are unlit (Unlit): the scene colour is their texture and its
	// alpha 1 - coverage. -EIOwnCaptureRenderer: the independent renderer.
	C->bRenderInMainRenderer = !FParse::Param(FCommandLine::Get(), TEXT("EIOwnCaptureRenderer"));
	C->CaptureSource = ESceneCaptureSource::SCS_SceneColorHDR;
	C->bExcludeFromSceneTextureExtents = true;
	// Unshaded: the base colour as it is, no fog, sky, shadows, global
	// illumination, reflections or post effects.
	C->ShowFlags.SetLighting(false);
	C->ShowFlags.SetPostProcessing(false);
	for (const TCHAR* Off : CaptureFlagsOff)
	{
		const int32 Index = FEngineShowFlags::FindIndexByName(Off);
		if (Index >= 0)
		{
			C->ShowFlags.SetSingleFlag(uint32(Index), false);
		}
	}
	if (bLit)
	{
		// CL-59: the main renderer's capture passes have no lighting. The lit equipment preview renders its figure
		// alone with its own direct lights; no sky, shadows, global illumination, reflections or post effects.
		C->bRenderInMainRenderer = false;
		C->ShowFlags.SetLighting(true);
	}
	C->TextureTarget = Target;
	C->SetupAttachment(RootComponent);
	C->RegisterComponent();
	return C;
}

bool AEIPortraits::LitDolls() const
{
	if (LitDollOverride >= 0) return LitDollOverride != 0;
	UWorld* World = GetWorld();
	return EIDisplayTransform::TracedOutput(EIRenderLighting::EffectiveMode(),
		World && EIGraphicsSettings::ProgressivePathTracingActive(World), EIPathTracingRequested());
}

void AEIPortraits::PrepareDollMesh(FDollView& V, UMeshComponent* Mesh)
{
	if (V.bLit)
	{
		// The world figure's own lit materials (texture, surface atlas highlights, the one-sided shoulder
		// shells of GitHub #139), lit only by this view's lights: the sun and the world's lights use channels 0-1.
		Mesh->SetLightingChannels(false, false, true);
	}
	else
	{
		for (int32 Slot = 0; Slot < Mesh->GetNumMaterials(); ++Slot)
		{
			Mesh->SetMaterial(Slot, Unlit(Mesh->GetMaterial(Slot)));
		}
	}
	Mesh->SetCastShadow(false);
	Mesh->SetVisibleInSceneCaptureOnly(true);
	if (!V.Capture)
	{
		V.Capture = NewCapture(Mesh, V.Target, V.bLit);
	}
	else
	{
		V.Capture->ShowOnlyComponents.Add(Mesh);
	}
}

void AEIPortraits::LightDoll(FDollView& V)
{
	if (!V.bLit || !V.Figure || !V.Capture)
	{
		return;
	}
	// A key light above the camera's left and a softer fill from the right, like a studio pair. Their reach ends
	// short of the other preview on the stage. Each light gives the figure's front about the unlit preview's
	// brightness: E = I / d^2 (candela, metres) under UE's window (1 - (d / R)^4)^2.
	const auto Make = [this](UPointLightComponent*& Light, const FLinearColor& Colour)
	{
		if (Light) return;
		Light = NewObject<UPointLightComponent>(this);
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetIntensityUnits(ELightUnits::Candelas);
		Light->SetUseInverseSquaredFalloff(true);
		Light->SetCastShadows(false);
		Light->SetLightingChannels(false, false, true);
		Light->SetIndirectLightingIntensity(0.0f);
		Light->SetVolumetricScatteringIntensity(0.0f);
		Light->SetLightColor(Colour);
		Light->SetupAttachment(RootComponent);
		Light->RegisterComponent();
		Keep.Add(Light);
	};
	// -EIDollLux=key,fill: tuning only.
	static const FVector2D Tuned = []
	{
		FString Value, Key, Fill;
		return FParse::Value(FCommandLine::Get(), TEXT("EIDollLux="), Value, false) && Value.Split(TEXT(","), &Key, &Fill)
			? FVector2D(FCString::Atod(*Key), FCString::Atod(*Fill)) : FVector2D(-1.0, -1.0);
	}();
	if (Tuned.X >= 0.0)
	{
		DollKeyLux = Tuned.X;
		DollFillLux = Tuned.Y;
	}
	Make(V.KeyLight, FLinearColor(1.0f, 0.96f, 0.9f));
	Make(V.FillLight, FLinearColor(0.85f, 0.9f, 1.0f));
	TArray<USceneComponent*> Parts;
	V.Figure->GetChildrenComponents(true, Parts);
	FBox Box(ForceInit);
	for (const USceneComponent* C : Parts)
	{
		if (const auto* P = Cast<UPrimitiveComponent>(C); P && P->IsVisible()) Box += P->Bounds.GetBox();
	}
	if (!Box.IsValid)
	{
		return;
	}
	const FVector Centre = Box.GetCenter();
	const double Reach = FMath::Max(120.0, Box.GetExtent().Size() * 1.6);  // cm from the figure's centre
	const double Radius = Reach * 1.6;
	const double Window = FMath::Square(1.0 - FMath::Pow(Reach / Radius, 4.0));
	const double Metres = Reach / 100.0;
	const auto Place = [&](UPointLightComponent* Light, const FVector& Direction, double Illuminance)
	{
		// The capture looks along +X from the stage origin: -X towards the camera, +Y right, +Z up.
		Light->SetWorldLocation(Centre + Direction.GetSafeNormal() * Reach);
		EISetLightRadius(*Light, float(Radius));
		Light->SetSourceRadius(float(Reach * 0.25));
		Light->SetIntensity(float(Illuminance * Metres * Metres / Window));
	};
	Place(V.KeyLight, FVector(-0.9, -0.55, 0.75), DollKeyLux);
	Place(V.FillLight, FVector(-0.7, 0.9, 0.05), DollFillLux);
}

FVector AEIPortraits::ToStage(const ei::hud::CamPoint& P) const
{
	// Interface camera space (x right, y down, z forward, 1 unit = 1 m) on the
	// stage: forward +X, right +Y, down -Z.
	return GetActorLocation() + FVector(P.z, P.x, -P.y) * 100.0;
}

void AEIPortraits::Aim(USceneCaptureComponent2D* Capture, UTextureRenderTarget2D* Target, const ei::hud::Rect& View, float K, const FVector& Offset)
{
	// The camera at the stage's origin looking down the interface camera's z;
	// the off-axis frustum through View (reversed Z, infinite far plane). The
	// view space is x right, y up, z forward: ndc = (x / z) sx - ox, (y / z) sy + oy.
	const ei::hud::Frustum F = ei::hud::frustum(View);
	FMatrix M(FPlane(F.sx, 0.0f, 0.0f, 0.0f), FPlane(0.0f, F.sy, 0.0f, 0.0f), FPlane(-F.ox, F.oy, 0.0f, 1.0f), FPlane(0.0f, 0.0f, 10.0f, 0.0f));
	Capture->SetWorldLocationAndRotation(GetActorLocation() + Offset, FRotator::ZeroRotator);
	Capture->bUseCustomProjectionMatrix = true;
	Capture->CustomProjectionMatrix = M;
	const int32 W = FMath::Max(8, FMath::RoundToInt(View.w * K)), H = FMath::Max(8, FMath::RoundToInt(View.h * K));
	if (Target->SizeX != W || Target->SizeY != H)
	{
		Target->InitAutoFormat(W, H);
		Target->UpdateResourceImmediate(true);
		++TargetResizes;
	}
}

bool AEIPortraits::BuildBody(FFace& F, const ei::unitview::Record& View)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
	if (!Data || !Data->IsOpen() || !Base || Missing.Contains(F.Key))
	{
		return false;
	}
	// EIUnitModel.create(figure_info): the unit's look, playing idle.
	const auto& Look = View.appearance;
	const auto Wide = [](const std::string& Value) { return FString(UTF8_TO_TCHAR(Value.c_str())); };
	auto List = [&](const std::vector<std::string>& Values) { TArray<FString> Out; for (const auto& Value : Values) Out.Add(Wide(Value)); return Out; };
	UEIFigureComponent* Fig = NewObject<UEIFigureComponent>(this);
	Fig->SetupAttachment(RootComponent);
	Fig->RegisterComponent();
	const auto Parts = List(Look.parts), Armors = List(Look.armors), Weapons = List(Look.weapons);
	const FVector Complexion(Look.complexion[0], Look.complexion[1], Look.complexion[2]);
	if (!Fig->SetupGear(Wide(Look.model), Wide(Look.prototype), Wide(Look.texture), Complexion, Parts,
		Look.ownArmors ? &Armors : nullptr, Look.ownWeapons ? &Weapons : nullptr))
	{
		Fig->DestroyComponent();
		Missing.Add(F.Key);
		++FacesMissing;
		return false;
	}
	Fig->Play(Fig->FindClip({TEXT("idle"), TEXT("idle01"), TEXT("cidle"), TEXT("cidle01")}), 1.0f, 0.0f, true);
	for (UStaticMeshComponent* M : Fig->Parts())
	{
		if (!M)
		{
			continue;
		}
		for (int32 Slot = 0; Slot < M->GetNumMaterials(); ++Slot)
		{
			M->SetMaterial(Slot, Unlit(M->GetMaterial(Slot)));
		}
		M->SetCastShadow(false);
		M->SetVisibleInSceneCaptureOnly(true);
		if (!F.Capture)
		{
			F.Capture = NewCapture(M, F.Target);
		}
		else
		{
			F.Capture->ShowOnlyComponents.Add(M);
		}
	}
	if (!F.Capture)
	{
		Fig->DestroyComponent();
		Missing.Add(F.Key);
		++FacesMissing;
		return false;
	}
	// Away from the interface stage's own figures (each capture shows only its parts).
	Fig->SetWorldLocationAndRotation(GetActorLocation() + FVector(0.0, 0.0, -100000.0 - 1000.0 * (BodyFacesBuilt % 64)), FRotator::ZeroRotator);
	F.Body = Fig;
	F.Material = UMaterialInstanceDynamic::Create(Base, this);
	F.Material->SetTextureParameterValue(TEXT("Tex"), F.Target);
	Keep.Append({F.Body, F.Capture, F.Target, F.Material});
	++BodyFacesBuilt;
	return true;
}

void AEIPortraits::FrameBody(FFace& F)
{
	// Portrait._process: the top fifth of the posed bounds, or the head ("hd")
	// part's centre 0.3 up its height and 1.6 heights tall, seen from the
	// model's front (EI -Y: the figure's +Y here) a little right and above,
	// at h 0.6 / tan(15 deg) with a 30-degree vertical field.
	FBox Box;
	if (!F.Body || !F.Body->PartBounds(FString(), Box))
	{
		return;
	}
	const FVector Size = Box.GetSize();
	double H = Size.Z * 0.2;
	FVector C(Box.GetCenter().X, Box.GetCenter().Y, Box.Max.Z - H * 0.5);
	FBox Head;
	if (F.Body->PartBounds(TEXT("hd"), Head))
	{
		C = FVector(Head.GetCenter().X, Head.GetCenter().Y, Head.Min.Z + Head.GetSize().Z * 0.3);
		H = Head.GetSize().Z * 1.6;
	}
	const FVector Eye = C + FVector(0.12, 1.0, 0.08).GetSafeNormal() * (H * 0.6 / FMath::Tan(FMath::DegreesToRadians(15.0)));
	F.Capture->bUseCustomProjectionMatrix = false;
	F.Capture->SetWorldLocationAndRotation(Eye, FRotationMatrix::MakeFromX(C - Eye).Rotator());
	++BodyFacesFramed;
}

bool AEIPortraits::Build(FFace& F, const ei::unitview::Record& View)
{
	const auto& Look = View.appearance;
	const FString PortraitFigure = UTF8_TO_TCHAR(Look.portraitModel.c_str());
	const FString PortraitTexture = UTF8_TO_TCHAR(Look.portraitTexture.c_str());
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (PortraitFigure.IsEmpty())
	{
		return BuildBody(F, View);
	}
	if (!Data || !Data->IsOpen() || Missing.Contains(F.Key))
	{
		return false;
	}
	// _build_face: the face figure's mesh at the unit's complexion, the 128 px
	// texture in its 256 atlas cell (faceUV), drawn unshaded.
	const ei::FigModel* Model = Data->Model(PortraitFigure);
	const ei::FigModel::Part* Part = nullptr;
	for (int32 I = 0; Model && I < int32(Model->parts.size()) && !Part; ++I)
	{
		Part = Model->parts[size_t(I)].hasFig ? &Model->parts[size_t(I)] : nullptr;
	}
	if (!Part || !Data->AssetGame(PortraitTexture).loadImage(TCHAR_TO_UTF8(*Data->AssetName(PortraitTexture).ToLower())).valid())
	{
		Missing.Add(F.Key);
		++FacesMissing;
		return false;
	}
	const ei::Vec3 C{Look.portraitComplexion[0], Look.portraitComplexion[1], Look.portraitComplexion[2]};
	ei::FigMesh M = ei::fig::build(Part->fig, C);
	const ei::Vec3 Off = Part->bone.size() >= 24 ? ei::fig::bonePos(Part->bone, C) : ei::Vec3{};
	for (ei::Vec3& V : M.positions)
	{
		V = {V.x + Off.x, V.y + Off.y, V.z + Off.z};
	}
	for (ei::Vec2& UV : M.uv)
	{
		UV = ei::heads::faceUV(UV);
	}
	UMaterialInstanceDynamic* Skin = Data->FigureMaterial(PortraitTexture, true);
	EIUnreal::FMeshInput In;
	In.Positions = &M.positions;
	In.Normals = &M.normals;
	In.UV = &M.uv;
	In.Indices = &M.indices;
	UStaticMesh* Mesh = Skin ? EIUnreal::BuildMesh(this, In, Skin) : nullptr;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
	if (!Mesh || !Base)
	{
		Missing.Add(F.Key);
		++FacesMissing;
		return false;
	}
	F.Mesh = NewObject<UStaticMeshComponent>(this);
	F.Mesh->SetStaticMesh(Mesh);
	F.Mesh->SetMaterial(0, Unlit(Skin));
	F.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	F.Mesh->SetCastShadow(false);
	F.Mesh->bReceivesDecals = false;
	F.Mesh->SetVisibleInSceneCaptureOnly(true);
	F.Mesh->SetupAttachment(RootComponent);
	F.Mesh->RegisterComponent();
	F.Capture = NewCapture(F.Mesh, F.Target);
	F.Material = UMaterialInstanceDynamic::Create(Base, this);
	F.Material->SetTextureParameterValue(TEXT("Tex"), F.Target);
	F.Texture = PortraitTexture;
	F.Skins[0] = Skin;
	F.State.lastHp = View.health;
	F.Rng.Initialize(int32(F.Subject.IsValid() ? GetTypeHash(F.Subject->GetName()) : uint32(View.identity.entity)));
	Keep.Append({Mesh, F.Mesh, F.Target, F.Capture, F.Material});
	++FacesBuilt;
	return true;
}

void AEIPortraits::Place(FFace& F, const ei::hud::Rect& R, float K, float ModelScale, float CenterY)
{
	F.Rect = R;
	F.K = K;
	F.ModelScale = ModelScale;
	F.CenterY = CenterY;
	if (F.Body)
	{
		// The face rect's pixels; the vertical field stays 30 degrees.
		const int32 W = FMath::Max(8, FMath::RoundToInt(R.w * K)), H = FMath::Max(8, FMath::RoundToInt(R.h * K));
		if (F.Target->SizeX != W || F.Target->SizeY != H)
		{
			F.Target->InitAutoFormat(W, H);
			F.Target->UpdateResourceImmediate(true);
		}
		F.Capture->FOVAngle = FMath::RadiansToDegrees(2.0 * FMath::Atan(FMath::Tan(FMath::DegreesToRadians(15.0)) * W / H));
		F.Fresh = FreshFrames;
		return;
	}
	// _place_face: the model at (x, 548) of the screen at depth 7, scaled 0.3,
	// turned by pi about the view x axis: EI (x, y, z) -> camera 0.3 (x, -y, -z).
	// The mesh is in Unreal axes (x, -y, z) x 100, so its X goes to stage +Y,
	// its Y to -Z and its Z to -X.
	const ei::hud::CamPoint At = ei::hud::interfacePoint(R.x + R.w * 0.5f, CenterY, ei::hud::FaceDepth);
	const FMatrix Turn(FVector(0.0, 1.0, 0.0), FVector(0.0, 0.0, -1.0), FVector(-1.0, 0.0, 0.0), FVector::ZeroVector);
	F.Placed = FTransform(FQuat(Turn), ToStage(At), FVector(ModelScale));
	F.Mesh->SetWorldTransform(FTransform(F.Turn) * F.Placed);
	Aim(F.Capture, F.Target, R, K);
	F.Fresh = FreshFrames;
}

void AEIPortraits::Release(FFace& F)
{
	// AUD-79333a8: BuildFace keeps the face's static mesh too (as BuildItem the item's); left in Keep, every released
	// portrait's mesh stayed with the stage.
	Keep.Remove(F.Mesh ? F.Mesh->GetStaticMesh() : nullptr);
	if (F.Body)
	{
		TArray<USceneComponent*> Parts;
		F.Body->GetChildrenComponents(true, Parts);
		for (USceneComponent* P : Parts)
		{
			P->DestroyComponent();
		}
	}
	for (UActorComponent* C : TArray<UActorComponent*>{F.Mesh, F.Capture, F.Body})
	{
		if (C)
		{
			C->DestroyComponent();
		}
	}
	Keep.Remove(F.Body);
	Keep.Remove(F.Mesh);
	Keep.Remove(F.Capture);
	Keep.Remove(F.Target);
	Keep.Remove(F.Material);
}

UMaterialInstanceDynamic* AEIPortraits::Face(AEIUnit* Unit, const ei::hud::Rect& R, float K, float ModelScale, float CenterY)
{
	if (!Unit || !Unit->Figure) return nullptr;
	const auto View = EIUnitView::ReadLocalPortrait(*Unit);
	return FaceView(Unit, View, R, K, ModelScale, CenterY);
}
UMaterialInstanceDynamic* AEIPortraits::FaceView(AActor* Subject, const ei::unitview::Record& View, const ei::hud::Rect& R, float K, float ModelScale, float CenterY)
{
	if (!Subject || !ei::unitview::valid(View))
	{
		return nullptr;
	}
	const auto Data = UEIGameDataSubsystem::Get(this);
	auto Asset = [Data](const std::string& Name) { const FString Wide = UTF8_TO_TCHAR(Name.c_str()); return Data ? Data->AssetKey(Wide) : Wide; };
	const auto& Look = View.appearance;
	const FVector FaceComplexion(Look.portraitComplexion[0], Look.portraitComplexion[1], Look.portraitComplexion[2]);
	const FVector BodyComplexion(Look.complexion[0], Look.complexion[1], Look.complexion[2]);
	FString Key = !Look.portraitModel.empty()
		? Asset(Look.portraitModel) + TEXT("|") + Asset(Look.portraitTexture) + TEXT("|") + FaceComplexion.ToString()
		: TEXT("body|") + Asset(Look.model) + TEXT("|") + Asset(Look.prototype) + TEXT("|") + Asset(Look.texture) + TEXT("|") + BodyComplexion.ToString();
	if (Look.portraitModel.empty())
	{
		Key += Look.ownArmors ? TEXT("|armor=") : TEXT("|armor=prototype");
		for (const auto& Item : Look.armors) Key += TEXT("|") + Asset(Item);
		Key += Look.ownWeapons ? TEXT("|weapon=") : TEXT("|weapon=prototype");
		for (const auto& Item : Look.weapons) Key += TEXT("|") + Asset(Item);
		for (const auto& Part : Look.parts) Key += TEXT("|part=") + Asset(Part);
	}
	FFace* F = Faces.FindByPredicate([Subject](const FFace& X) { return X.Subject.Get() == Subject; });
	// A rebuilt face keeps its expression, flash and last health (Portrait._left).
	TOptional<ei::hud::FaceState> Kept;
	if (F && F->Key != Key)
	{
		Kept = F->State;
		Release(*F);
		Faces.RemoveAll([Subject](const FFace& X) { return X.Subject.Get() == Subject; });
		F = nullptr;
	}
	if (!F)
	{
		FFace New;
		New.Subject = Subject;
		New.DiagnosticName = UTF8_TO_TCHAR(View.name.value.c_str());
		New.Key = Key;
		if (!Build(New, View))
		{
			return nullptr;
		}
		if (Kept)
		{
			New.State = *Kept;
		}
		F = &Faces.Add_GetRef(New);
		Place(*F, R, K, ModelScale, CenterY);
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPortraitTrace")))
		{
			int64 Entity = int64(View.identity.entity);
			if (const auto* Unit = Cast<AEIUnit>(Subject))
				if (const auto* Session = UEICoopSessionSubsystem::Get(this)) Entity = Session->EntityOf(Unit);
			UE_LOG(LogTemp, Display, TEXT("EI portrait built: entity=%lld prototype=%s body=(%s) face=%s target=%dx%d"),
				Entity, UTF8_TO_TCHAR(Look.prototype.c_str()),
				*BodyComplexion.ToString(), *F->Key, F->Target->SizeX, F->Target->SizeY);
		}
	}
	else if (F->Rect.x != R.x || F->Rect.y != R.y || F->Rect.w != R.w || F->Rect.h != R.h || F->K != K || F->ModelScale != ModelScale || F->CenterY != CenterY)
	{
		Place(*F, R, K, ModelScale, CenterY);
	}
	if (F->Body)
	{
		// Framed once the idle pose has applied (the second call), then
		// captured every frame: the figure idles.
		if (++F->Framed == 2)
		{
			FrameBody(*F);
		}
		if (F->Framed >= 2)
		{
			F->Capture->CaptureSceneDeferred();
			++Captures;
		}
	}
	F->DiagnosticName = UTF8_TO_TCHAR(View.name.value.c_str());
	return F->Material;
}

UMaterialInterface* AEIPortraits::Skin(FFace& F, int32 Code)
{
	if (!F.Skins[Code])
	{
		// GameData.get_texture(face + suffix), else the base face.
		const FString Name = F.Texture + FString(1, &TEXT("_abc")[Code]);
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		F.Skins[Code] = Data && Data->AssetGame(Name).loadImage(TCHAR_TO_UTF8(*Data->AssetName(Name).ToLower())).valid() ? Data->FigureMaterial(Name, true) : F.Skins[0];
	}
	return F.Skins[Code];
}

void AEIPortraits::Motion(FFace& F, ei::hud::FaceMotion Kind)
{
	ei::hud::FaceRandom R;
	R.delay = F.Rng.FRand();
	R.yaw = F.Rng.FRand();
	R.pitch = F.Rng.FRand();
	R.speed = F.Rng.FRand();
	ei::hud::beginMotion(F.State, Kind, R);
	++MotionsBegun[int32(Kind) - 1];
}

float AEIPortraits::Animate(AEIUnit* Unit, bool bSelected, float Dt)
{
	if (!Unit) return 0.f;
	return AnimatePools(Unit, Unit->HP, Unit->Mana, Unit->Stats.MaxMana, bSelected, Dt);
}
float AEIPortraits::AnimateView(AActor* Subject, const ei::unitview::Record& View, bool bSelected, float Dt)
{
	return ei::unitview::valid(View) ? AnimatePools(Subject, View.health, View.stamina, View.maxStamina, bSelected, Dt) : 0.f;
}
float AEIPortraits::AnimatePools(AActor* Subject, float Health, float Stamina, float MaxStamina, bool bSelected, float Dt)
{
	FFace* F = Faces.FindByPredicate([Subject](const FFace& X) { return X.Subject.Get() == Subject; });
	if (!F || !F->Mesh)
	{
		return 0.0f;
	}
	const char E = ei::hud::updateExpression(F->State, Health, Stamina, MaxStamina, Dt);
	const int32 Code = E == 'a' ? 1 : E == 'b' ? 2 : E == 'c' ? 3 : 0;
	if (Code != F->Shown)
	{
		F->Shown = Code;
		++ExpressionShows[Code];
		F->Mesh->SetMaterial(0, Unlit(Skin(*F, Code)));
		F->Fresh = FreshFrames;
	}
	// _update_head: an idle look starts with probability dt / 3.
	ei::hud::FaceRandom R;
	R.delay = F->Rng.FRand();
	R.yaw = F->Rng.FRand();
	R.pitch = F->Rng.FRand();
	R.speed = F->Rng.FRand();
	const ei::hud::FaceMotion Before = F->State.motion;
	const ei::hud::Quat Q = ei::hud::updateHead(F->State, bSelected, Dt, F->Rng.FRand(), R);
	if (Before == ei::hud::FaceMotion::None && F->State.motion == ei::hud::FaceMotion::Look)
	{
		++MotionsBegun[2];
	}
	// The mesh's axes are EI's (x, -y, z): a turn about EI a by t is one
	// about (ax, -ay, az) by -t, the quaternion (w, -x, y, -z).
	const FQuat Turn(-Q.x, Q.y, -Q.z, Q.w);
	if (!Turn.Equals(F->Turn, 1.0e-5f))
	{
		F->Turn = Turn;
		F->Mesh->SetWorldTransform(FTransform(Turn) * F->Placed);
		F->Fresh = FMath::Max(F->Fresh, 1);
	}
	Refresh(F->Capture, F->Fresh);
	const int32 Flash = ei::hud::flashAlpha(F->State);
	FlashFrames += Flash > 0 ? 1 : 0;
	return float(Flash) / 255.0f;
}

void AEIPortraits::Acknowledge(const AEIUnit* Unit, int32 Code)
{
	AcknowledgeView(Unit, Code);
}
void AEIPortraits::AcknowledgeView(const AActor* Subject, int32 Code)
{
	FFace* F = Faces.FindByPredicate([Subject](const FFace& X) { return X.Subject.Get() == Subject; });
	if (!F)
	{
		return;
	}
	if (ei::hud::orderNods(Code))
	{
		Motion(*F, ei::hud::FaceMotion::Nod);
	}
	else if (Code >= 0x0b && Code <= 0x15)
	{
		Motion(*F, ei::hud::FaceMotion::Shake);
	}
	else
	{
		ei::hud::acknowledgeFace(F->State, Code, {});
	}
}

FString AEIPortraits::ShownExpressions() const
{
	TArray<FString> Out;
	for (const FFace& F : Faces)
	{
		if (F.Subject.IsValid())
		{
			Out.Add(FString::Printf(TEXT("%s:%s:%d"), *F.DiagnosticName, F.Shown ? *FString(1, &TEXT("_abc")[F.Shown]) : TEXT("-"),
				ei::hud::flashAlpha(F.State)));
		}
	}
	return FString::Join(Out, TEXT(","));
}

bool AEIPortraits::BuildItem(FItem& I)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || Data->AssetMissing(I.Item) || !Data->AssetGame(I.Item).db || MissingItems.Contains(I.Item))
	{
		return false;
	}
	// CL-536: a wiki/ item is the wiki's other campaign's, its figure, textures and layers read from there.
	const FString Prefix = Data->AssetPrefix(I.Item);
	const FString ItemName = Data->AssetName(I.Item);
	const ei::GameData& ItemGame = Data->AssetGame(I.Item);
	// ItemView.show_item: the item's inventory figure with its redress layer
	// or texture (on its texture canvas), at complexion zero, every part at
	// its rest offset; a missing texture shows nothing (the original refuses it).
	ei::hud::ItemLook Look = ei::hud::itemLook(*ItemGame.db, ItemGame.redress.get(), ItemGame.textures.get(), TCHAR_TO_UTF8(*ItemName));
	FString LayerMask = TEXT("unhuma");
	// The wiki's look override, "look:<model>|<texture>|<layer>|<mask>": the cut models and a costume's other build (WikiCatalog.preview_descriptor).
	if (ItemName.StartsWith(TEXT("look:")))
	{
		TArray<FString> Parts;
		ItemName.Mid(5).ParseIntoArray(Parts, TEXT("|"), false);
		if (Parts.Num() == 4)
		{
			if (!Parts[0].IsEmpty()) Look.model = TCHAR_TO_UTF8(*Parts[0]);
			Look.texture = TCHAR_TO_UTF8(*Parts[1]);
			Look.layer = TCHAR_TO_UTF8(*Parts[2]);
			if (!Parts[3].IsEmpty()) LayerMask = Parts[3];
		}
	}
	const ei::FigModel* Model = Look.model.empty() ? nullptr : Data->Model(Prefix + UTF8_TO_TCHAR(Look.model.c_str()));
	ei::FigMesh All;
	const int Canvas = ei::hud::textureCanvas(Look.model);
	std::vector<ei::Vec3> Offsets(Model ? Model->parts.size() : 0);
	for (size_t P = 0; Model && P < Model->parts.size(); ++P)
	{
		const ei::FigModel::Part& Part = Model->parts[P];
		ei::Vec3 Off = Part.bone.size() >= 24 ? ei::fig::bonePos(Part.bone, {}) : ei::Vec3{};
		for (size_t Q = 0; Q < P; ++Q)
		{
			if (!Part.parent.empty() && Model->parts[Q].name == Part.parent)
			{
				Off = {Off.x + Offsets[Q].x, Off.y + Offsets[Q].y, Off.z + Offsets[Q].z};
			}
		}
		Offsets[P] = Off;
		if (!Part.hasFig)
		{
			continue;
		}
		const ei::FigMesh M = ei::fig::build(Part.fig, {});
		const uint32_t Base = uint32_t(All.positions.size());
		for (const ei::Vec3& V : M.positions)
		{
			All.positions.push_back({V.x + Off.x, V.y + Off.y, V.z + Off.z});
		}
		All.normals.insert(All.normals.end(), M.normals.begin(), M.normals.end());
		for (const ei::Vec2& UV : M.uv)
		{
			All.uv.push_back(ei::hud::canvasUV(UV, Canvas));
		}
		for (uint32_t X : M.indices)
		{
			All.indices.push_back(Base + X);
		}
	}
	UMaterialInterface* Skin = nullptr;
	if (!All.positions.empty() && !Look.layer.empty())
	{
		Skin = Data->LayeredMaterial(Prefix + LayerMask, {UTF8_TO_TCHAR(Look.layer.c_str())});
	}
	else if (!All.positions.empty() && !Look.texture.empty() && ItemGame.loadImage(Look.texture).valid())
	{
		Skin = Data->FigureMaterial(Prefix + UTF8_TO_TCHAR(Look.texture.c_str()));
	}
	EIUnreal::FMeshInput In;
	In.Positions = &All.positions;
	In.Normals = &All.normals;
	In.UV = &All.uv;
	In.Indices = &All.indices;
	UStaticMesh* Mesh = Skin ? EIUnreal::BuildMesh(this, In, Skin) : nullptr;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
	if (!Mesh || !Base)
	{
		MissingItems.Add(I.Item);
		++ItemsMissing;
		return false;
	}
	I.Points = All.positions;
	I.Mesh = NewObject<UStaticMeshComponent>(this);
	I.Mesh->SetStaticMesh(Mesh);
	I.Mesh->SetMaterial(0, Unlit(Skin, true));
	I.Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	I.Mesh->SetCastShadow(false);
	I.Mesh->bReceivesDecals = false;
	I.Mesh->SetVisibleInSceneCaptureOnly(true);
	I.Mesh->SetupAttachment(RootComponent);
	I.Mesh->RegisterComponent();
	I.Capture = NewCapture(I.Mesh, I.Target);
	I.Material = UMaterialInstanceDynamic::Create(Base, this);
	I.Material->SetTextureParameterValue(TEXT("Tex"), I.Target);
	Keep.Append({Mesh, I.Mesh, I.Target, I.Capture, I.Material});
	++ItemsBuilt;
	return true;
}

void AEIPortraits::PlaceItem(FItem& I, const ei::hud::ItemPlace& P, float K)
{
	I.Place = P;
	I.K = K;
	// The rest orientation q in the interface camera's (EI) axes, turned by
	// the hovered cell's angle; the mesh's local axes are EI's (x, -y, z), so
	// its X, Y and Z go to q x, q (-y), q z on the stage. Scale 1 at depth z / scale.
	const ei::hud::Quat Q = ei::hud::placedTurn(P);
	auto Axis = [&Q](float X, float Y, float Z)
	{
		ei::hud::quatRotate(Q, X, Y, Z);
		return FVector(Z, X, -Y);
	};
	const FMatrix Turn(Axis(1, 0, 0), Axis(0, -1, 0), Axis(0, 0, 1), FVector::ZeroVector);
	FVector At = ToStage(ei::hud::interfacePoint(P.sx, P.sy, P.depth));
	float Scale = 1.0f;
	if (P.fit)
	{
		// ItemView._fit_slot: shrunk to keep its whole turn inside the view, the
		// visible geometry's centre on the cell's (camera axes to the stage's).
		const ei::hud::ItemFit Fit = ei::hud::itemFit(I.Points, P.turn, P.spin, P.view.w, 37.5f, P.angle);
		Scale = Fit.scale;
		At += FVector(Fit.shift.z, Fit.shift.x, -Fit.shift.y) * 100.0 * Scale;
	}
	if (P.orthographic)
	{
		// ItemView._fit_slot: the figure at its unit scale, the geometry's centre on the camera's axis.
		const ei::hud::ItemFit Fit = ei::hud::itemFit(I.Points, P.turn, P.spin, P.view.w, 37.5f, P.angle);
		const float Aspect = P.view.w / FMath::Max(P.view.h, 1.0f);
		I.Mesh->SetWorldTransform(FTransform(FQuat(Turn), At + FVector(Fit.shift.z, Fit.shift.x, -Fit.shift.y) * 100.0));
		// A narrow lens from far away: the same parallel view, and the unlit pass still runs
		// (this renderer's orthographic scene capture draws the figure black).
		constexpr double Far = 20000.0;
		const double Across = ei::hud::itemOrthoHeight(Fit, Aspect) * Aspect * 100.0 * P.zoom;
		I.Capture->bUseCustomProjectionMatrix = false;
		I.Capture->ProjectionType = ECameraProjectionMode::Perspective;
		I.Capture->FOVAngle = float(FMath::RadiansToDegrees(2.0 * FMath::Atan(Across * 0.5 / Far)));
		I.Capture->SetWorldLocationAndRotation(At - FVector(Far, 0, 0), FRotator::ZeroRotator);
		const int32 W = FMath::Max(8, FMath::RoundToInt(P.view.w * K)), H = FMath::Max(8, FMath::RoundToInt(P.view.h * K));
		if (I.Target->SizeX != W || I.Target->SizeY != H)
		{
			I.Target->InitAutoFormat(W, H);
			I.Target->UpdateResourceImmediate(true);
		}
	}
	else
	{
		I.Mesh->SetWorldTransform(FTransform(FQuat(Turn), At, FVector(Scale)));
		Aim(I.Capture, I.Target, P.view, K);
	}
	I.Material->SetScalarParameterValue(TEXT("Add"), P.add);
	I.Material->SetVectorParameterValue(TEXT("AddColor"), FLinearColor(P.addColor.r, P.addColor.g, P.addColor.b, 0.0f));
	I.Fresh = FreshFrames;
}

void AEIPortraits::ReleaseItem(FItem& I)
{
	// BuildItem keeps the figure's static mesh too: left in Keep, every rebuilt item's mesh stayed for the level.
	Keep.Remove(I.Mesh ? I.Mesh->GetStaticMesh() : nullptr);
	for (UActorComponent* C : TArray<UActorComponent*>{I.Mesh, I.Capture})
	{
		if (C)
		{
			C->DestroyComponent();
		}
	}
	Keep.Remove(I.Mesh);
	Keep.Remove(I.Capture);
	Keep.Remove(I.Target);
	Keep.Remove(I.Material);
}

namespace
{
FString PreviewItem(const FString& Item)
{
	return UTF8_TO_TCHAR(ei::shops::unworn(TCHAR_TO_UTF8(*Item)).c_str());
}
}

UMaterialInstanceDynamic* AEIPortraits::ItemView(int32 Slot, const FString& Item, const ei::hud::ItemPlace& P, float K)
{
	FItem* I = Items.FindByPredicate([Slot](const FItem& X) { return X.Slot == Slot; });
	const FString Look = PreviewItem(Item);
	if (I && !I->Item.Equals(Look, ESearchCase::IgnoreCase))
	{
		ReleaseItem(*I);
		Items.RemoveAll([Slot](const FItem& X) { return X.Slot == Slot; });
		I = nullptr;
	}
	if (!I)
	{
		FItem New;
		New.Slot = Slot;
		New.Item = Look;
		if (Look.IsEmpty() || !BuildItem(New))
		{
			return nullptr;
		}
		I = &Items.Add_GetRef(New);
		PlaceItem(*I, P, K);
	}
	else if (I->K != K || I->Place.sy != P.sy || I->Place.depth != P.depth || I->Place.pixels.w != P.pixels.w || I->Place.add != P.add || I->Place.fit != P.fit ||
		I->Place.angle != P.angle || I->Place.sx != P.sx || I->Place.zoom != P.zoom)
	{
		PlaceItem(*I, P, K);
	}
	else if (I->Place.addColor.r != P.addColor.r || I->Place.addColor.g != P.addColor.g || I->Place.addColor.b != P.addColor.b)
	{
		// The enchanted pulse: the canvas material alone, no new capture.
		I->Place.addColor = P.addColor;
		I->Material->SetVectorParameterValue(TEXT("AddColor"), FLinearColor(P.addColor.r, P.addColor.g, P.addColor.b, 0.0f));
	}
	Refresh(I->Capture, I->Fresh);
	return I->Material;
}

void AEIPortraits::RetainItems(int32 First, int32 End, const TSet<int32>& Shown)
{
	for (int32 X = Items.Num() - 1; X >= 0; --X)
	{
		if (Items[X].Slot >= First && Items[X].Slot < End && !Shown.Contains(Items[X].Slot))
		{
			ReleaseItem(Items[X]);
			Items.RemoveAt(X);
		}
	}
}

void AEIPortraits::Retain(const TSet<const AEIUnit*>& Shown)
{
	TSet<const AActor*> Subjects;
	for (const AEIUnit* Unit : Shown) Subjects.Add(Unit);
	RetainViews(Subjects);
}
void AEIPortraits::Pin(const AActor* Subject, bool bOn)
{
	bOn ? void(Pinned.Add(Subject)) : void(Pinned.Remove(Subject));
}

void AEIPortraits::RetainViews(const TSet<const AActor*>& Shown)
{
	for (int32 I = Faces.Num() - 1; I >= 0; --I)
	{
		if (!Faces[I].Subject.IsValid() || (!Shown.Contains(Faces[I].Subject.Get()) && !Pinned.Contains(TWeakObjectPtr<const AActor>(Faces[I].Subject.Get()))))
		{
			Release(Faces[I]);
			Faces.RemoveAt(I);
		}
	}
}

FString AEIPortraits::DollLook(const AEIUnit* Unit)
{
	const FEIUnitSpawn& Spawn = Unit->SpawnRecord;
	const auto GearLook = [](const TArray<FString>* Gear)
	{
		if (!Gear) return FString(TEXT("*"));
		return FString::JoinBy(*Gear, TEXT(","), &PreviewItem);
	};
	// The build too: a creation screen's Strength / Dexterity / Height change it on the same figure (GitHub #155).
	// AUD-5e584f1 (paperdoll.gd: the shown texture and the effective build): the texture, the part list and the
	// figure's build with its body effects, so another unit's look or an expired effect is never kept.
	const FVector C = Unit->FigureComplexion();
	return FString::Join(TArray<FString>{Spawn.Template, Spawn.Prototype, Spawn.Texture, FString::Join(Spawn.Parts, TEXT(",")),
		GearLook(Unit->ShownArmors()), GearLook(Unit->ShownWeapons()), FString::Printf(TEXT("%.4f,%.4f,%.4f|%d"), C.X, C.Y, C.Z, Spawn.Skin)}, TEXT("|"));
}

bool AEIPortraits::BuildDoll(FDollView& V,AEIUnit* Unit,float Rate)
{
    if(!Unit)return false;
    // The figure's build with its body effects (ReadNative: AEIUnit::FigureComplexion), as the key has it.
    const auto Look=EIUnitView::ReadNative(*Unit,{}, {},true);
    return BuildDollAppearance(V,Look,DollLook(Unit),Rate);
}

// The dressing doll's idle for its weapon, by the adb's chances (Paperdoll.show_info; the field's idle pick, GitHub #232):
// the neutral idle, else the ready stance some weapons have alone, else the plain combat idle.
static FString PickDollIdle(UEIGameDataSubsystem* Data, UEIFigureComponent* F)
{
	const int32 Bit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*F->WeaponType())));
	FString Armed = Data ? Data->PickClip(F->Template(), TEXT("idle"), int32(ei::anim::ST_NEUTRAL), Bit) : FString();
	if (Armed.IsEmpty() && Data) Armed = Data->PickClip(F->Template(), TEXT("idle"), int32(ei::anim::ST_ATTACK), Bit);
	return Armed.IsEmpty() ? F->FindClip({TEXT("cidle"), TEXT("cidle01")}) : Armed;
}

void AEIPortraits::CycleDollIdle(FDollView& V)
{
	// GitHub #329 (owner, Q-159): the doll's idle picks again each time it wraps, by the same chances and weapon as
	// its first pick, as a standing unit does in the field (GitHub #232), and blends into the next over 0.3 s. The
	// original's camp screen loops one clip; this is a deliberate remake change. The feet stay planted: the turn
	// pivot is the one measured when the doll was built (PlaceDoll), so a new idle neither moves the feet nor lets
	// turns drift.
	UEIFigureComponent* F = V.Figure;
	if (!F || V.Clip.IsEmpty() || F->CurrentClip() != V.Clip)
	{
		V.IdleTime = -1.0f;
		return;
	}
	// The position in the loop: the figure's clock only grows (TickComponent adds to it), so a wrap is the
	// position coming round below the last one, not the raw time going down.
	auto Position = [F]()
	{
		const float Length = F->ClipLength();
		return Length > 0.0f ? FMath::Fmod(FMath::Max(F->ClipTime(), 0.0f), Length) : F->ClipTime();
	};
	const float Now = Position();
	if (V.IdleTime >= 0.0f && Now < V.IdleTime)
	{
		++DollIdleRepicks;
		const FString Next = PickDollIdle(UEIGameDataSubsystem::Get(this), F);
		if (!Next.IsEmpty() && Next != V.Clip && F->HasClip(Next))
		{
			++DollIdleChanges;
			F->Play(Next, F->ClipRate(), 0.3f, true);
			V.Clip = Next;
		}
	}
	V.IdleTime = F->CurrentClip() == V.Clip ? Position() : -1.0f;
}

bool AEIPortraits::BuildDollAppearance(FDollView& V,const ei::unitview::Record& Look,const FString& Key,float Rate)
{
	// Paperdoll.show_info: the unit's look, armour and weapons, unlit, its idle playing.
	const auto& A=Look.appearance;
    const auto Strings=[](const std::vector<std::string>& Values){TArray<FString> Out;for(const auto& V:Values)Out.Add(UTF8_TO_TCHAR(V.c_str()));return Out;};
    const auto Armor=Strings(A.armors),Weapons=Strings(A.weapons),PartsShown=Strings(A.parts);
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
	UEIFigureComponent* F = NewObject<UEIFigureComponent>(this);
	F->SetupAttachment(RootComponent);
	F->RegisterComponent();
	// GitHub #282: the travel map holds the world while the party dresses there; the idle runs on, as the original's
	// on its own clock (timeGetTime / 1024 * 15; Godot paperdoll._sample_camp_pose) and as the other previews do.
	F->SetTickableWhenPaused(true);
	F->SetupFace(Look.party, A.portraitModel.empty() ? TOptional<FVector>()
		: TOptional<FVector>(FVector(A.portraitComplexion[0], A.portraitComplexion[1], A.portraitComplexion[2])));
	if (!Base || !F->SetupGear(UTF8_TO_TCHAR(A.model.c_str()), UTF8_TO_TCHAR(A.prototype.c_str()), UTF8_TO_TCHAR(A.texture.c_str()), FVector(A.complexion[0],A.complexion[1],A.complexion[2]), PartsShown, A.ownArmors?&Armor:nullptr, A.ownWeapons?&Weapons:nullptr))
	{
		F->DestroyComponent();
		return false;
	}
	TArray<USceneComponent*> Parts;
	F->GetChildrenComponents(true, Parts);
	if (!Parts.ContainsByPredicate([](const USceneComponent* Part) { return Part->IsA<UMeshComponent>(); }))
	{
		F->DestroyComponent();
		return false;
	}

	UEIFigureComponent* Previous = V.Figure;
	const bool bSameModel = Previous && Previous->Template() == F->Template();
	const bool bContinue = bSameModel && !Previous->CurrentClip().IsEmpty();
	UEIGameDataSubsystem* DollData = UEIGameDataSubsystem::Get(this);
	// Resizing or redressing the same rig retains its selected idle variant, its phase and its pivot (GitHub #329).
	const bool bKeepIdle = bContinue && Previous->WeaponType() == F->WeaponType();
	if (bKeepIdle)
	{
		V.Clip = Previous->CurrentClip();
	}
	else
	{
		// Match the idle to the weapon. Some weapons only have a ready stance.
		V.Clip = PickDollIdle(DollData, F);
	}
	if (bContinue && !V.Clip.IsEmpty())
	{
		float Phase = Previous->ClipTime();
		if (V.Clip != Previous->CurrentClip() && DollData)
		{
			const auto* Old = DollData->Clip(Previous->Template(), Previous->CurrentClip());
			const auto* Next = DollData->Clip(F->Template(), V.Clip);
			if (Old && Next && Old->length > 0.0f) Phase *= Next->length / Old->length;
		}
		F->Resume(V.Clip, Previous->ClipRate(), Phase);
	}
	else
	{
		F->Play(V.Clip, Rate, 0.0f, true);
	}

	// The UI can sample the target before the deferred capture updates it. Keep
	// the last rendered pose visible until the first capture of the new figure.
	if (V.Capture) V.Capture->ShowOnlyComponents.Reset();
	V.bLit = LitDolls();
	for (USceneComponent* P : Parts)
	{
		if (UMeshComponent* M = Cast<UMeshComponent>(P))
		{
			PrepareDollMesh(V, M);
		}
	}
	if (!V.Material)
	{
		V.Material = UMaterialInstanceDynamic::Create(Base, this);
		V.Material->SetTextureParameterValue(TEXT("Tex"), V.Target);
		Keep.Append({V.Capture, V.Target, V.Material});
	}
	if (Previous)
	{
		Previous->DestroyComponent();
		Keep.Remove(Previous);
	}
	V.Figure = F;
	V.Key = Key;
	// The same body stays anchored to the pedestal while its pose and outfit change.
	// GitHub #329: a new weapon's idle set is measured anew; the idles the doll cycles through keep the build's pivot.
	V.bPivot = bSameModel && V.bPivot && bKeepIdle;
	V.IdleTime = -1.0f;
	Keep.Add(F);
	return true;
}

void AEIPortraits::ReleaseSlot(FSlotView& V)
{
	// A bust's face skins are the view's own (not the shared skin caches): they go with it.
	for (UMaterialInstanceDynamic* Skin : V.FaceSkins) Keep.Remove(Skin);
	V.FaceSkins.Reset();
	V.FaceSkin = nullptr;
	ReleaseView(V);  // the doll part (its reset leaves the slot's own fields)
}

void AEIPortraits::ReleaseView(FDollView& V)
{
	if (V.Figure)
	{
		TArray<USceneComponent*> Parts;
		V.Figure->GetChildrenComponents(true, Parts);
		for (USceneComponent* P : Parts)
		{
			P->DestroyComponent();
		}
		V.Figure->DestroyComponent();
	}
	if (V.Capture)
	{
		V.Capture->DestroyComponent();
	}
	for (UPointLightComponent* Light : {V.KeyLight, V.FillLight})
	{
		if (Light)
		{
			Light->DestroyComponent();
			Keep.Remove(Light);
		}
	}
	Keep.Remove(V.Figure);
	Keep.Remove(V.Capture);
	Keep.Remove(V.Target);
	Keep.Remove(V.Material);
	V = FDollView();
}

float AEIPortraits::DollClipTime() const
{
	return CampDoll.Figure ? CampDoll.Figure->ClipTime() : -1.0f;
}

UMaterialInstanceDynamic* AEIPortraits::Doll(AEIUnit* Unit, float Angle, float K)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Unit || !Data || !Data->IsOpen())
	{
		ReleaseDoll();
		return nullptr;
	}
	if (CampDollSubject.Get() != Unit || (CampDoll.Figure && CampDoll.bLit != LitDolls()))
	{
		ReleaseDoll();
	}
	if (DollLook(Unit) != CampDoll.Key)
	{
		if (!BuildDoll(CampDoll, Unit, ei::camp::DollClipRate))
		{
			ReleaseDoll();
			return nullptr;
		}
		CampDollSubject = Unit;
		DollKey = CampDoll.Key;
		DollClip = CampDoll.Clip;
		++DollsBuilt;
	}
	// GitHub #276, CL-54: placed every frame it is shown, as it is captured, about the idle's mean torso (CL-570):
	// the body sways over planted feet and turns about its middle.
	CampDoll.Angle = Angle;
	CampDoll.K = K;
	PlaceDoll();
	// The figure idles: a capture every frame it is shown.
	LightDoll(CampDoll);
	CampDoll.Capture->CaptureSceneDeferred();
	++Captures;
	++DollCaptures;
	return CampDoll.Material;
}

UMaterialInstanceDynamic* AEIPortraits::DollCharacter(const FEICharacterView* Character,float Angle,float K)
{
    if(!Character || !Character->Ready){ReleaseDoll();return nullptr;}
    if(!CampCharacterSubject || !CampCharacterSubject->SameCharacter(*Character) || (CampDoll.Figure && CampDoll.bLit!=LitDolls()))ReleaseDoll();
    const auto& A=Character->Look.appearance;
    FString Key=FString::Printf(TEXT("character|%s|%s|%s|%.4f,%.4f,%.4f|%d,%d"),UTF8_TO_TCHAR(A.model.c_str()),UTF8_TO_TCHAR(A.prototype.c_str()),UTF8_TO_TCHAR(A.texture.c_str()),A.complexion[0],A.complexion[1],A.complexion[2],A.ownArmors,A.ownWeapons);
    for(const auto* Values:{&A.parts,&A.armors,&A.weapons}){Key+=TEXT("|");for(const auto& Value:*Values)Key+=FString::Printf(TEXT("%d:%s;"),int32(Value.size()),UTF8_TO_TCHAR(Value.c_str()));}
    if(Key!=CampDoll.Key)
    {
        if(!BuildDollAppearance(CampDoll,Character->Look,Key,ei::camp::DollClipRate)){ReleaseDoll();return nullptr;}
        CampCharacterSubject=MakeShared<FEICharacterView>(*Character);
        DollKey=CampDoll.Key;DollClip=CampDoll.Clip;++DollsBuilt;
    }
    CampDoll.Angle=Angle;CampDoll.K=K;PlaceDoll();  // every frame, as Doll (GitHub #276, CL-54)
    LightDoll(CampDoll);CampDoll.Capture->CaptureSceneDeferred();++Captures;++DollCaptures;return CampDoll.Material;
}

void AEIPortraits::PlaceDoll()
{
	// _camp_transform: the EI local axes (Unreal x, -y, z) turned by dollTurn
	// in the interface camera's axes, then onto the stage (as PlaceItem).
	const ei::hud::Quat Q = ei::hud::quatMul(ei::camp::dollTurn(CampDoll.Angle), ei::hud::quatAxis(0, 0, -1, DollLean));
	auto Axis = [&Q](float X, float Y, float Z)
	{
		ei::hud::quatRotate(Q, X, Y, Z);
		return FVector(Z, X, -Y);
	};
	const FMatrix Turn(Axis(1, 0, 0), Axis(0, -1, 0), Axis(0, 0, 1), FVector::ZeroVector);
	const FQuat Rot(Turn);
	const auto TorsoBox = [&](bool bTorso)
	{
		const TArray<FString> Names = CampDoll.Figure->PartNames();
		const auto& Drawn = CampDoll.Figure->Parts();  // the pose as it is now
		FBox Box(ForceInit);
		for (int32 I = 0; I < Drawn.Num(); ++I)
		{
			const UStaticMeshComponent* P = Drawn[I];
			const bool bPart = !bTorso || (Names.IsValidIndex(I) && (Names[I] == TEXT("hp") || Names[I] == TEXT("bd")));
			if (bPart && P && P->IsVisible()) Box += P->CalcBounds(P->GetComponentTransform()).GetBox();
		}
		return Box;
	};
	// GitHub #329: the idles the doll cycles through (CycleDollIdle) keep this pivot, so a change of idle does not move
	// the feet; a build with another weapon's idle measures it again.
	CycleDollIdle(CampDoll);
	if (!CampDoll.bPivot)
	{
		// GitHub #276 (#133 again): the doll turns about its torso, the hips and body parts ("hp", "bd"; every drawn
		// part when a figure has neither), not the box of every drawn part: that took in the weapon held out, and
		// some idle variants (cidle02, 10, 11, 12 ...) swung round a point beside the body.
		// CL-570: the torso's middle over the whole idle, measured once for each idle, and the feet stay where they
		// stand. Measured on the pose of each frame instead, the doll was held by its hips, so the idle's weight
		// shifts slid its legs across the pedestal: cidle02 moves the hips 17 cm in its first second, and every
		// opening of the character screen starts the idle anew. The figure sways on planted feet, as in Godot
		// (paperdoll.gd _camp_transform) and the original.
		CampDoll.bPivot = true;
		CampDoll.PivotClip = CampDoll.Figure->CurrentClip();
		CampDoll.Figure->SetWorldTransform(FTransform::Identity);
		const auto& Measure = TorsoBox;
		const FString Clip = CampDoll.Figure->CurrentClip();
		const float Now = CampDoll.Figure->ClipTime(), Length = CampDoll.Figure->ClipLength();
		const float Rate = CampDoll.Figure->ClipRate();  // the samples leave the clip playing at its own speed (CursedLands.Camp.DollContinuity)
		const int32 Samples = !Clip.IsEmpty() && Length > 0.0f ? ei::camp::DollPivotSamples : 1;
		FVector2D Sum(0, 0);
		int32 Measured = 0;
		for (int32 S = 0; S < Samples; ++S)
		{
			if (Samples > 1) CampDoll.Figure->Resume(Clip, Rate, Length * float(S) / float(Samples));
			FBox Box = Measure(true);
			if (!Box.IsValid) Box = Measure(false);
			if (!Box.IsValid) continue;
			Sum += FVector2D(Box.GetCenter().X, Box.GetCenter().Y);
			++Measured;
		}
		if (Samples > 1) CampDoll.Figure->Resume(Clip, Rate, Now);
		const FVector2D Mean = Measured ? Sum / double(Measured) : FVector2D::ZeroVector;
		CampDoll.Pivot = FVector(Mean.X, Mean.Y, 0.0);
		DollPivotCm = Mean.Size();
	}
	// The idle's mean torso on the pedestal's point at every angle (GitHub #276): the feet are planted while the doll
	// stands and go round that fixed middle when it turns, a function of the angle alone, as paperdoll.gd
	// _camp_transform. GitHub #328: a turn went round the torso as it stood in that frame; the idle's sway moved that
	// point between the steps of a turn, so the steps did not cancel over a full circle and every circle carried the
	// feet further, until the doll stood beside the pedestal and out of the frame.
	CampDoll.Feet = ToStage(ei::camp::dollPoint()) - Rot.RotateVector(CampDoll.Pivot * ei::camp::DollScale);
	const FVector Stage = CampDoll.Feet;
	CampDoll.Figure->SetWorldTransform(FTransform(Rot, Stage, FVector(ei::camp::DollScale)));
	Aim(CampDoll.Capture, CampDoll.Target, ei::camp::DollRect, CampDoll.K);
	// -EIDollTrack (CL-570): the first placements after each build, the pivot and the figure origin (its feet).
	static const bool bTrack = FParse::Param(FCommandLine::Get(), TEXT("EIDollTrack"));
	if (bTrack)
	{
		static int32 TrackBuild = -1, TrackN = 0;
		if (TrackBuild != DollsBuilt) { TrackBuild = DollsBuilt; TrackN = 0; }
		if (TrackN++ < 120)
			UE_LOG(LogTemp, Display, TEXT("EIDollTrack build=%d n=%d real=%.3f t=%.3f clip=%s pivot=%.2f,%.2f feet=%.2f,%.2f,%.2f"), DollsBuilt, TrackN,
				FPlatformTime::Seconds(), CampDoll.Figure->ClipTime(), *CampDoll.Clip, CampDoll.Pivot.X, CampDoll.Pivot.Y, Stage.X, Stage.Y, Stage.Z);
	}
}

void AEIPortraits::ReleaseDoll()
{
    CampCharacterSubject.Reset();
	ReleaseView(CampDoll);
	CampDollSubject.Reset();
	DollKey.Reset();
	DollClip.Reset();
}

UMaterialInstanceDynamic* AEIPortraits::Board(const FString& Key, const FString& Model, const FString& Skin, const FString& Labels,
	const TArray<FString>& Parts, float Angle, const FVector& At, float K, const FString& Prototype, float Yaw, bool bIdle,
	const TArray<FString>* Armors, const TArray<FString>* Weapons)
{
	FString Look = Model + TEXT("|") + Skin + TEXT("|") + Labels + TEXT("|") + FString::Join(Parts, TEXT(",")) + TEXT("|") + Prototype;
	if (Armors) Look += TEXT("|a:") + FString::Join(*Armors, TEXT(","));
	if (Weapons) Look += TEXT("|w:") + FString::Join(*Weapons, TEXT(","));
	FDollView& V = Boards.FindOrAdd(Key);
	if (V.Key != Look)
	{
		ReleaseView(V);
		UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
		UEIFigureComponent* F = NewObject<UEIFigureComponent>(this);
		F->SetupAttachment(RootComponent);
		F->RegisterComponent();
		// The game is paused under the Esc menu: the signpost keeps moving.
		F->SetTickableWhenPaused(true);
		UEIGameDataSubsystem* GearData = Prototype.IsEmpty() ? nullptr : UEIGameDataSubsystem::Get(this);
		// CL-536: a wiki/ figure's prototype is the browsed campaign's (UnitStats reads it there).
		const FString StatsPrototype = GearData && GearData->AssetPrefix(Model) == UEIGameDataSubsystem::WikiAssetPrefix
			? UEIGameDataSubsystem::WikiAssetPrefix + Prototype : Prototype;
		const FEIUnitStats Worn = GearData ? GearData->UnitStats(StatsPrototype, true) : FEIUnitStats();
		if (!Base || !(GearData ? F->SetupGear(Model, Prototype, Skin, Worn.bFound ? Worn.Complexion : FVector(0.5), TArray<FString>(), Armors, Weapons)
			: F->Setup(Model, Skin, FVector(0.5), TArray<FString>())))
		{
			F->DestroyComponent();
			Boards.Remove(Key);
			return nullptr;
		}
		// Texture group 2 is a menu board's labels sheet (InterfaceBoard). A unit's own group-2 parts keep their gear
		// textures: the wiki views pass no labels, and the empty name gave them the untextured grey (CL-228).
		BoardLabelParts = Labels.IsEmpty() ? 0 : F->SetGroupTexture(2, Labels);
		BoardPartsShown = F->ShowOnlyParts(Parts);
		if (bIdle)
		{
			// model.act("idle"), code_for: a fresh model stands relaxed if it can, else ready, with the
			// held weapon's bits. A bare figure without an idle loops its first authored clip (Paperdoll.show_info).
			UEIGameDataSubsystem* IdleData = UEIGameDataSubsystem::Get(this);
			const int32 IdleBit = int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*F->WeaponType())));
			FString Picked = IdleData ? IdleData->PickClip(F->Template(), TEXT("idle"), int32(ei::anim::ST_NEUTRAL), IdleBit) : FString();
			if (Picked.IsEmpty() && IdleData) Picked = IdleData->PickClip(F->Template(), TEXT("idle"), int32(ei::anim::ST_ATTACK), IdleBit);
			V.Clip = Picked.IsEmpty() ? F->FindClip({TEXT("cidle"), TEXT("cidle01"), TEXT("")}) : Picked;
			F->Play(V.Clip, 1.0f, 0.0f, true);
			V.FrameFits = 3;
			V.FrameDistance = 0;
		}
		V.Figure = F;
		V.Key = Look;
		TArray<USceneComponent*> Meshes;
		F->GetChildrenComponents(true, Meshes);
		for (USceneComponent* P : Meshes)
		{
			if (UMeshComponent* M = Cast<UMeshComponent>(P))
			{
				for (int32 Slot = 0; Slot < M->GetNumMaterials(); ++Slot)
				{
					M->SetMaterial(Slot, Unlit(M->GetMaterial(Slot)));
				}
				M->SetCastShadow(false);
				M->SetVisibleInSceneCaptureOnly(true);
				if (!V.Capture)
				{
					V.Capture = NewCapture(M, V.Target);
				}
				else
				{
					V.Capture->ShowOnlyComponents.Add(M);
				}
			}
		}
		if (!V.Capture)
		{
			ReleaseView(V);
			Boards.Remove(Key);
			return nullptr;
		}
		V.Material = UMaterialInstanceDynamic::Create(Base, this);
		V.Material->SetTextureParameterValue(TEXT("Tex"), V.Target);
		Keep.Append({V.Figure, V.Capture, V.Target, V.Material});
		V.K = -1.0f;
		++BoardsBuilt;
	}
	if (Angle != V.Angle || At != V.At || K != V.K || Yaw != V.Yaw)
	{
		V.Angle = Angle;
		V.At = At;
		V.K = K;
		V.Yaw = Yaw;
		PlaceBoard(V);
	}
	V.Capture->CaptureSceneDeferred();
	++Captures;
	++BoardCaptures;
	return V.Material;
}

void AEIPortraits::PlaceBoard(FDollView& V)
{
	// InterfaceBoard.place: the figure turned Angle about the view x axis (the
	// EI local axes, Unreal x, -y, z) at the screen point's camera position.
	// Basis(RIGHT, -(angle - pi / 2)): past a quarter turn the top leans away from the viewer.
	const ei::hud::Quat Q = ei::hud::quatAxis(1.0f, 0.0f, 0.0f, PI - V.Angle);
	auto Axis = [&Q](float X, float Y, float Z)
	{
		ei::hud::quatRotate(Q, X, Y, Z);
		return FVector(Z, X, -Y);
	};
	const FMatrix Turn(Axis(1, 0, 0), Axis(0, -1, 0), Axis(0, 0, 1), FVector::ZeroVector);
	const ei::hud::CamPoint P = ei::hud::interfacePoint(float(V.At.X), float(V.At.Y), float(V.At.Z));
	const FVector Stage(0.0, 0.0, BoardStageCm);
	// Paperdoll.turn_by: a positive angle takes the front towards the screen's right.
	V.Figure->SetWorldTransform(FTransform(FQuat(Turn) * FQuat(FVector::UpVector, -V.Yaw), ToStage(P) + Stage, FVector::OneVector));
	// CL-227: a board framed to its own box (FrameBoard: the wiki views) keeps FrameBoard's target and camera. Aiming it
	// here resized the target to the 800 x 600 interface frame on every turn and FrameBoard sized it back in the same
	// paint, so each drag step made the render target anew and the preview blinked.
	if (V.FrameDistance == 0)
	{
		Aim(V.Capture, V.Target, ei::hud::Rect{0.0f, 0.0f, 800.0f, 600.0f}, V.K, Stage);
	}
}

UEIFigureComponent* AEIPortraits::BoardFigure(const FString& Key) const
{
	const FDollView* V = Boards.Find(Key);
	return V ? V->Figure : nullptr;
}

void AEIPortraits::FrameBoard(const FString& Key, FIntPoint Pixels, float Zoom, bool bDoll, bool bRefit)
{
	FDollView* Found = Boards.Find(Key);
	if (!Found || !Found->Figure || !Found->Capture || !Found->Target) return;
	FDollView& V = *Found;
	const int32 W = FMath::Max(8, Pixels.X), H = FMath::Max(8, Pixels.Y);
	if (V.Target->SizeX != W || V.Target->SizeY != H)
	{
		V.Target->InitAutoFormat(W, H);
		V.Target->UpdateResourceImmediate(true);
		++TargetResizes;
	}
	const double Aspect = double(W) / double(H);
	const double Tangent = FMath::Tan(FMath::DegreesToRadians(15.0));
	if (bRefit || V.FrameFits > 0 || V.FrameDistance == 0)
	{
		V.FrameFits = FMath::Max(0, V.FrameFits - 1);
		FBox Whole(ForceInit);
		TArray<USceneComponent*> Meshes;
		V.Figure->GetChildrenComponents(true, Meshes);
		for (const USceneComponent* Mesh : Meshes) if (Mesh) Whole += Mesh->Bounds.GetBox();
		if (Whole.IsValid)
		{
			// The capture looks along +x with +y on the right: Godot's box.size is (y, z, x) here.
			const FVector Size = Whole.GetSize();
			V.FrameCentre = Whole.GetCenter();
			V.FrameDistance = bDoll ? Size.Z * .5 / Tangent * 1.15
				: FMath::Max(Size.Z, Size.Y / FMath::Max(Aspect, .1)) * .5 / Tangent * 1.15 + Size.X * .5;
		}
	}
	V.Capture->bUseCustomProjectionMatrix = false;
	V.Capture->ProjectionType = ECameraProjectionMode::Perspective;
	V.Capture->FOVAngle = float(FMath::RadiansToDegrees(2.0 * FMath::Atan(Tangent * Aspect)));
	V.Capture->SetWorldLocationAndRotation(V.FrameCentre - FVector(V.FrameDistance * Zoom, 0, 0), FRotator::ZeroRotator);
}

UMaterialInstanceDynamic* AEIPortraits::AllodFigure(const FString& Key, const TArray<TPair<FString, FString>>& Figures, FIntPoint Pixels, float Angle, float Zoom)
{
	FString Look;
	for (const TPair<FString, FString>& Row : Figures) Look += Row.Key + TEXT("|") + Row.Value + TEXT(";");
	FDollView& V = Boards.FindOrAdd(Key);
	if (V.Key != Look)
	{
		ReleaseView(V);
		UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
		for (const TPair<FString, FString>& Row : Figures)
		{
			UEIFigureComponent* F = NewObject<UEIFigureComponent>(this);
			F->SetupAttachment(V.Figure ? static_cast<USceneComponent*>(V.Figure) : RootComponent.Get());
			F->RegisterComponent();
			F->SetTickableWhenPaused(true);
			// WikiScenePreview._add_figure: a figure the world does not know is left out.
			if (!Base || !F->Setup(Row.Key, Row.Value, FVector(0.5), TArray<FString>()))
			{
				F->DestroyComponent();
				continue;
			}
			if (!V.Figure) V.Figure = F;
			TArray<USceneComponent*> Parts;
			F->GetChildrenComponents(true, Parts);
			for (USceneComponent* P : Parts)
				if (UMeshComponent* M = Cast<UMeshComponent>(P))
				{
					for (int32 Slot = 0; Slot < M->GetNumMaterials(); ++Slot) M->SetMaterial(Slot, Unlit(M->GetMaterial(Slot)));
					M->SetCastShadow(false);
					M->SetVisibleInSceneCaptureOnly(true);
					if (!V.Capture) V.Capture = NewCapture(M, V.Target);
					else V.Capture->ShowOnlyComponents.Add(M);
				}
			Keep.Add(F);
		}
		if (!V.Figure || !V.Capture)
		{
			ReleaseView(V);
			Boards.Remove(Key);
			return nullptr;
		}
		V.Figure->SetWorldLocationAndRotation(GetActorLocation() + FVector(0, 0, BoardStageCm), FRotator::ZeroRotator);
		V.Material = UMaterialInstanceDynamic::Create(Base, this);
		V.Material->SetTextureParameterValue(TEXT("Tex"), V.Target);
		Keep.Append({V.Capture, V.Target, V.Material});
		V.Key = Look;
		V.Angle = 0.0f;
		V.K = 1.0f;
		V.bFrameMoved = false;
		V.FrameDistance = 0;
		++BoardsBuilt;
	}
	if (V.FrameDistance == 0)
	{
		FBox Whole(ForceInit);
		TArray<USceneComponent*> Meshes;
		V.Figure->GetChildrenComponents(true, Meshes);
		for (const USceneComponent* Mesh : Meshes) if (const UMeshComponent* M = Cast<UMeshComponent>(Mesh)) Whole += M->Bounds.GetBox();
		if (!Whole.IsValid) return nullptr;
		V.FrameCentre = Whole.GetCenter();
		V.FrameSize = Whole.GetSize();
		V.FrameDistance = FMath::Max(V.FrameSize.Size() * 2.0, 1.0);
	}
	if (Angle != V.Angle || Zoom != V.K)
	{
		V.Angle = Angle;
		V.K = Zoom;
		V.bFrameMoved = true;
	}
	const int32 W = FMath::Max(8, Pixels.X), H = FMath::Max(8, Pixels.Y);
	if (V.Target->SizeX != W || V.Target->SizeY != H)
	{
		V.Target->InitAutoFormat(W, H);
		V.Target->UpdateResourceImmediate(true);
		++TargetResizes;
	}
	// WikiScenePreview._update: from above and in front, the whole box in the view. Godot's (x, y, z) is (x, z, y) here.
	const FVector Towards = FVector(FMath::Sin(Angle) * .5, FMath::Cos(Angle) * .5, .85).GetSafeNormal();
	const FVector Eye = V.FrameCentre + Towards * V.FrameDistance * Zoom;
	const FRotationMatrix View = FRotationMatrix(FRotationMatrix::MakeFromXZ(-Towards, FVector::UpVector).Rotator());
	const FVector Right = View.GetScaledAxis(EAxis::Y), Up = View.GetScaledAxis(EAxis::Z);
	const FVector Low = V.FrameCentre - V.FrameSize * .5;
	FVector2D Least(DBL_MAX, DBL_MAX), Most(-DBL_MAX, -DBL_MAX);
	for (int32 Corner = 0; Corner < 8; ++Corner)
	{
		const FVector Point = Low + V.FrameSize * FVector(Corner & 1, (Corner >> 1) & 1, (Corner >> 2) & 1);
		const FVector2D Screen(FVector::DotProduct(Point - Eye, Right), FVector::DotProduct(Point - Eye, Up));
		Least = FVector2D(FMath::Min(Least.X, Screen.X), FMath::Min(Least.Y, Screen.Y));
		Most = FVector2D(FMath::Max(Most.X, Screen.X), FMath::Max(Most.Y, Screen.Y));
	}
	const double Real = double(W) / double(H);
	const double Aspect = Real;
	const double Height = FMath::Max(Most.Y - Least.Y, (Most.X - Least.X) / FMath::Max(Aspect, .1)) * 1.12 * Zoom;
	V.Capture->bUseCustomProjectionMatrix = false;
	V.Capture->ProjectionType = ECameraProjectionMode::Orthographic;
	V.Capture->OrthoWidth = float(Height * Real);
	V.Capture->SetWorldLocationAndRotation(Eye, View.Rotator());
	V.Capture->CaptureSceneDeferred();
	++Captures;
	++BoardCaptures;
	return V.Material;
}

void AEIPortraits::ReleaseBoard(const FString& Key)
{
	if (FDollView* V = Boards.Find(Key))
	{
		ReleaseView(*V);
		Boards.Remove(Key);
	}
}

UMaterialInstanceDynamic* AEIPortraits::PanelFigure(AEIUnit* Unit, float K, float Shade)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Unit || !Unit->Figure || !Data || !Data->IsOpen())
	{
		ReleasePanelFigure();
		return nullptr;
	}
	return CapturePanelFigure(DollLook(Unit), Unit->Figure, nullptr, Unit->Stats.InfoScale, Unit->Stats.Altitude, K, Shade,
		[&] { return BuildDoll(PanelDoll, Unit, 1.0f); });
}

UMaterialInstanceDynamic* AEIPortraits::CapturePanelFigure(const FString& Key, const UEIFigureComponent* From,
	const ei::unitview::Record* View, float Info, float Altitude, float K, float Shade, TFunctionRef<bool()> Build)
{
	if (Key != PanelDoll.Key || (PanelDoll.Figure && PanelDoll.bLit != LitDolls()))
	{
		ReleasePanelFigure();
		if (!Build()) return nullptr;
		PanelKey = PanelDoll.Key;
		++PanelFiguresBuilt;
		PanelDoll.K = -1.0f;
	}
	// follow_pose (Paperdoll._sync_pose): the unit's drawn pose itself, every part, each frame: a strike while
	// walking under direct control, the legs' own gait, the cross-fades. The clip and its time alone, re-synced at
	// 0.1 s, showed neither the hits nor the steps. A doll of another model falls back to the clip.
	if (PanelDoll.Figure->CopyPoseFrom(From))
	{
		++PanelPoseCopies;
		// Paperdoll._sync_pose also copies the wound layers and the cut parts.
		PanelDoll.Figure->SetWounds(From->WoundLevelsShown());
		if (PanelDoll.Figure->SeveredMask() != From->SeveredMask()) PanelDoll.Figure->SetSevered(From->SeveredMask(), false);
		PanelDoll.Figure->CopySpeechFrom(From);  // copy_speech_from: the lips move with its unit's
	}
	else
	{
		if (From && !From->CurrentClip().IsEmpty() && (PanelDoll.Figure->CurrentClip() != From->CurrentClip()
			|| FMath::Abs(PanelDoll.Figure->ClipTime() - From->ClipTime()) > 0.1f))
		{
			PanelDoll.Figure->Resume(From->CurrentClip(), From->ClipRate(), From->ClipTime());
		}
		PanelDoll.Figure->SetSpeaking(false);
		if (View)
		{
			const int32 Severed = EIUnitView::ApplyWoundLevels(*View, *PanelDoll.Figure);
			PanelDoll.Figure->SetSevered(Severed, false);
		}
	}
	PanelClip = PanelDoll.Figure->FollowsPose() ? From->CurrentClip() : PanelDoll.Figure->CurrentClip();
	if (K != PanelDoll.K || Info != PanelViewInfo || Altitude != PanelViewAltitude)
	{
		PanelDoll.K = K;
		PanelViewInfo = Info;
		PanelViewAltitude = Altitude;
		PlacePanelFigureValues(Info, Altitude);
	}
	PanelDoll.Material->SetScalarParameterValue(TEXT("Shade"), Shade);
	LightDoll(PanelDoll);
	PanelDoll.Capture->CaptureSceneDeferred();
	++Captures;
	++PanelCaptures;
	return PanelDoll.Material;
}

void AEIPortraits::PlacePanelFigureValues(float Info,float Altitude)
{
	const ei::hud::Quat Q = ei::hud::panelFigureTurn();
	auto Axis = [&Q](float X, float Y, float Z)
	{
		ei::hud::quatRotate(Q, X, Y, Z);
		return FVector(Z, X, -Y);
	};
	const FMatrix Turn(Axis(1, 0, 0), Axis(0, -1, 0), Axis(0, 0, 1), FVector::ZeroVector);
	PanelDoll.Figure->SetWorldTransform(FTransform(FQuat(Turn), ToStage(ei::hud::panelFigurePoint(Info, Altitude)),
		FVector(ei::hud::panelFigureScale(Info))));
	Aim(PanelDoll.Capture, PanelDoll.Target, ei::hud::PanelFigure, PanelDoll.K);
}

void AEIPortraits::ReleasePanelFigure()
{
	ReleaseView(PanelDoll);
	PanelKey.Reset();
	PanelClip.Reset();
}


UMaterialInstanceDynamic* AEIPortraits::PanelFigureView(AActor* Subject,const ei::unitview::Record& View,const UEIFigureComponent* Pose,float K,float Shade)
{
    if(!Subject || !ei::unitview::valid(View) || !View.hasPanelScale)
    {ReleasePanelFigure();return nullptr;}
    const auto& Look=View.appearance;
    FString Key=FString::Printf(TEXT("view|%s|%s|%s|%g,%g,%g|%d,%d"),UTF8_TO_TCHAR(Look.model.c_str()),UTF8_TO_TCHAR(Look.prototype.c_str()),
        UTF8_TO_TCHAR(Look.texture.c_str()),Look.complexion[0],Look.complexion[1],Look.complexion[2],Look.ownArmors,Look.ownWeapons);
    const auto AppendLook = [&Key](const std::vector<std::string>& Values, bool bEquipment)
    {
        Key += TEXT("|");
        for (const auto& Value : Values)
        {
            // Durability and spent charges arrive from the host during play and do not change the drawn outfit.
            const auto Visible = bEquipment ? ei::shops::unworn(Value) : Value;
            Key += FString::Printf(TEXT("%d:%s;"), int32(Visible.size()), UTF8_TO_TCHAR(Visible.c_str()));
        }
    };
    AppendLook(Look.parts, false);
    AppendLook(Look.armors, true);
    AppendLook(Look.weapons, true);
    return CapturePanelFigure(Key, Pose, &View, View.infoScale, View.altitude, K, Shade,
        [&] { return BuildDollAppearance(PanelDoll, View, Key, 1.0f); });
}

UMaterialInterface* AEIPortraits::SlotSkin(UMaterialInterface* Lit, bool bBust, bool bFace)
{
	// The Wisp's unlit glow uses the soft alpha of its original atlas.
	// A masked portrait material clips every pixel of that atlas.
	if (Lit && Lit->GetMaterial() == UEIGameDataSubsystem::LoadBase(EIUnreal::FigureWispPath)) return Lit;
	TMap<UMaterialInterface*, TObjectPtr<UMaterialInstanceDynamic>>& Cache = bBust ? BustSkins : SlotSkins;
	if (!bFace) if (TObjectPtr<UMaterialInstanceDynamic>* Found = Cache.Find(Lit)) return *Found;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureSlot.M_EIFigureSlot"));
	if (!Lit || !Base) return Unlit(Lit);
	UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, this);
	UTexture* Tex = nullptr;
	if (Lit->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex) && Tex)
	{
		M->SetTextureParameterValue(TEXT("Tex"), Tex);
		M->SetTextureParameterValue(TEXT("Smile"), Tex);
		M->SetTextureParameterValue(TEXT("Frown"), Tex);
	}
	float Sharp = 0.0f;
	if (Lit->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Sharp")), Sharp)) M->SetScalarParameterValue(TEXT("Sharp"), Sharp);
	FLinearColor Tint;
	if (Lit->GetVectorParameterValue(FHashedMaterialParameterInfo(TEXT("Tint")), Tint)) M->SetVectorParameterValue(TEXT("Tint"), Tint);
	const ei::arena::ui::FigureLighting L = ei::arena::ui::figureLighting(bBust, bFace);
	M->SetVectorParameterValue(TEXT("Ambient"), FLinearColor(float(L.ambient), float(L.ambient), float(L.ambient)));
	M->SetVectorParameterValue(TEXT("Key"), FLinearColor(float(L.key), float(L.key), float(L.key)));
	M->SetVectorParameterValue(TEXT("L"), FLinearColor(float(L.towards.x), float(L.towards.y), float(L.towards.z)));
	Keep.Add(M);
	if (!bFace) Cache.Add(Lit, M);
	return M;
}

void AEIPortraits::SlotBust(const FString& Key, const FQuat& HeadAxes, float Smile, float Frown)
{
	FSlotView* V = SlotViews.Find(Key);
	if (!V || !V->Figure || !V->bBust) return;
	V->Figure->SetHeadTurn(V->FitFrames > 0 ? FQuat::Identity : HeadAxes);
	if (V->FaceSkin) V->FaceSkin->SetVectorParameterValue(TEXT("Weights"), FLinearColor(Smile, Frown, 0.0f, 0.0f));
}

bool AEIPortraits::BuildSlot(FSlotView& V, AEIUnit* Look, bool bBust)
{
	const FEIUnitSpawn& Spawn = Look->SpawnRecord;
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIPortrait.M_EIPortrait"));
	UEIFigureComponent* F = NewObject<UEIFigureComponent>(this);
	F->SetupAttachment(RootComponent);
	F->RegisterComponent();
	F->SetTickableWhenPaused(true);
	F->bPreserveFace = bBust;
	// ArenaCommanderPortrait: native clothing, no helmet or weapons in the close crop.
	F->bPeacefulGear = bBust;
	F->SkinOverride = Spawn.Skin;  // GitHub #311
	F->LookRace = Spawn.LookRace;  // CL-548
	if (!Base || !F->SetupGear(Spawn.Template, Spawn.Prototype, Spawn.Texture, Spawn.Complexion, Spawn.Parts, bBust ? nullptr : &Look->Armors, bBust ? nullptr : &Look->Weapons))
	{
		F->DestroyComponent();
		return false;
	}
	V.Figure = F;
	V.Key = DollLook(Look) + (bBust ? TEXT("|bust") : TEXT(""));
	V.Clip = F->FindClip({TEXT("cidle"), TEXT("cidle01"), TEXT("")});
	// The bust's torso holds its neutral pose: a full-body gesture would cross the face.
	F->Play(V.Clip, bBust ? 0.0f : 1.0f, 0.0f, true);
	TArray<USceneComponent*> Parts;
	F->GetChildrenComponents(true, Parts);
	for (USceneComponent* P : Parts)
		if (UMeshComponent* M = Cast<UMeshComponent>(P))
		{
			const bool bFace = bBust && M == F->DetailHeadPart();
			for (int32 Slot = 0; Slot < M->GetNumMaterials(); ++Slot)
			{
				UMaterialInterface* Skin = SlotSkin(M->GetMaterial(Slot), bBust, bFace);
				M->SetMaterial(Slot, Skin);
				if (bFace)
					if (auto* Own = Cast<UMaterialInstanceDynamic>(Skin); Own && !BustSkins.FindKey(Own)) V.FaceSkins.AddUnique(Own);
			}
			if (bFace)
			{
				// _apply_expression's textures: the face's "a" (smile) and "b" (frown) paintings.
				V.FaceSkin = Cast<UMaterialInstanceDynamic>(M->GetMaterial(0));
				UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
				if (V.FaceSkin && Data && !F->DetailFaceTexture.IsEmpty())
					for (const TCHAR* Which : {TEXT("a"), TEXT("b")})
					{
						const FString Name = F->DetailFaceTexture + Which;
						if (!Data->AssetGame(F->Template()).loadImage(TCHAR_TO_UTF8(*Name)).valid()) continue;
						UMaterialInstanceDynamic* Painting = Data->FigureMaterial(F->DetailFacePrefix + Name);
						UTexture* Tex = nullptr;
						if (Painting && Painting->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex) && Tex)
							V.FaceSkin->SetTextureParameterValue(Which[0] == TEXT('a') ? TEXT("Smile") : TEXT("Frown"), Tex);
					}
			}
			M->SetCastShadow(false);
			M->SetVisibleInSceneCaptureOnly(true);
			if (!V.Capture) V.Capture = NewCapture(M, V.Target);
			else V.Capture->ShowOnlyComponents.Add(M);
		}
	if (!V.Capture)
	{
		ReleaseSlot(V);
		return false;
	}
	// CL-823: UE 5.8 uses an eight-bit view mask for dynamic meshes. The board
	// occupies bit zero. Draw morphing portraits (procedural meshes) before
	// static ones, with a separate pass for any that cannot fit in the mask.
	if (V.Capture->bRenderInMainRenderer && F->MorphPartCount() > 0)
	{
		int32 OtherMorphViews = 0;
		for (const auto& Entry : SlotViews)
		{
			const FSlotView& Other = Entry.Value;
			if (&Other != &V && Other.Capture && Other.Capture->bRenderInMainRenderer &&
				Other.Figure && Other.Figure->MorphPartCount() > 0)
				++OtherMorphViews;
		}
		if (OtherMorphViews < 7) V.Capture->SetCaptureSortPriority(2);
		else V.Capture->bRenderInMainRenderer = false;
	}

	V.Material = UMaterialInstanceDynamic::Create(Base, this);
	V.Material->SetTextureParameterValue(TEXT("Tex"), V.Target);
	Keep.Append({V.Figure, V.Capture, V.Target, V.Material});
	V.bBust = bBust;
	V.FitFrames = 45;
	V.FitDistance = 0;
	++SlotFiguresBuilt;
	return true;
}

void AEIPortraits::FitSlot(FSlotView& V)
{
	const FVector2D Size(FMath::Max(1, V.Pixels.X), FMath::Max(1, V.Pixels.Y));
	const double Aspect = Size.X / Size.Y;
	FBox Whole(ForceInit);
	TArray<USceneComponent*> Meshes;
	V.Figure->GetChildrenComponents(true, Meshes);
	for (const USceneComponent* Mesh : Meshes) if (Mesh) Whole += Mesh->Bounds.GetBox();
	if (!Whole.IsValid) return;
	V.Capture->bUseCustomProjectionMatrix = false;
	if (V.bBust)
	{
		// ArenaCommanderPortrait._process: head, neck and collarbones, with room above
		// the hair; extra width shows the left shoulder, the head stays at the right.
		FBox Head(ForceInit);
		if (!V.Figure->PartBounds(TEXT("hd"), Head)) Head = FBox(Whole.Max - FVector(Whole.GetSize().X, Whole.GetSize().Y, Whole.GetSize().Z * .25), Whole.Max);
		const double Height = Head.GetSize().Z * 1.35;
		const FVector Centre = Head.GetCenter() - FVector(0, 0, Head.GetSize().Z * .10);
		const double Across = Height * Aspect;
		const double Shift = Height * FMath::Max(0.0, Size.X - Size.Y) / (2.0 * Size.Y);
		V.Capture->ProjectionType = ECameraProjectionMode::Orthographic;
		V.Capture->OrthoWidth = float(Across);
		const FVector Eye = Centre + FVector(-Shift, 500, 0);
		V.Capture->SetWorldLocationAndRotation(Eye, FRotationMatrix::MakeFromX(FVector(0, -1, 0)).Rotator());
		return;
	}
	// WikiPreview._fit_creature: all shown meshes, 30 degrees, the frame only grows.
	if (V.FitDistance == 0) V.FitCentre = Whole.GetCenter();
	const double RadiusY = FMath::Max(FMath::Abs(Whole.Min.Z - V.FitCentre.Z), FMath::Abs(Whole.Max.Z - V.FitCentre.Z));
	const double RadiusX = FMath::Max(FMath::Abs(Whole.Min.X - V.FitCentre.X), FMath::Abs(Whole.Max.X - V.FitCentre.X));
	const double Tangent = FMath::Tan(FMath::DegreesToRadians(15.0));
	const double Fit = FMath::Max(RadiusY, RadiusX / FMath::Max(Aspect, .1)) / Tangent;
	V.FitDistance = FMath::Max(V.FitDistance, Fit * 1.12 + FMath::Max(0.0, Whole.Max.Y - V.FitCentre.Y));
	V.Capture->ProjectionType = ECameraProjectionMode::Perspective;
	V.Capture->FOVAngle = float(FMath::RadiansToDegrees(2.0 * FMath::Atan(Tangent * Aspect)));
	V.Capture->SetWorldLocationAndRotation(V.FitCentre + FVector(0, V.FitDistance, 0), FRotationMatrix::MakeFromX(FVector(0, -1, 0)).Rotator());
}

namespace
{
// Load audit LDP (owner's choice, 2026-11-23): a slot portrait's idle clip is captured 20 times a second, each slot
// at its own offset, instead of on every paint (about 10-15 scene captures a frame on a full shop). A new, resized,
// turned or re-glowed portrait, and one still settling its frame, is captured at once. -EIPortraitEveryFrame: the
// earlier every-paint capture, for comparisons.
constexpr double SlotCaptureInterval = 1.0 / 20.0;
TMap<FString, double>& SlotCaptureDue()
{
	static TMap<FString, double> Due;
	return Due;
}
}

UMaterialInstanceDynamic* AEIPortraits::SlotFigure(const FString& Key, AEIUnit* Look, FIntPoint Pixels, float Turn, bool bBust,
	const FLinearColor& Glow)
{
	if (!Look) return nullptr;
	FSlotView& V = SlotViews.FindOrAdd(Key);
	bool bFresh = false;
	static const bool bSlotTrace = FParse::Param(FCommandLine::Get(), TEXT("EIPortraitTrace"));
	if (V.Key != DollLook(Look) + (bBust ? TEXT("|bust") : TEXT("")))
	{
		bFresh = true;
		if (bSlotTrace && !V.Key.IsEmpty())
			UE_LOG(LogTemp, Display, TEXT("EI slot clear: frame=%llu slot=%s why=look old=%s new=%s"), uint64(GFrameCounter), *Key, *V.Key,
				*(DollLook(Look) + (bBust ? TEXT("|bust") : TEXT(""))));
		ReleaseSlot(V);
		if (!BuildSlot(V, Look, bBust))
		{
			SlotViews.Remove(Key);
			return nullptr;
		}
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPortraitTrace")))
		{
			TArray<FString> Shown;
			const auto& Parts = V.Figure->Parts();
			for (int32 I = 0; I < Parts.Num(); ++I)
			{
				auto* Part = Parts[I].Get();
				if (Part && Part->IsVisible() && !Part->bHiddenInGame && Part->GetStaticMesh() &&
					V.Capture->ShowOnlyComponents.Contains(Part))
					Shown.Add(V.Figure->DrawnMeshName(I));
			}
			UE_LOG(LogTemp, Display, TEXT("EI slot figure: slot=%s prototype=%s meshes=%s"), *Key,
				*Look->SpawnRecord.Prototype, *FString::Join(Shown, TEXT(",")));
		}
		V.Pixels = FIntPoint::ZeroValue;
		V.Turn = Turn + 1000.f;
	}
	const bool Moved = V.Turn != Turn;
	const bool Resized = V.Pixels != Pixels;
	const bool bGlow = Glow != V.Glow || (Resized && Glow.A > 0.0f);
	if (bGlow)
	{
		V.Glow = Glow;
		// This UI material produces display values for Slate's NoGamma path.
		const FColor Color = Glow.ToFColor(true);
		V.Material->SetVectorParameterValue(TEXT("OfferGlow"), FLinearColor(Color.R / 255.f, Color.G / 255.f, Color.B / 255.f, Glow.A));
		V.Material->SetVectorParameterValue(TEXT("OfferGlowPixelSize"), FLinearColor(1.f / Pixels.X, 1.f / Pixels.Y, 0, 0));
	}
	if (Resized)
	{
		if (bSlotTrace && !bFresh)
			UE_LOG(LogTemp, Display, TEXT("EI slot clear: frame=%llu slot=%s why=size old=%dx%d new=%dx%d"), uint64(GFrameCounter), *Key,
				V.Pixels.X, V.Pixels.Y, Pixels.X, Pixels.Y);
		V.Pixels = Pixels;
		V.Target->InitAutoFormat(FMath::Max(8, Pixels.X), FMath::Max(8, Pixels.Y));
		V.Target->UpdateResourceImmediate(true);
		V.FitFrames = 45;
		V.FitDistance = 0;
	}
	if (Moved)
	{
		V.Turn = Turn;
		// Paperdoll.turn_by: a positive angle takes the front towards the screen's right.
		V.Figure->SetWorldLocationAndRotation(GetActorLocation() + FVector(0, 0, BoardStageCm), FRotator(0, -FMath::RadiansToDegrees(Turn), 0));
		V.FitFrames = 45;
		V.FitDistance = 0;
	}
	// The frame follows the pose until it has settled, then stays (_framed): a bust's turns move in it.
	const bool bFitting = V.FitFrames > 0;
	if (bFitting)
	{
		V.FitFrames = FMath::Max(0, V.FitFrames - 1);
		FitSlot(V);
	}
	static const bool bEveryFrame = FParse::Param(FCommandLine::Get(), TEXT("EIPortraitEveryFrame"));
	const double Now = FPlatformTime::Seconds();
	double& Due = SlotCaptureDue().FindOrAdd(Key, 0.0);
	if (bEveryFrame || bFresh || Moved || Resized || bGlow || bFitting || Now >= Due)
	{
		// The next one a full interval on, from this slot's own offset in it (its key's hash), so slots alternate.
		const double Offset = double(GetTypeHash(Key) % 1000u) / 1000.0 * SlotCaptureInterval;
		Due = (FMath::FloorToDouble((Now - Offset) / SlotCaptureInterval) + 1.0) * SlotCaptureInterval + Offset;
		V.Capture->CaptureSceneDeferred();
		++Captures;
		++SlotCaptures;
	}
	return V.Material;
}

void AEIPortraits::RetainSlotFigures(const TSet<FString>& Shown)
{
	for (auto It = SlotViews.CreateIterator(); It; ++It)
		if (!Shown.Contains(It.Key()))
		{
			static const bool bSlotTrace = FParse::Param(FCommandLine::Get(), TEXT("EIPortraitTrace"));
			if (bSlotTrace) UE_LOG(LogTemp, Display, TEXT("EI slot clear: frame=%llu slot=%s why=released"), uint64(GFrameCounter), *It.Key());
			ReleaseSlot(It.Value());
			It.RemoveCurrent();
		}
}

UMaterialInstanceDynamic* AEIPortraits::SlotItem(int32 Slot, const FString& Item, FIntPoint Pixels)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen() || !Data->Game().db) return nullptr;
	// The card is a small 800 x 600 frame of its own: k pixels a point, no margins.
	ei::talk::Frame Frame;
	Frame.k = FMath::Max(.1f, float(Pixels.Y) / 110.f);
	const ei::hud::Rect Cell{0.f, 0.f, float(Pixels.X) / Frame.k, 110.f};
	ei::hud::ItemPlace Place = ei::camp::slotPlace(Cell, false, Frame, true, ei::camp::bagKind(*Data->Game().db, TCHAR_TO_UTF8(*Item)));
	// ArenaRewardCard's WikiPreview: ItemView.fit_slot with no pixel scale.
	Place.orthographic = true;
	Place.view = Cell;
	Place.pixels = {0.f, 0.f, float(Pixels.X), float(Pixels.Y)};
	UMaterialInstanceDynamic* Shown = ItemView(Slot, Item, Place, Frame.k);
	// Three cards on a still screen: kept fresh while shown. A capture taken only in the first frames after
	// the screen appears could stay black for good, the figure's shape on an empty card.
	if (FItem* Card = Items.FindByPredicate([Slot](const FItem& X) { return X.Slot == Slot; })) Card->Fresh = FMath::Max(Card->Fresh, 2);
	return Shown;
}
