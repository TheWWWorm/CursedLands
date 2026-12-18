#pragma once

#include "CoreMinimal.h"
#include "EIFormats_godotimport.h"

class UEISaveGame;
class UWorld;
class UTexture2D;

// The player's saves from the Godot version, read once on the first launch and
// written as this port's slots (EIFormats_godotimport.h holds the decoder and the
// mapping). Godot's files are only ever read. An existing Unreal save is never
// overwritten, and a marker with a ledger in the save folder keeps a later run from
// doing anything twice. A save is worked through at a time: the file is decoded and
// mapped on a worker, the slot is written on the game thread, one a frame.
class UEIGameDataSubsystem;

namespace EIGodotImport
{
// The shown name a moved quick or auto save keeps in its new slot (empty for any other slot).
FString ProtectedSlotName(const FString& Slot, const FString& Campaign, const UEIGameDataSubsystem* Data);
struct FReport
{
	int32 Imported = 0, Refused = 0;
	TArray<FString> Reasons;  // translated, each once
	TArray<FString> Lines;    // for the report file, in English
};

// The menu is up: on the first launch this starts the run, and shows the notice of any run
// that finished while the player was elsewhere. No effect in unattended runs (the test
// harness) unless -EIGodotImport is on the command line; -EINoGodotImport turns it off.
void MenuEntered(UWorld* World);
// The Load screen's button: looks again for saves the ledger does not have.
void RunAgain(UWorld* World, TFunction<void(const FReport&)> Done);
bool Busy();
// Any Godot data folder holding saves: the button is only shown then.
bool GodotSavesFound();
// The same over the given Godot user folders (the search the import run makes).
bool GodotSavesFound(const TArray<FString>& Users);
// The notice's text for a finished run (empty: nothing to say).
FString NoticeText(const FReport& Report);

// Runs the worker's part for one save. False: it threw, with the reason. Damaged bytes never throw (the decoder and the
// mapper return them as refusals), so what does is the machine's (a drive gone, access denied) and the save is tried again.
bool PrepareGuarded(TFunctionRef<void()> Work, ei::godotimport::DamageCause& Cause, FString& Error);

// The plain structs as the port's save (no disk): the tests use it directly.
void FillSave(UEISaveGame& Save, const ei::godotimport::Archive& Archive, const FString& Root);
}
