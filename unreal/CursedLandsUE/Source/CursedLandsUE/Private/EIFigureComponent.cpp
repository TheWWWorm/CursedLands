#include "EIFigureComponent.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "EICoopTypes.h"
#include "StaticMeshResources.h"
#include "EIFormats_firstperson.h"
#include "EIFormats_gfx.h"
#include "EIGraphicsSettings.h"

#include "Components/StaticMeshComponent.h"
#include "ProceduralMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIGameData.h"
#include "EISeveredLimb.h"
#include "EIUnit.h"
#include "EIRenderLighting.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "EngineUtils.h"
#include "EIUnrealConvert.h"
#include "EIFormats_heads.h"
#include "EIFormats_surface.h"
#include "EIFormats_wounds.h"
#include "EIFormats_enemybars.h"
#include "EIFormats_sight.h"
#include "EIFormats_directpose.h"
#include "EIFormats_proctri.h"
#include "EIFormats_figsheet.h"
#include "Engine/Texture2D.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "HAL/IConsoleManager.h"

#include <map>

// ei::fig::hasBackSheet of a part, once per part data (the models are cached for the session; a model loaded again
// has new data, so its parts are looked at again). Shape only: the complexion morph moves both sheets together.
static bool PartHasBackSheet(const ei::Fig& Fig)
{
	static std::map<std::pair<const ei::Fig*, const uint8_t*>, bool> Known;
	const auto Key = std::make_pair(&Fig, Fig.data.data());
	if (const auto Found = Known.find(Key); Found != Known.end()) return Found->second;
	return Known[Key] = Fig.valid() && ei::fig::hasBackSheet(ei::fig::build(Fig, ei::Vec3{0, 0, 0}));
}

// Experimental only: preserve ordinary renderer/proxy/material ownership.
// Hidden actors keep simulating; the engine skips initialized fully absolute
// children during parent propagation (SceneComponent.cpp UpdateChildTransforms).
static TAutoConsoleVariable<int32> CVarEIHiddenHierarchy(
    TEXT("ei.FigureHiddenHierarchy"), 0,
    TEXT("Experimental hidden rigid-part hierarchy skip (0 off, 1 on)."), ECVF_Default);

struct FEIHiddenHierarchyState
{
    struct FPart { TWeakObjectPtr<UStaticMeshComponent> Part; FTransform Local; };
    TArray<FPart> Parts;
};

struct FEIFigureRig
{
	const ei::FigModel* Model = nullptr;
	ei::Vec3 Complexion;
	ei::UnitRig Rig;
	std::vector<ei::Vec3> Pos;
	std::vector<ei::Quat> Rot;
	std::vector<std::vector<ei::Vec3>> Vertices;  // per drawn part, built on first use
	std::vector<ei::Vec3> LowerPos, StridePos;
	std::vector<ei::Quat> LowerRot, StrideRot;
	std::vector<bool> Upper;
	bool bDirectTorso = false, bDirectMaskReady = false;
};

struct FEIDirectFigureState
{
    ei::directpose::State State;
    bool bEligible=false,bMoving=false,bRunning=false;
    float Angle=0,Speed=0,AuthoredSpeed=0,ClockScale=1;
    uint32 WantedCode=0,LowerCode=0,UpperCode=0;
    const ei::AnimClip* Lower=nullptr;
    const ei::AnimClip* UpperClip=nullptr;
    FString LowerName,StrideUpper;
};

// The engine drops anything under 1 degree from the ray traced scene (r.RayTracing.Culling.Angle), so a
// hero's parts, each a few decimetres, left the scene at the tactical camera and no ray could find them:
// no sun shadow, no shadow from a hero or spell light, nothing in the bounces. The remake's tracer has every
// part. With r.RayTracing.Culling.UseGroupIds the engine weighs the whole figure instead.
static int32 FigureRayTracingGroup(const UEIFigureComponent* Figure)
{
    return int32(Figure->GetUniqueID() & 0x7fffffffu);
}

bool UEIFigureComponent::HiddenHierarchyFrozen() const { return HiddenHierarchy.IsValid(); }

void UEIFigureComponent::RestoreHiddenHierarchy()
{
    if (!HiddenHierarchy) return;
    if (bProfilePose) ++HierarchyThaws;
    // Reset state first: callbacks and nested geometry consumers cannot observe
    // a half-restored cache. Preserve the AUTHORED local transform, not a local
    // transform reconstructed from the stale frozen world position.
    TSharedPtr<FEIHiddenHierarchyState> Saved=MoveTemp(HiddenHierarchy);
    for (const auto& Entry:Saved->Parts)
        if (UStaticMeshComponent* Part=Entry.Part.Get())
        {
            Part->SetUsingAbsoluteLocation(false);
            Part->SetUsingAbsoluteRotation(false);
            Part->SetUsingAbsoluteScale(false);
            Part->SetRelativeTransform(Entry.Local);
        }
}

void UEIFigureComponent::FreezeHiddenHierarchy()
{
    if (HiddenHierarchy || CVarEIHiddenHierarchy.GetValueOnGameThread()!=1 || !bDeferHiddenPose) return;
    const AEIUnit* Unit=Cast<AEIUnit>(GetOwner());
    if (!Unit || Unit->Figure!=this || !Unit->IsHidden() || PartComponents.IsEmpty()) return;
    // Hidden shadow/GI/far-field geometry still contributes to rendering. Do not
    // freeze it, or physics/absolute children with a different local contract.
    auto Eligible=[](const UStaticMeshComponent* Part)
    {
        return Part && !Part->IsUsingAbsoluteLocation() && !Part->IsUsingAbsoluteRotation() &&
            !Part->IsUsingAbsoluteScale() && !Part->bCastHiddenShadow &&
            !Part->bAffectIndirectLightingWhileHidden && !Part->bRayTracingFarField &&
            !Part->IsSimulatingPhysics() && Part->GetCollisionEnabled()==ECollisionEnabled::NoCollision;
    };
    for (const UStaticMeshComponent* Part:PartComponents) if (!Eligible(Part)) return;
    if (DetailHead && !Eligible(DetailHead)) return;
    if (bProfilePose) ++HierarchyFreezes;
    HiddenHierarchy=MakeShared<FEIHiddenHierarchyState>();
    HiddenHierarchy->Parts.Reserve(PartComponents.Num());
    for (UStaticMeshComponent* Part:PartComponents)
    {
        HiddenHierarchy->Parts.Add({Part,Part->GetRelativeTransform()});
        const FTransform World=Part->GetComponentTransform();
        Part->SetUsingAbsoluteLocation(true);
        Part->SetUsingAbsoluteRotation(true);
        Part->SetUsingAbsoluteScale(true);
        Part->SetRelativeTransform(World);
    }
}

void UEIFigureComponent::OnUnregister()
{
    RestoreHiddenHierarchy();
    Super::OnUnregister();
}

UEIFigureComponent::UEIFigureComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	SetMobility(EComponentMobility::Movable);
	bProfilePose = FParse::Param(FCommandLine::Get(), TEXT("EIProfileFigures"));
}

FVector UEIFigureComponent::BuiltComplexion() const
{
	return Rig ? FVector(Rig->Complexion.x, Rig->Complexion.y, Rig->Complexion.z) : FVector(-1.);
}

bool UEIFigureComponent::Setup(const FString& Template, const FString& Texture, const FVector& Complexion, const TArray<FString>& MobParts)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::FigModel* Model = Data ? Data->Model(Template) : nullptr;
	if (!Model)
	{
		return false;
	}
	if (TemplateName != Template.ToLower()) DirectPose.Reset();
	TemplateName = Template.ToLower();
	const ei::Vec3 C{float(Complexion.X), float(Complexion.Y), float(Complexion.Z)};
	std::vector<std::string> Parts;
	for (const FString& P : MobParts)
	{
		Parts.push_back(TCHAR_TO_UTF8(*P.ToLower()));
	}
	// The existing eye-view parts and shadows still belong to the old rig.
	if (bEyeView) ApplyEyeView(false);
	Rig = MakeShared<FEIFigureRig>();
	Rig->Model = Model;
	Rig->Complexion = C;
	Rig->Rig = ei::buildUnitRig(Data->AssetGame(TemplateName), *Model, TCHAR_TO_UTF8(*Data->AssetName(TemplateName)), C, Parts);
	// Characters' "default0" is ignored (their skin comes from the database).
	WoundMask = TemplateName;  // creatures' layers: textures.res <template><part>w<level>
	bWoundCharacter = false;
	WoundCoverMask = 0;
	UMaterialInterface* Material = Data->FigureMaterial(Texture.Equals(TEXT("default0"), ESearchCase::IgnoreCase) ? FString() : Texture);
	return Build(Material, Material);
}

FEIFigureSetupTimes& EIFigureSetupTimes()
{
	static FEIFigureSetupTimes Times;
	return Times;
}

namespace
{
// Adds the time since Start to Into (ms) and restarts Start.
void FigureLap(double& Start, double& Into)
{
	const double Now = FPlatformTime::Seconds();
	Into += (Now - Start) * 1000.0;
	Start = Now;
}
}  // namespace

bool UEIFigureComponent::SetupGear(const FString& Template, const FString& Prototype, const FString& Texture, const FVector& Complexion,
	const TArray<FString>& MobParts, const TArray<FString>* Armors, const TArray<FString>* Weapons)
{
	double Lap = FPlatformTime::Seconds();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::FigModel* Model = Data ? Data->Model(Template) : nullptr;
	if (!Model)
	{
		return false;
	}
	if (TemplateName != Template.ToLower()) DirectPose.Reset();
	TemplateName = Template.ToLower();
	auto Utf8List = [](const TArray<FString>& In)
	{
		std::vector<std::string> Out;
		for (const FString& S : In)
		{
			Out.push_back(TCHAR_TO_UTF8(*S.ToLower()));
		}
		return Out;
	};
	ei::gear::Unit Unit;
	Unit.parts = Utf8List(MobParts);
	Unit.texture = TCHAR_TO_UTF8(*Data->AssetName(Texture).ToLower());
	Unit.peaceful = bPeacefulGear;
	Unit.skin = SkinOverride;  // GitHub #311
	Unit.race = TCHAR_TO_UTF8(*LookRace);  // CL-548
	if (Armors)
	{
		Unit.hasArmors = true;
		Unit.armors = Utf8List(*Armors);
	}
	if (Weapons)
	{
		Unit.hasWeapons = true;
		Unit.weapons = Utf8List(*Weapons);
	}
	const ei::GameData& Game = Data->AssetGame(TemplateName);
	const FString NativeTemplate = Data->AssetName(TemplateName);
	const FString Prefix = Data->AssetPrefix(TemplateName);
	const ei::gear::Plan Plan = ei::gear::plan(Game.db.get(), Game.redress.get(), *Model, TCHAR_TO_UTF8(*NativeTemplate),
		TCHAR_TO_UTF8(*Prototype), Unit);
	const ei::Vec3 C{float(Complexion.X), float(Complexion.Y), float(Complexion.Z)};
	FigureLap(Lap, EIFigureSetupTimes().PlanMs);
	if (bEyeView) ApplyEyeView(false);
	Rig = MakeShared<FEIFigureRig>();
	Rig->Model = Model;
	Rig->Complexion = C;
	Rig->Rig = ei::buildUnitRig(Game, *Model, TCHAR_TO_UTF8(*NativeTemplate), C, Plan);
	if (Game.db)
	{
		const ei::play::UnitStats Stats = ei::play::unitStats(*Game.db, TCHAR_TO_UTF8(*Prototype));
		const std::array<int, 3> Classes = ei::play::postureClasses(*Model, Rig->Rig, C, Stats, TCHAR_TO_UTF8(*NativeTemplate));
		for (int32 I = 0; I < 3; ++I)
		{
			PostureClasses[I] = Classes[size_t(I)];
		}
		StandingClass = Classes[2];
		bCharacterFigure = Stats.character;
	}
	FigureLap(Lap, EIFigureSetupTimes().RigMs);
	const FString Mask = Prefix + UTF8_TO_TCHAR(Plan.mask.c_str());
	WoundMask = Mask;
	// unit_model.gd _build: Mouth.specification(proto, race); _head: the drawn hd part.
	{
		const ei::DbRow* Proto = Game.db ? Game.db->find("monster_prototypes", TCHAR_TO_UTF8(*Prototype)) : nullptr;
		const ei::DbRow* Race = Proto ? Game.db->find("race_models", ei::Database::text(*Proto, "base_race")) : nullptr;
		Mouth = ei::talk::mouthSpec(Proto, Race);
		MouthMask = Mask;
		MouthHead = -1;
		for (int32 I = 0; I < int32(Rig->Rig.drawn.size()); ++I)
		{
			if (FCString::Stricmp(UTF8_TO_TCHAR(Model->parts[size_t(Rig->Rig.drawn[size_t(I)])].name.c_str()), TEXT("hd")) == 0
				&& FCString::Stricmp(UTF8_TO_TCHAR(Model->parts[size_t(Rig->Rig.drawnFig[size_t(I)])].name.c_str()), TEXT("hd")) == 0)
			{
				MouthHead = I;
			}
		}
		MouthBases.Reset();
		if (bSpeaking)
		{
			bMouthOpen = false;
			MouthLeft = 0.0f;
		}
	}
	bWoundCharacter = Plan.character;
	WoundCoverMask = Game.db && Plan.character ? ei::wounds::armourCover(*Game.db, Plan.armors) : 0;
	LayerNames.Reset();
	for (const std::string& L : Plan.layers)
	{
		LayerNames.Add(UTF8_TO_TCHAR(L.c_str()));
	}
	// The secondary 128 px atlas: the helm, then the weapon.
	TArray<FString> Secondary;
	for (const std::string* L : {&Plan.helmLayer, &Plan.weaponLayer})
	{
		if (!L->empty())
		{
			Secondary.Add(UTF8_TO_TCHAR(L->c_str()));
		}
	}
	HeldWeaponType = UTF8_TO_TCHAR(Plan.weaponType.c_str());
	std::vector<std::array<float, 3>> SecondarySurfaces;
	if (!Plan.helmLayer.empty())
	{
		SecondarySurfaces.push_back(Plan.helmSurface);
	}
	if (!Plan.weaponLayer.empty())
	{
		SecondarySurfaces.push_back(Plan.weaponSurface);
	}
	FigureLap(Lap, EIFigureSetupTimes().PlanMs);
	UMaterialInterface* Body = Data->LayeredMaterial(Mask, LayerNames, &Plan.surfaces);
	UMaterialInterface* SecondaryMaterial = Secondary.IsEmpty() ? Body : Data->LayeredMaterial(Mask, Secondary, &SecondarySurfaces);
	FigureLap(Lap, EIFigureSetupTimes().MaterialMs);
	if (!Build(Body, SecondaryMaterial))
	{
		return false;
	}
	Lap = FPlatformTime::Seconds();
	if (Rig)
	{
		PortraitComplexion = FaceComplexionOverride.Get(Complexion);
		const ei::Vec3 FaceBuild{float(PortraitComplexion.X), float(PortraitComplexion.Y), float(PortraitComplexion.Z)};
		const ei::heads::FaceNames Face = ei::heads::faceNames(Plan.mask, FaceBuild, Plan.hair, Plan.faceSkin);
		PortraitFigure = Face.figure.empty() ? FString() : Prefix + UTF8_TO_TCHAR(Face.figure.c_str());
		PortraitTexture = Face.texture.empty() ? FString() : Prefix + UTF8_TO_TCHAR(Face.texture.c_str());
	}
	if (!FParse::Param(FCommandLine::Get(), TEXT("EINoDetailedHeads")) && EIGraphicsSettings::On("gfx_detailed_heads"))
	{
		AttachDetailedHead(Plan);
	}
	FigureLap(Lap, EIFigureSetupTimes().HeadMs);
	return true;
}

