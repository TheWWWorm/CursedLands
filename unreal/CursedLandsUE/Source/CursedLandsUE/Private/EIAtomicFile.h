#pragma once

#include "CoreMinimal.h"

// Durable whole-file replacement for saves and profiles. The new bytes go to a
// sibling temporary file, are flushed to the disk, and then take the target's
// name in one step (MoveFileExW REPLACE_EXISTING | WRITE_THROUGH on Windows,
// rename elsewhere). The old file is never deleted first: when any step fails,
// the target keeps its previous contents and the temporary file is removed.
// (IFileManager::Move with replace deletes the destination before moving.)
namespace EIAtomicFile
{
bool Write(const FString& Target, TArrayView<const uint8> Bytes);
bool WriteString(const FString& Target, const FString& Text);  // UTF-8 without BOM
// Moves an already written Source over Target without deleting Target first.
bool Replace(const FString& Target, const FString& Source);
}
