// The system's file dialogs on macOS (EIMods::PickFiles / PickFolder; Windows has comdlg32 and shell32 in
// EIModHttp.cpp): an NSOpenPanel, run on the main thread as UE's own Mac dialogs are (DesktopPlatformMac), because
// the game thread is not Cocoa's. The Mac folder excludes Objective-C++ from Android builds (CL-927).
#include "CoreMinimal.h"

#if PLATFORM_MAC
#include "Mac/CocoaThread.h"
#include "Mac/MacApplication.h"
#include "Misc/Paths.h"
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace EIMods
{
// EIModHttp.cpp (shared C++): the -EIFilePick test answer, and a filter's extensions ("*.exe;*.eipack" -> exe, eipack).
TArray<FString> ModFilePickOverride(bool& bAnswered);
TArray<FString> PickExtensions(const FString& Patterns);

namespace
{
TArray<FString> RunOpenPanel(const FString& Title, const TArray<FString>& Extensions, bool bFolder, bool bMultiple)
{
	TArray<FString> Out;
	TArray<FString>* Chosen = &Out;
	if (MacApplication)
	{
		MacApplication->SetCapture(nullptr);
		MacApplication->SystemModalMode(true);
	}
	MainThreadCall(^{
		@autoreleasepool
		{
			NSOpenPanel* Panel = [NSOpenPanel openPanel];
			[Panel setCanChooseFiles: !bFolder];
			[Panel setCanChooseDirectories: bFolder];
			[Panel setAllowsMultipleSelection: bMultiple];
			[Panel setCanCreateDirectories: NO];
			[Panel setTitle: Title.GetNSString()];
			[Panel setMessage: Title.GetNSString()];
			if (!bFolder && Extensions.Num() > 0)
			{
				// An extension macOS does not know (.eipack, .eimod) still gets a dynamic type that matches it.
				NSMutableArray<UTType*>* Types = [NSMutableArray arrayWithCapacity: Extensions.Num()];
				for (const FString& Extension : Extensions)
				{
					if (UTType* Type = [UTType typeWithFilenameExtension: Extension.GetNSString()]) [Types addObject: Type];
				}
				if ([Types count] > 0) Panel.allowedContentTypes = Types;
			}
			NSWindow* FocusWindow = [NSApp keyWindow];
			if ([Panel runModal] == NSModalResponseOK)
			{
				for (NSURL* Url in [Panel URLs])
				{
					FString Path([Url path]);
					FPaths::NormalizeFilename(Path);
					Chosen->Add(Path);
				}
			}
			[Panel close];
			if (FocusWindow) [FocusWindow makeKeyWindow];
		}
	}, true, NSDefaultRunLoopMode);
	if (MacApplication)
	{
		MacApplication->SystemModalMode(false);
		MacApplication->ResetModifierKeys();
	}
	return Out;
}
}

TArray<FString> PickFiles(const FString& Kind, const FString& Patterns, bool bMultiple)
{
	bool bAnswered = false;
	TArray<FString> Out = ModFilePickOverride(bAnswered);
	if (bAnswered) return Out;
	return RunOpenPanel(Kind, PickExtensions(Patterns), false, bMultiple);
}

FString PickFolder()
{
	bool bAnswered = false;
	TArray<FString> Answer = ModFilePickOverride(bAnswered);
	if (bAnswered) return Answer.IsEmpty() ? FString() : Answer[0];
	const TArray<FString> Folder = RunOpenPanel(FString(), {}, true, false);
	return Folder.IsEmpty() ? FString() : Folder[0];
}
}
#endif
