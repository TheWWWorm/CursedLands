// Included after EIMapActor.cpp's private map data. CameraFade (ui/camera_fade.gd,
// option cam_see_through): map objects between the modern camera and a hero
// dissolve into a screen door. Scenery is merged into chunks, so each object's
// number is baked in its vertices' colour (ei::camerafade::objectColor) and its
// fade read from a small texture by the fade materials. A chunk wears them only
// while one of its objects fades, as the remake's material_override: opaque
// drawing and the whole figure's shadow stay as they were otherwise.
#include "EIFormats_camera.h"
#include "EIFormats_camerafade.h"
#include "PSOPrecache.h"
#include "LocalVertexFactory.h"

namespace
{
const TCHAR* SeeThroughParent(const UMaterialInterface* Base)
{
	const FString Name = Base ? Base->GetName() : FString();
	if (Name == TEXT("M_EIFigure")) return TEXT("/Game/EI/M_EIFigureFade.M_EIFigureFade");
	if (Name == TEXT("M_EIFigureMasked")) return TEXT("/Game/EI/M_EIFigureMaskedFade.M_EIFigureMaskedFade");
	if (Name == TEXT("M_EIFigureFoliage")) return TEXT("/Game/EI/M_EIFigureFoliageFade.M_EIFigureFoliageFade");
	if (Name == TEXT("M_EIFigureFoliageStill")) return TEXT("/Game/EI/M_EIFigureFoliageStillFade.M_EIFigureFoliageStillFade");
	return nullptr;
}
}

UMaterialInstanceDynamic* AEIMapActor::SeeThroughMaterial(UMaterialInstanceDynamic* Plain)
{
	if (!Plain)
	{
		return nullptr;
	}
	if (TObjectPtr<UMaterialInstanceDynamic>* Found = SeeThroughMaterials.Find(Plain))
	{
		return *Found;
	}
	UMaterialInstanceDynamic* Made = nullptr;
	if (const TCHAR* Path = SeeThroughParent(Plain->Parent))
	{
		if (UMaterialInterface* Parent = LoadObject<UMaterialInterface>(nullptr, Path))
		{
			Made = UMaterialInstanceDynamic::Create(Parent, this);
			Made->CopyParameterOverrides(Plain);
			Made->SetTextureParameterValue(TEXT("ObjectFade"), SeeThroughTexture);
			SeeThroughPlain.Add(Made, Plain);
		}
	}
	SeeThroughMaterials.Add(Plain, Made);
	return Made;
}

