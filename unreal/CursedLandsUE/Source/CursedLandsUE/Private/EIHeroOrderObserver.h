#pragma once
#include "CoreMinimal.h"
#include "AITypes.h"
#include "Navigation/PathFollowingComponent.h"

class AEIUnitAI;
class AEIUnit;
class FJsonObject;
class FJsonValue;

// Passive, explicit development recording. No actor/world lifetime is owned.
class FEIHeroOrderObserver
{
public:
    static bool Requested();
    void Sample(AEIUnitAI& AI);
    void Event(AEIUnitAI& AI, const TCHAR* Kind);
    void MoveCall(AEIUnitAI& AI, const FVector& Goal, bool bRun);
    void MoveResult(AEIUnitAI& AI, const FVector& Input, const FVector& Actual, EPathFollowingRequestResult::Type Result);
    void Completion(AEIUnitAI& AI, FAIRequestID Id, const FPathFollowingResult& Result, bool bBefore);
    void Perception(AEIUnitAI& AI, AActor* Other, bool bSensed, bool bSight);
    void Damage(AEIUnitAI& AI, AActor* Source, float Before, float After, float Damage, int32 Part);
    void Death(AEIUnitAI& AI, AActor* Killer);
    void End(AEIUnitAI& AI);
private:
    bool Select(AEIUnitAI& AI);
    TSharedPtr<FJsonObject> Snapshot(AEIUnitAI& AI, const TCHAR* Kind);
    void Append(const TSharedPtr<FJsonObject>& Row, bool bSample = false);
    void Write();
    TWeakObjectPtr<AEIUnitAI> Owner;
    TWeakObjectPtr<AEIUnit> Hero;
    TMap<uint32, TWeakObjectPtr<AActor>> SightFromEvents;
    TArray<TSharedPtr<FJsonValue>> Rows;
    TSharedPtr<FJsonObject> Terminal;
    FString Output;
    double NextSample = -1, NextWrite = -1;
    int32 Samples = 0, Events = 0, DroppedSamples = 0, DroppedEvents = 0;
    bool bSelected = false, bRefused = false, bDirty = false, bEnded = false, bWriteFailed = false;
};
