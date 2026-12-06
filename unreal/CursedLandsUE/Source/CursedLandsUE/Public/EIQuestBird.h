#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EIFormats_ambient.h"
#include "EIQuestBird.generated.h"

class AEIMapActor;
class AEIUnit;
class UEIFigureComponent;

// The messenger bird (game/fx/quest_bird.gd, the original CEffectMoshka): a
// whole quest reaching 2 ("q.<zone>.<quest>", UEIScriptSubsystem::OnVarChanged)
// sends the world's one bird to the player's hero. Figure "unmobi" with
// texture "bird00" plays "cflight"; ei::ambient::QuestBird flies it on the
// logic tick clock (the world's game time / 55 ms): to the hero's side,
// round the hero, then away 50 m along the tangent. The 0x203c "Bag" swarm
// of glowing midges follows it (AEIParticles::SpawnFollow at size 0.5); a
// new visit or the end releases the old swarm. The remake's shader warmup
// draw is left to Unreal's PSO precaching.
UCLASS()
class CURSEDLANDSUE_API AEIQuestBird : public AActor
{
	GENERATED_BODY()

public:
	AEIQuestBird();
	// QuestBird.visit: (re)starts the world's bird (spawned on first use) for the hero.
	// Hero: a unit, or a co-op guest's own hero replica (feet origin).
	static AEIQuestBird* Visit(const UObject* WorldContext, AActor* Hero);
	// quest_bird.gd visit/_process: the hero takes (and keeps) the bird while it lives (u.dead), on every seat by its
	// presentation (a host unit or a guest's replica alike, CL-523: a replica had also to be shown, a unit only alive).
	static bool HeroTakesBird(const AActor* Hero);
	static AEIQuestBird* Find(const UObject* WorldContext);
	// QuestBird.prepare (quest_bird.gd, from the shader warmup): the world's bird built ahead of its first visit and
	// kept hidden, so a completed quest does not construct the actor, its figure and its model in the quest's
	// callback (AUD-2919832). Every seat's field world prepares its own. Returns the bird (none: it could not be built).
	static AEIQuestBird* Prepare(UWorld* World);
	bool bPrepared = false;  // built by Prepare, not by a visit
	virtual void Tick(float DeltaSeconds) override;

	bool IsFlying() const { return Flight.flying(); }
	// Smoke counters: visits, the phases reached (bit per phase), frames
	// flown, the peak swarm particles and the closest approach to the hero (m).
	int32 Visits = 0, PhaseMask = 0, Frames = 0, PeakSwarm = 0, Departures = 0;
	float NearestHero = 1.0e9f;
	// The live particles of the last swarm (0 once a released swarm has faded).
	int32 SwarmLeft() const;
	bool bFigure = false;

private:
	bool Build();
	void Stop();
	double TicksNow() const;
	ei::ambient::QuestBird Flight;
	TWeakObjectPtr<AActor> Hero;
	TWeakObjectPtr<AEIMapActor> Map;
	UPROPERTY(Transient)
	TObjectPtr<USceneComponent> Holder;
	UPROPERTY(Transient)
	TObjectPtr<UEIFigureComponent> Figure;
	int32 Swarm = 0, LastSwarm = 0;
	FRandomStream Random;
};
