#include "EIRainSnow.h"
#include "EICoopBroadcast.h"
#include "EIGraphicsSettings.h"

#include "EIAudioSubsystem.h"
#include "EIGameMode.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/AudioComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_surface.h"
#include "EIGameData.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"
#include "EILightning.h"
#include "EIMapActor.h"
#include "EISkyDome.h"
#include "Misc/CommandLine.h"
#include "EIUnrealConvert.h"
#include "EIViewTangents.h"
#include "EIWindSubsystem.h"
#include "EIParticles.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"

namespace
{
const TCHAR* RainSnowPath = TEXT("/Game/EI/M_EIRainSnow.M_EIRainSnow");
// The original's countdown is a global, kept across zones.
int32 Countdown = 0;
// The world wind as the drops' drift per tick (EI metres): the remake's
// sway direction at its amplitude, about 2 m/s at full force.
constexpr float WindDrift = 0.12f;
}  // namespace

AEIRainSnow::AEIRainSnow()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;  // after the camera has moved
	// AUD-a12b089: the camera moves while the game is paused, and the drops and flakes are drawn round it (Tick
	// holds the storm's clock in a pause; rain_snow.gd sits under the always-processing presentation root).
	PrimaryActorTick.bTickEvenWhenPaused = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AEIRainSnow* AEIRainSnow::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
	{
		for (TActorIterator<AEIRainSnow> It(World); It; ++It)
		{
			return *It;
		}
	}
	return nullptr;
}

void AEIRainSnow::Setup(int32 InType, bool bInGameZone)
{
	Type = InType;
	bGameZone = bInGameZone;
	Build();
}

void AEIRainSnow::Force(int32 Mode)
{
	// Held: the host's chance no longer starts or stops it.
	bHeld = true;
	Host.state = Mode;
	ChangeFade = 0.0f;
	ei::weather::onEvent(View, Mode, 0.0f, float(Ticks));
	RainEvent(Mode);
	View.shown = Mode;
}

void AEIRainSnow::SetMenu()
{
	bHeld = true;
	bMenu = true;
}

void AEIRainSnow::SetMissionWeather(int32 Mode, float FadeTicks, int32 Delay)
{
	bMissionWeather = true;
	Countdown = FMath::Clamp(Delay, 0, 10);
	// The replicated target and its fade go through ShowWeather on both seats.
	// Repeating the active target renews the delay without restarting the fade.
	ShowWeather(Mode, FadeTicks);
	ChangeFade = FadeTicks;
}

int32 AEIRainSnow::WeatherDelay() const
{
	return FMath::Max(0, Countdown);
}

void AEIRainSnow::Precipitate(int32 Mode, float FadeTicks)
{
	++Changes;
	Host.state = Mode;
	ChangeFade = FadeTicks;
	ei::weather::onEvent(View, Mode, FadeTicks, float(Ticks) + Accumulator / TickSeconds);
	RainEvent(Mode);
}

void AEIRainSnow::RainEvent(int32 Mode)
{
	// 0x4e3fc0: a non-zero setting stops the old loop; rain starts a new one.
	const bool bWasOn = RainSound.on;
	if (ei::weather::onRainEvent(RainSound, Mode) || (bWasOn && !RainSound.on))
	{
		if (UAudioComponent* C = RainLoopComponent.Get())
		{
			C->Stop();
		}
		RainLoopComponent.Reset();
	}
	// A sound made before the world has begun play (a forced weather at zone setup) never starts; the tick
	// starts it on the first frame then.
	if (RainSound.on && !RainLoopComponent.IsValid() && GetWorld() && GetWorld()->HasBegunPlay())
	{
		StartRainLoop(0.0f);
	}
}

void AEIRainSnow::StartRainLoop(float Volume)
{
	// While the loop is on and nothing plays it (not begun yet, the audio not open, a stopped component), the
	// tick starts it again, at most once a second.
	RainLoopRetryAt = GetWorld() ? GetWorld()->GetRealTimeSeconds() + 1.0 : 0.0;
	if (UAudioComponent* C = UEIAudioSubsystem::RainLoop(this, Volume))
	{
		++RainLoopStarts;
		RainLoopComponent = C;
	}
}

void AEIRainSnow::UpdateRainLoop(float Now)
{
	RainLoopVolume = ei::weather::rainVolume(RainSound, View, Now);
	UAudioComponent* C = RainLoopComponent.Get();
	if (!RainSound.on)
	{
		if (C)
		{
			C->Stop();
		}
		RainLoopComponent.Reset();
		return;
	}
	if (!C || !C->IsPlaying())
	{
		RainLoopComponent.Reset();
		if (GetWorld() && GetWorld()->GetRealTimeSeconds() >= RainLoopRetryAt)
		{
			StartRainLoop(RainLoopVolume);
		}
		return;
	}
	C->SetVolumeMultiplier(FMath::Max(RainLoopVolume, 0.001f));
}

