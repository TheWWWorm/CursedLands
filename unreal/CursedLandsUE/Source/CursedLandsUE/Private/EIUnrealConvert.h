// EI space -> Unreal space and runtime asset construction.
//
// EI is right-handed, Z up, metres. Unreal is left-handed, Z up, centimetres.
// Mapping (x, y, z) -> (x, -y, z) * 100 relabels the axes without mirroring
// the physical shape, so physical winding is kept: EI front faces are
// counter-clockwise from the front, as Unreal's. EIFormats stores triangles
// in the remake's (Godot, clockwise-front) order; BuildMesh reverses them.
// A rotation (w, x, y, z) about EI axes is (w, -x, y, -z) in Unreal axes.
#pragma once

#include "CoreMinimal.h"
#include "EIFormats.h"

class UMaterialInterface;
class FStaticMeshRenderData;
struct FMeshDescription;
class UStaticMesh;
class UTexture2D;

namespace EIUnreal
{
constexpr float Scale = 100.0f;

inline FVector3f Pos(const ei::Vec3& V) { return FVector3f(V.x * Scale, -V.y * Scale, V.z * Scale); }
inline FVector PosD(const ei::Vec3& V) { return FVector(V.x * Scale, -V.y * Scale, V.z * Scale); }
inline FVector3f Dir(const ei::Vec3& V) { return FVector3f(V.x, -V.y, V.z); }
inline FQuat Rot(const ei::Quat& Q) { return FQuat(-Q.x, Q.y, -Q.z, Q.w).GetNormalized(); }
inline FLinearColor Col(const ei::Color& C) { return FLinearColor(C.r, C.g, C.b, C.a); }
// Unreal -> EI position, and EI -> Unreal in double precision (PosD scales in float).
inline ei::Vec3 ToEI(const FVector& V) { return {float(V.X / 100.0), float(-V.Y / 100.0), float(V.Z / 100.0)}; }
inline FVector ToUnreal(const ei::Vec3& V) { return FVector(V.x * 100.0, -V.y * 100.0, V.z * 100.0); }

// EIFormats' UTF-8 strings <-> FString.
inline std::string Utf8(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }
inline FString Wide(const std::string& S) { return UTF8_TO_TCHAR(S.c_str()); }
ei::Image LoadObjectDetail(const std::string& Name);
std::vector<std::string> PackWornItems(const TArray<FString>& Items, const TArray<float>& Wear);

// The figure materials (opaque, and alpha-tested for masked textures).
constexpr const TCHAR* FigureOpaquePath = TEXT("/Game/EI/M_EIFigure.M_EIFigure");
constexpr const TCHAR* FigureMaskedPath = TEXT("/Game/EI/M_EIFigureMasked.M_EIFigureMasked");
// The wisp's soft-alpha glowing figure (unit_model.gd _material soft_alpha + EIWispGlow): its atlas is translucent
// throughout, so the masked figure's 0.5 alpha test drew nothing of it (CL-198).
constexpr const TCHAR* FigureWispPath = TEXT("/Game/EI/M_EIFigureWisp.M_EIFigureWisp");
inline bool FigureIsWisp(const FString& AssetName) { return AssetName.Equals(TEXT("unmowi"), ESearchCase::IgnoreCase); }

struct FMeshInput
{
	const std::vector<ei::Vec3>* Positions = nullptr;
	const std::vector<ei::Vec3>* Normals = nullptr;
	const std::vector<ei::Vec2>* UV = nullptr;
	const std::vector<ei::Color>* Colors = nullptr;  // optional
	// The colours are data bytes (byte / 255), read back unchanged by a material.
	bool bColorBytes = false;
	// Optional extra channels (UV1, UV2): M_EIFigureFoliage's figure root and
	// height above it / stiffness.
	const std::vector<ei::Vec2>* UV1 = nullptr;
	const std::vector<ei::Vec2>* UV2 = nullptr;
	// UV3: gfx_ground_contact's per-vertex (band, floor) of placed scenery.
	const std::vector<ei::Vec2>* UV3 = nullptr;
	const std::vector<uint32_t>* Indices = nullptr;   // remake order
	// Optional UV remap, e.g. a terrain atlas index -> packed atlas row.
	TFunction<FVector2f(int32 Vertex, const ei::Vec2& UV)> RemapUV;
	// Optional LOD 1 over the same vertices (remake order) and its detail size
	// in EI metres: used once that size projects below one pixel (Godot's
	// mesh LOD threshold), the engine's native LOD selection by screen size.
	const std::vector<uint32_t>* FarIndices = nullptr;
	float FarErrorM = 0.0f;
	// Land: full-precision UVs and 16-bit normals instead of the fast build's
	// halves and bytes (BuildMesh, the single LOD path: land has no far LOD). A packed
	// atlas row's half-float V is off by up to AtlasCount / 4 texels of a 48-texel tile at V >= 0.5.
	bool bPrecise = false;
	// Unremapped UV0 drives the normal maps of profiled scenery.
	bool bUVTangents = false;
};

// The LOD 1 screen size where an error of ErrorCm projects to PixelThreshold
// pixels on a ScreenHeight-pixel view: the engine's screen size is the bounding
// sphere's diameter over the view height, R / (d tan(fov / 2)), and the error
// covers ErrorCm H / (2 d tan(fov / 2)) pixels.
inline float LodScreenSize(float SphereRadiusCm, float ErrorCm, float ScreenHeight, float PixelThreshold = 1.0f)
{
	return ErrorCm > 0.0f && ScreenHeight > 0.0f ? 2.0f * PixelThreshold * SphereRadiusCm / (ErrorCm * ScreenHeight) : 0.0f;
}

// Fills a one-section description (slot "EI"); false when nothing is left.
bool FillDescription(FMeshDescription& Desc, const FMeshInput& Input);

// Builds a transient static mesh with one section using the fast runtime
// path (works in packaged builds; no Nanite, distance field or Lumen cards).
// bCollision keeps CPU copies and cooks complex-as-simple collision at
// runtime (terrain and scenery for traces and the navmesh).
UStaticMesh* BuildMesh(UObject* Outer, const FMeshInput& Input, UMaterialInterface* Material, bool bCollision = false);
// Load profile: the time BuildMesh and BuildMeshFromDescriptions spent (ms) since the caller reset it.
struct FMeshBuildTimes
{
	double DescriptionMs = 0.0, BuildMs = 0.0, PhysicsMs = 0.0;
	int32 Meshes = 0, Collision = 0;
	int32 CookFailures = 0;  // async cooks that finished without a body (FinishPhysicsCooks)
};
// Whether a collision mesh's body holds cooked triangles (CTF_UseComplexAsSimple).
bool HasCookedTriangles(const UStaticMesh* Mesh);
FMeshBuildTimes& MeshBuildTimes();
// -EICheckRenderFill: the meshes BuildMeshFromRenderData compared with the description build, and those that differ
// (reset by the map load; the play report's mesh_fill_checked / mesh_fill_mismatches).
struct FFillChecks
{
	int32 Checked = 0, Mismatches = 0;
};
FFillChecks& FillChecks();
// A batch of collision cooks: between these, BuildMesh's collision meshes cook on the task workers, and
// FinishPhysicsCooks returns once every one of them has finished (game thread). A component of such a mesh is
// registered after FinishPhysicsCooks: registering it earlier would cook its body again on the game thread.
void BeginPhysicsCooks();
void FinishPhysicsCooks();
// The same from a filled description (FillDescription may run on a worker).
UStaticMesh* BuildMeshFromDescription(UObject* Outer, const FMeshDescription& Desc, UMaterialInterface* Material, bool bCollision = false, bool bPrecise = false);
// One description per LOD.
UStaticMesh* BuildMeshFromDescriptions(UObject* Outer, const TArray<const FMeshDescription*>& Descs, UMaterialInterface* Material, bool bCollision = false, bool bPrecise = false);

// A mesh's render data made straight from its input, without a description or an engine object (FillRenderData
// may run on a task worker): the buffers, sections and bounds that BuildMesh's description and the engine's fast
// build (UStaticMesh::BuildFromMeshDescription) make of it, value for value, with BuildMesh's far LOD.
struct FRenderFill
{
	TUniquePtr<FStaticMeshRenderData> Render;
	FBoxSphereBounds Bounds = FBoxSphereBounds(ForceInit);
	float FarErrorM = 0.0f;  // > 0: LOD 1 is the input's far indices
};
bool FillRenderData(FRenderFill& Out, const FMeshInput& Input, bool bCollision);
// -EIDescriptionMeshes: the meshes through descriptions and the engine's build, as before the fill (the comparison).
bool DescriptionMeshes();
// The mesh of a filled render data (game thread): the rest of the fast build, the collision as BuildMesh's.
// -EICheckRenderFill: the same input also goes through the description and the engine's build, and every buffer
// is compared byte for byte (FillChecks).
UStaticMesh* BuildMeshFromRenderData(UObject* Outer, FRenderFill&& Fill, UMaterialInterface* Material, bool bCollision,
	const FMeshInput* CheckInput = nullptr);

// RGBA8 texture with the image's complete mip chain.
// bAnisotropic: the World group's filter under r.MaxAnisotropy (q_aniso), where the fixed
// trilinear filter smears a ground seen at an angle.
UTexture2D* MakeTexture(const ei::Image& Image, bool bSRGB, bool bClamp, bool bAnisotropic = false,
	bool bPrepareArt = true);
FIntPoint AuthoredTextureSize(UTexture2D* Texture);

// Terrain vertex UV -> the atlas's row in PackAtlasesVertically's image.
TFunction<FVector2f(int32, const ei::Vec2&)> AtlasRemap(const ei::MeshArrays& Arrays, int32 AtlasCount);

// Packs `Atlases` (all Size x Size) vertically into one image.
ei::Image PackAtlasesVertically(const std::vector<ei::Image>& Atlases, int Size);
// terrain.gd _load_atlases / _atlas_image: a texture pack's larger atlases (square, a multiple of the map's
// texture size, up to 8192) are used as they are, at the largest size among them; a smaller valid layer of a
// partial pack is resampled up to it. Returns that size; an atlas that fits no rule is left for the packer's
// magenta.
int FitAtlasesToSource(std::vector<ei::Image>& Atlases, int TextureSize);
}
