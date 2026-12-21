#include "EIUnrealConvert.h"
#include "Misc/App.h"
#include "EIArtUpscale.h"
#include "EIUiState.h"
#include "EIFormats_surface.h"
#include "EIFormats_camp.h"
#include <array>
#include "PhysicsEngine/BodySetup.h"
#include "Async/TaskGraphInterfaces.h"
#include "HAL/IConsoleManager.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/StaticMesh.h"
#include "StaticMeshResources.h"
#include "UnrealClient.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInterface.h"
#include "MeshDescription.h"
#include "StaticMeshAttributes.h"
#include "TextureResource.h"

namespace EIUnreal
{

ei::Image LoadObjectDetail(const std::string& Name)
{
	if (ei::surface::detailFingerprint(Name).empty()) return {};
	const FString Path = FPaths::ProjectDir() / TEXT("Resources/SurfaceDetail") / (Wide(Name) + TEXT(".png"));
	TArray<uint8> Encoded;
	if (!FFileHelper::LoadFileToArray(Encoded, *Path, FILEREAD_Silent) || Encoded.IsEmpty()) return {};
	ei::Image Map = ei::mmp::decode(ei::Bytes(Encoded.GetData(), Encoded.GetData() + Encoded.Num()));
	if (!Map.valid() || Map.width != 512 || Map.height != 512) return {};
	ei::mmp::generateMips(Map);
	return Map;
}

std::vector<std::string> PackWornItems(const TArray<FString>& Items, const TArray<float>& Wear)
{
	std::vector<std::string> Packed;
	Packed.reserve(Items.Num());
	for (int32 I = 0; I < Items.Num(); ++I)
		Packed.push_back(ei::camp::withWear(Utf8(Items[I]), Wear.IsValidIndex(I) ? Wear[I] : 0.0f));
	return Packed;
}

namespace
{
struct FFigureFrame
{
	FVector3f U = FVector3f::ZeroVector, V = FVector3f::ZeroVector;
};

// A figure may be mirrored, placed at any angle or merged into a scenery chunk. Use
// the final mesh and its UVs for both render paths, including ray hits without screen derivatives.
TArray<FFigureFrame> FigureFrames(const FMeshInput& In)
{
	TArray<FFigureFrame> Frames;
	if (!In.bUVTangents) return Frames;
	const auto& P = *In.Positions;
	const auto& UV = *In.UV;
	const auto& Tris = *In.Indices;
	Frames.SetNum(int32(P.size()));
	for (size_t I = 0; I + 2 < Tris.size(); I += 3)
	{
		const uint32 A = Tris[I], B = Tris[I + 1], C = Tris[I + 2];
		if (A >= P.size() || B >= P.size() || C >= P.size()) continue;
		const FVector3f E1 = Pos(P[B]) - Pos(P[A]), E2 = Pos(P[C]) - Pos(P[A]);
		const float U1 = UV[B].x - UV[A].x, V1 = UV[B].y - UV[A].y;
		const float U2 = UV[C].x - UV[A].x, V2 = UV[C].y - UV[A].y;
		const float Det = U1 * V2 - U2 * V1;
		if (FMath::Abs(Det) < 1.e-10f) continue;
		const float Side = Det < 0.f ? -1.f : 1.f;
		const FVector3f AlongU = (E1 * V2 - E2 * V1) * Side;
		const FVector3f AlongV = (E2 * U1 - E1 * U2) * Side;
		for (const uint32 Index : {A, B, C})
		{
			Frames[Index].U += AlongU;
			Frames[Index].V += AlongV;
		}
	}
	return Frames;
}

FVector3f FigureTangent(const TArray<FFigureFrame>& Frames, int32 I, const FVector3f& N, float& Sign)
{
	if (!Frames.IsEmpty())
	{
		const FFigureFrame& Frame = Frames[I];
		FVector3f T = Frame.U - N * FVector3f::DotProduct(N, Frame.U);
		if (T.Normalize())
		{
			Sign = FVector3f::DotProduct(FVector3f::CrossProduct(N, T), Frame.V) < 0.f ? -1.f : 1.f;
			return T;
		}
	}
	// The previous orthogonal frame for meshes without relief and degenerate UVs.
	Sign = 1.f;
	const FVector3f Axis = FMath::Abs(N.Z) < 0.9f ? FVector3f::UpVector : FVector3f::ForwardVector;
	return FVector3f::CrossProduct(Axis, N).GetSafeNormal();
}
}


bool FillDescription(FMeshDescription& Desc, const FMeshInput& In)
{
	const int32 Count = int32(In.Positions->size());
	if (Count == 0 || In.Indices->size() < 3)
	{
		return false;
	}
	const auto Frames = FigureFrames(In);
	FStaticMeshAttributes Attributes(Desc);
	Attributes.Register();
	TVertexAttributesRef<FVector3f> Positions = Attributes.GetVertexPositions();
	TVertexInstanceAttributesRef<FVector3f> Normals = Attributes.GetVertexInstanceNormals();
	TVertexInstanceAttributesRef<FVector3f> Tangents = Attributes.GetVertexInstanceTangents();
	TVertexInstanceAttributesRef<float> Signs = Attributes.GetVertexInstanceBinormalSigns();
	TVertexInstanceAttributesRef<FVector2f> UVs = Attributes.GetVertexInstanceUVs();
	TVertexInstanceAttributesRef<FVector4f> Colors = Attributes.GetVertexInstanceColors();
	UVs.SetNumChannels(In.UV3 ? 4 : In.UV2 ? 3 : In.UV1 ? 2 : 1);

	Desc.ReserveNewVertices(Count);
	Desc.ReserveNewVertexInstances(Count);
	Desc.ReserveNewTriangles(int32(In.Indices->size() / 3));
	TArray<FVertexInstanceID> Instances;
	Instances.SetNumUninitialized(Count);
	for (int32 I = 0; I < Count; ++I)
	{
		const FVertexID Vertex = Desc.CreateVertex();
		Positions[Vertex] = Pos((*In.Positions)[I]);
		const FVertexInstanceID Instance = Desc.CreateVertexInstance(Vertex);
		const FVector3f N = Dir((*In.Normals)[I]).GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector);
		float Sign;
		Normals[Instance] = N;
		Tangents[Instance] = FigureTangent(Frames, I, N, Sign);
		Signs[Instance] = Sign;
		const ei::Vec2& UV = (*In.UV)[I];
		UVs.Set(Instance, 0, In.RemapUV ? In.RemapUV(I, UV) : FVector2f(UV.x, UV.y));
		if (In.UV1)
		{
			UVs.Set(Instance, 1, FVector2f((*In.UV1)[I].x, (*In.UV1)[I].y));
		}
		if (In.UV2)
		{
			UVs.Set(Instance, 2, FVector2f((*In.UV2)[I].x, (*In.UV2)[I].y));
			if (!In.UV1)
			{
				UVs.Set(Instance, 1, FVector2f::ZeroVector);
			}
		}
		if (In.UV3)
		{
			UVs.Set(Instance, 3, FVector2f((*In.UV3)[I].x, (*In.UV3)[I].y));
			if (!In.UV1)
			{
				UVs.Set(Instance, 1, FVector2f::ZeroVector);
			}
			if (!In.UV2)
			{
				UVs.Set(Instance, 2, FVector2f::ZeroVector);
			}
		}
		// The mesh build stores colours sRGB-encoded (ToFColor(true)): data bytes go in decoded.
		Colors[Instance] = !In.Colors ? FVector4f(1, 1, 1, 1) : In.bColorBytes
			? FVector4f(FLinearColor::FromSRGBColor(FLinearColor((*In.Colors)[I].r, (*In.Colors)[I].g, 0.0f, 1.0f).QuantizeRound()))
			: FVector4f(Col((*In.Colors)[I]));
		Instances[I] = Instance;
	}
	const FPolygonGroupID Group = Desc.CreatePolygonGroup();
	Attributes.GetPolygonGroupMaterialSlotNames()[Group] = FName(TEXT("EI"));
	const std::vector<uint32_t>& Idx = *In.Indices;
	for (size_t T = 0; T + 2 < Idx.size(); T += 3)
	{
		const uint32 A = Idx[T], B = Idx[T + 1], C = Idx[T + 2];
		if (A == B || B == C || A == C || A >= uint32(Count) || B >= uint32(Count) || C >= uint32(Count))
		{
			continue;
		}
		// Remake (clockwise-front) order -> Unreal (counter-clockwise-front).
		const FVertexInstanceID Tri[3] = {Instances[A], Instances[C], Instances[B]};
		Desc.CreateTriangle(Group, MakeArrayView(Tri, 3));
	}
	return Desc.Triangles().Num() > 0;
}

