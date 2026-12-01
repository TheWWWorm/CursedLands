#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "EICoopSessionGameMode.generated.h"
// Explicit standard-UE listen lobby. The normal solo and existing gameplay
// co-op modes keep their classes and behavior; no listener starts implicitly.
UCLASS()
class CURSEDLANDSUE_API AEICoopSessionGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    AEICoopSessionGameMode();
    virtual void InitGame(const FString& MapName,const FString& Options,FString& ErrorMessage) override;
    virtual void PreLogin(const FString& Options,const FString& Address,const FUniqueNetIdRepl& UniqueId,FString& ErrorMessage) override;
    virtual void PostLogin(APlayerController* Controller) override;
    virtual void Logout(AController* Controller) override;
    virtual void InitializeHUDForPlayer_Implementation(APlayerController* Controller) override;
    virtual void StartPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
    double NextService=0;
};