namespace
{
// DetailedHead._fits: "figure|mask|hair" -> the face onto hd at FIT_C and hd's box there.
struct FHeadFit
{
	bool bValid = false, bTried = false;
	ei::heads::Similarity Fit;
	ei::heads::Box Box;
};
std::map<std::string, FHeadFit> HeadFits;

std::string LowerName(std::string S)
{
	for (char& C : S)
	{
		C = char(std::tolower(uint8(C)));
	}
	return S;
}
}  // namespace

bool UEIFigureComponent::PartLocalBounds(int32 Index, FBoxSphereBounds& Out) const
{
	const UStaticMeshComponent* C = PartComponents.IsValidIndex(Index) ? PartComponents[Index].Get() : nullptr;
	if (!C)
	{
		return false;
	}
	if (const UStaticMesh* Mesh = C->GetStaticMesh())
	{
		Out = Mesh->GetBounds();
		return true;
	}
	// BuildMorphs attaches the procedural mesh at the part with no offset: its own bounds are the part's.
	for (const FMorphPart& M : MorphParts)
	{
		if (M.Index == Index && M.Mesh.IsValid())
		{
			Out = M.Mesh->CalcBounds(FTransform::Identity);
			return true;
		}
	}
	return false;
}

bool UEIFigureComponent::PartBounds(const FString& Link, FBox& Out) const
{
	SynchronizePose();
	return RenderedPartBounds(Link, Out);
}

bool UEIFigureComponent::RenderedPartBounds(const FString& Link, FBox& Out) const
{
    const_cast<UEIFigureComponent*>(this)->RestoreHiddenHierarchy();
	Out = FBox(ForceInit);
	if (DetailHead && DetailHead->IsVisible() && !DetailHead->bHiddenInGame && (Link.IsEmpty() || Link == TEXT("hd")))
	{
		Out += DetailHead->Bounds.GetBox();
	}
	const std::string Want = TCHAR_TO_UTF8(*Link);
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const UStaticMeshComponent* C = PartComponents[I];
		FBoxSphereBounds Local;
		if (!C || !C->IsVisible() || C->bHiddenInGame || !PartLocalBounds(I, Local))
		{
			continue;
		}
		const size_t D = size_t(I);
		const bool bLink = Want.empty() || (Rig && D < Rig->Rig.drawn.size() && Rig->Model
			&& Rig->Model->parts[size_t(Rig->Rig.drawn[D])].name == Want);
		if (bLink)
		{
			Out += C->GetStaticMesh() ? C->Bounds.GetBox() : Local.GetBox().TransformBy(C->GetComponentTransform());
		}
	}
	return Out.IsValid != 0;
}

void UEIFigureComponent::ShownPartBoxes(TArray<TPair<FBox, FTransform>>& Out) const
{
	SynchronizePose();
	const_cast<UEIFigureComponent*>(this)->RestoreHiddenHierarchy();
	Out.Reset();
	auto Add = [&Out](const UStaticMeshComponent* C, const FBox& Box)
	{
		if (C && C->IsVisible() && !C->bHiddenInGame)
			Out.Add({Box, C->GetComponentTransform()});
	};
	if (DetailHead && DetailHead->GetStaticMesh()) Add(DetailHead, DetailHead->GetStaticMesh()->GetBoundingBox());
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		FBoxSphereBounds Local;
		if (PartLocalBounds(I, Local)) Add(PartComponents[I], Local.GetBox());
	}
}

float UEIFigureComponent::FitArena(float& RadiusCm,float& HalfHeightCm)
{
	// Keep the authority's initial fit through strength/enlarge replacements.
	// The source caches the factor on the unit; repeated calls are idempotent.
	if (bArenaFitApplied && ArenaFitFactor > 0.f) FigureRadius /= ArenaFitFactor;
	SetRelativeScale3D(FVector::OneVector);
	SynchronizePose();
	if (!Rig || !Rig->Model) return 1.f;
	// Authoritative FIG header bounds at current part origins, as
	// EIFigureGeometry.combine; rendered triangles/detail heads do not replace them.
	ei::Vec3 Lo{INFINITY,INFINITY,INFINITY}, Hi{-INFINITY,-INFINITY,-INFINITY}; bool Any=false;
	for (size_t K=0;K<Rig->Rig.drawn.size();++K)
	{
		const size_t Link=size_t(Rig->Rig.drawn[K]); if (Link>=Rig->Pos.size()) continue;
		const auto B=ei::play::figBox(Rig->Model->parts[size_t(Rig->Rig.drawnFig[K])].fig,Rig->Complexion); if (!B.valid) continue;
		const auto P=Rig->Pos[Link]; Any=true;
		Lo={FMath::Min(Lo.x,B.min.x+P.x+B.centre.x),FMath::Min(Lo.y,B.min.y+P.y+B.centre.y),FMath::Min(Lo.z,B.min.z+P.z+B.centre.z)};
		Hi={FMath::Max(Hi.x,B.max.x+P.x+B.centre.x),FMath::Max(Hi.y,B.max.y+P.y+B.centre.y),FMath::Max(Hi.z,B.max.z+P.z+B.centre.z)};
	}
	if (!Any) return 1.f;
	const FVector Span((Hi.x-Lo.x)*100,(Hi.y-Lo.y)*100,(Hi.z-Lo.z)*100);
	if (!bHasArenaFit)
	{
		const float Top=FMath::Max(10.0f,Hi.z*100.f);
		ArenaFitFactor=FMath::Min(1.0f,FMath::Min(550.0f/FMath::Max(10.0f,float(FMath::Max(Span.X,Span.Y))),360.0f/Top));
		bHasArenaFit=true;
	}
	const float Factor=ArenaFitFactor;
	SetRelativeScale3D(FVector(Factor));FigureRadius*=Factor;bArenaFitApplied=true;
	RadiusCm=FMath::Clamp(FigureRadius*100.0f,10.0f,200.0f);
	const float FigureHalf=FMath::Max(1.f,float(Span.Z)*Factor*.5f);
	HalfHeightCm=FMath::Max(RadiusCm,FigureHalf);
	if (StandingClass!=0)
	{
		for(int32 I=0;I<3;++I)PostureClasses[I]=ei::play::moveClass(FigureRadius*2.f,FigureHalf*.02f*std::array<float,3>{.2f,.6f,1.0f}[I]);
		StandingClass=PostureClasses[2];
	}
	return Factor;
}

bool UEIFigureComponent::FlyingAnchorPart(FBox& Out, bool& bModel) const
{
	Out = FBox(ForceInit);
	bModel = Rig && Rig->Model;
	if (!bModel) return false;
	for (const char* Name : {"hd", "bd", "hp"})
	{
		for (const auto& Part : Rig->Model->parts)
		{
			if (Part.name == Name)
			{
				RenderedPartBounds(UTF8_TO_TCHAR(Name), Out);
				return true;
			}
		}
	}
	return false;
}

bool UEIFigureComponent::RenderedHeadBounds(FBox& Out, bool& bHasHead, float& AuthoredHeight) const
{
    // Restore parent/world motion only; retain the no-pose-sampling contract.
    const_cast<UEIFigureComponent*>(this)->RestoreHiddenHierarchy();
	Out = FBox(ForceInit);
	bHasHead = false;
	AuthoredHeight = 180.0f;
	if (!Rig || !Rig->Model) return false;
	int32 Head = -1;
	for (size_t I = 0; I < Rig->Model->parts.size(); ++I)
		if (Rig->Model->parts[I].name == "hd") { Head = int32(I); break; }
	bHasHead = Head >= 0;
	if (!bHasHead) return RenderedPartBounds(FString(), Out);
	for (int32 I = 0; I < PartComponents.Num() && size_t(I) < Rig->Rig.drawn.size(); ++I)
	{
		const UStaticMeshComponent* Part = PartComponents[I];
		if (Part && Part->IsVisible() && !Part->bHiddenInGame && Part->GetStaticMesh()
			&& ei::enemybars::headDescendant(Rig->Rig.parent, Rig->Rig.drawn[size_t(I)], Head)) Out += Part->Bounds.GetBox();
	}
	if (DetailHead && DetailHead->IsVisible() && !DetailHead->bHiddenInGame && DetailHead->GetStaticMesh()
		&& ei::enemybars::headDescendant(Rig->Rig.parent, DetailLink, Head)) Out += DetailHead->Bounds.GetBox();
	if (Out.IsValid) return true;
	// A severed/hidden head does not borrow a lower animated body bound. Match
	// figure_half_z*2 from the authored combined FIG boxes; this rare fallback
	// reads metadata only and never evaluates/changes the rendered pose.
	double Lo = TNumericLimits<double>::Max(), Hi = -TNumericLimits<double>::Max();
	for (size_t I = 0; I < Rig->Rig.drawn.size(); ++I)
	{
		const int Link = Rig->Rig.drawn[I];
		const int Fig = I < Rig->Rig.drawnFig.size() ? Rig->Rig.drawnFig[I] : Link;
		if (Fig < 0 || size_t(Fig) >= Rig->Model->parts.size()) continue;
		const ei::sight::Box Box = ei::sight::figBox(Rig->Model->parts[size_t(Fig)].fig, Rig->Complexion);
		if (!Box.valid) continue;
		double Z = 0;
		for (int P = Link, Steps = 0; P >= 0 && size_t(P) < Rig->Rig.parent.size() && Steps < int(Rig->Rig.parent.size()); ++Steps)
		{
			if (size_t(P) < Rig->Rig.bone.size()) Z += Rig->Rig.bone[size_t(P)].z;
			P = Rig->Rig.parent[size_t(P)];
		}
		Lo = FMath::Min(Lo, Z + Box.centre.z + Box.min.z);
		Hi = FMath::Max(Hi, Z + Box.centre.z + Box.max.z);
	}
	if (Hi >= Lo) AuthoredHeight = float((Hi-Lo) * 100.0 * GetComponentScale().Z);
	return false;
}

bool UEIFigureComponent::Shown(int32 Index) const
{
	const UStaticMeshComponent* C = PartComponents.IsValidIndex(Index) ? PartComponents[Index].Get() : nullptr;
	// IsVisible also rejects HiddenInGame. Logical bones retain only the
	// authored mask here; rendered bounds continue to use IsVisible.
	return C && (C->GetVisibleFlag() || (Replaced.Contains(Index) && DetailHead && DetailHead->GetVisibleFlag()));
}

void UEIFigureComponent::ShadowState(int32& Parts, int32& Cast, int32& CastDynamic, int32& Hidden, int32& SectionsCast, int32& InRayTracing) const
{
	Parts = Cast = CastDynamic = Hidden = SectionsCast = InRayTracing = 0;
	for (const UStaticMeshComponent* Part : PartComponents)
	{
		if (!Part || !Part->GetStaticMesh())
		{
			continue;
		}
		++Parts;
		Cast += Part->CastShadow ? 1 : 0;
		CastDynamic += Part->bCastDynamicShadow ? 1 : 0;
		Hidden += (Part->bHiddenInGame || !Part->GetVisibleFlag()) ? 1 : 0;
		InRayTracing += Part->bVisibleInRayTracing ? 1 : 0;
		const FStaticMeshRenderData* Render = Part->GetStaticMesh()->GetRenderData();
		if (Render && !Render->LODResources.IsEmpty() && !Render->LODResources[0].Sections.IsEmpty() && Render->LODResources[0].Sections[0].bCastShadow)
		{
			++SectionsCast;
		}
	}
}

int32 UEIFigureComponent::EyeShadowCount() const
{
	int32 N = 0;
	for (const UStaticMeshComponent* C : EyeShadows) N += C ? 1 : 0;
	return N;
}

bool UEIFigureComponent::HasDetailedEyeShadow() const
{
	if (!DetailHead) return false;
	return EyeShadows.ContainsByPredicate([this](const UStaticMeshComponent* Shadow)
	{
		return Shadow && Shadow->CastShadow && Shadow->bCastHiddenShadow &&
			Shadow->GetStaticMesh() == DetailHead->GetStaticMesh();
	});
}

void UEIFigureComponent::SetEyeView(bool bOn)
{
	if (bEyeView != bOn)
	{
		bEyeView = bOn;
		bEyeCameraValid = false;
		ApplyEyeView(bOn);
	}
}