namespace
{
// FillDescription's vertex instances as UStaticMesh::BuildFromMeshDescription turns them into build vertices: one
// each, in order, the same expressions (the description's colour, then ToFColor(true) unless it is white).
bool FillBuildVertices(TArray<FStaticMeshBuildVertex>& Vertices, bool& bHasColors, int32& NumUVs, const FMeshInput& In)
{
	const int32 Count = int32(In.Positions->size());
	NumUVs = In.UV3 ? 4 : In.UV2 ? 3 : In.UV1 ? 2 : 1;
	const auto Frames = FigureFrames(In);
	Vertices.SetNumZeroed(Count);
	bHasColors = false;
	for (int32 I = 0; I < Count; ++I)
	{
		FStaticMeshBuildVertex& V = Vertices[I];
		V.Position = Pos((*In.Positions)[I]);
		const FVector3f N = Dir((*In.Normals)[I]).GetSafeNormal(UE_SMALL_NUMBER, FVector3f::UpVector);
		float Sign;
		V.TangentX = FigureTangent(Frames, I, N, Sign);
		V.TangentY = FVector3f::CrossProduct(N, V.TangentX).GetSafeNormal() * Sign;
		V.TangentZ = N;
		const ei::Vec2& UV = (*In.UV)[I];
		V.UVs[0] = In.RemapUV ? In.RemapUV(I, UV) : FVector2f(UV.x, UV.y);
		if (In.UV1)
		{
			V.UVs[1] = FVector2f((*In.UV1)[I].x, (*In.UV1)[I].y);
		}
		if (In.UV2)
		{
			V.UVs[2] = FVector2f((*In.UV2)[I].x, (*In.UV2)[I].y);
		}
		if (In.UV3)
		{
			V.UVs[3] = FVector2f((*In.UV3)[I].x, (*In.UV3)[I].y);
		}
		const FVector4f Described = !In.Colors ? FVector4f(1, 1, 1, 1) : In.bColorBytes
			? FVector4f(FLinearColor::FromSRGBColor(FLinearColor((*In.Colors)[I].r, (*In.Colors)[I].g, 0.0f, 1.0f).QuantizeRound()))
			: FVector4f(Col((*In.Colors)[I]));
		const FLinearColor Color(Described);
		if (Color != FLinearColor::White)
		{
			bHasColors = true;
			V.Color = Color.ToFColor(true);
		}
		else
		{
			V.Color = FColor::White;
		}
	}
	return true;
}

// FillDescription's triangles (the remake's order turned, degenerate and out-of-range ones left out) as the fast
// build's index buffer and its one section.
bool FillLod(FStaticMeshLODResources& LOD, const TArray<FStaticMeshBuildVertex>& Vertices, bool bHasColors, int32 NumUVs,
	const std::vector<uint32_t>& Idx)
{
	const uint32 Count = uint32(Vertices.Num());
	TArray<uint32> Indices;
	Indices.Reserve(int32(Idx.size()));
	uint32 MinIndex = TNumericLimits<uint32>::Max(), MaxIndex = TNumericLimits<uint32>::Min();
	for (size_t T = 0; T + 2 < Idx.size(); T += 3)
	{
		const uint32 A = Idx[T], B = Idx[T + 1], C = Idx[T + 2];
		if (A == B || B == C || A == C || A >= Count || B >= Count || C >= Count)
		{
			continue;
		}
		for (const uint32 Corner : {A, C, B})
		{
			Indices.Add(Corner);
			MinIndex = FMath::Min(MinIndex, Corner);
			MaxIndex = FMath::Max(MaxIndex, Corner);
		}
	}
	if (Indices.IsEmpty())
	{
		return false;
	}
	LOD.VertexBuffers.PositionVertexBuffer.Init(Vertices);
	FStaticMeshVertexBufferFlags Flags;
	Flags.bNeedsCPUAccess = true;
	Flags.bUseBackwardsCompatibleF16TruncUVs = false;
	LOD.VertexBuffers.StaticMeshVertexBuffer.Init(Vertices, NumUVs, Flags);
	if (bHasColors)
	{
		LOD.VertexBuffers.ColorVertexBuffer.Init(Vertices);
	}
	else
	{
		LOD.VertexBuffers.ColorVertexBuffer.InitFromSingleColor(FColor::White, Count);
	}
	FStaticMeshSection& Section = LOD.Sections.AddDefaulted_GetRef();
	Section.FirstIndex = 0;
	Section.NumTriangles = uint32(Indices.Num() / 3);
	Section.MinVertexIndex = MinIndex;
	Section.MaxVertexIndex = MaxIndex;
	Section.MaterialIndex = 0;  // the one slot, "EI"
	Section.bEnableCollision = true;
	Section.bCastShadow = true;
	const EIndexBufferStride::Type Stride = MaxIndex > TNumericLimits<uint16>::Max() ? EIndexBufferStride::Force32Bit : EIndexBufferStride::Force16Bit;
	LOD.IndexBuffer.SetIndices(Indices, Stride);
	LOD.bHasColorVertexData = true;
	// One vertex instance a vertex: the depth-only indices are the indices themselves.
	static IConsoleVariable* DepthOnly = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SupportDepthOnlyIndexBuffers"));
	static IConsoleVariable* Reversed = IConsoleManager::Get().FindConsoleVariable(TEXT("r.SupportReversedIndexBuffers"));
	const bool bDepthOnly = DepthOnly && DepthOnly->GetInt() != 0, bReversed = Reversed && Reversed->GetInt() != 0;
	if (bDepthOnly)
	{
		LOD.bHasDepthOnlyIndices = true;
		LOD.DepthOnlyIndexBuffer.SetIndices(Indices, Stride);
		LOD.DepthOnlyNumTriangles = uint32(Indices.Num() / 3);
	}
	if (bReversed)
	{
		TArray<uint32> Turned(Indices);
		for (int32 I = 0; I < Turned.Num(); I += 3)
		{
			Swap(Turned[I], Turned[I + 2]);
		}
		LOD.AdditionalIndexBuffers = new FAdditionalStaticMeshIndexBuffers();
		LOD.bHasReversedIndices = true;
		LOD.AdditionalIndexBuffers->ReversedIndexBuffer.SetIndices(Turned, Stride);
		if (bDepthOnly)
		{
			LOD.bHasReversedDepthOnlyIndices = true;
			LOD.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer.SetIndices(Turned, Stride);
		}
	}
	return true;
}

// FMeshDescription::GetBounds over FillDescription's vertices (every one has its instance).
FBoxSphereBounds InputBounds(const TArray<FStaticMeshBuildVertex>& Vertices)
{
	FBoxSphereBounds Bounds;
	FBox Box;
	Box.Init();
	for (const FStaticMeshBuildVertex& V : Vertices)
	{
		Box += FVector(V.Position);
	}
	Box.GetCenterAndExtents(Bounds.Origin, Bounds.BoxExtent);
	Bounds.SphereRadius = 0.0f;
	for (const FStaticMeshBuildVertex& V : Vertices)
	{
		Bounds.SphereRadius = FMath::Max<FVector::FReal>((FVector(V.Position) - Bounds.Origin).Size(), Bounds.SphereRadius);
	}
	return Bounds;
}
}  // namespace

