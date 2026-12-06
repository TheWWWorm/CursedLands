#pragma once
#include "CoreMinimal.h"
#include "EIFormats_wikilibraryfile.h"
namespace EIWikiLibrary {
// The directory of the active EIOptions profile. No original Godot storage,
// campaign-save path or normal profile is consulted when an override is active.
FString Path();
ei::wiki::plan::JsonReader Reader();
// The saved creations, read fresh under the library's lock (another holder: Unavailable).
ei::wiki::library::State Read();
int32 DiskReads();  // Read calls (AUD-933d55b)
ei::wiki::library::SaveResult Save(const FString& Name,const FString& Type,const ei::wiki::plan::Plan&);
ei::wiki::library::Error Remove(const FString& Id);
}
