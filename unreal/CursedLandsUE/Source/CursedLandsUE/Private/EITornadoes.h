#pragma once

#include "CoreMinimal.h"
#include "EIFormats.h"
#include "GameFramework/Actor.h"
#include "EITornadoes.generated.h"

class UAudioComponent;
namespace ei::nav { class Grid; }

// The tornadoes of a "#weather tornado" zone (game/tornado.gd Tornadoes, the
// original CEffectTornado): the host's 55 ms clock runs ei::weather::tornado,
// every hit is GameCombat.record_hit on each living player unit within 5 m,
// and each tornado shows the 0x200a particle (ParticleFx.tornado: moved by its
// step, emission off at life < 111) and loops "nature\tornado\circle.wav"
// (Weather.on_tornado, 3D, 10 / 40 m). The world pauses this actor with the game.
// Saved with the zone (UEISaveGame::Tornadoes, six numbers each).
UCLASS()
class AEITornadoes : public AActor
{
	GENERATED_BODY()

public:
	AEITornadoes();
	void Setup(bool bOn, bool bInGameZone);
	static AEITornadoes* Find(const UObject* WorldContext);
	// Tornadoes.save_state: [x, y, vx, vy, life, age] per running tornado.
	void Save(TArray<float>& Out) const;
	int32 Restore(const TArray<float>& In);
	// Development: start one at an EI point now, stepping (vx, vy) m a tick.
	int32 Start(const ei::Vec2& At, const ei::Vec2& Step, int32 Life);

	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	int32 Running() const { return int32(State.list.size()); }
	// A co-op host's rows for its guests (ei::weather::tornado::ReplicaRow: the id first, then Save's six).
	void SaveReplica(TArray<float>& Out) const;
	// The set of tornadoes shown changed (one started or ended): the guests get the rows at once.
	int64 Revision() const { return ShownRevision; }
	// A co-op guest's copy (AUD-c328995): no births and no hits; the host's rows place them.
	bool bReplica = false;
	bool ApplyReplica(const TArray<float>& Rows);
	int32 ReplicaApplied = 0;
	int32 Started = 0, Hits = 0, Struck = 0, Ended = 0;
	float Damage = 0.0f;

private:
	friend class FEICatchUpPartyTest;
	friend class FEITornadoLogicStepTest;  // CursedLands.Campaign.Weather.TornadoLogicStep (AUD-c5c8d84)
	friend class FEITornadoTerrainProbeTest;  // CursedLands.Campaign.Weather.TornadoWithoutGrid (AUD-579531f)
	// What a birth asks of the ground: the navigation grid's cells, or without one (the Recast fallback,
	// -EINoGridNav, a failed grid build) a grid of the map's terrain alone, built once off the game thread.
	// Before, no grid meant no probe and no natural tornado (AUD-579531f).
	ei::weather::tornado::Probe SpawnProbe();
	TSharedPtr<ei::nav::Grid> TerrainGrid;
	TFuture<bool> TerrainBuild;
	bool bTerrainReady = false, bTerrainFailed = false;
	// A long frame runs as many 55 ms steps as the units' logic does after a hitch (UEIHostilitySubsystem: 10),
	// so a hitch no longer leaves the tornado two ticks behind them (AUD-c5c8d84: it stopped at 8).
	static constexpr int32 MaxCatchUp = ei::play::CatchUpTicks;
	void Show(const ei::weather::tornado::One& T);
	void Hide(int32 Id);
	void HitAt(const ei::Vec2& At);
	void TickReplica(float DeltaSeconds);
	void FollowSounds();
	int64 ShownRevision = 0;
	struct FShown
	{
		int32 Effect = 0;
		int32 StopAt = 0;
		TWeakObjectPtr<UAudioComponent> Sound;
	};
	TMap<int32, FShown> Shown;
	ei::weather::tornado::State State;
	bool bGameZone = false;
	float Accumulator = 0.0f;
};