bool DescriptionMeshes()
{
	static const bool bDescriptions = FParse::Param(FCommandLine::Get(), TEXT("EIDescriptionMeshes"));
	return bDescriptions;
}

bool FillRenderData(FRenderFill& Out, const FMeshInput& In, bool bCollision)
{
	Out = FRenderFill();
	if (In.Positions->empty() || In.Indices->size() < 3)
	{
		return false;
	}
	TArray<FStaticMeshBuildVertex> Vertices;
	bool bHasColors = false;
	int32 NumUVs = 1;
	FillBuildVertices(Vertices, bHasColors, NumUVs, In);
	// BuildMesh: the far LOD when it has fewer indices and its own triangles; precision only on one LOD.
	const bool bFar = In.FarIndices && In.FarErrorM > 0.0f && In.FarIndices->size() < In.Indices->size();
	auto Make = [&](int32 Lods, bool bPrecise) -> bool
	{
		Out.Render = MakeUnique<FStaticMeshRenderData>();
		Out.Render->AllocateLODResources(Lods);
		for (int32 L = 0; L < Lods; ++L)
		{
			FStaticMeshLODResources& LOD = Out.Render->LODResources[L];
			LOD.IndexBuffer.TrySetAllowCPUAccess(bCollision);
			if (bPrecise)
			{
				LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis(true);
				LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
			}
			if (!FillLod(LOD, Vertices, bHasColors, NumUVs, L == 0 ? *In.Indices : *In.FarIndices))
			{
				return false;
			}
		}
		return true;
	};
	if (!Make(bFar ? 2 : 1, !bFar && In.bPrecise))
	{
		Out.Render.Reset();
		// No far triangles: the near LOD alone (BuildMesh's fallback, without the precision).
		if (!bFar || !Make(1, false))
		{
			Out.Render.Reset();
			return false;
		}
	}
	else if (bFar)
	{
		Out.FarErrorM = In.FarErrorM;
	}
	Out.Bounds = InputBounds(Vertices);
	return true;
}

