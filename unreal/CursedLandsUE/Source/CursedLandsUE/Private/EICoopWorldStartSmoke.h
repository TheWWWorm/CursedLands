#pragma once
#include "CoreMinimal.h"
class UEICoopSessionSubsystem;class APlayerController;
namespace EICoopWorldStartSmoke {
void Begin(UEICoopSessionSubsystem* Session);
void Revoked(UEICoopSessionSubsystem* Session,APlayerController* Previous,uint64 Ticket);
void Restored(UEICoopSessionSubsystem* Session,APlayerController* Current,uint64 Ticket);
}