void AEIMapActor::SeeThroughBuild()
{
	if (!Data || !Data->Terrain)
	{
		return;
	}
	SeeThroughObjects.Reset();
	const auto& Scene = Data->Scenery;
	for (const auto& [Nid, Object] : Scene.Objects)
	{
		if (Object.bRemoved || Object.bCacheOnly || Object.FadeId < 0 || Object.Kind == "UNIT")
		{
			continue;
		}
		const ei::Vec3 Origin = SceneryOrigin(*Data->Terrain, Object.Current);
		ei::camerafade::Box Box{{FLT_MAX, FLT_MAX, FLT_MAX}, {-FLT_MAX, -FLT_MAX, -FLT_MAX}};
		bool bAny = false;
		for (int32 Index : Object.Parts)
		{
			const FEISceneryPart& Info = Scene.Parts[size_t(Index)];
			if (Info.bCacheOnly || !Info.Bounds.valid)
			{
				continue;
			}
			const ei::PlacedPart Part = ei::scenery::placedAt(Info.Part, Origin);
			for (int32 Corner = 0; Corner < 8; ++Corner)
			{
				const ei::Vec3 Local{Corner & 1 ? Info.Bounds.high.x : Info.Bounds.low.x, Corner & 2 ? Info.Bounds.high.y : Info.Bounds.low.y, Corner & 4 ? Info.Bounds.high.z : Info.Bounds.low.z};
				const ei::Vec3 R = ei::rotate(Part.rotation, Local);
				const ei::Vec3 P{R.x + Part.position.x, R.y + Part.position.y, R.z + Part.position.z};
				Box.low = {FMath::Min(Box.low.x, P.x), FMath::Min(Box.low.y, P.y), FMath::Min(Box.low.z, P.z)};
				Box.high = {FMath::Max(Box.high.x, P.x), FMath::Max(Box.high.y, P.y), FMath::Max(Box.high.z, P.z)};
				bAny = true;
			}
		}
		if (bAny && ei::camerafade::tallEnough(Box))
		{
			SeeThroughObjects.Add({Nid, Object.FadeId, ei::camerafade::shrunk(Box)});
		}
	}
	// The zone's levers draw themselves: their own boxes, over every state of the figure.
	int32 LeverObjects = 0;
	for (const TPair<int64, TObjectPtr<AEILever>>& Pair : Levers)
	{
		ei::camerafade::Box Box;
		if (Pair.Value && Pair.Value->FadeId >= 0 && Pair.Value->FadeBox(Box) && ei::camerafade::tallEnough(Box))
		{
			SeeThroughObjects.Add({SeeThroughLeverKey(Pair.Key), Pair.Value->FadeId, ei::camerafade::shrunk(Box)});
			++LeverObjects;
		}
	}
	// CL-408: a chunk swapped to its fade material has no drawing until that material's pipelines exist (UE's
	// r.PSOPrecache.ProxyCreationWhenPSOReady), and nothing precached the fade parents, so on a fresh start every tree
	// of the first faded chunk vanished for a few frames. Make each chunk's fade material now and precache its
	// pipelines for that chunk's mesh, as the plain one was when the chunk registered.
	TSet<const UMaterialInterface*> Precached;
	for (const FSeeThroughObject& O : SeeThroughObjects)
	{
		const auto It = O.Nid >= 0 ? Scene.Objects.find(O.Nid) : Scene.Objects.end();
		if (It == Scene.Objects.end())
		{
			continue;
		}
		for (int32 ChunkIndex : It->second.Chunks)
		{
			const FEISceneryChunk& Chunk = Scene.Chunks[size_t(ChunkIndex)];
			UStaticMeshComponent* Component = Chunk.Component.Get();
			UMaterialInstanceDynamic* Fade = Component ? SeeThroughMaterial(Chunk.Material) : nullptr;
			if (!Fade)
			{
				continue;
			}
			// One request per fade parent: the chunks are plain static meshes (the local vertex factory).
			if (Precached.Contains(Fade->Parent))
			{
				continue;
			}
			Precached.Add(Fade->Parent);
			FPSOPrecacheParams Params;
			Component->SetupPrecachePSOParams(Params);
			static_cast<UMaterialInterface*>(Fade)->PrecachePSOs(&FLocalVertexFactory::StaticType, Params);
		}
	}
	Stats.Add(TEXT("see_through_pso_materials"), double(Precached.Num()));
	bSeeThroughBuilt = true;
	Stats.Add(TEXT("see_through_objects"), double(SeeThroughObjects.Num()));
	Stats.Add(TEXT("see_through_levers"), double(LeverObjects));
}

bool AEIMapActor::SeeThroughHides(int64 Nid, const ei::Vec3& Eye, const ei::Vec3& Target)
{
	if (Nid < 0)
	{
		const AEILever* Lever = SeeThroughLever(Nid);
		return Lever && Lever->FadeHides(Eye, Target);
	}
	auto& Scene = Data->Scenery;
	const auto Found = Scene.Objects.find(Nid);
	if (Found == Scene.Objects.end())
	{
		return false;
	}
	const ei::Vec3 Origin = SceneryOrigin(*Data->Terrain, Found->second.Current);
	for (int32 Index : Found->second.Parts)
	{
		const FEISceneryPart& Info = Scene.Parts[size_t(Index)];
		if (Info.bCacheOnly)
		{
			continue;
		}
		const ei::PlacedPart Part = ei::scenery::placedAt(Info.Part, Origin);
		const ei::FigMesh& Mesh = SceneryPartMesh(Scene, Info);
		const auto At = [&](uint32 I)
		{
			const ei::Vec3 V = ei::rotate(Part.rotation, Mesh.positions[I]);
			return ei::Vec3{V.x + Part.position.x, V.y + Part.position.y, V.z + Part.position.z};
		};
		for (size_t I = 0; I + 2 < Mesh.indices.size(); I += 3)
		{
			if (ei::camerafade::segmentHitsTriangle(Eye, Target, At(Mesh.indices[I]), At(Mesh.indices[I + 1]), At(Mesh.indices[I + 2])))
			{
				return true;
			}
		}
	}
	return false;
}