namespace
{
template <typename T>
bool SameArrays(const T* A, const T* B, int32 Count)
{
	return Count == 0 || (A && B && FMemory::Memcmp(A, B, size_t(Count) * sizeof(T)) == 0);
}

bool SameIndices(const FRawStaticIndexBuffer& A, const FRawStaticIndexBuffer& B)
{
	if (A.GetNumIndices() != B.GetNumIndices() || A.Is32Bit() != B.Is32Bit())
	{
		return false;
	}
	for (int32 I = 0; I < A.GetNumIndices(); ++I)
	{
		if (A.GetIndex(uint32(I)) != B.GetIndex(uint32(I)))
		{
			return false;
		}
	}
	return true;
}

// Every buffer, section and flag of two LODs, byte for byte; of the UVs, the input's channels. The engine's build
// stores all eight channels of build vertices it never cleared (FStaticMeshVertexBuffer::Init takes every channel of
// the vertex view), so the channels past the description's hold whatever memory they were given; the fill's are zero.
bool SameLod(const FStaticMeshLODResources& A, const FStaticMeshLODResources& B, uint32 UsedUVs, const TCHAR*& Why)
{
	const FPositionVertexBuffer& PA = A.VertexBuffers.PositionVertexBuffer, &PB = B.VertexBuffers.PositionVertexBuffer;
	const FStaticMeshVertexBuffer& SA = A.VertexBuffers.StaticMeshVertexBuffer, &SB = B.VertexBuffers.StaticMeshVertexBuffer;
	const FColorVertexBuffer& CA = A.VertexBuffers.ColorVertexBuffer, &CB = B.VertexBuffers.ColorVertexBuffer;
	if (PA.GetNumVertices() != PB.GetNumVertices() || PA.GetStride() != PB.GetStride()
		|| !SameArrays(static_cast<const uint8*>(PA.GetVertexData()), static_cast<const uint8*>(PB.GetVertexData()), int32(PA.GetNumVertices() * PA.GetStride())))
	{
		Why = TEXT("positions"); return false;
	}
	if (SA.GetNumVertices() != SB.GetNumVertices() || SA.GetNumTexCoords() != SB.GetNumTexCoords()
		|| SA.GetUseHighPrecisionTangentBasis() != SB.GetUseHighPrecisionTangentBasis() || SA.GetUseFullPrecisionUVs() != SB.GetUseFullPrecisionUVs()
		|| SA.GetTangentSize() != SB.GetTangentSize() || SA.GetTexCoordSize() != SB.GetTexCoordSize()
		|| !SameArrays(static_cast<const uint8*>(SA.GetTangentData()), static_cast<const uint8*>(SB.GetTangentData()), SA.GetTangentSize()))
	{
		Why = TEXT("tangents"); return false;
	}
	for (uint32 V = 0; V < SA.GetNumVertices(); ++V)
	{
		for (uint32 C = 0; C < FMath::Min(UsedUVs, SA.GetNumTexCoords()); ++C)
		{
			const FVector2f UA = SA.GetVertexUV(V, C), UB = SB.GetVertexUV(V, C);
			if (FMemory::Memcmp(&UA, &UB, sizeof(FVector2f)) != 0)
			{
				Why = TEXT("uvs"); return false;
			}
		}
	}
	if (CA.GetNumVertices() != CB.GetNumVertices() || CA.GetStride() != CB.GetStride())
	{
		Why = TEXT("colour buffer size"); return false;
	}
	for (uint32 I = 0; I < CA.GetNumVertices(); ++I)
	{
		if (CA.VertexColor(I) != CB.VertexColor(I))
		{
			Why = TEXT("colour"); return false;
		}
	}
	if (A.bHasColorVertexData != B.bHasColorVertexData || A.bHasDepthOnlyIndices != B.bHasDepthOnlyIndices
		|| A.bHasReversedIndices != B.bHasReversedIndices || A.bHasReversedDepthOnlyIndices != B.bHasReversedDepthOnlyIndices
		|| A.DepthOnlyNumTriangles != B.DepthOnlyNumTriangles || A.IndexBuffer.GetAllowCPUAccess() != B.IndexBuffer.GetAllowCPUAccess()
		|| !SameIndices(A.IndexBuffer, B.IndexBuffer) || !SameIndices(A.DepthOnlyIndexBuffer, B.DepthOnlyIndexBuffer))
	{
		Why = TEXT("lod flags or indices"); return false;
	}
	if ((A.AdditionalIndexBuffers != nullptr) != (B.AdditionalIndexBuffers != nullptr)
		|| (A.AdditionalIndexBuffers && (!SameIndices(A.AdditionalIndexBuffers->ReversedIndexBuffer, B.AdditionalIndexBuffers->ReversedIndexBuffer)
			|| !SameIndices(A.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer, B.AdditionalIndexBuffers->ReversedDepthOnlyIndexBuffer))))
	{
		Why = TEXT("reversed indices"); return false;
	}
	if (A.Sections.Num() != B.Sections.Num())
	{
		Why = TEXT("section count"); return false;
	}
	for (int32 I = 0; I < A.Sections.Num(); ++I)
	{
		const FStaticMeshSection& X = A.Sections[I], &Y = B.Sections[I];
		if (X.FirstIndex != Y.FirstIndex || X.NumTriangles != Y.NumTriangles || X.MinVertexIndex != Y.MinVertexIndex
			|| X.MaxVertexIndex != Y.MaxVertexIndex || X.MaterialIndex != Y.MaterialIndex || X.bEnableCollision != Y.bEnableCollision
			|| X.bCastShadow != Y.bCastShadow)
		{
			Why = TEXT("section"); return false;
		}
	}
	return true;
}

// -EICheckRenderFill: the description and the engine's fast build of the same input, against the fill.
bool MatchesDescriptionBuild(UStaticMesh* Mesh, const FRenderFill& Fill, const FMeshInput& In, bool bCollision)
{
	FMeshDescription Near, Far;
	if (!FillDescription(Near, In))
	{
		return false;
	}
	TArray<const FMeshDescription*> Descs = {&Near};
	bool bPrecise = In.bPrecise;
	if (In.FarIndices && In.FarErrorM > 0.0f && In.FarIndices->size() < In.Indices->size())
	{
		FMeshInput FarIn = In;
		FarIn.Indices = In.FarIndices;
		bPrecise = false;
		if (FillDescription(Far, FarIn))
		{
			Descs.Add(&Far);
		}
	}
	const uint32 UsedUVs = In.UV3 ? 4 : In.UV2 ? 3 : In.UV1 ? 2 : 1;
	FStaticMeshRenderData Reference;
	Reference.AllocateLODResources(Descs.Num());
	for (int32 L = 0; L < Descs.Num(); ++L)
	{
		FStaticMeshLODResources& LOD = Reference.LODResources[L];
		LOD.IndexBuffer.TrySetAllowCPUAccess(bCollision);
		if (bPrecise)
		{
			LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseHighPrecisionTangentBasis(true);
			LOD.VertexBuffers.StaticMeshVertexBuffer.SetUseFullPrecisionUVs(true);
		}
		Mesh->BuildFromMeshDescription(*Descs[L], LOD);
	}
	const FBoxSphereBounds Bounds = Near.GetBounds();
	if (Reference.LODResources.Num() != Fill.Render->LODResources.Num() || Bounds.Origin != Fill.Bounds.Origin
		|| Bounds.BoxExtent != Fill.Bounds.BoxExtent || Bounds.SphereRadius != Fill.Bounds.SphereRadius)
	{
		UE_LOG(LogTemp, Warning, TEXT("EI render fill LODs %d/%d or bounds differ"), Reference.LODResources.Num(), Fill.Render->LODResources.Num());
		return false;
	}
	for (int32 L = 0; L < Descs.Num(); ++L)
	{
		const TCHAR* Why = TEXT("");
		if (!SameLod(Reference.LODResources[L], Fill.Render->LODResources[L], UsedUVs, Why))
		{
			UE_LOG(LogTemp, Warning, TEXT("EI render fill LOD %d differs: %s"), L, Why);
			return false;
		}
	}
	return true;
}

// BuildMeshFromDescriptions' collision, for its meshes and the filled ones.
void SetUpCollision(UStaticMesh* Mesh, bool bTimed);
}  // namespace

