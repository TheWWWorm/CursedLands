#pragma once
#include "CoreMinimal.h"
class FJsonObject;
class UWorld;
namespace EISightDiagnostics {
// Developer-only read snapshot; caller must be on the game thread, outside timing.
TSharedPtr<FJsonObject> Capture(UWorld* World);
}
