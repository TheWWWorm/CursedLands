#pragma once
#include "CoreMinimal.h"
#include "EICoopTypes.h"
#include "EIFormats_coop_views.h"

class AEIUnit;
namespace EICoopViewWire
{
// Outgoing server values only. Player is obtained from the current authority
// ownership ledger by the caller; no Side/player-flag ownership inference.
FEICoopLook FromAppearance(const ei::unitview::Appearance& Look);
FEICoopViewMetadata Capture(const AEIUnit& Unit,int64 Entity,int32 Player);
FEICoopMotion CaptureMotion(const AEIUnit& Unit,int64 Entity,int64 MetadataVersion);
ei::coopview::Metadata Decode(const FEICoopViewMetadata& Value,int64 Epoch);
ei::coopview::Motion Decode(const FEICoopMotion& Value,int64 Epoch,int64 Serial);
bool ValidPose(const FEICoopMotion& Value);
bool SameMotionState(const FEICoopMotion& A,const FEICoopMotion& B);
size_t MotionBytes(const FEICoopMotion& Value);
bool SameLook(const FEICoopLook& A,const FEICoopLook& B);
bool ValidBaseline(const TArray<FEICoopSpawn>& Units,int64 Epoch,int64 Serial,int32 LocalPlayer,int64 Owned,int64 Host);
}