void UEIFigureComponent::ApplyEyeView(bool bOn)
{
	// EIUnitModel.set_first_person_view. The closed torso is made once, on entering.
	if (!Rig || !Rig->Model) return;
	const ei::UnitRig& R = Rig->Rig;
	if (!bOn)
	{
		if (PartComponents.IsValidIndex(EyeTorsoIndex) && EyeTorsoOriginal) PartComponents[EyeTorsoIndex]->SetStaticMesh(EyeTorsoOriginal);
		EyeTorsoIndex = -1;
		EyeTorsoOriginal = nullptr;
		for (int32 I = 0; I < EyeShadows.Num(); ++I)
		{
			if (EyeShadows[I]) EyeShadows[I]->DestroyComponent();
			if (PartComponents.IsValidIndex(I) && EyeCastShadow.IsValidIndex(I)) PartComponents[I]->SetCastShadow(EyeCastShadow[I]);
		}
		EyeShadows.Reset();
		if (DetailHead) DetailHead->SetCastShadow(bEyeDetailCastShadow);
		EyeCastShadow.Reset();
		EyeShiftLocal = FVector::ZeroVector;
		for (int32 I = 0; I < PartComponents.Num(); ++I)
		{
			PartComponents[I]->SetRelativeLocation(EIUnreal::PosD(Rig->Pos[R.drawn[size_t(I)]]));
		}
		return;
	}
	const auto PartNamed = [this](const char* Name)
	{
		for (size_t I = 0; I < Rig->Model->parts.size(); ++I)
		{
			if (Rig->Model->parts[I].name == Name) return int32(I);
		}
		return int32(-1);
	};
	const int32 Head = PartNamed("hd"), Left = PartNamed("lh1"), Right = PartNamed("rh1");
	ei::firstperson::Neck Neck;
	if (Head >= 0 && Left >= 0 && Right >= 0)
	{
		Neck = ei::firstperson::neckFrom(R.bone[size_t(Head)], R.bone[size_t(Left)], R.bone[size_t(Right)]);
	}
	for (int32 I = 0; I < PartComponents.Num() && Neck.valid; ++I)
	{
		const auto& Torso = Rig->Model->parts[size_t(R.drawn[size_t(I)])];
		if (Torso.name != "bd")
		{
			continue;
		}
		UStaticMeshComponent* Part = PartComponents[I];
		if (!EyeTorsoMesh)
		{
			ei::FigMesh Closed = ei::fig::build(Rig->Model->parts[size_t(R.drawnFig[size_t(I)])].fig, Rig->Complexion);
			const std::vector<ei::Vec3> Moved = ei::firstperson::closeNeck(Closed, Neck);
			EIUnreal::FMeshInput In;
			In.Positions = &Closed.positions;
			In.Normals = &Closed.normals;
			In.UV = &Closed.uv;
			In.Indices = &Closed.indices;
			EyeTorsoMesh = EIUnreal::BuildMesh(this, In, Part->GetMaterial(0));
			EyeRim.Reset();
			for (const ei::Vec3& V : Moved) EyeRim.Add(EIUnreal::PosD(V));
		}
		if (EyeTorsoMesh)
		{
			EyeTorsoOriginal = Part->GetStaticMesh();
			Part->SetStaticMesh(EyeTorsoMesh);
			Part->SetMaterial(0, Part->GetMaterial(0));
			EyeTorsoIndex = I;
			EyeCollarLocal = EIUnreal::PosD(ei::Vec3{Neck.center.x, Neck.center.y, Neck.collar});
		}
		break;
	}
	// The shadow keeps the complete original figure at its authored pose, head and hair included.
	EyeCastShadow.SetNum(PartComponents.Num());
	EyeShadows.SetNum(PartComponents.Num());
	bEyeDetailCastShadow = DetailHead && DetailHead->CastShadow;
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		UStaticMeshComponent* Part = PartComponents[I];
		EyeCastShadow[I] = Part->CastShadow;
		EyeShadows[I] = nullptr;
		const UStaticMeshComponent* Source = R.drawn[size_t(I)] == DetailLink ? DetailHead.Get() : Part;
		if (Source && Source->CastShadow && Source->GetVisibleFlag() && !Source->bHiddenInGame)
		{
			UStaticMeshComponent* Shadow = NewObject<UStaticMeshComponent>(GetOwner());
			Shadow->SetMobility(EComponentMobility::Movable);
			Shadow->SetStaticMesh(I == EyeTorsoIndex && EyeTorsoOriginal ? EyeTorsoOriginal.Get() : Source->GetStaticMesh().Get());
			Shadow->SetMaterial(0, Source->GetMaterial(0));
			Shadow->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Shadow->bReceivesDecals = false;
			Shadow->SetupAttachment(this);
			Shadow->SetHiddenInGame(true);
			Shadow->bCastHiddenShadow = true;
			Shadow->RayTracingGroupId = FigureRayTracingGroup(this);
			Shadow->SetRelativeLocationAndRotation(EIUnreal::PosD(Rig->Pos[R.drawn[size_t(I)]]), EIUnreal::Rot(Rig->Rot[R.drawn[size_t(I)]]));
			Shadow->RegisterComponent();
			EyeShadows[I] = Shadow;
		}
		Part->SetCastShadow(false);
	}
	if (DetailHead) DetailHead->SetCastShadow(false);
}

void UEIFigureComponent::AlignEyeBody(const FVector& Eye, const FVector& Right, const FVector& Bottom)
{
	SynchronizePose();
	EyeCamera=Eye;EyeRight=Right;EyeBottom=Bottom;bEyeCameraValid=true;
	ApplyEyeAlignment();
}

void UEIFigureComponent::ApplyEyeAlignment()
{
	// _align_first_person_body: only the local rendered figure moves beneath the eye;
	// its bones, hit geometry and shadow do not. The camera does not inherit idle sway.
	if (!bEyeView || !bEyeCameraValid || !PartComponents.IsValidIndex(EyeTorsoIndex) || !Rig)
	{
		return;
	}
	const FVector& Eye=EyeCamera;const FVector& Right=EyeRight;const FVector& Bottom=EyeBottom;
	const FTransform& Self = GetComponentTransform();
	const FVector OldShift = Self.TransformVector(EyeShiftLocal);
	const FTransform Chest = PartComponents[EyeTorsoIndex]->GetComponentTransform();
	const FVector Collar = Chest.TransformPosition(EyeCollarLocal) - OldShift;
	const FVector Side = FVector(Right.X, Right.Y, 0.0).GetSafeNormal();
	FVector Shift = Side * FVector::DotProduct(Eye - Collar, Side);
	const FVector Forward(Side.Y, -Side.X, 0.0);
	const double Slope = FVector::DotProduct(Bottom, Forward);
	if (Slope > 0.001)
	{
		// Put the sealed neck below the bottom frustum plane: leaning and wider
		// fields of view need more clearance than the idle pose's fixed eye offset.
		double Clearance = 0.0;
		for (const FVector& V : EyeRim)
		{
			Clearance = FMath::Max(Clearance, FVector::DotProduct(Chest.TransformPosition(V) - OldShift + Shift - Eye, Bottom) + 1.5);
		}
		Shift -= Forward * (Clearance / Slope);
	}
	EyeShiftLocal = Self.InverseTransformVector(Shift);
	const ei::UnitRig& RigLinks = Rig->Rig;
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		PartComponents[I]->SetRelativeLocation(EIUnreal::PosD(Rig->Pos[RigLinks.drawn[size_t(I)]]) + EyeShiftLocal);
	}
}

void UEIFigureComponent::AddEyeViewHiddenParts(TSet<FPrimitiveComponentId>& Hidden) const
{
	if (!Rig || !Rig->Model) return;
	if (!bEyeHiddenPartsReady)
	{
		// hd and every link under it include hair and equipped headgear.
		const std::vector<bool> Head = ei::play::severedParts(*Rig->Model, Rig->Rig.parent, 1);
		for (int32 I = 0; I < PartComponents.Num(); ++I)
		{
			if (Head[size_t(Rig->Rig.drawn[size_t(I)])]) EyeHiddenParts.Add(I);
		}
		bEyeHiddenPartsReady = true;
	}
	for (int32 I : EyeHiddenParts) Hidden.Add(PartComponents[I]->GetPrimitiveSceneId());
	if (DetailHead) Hidden.Add(DetailHead->GetPrimitiveSceneId());
}

bool UEIFigureComponent::RestEye(const FString& Idle, FVector& OutLocal)
{
	if (const FVector* Saved = RestEyes.Find(Idle))
	{
		OutLocal = *Saved;
		return true;
	}
	if (!Rig || !Rig->Model) return false;
	const ei::UnitRig& R = Rig->Rig;
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const int Link = R.drawn[size_t(I)];
		const UStaticMesh* Mesh = PartComponents[I]->GetStaticMesh();
		if (!Mesh || Rig->Model->parts[size_t(Link)].name != "hd" ||
			Rig->Model->parts[size_t(R.drawnFig[size_t(I)])].name != "hd") continue;
		// EIUnitModel.view_eye_offset uses the authored idle's first frame
		// for the stance. Walking, attacking and casting cannot shake the eye.
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const ei::AnimClip* Clip = Data && !Idle.IsEmpty() ? Data->Clip(TemplateName, Idle) : nullptr;
		std::vector<ei::Vec3> Positions;
		std::vector<ei::Quat> Rotations;
		ei::anim::pose(*Rig->Model, R.parent, R.bone, Clip, 0.0f, R.heightK, Positions, Rotations);
		const FBoxSphereBounds HeadBounds = Mesh->GetBounds();
		const FVector Eye = HeadBounds.Origin + FVector::UpVector * (0.3 * HeadBounds.BoxExtent.Z);
		OutLocal = FTransform(EIUnreal::Rot(Rotations[Link]), EIUnreal::PosD(Positions[Link])).TransformPosition(Eye);
		RestEyes.Add(Idle, OutLocal);
		return true;
	}
	return false;
}

void UEIFigureComponent::AttachDetailedHead(const ei::gear::Plan& Plan)
{
	// Not with a helmet (its meshes and armoured hair fit the original hd).
	const auto Hd = Plan.meshFor.find("hd");
	if (!Plan.helmLayer.empty() || Hd == Plan.meshFor.end() || Hd->second != "hd" || !Rig)
	{
		return;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const FString Prefix = Data->AssetPrefix(TemplateName);
	const FString FaceTexture = Data->AssetName(PortraitTexture);
	const ei::FigModel* Face = PortraitFigure.IsEmpty() ? nullptr : Data->Model(PortraitFigure);
	if (!Face || !ei::heads::interfaceFace(*Face, Plan.commander) || !Data->AssetGame(TemplateName).loadImage(TCHAR_TO_UTF8(*FaceTexture)).valid())
	{
		return;
	}
	const ei::FigModel::Part* FacePart = nullptr;
	for (const ei::FigModel::Part& P : Face->parts)
	{
		if (P.hasFig)
		{
			FacePart = &P;
			break;
		}
	}
	// The drawn hd and hair.
	const ei::FigModel& Model = *Rig->Model;
	const ei::UnitRig& R = Rig->Rig;
	int32 Head = -1;
	TArray<int32> Hair;
	for (int32 I = 0; I < int32(R.drawn.size()); ++I)
	{
		const std::string Link = LowerName(Model.parts[size_t(R.drawn[size_t(I)])].name);
		const std::string Fig = LowerName(Model.parts[size_t(R.drawnFig[size_t(I)])].name);
		if (Link == "hd" && Fig == "hd")
		{
			Head = I;
		}
		else if (!Plan.hairPart.empty() && Fig == Plan.hairPart)
		{
			Hair.Add(I);
		}
	}
	if (!FacePart || Head < 0)
	{
		return;
	}
	const ei::Fig& HeadFig = Model.parts[size_t(R.drawnFig[size_t(Head)])].fig;
	FHeadFit& F = HeadFits[std::string(TCHAR_TO_UTF8(*Data->AssetKey(TemplateName))) + "|" + TCHAR_TO_UTF8(*PortraitFigure) + "|" + Plan.mask + "|" + Plan.hairPart];
	if (!F.bTried)
	{
		F.bTried = true;
		const ei::FigMesh HeadMesh = ei::fig::build(HeadFig, ei::heads::FitComplexion);
		std::vector<ei::Vec3> Dst = ei::heads::distinct(HeadMesh.positions);
		for (int32 I : Hair)
		{
			// The hair hangs under hd at its bone offset (FIT_C).
			const ei::FigModel::Part& P = Model.parts[size_t(R.drawnFig[size_t(I)])];
			const ei::FigModel::Part& Link = Model.parts[size_t(R.drawn[size_t(I)])];
			const ei::Vec3 Off = Link.bone.size() >= 24 ? ei::fig::bonePos(Link.bone, ei::heads::FitComplexion) : ei::Vec3{};
			for (const ei::Vec3& V : ei::heads::distinct(ei::fig::build(P.fig, ei::heads::FitComplexion).positions))
			{
				Dst.push_back({V.x + Off.x, V.y + Off.y, V.z + Off.z});
			}
		}
		const std::vector<ei::Vec3> Src = ei::heads::distinct(ei::fig::build(FacePart->fig, ei::heads::FitComplexion).positions);
		if (Src.size() >= 4 && Dst.size() >= 4)
		{
			F.Fit = ei::heads::fit(Src, Dst);
			F.Box = ei::heads::bounds(HeadMesh.positions);
			F.bValid = F.Box.valid();
		}
	}
	if (!F.bValid)
	{
		return;
	}
	// The unit's own head box (its complexion) stretches the fit per axis;
	// the protagonist's uniformly (bPreserveFace).
	const ei::heads::Box Box = ei::heads::bounds(ei::fig::build(HeadFig, Rig->Complexion).positions);
	const ei::heads::Similarity T = F.Fit.then(ei::heads::stretch(F.Box, Box, bPreserveFace));
	ei::FigMesh M = ei::fig::build(FacePart->fig, ei::heads::FitComplexion);
	for (ei::Vec3& V : M.positions)
	{
		V = T.apply(V);
	}
	for (ei::Vec3& N : M.normals)
	{
		N = T.turn(N);
	}
	for (ei::Vec2& UV : M.uv)
	{
		UV = ei::heads::faceUV(UV);
	}
	UMaterialInstanceDynamic* Material = Data->FigureMaterial(PortraitTexture);
	DetailFaceTexture = FaceTexture;
	DetailFacePrefix = Prefix;
	if (Material)
	{
		// _material: the skin surface response on the whole face (gfx_materials;
		// the face paintings are used by the portrait heads alone).
		constexpr ei::surface::Profile Skin = ei::surface::Skin;
		Material->SetScalarParameterValue(TEXT("Roughness"), Skin.roughness);
		Material->SetScalarParameterValue(TEXT("Metallic"), Skin.metal);
		Material->SetScalarParameterValue(TEXT("Specular"), 0.1f + 0.4f * Skin.highlight);
	}
	EIUnreal::FMeshInput In;
	In.Positions = &M.positions;
	In.Normals = &M.normals;
	In.UV = &M.uv;
	In.Indices = &M.indices;
	UStaticMesh* Mesh = EIUnreal::BuildMesh(this, In, Material);
	if (!Mesh)
	{
		return;
	}
	if (bEyeView) ApplyEyeView(false);
	DetailHead = NewObject<UStaticMeshComponent>(GetOwner());
	DetailHead->SetMobility(EComponentMobility::Movable);
	DetailHead->bReceivesDecals = false;
	DetailHead->SetStaticMesh(Mesh);
	DetailHead->SetMaterial(0, Material);
	DetailHead->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	DetailHead->RayTracingGroupId = FigureRayTracingGroup(this);
	DetailHead->SetupAttachment(PartComponents[Head]);
	// Scouting hides presentation without overwriting authored part masks.
	DetailHead->SetHiddenInGame(bHiddenInGame);
	DetailHead->RegisterComponent();
	DetailLink = R.drawn[size_t(Head)];
	Replaced = Hair;
	Replaced.Add(Head);
	for (int32 I : Replaced)
	{
		PartComponents[I]->SetVisibility(false);
	}
	if (bEyeView) ApplyEyeView(true);
}


bool UEIFigureComponent::FigureCentre(FVector& OutLocal) const
{
	SynchronizePose();
	FBox Box(ForceInit);
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const UStaticMeshComponent* C = PartComponents[I];
		FBoxSphereBounds B;
		if (!Shown(I) || !PartLocalBounds(I, B))
		{
			continue;
		}
		const FVector At = C->GetRelativeLocation() + B.Origin;
		Box += FBox(At - B.BoxExtent, At + B.BoxExtent);
	}
	if (!Box.IsValid)
	{
		return false;
	}
	OutLocal = Box.GetCenter();
	return true;
}

