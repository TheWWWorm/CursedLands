#pragma once
#include "CoreMinimal.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"

// A path for std::filesystem. Unreal's own file layer maps the engine-relative "../../../" paths (Saved, mods,
// profiles) on Android to the app's external files folder; std::filesystem does not, and ConvertRelativePathToFull
// does not either. On Android the external-app conversion gives the real folder and leaves absolute paths alone.
#if WITH_DEV_AUTOMATION_TESTS
// Tests stand in for the Android mapping on desktop, to see that a caller goes through it (AUD-cb1a230).
inline TFunction<FString(const FString&)>& EINativePathTestMapping()
{
	static TFunction<FString(const FString&)> Mapping;
	return Mapping;
}
#endif

inline FString EINativePath(const FString& Path)
{
#if WITH_DEV_AUTOMATION_TESTS
	if (EINativePathTestMapping())
	{
		return EINativePathTestMapping()(Path);
	}
#endif
#if PLATFORM_ANDROID
	return IFileManager::Get().ConvertToAbsolutePathForExternalAppForWrite(*Path);
#else
	return FPaths::ConvertRelativePathToFull(Path);
#endif
}