bool AEIRainSnow::RainLoopPlaying() const
{
	return RainLoopComponent.IsValid() && RainLoopComponent->IsPlaying();
}

void AEIRainSnow::EndPlay(const EEndPlayReason::Type Reason)
{
	if (UAudioComponent* C = RainLoopComponent.Get())
	{
		C->Stop();
	}
	RainLoopComponent.Reset();
	Super::EndPlay(Reason);
}

namespace
{
// AUD-1cb919c (Godot shares them across instances): the snow sway table and the drop grid do not depend on the
// zone, so every zone's rain uses one copy of each, built by the first and kept for the process (rooted).
UTexture2D* SharedCurves()
{
	static TWeakObjectPtr<UTexture2D> Shared;
	if (Shared.IsValid())
	{
		return Shared.Get();
	}
	// The snow sway curves (curve_coefficients): 128 segments x 5 rows of
	// cubic coefficients, read exactly (Load) by the vertex shader.
	const std::array<std::array<float, 512>, 5> C = ei::weather::snowCurves(1);
	UTexture2D* Curves = UTexture2D::CreateTransient(128, 5, PF_A32B32G32R32F);
	if (Curves)
	{
		Curves->SRGB = false;
		Curves->Filter = TF_Nearest;
		Curves->CompressionSettings = TC_HDR;
		FTexture2DMipMap& Mip = Curves->GetPlatformData()->Mips[0];
		float* Out = static_cast<float*>(Mip.BulkData.Lock(LOCK_READ_WRITE));
		for (int32 Row = 0; Row < 5; ++Row)
		{
			FMemory::Memcpy(Out + Row * 512, C[size_t(Row)].data(), 512 * sizeof(float));
		}
		Mip.BulkData.Unlock();
		Curves->UpdateResource();
		Curves->AddToRoot();
		Shared = Curves;
	}
	return Curves;
}

UStaticMesh* SharedGrid(UMaterialInterface* Material)
{
	static TWeakObjectPtr<UStaticMesh> Shared;
	if (Shared.IsValid())
	{
		return Shared.Get();
	}
	// 81 x 81 triangles in the original's order (rows by the y offset, far to
	// near): UV0 the cell offset, UV1.x the corner. The positions only give the
	// grid its bounds; the material moves every corner to its drop.
	std::vector<int32> Offsets;
	for (int32 I = 40; I > 0; --I)
	{
		Offsets.push_back(I);
		Offsets.push_back(-I);
	}
	Offsets.push_back(0);
	std::vector<ei::Vec3> Positions, Normals;
	std::vector<ei::Vec2> UV, UV1;
	std::vector<uint32_t> Indices;
	for (int32 Oy : Offsets)
	{
		for (int32 Ox : Offsets)
		{
			for (int32 K = 0; K < 3; ++K)
			{
				Indices.push_back(uint32_t(Positions.size()));
				Positions.push_back({Ox * 0.5f + (K == 1 ? 0.2f : 0.0f), Oy * 0.5f + (K == 2 ? 0.2f : 0.0f), 0.0f});
				Normals.push_back({0.0f, 0.0f, 1.0f});
				UV.push_back({float(Ox), float(Oy)});
				UV1.push_back({float(K), 0.0f});
			}
		}
	}
	EIUnreal::FMeshInput In;
	In.Positions = &Positions;
	In.Normals = &Normals;
	In.UV = &UV;
	In.UV1 = &UV1;
	In.Indices = &Indices;
	UStaticMesh* Mesh = EIUnreal::BuildMesh(GetTransientPackage(), In, Material);
	if (Mesh)
	{
		Mesh->AddToRoot();
		Shared = Mesh;
	}
	return Mesh;
}
}

