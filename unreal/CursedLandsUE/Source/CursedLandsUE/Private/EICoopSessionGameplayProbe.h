#pragma once
#include "CoreMinimal.h"
class UEICoopSessionSubsystem;class AEIPlayGameMode;class AEICoopSessionPlayerController;
struct FEICoopSessionGameplayState;
// Opt-in real two-process acceptance adapter. It observes ordinary commands;
// fixture placement/damage/death are declared and never normal gameplay.
struct FEICoopSessionGameplayProbe {
    static void Begin(UEICoopSessionSubsystem* Session);
    static void Server(UEICoopSessionSubsystem& Session,AEIPlayGameMode& Mode,FEICoopSessionGameplayState& State,float DeltaSeconds);
    static void Client(AEICoopSessionPlayerController& Controller,float DeltaSeconds);
    static void BeforeBaseline(AEICoopSessionPlayerController& Controller);
    static void Stage(AEICoopSessionPlayerController& Controller,int32 Phase,int64 Target,const FVector2D& Goal,const FString& Spell);
    static void Complete(AEICoopSessionPlayerController& Controller,const FString& Error);
};
