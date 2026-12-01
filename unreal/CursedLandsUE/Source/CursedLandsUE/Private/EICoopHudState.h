#pragma once
#include "CoreMinimal.h"
#include "EIFormats_coop_hud.h"
#include "EIFormats_field_input.h"
struct FEICoopHudState
{
    ei::coophud::Selection Selection;
    uint64 BeltCaster = 0, BeltEpoch = 0;
    uint64 InitialEpoch = 0;
    int64 InitialPlayer = -1;
    bool InitialSelected = false;
    TMap<FString, TArray<FKey>> CameraKeys;
    TArray<FKey> ZoomInKeys, ZoomOutKeys;
    bool Rotating = false, HaveCursor = false;
    FVector2D Cursor = FVector2D::ZeroVector;
    ei::controls::FieldGesture FieldGesture;
    int32 Submitted[uint8(ei::coop::Action::Count)] = {};
    double CaptureReadyAt = -1;
    bool Captured = false;
    // The camera's follow as last applied (TickHUD): the selection's subject and request count, and the actor the
    // camera then held (none while only centring). A camera that lets go of it (a pan, a touch) ends the follow.
    int64 AppliedFollow = 0;
    uint32 FollowSerial = 0, AppliedFollowSerial = 0;
    TWeakObjectPtr<AActor> CameraFollowing;
};