void AEIRainSnow::Build()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(RainSnowPath);
	if (!Data || !Data->IsOpen() || !Base)
	{
		return;
	}
	Material = UMaterialInstanceDynamic::Create(Base, this);
	Texture = EIUnreal::MakeTexture(Data->Game().loadImage("rainsnow"), true, true);
	if (Texture)
	{
		Material->SetTextureParameterValue(TEXT("Tex"), Texture);
	}
	Curves = SharedCurves();
	if (Curves)
	{
		Material->SetTextureParameterValue(TEXT("Curves"), Curves);
	}
	UStaticMesh* Mesh = SharedGrid(Base);
	Grid = NewObject<UStaticMeshComponent>(this);
	Grid->SetMobility(EComponentMobility::Movable);
	Grid->SetStaticMesh(Mesh);
	Grid->SetMaterial(0, Material);
	Grid->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Grid->SetCastShadow(false);
	Grid->bReceivesDecals = false;
	// The drops reach 30 m above and below the camera and drift with the wind.
	Grid->SetBoundsScale(4.0f);
	// The original's last effects draw: over the particles.
	Grid->TranslucencySortPriority = 100;
	Grid->SetupAttachment(RootComponent);
	Grid->RegisterComponent();
	Grid->SetVisibility(false);
}

void AEIRainSnow::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (GetWorld()->IsPaused())
	{
		// Paused: the storm holds (game_sound.gd's weather clock), its drops follow the camera.
		Draw();
		return;
	}
	Accumulator += DeltaSeconds;
	int32 N = 0;
	// As many steps as the units' logic runs in the frame (AUD-4eb1162: 8, the rest dropped, so a fast-speed hitch
	// put the weather schedule behind the world).
	while (Accumulator >= TickSeconds && N < ei::play::CatchUpTicks)
	{
		Accumulator -= TickSeconds;
		++N;
		++Ticks;
		const ei::weather::HostStep Step = bHeld ? ei::weather::HostStep{} : ei::weather::hostTick(Host, Countdown, Type, Ticks, bGameZone, [] { return FMath::Rand32(); });
		if (Step.changed)
		{
			++Changes;
			ChangeFade = Step.fade;
			ei::weather::onEvent(View, Host.state, Step.fade, float(Ticks));
			RainEvent(Host.state);
		}
		// Held precipitation still strikes as the host's rain does (host_tick).
		bool bStrike = Step.strike;
		if (bHeld && !bMenu && Host.state == 1 && (Ticks & 0x3f) == 3 && Host.lastStrike + 0x14 < Ticks)
		{
			Host.lastStrike = Ticks;
			bStrike = true;
		}
		if (bStrike)
		{
			++Strikes;
			Strike();
		}
		for (int32 I = Pending.Num() - 1; I >= 0; --I)
		{
			if (Pending[I].AtTick <= Ticks)
			{
				if (AEILightning* Bolts = AEILightning::Get(GetWorld()))
				{
					Bolts->Add(Pending[I].Top, Pending[I].Bottom, ei::lightning::WeatherParam, TickSeconds);
				}
				Pending.RemoveAt(I);
			}
		}
	}
	UpdateFlashes();
	// AUD-6871134: the debt past the frame's steps is dropped before the clock is published, so wind, wet surfaces
	// and the drawn streaks read one time (rain_snow.gd and game_sound.gd read one tick counter and remainder);
	// dropped after, the published phase ran ahead of the drawn one and went back on the next frame.
	if (Accumulator >= TickSeconds)
	{
		Accumulator = FMath::Fmod(Accumulator, TickSeconds);
	}
	// The surface weather: wet in 18 s, dry in 80 s; snow and dry zones keep it 0.
	ViewNow = float(Ticks) + Accumulator / TickSeconds;
	Rain = bGameZone ? ei::surface::rainIntensity(View, ViewNow) : 0.0f;
	// AUD-9b9baca (surface_weather.gd _on_options): with the option off both surface channels are 0 and the wetness
	// does not build up out of sight, so switching it on in a storm starts from dry ground; the rain still falls.
	const bool bSurfaces = EIGraphicsSettings::On("gfx_weather_surfaces");
	Wetness = bSurfaces ? ei::surface::advanceWetness(Wetness, Rain, DeltaSeconds) : 0.0f;
	if (!Collection)
	{
		Collection = LoadObject<UMaterialParameterCollection>(nullptr, TEXT("/Game/EI/MPC_EIWeather.MPC_EIWeather"), nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	if (Collection)
	{
		UKismetMaterialLibrary::SetScalarParameterValue(GetWorld(), Collection, TEXT("Wetness"), Wetness);
		UKismetMaterialLibrary::SetScalarParameterValue(GetWorld(), Collection, TEXT("Rain"), bSurfaces ? Rain : 0.0f);
	}
	Draw();
}

float AEIRainSnow::StrikeGround(const AEIMapActor& Map, float X, float Y)
{
	return Map.StandableHeightAtEI(X, Y);
}

void AEIRainSnow::Strike()
{
	AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Map = *It;
		break;
	}
	if (!Map)
	{
		return;
	}
	ei::weather::Strike S = ei::weather::strike([] { return FMath::Rand32(); }, [Map](float X, float Y) { return StrikeGround(*Map, X, Y); });
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	if (Cam && FParse::Param(FCommandLine::Get(), TEXT("EIStrikeNear")))
	{
		const FVector At = Cam->GetCameraLocation() + Cam->GetCameraRotation().Vector().GetSafeNormal2D() * 2500.0;
		const float DX = float(At.X / 100.0) - S.x, DY = float(-At.Y / 100.0) - S.y;
		S.x += DX;
		S.y += DY;
		S.tx += DX;
		S.ty += DY;
		S.z = StrikeGround(*Map, S.x, S.y) - 5.0f;
		S.tz = S.z + 40.0f;
	}
	EICoopBroadcast::WeatherStrike(this, S);  // Weather.strike on every peer (AUD-c328995)
	StrikeAt(S);
}