UStaticMesh* BuildMeshFromRenderData(UObject* Outer, FRenderFill&& Fill, UMaterialInterface* Material, bool bCollision, const FMeshInput* CheckInput)
{
	check(IsInGameThread());
	if (!Fill.Render)
	{
		return nullptr;
	}
	const double BuildStart = FPlatformTime::Seconds();
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
	FStaticMaterial Slot(Material, FName(TEXT("EI")));
	Slot.UVChannelData = FMeshUVChannelInfo(1.0f);
	Mesh->GetStaticMaterials().Add(Slot);
	if (bCollision)
	{
		Mesh->bAllowCPUAccess = true;
	}
	else
	{
		Mesh->MarkAsNotHavingNavigationData();
	}
	static const bool bCheck = FParse::Param(FCommandLine::Get(), TEXT("EICheckRenderFill"));
	if (bCheck && CheckInput)
	{
		++FillChecks().Checked;
		if (!MatchesDescriptionBuild(Mesh, Fill, *CheckInput, bCollision))
		{
			++FillChecks().Mismatches;
			UE_LOG(LogTemp, Warning, TEXT("EI render fill differs from the description build (%d vertices)"), int32(CheckInput->Positions->size()));
		}
	}
	// UStaticMesh::BuildFromMeshDescriptions' fast build after its LODs are made.
	Mesh->NeverStream = true;
	Mesh->bDoFastBuild = true;
	const int32 Lods = Fill.Render->LODResources.Num();
	Mesh->SetRenderData(MoveTemp(Fill.Render));
	FStaticMeshRenderData* Render = Mesh->GetRenderData();
	bool bRayTraced = Mesh->bSupportRayTracing;
#if !WITH_EDITOR
	bRayTraced = bRayTraced && IsRayTracingAllowed();
#endif
	if (bRayTraced && FApp::CanEverRender())
	{
		Render->InitializeRayTracingRepresentationFromRenderingLODs();
	}
	// Cooked headless worlds still need CPU triangles for collision and navigation.
	if (FApp::CanEverRender()) Mesh->InitResources();
	Render->Bounds = Fill.Bounds;
	Mesh->CalculateExtendedBounds();
	for (int32 L = 0; L < Lods; ++L)
	{
		Render->ScreenSize[L].Default = FMath::Pow(0.75f, float(L));
	}
	Mesh->CreateBodySetup();
	Mesh->GetBodySetup()->InvalidatePhysicsData();
#if WITH_EDITOR
	for (int32 L = 0; L < Lods; ++L)
	{
		const FStaticMeshLODResources& LOD = Render->LODResources[L];
		for (int32 S = 0; S < LOD.Sections.Num(); ++S)
		{
			FMeshSectionInfo Info;
			Info.MaterialIndex = LOD.Sections[S].MaterialIndex;
			Info.bEnableCollision = LOD.Sections[S].bEnableCollision;
			Info.bCastShadow = LOD.Sections[S].bCastShadow;
			Mesh->GetSectionInfoMap().Set(L, S, Info);
		}
	}
#endif
	if (Lods > 1 && Fill.FarErrorM > 0.0f)
	{
		const float Height = GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport
			? float(GEngine->GameViewport->Viewport->GetSizeXY().Y) : 1080.0f;
		Render->ScreenSize[1].Default = LodScreenSize(float(Render->Bounds.SphereRadius), Fill.FarErrorM * 100.0f, FMath::Max(Height, 1.0f));
	}
	MeshBuildTimes().BuildMs += (FPlatformTime::Seconds() - BuildStart) * 1000.0;
	++MeshBuildTimes().Meshes;
	if (bCollision)
	{
		SetUpCollision(Mesh, true);
	}
	return Mesh;
}

