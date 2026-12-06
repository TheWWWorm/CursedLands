#pragma once
#include "CoreMinimal.h"
namespace EIArenaPreferences
{
// Mode: the last chosen Trials mode (0 Expedition, 1 Autochess, 2 LiA Autochess; AUD-728cf56).
struct FView { int32 Speed=1;FString Commander=TEXT("hero");int32 Mode=0; };
FView Read();
// Native view settings live beside the isolated arena saves, separately from
// campaign preferences and the expedition unlock/win profile.
bool Remember(int32 Speed,const FString& Commander,int32 Mode);
}
