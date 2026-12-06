#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats.h"
#include "EISkyDome.generated.h"

class UMaterialInstanceDynamic;
class UProceduralMeshComponent;
class UTexture2D;

// The original sky dome (game/sky.gd EISky) as an engine sky mesh: the
// nask0sky.fig ring profile (ei::daylight::sky::dome) around the camera, in
// M_EISky (unlit, Is Sky), so the real-time sky light captures the painted
// Sky00 / Sky01 clouds for the scene's ambient light and reflections.
// Vertex colours carry the sun's specular on the figure's own (unturned)
// normals and the fog factor; the material mixes Sky00 x [ambient] + that
// specular toward the clear [sky] colour in sRGB, as the 2000 renderer did.
// Outside caves it turns by 0.000333 rad per 55 ms tick.
UCLASS()
class CURSEDLANDSUE_API AEISkyDome : public AActor
{
	GENERATED_BODY()

public:
	AEISkyDome();

	// The dome texture (textures.res Sky00, caves Sky01); Brightness scales the emissive.
	void Setup(UTexture2D* Texture, bool bCave, float Brightness);
	// Colours as the file's 0..1 sRGB values; the light as it travels (EI space).
	void SetColours(const ei::daylight::Rgb& Sky, const ei::daylight::Rgb& Ambient, const ei::daylight::Rgb& Sun, const ei::Vec3& LightTravel);

	// What the sky light's capture sees instead of the dome: the remake's
	// ambient is one flat colour for every normal (AMBIENT_SOURCE_COLOR, the
	// original's max([ambient], ...)), not a sky. Radiance, linear.
	void SetCaptureColour(const FLinearColor& Radiance);

	// gfx_sky: a lightning strike mixes the dome to ei::gfx::FlashSky by this (0..1).
	void SetFlash(float Flash);
    void SetFlatBackground(bool Flat);
	// gfx_clouds Moving layer (clouds.gd): threshold, shadow, height, enabled; the two layers' phases.
	void SetCloudSheet(UTexture2D* Noise, const FVector4f& State, const FVector4f& Phases);
    bool HasFlatBackground() const;

	virtual void Tick(float DeltaSeconds) override;

	float Spin = 0.0f;  // radians
	float ShownFancy = 0.0f, ShownSheet = 0.0f;  // gfx_sky, gfx_clouds Moving layer as set on the material
	int32 ColourUpdates = 0;
	// AUD-6d10f1e: the sun and light the dome's vertex colours were last built for; the same pair (a fog range change,
	// the Arena overview toggle) leaves the mesh section as it is. ColourSkips counts those calls.
	int32 ColourSkips = 0;
	bool bColoured = false;
	ei::daylight::Rgb ColouredSun{};
	ei::Vec3 ColouredTravel{};

private:
	UPROPERTY(Transient)
	TObjectPtr<UProceduralMeshComponent> Mesh;
	UPROPERTY(Transient)
	TObjectPtr<UMaterialInstanceDynamic> Material;
	ei::daylight::sky::Dome Dome;
	TArray<FVector> Positions, Normals;
	TArray<FVector2D> UV;
	bool bCaveSky = false, bFlatBackground=false;
};
