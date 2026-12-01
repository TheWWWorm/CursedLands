#include "EIImportCommandlet.h"

#if WITH_EDITOR
#include "EIGameMode.h"
#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EIUnrealConvert.h"
#include "EIFormats_arena_surround.h"
#include "StaticMeshResources.h"
#include "MeshCardBuild.h"
#include "DistanceFieldAtlas.h"
#include "HAL/IConsoleManager.h"
#include "RHI.h"
#include "DataDrivenShaderPlatformInfo.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "Materials/MaterialInstanceConstant.h"
#include "MeshDescription.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

#include <map>

DEFINE_LOG_CATEGORY_STATIC(LogEIImport, Log, All);

namespace
{
struct FImporter
{
	FString Folder;
	bool bNanite = false;
	TArray<UPackage*> Packages;

	FString Clean(const FString& In) const
	{
		FString Out;
		for (TCHAR C : In)
		{
			Out.AppendChar(FChar::IsAlnum(C) ? C : TEXT('_'));
		}
		return Out;
	}

	template <typename T>
	T* NewAsset(const FString& Name)
	{
		const FString PackageName = Folder / Clean(Name);
		UPackage* Package = CreatePackage(*PackageName);
		T* Asset = NewObject<T>(Package, *Clean(Name), RF_Public | RF_Standalone | RF_Transactional);
		Packages.Add(Package);
		return Asset;
	}

	void Finish(UObject* Asset)
	{
		Asset->PostEditChange();
		FAssetRegistryModule::AssetCreated(Asset);
		Asset->MarkPackageDirty();
	}

	UTexture2D* Texture(const FString& Name, ei::Image Image, bool bClamp)
	{
		if (!Image.valid())
		{
			return nullptr;
		}
		UTexture2D* T = NewAsset<UTexture2D>(TEXT("T_") + Name);
		std::vector<uint8_t>& Px = Image.mips.front();
		for (size_t I = 0; I + 3 < Px.size(); I += 4)
		{
			std::swap(Px[I], Px[I + 2]);  // RGBA -> BGRA source
		}
		T->Source.Init(Image.width, Image.height, 1, 1, TSF_BGRA8, Px.data());
		T->SRGB = true;
		T->CompressionSettings = TC_Default;
		T->MipGenSettings = TMGS_FromTextureGroup;
		T->LODGroup = TEXTUREGROUP_World;
		T->AddressX = T->AddressY = bClamp ? TA_Clamp : TA_Wrap;
		Finish(T);
		return T;
	}

	UMaterialInstanceConstant* Material(const FString& Name, UMaterialInterface* Parent, UTexture2D* Tex)
	{
		UMaterialInstanceConstant* M = NewAsset<UMaterialInstanceConstant>(TEXT("MI_") + Name);
		M->SetParentEditorOnly(Parent);
		if (Tex)
		{
			M->SetTextureParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Tex")), Tex);
		}
		else
		{
			M->SetVectorParameterValueEditorOnly(FMaterialParameterInfo(TEXT("Tint")), FLinearColor(0.8f, 0.2f, 0.8f));
		}
		Finish(M);
		return M;
	}