TFunction<FVector2f(int32, const ei::Vec2&)> AtlasRemap(const ei::MeshArrays& A, int32 AtlasCount)
{
	return [&A, AtlasCount](int32 V, const ei::Vec2& UV)
	{
		return FVector2f(UV.x, (float(FMath::Min<int32>(A.atlas[V], AtlasCount - 1)) + UV.y) / float(AtlasCount));
	};
}

FFillChecks& FillChecks()
{
	static FFillChecks Checks;
	return Checks;
}

FMeshBuildTimes& MeshBuildTimes()
{
	static FMeshBuildTimes Times;
	return Times;
}

namespace
{
int32 GPhysicsCookBatches = 0;
int32 GPhysicsCooksPending = 0;
int32 GPhysicsCookSkipped = 0;  // batches -EISyncPhysicsCook left synchronous
}

bool HasCookedTriangles(const UStaticMesh* Mesh)
{
	const UBodySetup* Body = Mesh ? Mesh->GetBodySetup() : nullptr;
	return Body && Body->bCreatedPhysicsMeshes && Body->TriMeshGeometries.Num() > 0;
}

void BeginPhysicsCooks()
{
	check(IsInGameThread());
	// -EISyncPhysicsCook: each body cooks on the game thread as it is built (the comparison).
	static const bool bSync = FParse::Param(FCommandLine::Get(), TEXT("EISyncPhysicsCook"));
	// A load inside a game thread task (the Arena's courtyards build from its Tick) cannot wait on the game thread's
	// queue: FinishPhysicsCooks' ProcessThreadUntilIdle would enter it again and fail its RecursionGuard check.
	const bool bInTask = FTaskGraphInterface::Get().IsThreadProcessingTasks(ENamedThreads::GameThread);
	GPhysicsCookBatches += bSync || bInTask ? 0 : 1;
	GPhysicsCookSkipped += bSync || bInTask ? 1 : 0;
}

void FinishPhysicsCooks()
{
	check(IsInGameThread());
	if (GPhysicsCookSkipped > 0)
	{
		--GPhysicsCookSkipped;
		return;
	}
	check(GPhysicsCookBatches > 0);
	if (--GPhysicsCookBatches > 0)
	{
		return;
	}
	// Each cook's finish runs as a game thread task (UBodySetup::FinishCreatePhysicsMeshesAsync).
	while (GPhysicsCooksPending > 0)
	{
		FTaskGraphInterface::Get().ProcessThreadUntilIdle(ENamedThreads::GameThread);
		if (GPhysicsCooksPending > 0)
		{
			FPlatformProcess::SleepNoStats(0.0002f);
		}
	}
}

UStaticMesh* BuildMesh(UObject* Outer, const FMeshInput& In, UMaterialInterface* Material, bool bCollision)
{
	// The render data straight from the input (DescriptionMeshes: through the description, as off the game thread).
	if (!DescriptionMeshes() && IsInGameThread())
	{
		FRenderFill Fill;
		const double FillStart = FPlatformTime::Seconds();
		const bool bFilled = FillRenderData(Fill, In, bCollision);
		MeshBuildTimes().DescriptionMs += (FPlatformTime::Seconds() - FillStart) * 1000.0;
		return bFilled ? BuildMeshFromRenderData(Outer, MoveTemp(Fill), Material, bCollision, &In) : nullptr;
	}
	FMeshDescription Desc;
	const double DescriptionStart = FPlatformTime::Seconds();
	const bool bFilled = FillDescription(Desc, In);
	if (IsInGameThread()) MeshBuildTimes().DescriptionMs += (FPlatformTime::Seconds() - DescriptionStart) * 1000.0;
	if (!bFilled)
	{
		return nullptr;
	}
	if (!In.FarIndices || In.FarErrorM <= 0.0f || In.FarIndices->size() >= In.Indices->size())
	{
		return BuildMeshFromDescription(Outer, Desc, Material, bCollision, In.bPrecise);
	}
	FMeshInput Far = In;
	Far.Indices = In.FarIndices;
	FMeshDescription FarDesc;
	if (!FillDescription(FarDesc, Far))
	{
		return BuildMeshFromDescription(Outer, Desc, Material, bCollision);
	}
	UStaticMesh* Mesh = BuildMeshFromDescriptions(Outer, {&Desc, &FarDesc}, Material, bCollision);
	if (Mesh && Mesh->GetRenderData() && Mesh->GetRenderData()->LODResources.Num() > 1)
	{
		const float Height = GEngine && GEngine->GameViewport && GEngine->GameViewport->Viewport
			? float(GEngine->GameViewport->Viewport->GetSizeXY().Y) : 1080.0f;
		Mesh->GetRenderData()->ScreenSize[1].Default = LodScreenSize(float(Mesh->GetRenderData()->Bounds.SphereRadius), In.FarErrorM * 100.0f, FMath::Max(Height, 1.0f));
	}
	return Mesh;
}

UStaticMesh* BuildMeshFromDescription(UObject* Outer, const FMeshDescription& Desc, UMaterialInterface* Material, bool bCollision, bool bPrecise)
{
	return BuildMeshFromDescriptions(Outer, {&Desc}, Material, bCollision, bPrecise);
}

