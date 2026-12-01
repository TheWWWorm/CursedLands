#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIFigurePoseSmoke.generated.h"

// Real original clips and registered meshes; opt-in developer regression only.
UCLASS()
class UEIFigurePoseProbeSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()
public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual bool IsTickable() const override { return Super::IsTickable() && !Output.IsEmpty() && !bFinished; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIFigurePoseProbeSubsystem, STATGROUP_Tickables); }
protected:
	virtual bool DoesSupportWorldType(EWorldType::Type Type) const override { return Type == EWorldType::Game || Type == EWorldType::PIE; }
private:
    void TickHierarchy(float DeltaSeconds);
    bool bHierarchyProbe=false;
    TSharedPtr<struct FEIHierarchyProbeState> Hierarchy;
	FString Output;
	float Age = 0;
	bool bFinished = false;
};