bool UEIFigureComponent::PartBoxPoint(const FString& Name, const FVector& ExtentEI, FVector& OutLocation) const
{
	SynchronizePose();
	if (!Rig.IsValid() || !Rig->Model)
	{
		return false;
	}
	const std::string Want = TCHAR_TO_UTF8(*Name.ToLower());
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		std::string Part = Rig->Model->parts[size_t(Rig->Rig.drawn[size_t(I)])].name;
		for (char& Ch : Part)
		{
			Ch = char(std::tolower(uint8(Ch)));
		}
		const UStaticMeshComponent* C = PartComponents[I];
		FBoxSphereBounds B;
		if (Part != Want || !Shown(I) || !PartLocalBounds(I, B))
		{
			continue;
		}
		// The mesh's local axes are EI's with y negated (cm).
		const FVector Local(B.Origin.X + ExtentEI.X * B.BoxExtent.X, B.Origin.Y - ExtentEI.Y * B.BoxExtent.Y, B.Origin.Z + ExtentEI.Z * B.BoxExtent.Z);
		OutLocation = C->GetComponentTransform().TransformPosition(Local);
		return true;
	}
	return false;
}

bool UEIFigureComponent::PartPoint(const FString& Name, FVector& OutLocation, float& OutRadiusM, FVector2D* OutExtentM) const
{
	SynchronizePose();
	if (!Rig.IsValid() || !Rig->Model)
	{
		return false;
	}
	const std::string Want = TCHAR_TO_UTF8(*Name.ToLower());
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const int32 Link = Rig->Rig.drawn[size_t(I)];
		std::string Part = Rig->Model->parts[size_t(Link)].name;
		for (char& Ch : Part)
		{
			Ch = char(std::tolower(uint8(Ch)));
		}
		const UStaticMeshComponent* C = PartComponents[I];
		if (Part == Want && C && Shown(I))
		{
			OutLocation = C->GetComponentLocation();
			FBoxSphereBounds B;
			const bool bMesh = PartLocalBounds(I, B);
			OutRadiusM = bMesh ? float(B.SphereRadius * C->GetComponentScale().GetMax()) / 100.0f : 0.0f;
			if (OutExtentM && bMesh)
			{
				// Unreal y is EI -y: the EI maximum is minus the Unreal minimum.
				*OutExtentM = FVector2D((B.Origin.X + B.BoxExtent.X) / 100.0, -(B.Origin.Y - B.BoxExtent.Y) / 100.0);
			}
			return true;
		}
	}
	return false;
}

void UEIFigureComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// Children first, as Build does (the face before its parent part).
	if (DetailHead) DetailHead->DestroyComponent();
	DetailHead = nullptr;
	for (FMorphPart& M : MorphParts) if (M.Mesh.IsValid()) M.Mesh->DestroyComponent();
	MorphParts.Reset();
	for (UStaticMeshComponent* Shadow : EyeShadows) if (Shadow) Shadow->DestroyComponent();
	EyeShadows.Reset();
	for (UStaticMeshComponent* Part : PartComponents) if (Part) Part->DestroyComponent();
	PartComponents.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

int32 UEIFigureComponent::OwnPartsAlive() const
{
	int32 N = 0;
	for (const UStaticMeshComponent* Part : PartComponents) N += IsValid(Part) ? 1 : 0;
	return N + (IsValid(DetailHead) ? 1 : 0);
}

bool UEIFigureComponent::Build(UMaterialInterface* Body, UMaterialInterface* Secondary)
{
    RestoreHiddenHierarchy();
    // Re-dressing in the eye view: the variant is made again from the new parts.
    EyeTorsoMesh = nullptr;
    // The face is a separate child of hd. Destroy it before its old parent,
    // otherwise SceneComponent destruction reparents a stale visible face here.
    if (DetailHead) DetailHead->DestroyComponent();
    DetailHead=nullptr; DetailLink=-1; Replaced.Reset();
	// The morph meshes are children of the parts: destroyed first, as the face.
	for (FMorphPart& M : MorphParts) if (M.Mesh.IsValid()) M.Mesh->DestroyComponent();
	MorphParts.Reset();
	bArenaFitApplied = false;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	for (UStaticMeshComponent* Old : PartComponents)
	{
		if (Old)
		{
			Old->DestroyComponent();
		}
	}
	PartComponents.Reset();
	bWeaponsMasked = false;
	WeaponWasVisible.Reset();
	EyeHiddenParts.Reset();
	RestEyes.Reset();
	bEyeHiddenPartsReady = false;
	ShownSevered = 0;
	const ei::UnitRig& R = Rig->Rig;
	Rig->Vertices.assign(R.drawn.size(), {});
	double Lap = FPlatformTime::Seconds();
	for (size_t I = 0; I < R.drawn.size(); ++I)
	{
		const auto& PartData = Rig->Model->parts[size_t(R.drawnFig[I])];
		UMaterialInterface* Material = R.drawnAtlas[I] ? Secondary : Body;
		// A part with a sheet of its own on its back (GitHub #139: the Hadagan plate's black inner shell under each
		// arm pad; #297: the Hadagan leggings' flap, whose inner sheet showed the skin at the groin) is drawn with back
		// faces culled, as Godot draws every figure part (unit_model.gd cull_back).
		if (PartHasBackSheet(PartData.fig))
		{
			Material = Data->WithBackfaceCulling(Material);
		}
		UStaticMesh* Mesh = Data->PartMesh(PartData.fig, Rig->Complexion, Material);
		FigureLap(Lap, EIFigureSetupTimes().PartMeshMs);
		UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(GetOwner());
		Part->SetMobility(EComponentMobility::Movable);
		Part->bReceivesDecals = false;  // a blood pool under a body stays on the ground
		Part->SetStaticMesh(Mesh);
		Part->SetMaterial(0, Material);
		Part->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Part->RayTracingGroupId = FigureRayTracingGroup(this);
		Part->SetupAttachment(this);
		Part->SetHiddenInGame(bHiddenInGame);
		FigureLap(Lap, EIFigureSetupTimes().PartComponentMs);
		Part->RegisterComponent();
		PartComponents.Add(Part);
		FigureLap(Lap, EIFigureSetupTimes().PartRegisterMs);
		++EIFigureSetupTimes().Parts;
	}
	BuildMorphs();
	FigureLap(Lap, EIFigureSetupTimes().MorphMs);
	Clips = Data->ClipNames(TemplateName);
	const FString Idle = FindClip({TEXT("cidle"), TEXT("cidle01")});
	// _measure_figure after model.act("idle", 1, 0.0): code_for's idle of the state a new figure stands in, with the
	// weapon it holds; the neutral one where the rig has one.
	const FString Picked = Data->PickClip(TemplateName, TEXT("idle"), int32(Data->HasNeutral(TemplateName) ? ei::anim::ST_NEUTRAL : ei::anim::ST_ATTACK),
		int32(ei::gear::weaponBit(TCHAR_TO_UTF8(*HeldWeaponType))), 0);
	const FString Measured = Picked.IsEmpty() ? Idle : Picked;
	const ei::AnimClip* MeasuredClip = Measured.IsEmpty() ? nullptr : Data->Clip(TemplateName, Measured);
	FigureLap(Lap, EIFigureSetupTimes().ClipMs);
	FigureRadius = ei::play::figureRadius(*Rig->Model, Rig->Rig, Rig->Complexion, bCharacterFigure, &FigureHalfZ, MeasuredClip);
	FigureLap(Lap, EIFigureSetupTimes().RadiusMs);
	// A new rig needs its own pose even when its idle clip has the same name.
	if (!Play(Idle, 1.0f, 0.0f, true))
	{
		Play(FString(), 1.0f, 0.0f, true);
	}
	FigureLap(Lap, EIFigureSetupTimes().PoseMs);
	WoundLayer = nullptr;
	ApplyWounds();  // rebuilt parts show the current wounds
	if (bWeaponMask) ApplyWeaponMask();  // a rebuilt figure hides its new weapon during an unarmed clip
	if (bEyeView) ApplyEyeView(true);
	FigureLap(Lap, EIFigureSetupTimes().WoundMs);
	return true;
}

UMaterialInstanceDynamic* UEIFigureComponent::OwnMaterial(UMeshComponent* Part, int32 Slot)
{
	UMaterialInterface* M = Part->GetMaterial(Slot);
	UMaterialInstanceDynamic* D = Cast<UMaterialInstanceDynamic>(M);
	if (D && D->GetOuter() == GetOwner())
	{
		return D;
	}
	if (!M)
	{
		return nullptr;
	}
	// A shared cached instance: a new instance of its base material with its
	// overrides (Tex, Sharp, Surface...) copied, not an instance parented to it.
	UMaterialInstanceDynamic* Shared = D;
	D = UMaterialInstanceDynamic::Create(Shared && Shared->Parent ? Shared->Parent.Get() : M, GetOwner());
	if (Shared)
	{
		D->CopyParameterOverrides(Shared);
	}
	Part->SetMaterial(Slot, D);
	return D;
}

void UEIFigureComponent::SetWounds(const uint8* Levels)
{
	if (FMemory::Memcmp(Levels, WoundLevels, sizeof(WoundLevels)) == 0)
	{
		return;
	}
	FMemory::Memcpy(WoundLevels, Levels, sizeof(WoundLevels));
	ApplyWounds();
}

void UEIFigureComponent::ShowWounds(const ei::play::Body& Body)
{
	ei::wounds::Levels Wounds = ei::wounds::levels(Body, bWoundCharacter, WoundCoverMask);
	// Smoke screenshots: -EIForceWounds=<1..3> shows every part at that level.
	static const int32 Forced = [] { int32 L = 0; FParse::Value(FCommandLine::Get(), TEXT("EIForceWounds="), L); return FMath::Clamp(L, 0, 3); }();
	if (Forced > 0 && !Body.empty) Wounds.fill(uint8(Forced));
	SetWounds(Wounds.data());
}

void UEIFigureComponent::ApplyWounds()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UTexture2D* Layer = Data && !FParse::Param(FCommandLine::Get(), TEXT("EINoWounds")) ? Data->WoundTexture(WoundMask, WoundLevels, bWoundCharacter) : nullptr;
	if (Layer == WoundLayer && Layer)
	{
		return;
	}
	WoundLayer = Layer;
	TArray<UMeshComponent*> Drawn;
	DrawnMeshes(Drawn, false);  // the face painting has no wound layer
	for (UMeshComponent* Part : Drawn)
	{
		for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
		{
			// Unwounded parts keep the shared material until a first wound.
			UMaterialInstanceDynamic* D = Layer ? OwnMaterial(Part, Slot) : Cast<UMaterialInstanceDynamic>(Part->GetMaterial(Slot));
			if (!D || D->GetOuter() != GetOwner())
			{
				continue;
			}
			if (Layer)
			{
				D->SetTextureParameterValue(TEXT("Wound"), Layer);
			}
			D->SetScalarParameterValue(TEXT("WoundOn"), Layer ? 1.0f : 0.0f);
		}
	}
}

int32 UEIFigureComponent::WoundedParts() const
{
	int32 N = 0;
	for (const UStaticMeshComponent* Part : PartComponents)
	{
		float V = 0.0f;
		const UMaterialInterface* M = Part ? Part->GetMaterial(0) : nullptr;
		N += M && M->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("WoundOn")), V) && V > 0.5f ? 1 : 0;
	}
	return N;
}

bool UEIFigureComponent::ThrowsSevered(const AActor* Body, bool bFresh)
{
	return bFresh && Body && Body->WasRecentlyRendered(0.5f);
}

int32 UEIFigureComponent::ShowSevered(int32 Mask, bool bFresh)
{
	return SetSevered(Mask, ThrowsSevered(GetOwner(), bFresh), FVector::ZeroVector);
}

void UEIFigureComponent::SetupWorldFigure(USceneComponent* Parent)
{
	bWeaponMask = true;  // AUD-8287463: unarmed clips hide the held weapon
	SetHiddenPoseDeferred(!FParse::Param(FCommandLine::Get(), TEXT("EINoHiddenPoseCache")));
	SetupAttachment(Parent);
	// Models face EI -Y (UE +Y) in their authored pose. AI sight, movement and attack orders use the body's +X.
	// Keep that basis change on the world figure, including its equipped parts and spell attachment points.
	SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
}

void UEIFigureComponent::SetupFace(bool bPreserve, const TOptional<FVector>& Authored)
{
	bPreserveFace = bPreserve;
	FaceComplexionOverride = Authored;
}

FEIFigureCarry UEIFigureComponent::CaptureCarry() const
{
	FEIFigureCarry Out;
	Out.Clip = ClipName;
	Out.Time = ClipTime();
	Out.Rate = ClipRate();
	Out.Severed = ShownSevered;
	Out.Gait = CaptureDirectGait();
	Out.Template = TemplateName;
	if (BlendLeft > 0.0f && BlendTotal > 0.0f && Previous)
	{
		Out.BlendFrom = PreviousName;
		Out.BlendFromTime = PreviousTime;
		Out.BlendFromRate = PreviousCycleRate;
		Out.BlendTotal = BlendTotal;
		Out.BlendLeft = BlendLeft;
	}
	return Out;
}

void UEIFigureComponent::RestoreCarry(const FEIFigureCarry& Carry)
{
	// Build cleared the shown chains: show them again; a cut limb never flies twice. A replica's next live wound update
	// then throws only chains newly cut since (ShowSevered).
	SetSevered(Carry.Severed, false);
	if (!Carry.Clip.IsEmpty()) Resume(Carry.Clip, Carry.Rate, Carry.Time);
	// The cross-fade goes on on the same template (AUD-c232ba6): Resume poses the current clip alone.
	if (Current && !Carry.BlendFrom.IsEmpty() && Carry.BlendLeft > 0.0f && Carry.Template == TemplateName)
	{
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		if (const ei::AnimClip* From = Data ? Data->Clip(TemplateName, Carry.BlendFrom) : nullptr)
		{
			Previous = From;
			PreviousName = Carry.BlendFrom;
			PreviousTime = Carry.BlendFromTime;
			PreviousCycleRate = Carry.BlendFromRate;
			BlendTotal = Carry.BlendTotal;
			BlendLeft = FMath::Min(Carry.BlendLeft, Carry.BlendTotal);
			ApplyPose();
		}
	}
	// An in-place rebuild of the same model keeps its direct pose (SetupGear keeps it, with the lower clip code its
	// unit asked for); a new figure or model takes the captured gait. After Resume: the stride follows the upper clip.
	if (!DirectPose) RestoreDirectGait(Carry.Gait);
}

