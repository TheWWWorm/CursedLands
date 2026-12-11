#pragma once

#include "CoreMinimal.h"
#include "UObject/GCObject.h"

class AEIMapActor;
class UGameInstance;
class USceneCaptureComponent2D;
class UTextureRenderTarget2D;
class UWorld;
namespace ei::daylight { struct Zone; }

// CL-653: WikiScenePreview's scene branch (wiki_scene_preview.gd). A camp map's original location as reference-only
// scenery: the zone's .mpr land and water and its .mob objects and units, built in a world of its own (Godot's
// own_world_3d), with no session, game mode, script, AI or player units. The wiki's preview box draws its capture.
class CURSEDLANDSUE_API FEIWikiScene : public FGCObject
{
public:
	~FEIWikiScene() override { Release(); }
	// EIMapScene.load_map(zone.mpr, zone.mob) under the browsed campaign's root. False (and Error) when the zone's
	// files do not load: the wiki then answers as wiki_panel.gd does for a scene that cannot load.
	bool Open(UGameInstance& Game, const FString& Root, const ei::daylight::Zone& Zone, FString& Error);
	// The capture at the box's pixels; Zoom is the wiki's preview zoom (fov 50 x zoom, 25-85 degrees). It renders
	// again only when the pixels or the zoom change. An opaque picture; null before Open.
	UTextureRenderTarget2D* Draw(FIntPoint Pixels, float Zoom);
	void Release();
	bool IsOpen() const { return Map != nullptr; }
	const FString& ZoneId() const { return Zone; }
	UWorld* SceneWorld() const { return World; }
	AEIMapActor* SceneMap() const { return Map; }
	UTextureRenderTarget2D* Picture() const { return Target; }
	int32 Captures = 0;
	// WikiScenePreview: the village centre the camera looks at, and where it stands (Unreal centimetres).
	FVector Centre = FVector::ZeroVector, Eye = FVector::ZeroVector;
	static float FieldOfView(float Zoom) { return FMath::Clamp(50.0f * Zoom, 25.0f, 85.0f); }

	void AddReferencedObjects(FReferenceCollector& Collector) override;
	FString GetReferencerName() const override { return TEXT("FEIWikiScene"); }

private:
	UWorld* World = nullptr;
	AEIMapActor* Map = nullptr;
	USceneCaptureComponent2D* Capture = nullptr;
	UTextureRenderTarget2D* Target = nullptr;
	FString Zone;
	FIntPoint Shown = FIntPoint::ZeroValue;
	float ShownZoom = -1.0f;
};
