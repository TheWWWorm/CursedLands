// ModDownload's transport and the system's file dialogs, through the operating system's
// own libraries (WinHTTP, comdlg32, shell32; macOS dialogs in EIFilePickerMac.mm). The remake's HTTPRequest with max_redirects 0:
// no redirect is followed here, EIFormats_modstore checks every hop before asking for it.
#include "EIMods.h"

#include "Misc/CommandLine.h"
#include "Misc/Paths.h"

#if PLATFORM_WINDOWS
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "GenericPlatform/GenericWindow.h"
#include "Widgets/SWindow.h"
#include "Windows/AllowWindowsPlatformTypes.h"
#include "Windows/WindowsHWrapper.h"
#include <commdlg.h>
#include <shlobj.h>
#include <winhttp.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

#include <fstream>
#include <thread>

namespace EIMods
{
#if PLATFORM_WINDOWS
namespace
{
namespace ModHttpNs = ei::modstore;
constexpr DWORD ModHttpIdleMs = 60000;  // ModDownload.IDLE_TIMEOUT

HWND PickerWindow()
{
	const auto Window = GEngine && GEngine->GameViewport ? GEngine->GameViewport->GetWindow() : nullptr;
	const auto Native = Window ? Window->GetNativeWindow() : nullptr;
	return Native ? static_cast<HWND>(Native->GetOSWindowHandle()) : nullptr;
}

struct FHttpHandles
{
	HINTERNET Session = nullptr, Connection = nullptr, Request = nullptr;
	~FHttpHandles()
	{
		if (Request) WinHttpCloseHandle(Request);
		if (Connection) WinHttpCloseHandle(Connection);
		if (Session) WinHttpCloseHandle(Session);
	}
};

ModHttpNs::FetchResult ModHttpFetch(const std::string& Url, const std::filesystem::path& ToFile, uint64_t Limit, std::atomic<uint64_t>& Received, const std::atomic<bool>& Cancel)
{
	ModHttpNs::FetchResult Result;
	const FString Wide = ToF(Url);
	URL_COMPONENTS Parts = {};
	Parts.dwStructSize = sizeof(Parts);
	wchar_t Host[256] = {}, Path[8192] = {};
	Parts.lpszHostName = Host;
	Parts.dwHostNameLength = UE_ARRAY_COUNT(Host);
	Parts.lpszUrlPath = Path;
	Parts.dwUrlPathLength = UE_ARRAY_COUNT(Path);
	wchar_t Extra[8192] = {};
	Parts.lpszExtraInfo = Extra;
	Parts.dwExtraInfoLength = UE_ARRAY_COUNT(Extra);
	if (!WinHttpCrackUrl(*Wide, 0, 0, &Parts)) return Result;
	FHttpHandles H;
	H.Session = WinHttpOpen(L"CursedLands", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
	if (!H.Session) return Result;
	WinHttpSetTimeouts(H.Session, 30000, 30000, 30000, int(ModHttpIdleMs));
	DWORD Never = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
	WinHttpSetOption(H.Session, WINHTTP_OPTION_REDIRECT_POLICY, &Never, sizeof(Never));
	H.Connection = WinHttpConnect(H.Session, Host, Parts.nPort, 0);
	if (!H.Connection) return Result;
	const FString Object = FString(Path) + FString(Extra);
	H.Request = WinHttpOpenRequest(H.Connection, L"GET", *Object, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, Parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0);
	if (!H.Request) return Result;
	WinHttpSetOption(H.Request, WINHTTP_OPTION_REDIRECT_POLICY, &Never, sizeof(Never));
	// Cancelling closes the request, which ends a read that is waiting on the network.
	std::atomic<bool> Finished{false};
	std::atomic<HINTERNET> Live{H.Request};
	std::thread Watcher([&]
	{
		while (!Finished.load())
		{
			if (Cancel.load())
			{
				if (const HINTERNET Request = Live.exchange(nullptr)) WinHttpCloseHandle(Request);
				return;
			}
			FPlatformProcess::Sleep(0.05f);
		}
	});
	const auto Done = [&]
	{
		Finished = true;
		Watcher.join();
		H.Request = Live.exchange(nullptr);
		Result.cancelled = Cancel.load();
	};
	const auto TimedOut = [&Result] { if (GetLastError() == ERROR_WINHTTP_TIMEOUT) Result.stalled = true; };
	if (!WinHttpSendRequest(H.Request, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) || !WinHttpReceiveResponse(H.Request, nullptr))
	{
		TimedOut();
		Done();
		return Result;
	}
	DWORD Code = 0, CodeSize = sizeof(Code);
	WinHttpQueryHeaders(H.Request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &Code, &CodeSize, WINHTTP_NO_HEADER_INDEX);
	Result.code = int(Code);
	if (Code == 301 || Code == 302 || Code == 303 || Code == 307 || Code == 308)
	{
		wchar_t Location[4096] = {};
		DWORD LocationSize = sizeof(Location);
		if (WinHttpQueryHeaders(H.Request, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, Location, &LocationSize, WINHTTP_NO_HEADER_INDEX))
			Result.location = ToUtf8(Location);
		Result.transportOk = true;
		Done();
		return Result;
	}
	if (Code != 200)
	{
		Result.transportOk = true;
		Done();
		return Result;
	}
	std::ofstream File;
	if (!ToFile.empty())
	{
		File.open(ToFile, std::ios::binary | std::ios::trunc);
		if (!File)
		{
			Done();
			return Result;
		}
	}
	TArray<uint8> Buffer;
	Buffer.SetNumUninitialized(262144);
	uint64_t Total = 0;
	while (true)
	{
		DWORD Read = 0;
		if (!WinHttpReadData(H.Request, Buffer.GetData(), DWORD(Buffer.Num()), &Read))
		{
			TimedOut();
			Done();
			return Result;
		}
		if (Read == 0) break;
		Total += Read;
		if (Total > Limit)
		{
			Done();
			return Result;  // more than the catalog's pinned size: never kept
		}
		if (ToFile.empty()) Result.body.insert(Result.body.end(), Buffer.GetData(), Buffer.GetData() + Read);
		else
		{
			File.write(reinterpret_cast<const char*>(Buffer.GetData()), Read);
			if (!File)
			{
				Done();
				return Result;
			}
		}
		Received = Total;
	}
	File.close();
	Result.transportOk = true;
	Done();
	return Result;
}

}

ModHttpNs::Fetcher HttpFetcher() { return ModHttpFetch; }
bool HttpAvailable() { return true; }

TArray<FString> PickFiles(const FString& Kind, const FString& Patterns, bool bMultiple)
{
	bool bAnswered = false;
	TArray<FString> Out = ModFilePickOverride(bAnswered);
	if (bAnswered) return Out;
	TArray<TCHAR> Buffer;
	Buffer.SetNumZeroed(65536);
	TArray<TCHAR> FilterChars = PickFilter(Kind, Patterns);
	OPENFILENAMEW Dialog = {};
	Dialog.lStructSize = sizeof(Dialog);
	Dialog.hwndOwner = PickerWindow();
	Dialog.lpstrFilter = FilterChars.GetData();
	Dialog.lpstrFile = Buffer.GetData();
	Dialog.nMaxFile = Buffer.Num();
	Dialog.Flags = OFN_NOCHANGEDIR | OFN_FILEMUSTEXIST | OFN_EXPLORER | (bMultiple ? OFN_ALLOWMULTISELECT : 0);
	if (!GetOpenFileNameW(&Dialog)) return Out;
	// One name, or the folder followed by the names.
	TArray<FString> Parts;
	for (const TCHAR* P = Buffer.GetData(); *P; P += FCString::Strlen(P) + 1) Parts.Add(P);
	if (Parts.Num() == 1) Out.Add(Parts[0]);
	else for (int32 I = 1; I < Parts.Num(); ++I) Out.Add(FPaths::Combine(Parts[0], Parts[I]));
	return Out;
}

FString PickFolder()
{
	bool bAnswered = false;
	TArray<FString> Answer = ModFilePickOverride(bAnswered);
	if (bAnswered) return Answer.IsEmpty() ? FString() : Answer[0];
	BROWSEINFOW Info = {};
	Info.hwndOwner = PickerWindow();
	Info.ulFlags = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
	const PIDLIST_ABSOLUTE List = SHBrowseForFolderW(&Info);
	if (!List) return FString();
	wchar_t Path[MAX_PATH * 4] = {};
	const bool bOk = SHGetPathFromIDListEx(List, Path, UE_ARRAY_COUNT(Path), GPFIDL_DEFAULT) != 0;
	CoTaskMemFree(List);
	return bOk ? FString(Path) : FString();
}
#else
ei::modstore::Fetcher HttpFetcher() { return {}; }
bool HttpAvailable() { return false; }
#if !PLATFORM_MAC  // macOS: an NSOpenPanel (EIFilePickerMac.mm)
TArray<FString> PickFiles(const FString&, const FString&, bool) { return {}; }
FString PickFolder() { return FString(); }
#endif
#endif

TArray<FString> ModFilePickOverride(bool& bAnswered)
{
	TArray<FString> Out;
#if !UE_BUILD_SHIPPING
	FString Pick;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIFilePick="), Pick))
	{
		bAnswered = true;
		Pick.ParseIntoArray(Out, TEXT("|"));
	}
#endif
	return Out;
}

TArray<FString> PickExtensions(const FString& Patterns)
{
	TArray<FString> Parts, Out;
	Patterns.ParseIntoArray(Parts, TEXT(";"));
	for (FString Part : Parts)
	{
		Part.TrimStartAndEndInline();
		Part.RemoveFromStart(TEXT("*"));
		Part.RemoveFromStart(TEXT("."));
		if (!Part.IsEmpty() && Part != TEXT("*")) Out.AddUnique(Part.ToLower());
	}
	return Out;
}

TArray<TCHAR> PickFilter(const FString& Kind, const FString& Patterns)
{
	// PAR-bac511d: the string's Len() characters and its terminator; Len() + 2 read one past the buffer.
	const FString Filter = Kind + TEXT("|") + Patterns + TEXT("|");
	TArray<TCHAR> Chars(*Filter, Filter.Len() + 1);
	for (TCHAR& C : Chars) if (C == TEXT('|')) C = 0;
	return Chars;
}
}
