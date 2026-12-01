#pragma once
#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "EIGrassVelocitySmoke.generated.h"
struct FEIGrassTemporalVelocityFixture;
// UHT emits an inline vtable-helper constructor in a different translation
// unit. Its cleanup must call a declared deleter, never instantiate default
// delete while the fixture is incomplete in this header.
struct FEIGrassTemporalVelocityFixtureDeleter
{
 void operator()(FEIGrassTemporalVelocityFixture* Value) const;
};
// Explicit test map URL only: ?game=/Script/CursedLandsUE.EIGrassVelocitySmokeGameMode
UCLASS()
class CURSEDLANDSUE_API AEIGrassVelocitySmokeGameMode final : public AGameModeBase
{
 GENERATED_BODY()
public:
 AEIGrassVelocitySmokeGameMode();
 virtual ~AEIGrassVelocitySmokeGameMode() override;
 virtual void StartPlay() override;
 virtual void Tick(float DeltaSeconds) override;
 virtual void EndPlay(const EEndPlayReason::Type Reason) override;
private:
 TUniquePtr<FEIGrassTemporalVelocityFixture, FEIGrassTemporalVelocityFixtureDeleter> Fixture;
};
