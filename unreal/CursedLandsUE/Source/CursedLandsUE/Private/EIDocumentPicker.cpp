#include "EIDocumentPicker.h"

#include "HAL/CriticalSection.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"

#if PLATFORM_ANDROID
#include "Android/AndroidApplication.h"
#include "Android/AndroidJNI.h"
#endif

namespace
{
// The picker's copies live here (GameActivity.eiCopyPicked); Discard removes nothing else.
const TCHAR* PickedFolder = TEXT("/import-picked/");

FCriticalSection PickerLock;
EIDocumentPicker::FAnswer Outstanding;  // Request 0: none
bool bPickerAnswered = false;
bool bAbandoned = false;
int32 NextRequest = 1;
int32 PickerPicks = 0;
int32 PickerAnswers = 0;

void Answer(const TArray<FString>& Paths, const FString& Error)
{
	EIDocumentPicker::Deliver(Paths, Error);
}

FString FakeFiles()
{
	FString Files;
	FParse::Value(FCommandLine::Get(), TEXT("EIPickerFake="), Files, false);
	return Files.TrimQuotes();
}
}

#if PLATFORM_ANDROID
// GameActivity.nativeEIDocumentsPicked: the copies made on the picker's worker thread.
JNI_METHOD void Java_com_epicgames_unreal_GameActivity_nativeEIDocumentsPicked(JNIEnv* Env, jobject, jobjectArray Paths, jstring Error)
{
	TArray<FString> Out;
	const jsize Count = Paths ? Env->GetArrayLength(Paths) : 0;
	for (jsize I = 0; I < Count; ++I)
	{
		jstring Path = static_cast<jstring>(Env->GetObjectArrayElement(Paths, I));
		if (Path)
		{
			Out.Add(FJavaHelper::FStringFromParam(Env, Path));
			Env->DeleteLocalRef(Path);
		}
	}
	Answer(Out, Error ? FJavaHelper::FStringFromParam(Env, Error) : FString());
}
#endif

namespace EIDocumentPicker
{
bool Available()
{
#if PLATFORM_ANDROID
	return true;
#else
	return !FakeFiles().IsEmpty();
#endif
}

int32 Pick(const FString& Purpose, const FString& Campaign, const TArray<FString>& Mimes, bool bMultiple)
{
	int32 Request = 0;
	{
		FScopeLock Lock(&PickerLock);
		if (Outstanding.Request != 0)
		{
			return 0;  // one chooser at a time: this answer would be taken for the other request
		}
		Request = NextRequest++;
		Outstanding = FAnswer();
		Outstanding.Request = Request;
		Outstanding.Purpose = Purpose;
		Outstanding.Campaign = Campaign;
		bPickerAnswered = bAbandoned = false;
		++PickerPicks;
	}
#if PLATFORM_ANDROID
	if (JNIEnv* Env = FAndroidApplication::GetJavaEnv())
	{
		static jmethodID Method = FJavaWrapper::FindMethod(Env, FJavaWrapper::GameActivityClassID, "AndroidThunkJava_EIPickDocuments", "([Ljava/lang/String;Z)V", false);
		TArray<FStringView> Views;
		for (const FString& Mime : Mimes)
		{
			Views.Add(Mime);
		}
		auto Types = FJavaHelper::ToJavaStringArray(Env, Views);
		if (Method)
		{
			FJavaWrapper::CallVoidMethod(Env, FJavaWrapper::GameActivityThis, Method, *Types, jboolean(bMultiple));
		}
		else
		{
			Answer({}, TEXT("AndroidThunkJava_EIPickDocuments is missing"));
		}
		return Request;
	}
	Answer({}, TEXT("no JNI environment"));
#else
	TArray<FString> Files;
	FakeFiles().ParseIntoArray(Files, TEXT(";"));
	if (!bMultiple && Files.Num() > 1)
	{
		Files.SetNum(1);
	}
	Answer(Files, FString());
#endif
	return Request;
}

bool Pending()
{
	FScopeLock Lock(&PickerLock);
	return Outstanding.Request != 0;
}

bool Take(int32 Request, FAnswer& Out)
{
	FScopeLock Lock(&PickerLock);
	if (Request == 0 || Outstanding.Request != Request || !bPickerAnswered)
	{
		return false;
	}
	Out = MoveTemp(Outstanding);
	Outstanding = FAnswer();
	bPickerAnswered = false;
	return true;
}

void Abandon(int32 Request)
{
	TArray<FString> Drop;
	{
		FScopeLock Lock(&PickerLock);
		if (Request == 0 || Outstanding.Request != Request)
		{
			return;
		}
		if (!bPickerAnswered)
		{
			bAbandoned = true;  // dropped when it comes (Deliver)
			return;
		}
		Drop = MoveTemp(Outstanding.Paths);
		Outstanding = FAnswer();
		bPickerAnswered = false;
	}
	Discard(Drop);
}

void Deliver(const TArray<FString>& Paths, const FString& Error)
{
	// A copy that failed part way is no selection: the importer would take the one image left and ask for both
	// (AUD-08035d4). The error is the answer, the copies go.
	if (!Error.IsEmpty() && !Paths.IsEmpty())
	{
		Discard(Paths);
		Deliver({}, Error);
		return;
	}
	bool bDrop = false;
	{
		FScopeLock Lock(&PickerLock);
		++PickerAnswers;
		if (Outstanding.Request == 0)
		{
			bDrop = true;  // nobody asked
		}
		else if (bAbandoned)
		{
			bDrop = true;
			Outstanding = FAnswer();
			bAbandoned = false;
		}
		else
		{
			Outstanding.Paths = Paths;
			Outstanding.Error = Error;
			bPickerAnswered = true;
		}
	}
	if (bDrop)
	{
		Discard(Paths);
	}
}

void Discard(const TArray<FString>& Paths)
{
	for (const FString& Path : Paths)
	{
		const FString Slash = Path.Replace(TEXT("\\"), TEXT("/"));
		if (Slash.Contains(PickedFolder))
		{
			IFileManager::Get().Delete(*Path, false, true, true);
			// The document's own staging folder (import-picked/<pick>-<n>/, AUD-c2d2afd) goes once empty.
			const FString Folder = FPaths::GetPath(Slash);
			if (!Folder.EndsWith(TEXT("/import-picked")) && FPaths::GetPath(Folder).EndsWith(TEXT("/import-picked")))
			{
				IFileManager::Get().DeleteDirectory(*Folder, false, false);
			}
		}
	}
}

int32 Picks()
{
	FScopeLock Lock(&PickerLock);
	return PickerPicks;
}

int32 Answers()
{
	FScopeLock Lock(&PickerLock);
	return PickerAnswers;
}
}
