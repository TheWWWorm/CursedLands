#pragma once
#include "CoreMinimal.h"
class UEISaveGame;
namespace EIScriptIdentity {
// Read-only serialized envelope. No game/rules/campaign/identity mutation.
bool ValidateArchive(const UEISaveGame& Save,bool bArrival=false);
}
