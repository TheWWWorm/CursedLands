#include "EIRayShadows.h"
#include "EIPlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "EILightRadius.h"
#include "EIHeroLights.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EIRenderLighting.h"
#include "EIScriptSubsystem.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/PointLightComponent.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_gfx.h"
#include "EIFormats_lights.h"
#include "EIGameMode.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "UObject/UObjectIterator.h"

AEIRayShadows::AEIRayShadows()
{
	PrimaryActorTick.bCanEverTick = true;
	// After every writer of a light's intensity (the map's flutter, hero lights, spell fades), in the same frame.
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

AEIRayShadows* AEIRayShadows::Find(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (World)
	{
		for (TActorIterator<AEIRayShadows> It(World); It; ++It)
		{
			return *It;
		}
	}
	return nullptr;
}

bool AEIRayShadows::SelectionForDiagnostics(const UPointLightComponent* Light, bool& PreviousShadows, float& PreviousRadius) const
{
 const FSaved* Saved=Chosen.Find(const_cast<UPointLightComponent*>(Light));
 if(!Saved)return false;
 PreviousShadows=Saved->bShadows;PreviousRadius=Saved->SourceRadius;return true;
}

void AEIRayShadows::DropTwin(FSaved& Saved)
{
	if (Saved.Twin)
	{
		Saved.Twin->DestroyComponent();
		Saved.Twin = nullptr;
	}
}

namespace
{
template <typename LightComponent>
bool SampledLighting(const LightComponent& Light)
{
	if constexpr (requires { Light.bSupportSampledLighting; })
	{
		return Light.bSupportSampledLighting != 0;
	}
	else
	{
		return false;
	}
}
template <typename LightComponent>
void SetSampledLighting(LightComponent& Light, bool bOn)
{
	if constexpr (requires { Light.bSupportSampledLighting = true; })
	{
		if (SampledLighting(Light) == bOn) return;
		Light.bSupportSampledLighting = bOn;
		Light.MarkRenderStateDirty();
	}
}
}

void AEIRayShadows::SetBaseShadows(UPointLightComponent& Light, bool bCast)
{
	Light.SetCastShadows(bCast);
	SetSampledLighting(Light, bCast);
}

// CL-164/165: the script's source stands above its flames for as long as it casts a shadow, so the bowl around it
// does not hide it (fireLift, the torches' rule). A script move puts it back at the script's spot: lift again there.
void AEIRayShadows::LiftScriptLight(UPointLightComponent* L, FSaved& Saved)
{
	if (!Saved.bScript || L->GetComponentLocation().Equals(Saved.LiftedAt, 0.01))
	{
		return;
	}
	L->SetWorldLocation(L->GetComponentLocation() + FVector(0, 0, Saved.Lift));
	Saved.LiftedAt = L->GetComponentLocation();
}

int32 AEIRayShadows::ScriptShadows(int32& Lifted) const
{
	int32 N = 0;
	Lifted = 0;
	for (const TPair<TWeakObjectPtr<UPointLightComponent>, FSaved>& C : Chosen)
	{
		const UPointLightComponent* L = C.Key.Get();
		if (!L || !C.Value.bScript)
		{
			continue;
		}
		++N;
		Lifted += C.Value.Lift > 0.0f && L->GetComponentLocation().Equals(C.Value.LiftedAt, 0.01) ? 1 : 0;
	}
	return N;
}

void AEIRayShadows::Release(UPointLightComponent* L, FSaved& Saved)
{
	DropTwin(Saved);
	if (Saved.bScript)
	{
		if (L->GetComponentLocation().Equals(Saved.LiftedAt, 0.01))
		{
			L->SetWorldLocation(L->GetComponentLocation() - FVector(0, 0, Saved.Lift));
		}
	}
	SetSampledLighting(*L, Saved.bSampled);
	L->SetCastRaytracedShadows(ECastRayTracedShadow::UseProjectSetting);
	L->SetCastShadows(Saved.bShadows);
	if (auto* Day = UEIDaylightSubsystem::Get(this))
		Day->UpdateLandShadow(*L, EIRenderLighting::EffectiveMode() > 0);
	L->SetSourceRadius(Saved.SourceRadius);
	if (L->Intensity == Saved.Written)
	{
		L->SetIntensity(Saved.Base);
	}
}

namespace
{
const FName RetiredLavaTag(TEXT("EIRetiredLava"));
}

void AEIRayShadows::SetRetired(UPointLightComponent* Light, bool bRetired)
{
	if (!Light || Light->ComponentHasTag(RetiredLavaTag) == bRetired)
	{
		return;
	}
	if (bRetired)
	{
		Light->ComponentTags.Add(RetiredLavaTag);
	}
	else
	{
		Light->ComponentTags.Remove(RetiredLavaTag);
	}
}

bool AEIRayShadows::IsRetired(const UPointLightComponent* Light)
{
	return Light && Light->ComponentHasTag(RetiredLavaTag);
}

void AEIRayShadows::Forget(const UObject* WorldContext, UPointLightComponent* Light)
{
	AEIRayShadows* Self = Light ? Find(WorldContext) : nullptr;
	if (!Self)
	{
		return;
	}
	const int64 Id = int64(Light->GetUniqueID());
	Self->Budget.release(Id);
	if (FSaved* Saved = Self->Chosen.Find(Light))
	{
		Self->Release(Light, *Saved);
		Self->Chosen.Remove(Light);
		++Self->Changes;
	}
}

// The light as it stands outside the selection, for as long as the shadow is on its way in or out.
void AEIRayShadows::ShowTwin(UPointLightComponent* L, FSaved& Saved, float Energy)
{
	if (!Saved.Twin)
	{
		UPointLightComponent* T = NewObject<UPointLightComponent>(this);
		T->SetMobility(EComponentMobility::Movable);
		T->SetupAttachment(L);
		T->bUseInverseSquaredFalloff = L->bUseInverseSquaredFalloff;
		T->SetIntensityUnits(L->IntensityUnits);
		T->SetSpecularScale(L->SpecularScale);
		T->SetVolumetricScatteringIntensity(L->VolumetricScatteringIntensity);
		T->SetIndirectLightingIntensity(L->IndirectLightingIntensity);
		T->MaxDrawDistance = L->MaxDrawDistance;
		T->MaxDistanceFadeRange = L->MaxDistanceFadeRange;
		T->SetSourceRadius(Saved.SourceRadius);
		T->SetSoftSourceRadius(L->SoftSourceRadius);
		T->SetSourceLength(L->SourceLength);
		T->SetCastShadows(Saved.bShadows);
		T->SetAttenuationRadius(L->AttenuationRadius);
		T->SetLightFalloffExponent(L->LightFalloffExponent);
		T->SetLightColor(L->GetLightColor());
		T->SetIntensity(Energy);
		// CL-568: the twin is the light as it was before the selection. A script light (the villa's fires) stood in
		// its flames, out of the sampled pass (KeepScriptLightUnshadowed); the twin was sampled and lifted with it, so
		// at each swap the fire's light jumped between the regular and the sampled pass in one frame (a blink under
		// path tracing while the camera moved). It now stays unlifted and in the light's own pass while it fades.
		SetSampledLighting(*T, Saved.bSampled && Saved.bShadows);
		T->RegisterComponent();
		if (Saved.bScript && L->GetComponentLocation().Equals(Saved.LiftedAt, 0.01))
		{
			T->SetRelativeLocation(FVector(0, 0, -Saved.Lift));
		}
		T->SetLightingChannels(L->LightingChannels.bChannel0, L->LightingChannels.bChannel1, L->LightingChannels.bChannel2);
		Saved.Twin = T;
		return;
	}
	UPointLightComponent* T = Saved.Twin;
	T->SetIntensity(Energy);
	EISetLightRadius(*T, L->AttenuationRadius);  // the light's radius follows the daylight
	T->SetLightFalloffExponent(L->LightFalloffExponent);
	T->SetLightColor(L->GetLightColor());
	T->SetLightingChannels(L->LightingChannels.bChannel0, L->LightingChannels.bChannel1, L->LightingChannels.bChannel2);
}

void AEIRayShadows::ApplyShares()
{
	// A light whose state changed elsewhere does not wait for the next scan: hidden or gone is a hard release.
	for (auto It = Chosen.CreateIterator(); It; ++It)
	{
		UPointLightComponent* L = It.Key().Get();
		const bool bKept = L && L->IsVisible() && (!L->GetOwner() || !L->GetOwner()->IsHidden()) && !IsRetired(L)
			&& Budget.share(int64(L->GetUniqueID())) >= 0.0f;
		if (!bKept)
		{
			if (L)
			{
				Budget.release(int64(L->GetUniqueID()));
				Release(L, It.Value());
			}
			else
			{
				// Destroyed: its id leaves the budget now, as Godot drops a light whose weak reference died, so a
				// queued replacement takes the slot on the next advance.
				Budget.release(It.Value().Id);
				ById.Remove(It.Value().Id);
				DropTwin(It.Value());
			}
			It.RemoveCurrent();
			++Changes;
		}
	}
	for (const ei::gfx::ShadowBudget::Resident& R : Budget.residents())
	{
		const TWeakObjectPtr<UPointLightComponent>* Found = ById.Find(R.id);
		UPointLightComponent* L = Found ? Found->Get() : nullptr;
		if (!L)
		{
			continue;
		}
		FSaved* Saved = Chosen.Find(L);
		if (!Saved)
		{
			FSaved New;
			New.Id = R.id;
			New.bShadows = L->CastShadows != 0;
			New.bSampled = SampledLighting(*L);
			New.SourceRadius = L->SourceRadius;
			New.Base = L->Intensity;
			Saved = &Chosen.Add(L, New);
			if (UEIScriptSubsystem::IsScriptPointLight(*L))
			{
				Saved->bScript = true;
				Saved->Lift = ei::lights::fireLift(L->AttenuationRadius / 100.0f) * 100.0f;
				Saved->LiftedAt = FVector(TNumericLimits<double>::Max());
			}
			// Only the selected, shadowed share participates in sampled direct lighting.
			SetSampledLighting(*L, true);
			L->SetCastShadows(true);
			if (bTracedShadows)
			{
				L->SetSourceRadius(FMath::Max(L->SourceRadius, ei::gfx::RayLightMinSize * 100.0f));
			}
			L->SetCastRaytracedShadows(bTracedShadows ? ECastRayTracedShadow::Enabled : ECastRayTracedShadow::Disabled);
			++Changes;
		}
		LiftScriptLight(L, *Saved);
		if (auto* Day = UEIDaylightSubsystem::Get(this))
			Day->UpdateLandShadow(*L, EIRenderLighting::EffectiveMode() > 0);
		if (L->Intensity != Saved->Written)
		{
			Saved->Base = L->Intensity;
		}
		// Zero intensity takes a light out of the scene, and back in costs a frame of state: keep both just above it.
		const float Share = FMath::Clamp(R.strength, 0.001f, 1.0f);
		if (R.strength >= 1.0f)
		{
			DropTwin(*Saved);
		}
		else
		{
			ShowTwin(L, *Saved, Saved->Base * (1.0f - Share));
			if (Saved->Twin && Saved->bShadows)
				if (auto* Day = UEIDaylightSubsystem::Get(this))
					Day->UpdateLandShadow(*Saved->Twin, EIRenderLighting::EffectiveMode() > 0);
		}
		L->SetIntensity(Saved->Base * Share);
		Saved->Written = L->Intensity;
	}
}

void AEIRayShadows::EndPlay(const EEndPlayReason::Type Reason)
{
	for (TPair<TWeakObjectPtr<UPointLightComponent>, FSaved>& C : Chosen)
	{
		if (UPointLightComponent* L = C.Key.Get())
		{
			Release(L, C.Value);
		}
		else
		{
			DropTwin(C.Value);
		}
	}
	Chosen.Reset();
	Budget.clear();
	Super::EndPlay(Reason);
}

void AEIRayShadows::Retune(bool bTraced)
{
	// Every chosen light goes back to its own state; the next scan chooses again under the new limit and kind.
	for (TPair<TWeakObjectPtr<UPointLightComponent>, FSaved>& C : Chosen)
	{
		if (UPointLightComponent* L = C.Key.Get())
		{
			Release(L, C.Value);
		}
		else
		{
			DropTwin(C.Value);
		}
	}
	Chosen.Reset();
	Budget = ei::gfx::ShadowBudget(ei::gfx::shadowBudgetLimit(bTraced));
	bTracedShadows = bTraced;
	bTuned = true;
	Wait = 0.0f;
	++Changes;
}

void AEIRayShadows::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const bool bTraced = ei::gfx::tracedLocalShadows(EIRenderLighting::EffectiveMode(), EIOptions::Get("rt_shadows") > 0);
	if (!bTuned || bTraced != bTracedShadows)
	{
		Retune(bTraced);
	}
	Budget.advance(DeltaSeconds);
	Wait -= DeltaSeconds;
	if (Wait <= 0.0f)
	{
		Wait = ei::gfx::ShadowScan;
		Scan(GetWorld());
	}
	ApplyShares();
}