	UStaticMesh* Mesh(const FString& Name, const EIUnreal::FMeshInput& In, UMaterialInterface* Mat, bool bAllowNanite, bool bAuthoredArena = false)
	{
		FMeshDescription Desc;
		if (!EIUnreal::FillDescription(Desc, In))
		{
			return nullptr;
		}
		UStaticMesh* M = NewAsset<UStaticMesh>(TEXT("SM_") + Name);
		M->GetStaticMaterials().Add(FStaticMaterial(Mat, FName(TEXT("EI")), FName(TEXT("EI"))));
		FStaticMeshSourceModel& Source = M->AddSourceModel();
		Source.BuildSettings.bRecomputeNormals = false;
		Source.BuildSettings.bRecomputeTangents = !bAuthoredArena;
		Source.BuildSettings.bGenerateLightmapUVs = false;
		Source.BuildSettings.bRemoveDegenerates = !bAuthoredArena;
		Source.BuildSettings.bUseMikkTSpace = !bAuthoredArena;
        if(bAuthoredArena){
            Source.BuildSettings.bUseHighPrecisionTangentBasis = true;
            Source.BuildSettings.bUseFullPrecisionUVs = true;
            Source.BuildSettings.MaxLumenMeshCards = 32;
            M->bAllowCPUAccess = true; // exact authored geometry regression in packaged Development
            // The renderer can use a default section without a map entry,
            // but DF/card builders size their material table from this map.
            // Keep the sole authored section explicit in both source maps.
            FMeshSectionInfo Section(0);Section.bEnableCollision=false;Section.bCastShadow=false;
            Section.bVisibleInRayTracing=true;Section.bAffectDistanceFieldLighting=true;
            M->GetSectionInfoMap().Set(0,0,Section);
            M->GetOriginalSectionInfoMap().Set(0,0,Section);
        }
		Source.BuildSettings.DistanceFieldResolutionScale = 1.0f;
		Source.BuildSettings.bGenerateDistanceFieldAsIfTwoSided = true;
		M->CreateMeshDescription(0, MoveTemp(Desc));
		M->CommitMeshDescription(0);
		FMeshNaniteSettings Nanite = M->GetNaniteSettings();
		Nanite.bEnabled = bNanite && bAllowNanite;
		M->SetNaniteSettings(Nanite);
		M->SetLightingGuid();
		M->Build(true);
		Finish(M);
		return M;
	}
};

UMaterialInterface* Base(const TCHAR* Path)
{
	UMaterialInterface* M = LoadObject<UMaterialInterface>(nullptr, Path);
	if (!M)
	{
		UE_LOG(LogEIImport, Error, TEXT("Missing %s: run Scripts/create_assets.py first"), Path);
	}
	return M;
}

// Authored remake geometry only. This early commandlet path never opens a
// player archive, imports an original texture, or creates a map/profile.
int32 BakeArenaSurround()
{
    auto Material=Base(TEXT("/Game/EI/M_EIArenaSurround.M_EIArenaSurround"));if(!Material)return 2;
    FImporter Importer;Importer.Folder=TEXT("/Game/EI");
    auto CVar=[](const TCHAR* Name){auto V=IConsoleManager::Get().FindConsoleVariable(Name);return V?V->GetInt():-1;};
    const bool ShaderValid=FDataDrivenShaderPlatformInfo::IsValid(GMaxRHIShaderPlatform);
    const FString ShaderName=ShaderValid?FDataDrivenShaderPlatformInfo::GetName(GMaxRHIShaderPlatform).ToString():TEXT("uninitialized");
    UE_LOG(LogEIImport,Display,TEXT("EI_ARENA_MESH_CONFIG generate_df=%d card_representation=%d shader_platform=%s supports_lumen=%d df_queue=%d card_queue=%d"),CVar(TEXT("r.GenerateMeshDistanceFields")),CVar(TEXT("r.MeshCardRepresentation")),*ShaderName,ShaderValid?int32(FDataDrivenShaderPlatformInfo::GetSupportsLumenGI(GMaxRHIShaderPlatform)):-1,int32(GDistanceFieldAsyncQueue!=nullptr),int32(GCardRepresentationAsyncQueue!=nullptr));
    TArray<UStaticMesh*> Meshes;
    for(bool Overview:{false,true}){
        const auto Shape=ei::arena::snowSurround(Overview);
        std::vector<ei::Vec3> Normals(Shape.vertices.size(),ei::Vec3{0,0,1});
        std::vector<ei::Vec2> UV(Shape.vertices.size(),ei::Vec2{0,0});
        EIUnreal::FMeshInput Input;Input.Positions=&Shape.vertices;Input.Normals=&Normals;Input.UV=&UV;Input.Indices=&Shape.indices;
        auto Mesh=Importer.Mesh(Overview?TEXT("EIArenaSurround192"):TEXT("EIArenaSurround64"),Input,Material,false,true);
        if(!Mesh)return 1;Meshes.Add(Mesh);
    }
    auto Report=[&Meshes](const TCHAR* Stage){for(auto Mesh:Meshes){
        auto Data=Mesh->GetRenderData();const auto& Settings=Mesh->GetSourceModel(0).BuildSettings;
        auto Material=Mesh->GetStaticMaterials().Num()>0?Mesh->GetStaticMaterials()[0].MaterialInterface.Get():nullptr;
        auto DF=Data&&Data->LODResources.Num()>0?Data->LODResources[0].DistanceFieldData:nullptr;
        auto Cards=Data&&Data->LODResources.Num()>0?Data->LODResources[0].CardRepresentationData:nullptr;
        UE_LOG(LogEIImport,Display,TEXT("EI_ARENA_MESH_STATE %s %s compiling=%d max_cards=%d section_map=%d render_sections=%d material_two_sided=%d material_blend=%d df_scale=%g two_sided_df=%d force_df=%d df_queue_tasks=%d card_queue_tasks=%d df_ptr=%d df_valid=%d df_async=%d df_bytes=%d card_ptr=%d cards=%d surfels=%d"),Stage,*Mesh->GetPathName(),int32(Mesh->IsCompiling()),Settings.MaxLumenMeshCards,Mesh->GetSectionInfoMap().GetSectionNumber(0),Data&&Data->LODResources.Num()>0?Data->LODResources[0].Sections.Num():0,Material?int32(Material->IsTwoSided()):-1,Material?int32(Material->GetBlendMode()):-1,Settings.DistanceFieldResolutionScale,int32(Settings.bGenerateDistanceFieldAsIfTwoSided),int32(Mesh->bGenerateMeshDistanceField),GDistanceFieldAsyncQueue?GDistanceFieldAsyncQueue->GetNumOutstandingTasks(Mesh):-1,GCardRepresentationAsyncQueue?GCardRepresentationAsyncQueue->GetNumOutstandingTasks(Mesh):-1,int32(DF!=nullptr),int32(DF&&DF->IsValid()),int32(DF&&DF->bAsyncBuilding),DF?DF->AlwaysLoadedMip.Num():0,int32(Cards!=nullptr),Cards?Cards->MeshCardsBuildData.CardBuildData.Num():0,Cards?Cards->MeshCardsBuildData.DebugData.NumSurfels:0);
    }};
    FAssetCompilingManager::Get().FinishAllCompilation();
    Report(TEXT("after_mesh_compile"));
    // UE defers base-mesh card creation until its distance-field task ends.
    // An empty card queue alone therefore does not mean the mesh is ready.
    UE_LOG(LogEIImport,Display,TEXT("EI_ARENA_MESH_WAIT distance_fields"));
    if(GDistanceFieldAsyncQueue)GDistanceFieldAsyncQueue->BlockUntilAllBuildsComplete();
    Report(TEXT("after_df_wait"));
    UE_LOG(LogEIImport,Display,TEXT("EI_ARENA_MESH_WAIT lumen_cards"));
    if(GCardRepresentationAsyncQueue)GCardRepresentationAsyncQueue->BlockUntilAllBuildsComplete();
    Report(TEXT("after_card_wait"));
    for(int32 I=0;I<Meshes.Num();++I){
        auto Mesh=Meshes[I];auto Data=Mesh->GetRenderData();
        if(!Data||Data->LODResources.Num()!=1){UE_LOG(LogEIImport,Error,TEXT("Authored arena mesh has no sole LOD"));return 1;}
        const auto& LOD=Data->LODResources[0];const auto Cards=LOD.CardRepresentationData;
        const int32 Count=Cards?Cards->MeshCardsBuildData.CardBuildData.Num():0;
        if(Count<=0||LOD.GetNumVertices()!=(I?5376:1792)||LOD.IndexBuffer.GetNumIndices()!=uint32(I?27648:9216)){
            UE_LOG(LogEIImport,Error,TEXT("Authored arena mesh incomplete: %s vertices=%d indices=%u lumen_cards=%d"),*Mesh->GetPathName(),LOD.GetNumVertices(),LOD.IndexBuffer.GetNumIndices(),Count);return 1;
        }
        UE_LOG(LogEIImport,Display,TEXT("EI_ARENA_MESH %s vertices=%d indices=%u lumen_cards=%d source_only=1"),*Mesh->GetPathName(),LOD.GetNumVertices(),LOD.IndexBuffer.GetNumIndices(),Count);
    }
    if(!UEditorLoadingAndSavingUtils::SavePackages(Importer.Packages,false)){UE_LOG(LogEIImport,Error,TEXT("Cannot save authored arena mesh assets"));return 1;}
    return 0;
}
}
#endif