UStaticMesh* BuildMeshFromDescriptions(UObject* Outer, const TArray<const FMeshDescription*>& Descs, UMaterialInterface* Material, bool bCollision, bool bPrecise)
{
	UStaticMesh* Mesh = NewObject<UStaticMesh>(Outer, NAME_None, RF_Transient);
	FStaticMaterial Slot(Material, FName(TEXT("EI")));
	// The fast build does not compute UV densities; texture streaming asserts
	// on uninitialised channel data.
	Slot.UVChannelData = FMeshUVChannelInfo(1.0f);
	Mesh->GetStaticMaterials().Add(Slot);
	UStaticMesh::FBuildMeshDescriptionsParams Params;
	Params.bFastBuild = true;
	Params.bBuildSimpleCollision = false;
	Params.bCommitMeshDescription = false;
	Params.bMarkPackageDirty = false;
	Params.bAllowCpuAccess = bCollision;
	if (bPrecise)
	{
		UStaticMesh::FBuildMeshDescriptionsLODParams Precise;
		Precise.bUseHighPrecisionTangentBasis = true;
		Precise.bUseFullPrecisionUVs = true;
		Params.PerLODOverrides.Init(Precise, Descs.Num());
	}
	if (bCollision)
	{
		Mesh->bAllowCPUAccess = true;
	}
	else
	{
		// Grass and figure meshes have no CPU collision triangles. The nav
		// system otherwise attempts to cook them when their components register.
		Mesh->MarkAsNotHavingNavigationData();
	}
	const double BuildStart = FPlatformTime::Seconds();
	const bool bBuilt = Mesh->BuildFromMeshDescriptions(Descs, Params);
	const bool bTimed = IsInGameThread();
	if (bTimed)
	{
		MeshBuildTimes().BuildMs += (FPlatformTime::Seconds() - BuildStart) * 1000.0;
		++MeshBuildTimes().Meshes;
	}
	if (!bBuilt)
	{
		return nullptr;
	}
	if (bCollision)
	{
		SetUpCollision(Mesh, bTimed);
	}
	return Mesh;
}

namespace
{
void SetUpCollision(UStaticMesh* Mesh, bool bTimed)
{
	const double PhysicsStart = FPlatformTime::Seconds();
	Mesh->CreateBodySetup();
	UBodySetup* Body = Mesh->GetBodySetup();
	Body->CollisionTraceFlag = CTF_UseComplexAsSimple;
	Body->bMeshCollideAll = true;
	Body->InvalidatePhysicsData();
	if (GPhysicsCookBatches > 0 && IsInGameThread())
	{
		++GPhysicsCooksPending;
		Body->CreatePhysicsMeshesAsync(FOnAsyncPhysicsCookFinished::CreateLambda([](bool bSuccess)
		{
			--GPhysicsCooksPending;
			MeshBuildTimes().CookFailures += bSuccess ? 0 : 1;
		}));
	}
	else
	{
		Body->CreatePhysicsMeshes();
	}
	if (bTimed)
	{
		MeshBuildTimes().PhysicsMs += (FPlatformTime::Seconds() - PhysicsStart) * 1000.0;
		++MeshBuildTimes().Collision;
	}
}
}  // namespace

// Only source-pixel layout consumers need this mapping. Normalized UVs and
// explicit brush dimensions already use the authored layout.
static TMap<TWeakObjectPtr<UTexture2D>, FIntPoint> AuthoredSizes;

FIntPoint AuthoredTextureSize(UTexture2D* Texture)
{
	if (const FIntPoint* Size = AuthoredSizes.Find(Texture)) return *Size;
	return FIntPoint(Texture->GetSizeX(), Texture->GetSizeY());
}

UTexture2D* MakeTexture(const ei::Image& Source, bool bSRGB, bool bClamp, bool bAnisotropic, bool bPrepareArt)
{
	if (!Source.valid())
	{
		return nullptr;
	}
	ei::Image Prepared;
	if (bPrepareArt && bSRGB && EIArtUpscale::Enabled())
	{
		Prepared = EIArtUpscale::Resolve(Source, !bClamp, EIArtUpscale::TextureLimit());
		if (Prepared.valid() && Source.mips.size() > 1) ei::surface::authoredMips2x(Prepared, Source);
	}
	const ei::Image& Image = Prepared.valid() ? Prepared : Source;
	UTexture2D* Texture = UTexture2D::CreateTransient(Image.width, Image.height, PF_R8G8B8A8);
	if (!Texture)
	{
		return nullptr;
	}
	FTexturePlatformData* Platform = Texture->GetPlatformData();
	int32 W = Image.width, H = Image.height;
	for (size_t Level = 0; Level < Image.mips.size(); ++Level)
	{
		FTexture2DMipMap* Mip = nullptr;
		if (Level == 0)
		{
			Mip = &Platform->Mips[0];
		}
		else
		{
			Mip = new FTexture2DMipMap(W, H);
			Platform->Mips.Add(Mip);
		}
		const std::vector<uint8_t>& Pixels = Image.mips[Level];
		Mip->BulkData.Lock(LOCK_READ_WRITE);
		void* Data = Mip->BulkData.Realloc(int64(Pixels.size()));
		FMemory::Memcpy(Data, Pixels.data(), Pixels.size());
		Mip->BulkData.Unlock();
		W = FMath::Max(1, W >> 1);
		H = FMath::Max(1, H >> 1);
	}
	Texture->SRGB = bSRGB;
	Texture->AddressX = Texture->AddressY = bClamp ? TA_Clamp : TA_Wrap;
	Texture->Filter = bAnisotropic ? TF_Default : TF_Trilinear;
	Texture->NeverStream = true;
	Texture->LODGroup = TEXTUREGROUP_World;
	Texture->UpdateResource();
	if (Prepared.valid())
	{
		if (AuthoredSizes.Num() % 128 == 0)
		{
			for (auto It = AuthoredSizes.CreateIterator(); It; ++It)
			{
				if (!It.Key().IsValid()) It.RemoveCurrent();
			}
		}
		AuthoredSizes.Add(Texture, FIntPoint(Source.width, Source.height));
	}
	EIUiState::RegisterTexture(Texture, Source);
	return Texture;
}