void AEIMapActor::SeeThroughApply(int64 Nid, float Alpha)
{
	// _set_alpha: the object's chunks wear the fade material while any of their
	// objects fades (a count per chunk), its moved parts likewise.
	if (Nid < 0)
	{
		// A lever is its own figure: it alone changes material.
		AEILever* Lever = SeeThroughLever(Nid);
		if (!Lever)
		{
			return;
		}
		if (SeeThroughTexels.IsValidIndex(Lever->FadeId))
		{
			SeeThroughTexels[Lever->FadeId] = ei::camerafade::texel(Alpha);
			bSeeThroughTexelsDirty = true;
		}
		const bool bLeverOn = Alpha > 0.0f;
		if (SeeThroughOn.Contains(Nid) != bLeverOn)
		{
			bLeverOn ? (void)SeeThroughOn.Add(Nid) : (void)SeeThroughOn.Remove(Nid);
			UMaterialInstanceDynamic* LeverPlain = Cast<UMaterialInstanceDynamic>(Lever->PlainMaterial());
			if (UMaterialInstanceDynamic* LeverFade = SeeThroughMaterial(LeverPlain))
			{
				Lever->WearMaterial(bLeverOn ? LeverFade : LeverPlain);
				Stats.Add(TEXT("see_through_lever_swaps"), Stats.FindRef(TEXT("see_through_lever_swaps")) + 1);
				Stats.Add(TEXT("see_through_lever_alpha"), double(Alpha));
			}
		}
		else if (bLeverOn)
		{
			Stats.Add(TEXT("see_through_lever_alpha"), double(Alpha));
		}
		return;
	}
	auto& Scene = Data->Scenery;
	const auto Found = Scene.Objects.find(Nid);
	if (Found == Scene.Objects.end())
	{
		return;
	}
	const FEISceneryObject& Object = Found->second;
	if (SeeThroughTexels.IsValidIndex(Object.FadeId))
	{
		SeeThroughTexels[Object.FadeId] = ei::camerafade::texel(Alpha);
		bSeeThroughTexelsDirty = true;
	}
	const bool bWasOn = SeeThroughOn.Contains(Nid);
	const bool bOn = Alpha > 0.0f;
	if (bWasOn == bOn)
	{
		return;
	}
	bOn ? (void)SeeThroughOn.Add(Nid) : (void)SeeThroughOn.Remove(Nid);
	const auto Swap = [&](UStaticMeshComponent* Component, UMaterialInstanceDynamic* Plain)
	{
		if (!Component || !Plain)
		{
			return;
		}
		UMaterialInstanceDynamic* Fade = SeeThroughMaterial(Plain);
		if (Fade)
		{
			Component->SetMaterial(0, bOn ? Fade : Plain);
		}
	};
	if (Object.bPromoted)
	{
		// A moved object's parts are its own: every dynamic part with its part's material.
		for (const FEISceneryDynamic& Binding : Object.Dynamic)
		{
			UStaticMeshComponent* Component = Binding.Component.Get();
			UMaterialInstanceDynamic* Plain = Component ? Cast<UMaterialInstanceDynamic>(Component->GetMaterial(0)) : nullptr;
			if (TObjectPtr<UMaterialInstanceDynamic>* Back = SeeThroughPlain.Find(Plain))
			{
				Plain = *Back;
			}
			Swap(Component, Plain);
		}
		return;
	}
	for (int32 ChunkIndex : Object.Chunks)
	{
		FEISceneryChunk& Chunk = Scene.Chunks[size_t(ChunkIndex)];
		int32& Count = SeeThroughChunks.FindOrAdd(ChunkIndex);
		Count += bOn ? 1 : -1;
		if ((bOn && Count == 1) || (!bOn && Count == 0))
		{
			Swap(Chunk.Component.Get(), Chunk.Material);
			Stats.Add(TEXT("see_through_chunk_swaps"), Stats.FindRef(TEXT("see_through_chunk_swaps")) + 1);
		}
	}
}

void AEIMapActor::SeeThroughClear()
{
	// CameraFade.clear: every fade at once.
	TArray<int64> Nids;
	SeeThroughCurrent.GetKeys(Nids);
	for (int64 Nid : Nids)
	{
		SeeThroughApply(Nid, 0.0f);
	}
	SeeThroughCurrent.Reset();
	SeeThroughWant.Reset();
	SeeThroughUpload();
	Stats.Add(TEXT("see_through_fading"), 0.0);
}