int32 UEIFigureComponent::SetSevered(int32 Mask, bool bThrow, const FVector& Outward)
{
	// gfx_severed_limbs off: as the original, the part stays on the body, bloodied.
	if (!EIGraphicsSettings::On("gfx_severed_limbs"))
	{
		Mask = 0;
	}
	if (!Rig || Mask == ShownSevered)
	{
		return 0;
	}
	if (!bFollowsPose) ApplyPose();  // throw from the pose on screen; a doll already stands in its unit's pose (GAP-93e7eb4)
	const int32 Added = Mask & ~ShownSevered;
	const std::vector<bool> Was = ei::play::severedParts(*Rig->Model, Rig->Rig.parent, ShownSevered);
	const std::vector<bool> Now = ei::play::severedParts(*Rig->Model, Rig->Rig.parent, Mask);
	ShownSevered = Mask;
	int32 Thrown = 0;
	// A board hidden by scouting did not throw rendered limbs before the
	// display channel was separated from authored visibility. Keep that rule.
	if (bThrow && !bHiddenInGame)
	{
		// One limb per newly cut chain: the parts under that severed node.
		for (int32 K = 0; K < 6; ++K)
		{
			if (!(Added & (1 << K)))
			{
				continue;
			}
			const std::vector<bool> Chain = ei::play::severedParts(*Rig->Model, Rig->Rig.parent, 1 << K);
			TArray<UStaticMeshComponent*> Parts;
			for (int32 I = 0; I < PartComponents.Num(); ++I)
			{
				const int32 Link = Rig->Rig.drawn[size_t(I)];
				if (Chain[size_t(Link)] && !Was[size_t(Link)] && PartComponents[I]->IsVisible())
				{
					Parts.Add(PartComponents[I]);
				}
			}
			// The worn face leaves with its head (SeveredLimb copies the chain).
			if (DetailHead && DetailHead->IsVisible() && DetailLink >= 0 && Chain[size_t(DetailLink)] && !Was[size_t(DetailLink)])
			{
				Parts.Add(DetailHead);
			}
			if (Parts.IsEmpty())
			{
				continue;
			}
			// SeveredLimb.throw on every seat (ONE-severed): outward from the body's axis, the cut chain's place from
			// the unit's (a given direction is a test's).
			FVector Mid = FVector::ZeroVector;
			for (const UStaticMeshComponent* P : Parts) Mid += P->GetComponentLocation();
			Mid /= float(Parts.Num());
			const FVector2D Out = FVector2D(Outward.IsNearlyZero() ? Mid - GetComponentLocation() : Outward).GetSafeNormal();
			const ei::play::LimbThrow T = ei::play::limbThrow({float(Out.X), float(Out.Y)}, FMath::FRand(), FMath::FRand(), FMath::FRand());
			FActorSpawnParameters Params;
			Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
			if (AEISeveredLimb* Limb = GetWorld()->SpawnActor<AEISeveredLimb>(AEISeveredLimb::StaticClass(), GetComponentLocation(), FRotator::ZeroRotator, Params))
			{
				Limb->Launch(Parts, FVector(T.velocity.x, T.velocity.y, T.velocity.z) * 100.0f, T.spin);
				++Thrown;
			}
		}
	}
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const bool bIntact = !Now[size_t(Rig->Rig.drawn[size_t(I)])];
		const bool bShow = bIntact && !Replaced.Contains(I);
		if (bWeaponsMasked && WeaponPart(I))
		{
			WeaponWasVisible.SetNum(PartComponents.Num());
			WeaponWasVisible[I] = bShow;
			PartComponents[I]->SetVisibility(false);
		}
		else
		{
			PartComponents[I]->SetVisibility(bShow);
		}
		if (EyeShadows.IsValidIndex(I) && EyeShadows[I]) EyeShadows[I]->SetCastShadow(bIntact);
	}
	if (DetailHead && DetailLink >= 0)
	{
		DetailHead->SetVisibility(!Now[size_t(DetailLink)]);
	}
	return Thrown;
}

bool UEIFigureComponent::WeaponPart(int32 Index) const
{
	return Rig && Index >= 0 && size_t(Index) < Rig->Rig.drawnWeapon.size() && Rig->Rig.drawnWeapon[size_t(Index)] != 0;
}

void UEIFigureComponent::ApplyWeaponMask()
{
	// unit_model.gd _update_weapon_visibility: the playing ADB record decides; no record leaves the meshes as they are.
	// Only the meshes go: the mounts keep their pose, so an armed clip shows the weapon in hand again.
	if (!Rig || ClipName.IsEmpty()) return;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const TArray<ei::anim::AdbClip>* Records = Data ? Data->AdbClips(TemplateName) : nullptr;
	const ei::anim::AdbClip* Record = Records ? Records->FindByPredicate([this](const ei::anim::AdbClip& C)
		{ return ClipName.Equals(UTF8_TO_TCHAR(C.name.c_str()), ESearchCase::IgnoreCase); }) : nullptr;
	if (!Record) return;
	const bool bHide = !Record->armed();
	if (bHide == bWeaponsMasked) return;
	bWeaponsMasked = bHide;
	WeaponWasVisible.SetNum(PartComponents.Num());
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		if (!PartComponents[I] || !WeaponPart(I)) continue;
		if (bHide)
		{
			WeaponWasVisible[I] = PartComponents[I]->GetVisibleFlag();
			PartComponents[I]->SetVisibility(false);
		}
		else
		{
			PartComponents[I]->SetVisibility(WeaponWasVisible[I]);
		}
	}
}

bool UEIFigureComponent::HasClip(const FString& Clip) const
{
	return Clips.Contains(Clip.ToLower());
}

FString UEIFigureComponent::FindClip(std::initializer_list<const TCHAR*> Names) const
{
	for (const TCHAR* Name : Names)
	{
		if (Clips.Contains(FString(Name)))
		{
			return Name;
		}
	}
	for (const TCHAR* Name : Names)
	{
		for (const FString& C : Clips)
		{
			if (C.StartsWith(Name))
			{
				return C;
			}
		}
	}
	return FString();
}

float UEIFigureComponent::ClipFrame() const
{
	if (!Current)
	{
		return 0.0f;
	}
	const float T = Current->loop && Current->length > 0.0f ? FMath::Fmod(FMath::Max(Time, 0.0f), Current->length)
		: FMath::Clamp(Time, 0.0f, Current->length);
	return T * ei::anim::FPS;
}

bool UEIFigureComponent::DirectStepClock(FString& Clip, float& Frame, bool& bReverse) const
{
	if (!DirectPose)
	{
		return false;
	}
	const auto& D = *DirectPose;
	if (!D.bEligible || !D.Lower || D.LowerName.IsEmpty() || D.State.weight <= 0.0f)
	{
		return false;
	}
	Clip = D.LowerName;
	Frame = D.State.phase * ei::anim::FPS;
	bReverse = D.State.playbackDirection < 0.0f;
	return true;
}

namespace
{
// AUD-953f21f: a morphing part (a Wisp's, a Banshee's attack) is drawn by its procedural mesh at the blend
// ApplyMorphs last set, not at the part's rest shape: the posed queries (picking, the Arena's on-part test) read
// those positions. False for a part without a morph or one not blended yet (its rest shape is drawn).
template <class FMorphs>
bool MorphedPositions(const FMorphs& Morphs, int32 Index, std::vector<ei::Vec3>& Out)
{
	static const std::vector<ei::Vec3> None;
	for (const auto& M : Morphs)
	{
		if (M.Index != Index || !M.Morph || (M.A < 0 && M.B < 0)) continue;
		ei::anim::morphPositions(M.Rest, M.Vertex, M.A >= 0 ? M.Morph->frames[size_t(M.A)] : None,
			M.B >= 0 ? M.Morph->frames[size_t(M.B)] : None, M.T, Out);
		return !Out.empty();
	}
	return false;
}
}  // namespace

bool UEIFigureComponent::PartVertices(const FString& Name, std::vector<ei::Vec3>& OutPoints, FVector2D& OutForward, float& OutBottom) const
{
	SynchronizePose();
	if (!Rig.IsValid() || !Rig->Model)
	{
		return false;
	}
	const std::string Want = TCHAR_TO_UTF8(*Name.ToLower());
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const UStaticMeshComponent* C = PartComponents[I];
		std::string Part = Rig->Model->parts[size_t(Rig->Rig.drawn[size_t(I)])].name;
		for (char& Ch : Part)
		{
			Ch = char(std::tolower(uint8(Ch)));
		}
		if (Part != Want || !C || !Shown(I))
		{
			continue;
		}
		std::vector<ei::Vec3>& Local = Rig->Vertices[size_t(I)];
		if (Local.empty())
		{
			Local = ei::fig::build(Rig->Model->parts[size_t(Rig->Rig.drawnFig[size_t(I)])].fig, Rig->Complexion).positions;
		}
		std::vector<ei::Vec3> Morphed;
		const std::vector<ei::Vec3>& Shape = MorphedPositions(MorphParts, I, Morphed) ? Morphed : Local;
		const FTransform& X = C->GetComponentTransform();
		OutPoints.clear();
		OutPoints.reserve(Shape.size());
		for (const ei::Vec3& V : Shape)
		{
			const FVector W = X.TransformPosition(EIUnreal::PosD(V)) / 100.0;
			OutPoints.push_back({float(W.X), float(-W.Y), float(W.Z)});
		}
		const FVector Y = X.GetUnitAxis(EAxis::Y);
		OutForward = FVector2D(Y.X, -Y.Y);
		OutBottom = float(C->Bounds.GetBox().Min.Z / 100.0);
		return true;
	}
	return false;
}

void UEIFigureComponent::EachPartVertices(TFunctionRef<void(const std::vector<ei::Vec3>&)> Visit) const
{
	SynchronizePose();
	if (!Rig.IsValid() || !Rig->Model)
	{
		return;
	}
	const int32 Count = FMath::Min(PartComponents.Num(), int32(Rig->Rig.drawn.size()));
	// PartVertices(Name) answers with the first visible part of that name: find it once per name.
	std::vector<std::string> Names(size_t(Rig->Rig.drawn.size()));
	for (size_t I = 0; I < Names.size(); ++I)
	{
		Names[I] = Rig->Model->parts[size_t(Rig->Rig.drawn[I])].name;
		for (char& Ch : Names[I]) Ch = char(std::tolower(uint8(Ch)));
	}
	std::map<std::string, int32> First;
	for (int32 I = 0; I < Count; ++I)
	{
		if (PartComponents[I] && Shown(I)) First.emplace(Names[size_t(I)], I);
	}
	std::vector<ei::Vec3> Points;
	for (size_t N = 0; N < Names.size(); ++N)
	{
		const auto Found = First.find(Names[N]);
		if (Found == First.end()) continue;
		const int32 I = Found->second;
		std::vector<ei::Vec3>& Local = Rig->Vertices[size_t(I)];
		if (Local.empty())
		{
			Local = ei::fig::build(Rig->Model->parts[size_t(Rig->Rig.drawnFig[size_t(I)])].fig, Rig->Complexion).positions;
		}
		std::vector<ei::Vec3> Morphed;
		const std::vector<ei::Vec3>& Shape = MorphedPositions(MorphParts, I, Morphed) ? Morphed : Local;
		const FTransform& X = PartComponents[I]->GetComponentTransform();
		Points.clear();
		Points.reserve(Shape.size());
		for (const ei::Vec3& V : Shape)
		{
			const FVector W = X.TransformPosition(EIUnreal::PosD(V)) / 100.0;
			Points.push_back({float(W.X), float(-W.Y), float(W.Z)});
		}
		Visit(Points);
	}
}

bool UEIFigureComponent::PartRest(const FString& Name, std::vector<ei::Vec3>& OutRest, FVector& OutScale) const
{
	if (!Rig.IsValid() || !Rig->Model)
	{
		return false;
	}
	const std::string Want = TCHAR_TO_UTF8(*Name.ToLower());
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const UStaticMeshComponent* C = PartComponents[I];
		std::string Part = Rig->Model->parts[size_t(Rig->Rig.drawn[size_t(I)])].name;
		for (char& Ch : Part)
		{
			Ch = char(std::tolower(uint8(Ch)));
		}
		if (Part != Want || !C || !Shown(I))
		{
			continue;
		}
		std::vector<ei::Vec3>& Local = Rig->Vertices[size_t(I)];
		if (Local.empty())
		{
			Local = ei::fig::build(Rig->Model->parts[size_t(Rig->Rig.drawnFig[size_t(I)])].fig, Rig->Complexion).positions;
		}
		OutRest = Local;
		OutScale = C->GetComponentTransform().GetScale3D();
		return true;
	}
	return false;
}

float UEIFigureComponent::ClipLength() const
{
	return Current ? Current->length : 0.0f;
}

float UEIFigureComponent::HeightK() const
{
	return Rig ? Rig->Rig.heightK * (bHasArenaFit ? ArenaFitFactor : 1.f) : 1.0f;
}

int32 UEIFigureComponent::SetPartsTexture(const FString& Prefix, const FString& ExceptPrefix, const FString& Texture)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Rig || !Rig->Model)
	{
		return 0;
	}
	UMaterialInterface* Material = Data->FigureMaterial(Texture);
	const ei::UnitRig& R = Rig->Rig;
	int32 Changed = 0;
	for (int32 I = 0; I < PartComponents.Num() && I < int32(R.drawn.size()); ++I)
	{
		const FString Name = FString(UTF8_TO_TCHAR(Rig->Model->parts[size_t(R.drawn[size_t(I)])].name.c_str())).ToLower();
		if (PartComponents[I] && Name.StartsWith(Prefix) && (ExceptPrefix.IsEmpty() || !Name.StartsWith(ExceptPrefix)))
		{
			PartComponents[I]->SetMaterial(0, Material);
			++Changed;
		}
	}
	return Changed;
}

bool UEIFigureComponent::ReplacePartShape(const FString& PartName, const FString& DonorName, UMaterialInterface* Material)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Rig || !Rig->Model)
	{
		return false;
	}
	const ei::UnitRig& R = Rig->Rig;
	const ei::Fig* Donor = nullptr;
	for (const auto& Part : Rig->Model->parts)
	{
		if (FString(UTF8_TO_TCHAR(Part.name.c_str())).Equals(DonorName, ESearchCase::IgnoreCase))
		{
			Donor = &Part.fig;
		}
	}
	for (int32 I = 0; Donor && I < PartComponents.Num() && I < int32(R.drawn.size()); ++I)
	{
		const FString Name = UTF8_TO_TCHAR(Rig->Model->parts[size_t(R.drawn[size_t(I)])].name.c_str());
		if (PartComponents[I] && Name.Equals(PartName, ESearchCase::IgnoreCase))
		{
			PartComponents[I]->SetStaticMesh(Data->PartMesh(*Donor, ei::Vec3{0.5f, 0.5f, 0.5f}, Material));
			PartComponents[I]->SetMaterial(0, Material);
			return true;
		}
	}
	return false;
}

void UEIFigureComponent::HidePart(const FString& PartName)
{
	if (!Rig || !Rig->Model)
	{
		return;
	}
	const ei::UnitRig& R = Rig->Rig;
	for (int32 I = 0; I < PartComponents.Num() && I < int32(R.drawn.size()); ++I)
	{
		if (PartComponents[I] && FString(UTF8_TO_TCHAR(Rig->Model->parts[size_t(R.drawn[size_t(I)])].name.c_str())).Equals(PartName, ESearchCase::IgnoreCase))
		{
			PartComponents[I]->SetVisibility(false);
			if (WeaponWasVisible.IsValidIndex(I)) WeaponWasVisible[I] = false;  // an armed clip keeps it hidden
		}
	}
}

int32 UEIFigureComponent::SetGroupTexture(int32 Group, const FString& Texture)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Rig || !Rig->Model)
	{
		return 0;
	}
	UMaterialInterface* Material = Data->FigureMaterial(Texture);
	const ei::UnitRig& R = Rig->Rig;
	int32 Changed = 0;
	for (int32 I = 0; I < PartComponents.Num() && I < int32(R.drawn.size()); ++I)
	{
		if (PartComponents[I] && int32(Rig->Model->parts[size_t(R.drawn[size_t(I)])].fig.textureGroup) == Group)
		{
			PartComponents[I]->SetMaterial(0, Material);
			++Changed;
		}
	}
	return Changed;
}

