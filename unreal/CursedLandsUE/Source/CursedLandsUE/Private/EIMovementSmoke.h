#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIMovementSmoke.generated.h"

// Optional real-physics regression, enabled only by -EIMovementProbe=<json>.
UCLASS()
class UEIMovementProbeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual bool IsTickable() const override { return Super::IsTickable() && !Output.IsEmpty() && !bFinished; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIMovementProbeSubsystem, STATGROUP_Tickables); }
protected:
	virtual bool DoesSupportWorldType(EWorldType::Type WorldType) const override { return WorldType == EWorldType::Game || WorldType == EWorldType::PIE; }
private:
	void Finish(const FString& Error = FString());
	TWeakObjectPtr<class AEIUnit> Fixture;
	TWeakObjectPtr<class UBoxComponent> Ground, OtherGround, MovingGround;
	TSharedPtr<class FJsonObject> Results;
	FString Output;
	FVector Rest, MoveStart;
	float Age = 0.0f, PhaseTime = 0.0f;
	uint64 BeforeQueries = 0, BeforeTicks = 0;
	int32 Phase = 0;
	bool bFinished = false;
};