void AEIMapActor::SeeThroughUpload()
{
	if (!bSeeThroughTexelsDirty || !SeeThroughTexture || GUsingNullRHI)
	{
		bSeeThroughTexelsDirty = false;
		return;
	}
	bSeeThroughTexelsDirty = false;
	const int32 Rows = SeeThroughTexture->GetSizeY();
	uint8* Copy = static_cast<uint8*>(FMemory::Malloc(256 * Rows));
	FMemory::Memcpy(Copy, SeeThroughTexels.GetData(), 256 * Rows);
	FUpdateTextureRegion2D* Region = new FUpdateTextureRegion2D(0, 0, 0, 0, 256, Rows);
	SeeThroughTexture->UpdateTextureRegions(0, 1, Region, 256, 1, Copy, [](uint8* Bytes, const FUpdateTextureRegion2D* Regions)
		{
			FMemory::Free(Bytes);
			delete Regions;
		});
}

void AEIMapActor::CameraObstacles(float X, float Y, float Range, TArray<FVector4f>& Out)
{
	if (!bSeeThroughBuilt) SeeThroughBuild();
	for (const FSeeThroughObject& O : SeeThroughObjects)
	{
		const float HX = (O.Box.high.x - O.Box.low.x) * 0.5f, HY = (O.Box.high.y - O.Box.low.y) * 0.5f, HZ = (O.Box.high.z - O.Box.low.z) * 0.5f;
		if (HX > ei::camera::EyeObjectExtentLimit || HY > ei::camera::EyeObjectExtentLimit || HZ > ei::camera::EyeObjectExtentLimit) continue;
		const float CX = (O.Box.high.x + O.Box.low.x) * 0.5f, CY = (O.Box.high.y + O.Box.low.y) * 0.5f, Radius = FMath::Sqrt(HX * HX + HY * HY);
		if (FMath::Sqrt(FMath::Square(CX - X) + FMath::Square(CY - Y)) - Radius > Range) continue;
		Out.Emplace(CX, CY, Radius, O.Box.high.z);
	}
}

void AEIMapActor::SeeThroughUpdate(const FVector& EyeCm, const TArray<FVector>& FeetCm, float Dt)
{
	if (!Data || !Data->Terrain)
	{
		return;
	}
	if (!SeeThroughTexture && SeeThroughNextId > 0)
	{
		const int32 Rows = FMath::Max(1, SeeThroughNextId / 256 + 1);
		SeeThroughTexture = UTexture2D::CreateTransient(256, Rows, PF_G8);
		if (SeeThroughTexture)
		{
			SeeThroughTexture->SRGB = false;
			SeeThroughTexture->Filter = TF_Nearest;
			SeeThroughTexture->AddressX = SeeThroughTexture->AddressY = TA_Clamp;
			SeeThroughTexture->UpdateResource();
			Textures.Add(SeeThroughTexture);
		}
		SeeThroughTexels.SetNumZeroed(256 * Rows);
		bSeeThroughTexelsDirty = true;
	}
	if (!bSeeThroughBuilt)
	{
		SeeThroughBuild();
	}
	// CL-408: frames in which a chunk wearing its fade material draws nothing (no scene proxy yet).
	for (const TPair<int32, int32>& Swapped : SeeThroughChunks)
	{
		const UStaticMeshComponent* Component = Swapped.Value > 0 && Data->Scenery.Chunks.size() > size_t(Swapped.Key)
			? Data->Scenery.Chunks[size_t(Swapped.Key)].Component.Get() : nullptr;
		if (Component && Component->IsVisible() && Component->IsRegistered() && !Component->SceneProxy)
		{
			Stats.Add(TEXT("see_through_unproxied_frames"), Stats.FindRef(TEXT("see_through_unproxied_frames")) + 1);
			break;
		}
	}
	SeeThroughScan -= Dt;
	if (SeeThroughScan <= 0.0f)
	{
		SeeThroughScan = ei::camerafade::ScanTime;
		SeeThroughWant.Reset();
		const ei::Vec3 Eye{float(EyeCm.X) / 100.0f, -float(EyeCm.Y) / 100.0f, float(EyeCm.Z) / 100.0f};
		TArray<ei::Vec3, TInlineAllocator<16>> Targets, Feet;
		float Reach = 0.0f;
		for (const FVector& Foot : FeetCm)
		{
			const ei::Vec3 F{float(Foot.X) / 100.0f, -float(Foot.Y) / 100.0f, float(Foot.Z) / 100.0f};
			Feet.Add(F);
			Targets.Add({F.x, F.y, F.z + ei::camerafade::Chest});
			Reach = FMath::Max(Reach, ei::camerafade::distance(Eye, Targets.Last()));
		}
		for (const FSeeThroughObject& O : SeeThroughObjects)
		{
			const ei::Vec3 Size{O.Box.high.x - O.Box.low.x, O.Box.high.y - O.Box.low.y, O.Box.high.z - O.Box.low.z};
			if (ei::camerafade::distance(Eye, ei::camerafade::centre(O.Box)) > Reach + FMath::Sqrt(Size.x * Size.x + Size.y * Size.y + Size.z * Size.z) * 0.5f)
			{
				continue;
			}
			for (int32 T = 0; T < Targets.Num(); ++T)
			{
				if (ei::camerafade::contains(O.Box, Targets[T]) || ei::camerafade::contains(O.Box, Feet[T]))
				{
					continue;  // a bridge or rock face the hero stands on stays
				}
				if (ei::camerafade::segmentHitsBox(O.Box, Eye, Targets[T]) && SeeThroughHides(O.Nid, Eye, Targets[T]))
				{
					SeeThroughWant.Add(O.Nid, ei::camerafade::Alpha);
					break;
				}
			}
		}
	}
	for (const TPair<int64, float>& Pair : SeeThroughWant)
	{
		SeeThroughCurrent.FindOrAdd(Pair.Key);
	}
	float MaxAlpha = 0.0f;
	for (auto It = SeeThroughCurrent.CreateIterator(); It; ++It)
	{
		const float* Want = SeeThroughWant.Find(It.Key());
		const float Goal = Want ? *Want : 0.0f;
		const float Now = ei::camerafade::step(It.Value(), Goal, Dt);
		It.Value() = Now;
		MaxAlpha = FMath::Max(MaxAlpha, Now);
		SeeThroughApply(It.Key(), Now);
		if (Now <= 0.0f && Goal <= 0.0f)
		{
			It.RemoveCurrent();
		}
	}
	SeeThroughUpload();
	Stats.Add(TEXT("see_through_fading"), double(SeeThroughCurrent.Num()));
	Stats.Add(TEXT("see_through_alpha"), double(MaxAlpha));
	if (!SeeThroughCurrent.IsEmpty())
	{
		Stats.Add(TEXT("see_through_ever_fading"), FMath::Max(Stats.FindRef(TEXT("see_through_ever_fading")), double(SeeThroughCurrent.Num())));
		Stats.Add(TEXT("see_through_max_alpha"), FMath::Max(Stats.FindRef(TEXT("see_through_max_alpha")), double(MaxAlpha)));
	}
}

