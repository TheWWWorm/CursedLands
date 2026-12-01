#pragma once
#include "CoreMinimal.h"
namespace EIArenaPreferences
{
struct FView { int32 Speed=1;FString Commander=TEXT("hero"); };
FView Read();
// Native view settings live beside the isolated arena saves, separately from
// campaign preferences and the expedition unlock/win profile.
bool Remember(int32 Speed,const FString& Commander);
}
