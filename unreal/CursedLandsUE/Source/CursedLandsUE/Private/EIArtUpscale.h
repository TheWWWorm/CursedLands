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
};

bool Enabled();
int32 TextureLimit();
ei::Image InterfaceImage(const FImage& Source);
// A lookup only. Missing or unreadable entries use the authored image.
ei::Image Resolve(const ei::Image& Source, bool bWrap, int32 MaxTextureSide);
// Snapshot the active overlays on the game thread. The worker opens its own archives.
bool Start(const ei::GameData& ActiveGame, const TArray<FString>& InstalledRoots, const TArray<FString>& InterfaceArt = {});
FProgress Progress();
void Cancel();
void Shutdown();
}