UEIImportCommandlet::UEIImportCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UEIImportCommandlet::Main(const FString& Params)
{
#if WITH_EDITOR
    if(FParse::Param(*Params,TEXT("EIArenaMeshes")))return BakeArenaSurround();
	const double Start = FPlatformTime::Seconds();
	FString Root, MapName = TEXT("zone1"), MobName;
	if (!FParse::Value(*Params, TEXT("EIRoot="), Root))
	{
		Root = FPaths::Combine(FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA")), TEXT("Godot/app_userdata/Cursed Lands/game"));
	}
	FParse::Value(*Params, TEXT("EIMap="), MapName);
	MapName = MapName.ToLower();
	if (!FParse::Value(*Params, TEXT("EIMob="), MobName))
	{
		MobName = MapName;
	}
	const bool bUnits = FParse::Param(*Params, TEXT("EIUnits"));
	FImporter Importer;
	FString OutName = MapName;
	FParse::Value(*Params, TEXT("EIOut="), OutName);
	Importer.Folder = TEXT("/Game/Imported/") + OutName;
	Importer.bNanite = FParse::Param(*Params, TEXT("Nanite"));

	UMaterialInterface* Opaque = Base(TEXT("/Game/EI/M_EIFigure.M_EIFigure"));
	UMaterialInterface* Masked = Base(TEXT("/Game/EI/M_EIFigureMasked.M_EIFigureMasked"));
	UMaterialInterface* Land = Base(TEXT("/Game/EI/M_EITerrain.M_EITerrain"));
	UMaterialInterface* WaterBase = Base(TEXT("/Game/EI/M_EIWater.M_EIWater"));
	if (!Opaque || !Masked || !Land || !WaterBase)
	{
		return 2;
	}

	ei::GameData Game;
	std::string Error;
	if (!Game.open(TCHAR_TO_UTF8(*Root), &Error))
	{
		UE_LOG(LogEIImport, Error, TEXT("%s"), UTF8_TO_TCHAR(Error.c_str()));
		return 1;
	}
	const std::string Map = TCHAR_TO_UTF8(*MapName);
	auto Mpr = ei::ResArchive::open(Game.findFile("maps/" + Map + ".mpr"));
	auto Terrain = Mpr ? ei::Terrain::load(*Mpr, Map) : nullptr;
	if (!Terrain)
	{
		UE_LOG(LogEIImport, Error, TEXT("Cannot read maps/%s.mpr"), *MapName);
		return 1;
	}

	UWorld* World = UEditorLoadingAndSavingUtils::NewBlankMap(false);
	if (!World)
	{
		UE_LOG(LogEIImport, Error, TEXT("Cannot create a level"));
		return 1;
	}
	FActorSpawnParameters SpawnParams;
	SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Terrain.
	std::vector<ei::Image> Atlases;
	for (int I = 0; I < Terrain->texturesCount; ++I)
	{
		char Name[96];
		std::snprintf(Name, sizeof Name, "%s%03d", Terrain->prefix.c_str(), I);
		Atlases.push_back(Game.loadImage(Name));
	}
	const int32 AtlasCount = FMath::Max(1, Terrain->texturesCount);
	UTexture2D* AtlasTex = Importer.Texture(MapName + TEXT("_atlas"), EIUnreal::PackAtlasesVertically(Atlases, Terrain->textureSize), true);
	UMaterialInterface* LandMI = Importer.Material(MapName + TEXT("_land"), Land, AtlasTex);
	UMaterialInterface* WaterMI = Importer.Material(MapName + TEXT("_water"), WaterBase, AtlasTex);
	for (const ei::TerrainSector& S : Terrain->sectors)
	{
		for (int32 Layer = 0; Layer < 2; ++Layer)
		{
			const ei::MeshArrays& A = Layer == 0 ? S.land : S.water;
			if (A.empty())
			{
				continue;
			}
			EIUnreal::FMeshInput In;
			In.Positions = &A.positions;
			In.Normals = &A.normals;
			In.UV = &A.uv;
			In.Colors = &A.colors;
			In.Indices = &A.indices;
			In.RemapUV = EIUnreal::AtlasRemap(A, AtlasCount);
			const FString Name = FString::Printf(TEXT("%s_%s_%02d_%02d"), *MapName, Layer ? TEXT("water") : TEXT("land"), S.sx, S.sy);
			UStaticMesh* Mesh = Importer.Mesh(Name, In, Layer ? WaterMI : LandMI, Layer == 0);
			if (!Mesh)
			{
				continue;
			}
			AStaticMeshActor* Actor = World->SpawnActor<AStaticMeshActor>(FVector::ZeroVector, FRotator::ZeroRotator, SpawnParams);
			Actor->SetActorLabel(Name);
			UStaticMeshComponent* C = Actor->GetStaticMeshComponent();
			C->SetMobility(EComponentMobility::Static);
			C->SetStaticMesh(Mesh);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetCastShadow(Layer == 0);
		}
	}

	// Figures, instanced per mesh and texture.
	ei::Mob Mob = ei::Mob::load(Game.readFile("maps/" + std::string(TCHAR_TO_UTF8(*MobName.ToLower())) + ".mob"));
	std::vector<std::shared_ptr<ei::FigModel>> Models;
	std::vector<ei::PlacedPart> Parts = ei::placeObjects(Game, *Terrain, Mob, Models);
	TMap<FString, UMaterialInterface*> Materials;
	std::map<std::pair<const ei::Fig*, std::string>, UStaticMesh*> Meshes;
	TMap<TPair<UStaticMesh*, UMaterialInterface*>, TArray<FTransform>> Groups;
	for (const ei::PlacedPart& P : Parts)
	{
		if (P.isUnit && !bUnits)
		{
			continue;
		}
		const FString Tex = UTF8_TO_TCHAR(P.texture.c_str());
		UMaterialInterface*& Mat = Materials.FindOrAdd(Tex);
		if (!Mat)
		{
			ei::Image Image = Game.loadImage(P.texture);
			const bool bMasked = Image.valid() && Image.hasTransparency();
			Mat = Importer.Material(Tex.IsEmpty() ? TEXT("none") : Tex, bMasked ? Masked : Opaque,
				Importer.Texture(Tex, std::move(Image), false));
		}
		char Key[96];
		std::snprintf(Key, sizeof Key, "%.6g|%.6g|%.6g", P.complexion.x, P.complexion.y, P.complexion.z);
		UStaticMesh*& Mesh = Meshes[{P.fig, Key}];
		if (!Mesh)
		{
			ei::FigMesh Built = ei::fig::build(*P.fig, P.complexion);
			EIUnreal::FMeshInput In;
			In.Positions = &Built.positions;
			In.Normals = &Built.normals;
			In.UV = &Built.uv;
			In.Indices = &Built.indices;
			const FString Name = FString::Printf(TEXT("%s_%s_%u"), UTF8_TO_TCHAR(P.templ.c_str()), UTF8_TO_TCHAR(P.part.c_str()),
				GetTypeHash(FString(UTF8_TO_TCHAR(Key))));
			Mesh = Importer.Mesh(Name, In, Mat, true);
		}
		if (Mesh)
		{
			Groups.FindOrAdd(TPair<UStaticMesh*, UMaterialInterface*>(Mesh, Mat)).Add(FTransform(EIUnreal::Rot(P.rotation), EIUnreal::PosD(P.position)));
		}
	}
	// Async mesh builds must finish before components read them or packages save.
	FAssetCompilingManager::Get().FinishAllCompilation();
	for (auto& [Key, Transforms] : Groups)
	{
		AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, SpawnParams);
		UInstancedStaticMeshComponent* C = NewObject<UInstancedStaticMeshComponent>(Actor, TEXT("Instances"), RF_Transactional);
		C->SetMobility(EComponentMobility::Static);
		Actor->SetRootComponent(C);
		Actor->AddInstanceComponent(C);
		C->SetStaticMesh(Key.Key);
		C->SetMaterial(0, Key.Value);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->RegisterComponent();
		C->AddInstances(Transforms, false, true);
		Actor->SetActorLabel(Key.Key->GetName());
	}
	// The same lights as AEIMapActor: LIGHT records and torch fires.
	int32 Lights = 0;
	auto AddLight = [&](const ei::Vec3& At, const FLinearColor& Color, float RadiusM)
	{
		APointLight* Light = World->SpawnActor<APointLight>(EIUnreal::PosD(At), FRotator::ZeroRotator, SpawnParams);
		UPointLightComponent* C = Cast<UPointLightComponent>(Light->GetLightComponent());
		C->SetMobility(EComponentMobility::Movable);
		C->SetIntensityUnits(ELightUnits::Candelas);
		C->SetIntensity(EIFullLight() * FMath::Max(1.0f, RadiusM));
		C->SetAttenuationRadius(FMath::Max(1.0f, RadiusM) * EIUnreal::Scale);
		C->SetLightColor(Color);
		C->SetCastShadows(false);
		++Lights;
	};
	for (const ei::MobLight& L : Mob.lights)
	{
		AddLight(L.position, EIUnreal::Col(L.color), L.radius);
	}
	for (const ei::MobObject& O : Mob.objects)
	{
		if (O.kind == "TORCH")
		{
			const ei::Vec3 At{O.position.x + O.torchOffset.x, O.position.y + O.torchOffset.y,
				Terrain->heightAt(O.position.x, O.position.y) + O.position.z + O.torchOffset.z};
			AddLight(At, FLinearColor(1.0f, 0.55f, 0.25f), FMath::Max(2.0f, O.torchStrength * 10.0f));
		}
	}

	FAssetCompilingManager::Get().FinishAllCompilation();
	const FString LevelName = Importer.Folder / (TEXT("L_") + MapName);
	if (!UEditorLoadingAndSavingUtils::SaveMap(World, LevelName))
	{
		UE_LOG(LogEIImport, Error, TEXT("Cannot save %s"), *LevelName);
		return 1;
	}
	if (!UEditorLoadingAndSavingUtils::SavePackages(Importer.Packages, false))
	{
		UE_LOG(LogEIImport, Error, TEXT("Saving the imported assets failed"));
		return 1;
	}
	UE_LOG(LogEIImport, Display, TEXT("EI_IMPORT %s: %d packages, %d meshes, %d instance groups, %d lights, nanite=%d, %.1f s"),
		*LevelName, Importer.Packages.Num(), int32(Meshes.size()) + int32(Terrain->sectors.size()), Groups.Num(),
		Lights, int32(Importer.bNanite), FPlatformTime::Seconds() - Start);
	return 0;
#else
	return 1;
#endif
}
