#pragma once
#include "CoreMinimal.h"
#include "EIPlayGameMode.h"
#include "Containers/Ticker.h"
#include "EICoopSessionPlayGameMode.generated.h"
// Real new-campaign authority. Default remotes retain roster-only endpoints.
// The explicit gameplay capability gates owned HUD/commands on map/B0/ACK.
UCLASS()
class CURSEDLANDSUE_API AEICoopSessionPlayGameMode : public AEIPlayGameMode
{
    GENERATED_BODY()
public:
    AEICoopSessionPlayGameMode();
    virtual void InitGame(const FString& MapName,const FString& Options,FString& Error) override;
    virtual void StartPlay() override;
    virtual bool AllowsCampaignPersistence() const override;
    virtual bool AllowsCampaignLoad() const override;
    virtual bool AllowsCampaignTravel() const override;
    virtual bool CanOpenCampaignLevel() const override;
    virtual bool OpenCampaignLevel(const FString& Options,TFunction<void()> Accepted={}) override;
    virtual bool SetPause(APlayerController* Controller,FCanUnpause CanUnpauseDelegate=FCanUnpause()) override;
    // ei::coopguest::sharedClock for this world: the menu session, the coop_clock option and a village (AUD-93ee3bd).
    static bool ClockOn(const UObject* WorldContext);
    virtual void Tick(float DeltaSeconds) override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void PreLogin(const FString& Options,const FString& Address,const FUniqueNetIdRepl& Id,FString& Error) override;
    virtual void PostLogin(APlayerController* Controller) override;
    virtual void Logout(AController* Controller) override;
    virtual TSubclassOf<APlayerController> GetPlayerControllerClassToSpawnForSeamlessTravel(APlayerController* Previous) override;
    virtual void HandleSeamlessTravelPlayer(AController*& Controller) override;
    virtual void InitializeHUDForPlayer_Implementation(APlayerController* Controller) override;
    virtual void HandleStartingNewPlayer_Implementation(APlayerController* Controller) override;
    int32 ClockResets=0;
protected:
    virtual void OnCampaignStartupRejected(const FString& Error) override;
    bool bClockWasOn=true;

private:
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopSessionReplicaIsolationTest;
#endif
    void InstallAuthorityUnitIsolation();
    void IsolateAuthorityUnit(AActor* Actor);
    FDelegateHandle AuthorityUnitSpawnHandle;
    void TryCompleteWorld();
    void KeepHostControllerFirst();
    void BindHostController();
    bool NativeWorldBuilt=false,Completed=false;
    bool bServerIdle=false;
    bool bHadPlayers=false;
    double NextService=0;
    // A paused world does not tick the mode, so a shared pause stopped every delivery to the guests (motion, metadata,
    // orders, receipts). While paused this core ticker runs TickGameplay instead; unpaused, Tick does.
    FTSTicker::FDelegateHandle PausedService;
    bool ServiceWhilePaused(float DeltaSeconds);
    int32 PausedServiceTicks=0;
public:
    int32 PausedGameplayTicks() const {return PausedServiceTicks;}
};