bool AEIMapActor::SeeThroughFootBehind(const FVector& EyeCm, FVector& OutFootCm, bool bLeverOnly)
{
	// Smoke: a spot on the ground that has a tall object between it and this eye.
	if (!Data || !Data->Terrain)
	{
		return false;
	}
	if (!bSeeThroughBuilt)
	{
		SeeThroughBuild();
	}
	const ei::Vec3 Eye{float(EyeCm.X) / 100.0f, -float(EyeCm.Y) / 100.0f, float(EyeCm.Z) / 100.0f};
	float Best = FLT_MAX;
	for (const FSeeThroughObject& O : SeeThroughObjects)
	{
		if (bLeverOnly && O.Nid >= 0)
		{
			continue;
		}
		const ei::Vec3 C = ei::camerafade::centre(O.Box);
		const float D = FMath::Sqrt(FMath::Square(C.x - Eye.x) + FMath::Square(C.y - Eye.y));
		if (D >= Best || D < 4.0f)
		{
			continue;
		}
		const float Wide = FMath::Max(O.Box.high.x - O.Box.low.x, O.Box.high.y - O.Box.low.y);
		const float On = D + Wide * 0.5f + 1.5f;
		const float X = Eye.x + (C.x - Eye.x) / D * On, Y = Eye.y + (C.y - Eye.y) / D * On;
		const ei::Vec3 Foot{X, Y, Data->Terrain->heightAt(X, Y)};
		const ei::Vec3 Chest{X, Y, Foot.z + ei::camerafade::Chest};
		if (!ei::camerafade::contains(O.Box, Chest) && !ei::camerafade::contains(O.Box, Foot)
			&& ei::camerafade::segmentHitsBox(O.Box, Eye, Chest) && SeeThroughHides(O.Nid, Eye, Chest))
		{
			Best = D;
			OutFootCm = FVector(Foot.x * 100.0, -Foot.y * 100.0, Foot.z * 100.0);
		}
	}
	return Best < FLT_MAX;
}
