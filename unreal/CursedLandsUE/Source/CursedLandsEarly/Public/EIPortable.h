#pragma once

#include "CoreMinimal.h"
#include "EIFormats_portable.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"

// GitHub #372, option "portable_saves": the engine side of EIFormats_portable.h. CursedLandsEarly chooses the folder
// before the engine asks for it; the Options screen only writes the wish for the next start.
namespace EIPortable
{
constexpr bool Supported = PLATFORM_WINDOWS || PLATFORM_LINUX;  // a macOS bundle and a phone's package are read-only

inline std::filesystem::path Native(const FString& Path)
{
#if PLATFORM_WINDOWS
	return std::filesystem::path(*Path);
#else
	return std::filesystem::path(TCHAR_TO_UTF8(*Path));
#endif
}
// The game's folder that holds Saved and the marker. The launcher names it when an update runs from a new folder.
inline FString HomeDir()
{
	FString Home;
	if (!FParse::Value(FCommandLine::Get(), TEXT("EIPortableHome="), Home) || Home.IsEmpty()) Home = FPaths::ProjectDir();
	Home = FPaths::ConvertRelativePathToFull(Home);
	FPaths::NormalizeDirectoryName(Home);
	return Home;
}
inline bool InHome()
{
	return FPaths::IsSamePath(FPaths::ConvertRelativePathToFull(FPaths::ProjectUserDir()), HomeDir() / TEXT(""));
}
// CursedLandsEarly started this session on the marked folder.
CURSEDLANDSEARLY_API bool Chosen();
inline ei::portable::State State() { return ei::portable::readMarker(Native(HomeDir())).state; }
// The player may choose: neither a -UserDir= start nor a package that always uses its own folder has decided it.
inline bool Offered()
{
	if (!Supported) return false;
	FString Given;
	return Chosen() || (!FParse::Value(FCommandLine::Get(), TEXT("UserDir="), Given) && !InHome());
}
// The choice as the row shows it, a change waiting for the next start included.
inline bool Current()
{
	return Offered() ? ei::portable::wanted(Native(HomeDir())) : Supported && InHome();
}
inline bool Request(bool bOn) { return Offered() && ei::portable::request(Native(HomeDir()), bOn); }
inline bool RestartNeeded()
{
	const ei::portable::State Now = Offered() ? State() : ei::portable::State::Off;
	return Now == ei::portable::State::Entering || Now == ei::portable::State::Leaving;
}
// The last start could not copy the files and stayed where they were.
CURSEDLANDSEARLY_API bool StartFailed();
}
