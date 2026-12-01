#pragma once
#include "CoreMinimal.h"
#include "NavigationSystemTypes.h"
#include "EIFormats_follow.h"
class AAIController;

namespace EIPartyFollowPath {
// No PFC/path state is changed while sampling. Unsupported link/partial paths
// return false; callers must not fabricate straight-line sidestep predictions.
bool Sample(const AAIController& Leader, ei::partyfollow::Prediction& Out);
// UE adaptation: complete native path, source endpoint tolerance, finite
// navigation travel cost <=10/20m-equivalent (not Godot static block counts).
FNavPathSharedPtr Plan(AAIController& Follower, const FVector& Goal, float LimitMetres);
bool Admit(const FNavigationPath& Path, const FVector& Goal, float LimitMetres);
}
