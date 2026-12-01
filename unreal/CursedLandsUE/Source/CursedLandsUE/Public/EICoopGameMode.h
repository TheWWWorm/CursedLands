#pragma once
#include "CoreMinimal.h"
#include "EIPlayGameMode.h"
#include "EICoopTypes.h"
#include "EICoopGameMode.generated.h"
class AEICoopPlayerController; class AEIUnitAI;
struct FEICoopAuthorityState;
class FJsonObject;
namespace ei::coop { struct Command; struct Envelope; struct Receipt; }
namespace ei::unitview { struct Record; }
// Explicit opt-in URL class, not a replacement for normal solo/campaign mode.
UCLASS()
class CURSEDLANDSUE_API AEICoopGameMode : public AEIPlayGameMode
{
    GENERATED_BODY()
  public:
    AEICoopGameMode();
    virtual void InitGame(const FString &MapName, const FString &Options, FString &ErrorMessage) override;
    virtual void PreLogin(const FString &Options, const FString &Address, const FUniqueNetIdRepl &UniqueId,
                          FString &ErrorMessage) override;
    virtual void PostLogin(APlayerController *Player) override;
    virtual void Logout(AController *Exiting) override;
    virtual void StartPlay() override;
    virtual void Tick(float DeltaSeconds) override;
    // Non-owning current-world authority ledger lookup. Ownership persists
    // through death; alive/hidden/story-party policy belongs to the caller.
    bool TryGetAuthorityOwner(const AEIUnit* Unit, int32& Player, uint64& Epoch) const;
    // Presentation-only current-world values; no actor, AI or gameplay creation.
    uint64 HUDWorldEpoch() const;
    const ei::unitview::Record* ReadHUDView(int64 Entity);
    AActor* HUDSubject(int64 Entity) const;
    TArray<int64> HUDParty() const;
    TArray<int64> HUDSubjects() const;
    bool HUDHero(int64 Entity) const;
    void Hello(AEICoopPlayerController *Sender, const FEICoopManifest &Manifest);
    void BaselineReady(AEICoopPlayerController *Sender, int64 Epoch, int64 Serial);
    void QueueIntent(AEICoopPlayerController *Sender, int64 Sequence, int64 Epoch, const FString &Zone, uint8 Action,
                     int64 Entity, const FVector2D &Goal, bool bRun);
    void QueueCombatIntent(AEICoopPlayerController *Sender, int64 Sequence, int64 Epoch, const FString &Zone,
                           uint8 Action, int64 Entity, int64 Target, const FString &Spell, const FVector2D &Goal,
                           int32 Aim, bool bInPlace, bool bRun, bool HasView, const FVector& ViewOffset, const FVector& ViewDirection);
    void ProbeComplete(AEICoopPlayerController *Sender, int64 Epoch, int32 Snapshots, int32 Rejects,
                       int32 StaleSnapshots, int32 NoSimulationViolations);

  private:
    friend class AEIPlayerController;
    friend class AEICoopPlayerController;
    void QueueRemoteIntent(AEICoopPlayerController* Sender, int64 Sequence, int64 Epoch, const FString& Zone, const ei::coop::Command& Command);
    bool QueueLocalHost(APlayerController* Sender, const ei::coop::Command& Command);
    ei::coop::Receipt DispatchAuthorityInput(uint64 Connection, const ei::coop::Envelope& Value);
#if WITH_DEV_AUTOMATION_TESTS
    friend class FEICoopHudPlayerTest;
    friend class FEICoopCombatTargetScopeTest;
    friend class FEICoopAuthorityFacadeTest;
    friend class FEICoopViewProducerTest;
    friend class FEICoopOneFaceWikiTest;
    friend class FEICoopOneCursorHostilityTest;
#endif
    TSharedPtr<FEICoopAuthorityState> CoopAuthority;
    void ObserveCombatMoves(AEIUnitAI* AI);
    void AppendLiveDiagnostics(const TSharedRef<FJsonObject>& Json);
    void AppendViewDiagnostics(const TSharedRef<FJsonObject>& Json);
    void AppendCombatResult(const TSharedRef<FJsonObject> &Json);
    void CombatProbeTick(float DeltaSeconds);
    bool PrepareCombatProbe();
    void SendCombatStage(AEICoopPlayerController *Sender, int32 Stage);
    void SendBaseline(AEICoopPlayerController *Sender);
    const FEICoopViewMetadata& MetadataFor(int64 Entity, AEIUnit* Unit);
    void TickViewMetadata();
    void PrepareViewProbe();
    void BeginViewProbe(AEICoopPlayerController* Sender);
    void WriteAuthorityResult(const FString &Error);
};
