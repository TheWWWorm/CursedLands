#include "EIObjectCounts.h"

#include "Components/MeshComponent.h"
#include "Components/SceneCaptureComponent2D.h"
#include "Dom/JsonObject.h"
#include "EIFigureComponent.h"
#include "Engine/Texture2D.h"
#include "Engine/TextureRenderTarget2D.h"
#include "HAL/PlatformMemory.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "UObject/UObjectArray.h"
#include "UObject/UObjectHash.h"

namespace
{
int32 CountOf(const UClass* Class)
{
	TArray<UObject*> Found;
	GetObjectsOfClass(Class, Found, true, RF_ClassDefaultObject, EInternalObjectFlags::Garbage);
	return Found.Num();
}
}  // namespace

void EIObjectCounts::Record(FJsonObject& Report, const FString& Label)
{
	Report.SetNumberField(Label + TEXT("_objects"), GUObjectArray.GetObjectArrayNumMinusAvailable());
	Report.SetNumberField(Label + TEXT("_textures"), CountOf(UTexture2D::StaticClass()));
	Report.SetNumberField(Label + TEXT("_targets"), CountOf(UTextureRenderTarget2D::StaticClass()));
	Report.SetNumberField(Label + TEXT("_materials"), CountOf(UMaterialInstanceDynamic::StaticClass()));
	Report.SetNumberField(Label + TEXT("_captures"), CountOf(USceneCaptureComponent2D::StaticClass()));
	Report.SetNumberField(Label + TEXT("_figures"), CountOf(UEIFigureComponent::StaticClass()));
	Report.SetNumberField(Label + TEXT("_meshes"), CountOf(UMeshComponent::StaticClass()));
	Report.SetNumberField(Label + TEXT("_mb"), double(FPlatformMemory::GetStats().UsedPhysical) / (1024.0 * 1024.0));
}
