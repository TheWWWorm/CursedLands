#include "EIAuthoritySubsystem.h"
#include "Engine/World.h"

bool UEIAuthoritySubsystem::HasSimulationAuthority(const UObject* Context)
{
    const UWorld* World=Context?Context->GetWorld():nullptr;
    return World && !World->bIsTearingDown && World->GetNetMode()!=NM_Client;
}
bool UEIAuthoritySubsystem::IsTickable() const
{
    return IsInitialized() && HasSimulationAuthority(this);
}
void UEIAuthoritySubsystem::Tick(float DeltaTime)
{
    if(HasSimulationAuthority(this))TickAuthority(DeltaTime);
}