FString UEIFigureComponent::DrawnMeshName(int32 Index) const
{
	if (!Rig || !Rig->Model || Index < 0 || size_t(Index) >= Rig->Rig.drawn.size()) return {};
	const int Fig = size_t(Index) < Rig->Rig.drawnFig.size() ? Rig->Rig.drawnFig[Index] : Rig->Rig.drawn[Index];
	if (Fig < 0 || size_t(Fig) >= Rig->Model->parts.size()) return {};
	return UTF8_TO_TCHAR(Rig->Model->parts[Fig].name.c_str());
}

TArray<FString> UEIFigureComponent::PartNames() const
{
	TArray<FString> Out;
	if (Rig && Rig->Model)
	{
		for (const int32 Index : Rig->Rig.drawn)
		{
			Out.Add(FString(UTF8_TO_TCHAR(Rig->Model->parts[size_t(Index)].name.c_str())).ToLower());
		}
	}
	return Out;
}

int32 UEIFigureComponent::ShowOnlyParts(const TArray<FString>& Names)
{
	if (!Rig || !Rig->Model)
	{
		return 0;
	}
	const ei::UnitRig& R = Rig->Rig;
	int32 Shown = 0;
	for (int32 I = 0; I < PartComponents.Num() && I < int32(R.drawn.size()); ++I)
	{
		const FString Name = FString(UTF8_TO_TCHAR(Rig->Model->parts[size_t(R.drawn[size_t(I)])].name.c_str())).ToLower();
		const bool bShow = Names.IsEmpty() || Names.Contains(Name);
		if (PartComponents[I])
		{
			PartComponents[I]->SetVisibility(bShow);
			Shown += bShow ? 1 : 0;
		}
	}
	return Shown;
}

bool UEIFigureComponent::IsFinished() const
{
	return !Current || (!Current->loop && Time >= Current->length);
}

bool UEIFigureComponent::ClipLoops() const
{
	return Current && Current->loop;
}

void UEIFigureComponent::HoldEnd()
{
	Time = ClipLength();
	BlendLeft = 0.0f;
	ApplyPose();
}

bool UEIFigureComponent::Play(const FString& ClipIn, float Rate, float Blend, bool bRestart)
{
	return StartClip(ClipIn, Rate, Blend, bRestart, true);
}

bool UEIFigureComponent::PlayGait(const FString& Clip, float Rate, const FString& OtherGait)
{
	return StartClip(Clip, Rate, 0.15f, false, true, !OtherGait.IsEmpty() && ClipName == OtherGait);
}

bool UEIFigureComponent::StartClip(const FString& ClipIn, float Rate, float Blend, bool bRestart, bool bApply, bool bMatchCycle)
{
	const FString Clip = ClipIn.ToLower();
	const float OldRate = PlayRate;
	PlayRate = Rate;
	if (!Rig || (Clip == ClipName && !bRestart))
	{
		return Current != nullptr;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::AnimClip* Next = Data && !Clip.IsEmpty() ? Data->Clip(TemplateName, Clip) : nullptr;
	if (!Next && !Clip.IsEmpty())
	{
		PlayRate = OldRate;  // AUD-800d169: a refused clip leaves the one playing as it was, its rate too
		return false;
	}
	Previous = Current;
	PreviousName = ClipName;
	PreviousTime = Time;
	const bool bGaitChange = bMatchCycle && Previous && Previous->loop && Next && Next->loop;
	PreviousCycleRate.Reset();
	if (bGaitChange) PreviousCycleRate = OldRate;
	BlendTotal = BlendLeft = Previous ? Blend : 0.0f;
	Current = Next;
	ClipName = Clip;
	if (bWeaponMask) ApplyWeaponMask();
	Time = bGaitChange ? ei::anim::cycleTimeForGaitChange(PreviousTime, Previous->length, Next->length) : 0.0f;
	StartTime = Time;
	if (bApply) ApplyPose();
	return true;
}

void UEIFigureComponent::Resume(const FString& Clip, float Rate, float AtTime)
{
	// One pose at the resumed time, not the clip's start first (AUD-c6c5224).
	if (StartClip(Clip, Rate, 0.0f, true, false))
	{
		Previous = nullptr;
		BlendLeft = 0.0f;
		Time = AtTime;
		StartTime = AtTime;
		ApplyPose();
	}
}

void UEIFigureComponent::SyncReplicaClip(const FString& Clip, float Rate, float AtTime, float Interval)
{
	// A held pose cannot converge by rate correction. Seek once, even on the same loop.
	if (Rate == 0.f && Clip == ClipName && PlayRate == 0.f && Time == AtTime) return;
	if (Rate == 0.f || Clip != ClipName || (Current && !Current->loop
		&& FMath::Min(Time, Current->length) - AtTime > 2.f * Interval * Rate))
	{
		Resume(Clip, Rate, AtTime);
		return;
	}
	// Advance the existing pose toward the host phase without rewinding it on packet arrival.
	float Error = AtTime - Time;
	if (Current && Current->loop && Current->length > 0.f)
	{
		const float Length = Current->length;
		Error = FMath::Fmod(Error, Length);
		if (FMath::Abs(Error) > Length * .5f)
			Error -= FMath::Sign(Error) * Length;
	}
	PlayRate = FMath::Clamp(Rate + Error / Interval, 0.f, Rate * 2.f);
}

bool UEIFigureComponent::bPosesDeferred = false;

void UEIFigureComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if(bReplicaRealTime)DeltaTime/=FMath::Max(.0001f,GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation());
	AdvanceFlash(DeltaTime);
	if (!bFollowsPose)
	{
		AdvanceMouth(DeltaTime);  // a doll copies its unit's lips
	}
	if (bFollowsPose)
	{
		return;  // posed by CopyPoseFrom, as Paperdoll copies its unit's
	}
	if (bTimeHeld)
	{
		DeltaTime = 0.0f;  // a stunned unit's clip waits (AdvanceAnimation while Frozen)
	}
	Time += DeltaTime * PlayRate;
	if (BlendLeft > 0.0f)
	{
		PreviousTime += DeltaTime * PreviousCycleRate.Get(PlayRate);
		BlendLeft = FMath::Max(0.0f, BlendLeft - DeltaTime);
	}
	AdvanceDirectPose(DeltaTime);
	bPosePending = true;
	if (bPosesDeferred)
	{
		return;  // Session._simulate_absence: the clock goes on, nothing is drawn; a reader's SynchronizePose still gets it
	}
	const bool bHidden = GetOwner() && GetOwner()->IsHidden();
	if (bProfilePose) { ++PoseTicks; HiddenPoseTicks += bHidden; }
    if (!bHidden || CVarEIHiddenHierarchy.GetValueOnGameThread()!=1) RestoreHiddenHierarchy();
    if (bDeferHiddenPose && bHidden) { FreezeHiddenHierarchy(); return; }
	// Load audit LDP: the Arena hides the figures of the boards not watched, not their units; their clocks go on and a
	// reader's SynchronizePose still gets the pose, as for a hidden unit above.
	if (bDeferHiddenPose && bHiddenInGame) { if (bProfilePose) ++HiddenPoseTicks; return; }
	ApplyPose();
}

// A morph mesh drawn at blend A..B by T (-1: the rest shape), with its part's state (shown, hidden, shadow) as its
// own; false when it already shows that blend.
template <class FMorph>
bool ShowMorphBlend(FMorph& M, const UStaticMeshComponent& Part, int32 A, int32 B, float T)
{
	UProceduralMeshComponent* Mesh = M.Mesh.Get();
	if (!Mesh || !M.Morph) return false;
	if (Mesh->GetVisibleFlag() != Part.GetVisibleFlag()) Mesh->SetVisibility(Part.GetVisibleFlag());
	if (Mesh->bHiddenInGame != Part.bHiddenInGame) Mesh->SetHiddenInGame(Part.bHiddenInGame);
	if (Mesh->CastShadow != Part.CastShadow) Mesh->SetCastShadow(Part.CastShadow);
	if (A == M.A && B == M.B && FMath::IsNearlyEqual(T, M.T, 1.0e-4f)) return false;
	M.A = A;
	M.B = B;
	M.T = T;
	static const std::vector<ei::Vec3> None;
	std::vector<ei::Vec3> Moved;
	ei::anim::morphPositions(M.Rest, M.Vertex, A >= 0 ? M.Morph->frames[size_t(A)] : None, B >= 0 ? M.Morph->frames[size_t(B)] : None, T, Moved);
	TArray<FVector> Vertices;
	Vertices.Reserve(int32(Moved.size()));
	for (const ei::Vec3& V : Moved) Vertices.Add(EIUnreal::PosD(V));
	Mesh->UpdateMeshSection(0, Vertices, TArray<FVector>(), TArray<FVector2D>(), TArray<FColor>(), TArray<FProcMeshTangent>());
	return true;
}

bool UEIFigureComponent::CopyPoseFrom(const UEIFigureComponent* Source)
{
	if (!Rig || !Source || !Source->Rig || Source->Rig->Model != Rig->Model || Source->Rig->Pos.size() != Rig->Pos.size())
	{
		bFollowsPose = false;
		return false;
	}
	Source->SynchronizePose();  // the source's pose of this frame, also while it is hidden
	FEIFigureRig& R = *Rig;
	R.Pos = Source->Rig->Pos;
	R.Rot = Source->Rig->Rot;
	bFollowsPose = true;
	bPosePending = false;
	for (int32 I = 0; I < PartComponents.Num() && I < int32(R.Rig.drawn.size()); ++I)
	{
		const int32 Link = R.Rig.drawn[I];
		PartComponents[I]->SetRelativeLocationAndRotation(EIUnreal::PosD(R.Pos[Link]), EIUnreal::Rot(R.Rot[Link]));
	}
	// GitHub #290: and its vertex morphs (a dragon's or a harpy's wings, a wisp): a following doll's own clip never
	// advances, so its morph meshes kept their first shape while the bones flapped, and the wings tore.
	for (FMorphPart& M : MorphParts)
	{
		const UStaticMeshComponent* Part = PartComponents.IsValidIndex(M.Index) ? PartComponents[M.Index].Get() : nullptr;
		if (!Part) continue;
		for (const FMorphPart& From : Source->MorphParts)
		{
			if (From.Index != M.Index) continue;
			MorphUpdates += ShowMorphBlend(M, *Part, From.A < 0 ? -1 : From.A, From.B < 0 ? -1 : From.B, From.A < 0 && From.B < 0 ? 0.0f : From.T) ? 1 : 0;
			break;
		}
	}
	return true;
}

void UEIFigureComponent::SynchronizePose() const
{
	// This cache changes only mesh presentation. All time and gameplay state
	// has already advanced; repeated consumers of the same pose do no work.
    // A parent can move twice between animation ticks. Hierarchy restoration
    // must precede the pose-pending gate, even for a repeated same-frame query.
    const_cast<UEIFigureComponent*>(this)->RestoreHiddenHierarchy();
	if (bPosePending) const_cast<UEIFigureComponent*>(this)->ApplyPose();
}

bool UEIFigureComponent::ShownPartRotation(const FString& Name, FQuat& Out) const
{
	const int32 Index = PartNames().IndexOfByKey(Name);
	const auto& Components = Parts();
	if (!Components.IsValidIndex(Index) || !Components[Index]) return false;
	Out = Components[Index]->GetRelativeRotation().Quaternion();
	return true;
}

bool UEIFigureComponent::AuthoredPartRotation(const FString& Name, FQuat& Out) const
{
	if (!Rig) return false;
	const auto& R = *Rig;
	const std::string Wanted = EIUnreal::Utf8(Name.ToLower());
	size_t Index = R.Model->parts.size();
	for (size_t I = 0; I < R.Model->parts.size(); ++I)
		if (R.Model->parts[I].name == Wanted) { Index = I; break; }
	if (Index == R.Model->parts.size()) return false;
	std::vector<ei::Vec3> Pos;
	std::vector<ei::Quat> Rot;
	const float W = BlendLeft > 0 && Previous && BlendTotal > 0 ? BlendLeft / BlendTotal : 0.0f;
	ei::anim::poseBlend(*R.Model, R.Rig.parent, R.Rig.bone, Current, Time, Previous, PreviousTime, W, R.Rig.heightK, Pos, Rot);
	Out = EIUnreal::Rot(Rot[Index]);
	return true;
}

void UEIFigureComponent::SetDirectMotion(bool bEligible, bool bMoving, bool bRunning, float RelativeAngle, float MetresPerSecond, uint32 LowerCode)
{
    if (!DirectPose)
    {
        if (!bEligible) return;
        DirectPose=MakeShared<FEIDirectFigureState>();
    }
    auto& D=*DirectPose;
    D.bEligible=bEligible;D.bMoving=bMoving;D.bRunning=bRunning;
    D.Angle=RelativeAngle;D.Speed=MetresPerSecond;D.WantedCode=LowerCode;
}

static void SetDirectLowerClip(FEIDirectFigureState& D, UEIGameDataSubsystem& Data, const FString& Model, const FString& Clip)
{
    const float PreviousLength=D.Lower?D.Lower->length:0;
    D.LowerName=Clip;
    D.Lower=Clip.IsEmpty()?nullptr:Data.Clip(Model,Clip);
    D.AuthoredSpeed=D.Lower?Data.AdbSpeed(Model,Clip):0;
    D.State.changeLength(PreviousLength,D.Lower?D.Lower->length:0);
}

FEIFigureGait UEIFigureComponent::CaptureDirectGait() const
{
    FEIFigureGait Gait;
    if (!DirectPose || !DirectPose->bEligible || !DirectPose->Lower || DirectPose->State.weight<=0) return Gait;
    const auto& D=*DirectPose;
    Gait.Clip=D.LowerName;
    Gait.Pose=D.State;
    Gait.Angle=D.Angle;
    Gait.Speed=D.Speed;
    Gait.ClockScale=D.ClockScale;
    Gait.Moving=D.bMoving;
    Gait.Running=D.bRunning;
    Gait.Stride=!D.StrideUpper.IsEmpty() && D.StrideUpper==ClipName;
    return Gait;
}

void UEIFigureComponent::RestoreDirectGait(const FEIFigureGait& Gait, float SecondsAhead)
{
    if (Gait.Clip.IsEmpty())
    {
        if (DirectPose) { DirectPose.Reset(); bPosePending=true; }
        return;
    }
    auto* Data=UEIGameDataSubsystem::Get(this);
    if (!Data) return;
    SetDirectMotion(true,Gait.Moving,Gait.Running,Gait.Angle,Gait.Speed,0);
    auto& D=*DirectPose;
    if (D.LowerName!=Gait.Clip || !D.Lower) SetDirectLowerClip(D,*Data,TemplateName,Gait.Clip);
    D.State=Gait.Pose;
    D.ClockScale=Gait.ClockScale;
    D.StrideUpper=Gait.Stride?ClipName:FString();
    AdvanceDirectPose(SecondsAhead);
    bPosePending=true;
}

