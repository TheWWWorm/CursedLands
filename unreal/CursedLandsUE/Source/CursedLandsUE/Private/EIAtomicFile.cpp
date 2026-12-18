#include "EIAtomicFile.h"
#include "EINativePath.h"

#include "HAL/FileManager.h"
#include "HAL/PlatformFileManager.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#else
#include <cstdio>
#endif

namespace EIAtomicFile
{
#if PLATFORM_WINDOWS
static FString WindowsMovePath(const FString& Filename)
{
	FString Path = Filename.Replace(TEXT("/"), TEXT("\\"));
	// The platform file uses extended paths to open long names. Use the same
	// namespace when renaming the already-written temporary file.
	if (Path.Len() < MAX_PATH || Path.StartsWith(TEXT("\\\\?\\")) || Path.StartsWith(TEXT("\\\\.\\"))) return Path;
	if (Path.StartsWith(TEXT("\\\\"))) return TEXT("\\\\?\\UNC\\") + Path.Mid(2);
	return TEXT("\\\\?\\") + Path;
}
#endif

bool Replace(const FString& Target, const FString& Source)
{
	// GH-331: use the same on-disk paths as Unreal's OpenWrite. On Android a relative
	// Saved path is redirected to app storage, including the sharper-art cache and receipt.
	const FString To = EINativePath(Target), From = EINativePath(Source);
#if PLATFORM_WINDOWS
	return ::MoveFileExW(*WindowsMovePath(From), *WindowsMovePath(To), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
	return std::rename(TCHAR_TO_UTF8(*From), TCHAR_TO_UTF8(*To)) == 0;
#endif
}

bool Write(const FString& Target, TArrayView<const uint8> Bytes)
{
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(Target), true);
	const FString Temp = Target + TEXT(".") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT(".tmp");
	IPlatformFile& Files = FPlatformFileManager::Get().GetPlatformFile();
	bool bWritten = false;
	if (IFileHandle* Handle = Files.OpenWrite(*Temp))
	{
		bWritten = Handle->Write(Bytes.GetData(), Bytes.Num()) && Handle->Flush(true);
		delete Handle;  // closes before the rename
	}
	if (bWritten && Replace(Target, Temp)) return true;
	Files.DeleteFile(*Temp);
	return false;
}

bool WriteString(const FString& Target, const FString& Text)
{
	const FTCHARToUTF8 Utf8(*Text);
	return Write(Target, TArrayView<const uint8>(reinterpret_cast<const uint8*>(Utf8.Get()), Utf8.Length()));
}
}
