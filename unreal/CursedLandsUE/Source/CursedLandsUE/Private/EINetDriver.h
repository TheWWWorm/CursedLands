#pragma once
// The menu driver's lines for LMP and online autochess (coop_menu_pair.py scripts).
#include "CoreMinimal.h"

class FJsonObject;
class UEICoopFrontend;
namespace EINetDriver
{
bool Do(UEICoopFrontend* Fe, const FString& Cmd, const FString& Rest, FJsonObject& Report, FString& Result);
bool Holds(UEICoopFrontend* Fe, const TArray<FString>& What);
}
