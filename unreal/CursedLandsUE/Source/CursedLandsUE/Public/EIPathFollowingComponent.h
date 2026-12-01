#pragma once
#include "Navigation/PathFollowingComponent.h"
#include "EIPathFollowingComponent.generated.h"

// Keep completion tied to the final move request, rather than a path corner.
UCLASS()
class CURSEDLANDSUE_API UEIPathFollowingComponent : public UPathFollowingComponent
{
    GENERATED_BODY()
    // Passive opt-in observer may copy inherited cached path/block fields.
    friend class FEIHeroOrderObserver;
public:
    // UEIGridNav walks the unit: this keeps the request's state and completion.
    bool bGridMotor=false;
    void FinishGridMove(bool bArrived);
    void FailPostureRepath(FAIRequestID Request);
protected:
    virtual bool HasReachedDestination(const FVector& CurrentLocation) const override;
    virtual void FollowPathSegment(float DeltaTime) override;
    virtual void UpdatePathSegment() override;
    virtual void OnPathFinished(const FPathFollowingResult& Result) override;
};