void AEIRayShadows::Scan(UWorld* World)
{
	if (!bSun)
	{
		for (TActorIterator<ADirectionalLight> It(World); It; ++It)
		{
			if (UDirectionalLightComponent* Sun = Cast<UDirectionalLightComponent>(It->GetLightComponent()))
			{
				// The sun keeps its virtual shadow map: traced sun shadows leave
				// translucent receivers (the water) unshadowed. The map's soft
				// shadow takes the disc's full width in degrees.
				const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(this);
				if (!Day || !Day->HasSceneOverride())
				{
					Sun->SetLightSourceAngle(FMath::RadiansToDegrees(2.0f * ei::gfx::RaySunHalfAngle));
				}
				bSun = true;
			}
		}
	}
	const APlayerController* PC = World->GetFirstPlayerController();
	if (!PC || !PC->PlayerCameraManager)
	{
		return;
	}
	const APlayerCameraManager* View = PC->PlayerCameraManager;
	const FVector Cam = View->GetCameraLocation() / 100.0;
	const auto Metres = [](const FVector& V) { return ei::Vec3{float(V.X), float(V.Y), float(V.Z)}; };
	const FVector FocusAt = (PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : View->GetCameraLocation()) / 100.0;
	FVector2D Size(16.0, 9.0);
	if (GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->GetViewportSize(Size);
	}
	const FRotationMatrix Turn(View->GetCameraRotation());
	const float TanWide = FMath::Tan(FMath::DegreesToRadians(View->GetFOVAngle() * 0.5f));
	const ei::gfx::ViewPlanes Planes = ei::gfx::viewPlanes(Metres(Cam), Metres(Turn.GetUnitAxis(EAxis::X)), Metres(Turn.GetUnitAxis(EAxis::Y)), Metres(Turn.GetUnitAxis(EAxis::Z)),
		TanWide, TanWide * float(Size.Y / FMath::Max(Size.X, 1.0)));
	std::vector<ei::gfx::ShadowLight> Records;
	ById.Reset();
	const float Full = FMath::Max(EIFullLight(), 1.0f);
	for (TObjectIterator<UPointLightComponent> It; It; ++It)
	{
		UPointLightComponent* L = *It;
		// A twin is a light's old state, not a light.
		if (L->GetWorld() != World || !L->IsRegistered() || L->GetOwner() == this)
		{
			continue;
		}
		// Authored shadow casters also exist outside the dynamic selection.
		if (L->CastShadows || L->LightFunctionMaterial)
			if (auto* Day = UEIDaylightSubsystem::Get(this))
				Day->UpdateLandShadow(*L, EIRenderLighting::EffectiveMode() > 0);
		// CreatePointLight sources (the Riendel villa's fires, the Suslanger braziers) compete like the torches:
		// left out, the villa fire threw no shadow in either mode and the moon's showed beside it (CL-164/165).
		// A chosen one stands above its flames (LiftScriptLight), so a brazier bowl no longer hides it.
		// game.gd _update_hero_lights: shadow_enabled false. Chosen here, the figure under its own light left a dark
		// hole in the pool at the feet: an ellipse wherever the light shows, so at dusk and night. The tracer's remain.
		if (EIRenderLighting::EffectiveMode() == 0 && Cast<AEIHeroLights>(L->GetOwner()))
		{
			continue;
		}
		const FSaved* Saved = Chosen.Find(L);
		// The energy this light was given, in Godot's terms: the map scales a candela light by its radius.
		const float Intensity = Saved ? Saved->Base : L->Intensity;
		const float Radius = L->AttenuationRadius / 100.0f;
		const float Energy = Intensity / (Full * (L->bUseInverseSquaredFalloff ? FMath::Max(Radius, 1.0f) : ei::gfx::FlatLightGain));
		const FLinearColor Colour = L->GetLightColor();
		ei::gfx::ShadowLight R;
		R.id = int64(L->GetUniqueID());
		// A lifted script light is scored where the script put it.
		R.pos = Metres((L->GetComponentLocation() - (Saved && Saved->bScript && L->GetComponentLocation().Equals(Saved->LiftedAt, 0.01) ? FVector(0, 0, Saved->Lift) : FVector::ZeroVector)) / 100.0);
		R.range = Radius;
		R.strength = FMath::Max3(Colour.R, Colour.G, Colour.B) * Energy;
		R.shown = L->IsVisible() && (!L->GetOwner() || !L->GetOwner()->IsHidden()) && !IsRetired(L);
		R.lava = AEIMapActor::IsLavaLight(L);
		Records.push_back(R);
		ById.Add(R.id, L);
	}
	Candidates = int32(Records.size());
	// CL-552: a direct view keeps every light in reach eligible as its look turns (shadowBudgetView); the seat's view is
	// its primitive (FieldDirectView, as AEIHeroLights reads it). -EIShadowsViewAlways keeps the frustum test there too.
	static const bool bViewAlways = FParse::Param(FCommandLine::Get(), TEXT("EIShadowsViewAlways"));
	const auto* Seat = Cast<AEICampaignViewController>(PC);
	Budget.assign(Records, Metres(Cam), Metres(FocusAt), ei::gfx::shadowBudgetView(Planes, Seat && Seat->FieldDirectView(), bViewAlways));
	++Selections;
}