void AEIRainSnow::StrikeAt(const ei::weather::Strike& S, bool bHoldBolt)
{
	AEIMapActor* Map = nullptr;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It)
	{
		Map = *It;
		break;
	}
	if (!Map)
	{
		return;
	}
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	// CreateFX at the top: thunder alone one time in four, else the lightning's crack.
	UEIAudioSubsystem::ScriptFx(this, UTF8_TO_TCHAR(ei::weather::strikeSound(S).c_str()),
		EIUnreal::PosD(ei::Vec3{S.tx, S.ty, S.tz}), ei::weather::StrikeSoundMin, ei::weather::StrikeSoundMax);
	++StrikeSounds;
	if (S.thunderOnly)
	{
		++ThunderOnly;
		return;
	}
	// CreatePointLight 1 at the middle, radius 80, white; the script deletes it
	// after its three Sleep(1) ticks, which starts the soft decay.
	const FVector Mid((S.tx + S.x) * 0.5f, (S.ty + S.y) * 0.5f, (S.tz + S.z) * 0.5f);
	UPointLightComponent* L = Map->AddPointLight(Mid, FLinearColor::White, ei::gfx::FlashRadius);
	L->SetIntensity(0.0f);
	L->SetVolumetricScatteringIntensity(0.0f);
	const float Now = GetWorld()->GetTimeSeconds();
	const float Dist = Cam ? float(FVector::Dist(Cam->GetCameraLocation(), EIUnreal::PosD(ei::Vec3{float(Mid.X), float(Mid.Y), float(Mid.Z)})) / 100.0) : -1.0f;
	// gfx_sky: the remake's soft flash; off, the original's hard light (GitHub #184).
	Lit.Add({EIGraphicsSettings::On("gfx_sky") ? ei::gfx::startFlash(Now, Dist) : ei::gfx::hardFlash(Now), L, Now + 3.0f * TickSeconds});
	++Flashes;
	// CreateLightning 1 (top to bottom, -7), deleted a tick later; bolt 2 the tick after.
	const ei::Vec3 Top{S.tx, S.ty, S.tz}, Bottom{S.x, S.y, S.z};
	if (AEILightning* Bolts = AEILightning::Get(GetWorld()))
	{
		// -EIHoldBolt (smoke screenshots): the first strike's bolt stays 30 s.
		const bool bHold = bHoldBolt || (Strikes == 1 && FParse::Param(FCommandLine::Get(), TEXT("EIHoldBolt")));
		Bolts->Add(Top, Bottom, ei::lightning::WeatherParam, bHold ? 30.0f : TickSeconds);
		Pending.Add({Ticks + 2, Top, Bottom});
	}
}

void AEIRainSnow::UpdateFlashes()
{
	const float Now = GetWorld()->GetTimeSeconds();
	float Sky = 0.0f;
	for (int32 I = Lit.Num() - 1; I >= 0; --I)
	{
		FFlash& F = Lit[I];
		if (F.Envelope.rel < 0.0f && Now >= F.ReleaseAt)
		{
			F.Envelope.rel = F.ReleaseAt;
		}
		const float K = ei::gfx::flashLevel(F.Envelope, Now);
		UPointLightComponent* L = F.Light.Get();
		if (K < 0.0f || !L)
		{
			if (L)
			{
				L->DestroyComponent();
			}
			Lit.RemoveAt(I);
			continue;
		}
		// The original light scale (8 cd per metre of radius) at the flash's linear energy.
		const float Energy = ei::gfx::flashLight(F.Envelope, K);
		PeakFlashEnergy = FMath::Max(PeakFlashEnergy, Energy);
		L->SetIntensity(EIFullLight() * ei::gfx::FlashRadius * Energy);
		Sky = FMath::Max(Sky, F.Envelope.sky * K);
	}
	if (Sky != SkyFlash)
	{
		SkyFlash = Sky;
		PeakSkyFlash = FMath::Max(PeakSkyFlash, Sky);
		if (const UEIDaylightSubsystem* D = UEIDaylightSubsystem::Get(this))
		{
			if (AEISkyDome* Dome = D->SkyDome.Get())
			{
				Dome->SetFlash(Sky);
			}
		}
	}
}

