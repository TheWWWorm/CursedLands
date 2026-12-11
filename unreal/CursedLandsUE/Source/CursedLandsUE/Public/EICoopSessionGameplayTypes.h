#pragma once
#include "CoreMinimal.h"
#include "EICoopTypes.h"
#include "EICoopSessionGameplayTypes.generated.h"

USTRUCT()
struct FEICoopSessionView {
    GENERATED_BODY()
    // V3 shape remains unmodified; its Owner is always the neutral -1 here.
    // The V4 authenticated active command owner has its own signed64 field.
    UPROPERTY() FEICoopViewMetadata Shape;
    UPROPERTY() int64 CommandOwner=-1;
};
USTRUCT()
struct FEICoopSessionSpawn {
    GENERATED_BODY()
    UPROPERTY() FEICoopSessionView View;
    UPROPERTY() FEICoopMotion Motion;
};
USTRUCT()
struct FEICoopSessionBaseline {
    GENERATED_BODY()
    UPROPERTY() int64 Epoch=0;
    UPROPERTY() int64 Baseline=0;
    UPROPERTY() int64 Roster=0;
    UPROPERTY() int64 Serial=0;
    UPROPERTY() int64 LocalOwner=-1;
    UPROPERTY() int64 Owned=0;
    UPROPERTY() int64 Host=0;
    UPROPERTY() int32 Count=0;
    UPROPERTY() FString Zone;
    UPROPERTY() FString Map;
    UPROPERTY() FString Mob;
    // PAR-8b08698: the host's arrival entrance (1-based, 0 for none): every seat's camera takes its #view.
    UPROPERTY() int32 Entrance=0;
    // The host's scene hour when the baseline was taken (CL-160): the guest shows it from the first frame
    // instead of its own clock until the first guest view arrives. < 0: not sent.
    UPROPERTY() float WorldHour=-1.0f;
};

// The hour both seats show and send (0.1 h): a running clock alone does not change the view every poll
// (AUD-8c6b2c4). One rule for the baseline and the guest view.
inline float EICoopShownHour(float Hour) { return FMath::RoundToFloat(Hour * 10.0f) / 10.0f; }
