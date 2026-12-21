#pragma once

#include "CoreMinimal.h"
#include "EIFormats.h"

struct FImage;

namespace EIArtUpscale
{
struct FProgress
{
	int32 Processed = 0;
	int32 Total = 0;
	int32 Failed = 0;
	bool bRunning = false;
	bool bStopping = false;
	bool bPreparing = false; // a cache miss requires generation
	int32 Decoded = 0;
	int32 Generated = 0;
};

bool Enabled();
int32 TextureLimit();
ei::Image InterfaceImage(const FImage& Source);
// Combine a cached prediction with the authored detail. Never run inference during play.
ei::Image Resolve(const ei::Image& Source, bool bWrap, int32 MaxTextureSide);
// Snapshot the active overlays on the game thread. The worker opens its own archives.
bool Start(const ei::GameData& ActiveGame, const TArray<FString>& InstalledRoots, const TArray<FString>& InterfaceArt = {});
FProgress Progress();
void Cancel();
void Shutdown();
}