void UEIFigureComponent::AdvanceDirectPose(float DeltaTime)
{
    if (!DirectPose) return;
    auto& D=*DirectPose;
    DeltaTime*=D.ClockScale;
    if (D.bEligible && Rig && !Rig->bDirectMaskReady)
    {
        auto& R=*Rig;
        R.Upper.assign(R.Model->parts.size(),false);
        for (size_t I=0; I<R.Upper.size(); ++I)
        {
            const int Parent=R.Rig.parent[I];
            const bool Torso=R.Model->parts[I].name=="bd" && Parent>=0 && R.Model->parts[size_t(Parent)].name=="hp";
            R.Upper[I]=Torso || (Parent>=0 && R.Upper[size_t(Parent)]);
            R.bDirectTorso |= Torso;
        }
        R.bDirectMaskReady=true;
    }
    const bool Eligible=D.bEligible && Rig && Rig->bDirectTorso;
    if (!Eligible) { D.State.step(false,false,0,0,0,DeltaTime);D.StrideUpper.Reset();return; }
    UEIGameDataSubsystem* Data=UEIGameDataSubsystem::Get(this);
    if (!Data) return;
    if (!bReplicaRealTime && (D.LowerCode!=D.WantedCode || !D.Lower))
    {
        FString Clip=Data->PickClipCode(TemplateName,D.WantedCode);
        if (Clip.IsEmpty() && (D.WantedCode&0x3fc00000u))
            Clip=Data->PickClipCode(TemplateName,D.WantedCode&~0x3fc00000u);
        if (Clip.IsEmpty())
            Clip=Data->PickClip(TemplateName,D.bRunning?TEXT("run"):TEXT("walk"));
        SetDirectLowerClip(D,*Data,TemplateName,Clip);
        D.LowerCode=D.WantedCode;
    }
    if (!D.Lower) return;
    const float H=HeightK();
    const float Rate=D.AuthoredSpeed!=0 && H!=0 ? D.Speed*15/(H*D.AuthoredSpeed*ei::anim::FPS) : 1;
    D.State.step(true,D.bMoving,D.Angle,Rate,D.Lower->length,DeltaTime);
    if (D.State.weight<=0) { D.StrideUpper.Reset();D.State.strideWeight=0;return; }
    if (D.UpperClip!=Current)
    {
        const auto* Record=Data->AdbRecord(TemplateName,ClipName);
        D.UpperCode=Record?Record->code:0;
        D.UpperClip=Current;
    }
    const uint32 Action=D.bRunning?ei::anim::AC_RUN:ei::anim::AC_WALK;
    const bool Stride=D.bMoving && (D.UpperCode&ei::anim::STAGE_CYCLE) && (D.UpperCode&0x3c0000u)==Action;
    const bool Changed=Stride?D.StrideUpper!=ClipName:!D.StrideUpper.IsEmpty();
    D.State.stride(Stride,Changed,DeltaTime);
    if (Changed) { if (Stride) D.StrideUpper=ClipName;else D.StrideUpper.Reset(); }
}

void UEIFigureComponent::ApplyDirectPose()
{
    if (!DirectPose || !Rig || !Rig->bDirectTorso) return;
    auto& D=*DirectPose;
    if (!D.bEligible || D.State.weight<=0 || !D.Lower) return;
    if (const AEIUnit* U=Cast<AEIUnit>(GetOwner()); U && !U->IsAlive()) return;
    auto& R=*Rig;
    ei::anim::pose(*R.Model,R.Rig.parent,R.Rig.bone,D.Lower,D.State.phase,R.Rig.heightK,R.LowerPos,R.LowerRot);
    const std::vector<ei::Quat>* Upper=nullptr;
    if (D.State.strideWeight>0 && D.StrideUpper==ClipName && Current)
    {
        const float At=D.State.phase/FMath::Max(D.Lower->length,.01f)*Current->length;
        if (Current==D.Lower) Upper=&R.LowerRot;
        else
        {
            ei::anim::pose(*R.Model,R.Rig.parent,R.Rig.bone,Current,At,R.Rig.heightK,R.StridePos,R.StrideRot);
            Upper=&R.StrideRot;
        }
        if (D.State.strideWeight>=1) Time=At;
    }
    ei::directpose::compose(R.Rig.parent,R.Rig.bone,R.Upper,D.State,R.LowerPos,R.LowerRot,R.Pos,R.Rot,Upper);
}

void UEIFigureComponent::SetHeadTurn(const FQuat& InHeadAxes)
{
	if (HeadTurnLocal.Equals(InHeadAxes, 1.0e-6f)) return;
	HeadTurnLocal = InHeadAxes;
	ApplyPose();
}

void UEIFigureComponent::ApplyPose()
{
    RestoreHiddenHierarchy();
	bPosePending = false;
	if (!Rig)
	{
		return;
	}
	if (bProfilePose) ++PoseApplications;
	FEIFigureRig& R = *Rig;
	// Cross-fade, like the remake's AnimationPlayer blend of the parts' keys: the keys blend, then compose through the
	// hierarchy, so an attached part keeps its distance from its parent (AUD-2776ce1).
	const float W = BlendLeft > 0.0f && Previous && BlendTotal > 0.0f ? BlendLeft / BlendTotal : 0.0f;
	ei::anim::poseBlend(*R.Model, R.Rig.parent, R.Rig.bone, Current, Time, Previous, PreviousTime, W, R.Rig.heightK, R.Pos, R.Rot);
	ApplyDirectPose();
	if (!HeadTurnLocal.Equals(FQuat::Identity, 1.0e-6f))
	{
		if (HeadTurnLink == -2)
		{
			HeadTurnLink = -1;
			const TArray<FString> Names = PartNames();
			for (int32 I = 0; I < Names.Num() && I < int32(R.Rig.drawn.size()); ++I) if (Names[I] == TEXT("hd")) HeadTurnLink = R.Rig.drawn[I];
		}
		if (HeadTurnLink >= 0)
		{
			const auto Q = [](const ei::Quat& V) { return FQuat(V.x, V.y, V.z, V.w); };
			const FQuat Head = Q(R.Rot[HeadTurnLink]);
			const FQuat Delta = Head * HeadTurnLocal * Head.Inverse();
			const ei::Vec3 Pivot = R.Pos[HeadTurnLink];
			for (int32 Link = 0; Link < int32(R.Pos.size()); ++Link)
			{
				if (!ei::enemybars::headDescendant(R.Rig.parent, Link, HeadTurnLink)) continue;
				const FVector Offset = Delta.RotateVector(FVector(R.Pos[Link].x - Pivot.x, R.Pos[Link].y - Pivot.y, R.Pos[Link].z - Pivot.z));
				R.Pos[Link] = {float(Pivot.x + Offset.X), float(Pivot.y + Offset.Y), float(Pivot.z + Offset.Z)};
				const FQuat Turned = Delta * Q(R.Rot[Link]);
				R.Rot[Link] = {float(Turned.W), float(Turned.X), float(Turned.Y), float(Turned.Z)};
			}
		}
	}
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		const int32 Link = R.Rig.drawn[I];
		PartComponents[I]->SetRelativeLocationAndRotation(EIUnreal::PosD(R.Pos[Link]) + EyeShiftLocal, EIUnreal::Rot(R.Rot[Link]));
		if (EyeShadows.IsValidIndex(I) && EyeShadows[I])
		{
			EyeShadows[I]->SetRelativeLocationAndRotation(EIUnreal::PosD(R.Pos[Link]), EIUnreal::Rot(R.Rot[Link]));
		}
	}
	ApplyMorphs();
	// Animation ticks after the camera (TG_PostUpdateWork). Reapply the camera's
	// constraint to the new pose, otherwise a running torso uses the old collar shift.
	ApplyEyeAlignment();
}

void UEIFigureComponent::AppendPoseStats(UWorld* World, FJsonObject& Json)
{
	// EIUnitModel._apply_morphs: the figures drawing vertex morphs, their meshes and updates.
	{
		int32 MorphFigures = 0, MorphMeshes = 0, MorphMoves = 0;
		TArray<FString> MorphTemplates;
		for (TActorIterator<AEIUnit> It(World); It; ++It)
		{
			const UEIFigureComponent* F = It->Figure;
			if (!F || F->MorphPartCount() == 0) continue;
			++MorphFigures; MorphMeshes += F->MorphPartCount(); MorphMoves += F->MorphUpdates;
			MorphTemplates.AddUnique(F->Template());
		}
		Json.SetNumberField(TEXT("figure_morph_units"), MorphFigures);
		Json.SetNumberField(TEXT("figure_morph_meshes"), MorphMeshes);
		Json.SetNumberField(TEXT("figure_morph_updates"), MorphMoves);
		Json.SetStringField(TEXT("figure_morph_templates"), FString::Join(MorphTemplates, TEXT(",")));
	}
	uint64 Ticks = 0, Hidden = 0, Applications = 0, Freezes=0,Thaws=0;
    int32 Frozen=0,FrozenParts=0;
	int32 Figures = 0, Deferred = 0;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		const UEIFigureComponent* F = It->Figure;
		if (!F || !F->bProfilePose) continue;
		++Figures; Deferred += F->bDeferHiddenPose;
		Ticks += F->PoseTicks; Hidden += F->HiddenPoseTicks; Applications += F->PoseApplications;
        Freezes+=F->HierarchyFreezes; Thaws+=F->HierarchyThaws;
        if(F->HiddenHierarchy){++Frozen;FrozenParts+=F->HiddenHierarchy->Parts.Num();}
	}
	if (Figures == 0) return;
	Json.SetNumberField(TEXT("figure_profile_units"), Figures);
	Json.SetNumberField(TEXT("figure_deferred_units"), Deferred);
	Json.SetNumberField(TEXT("figure_pose_ticks"), double(Ticks));
	Json.SetNumberField(TEXT("figure_hidden_pose_ticks"), double(Hidden));
	Json.SetNumberField(TEXT("figure_pose_applications"), double(Applications));
    Json.SetNumberField(TEXT("figure_hierarchy_frozen_units"),Frozen);
    Json.SetNumberField(TEXT("figure_hierarchy_frozen_parts"),FrozenParts);
    Json.SetNumberField(TEXT("figure_hierarchy_freezes"),double(Freezes));
    Json.SetNumberField(TEXT("figure_hierarchy_thaws"),double(Thaws));
}

// Presentation glow is not authored emission or the character's point light.
static bool EIFigureSelectionEmission(bool Requested, int32 Mode)
{
    return Requested && Mode != 2 && Mode != 3;
}

void UEIFigureComponent::RefreshLighting(int32 EffectiveMode)
{
    if (HighlightLightingMode == EffectiveMode) return;
    HighlightLightingMode = EffectiveMode;
    SetLit(false, 0); // Reapply retained reasons without changing any reason bit.
    // A figure's own copies of the shared materials (OwnMaterial) keep the traced response they were copied with.
    TArray<UMeshComponent*> Copies;
    DrawnMeshes(Copies);
    for (UMeshComponent* Part : Copies)
    {
        for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
        {
            UMaterialInstanceDynamic* D = Cast<UMaterialInstanceDynamic>(Part->GetMaterial(Slot));
            if (D && D->GetOuter() == GetOwner()) D->SetScalarParameterValue(TEXT("TracedSpecular"), EffectiveMode > 0 ? ei::gfx::TracedSpecular : 0.0f);
        }
    }
}

void UEIFigureComponent::SetOutline(int32 Stencil)
{
	Stencil = FMath::Clamp(Stencil, 0, 255);
	if (Stencil == 0 && OutlineStencil == 0)
	{
		return;
	}
	OutlineStencil = uint8(Stencil);
	TArray<UMeshComponent*> Drawn;
	DrawnMeshes(Drawn);
	for (UMeshComponent* Part : Drawn)
	{
		const bool bOn = Stencil > 0;
		if (Part->bRenderCustomDepth != bOn) Part->SetRenderCustomDepth(bOn);
		if (bOn && Part->CustomDepthStencilValue != Stencil) Part->SetCustomDepthStencilValue(Stencil);
	}
}

int32 UEIFigureComponent::OutlinedParts(int32 Stencil) const
{
	TArray<UMeshComponent*> Drawn;
	DrawnMeshes(Drawn);
	int32 N = 0;
	for (const UMeshComponent* Part : Drawn)
	{
		N += Part->bRenderCustomDepth && Part->CustomDepthStencilValue == Stencil ? 1 : 0;
	}
	return N;
}

uint32 UEIFigureComponent::LitKey(bool bEmission, float TracedLight) const
{
	uint32 Key = HashCombine(GetTypeHash(bEmission), GetTypeHash(TracedLight));
	TArray<UMeshComponent*> Drawn;
	DrawnMeshes(Drawn);
	for (const UMeshComponent* Part : Drawn)
	{
		Key = HashCombine(Key, GetTypeHash(Part));
		for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot) Key = HashCombine(Key, GetTypeHash(Part->GetMaterial(Slot)));
	}
	return Key;
}

void UEIFigureComponent::FlashLit(float Seconds)
{
	if (Seconds <= 0.0f) return;
	FlashLeft = FMath::Max(FlashLeft, Seconds);
	SetLit(true, LitShock);
}

void UEIFigureComponent::AdvanceFlash(float DeltaTime)
{
	if (FlashLeft <= 0.0f) return;
	FlashLeft -= DeltaTime;
	if (FlashLeft <= 0.0f)
	{
		FlashLeft = 0.0f;
		SetLit(false, LitShock);
	}
}

void UEIFigureComponent::SetLit(bool bOn, uint8 Reason)
{
	LitReasons = bOn ? uint8(LitReasons | Reason) : uint8(LitReasons & ~Reason);
	bOn = LitReasons != 0;
	if (!bOn && !bLit)
	{
		return;
	}
	bLit = bOn;
    // Initial state is queried once per figure, never on its steady-frame path.
    // Saved/live/rollback changes refresh it through the existing world hook.
    if (HighlightLightingMode < 0) HighlightLightingMode = EIRenderLighting::EffectiveMode();
    const bool bEmission = EIFigureSelectionEmission(bOn, HighlightLightingMode);
    // Under path tracing the white cue keeps no emission but lifts the figure's traced light (ei::gfx::tracedLight).
    const float TracedLight = ei::gfx::tracedLight(bOn, HighlightLightingMode);
	// Nothing to write when the same cue already lies on the same parts and materials (a quest carrier asks every
	// frame); a rebuilt part, a new material, a mode change or another emission writes again.
	if (LitAppliedKey != 0 && LitKey(bEmission, TracedLight) == LitAppliedKey)
	{
		++LitSkips;
		return;
	}
	// The portrait replacement is a separate draw component attached to hd.
	TArray<UMeshComponent*> Drawn;
	DrawnMeshes(Drawn);
	for (UMeshComponent* Part : Drawn)
	{
		for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
		{
			// The shared cached materials are instances too: lighting one
			// would light every unit sharing it, so only owned instances change.
			UMaterialInstanceDynamic* D = bOn ? OwnMaterial(Part, Slot) : Cast<UMaterialInstanceDynamic>(Part->GetMaterial(Slot));
			if (D && D->GetOuter() == GetOwner())
			{
				D->SetScalarParameterValue(TEXT("Lit"), bEmission ? 1.0f : 0.0f);
				D->SetScalarParameterValue(TEXT("TracedLight"), TracedLight);
			}
		}
	}
	++LitApplies;
	LitAppliedKey = LitKey(bEmission, TracedLight);
}

