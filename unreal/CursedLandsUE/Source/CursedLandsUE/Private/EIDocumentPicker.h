#pragma once
// The Android document picker (PrivateDataImport's platform side on Android): the
// system's ACTION_OPEN_DOCUMENT through JNI (CursedLandsUE_APL.xml). The chosen
// documents are copied into the app's own external folder, because a content URI
// has no file path the importer could read; the copies are removed after the import.
// Desktop keeps EIMods::PickFiles. -EIPickerFake=<file>[;<file>] stands for the
// system picker in a desktop smoke: the files come back on the next tick.
//
// One request at a time (AUD-05f104b): the system shows one chooser and the answer carries no identity, so a pick
// is refused while another is outstanding, and the request keeps its own purpose and campaign. Godot's setup screen
// owns one dialog per purpose and is busy while it imports (portable_setup.gd).
#include "CoreMinimal.h"

namespace EIDocumentPicker
{
struct FAnswer
{
	int32 Request = 0;
	FString Purpose, Campaign;  // as asked: "installer" / "discs", the campaign chosen then
	TArray<FString> Paths;      // the copies (none when cancelled)
	FString Error;
};
// The picker can be shown (Android, or the smoke's stand-in).
bool Available();
// Opens the picker for Purpose ("installer", "discs") and Campaign; Mimes narrow the documents shown. Returns the
// request, or 0 while another request is outstanding.
int32 Pick(const FString& Purpose, const FString& Campaign, const TArray<FString>& Mimes, bool bMultiple);
// A request is outstanding: asked and its answer not taken yet.
bool Pending();
// True once Request's answer has come; any other request's answer stays.
bool Take(int32 Request, FAnswer& Out);
// The asker is gone (its screen closed): the answer, now or when it comes, is dropped with its copies.
void Abandon(int32 Request);
// The platform's answer to the outstanding request (JNI, the smoke's stand-in).
void Deliver(const TArray<FString>& Paths, const FString& Error);
// Removes the copies the picker made (only files in its own folder).
void Discard(const TArray<FString>& Paths);
// Smoke counters.
int32 Picks();
int32 Answers();
}
