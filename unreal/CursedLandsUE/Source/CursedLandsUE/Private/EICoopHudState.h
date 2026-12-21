#pragma once
#include "CoreMinimal.h"
#include "EIFormats_coop_hud.h"
struct FEICoopHudState
{
    uint64 BeltCaster = 0, BeltEpoch = 0;
    uint64 InitialEpoch = 0;
    int64 InitialPlayer = -1;
    bool InitialSelected = false;
    double CaptureReadyAt = -1;
    bool Captured = false;
};