void AEIRainSnow::Draw()
{
	const float Now = float(Ticks) + Accumulator / TickSeconds;
	ei::weather::tick(View, Now);
	UpdateRainLoop(Now);
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	const APlayerCameraManager* Cam = PC ? PC->PlayerCameraManager.Get() : nullptr;
	const int32 Mode = View.shown;
	if (!Grid || !Material || !Cam || (Mode != 1 && Mode != 2))
	{
		Density = 0;
		if (Grid && Grid->IsVisible())
		{
			Grid->SetVisibility(false);
		}
		return;
	}
	Density = ei::weather::density(View, Now);
	if (Mode != DrawnMode)
	{
		DrawnMode = Mode;
		Material->SetScalarParameterValue(TEXT("Mode"), float(Mode));
		const std::array<int32_t, 32>& Tab = Mode == 1 ? ei::weather::RainTab : ei::weather::SnowTab;
		for (int32 I = 0; I < 11; ++I)
		{
			auto At = [&Tab](int32 J) { return J < 32 ? float(Tab[size_t(J)]) : 0.0f; };
			Material->SetVectorParameterValue(*FString::Printf(TEXT("Tab%d"), I), FLinearColor(At(I * 3), At(I * 3 + 1), At(I * 3 + 2), 0.0f));
		}
	}
	const FVector Eye = Cam->GetCameraLocation();
	const FRotationMatrix Axes(Cam->GetCameraRotation());
	// The flakes' clip-space offsets in world units: the view's tangents as the renderer projects it (AUD-ff2106b:
	// the default camera keeps its vertical FOV, so the horizontal FOV over the viewport's aspect made the flakes
	// 3.95 times their size on a portrait screen and 0.744 on an ultrawide one).
	double TanH = 1.0, TanV = 1.0;
	EIViewTangents::ForPlayer(Cam->GetOwningPlayerController(), Cam->GetCameraCacheView(), TanH, TanV);
	Grid->SetWorldLocation(Eye);
	Material->SetVectorParameterValue(TEXT("CamEI"), FLinearColor(float(Eye.X / 100.0), float(-Eye.Y / 100.0), float(Eye.Z / 100.0), 0.0f));
	Material->SetVectorParameterValue(TEXT("Forward"), FLinearColor(Axes.GetUnitAxis(EAxis::X)));
	Material->SetVectorParameterValue(TEXT("RightS"), FLinearColor(Axes.GetUnitAxis(EAxis::Y) * TanH));
	Material->SetVectorParameterValue(TEXT("UpS"), FLinearColor(Axes.GetUnitAxis(EAxis::Z) * TanV));
	FLinearColor Wind(0.0f, 0.0f, 0.0f, 0.0f);
	if (const UEIWindSubsystem* W = UEIWindSubsystem::Get(this); W && W->IsRunning())
	{
		Wind = FLinearColor(W->Frame.dirX * W->Frame.amplitude * WindDrift, -W->Frame.dirY * W->Frame.amplitude * WindDrift, 0.0f, 0.0f);
	}
	// A scripted calm overrides procedural drift too. WindEI is already in EI axes.
	if (const AEIParticles* Particles = AEIParticles::Find(this)) Particles->ScriptDrift(Wind);
	// The material divides by (Wind.z - fall) to locate the grid. A wind
	// exactly cancelling gravity must not send an infinite cell index.
	const float Fall = Mode == 1 ? 0.5f : 0.1f;
	if (FMath::Abs(Wind.B - Fall) < 0.0001f)
		Wind.B = Wind.B > Fall ? Fall + 0.0001f : Fall - 0.0001f;
	DrawnWind = Wind;
	Material->SetVectorParameterValue(TEXT("WindEI"), Wind);
	Material->SetScalarParameterValue(TEXT("Density"), float(Density));
	Material->SetScalarParameterValue(TEXT("TNow"), Now);
	// -EIHidePrecipitation: the rain edge test's control picture (AUD-e950d67); the weather, its sky and sound run as
	// they do, only the streaks are not drawn.
	static const bool bHideStreaks = FParse::Param(FCommandLine::Get(), TEXT("EIHidePrecipitation"));
	if (Grid->IsVisible() == bHideStreaks)
	{
		Grid->SetVisibility(!bHideStreaks);
	}
}
