#pragma once
#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EIAuthoritySubsystem.generated.h"

// Simulation services declare their role here. Clients retain ordinary world
// presentation services; a controller must not disable an inventory of services.
// The final Tick also fences explicit/manual ticks used by catch-up and tests.
UCLASS(Abstract)
class CURSEDLANDSUE_API UEIAuthoritySubsystem : public UTickableWorldSubsystem
{
    GENERATED_BODY()
public:
    static bool HasSimulationAuthority(const UObject* Context);
    virtual bool IsTickable() const override final;
    virtual void Tick(float DeltaTime) override final;
protected:
    virtual void TickAuthority(float DeltaTime) PURE_VIRTUAL(UEIAuthoritySubsystem::TickAuthority, );
};