int FitAtlasesToSource(std::vector<ei::Image>& Atlases, int TextureSize)
{
	std::vector<std::array<int, 2>> Sizes;
	for (const ei::Image& A : Atlases)
	{
		Sizes.push_back({A.valid() ? A.width : 0, A.valid() ? A.height : 0});
	}
	const int Source = ei::surface::atlasSourceSize(TextureSize, Sizes);
	for (ei::Image& A : Atlases)
	{
		if (!A.valid() || A.width == Source || A.width != A.height || A.width < TextureSize || TextureSize <= 0 || A.width % TextureSize != 0)
		{
			continue;
		}
		// Bilinear, edges clamped: only the smaller layers of a partial pack come here.
		// Filter the visible square right up to its edge, including the first and last half texel.
		ei::surface::extendTileEdges(A);
		const std::vector<uint8_t>& From = A.rgba();
		const int W = A.width;
		std::vector<uint8_t> To(size_t(Source) * Source * 4);
		const float Step = float(W) / float(Source);
		for (int Y = 0; Y < Source; ++Y)
		{
			const float FY = FMath::Clamp((Y + 0.5f) * Step - 0.5f, 0.0f, float(W - 1));
			const int Y0 = int(FY), Y1 = FMath::Min(Y0 + 1, W - 1);
			const float TY = FY - Y0;
			for (int X = 0; X < Source; ++X)
			{
				const float FX = FMath::Clamp((X + 0.5f) * Step - 0.5f, 0.0f, float(W - 1));
				const int X0 = int(FX), X1 = FMath::Min(X0 + 1, W - 1);
				const float TX = FX - X0;
				for (int C = 0; C < 4; ++C)
				{
					const float Top = FMath::Lerp(float(From[(size_t(Y0) * W + X0) * 4 + C]), float(From[(size_t(Y0) * W + X1) * 4 + C]), TX);
					const float Bottom = FMath::Lerp(float(From[(size_t(Y1) * W + X0) * 4 + C]), float(From[(size_t(Y1) * W + X1) * 4 + C]), TX);
					To[(size_t(Y) * Source + X) * 4 + C] = uint8_t(FMath::Clamp(FMath::RoundToInt(FMath::Lerp(Top, Bottom, TY)), 0, 255));
				}
			}
		}
		ei::Image Fitted;
		Fitted.width = Fitted.height = Source;
		Fitted.mips.push_back(MoveTemp(To));
		A = MoveTemp(Fitted);
	}
	return Source;
}

ei::Image PackAtlasesVertically(const std::vector<ei::Image>& Atlases, int Size)
{
	ei::Image Out;
	Out.width = Size;
	Out.height = Size * int(Atlases.size());
	std::vector<uint8_t> Pixels(size_t(Out.width) * Out.height * 4, 255);
	for (size_t I = 0; I < Atlases.size(); ++I)
	{
		const ei::Image& A = Atlases[I];
		uint8_t* Dst = Pixels.data() + I * size_t(Size) * Size * 4;
		if (A.valid() && A.width == Size && A.height == Size)
		{
			FMemory::Memcpy(Dst, A.rgba().data(), size_t(Size) * Size * 4);
		}
		else
		{
			for (size_t P = 0; P < size_t(Size) * Size; ++P)
			{
				Dst[P * 4 + 0] = 255; Dst[P * 4 + 1] = 0; Dst[P * 4 + 2] = 255;  // missing atlas: magenta
			}
		}
	}
	Out.mips.push_back(std::move(Pixels));
	return Out;
}

}

#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_codec.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIObjectReliefTest, "CursedLands.Art.ObjectRelief",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIObjectReliefTest::RunTest(const FString&)
{
	using namespace EIUnreal;
	const std::vector<ei::Vec3> Positions = {{0,0,0}, {1,0,0}, {0,1,0}}, Normals(3, {0,0,1});
	const std::vector<uint32_t> Indices = {0,2,1};
	std::vector<ei::Vec2> UV = {{0,0}, {1,0}, {0,1}};
	FMeshInput In;
	In.Positions = &Positions;
	In.Normals = &Normals;
	In.Indices = &Indices;
	In.UV = &UV;
	TestTrue(TEXT("No new per-vertex allocation on a plain mesh"), FigureFrames(In).IsEmpty());
	In.bUVTangents = true;
	for (float Side : {1.f, -1.f, 0.f})
	{
		UV[1].x = Side;
		FMeshDescription Desc;
		TArray<FStaticMeshBuildVertex> Vertices;
		bool bColors;
		int32 NumUVs;
		if (!TestTrue(TEXT("Both runtime paths can build the triangle"), FillDescription(Desc, In)
			&& FillBuildVertices(Vertices, bColors, NumUVs, In))) return false;
		const FVertexInstanceID First(0);
		FStaticMeshAttributes Attributes(Desc);
		const FVector3f T = Attributes.GetVertexInstanceTangents()[First];
		const float Sign = Attributes.GetVertexInstanceBinormalSigns()[First];
		TestTrue(TEXT("The two builds agree on U and V including handedness"), Vertices[0].TangentX.Equals(T)
			&& Vertices[0].TangentY.Equals(FVector3f::CrossProduct(FVector3f::UpVector, T) * Sign));
		if (Side == 0.f)
			TestTrue(TEXT("A collapsed UV still gets an orthogonal frame"), T.IsNormalized() && T.Z == 0.f);
		else
			TestTrue(TEXT("Reflecting EI Y and mirroring U each reverse the sign"),
				T.Equals(FVector3f(Side,0,0)) && Sign == -Side && Vertices[0].TangentY.Equals(FVector3f(0,-1,0)));
	}
#if !PLATFORM_ANDROID
	// The zero-alpha texels carry normals too. Check decoded channels against
	// the authored pixels, including in an installed pak without editor assets.
	struct FCheck { const TCHAR* Name; const char* Hash; };
	const FCheck Checks[] = {
		{TEXT("stone03"), "159671eea97cea56c764f226299066f48a9eb5a7a7e92042760824cabec7f0e9"},
		{TEXT("columnruins01"), "509f8b2914837dbf9deedd8227a665828d1575b30567e8ec66d503a14314858c"},
		{TEXT("bridge00"), "bb3d0a3ebc00f6392012ef81e1ef2ff6d355a8a3fd92dd2eb1363a6e68656ac5"}};
	for (const auto& Check : Checks)
	{
		const ei::Image Map = LoadObjectDetail(Utf8(Check.Name));
		TestTrue(Check.Name, Map.valid() && Map.mips.size() == 10
			&& ei::codec::sha256Hex(Map.rgba().data(), Map.rgba().size()) == Check.Hash);
	}
#endif
	return true;
}
#endif