void UEIFigureComponent::SetStealth(float Amount)
{
	if (Amount <= 0.0f && !bStealthApplied)
	{
		return;
	}
	Stealth = FMath::Max(Amount, 0.0f);
	static const TCHAR* StealthPath = TEXT("/Game/EI/M_EIFigureStealth.M_EIFigureStealth");
	UMaterialInterface* StealthBase = UEIGameDataSubsystem::LoadBase(StealthPath);
	const UMaterial* StealthRoot = StealthBase ? StealthBase->GetMaterial() : nullptr;
	if (!StealthRoot)
	{
		return;
	}
	// The portrait replacement is a separate draw component attached to hd.
	TArray<UMeshComponent*> Drawn;
	DrawnMeshes(Drawn);
	for (UMeshComponent* Part : Drawn)
	{
		for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
		{
			UMaterialInterface* M = Part->GetMaterial(Slot);
			const UMaterial* Root = M ? M->GetMaterial() : nullptr;
			UMaterialInstanceDynamic* D = Cast<UMaterialInstanceDynamic>(M);
			if (!Root)
			{
				continue;
			}
			if (Stealth > 0.0f)
			{
				if (Root != StealthRoot)
				{
					TRACE_CPUPROFILER_EVENT_SCOPE_CONDITIONAL(EIFigure_HiddenStealthMaterial, GetOwner() && GetOwner()->IsHidden());
					UMaterialInstanceDynamic* S = UMaterialInstanceDynamic::Create(StealthBase, GetOwner());
					if (D)
					{
						S->CopyParameterOverrides(D);
					}
					S->SetScalarParameterValue(TEXT("AlphaTest"), Root->GetBlendMode() == BLEND_Masked ? 1.0f : 0.0f);
					Part->SetMaterial(Slot, S);
					D = S;
				}
				if (D)
				{
					D->SetScalarParameterValue(TEXT("Stealth"), Stealth);
				}
			}
			else if (Root == StealthRoot && D)
			{
				// Back to the figure material the texture uses, with the overrides kept
				// (the stealth amount zeroed first: the copy keeps every override).
				float AlphaTest = 0.0f;
				D->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("AlphaTest")), AlphaTest);
				D->SetScalarParameterValue(TEXT("Stealth"), 0.0f);
				UMaterialInterface* Base = UEIGameDataSubsystem::LoadBase(AlphaTest > 0.5f
					? EIUnreal::FigureMaskedPath : EIUnreal::FigureOpaquePath);
				UMaterialInstanceDynamic* O = Base ? UMaterialInstanceDynamic::Create(Base, GetOwner()) : nullptr;
				if (O)
				{
					O->CopyParameterOverrides(D);
					Part->SetMaterial(Slot, O);
				}
			}
		}
	}
	bStealthApplied = Stealth > 0.0f;
}

int32 UEIFigureComponent::StealthParts() const
{
	// Only parts drawn by the stealth material: a restored part's instance may
	// still hold the copied (zeroed) override.
	const UMaterialInterface* StealthBase = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIFigureStealth.M_EIFigureStealth"));
	const UMaterial* StealthRoot = StealthBase ? StealthBase->GetMaterial() : nullptr;
	int32 N = 0;
	for (const UStaticMeshComponent* Part : PartComponents)
	{
		float V = 0.0f;
		const UMaterialInterface* M = Part ? Part->GetMaterial(0) : nullptr;
		N += M && StealthRoot && M->GetMaterial() == StealthRoot
			&& M->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Stealth")), V) && V > 0.0f ? 1 : 0;
	}
	return N;
}

bool UEIFigureComponent::DetailedHeadLit() const
{
	float Lit = 0.0f;
	const UMaterialInterface* M = DetailHead ? DetailHead->GetMaterial(0) : nullptr;
	return M && M->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Lit")), Lit) && Lit > 0.5f;
}

int32 UEIFigureComponent::LitParts() const
{
	int32 N = 0;
	for (const UStaticMeshComponent* Part : PartComponents)
	{
		float V = 0.0f;
		const UMaterialInterface* M = Part ? Part->GetMaterial(0) : nullptr;
		N += M && M->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Lit")), V) && V > 0.5f ? 1 : 0;
	}
	return N;
}

float UEIFigureComponent::Decorate(float BodyLengthM, const FLinearColor& Tint)
{
	if (!Rig)
	{
		return 0.0f;
	}
	ApplyPose();
	FBox Rest(ForceInit);
	const bool bTint = !Tint.Equals(FLinearColor::White);
	for (int32 I = 0; I < PartComponents.Num(); ++I)
	{
		UStaticMeshComponent* Part = PartComponents[I];
		if (!Part || !Part->GetStaticMesh())
		{
			continue;
		}
		std::string Name = Rig->Model->parts[size_t(Rig->Rig.drawn[size_t(I)])].name;
		for (char& Ch : Name)
		{
			Ch = char(std::tolower(uint8(Ch)));
		}
		Part->SetCastShadow(false);
		if (Name == "box" || Name == "box01")
		{
			Part->SetVisibility(false);
			continue;
		}
		if (bTint)
		{
			if (UMaterialInstanceDynamic* M = OwnMaterial(Part, 0))
			{
				M->SetVectorParameterValue(TEXT("Tint"), Tint);
			}
		}
		Rest += Part->GetStaticMesh()->GetBoundingBox().TransformBy(Part->GetRelativeTransform());
	}
	if (!Rest.IsValid)
	{
		return 0.0f;
	}
	const FVector Size = Rest.GetSize();
	const double Length = FMath::Max(Size.X, Size.Y);
	if (Length < 0.1)
	{
		return 0.0f;
	}
	const float Factor = float(BodyLengthM * 100.0 / Length);
	SetRelativeScale3D(FVector(Factor));
	SetRelativeLocation(FVector(0.0, 0.0, -Rest.Min.Z * Factor));
	return Factor;
}

void UEIFigureComponent::SetSpeaking(bool bOn)
{
	// DialogueMouth.set_speaking: each start begins shut, with the countdown run out.
	if (bSpeaking == bOn)
	{
		return;
	}
	bSpeaking = bOn;
	bMouthOpen = false;
	MouthLeft = 0.0f;
	if (bOn)
	{
		MouthRandom.GenerateNewSeed();  // a separate cosmetic stream
	}
	ApplyMouth();
}

void UEIFigureComponent::AdvanceMouth(float Dt)
{
	if (!bSpeaking)
	{
		return;
	}
	MouthLeft -= Dt;
	if (MouthLeft > 0.0f)
	{
		return;
	}
	bMouthOpen = !bMouthOpen;
	MouthLeft = ei::talk::mouthToggleSeconds(uint32(MouthRandom.GetUnsignedInt()));
	++MouthToggles;
	ApplyMouth();
}

void UEIFigureComponent::CopySpeechFrom(const UEIFigureComponent* Other)
{
	if (!Other)
	{
		return;
	}
	if (!Mouth.valid() && Other->Mouth.valid())
	{
		Mouth = Other->Mouth;
		MouthMask = Other->MouthMask;
	}
	SetSpeaking(Other->bSpeaking);
	const bool bChanged = bMouthOpen != Other->bMouthOpen;
	bMouthOpen = Other->bMouthOpen;
	MouthLeft = Other->MouthLeft;
	if (bChanged)
	{
		ApplyMouth();
	}
}

void UEIFigureComponent::ApplyMouth()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Mouth.valid())
	{
		return;
	}
	// The head's own materials (the shipped ones keep their wound layer): the composite while speaking, the
	// atlas otherwise. A head part first gets a material of its own on its first word.
	auto Apply = [&](UStaticMeshComponent* Part, bool bDetailed)
	{
		if (!Part || !Part->GetStaticMesh())
		{
			return;
		}
		for (int32 Slot = 0; Slot < Part->GetNumMaterials(); ++Slot)
		{
			UMaterialInstanceDynamic* D = bSpeaking ? OwnMaterial(Part, Slot) : Cast<UMaterialInstanceDynamic>(Part->GetMaterial(Slot));
			if (!D || D->GetOuter() != GetOwner())
			{
				continue;
			}
			TWeakObjectPtr<UTexture2D>& Base = MouthBases.FindOrAdd(D);
			if (!Base.IsValid())
			{
				UTexture* Tex = nullptr;
				D->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex);
				Base = Cast<UTexture2D>(Tex);
			}
			UTexture2D* Show = Base.Get();
			if (bSpeaking && Show)
			{
				if (UTexture2D* Composite = Data->MouthTexture(Show, MouthMask, Mouth, bDetailed, bMouthOpen))
				{
					Show = Composite;
				}
			}
			if (Show)
			{
				D->SetTextureParameterValue(TEXT("Tex"), Show);
			}
		}
	};
	Apply(PartComponents.IsValidIndex(MouthHead) ? PartComponents[MouthHead].Get() : nullptr, false);
	Apply(DetailHead, true);
}

int32 UEIFigureComponent::MouthShown() const
{
	int32 N = 0;
	for (const UStaticMeshComponent* Part : {PartComponents.IsValidIndex(MouthHead) ? PartComponents[MouthHead].Get() : nullptr, DetailHead.Get()})
	{
		for (int32 Slot = 0; Part && Slot < Part->GetNumMaterials(); ++Slot)
		{
			const UMaterialInterface* M = Part->GetMaterial(Slot);
			UTexture* Tex = nullptr;
			const TWeakObjectPtr<UTexture2D>* Base = MouthBases.Find(const_cast<UMaterialInstanceDynamic*>(Cast<UMaterialInstanceDynamic>(M)));
			N += M && Base && M->GetTextureParameterValue(FHashedMaterialParameterInfo(TEXT("Tex")), Tex) && Tex && Tex != Base->Get() ? 1 : 0;
		}
	}
	return N;
}

void UEIFigureComponent::BuildMorphs()
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::anim::Morphs* All = Data && Rig && !FParse::Param(FCommandLine::Get(), TEXT("EINoMorphs")) ? Data->Morphs(TemplateName) : nullptr;
	if (!All)
	{
		return;
	}
	const ei::UnitRig& R = Rig->Rig;
	for (int32 I = 0; I < PartComponents.Num() && I < int32(R.drawn.size()); ++I)
	{
		// unit_model.gd: a part drawn with its own figure (mesh_for[p] == p) that has morph keys.
		if (R.drawn[size_t(I)] != R.drawnFig[size_t(I)])
		{
			continue;
		}
		std::string Name = Rig->Model->parts[size_t(R.drawn[size_t(I)])].name;
		for (char& C : Name) C = char(std::tolower(static_cast<unsigned char>(C)));
		const auto Found = All->find(Name);
		const ei::Fig& Fig = Rig->Model->parts[size_t(R.drawnFig[size_t(I)])].fig;
		UStaticMeshComponent* Part = PartComponents[I];
		if (Found == All->end() || !Fig.valid() || !Part)
		{
			continue;
		}
		FMorphPart M;
		M.Index = I;
		M.Morph = &Found->second;
		const ei::FigMesh Built = ei::fig::build(Fig, Rig->Complexion, EIRenderLighting::FigureZeroNormal());
		M.Rest = Built.positions;
		M.Vertex = ei::anim::figVertexIndex(Fig);
		TArray<FVector> Vertices, Normals;
		TArray<FVector2D> UV;
		for (size_t V = 0; V < Built.positions.size(); ++V)
		{
			Vertices.Add(EIUnreal::PosD(Built.positions[V]));
			Normals.Add(FVector(EIUnreal::Dir(Built.normals[V])));  // the rest shape's normals, as the original
			UV.Add(FVector2D(Built.uv[V].x, Built.uv[V].y));
		}
		TArray<int32> Triangles;
		ei::proctri::unrealIndices(Built.positions.size(), Built.indices, [&](int32_t A, int32_t B, int32_t C) { Triangles.Append({A, B, C}); });
		if (Triangles.Num() < 3)
		{
			continue;
		}
		UProceduralMeshComponent* Mesh = NewObject<UProceduralMeshComponent>(GetOwner());
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->bReceivesDecals = false;
		Mesh->bUseAsyncCooking = false;  // no collision; an async cook outlives a rebuilt figure
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->CreateMeshSection(0, Vertices, Triangles, Normals, UV, TArray<FColor>(), TArray<FProcMeshTangent>(), false);
		Mesh->SetMaterial(0, Part->GetMaterial(0));
		Mesh->RayTracingGroupId = Part->RayTracingGroupId;
		Mesh->SetupAttachment(Part);
		Mesh->SetHiddenInGame(Part->bHiddenInGame);
		Mesh->RegisterComponent();
		// The part keeps its place in the rig (pose, visibility, materials); the morph mesh draws it.
		Part->SetStaticMesh(nullptr);
		M.Mesh = Mesh;
		MorphParts.Add(MoveTemp(M));
	}
}

void UEIFigureComponent::ApplyMorphs()
{
	if (MorphParts.IsEmpty())
	{
		return;
	}
	// _apply_morphs: only the playing clip's track moves the part (others leave the rest shape).
	const std::string Clip = Current ? Current->name : std::string();
	const float Frame = ClipFrame();
	for (FMorphPart& M : MorphParts)
	{
		const UStaticMeshComponent* Part = PartComponents.IsValidIndex(M.Index) ? PartComponents[M.Index].Get() : nullptr;
		if (!M.Mesh.IsValid() || !Part || !M.Morph)
		{
			continue;
		}
		// The part's state as the morph mesh's own: shown, hidden by a scout, its shadow (its materials are its own).
		int32 A = -1, B = -1;
		float T = 0.0f;
		if (!ei::anim::morphWeights(*M.Morph, Clip, Frame, A, B, T))
		{
			A = B = -1;
		}
		MorphUpdates += ShowMorphBlend(M, *Part, A, B, T) ? 1 : 0;
	}
}

FString UEIFigureComponent::MorphState() const
{
	TArray<FString> Out;
	for (const FMorphPart& M : MorphParts)
	{
		Out.Add(FString::Printf(TEXT("%d:%d-%d@%.2f"), M.Index, M.A, M.B, M.T));
	}
	return FString::Join(Out, TEXT(" "));
}

void UEIFigureComponent::DrawnMeshes(TArray<UMeshComponent*>& Out, bool bFace) const
{
	for (UStaticMeshComponent* Part : PartComponents)
	{
		if (Part && Part->GetStaticMesh()) Out.Add(Part);
	}
	if (bFace && DetailHead && DetailHead->GetStaticMesh()) Out.Add(DetailHead);
	for (const FMorphPart& M : MorphParts)
	{
		if (UProceduralMeshComponent* Mesh = M.Mesh.Get()) Out.Add(Mesh);
	}
}
