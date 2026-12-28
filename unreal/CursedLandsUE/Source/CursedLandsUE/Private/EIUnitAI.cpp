#include "EIUnitAI.h"
#include "EIFormats_fog.h"
#include "EIObjectActivity.h"
#include "EIFormats_revive.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "EICoopCommandFacade.h"
#include "EICoopSessionSubsystem.h"
#include "EIAuthoritySubsystem.h"
#include "EIRulesProfiles.h"
#include "EITestRolls.h"
#include "EIGridNav.h"
#include "EIHeroOrderObserver.h"
#include "EIPathFollowingComponent.h"
#include "EIPartyFollowPath.h"
#include "EIArenaHooks.h"

#include "EIAudioSubsystem.h"
#include "EIGameplaySettings.h"
#include "EIBriefings.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnitFog.h"
#include "EILever.h"

#include "EngineUtils.h"
#include "NavigationData.h"
#include "NavigationPath.h"

#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "Engine/DamageEvents.h"
#include "EIGameData.h"
#include "EIGameMode.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EINavAreas.h"
#include "EIPlayGameState.h"
#include "EISpells.h"
#include "EIFormats_spells.h"
#include "EIFormats_damageroll.h"
#include "EIFormats_noticedpoint.h"
#include "EIFormats_nav.h"
#include "EIFormats_camera.h"
#include "EIFormats_music.h"
#include "EIFormats_shops.h"
#include "EIMissile.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "EIUnit.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/ScopeExit.h"
#include "NavigationInvokerComponent.h"
#include "NavigationSystem.h"
#include "Navigation/PathFollowingComponent.h"
#include "Perception/AIPerceptionComponent.h"
#include "Perception/AISenseConfig_Sight.h"
#include "Perception/AISense_Sight.h"
#include "Perception/AIPerceptionSystem.h"


namespace
{
// The struck part's draws, made only when the body asks for them (AUD-30c4cb3): the slot's, then the intact pick's.
ei::play::PartDraw BodyPartDraw(const AEIUnit* Victim, AEIUnit* Context)
{
	return [Victim, Context](int Which) -> uint32_t {
		return EITestRolls::Roll(Which == 0 ? EITestRolls::EPurpose::Part : EITestRolls::EPurpose::PartNear, Victim,
			[&] { return EIArenaHooks::RandomUInt(Context); });
	};
}

float CorpseLootReachCm(const AEIUnit& Looter, const AEIUnit& Corpse)
{
	const float Own = Looter.Figure ? Looter.Figure->FigureRadius : 0.5f;
	const float Target = Corpse.Figure ? Corpse.Figure->FigureRadius : 0.5f;
	return ei::play::lootReach(Own, Target) * 100.0f;
}

}

int32 AEIUnitAI::SightSourceRegistrations = 0;
int32 AEIUnitAI::ArmorFloorBlows = 0;
float AEIUnitAI::ArmorFloorAdded = 0.0f;
TArray<FString> AEIUnitAI::ArmorFloorLog;

AEIUnitAI::AEIUnitAI(const FObjectInitializer& ObjectInitializer)
    : Super(ObjectInitializer.SetDefaultSubobjectClass<UEIPathFollowingComponent>(TEXT("PathFollowingComponent")))
{
	PrimaryActorTick.bCanEverTick = true;
	SetPerceptionComponent(*CreateDefaultSubobject<UAIPerceptionComponent>(TEXT("Perception")));
	Sight = CreateDefaultSubobject<UAISenseConfig_Sight>(TEXT("Sight"));
	Sight->SightRadius = 1500.0f;          // senses[0] fallback, 15 m
	Sight->LoseSightRadius = 1700.0f;
	Sight->PeripheralVisionAngleDegrees = 90.0f;  // the front 180 degrees
	Sight->DetectionByAffiliation.bDetectEnemies = true;
	Sight->DetectionByAffiliation.bDetectNeutrals = true;  // the mask can make a neutral side hostile
	Sight->DetectionByAffiliation.bDetectFriendlies = false;
	Sight->SetMaxAge(0.0f);
	GetPerceptionComponent()->ConfigureSense(*Sight);
	GetPerceptionComponent()->SetDominantSense(Sight->GetSenseImplementation());
	bStartAILogicOnPossess = true;
	if (!HasAnyFlags(RF_ClassDefaultObject) && FEIHeroOrderObserver::Requested())
		HeroOrderTrace = MakeShared<FEIHeroOrderObserver>();
}

void AEIUnitAI::EndPlay(const EEndPlayReason::Type Reason)
{
	if (HeroOrderTrace) { HeroOrderTrace->End(*this); HeroOrderTrace.Reset(); }
	Super::EndPlay(Reason);
}

void AEIUnitAI::Configure(int32 InLogicModel, float InGuardRadius, const FVector& InHome, const TArray<FEIPatrolPoint>* InPatrol)
{
	LogicModel = InLogicModel;
	Route = InPatrol ? *InPatrol : TArray<FEIPatrolPoint>();
	RouteIndex = 0;
	GuardRadius = InGuardRadius < 0.0f ? AiReg("Logic", "GuardRadius", 10.0f) * 100.0f : InGuardRadius;
	Home = InHome;
	// The original runs every unit's AI on each 55 ms tick with no stagger (ai.gd think), so a map's
	// patrols start in step with each other: gz3d1's guards are authored as one pattern, and a
	// spread start turned one of them to face the arriving party. Only the arena keeps its own
	// seeded spread, which is part of its recorded rounds.
	RetryIn = EIArenaHooks::IsArena(Unit()) ? FMath::Lerp(.5f, 3.f, EIArenaHooks::Random(Unit())) : 0.0f;
}

void AEIUnitAI::SetMoveClass(int32 MoveClass)
{
	const auto NewFilter = EINav::FilterFor(MoveClass);
	if (DefaultNavigationFilterClass != NewFilter)
	{
		DefaultNavigationFilterClass = NewFilter;
		PostureRouteRequest = GetCurrentMoveRequestID();
	}
}

// Sight listener reconfigurations (ConfigureSense + RequestStimuliListenerUpdate), counted for
// CursedLands.Campaign.AI.UnchangedSensesKeepTheListener (AUD-4bfc434).
static int32 GEISenseConfigures = 0;
int32 EIUnitAISenseConfigures() { return GEISenseConfigures; }

void AEIUnitAI::ApplySenses(float SightRadius, float VisionArcDegrees)
{
	SightCm = SightRadius;
	HalfArc = FMath::Clamp(VisionArcDegrees * 0.5f, 1.0f, 180.0f);
	// The sense's radius and cone hold the sight, the life sense (all around)
	// and the peripheral range (the front half).
	const AEIUnit* U = Cast<AEIUnit>(GetPawn());
	const float Life = U ? U->LifeSense() * 100.0f : 0.0f;
	const float Peripheral = U ? U->Stats.Peripheral : 0.0f;
	const float Radius = FMath::Max3(SightRadius, Life, Peripheral);
	const float Angle = Life > 0.0f ? 180.0f : FMath::Max(HalfArc, Peripheral > 0.0f ? 90.0f : 0.0f);
	// Every buff change calls this (AEIUnit::RefreshBuffs): Strength, Protection or Regeneration leave the sense as it
	// is, and the perception system needs no new listener update for an unchanged sense (AUD-4bfc434). The sense was
	// configured in the constructor, and only this function changes it afterwards.
	if (Sight->SightRadius == Radius && Sight->LoseSightRadius == Radius * 1.05f && Sight->PeripheralVisionAngleDegrees == Angle)
	{
		return;
	}
	Sight->SightRadius = Radius;
	Sight->LoseSightRadius = Radius * 1.05f;  // the notice check's k = 1.05
	Sight->PeripheralVisionAngleDegrees = Angle;
	++GEISenseConfigures;
	GetPerceptionComponent()->ConfigureSense(*Sight);
	GetPerceptionComponent()->RequestStimuliListenerUpdate();
}

bool AEIUnitAI::IsAlert() const
{
	// ai.gd: the alert flag stays through an Aggression cast, until calm. calm_tick's cast never sets it.
	return bDirectAlert || State == EState::Fighting || State == EState::Suspicious || State == EState::Fleeing || (State == EState::Casting && bAiCast && AiCastFrom != EAiFrom::Calm);
}

float AEIUnitAI::SightRadius() const
{
	return SightCm;
}

float AEIUnitAI::NoticeRadius(const AEIUnit* Other, bool bWasVisible) const
{
	const AEIUnit* U = Unit();
	return Other && U ? ei::campaignai::noticeRadius(SightRadius(), bWasVisible, U->SightFactor(), Other->VisFactor(), Other->SightDetect()) : 0.0f;
}

FPathFollowingRequestResult AEIUnitAI::MoveTo(const FAIMoveRequest& MoveRequest, FNavPathSharedPtr* OutPath)
{
	AEIUnit* U = Unit();
	UEIGridNav* Grid = U ? UEIGridNav::Get(this) : nullptr;
	if (!Grid || !Grid->AppliesTo(this))
	{
		// CL-577: a Recast walk follows its own path; a unit that walked on the grid before kept bGridMotor, which
		// left this request's segments unfollowed and never finished.
		if (UEIPathFollowingComponent* Path = Cast<UEIPathFollowingComponent>(GetPathFollowingComponent())) Path->bGridMotor = false;
		return Super::MoveTo(MoveRequest, OutPath);
	}
	FPathFollowingRequestResult Out;
	Out.Code = EPathFollowingRequestResult::Failed;
	const AActor* GoalActor = MoveRequest.GetGoalActor();
	const FVector Goal = GoalActor ? EILogicAt(GoalActor) : MoveRequest.GetGoalLocation();
	const float Accept = FMath::Max(0.0f, MoveRequest.GetAcceptanceRadius());
	AEIUnit* Lifted = GridTarget.Get();
	if (!Lifted)
	{
		Lifted = Cast<AEIUnit>(const_cast<AActor*>(GoalActor));
	}
	if (Accept > 25.0f && FVector::DistSquared2D(EILogicAt(U), Goal) <= FMath::Square(Accept))
	{
		Out.Code = EPathFollowingRequestResult::AlreadyAtGoal;
		return Out;
	}
	TArray<FVector> Points;
	const double Limit = GridLimit;
	const int64 ObjectKey = GridObject;
	GridLimit = 1e6;
	GridObject = -1;
	GridTarget.Reset();
	// A running request ends first: its completion must not end the new walk.
	if (UEIPathFollowingComponent* Path = Cast<UEIPathFollowingComponent>(GetPathFollowingComponent()))
	{
		Path->bGridMotor = true;
		if (Path->GetStatus() != EPathFollowingStatus::Idle)
		{
			Path->AbortMove(*this, FPathFollowingResultFlags::NewRequest | FPathFollowingResultFlags::ForcedScript, FAIRequestID::CurrentRequest, EPathFollowingVelocityMode::Keep);
		}
	}
	if (!Grid->StartMove(this, Goal, Lifted, Accept, Limit, Points, ObjectKey))
	{
		return Out;
	}
	FNavPathSharedPtr Walk = MakeShared<FNavigationPath>(Points, nullptr);
	Walk->MarkReady();
	if (OutPath)
	{
		*OutPath = Walk;
	}
	Out.MoveId = RequestMove(MoveRequest, Walk);
	Out.Code = Out.MoveId.IsValid() ? EPathFollowingRequestResult::RequestSuccessful : EPathFollowingRequestResult::Failed;
	if (!Out.MoveId.IsValid())
	{
		Grid->EndMove(U);
	}
	return Out;
}

void AEIUnitAI::OnPossess(APawn* InPawn)
{
	Super::OnPossess(InPawn);
	// AEIUnit::Tick reads what this tick just did (a strike's lock, a cast). The engine only orders the pawn
	// through its movement component, and on the grid that one does not tick.
	if (InPawn)
	{
		InPawn->AddTickPrerequisiteActor(this);
	}
	ClearUICombat();
	SupportPost = {};
	if (AEIUnit* U = Unit())
	{
		SetGenericTeamId(U->GetGenericTeamId());
		Home = EILogicAt(U);
		// Generation runs only around invokers: without them no tile of a grid world builds.
		if (EINavQuery::BuildsRecast(this) && U->NavInvoker && !U->NavInvoker->IsActive())
		{
			U->NavInvoker->Activate(true);
		}
		if (UEIGridNav* Grid = UEIGridNav::Get(this))
		{
			Grid->AddUnit(U);
		}
	}
	GetPerceptionComponent()->OnTargetPerceptionUpdated.AddDynamic(this, &AEIUnitAI::OnTargetPerception);
	GetPerceptionComponent()->RequestStimuliListenerUpdate();
}

AEIUnit* AEIUnitAI::Unit() const
{
	return Cast<AEIUnit>(GetPawn());
}

AEIUnit* AEIUnitAI::CurrentTarget() const
{
	return State == EState::Fighting ? Target.Get() : nullptr;
}

FString AEIUnitAI::StateName() const
{
	switch (State)
	{
	case EState::Walking: return bPatrolWalk ? TEXT("patrol walk") : TEXT("guard walk");
	case EState::Glancing: return TEXT("look round");
	case EState::Fighting: return TEXT("fight");
	case EState::Ordered: return TEXT("order");
	case EState::Looting: return TEXT("loot");
	case EState::Casting: return TEXT("cast");
	case EState::Suspicious: return TEXT("suspicion");
	case EState::Fleeing: return TEXT("fear");
	case EState::Dead: return TEXT("dead");
	default: return TEXT("idle");
	}
}

void AEIUnitAI::OrderMove(const FVector& Goal, bool bRun, TSharedPtr<const FEIGroupMove> Group, bool bLine)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	bOrderLine = bLine;
	if (State == EState::Dead)
	{
		return;
	}
	ActiveAttackOrder = 0;
	AiCastAttackTarget.Reset();
	++MoveOrderGeneration;
	MoveGroup = MoveTemp(Group);
	State = EState::Ordered;
	Glances.Reset();
	Target.Reset();
	// GH-353. RunTick ends a wind-up on a move. For a bow the blow's actual
	// contact tick launches the projectile and clears the pending timer.
	// A restored shot or one waiting behind a different order is detached.
	const bool bDrawingShot = !bRestoringMove && ((bBlowCommitted && ImpactIn >= 0.0f && BlowDamage.bShotFlies)
		|| (DetachedBlowIn >= 0.0f && DetachedBlowDamage.bShotFlies));
	if (bDrawingShot)
	{
		DropPendingBlow();
		ClearUICombat();
	}
	else
	{
		DetachBlow();
	}
	bSwarm = false;
	bSwarmChecked = bSwarmWaiting = false;
	bFollowMove = false;
	bFollowAction = false;
	AEIUnit* U = Unit();
	// ACC-2457ef6: game.exe's walk commands (CommandWalk 0x5d39e0, GoTo 0x5d3ae0) drop the follow leader only out of
	// danger; in danger the unit walks and follows again once the danger is over.
	if (!(U && U->bPlayerUnit && PartyInDanger(U)))
	{
		PartyLeader.Reset();
	}
	CommandedTarget.Reset();  // ACC-9bf084d: a walk order drops the commanded target
	if (U)
	{
		U->bRunning = U->OrderRuns(bRun);
	}
	RetryUntil = -1.0;
	OrderGoal = Goal;
	OrderReplans = 0;
	OrderLegs = 0;
	ProgressBest = TNumericLimits<float>::Max();
	ProgressStalled = 0.0f;
	// CL-652, game.exe RunTick 0x552300: a move order cuts a running cast (EndOrder(1)), even while stunned; no
	// spell and no payment. An attack or another cast waits behind it (the queued order).
	if (U && !bRestoringMove) U->InterruptForMove(bDrawingShot);
	DeferredMove = U && U->InAction() ? EDeferredMove::Start : EDeferredMove::None;
	if (DeferredMove == EDeferredMove::Start)
	{
		// Replacing the order ends its old walk. A moving flinch admitted only that request.
		StopMovement();
		return;
	}
	StartOrderPath();
}

void AEIUnitAI::StartOrderPath()
{
	OrderIssuedAt = GetWorld()->GetTimeSeconds();
	if (HeroOrderTrace) HeroOrderTrace->Event(*this, TEXT("order_move_before_request"));
	AEIUnit* OrderedUnit = Unit();
	const bool bReplacingGridWalk = OrderedUnit && OrderedUnit->bPlayerUnit && OnPlainMove()
		&& GetMoveStatus() == EPathFollowingStatus::Moving && EINavQuery::UsesGrid(this);
	const FVector PreviousVelocity = bReplacingGridWalk ? OrderedUnit->GetVelocity() : FVector::ZeroVector;
	const uint32 Order = MoveOrderGeneration;
	// The walk it replaces completes inside the request, aborted, and ends the state with it.
	if (MoveOrFail(OrderGoal) && GetMoveStatus() != EPathFollowingStatus::Idle)
	{
		if (State == EState::Idle) State = EState::Ordered;
		if (Order == MoveOrderGeneration && !PreviousVelocity.IsNearlyZero() && Unit() == OrderedUnit
			&& GetMoveStatus() == EPathFollowingStatus::Moving)
		{
			// The grid clears velocity when MoveToLocation aborts the old path. An accepted
			// replacement keeps the current movement sample until the next grid step.
			OrderedUnit->GetCharacterMovement()->Velocity = PreviousVelocity;
		}
		if (HeroOrderTrace) HeroOrderTrace->Event(*this, TEXT("order_move_after_request"));
	}
}

bool AEIUnitAI::GroupMemberNear() const
{
	if (!MoveGroup) return false;
	const AEIUnit* U = Unit();
	const int64 Commander = EICoopCommand::Commander(U);
	if (Commander < 0) return false;
	for (int32 I = 0; I < MoveGroup->Members.Num(); ++I)
	{
		const AEIUnit* Member = MoveGroup->Members[I].Get();
		if (!Member || Member == U || !Member->IsAlive() || Member->bScriptBlocked
			|| EICoopCommand::Commander(Member) != Commander
			|| FVector::DistSquared2D(EILogicAt(Member), EILogicAt(U)) > 600.f * 600.f) continue;
		const auto* Other = Cast<AEIUnitAI>(Member->GetController());
		if (!Other) continue;
		// The first route can fail synchronously, before later members start their orders.
		if (MoveGroup->StartingSlot != INDEX_NONE && I > MoveGroup->StartingSlot) return true;
		if (Other->MoveGroup == MoveGroup && Other->State == EState::Ordered && !Other->bFollowMove) return true;
	}
	return false;
}

bool AEIUnitAI::MoveOrFail(const FVector& InGoal)
{
	// A goal off the navmesh: its nearest navigable point (ei::play::MoveGoalSearch).
	// The grid's search relocates its goal itself, as NavGrid.find_path does.
	FVector Goal = InGoal;
	if (!EINavQuery::UsesGrid(this))
	{
		const float R = ei::play::MoveGoalSearch * 100.0f;
		FVector Spot;
		if (!EINavQuery::Project(this, Unit(), Goal, 0.0f, Spot, FVector(50.0f, 50.0f, 250.0f), this)
			&& EINavQuery::Project(this, Unit(), Goal, ei::play::MoveGoalSearch, Spot, FVector(R, R, 400.0f), this))
		{
			Goal = Spot;
			++MoveGoalsMoved;
		}
	}
	const uint32 OrderGeneration = MoveOrderGeneration;
	const int32 Replans = OrderReplans;
	const auto MoveResult = MoveToLocation(Goal, 20.0f, false, true, true, true, nullptr, true);
	if (HeroOrderTrace) HeroOrderTrace->MoveResult(*this, InGoal, Goal, MoveResult);
	// A synchronous completion callback can stop or replace this order.
	if (OrderGeneration != MoveOrderGeneration)
	{
		return false;
	}
	if (MoveResult != EPathFollowingRequestResult::Failed)
	{
		if (OrderReplans == Replans)
		{
			RetryUntil = -1.0;  // unless the walk already ended without its path (OnMoveCompleted)
		}
		return true;
	}
	// MoveToLocation can synchronously finish Invalid and queue OnMoveCompleted's
	// next-tick replan before returning Failed. Keep that exact bounded schedule.
	if (State == EState::Ordered && OrderReplans > Replans && RetryUntil >= RetryAt
		&& RetryAt > GetWorld()->GetTimeSeconds())
	{
		return false;  // queued, not an accepted path; no budget/deadline extension
	}
	// The runtime navmesh is still being built around the party (a zone's first
	// seconds): the order waits for it instead of being refused.
	if (!EINavQuery::Ready(this) && State == EState::Ordered
		&& GetWorld()->GetTimeSeconds() - OrderIssuedAt < 20.0)
	{
		RetryGoal = Goal;
		RetryAt = GetWorld()->GetTimeSeconds() + 0.25;
		RetryUntil = FMath::Max(RetryUntil, RetryAt);
		++NavNotReady;
		return false;
	}
	// The runtime navmesh rebuilds tiles around walking units, so a group's
	// path can be missing for a moment: wait while the group walks.
	if (ei::play::groupMoveRetry(GetWorld()->GetTimeSeconds(), RetryUntil, RetryAt, GroupMemberNear()))
	{
		RetryGoal = Goal;
		++GroupMoveRetries;
		return false;
	}
	FailNoPath(Goal);
	return false;
}

void AEIUnitAI::FailNoPath(const FVector& Goal)
{
	const AEIUnit* U = Unit();
	if (State == EState::Ordered && U && U->InAction())
	{
		DeferredMove = EDeferredMove::Refuse;
		RetryUntil = -1.0;
		return;
	}
	// _fail_order(NO_PATH): the order ends and the unit says so.
	State = EState::Idle;
	bOrderFailed = true;
	RetryUntil = -1.0;
	// Where the walk could not start or end: the start and goal on the unit's navmesh filter?
	bool bStartOn = false, bGoalOn = false;
	if (Unit())
	{
		FVector Spot;
		bStartOn = EINavQuery::Project(this, Unit(), Unit()->GetNavAgentLocation(), 0.0f, Spot, FVector(50.0f, 50.0f, 250.0f), this);
		bGoalOn = EINavQuery::Project(this, Unit(), Goal, 0.0f, Spot, FVector(50.0f, 50.0f, 250.0f), this);
	}
	NoPathStartOff += bStartOn ? 0 : 1;
	UE_LOG(LogTemp, Log, TEXT("EI no path: %s from %s (%s navmesh) to %s (%s)"), *GetNameSafe(Unit()), Unit() ? *EILogicAt(Unit()).ToCompactString() : TEXT("-"),
		bStartOn ? TEXT("on") : TEXT("off"), *Goal.ToCompactString(), bGoalOn ? TEXT("on") : TEXT("off"));
	++NoPathRefusals;
	UEIAudioSubsystem::Ack(Unit(), ei::acks::NO_PATH);
}

bool AEIUnitAI::FollowsOwnPartyLeader(const AEIUnit* Leader) const
{
	if (!Leader || PartyLeader.Get() != Leader) return false;
	return EICoopCommand::Commands(EICoopCommand::Commander(Leader), Unit());
}

void AEIUnitAI::OrderFollow(AEIUnit* Leader, const ei::controls::Circle& VillageCircle)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	if (State == EState::Dead || !U || !Leader || !Leader->IsAlive())
	{
		return;
	}
	if (Leader == U)
	{
		// CommandFollow 0x5d3de0 / ei-rebuild SetLeader: following itself releases the unit's leader and stores none;
		// a follow walk in progress ends, any other action runs on (PAR-f32faf8).
		PartyLeader.Reset();
		bFollowAction = false;
		if (bFollowMove && State == EState::Ordered)
		{
			StopMovement();
			State = EState::Idle;
		}
		bFollowMove = false;
		return;
	}
	MoveGroup.Reset();
	// PAR-3c9dfe4: CommandFollow (game.exe 5d3de0; ei-rebuild OnFollow -> SetLeader) resets the unit's action only when
	// it is a walk; an attack, a cast or a use (loot, theft, lever, revival) runs on, and the Follow action starts once
	// it ends (the follow tick runs only while the unit is idle). Before, the order dropped the fight target and the
	// blow in progress and stopped a loot, theft, lever use or cast at once.
	const bool bKeepsAction = State == EState::Fighting || State == EState::Looting || State == EState::Casting;
	if (!bKeepsAction)
	{
		ActiveAttackOrder = 0;
		AiCastAttackTarget.Reset();
		if (State == EState::Ordered) StopMovement();
		State = EState::Idle;
		Target.Reset();
		DetachBlow();
	}
	else
	{
		++FollowsKeptAction;
	}
	bSwarm = false;
	bFollowMove = false;
	bFollowAction = false;  // CommandFollow 0x5d3de0 only names the leader; the motivation starts the action
	PartyLeader = Leader;
	FollowCircle = VillageCircle;
	FollowCounter = 8;  // the first check on the next AI tick
	FollowIn = 0.0f;
}

void AEIUnitAI::LimitOrderToCircle(const ei::controls::Circle& Circle, TFunction<bool(const FVector&)> Corridor)
{
	OrderCircle = Circle;
	OrderCorridor = Circle.r > 0.0f ? MoveTemp(Corridor) : TFunction<bool(const FVector&)>();
	OrderCircleGeneration = MoveOrderGeneration;
}

void AEIUnitAI::PadWalkTick(AEIUnit* U)
{
	// PadField._direct_move: `near := u.pos.distance_to(_goal) < 1.6` re-issues the walk at once. Once a logic tick at
	// most: a goal shortened by a wall can itself lie within 1.6 m.
	if (!U || !StickWalking() || FVector::DistSquared2D(EILogicAt(U), PadWalkGoal) >= FMath::Square(160.0)) return;
	const double Now = GetWorld()->GetTimeSeconds();
	if (PadWalkAimedAt >= 0.0 && Now - PadWalkAimedAt < ei::play::LogicTick) return;
	PadWalkAimedAt = Now;
	FVector Goal;
	AEIPlayerController::IssuePadWalk(U, PadWalkDirection, Goal);
}

void AEIUnitAI::OrderCircleTick(AEIUnit* U)
{
	// GameUnit._outside_village_move on a move order: the clamped destination is inside, but a detour round an
	// obstacle may lead out; the step that leaves the circle (and does not walk back in) ends the order
	// (Port audit AUD-d088680). Another order since the circle was set (its generation) carries none.
	if (OrderCircle.r <= 0.0f || OrderCircleGeneration != MoveOrderGeneration || State != EState::Ordered || bFollowMove
		|| ActiveAttackOrder != 0 || GetMoveStatus() != EPathFollowingStatus::Moving || U->GetVelocity().SizeSquared2D() < 1.0)
	{
		return;
	}
	const FVector Here = EILogicAt(U), Next = Here + U->GetVelocity() * ei::play::LogicTick;
	if (!ei::controls::outsideCircle(OrderCircle, float(Here.X) / 100.0f, -float(Here.Y) / 100.0f, float(Next.X) / 100.0f, -float(Next.Y) / 100.0f)
		|| (OrderCorridor && OrderCorridor(Next)))
	{
		return;
	}
	StopMovement();
	State = EState::Idle;
	bSwarm = false;
	OrderCircle = ei::controls::Circle();
	OrderCorridor.Reset();
	++VillageMoveStops;
	bOrderFailed = true;
	UEIAudioSubsystem::Ack(U, ei::acks::NO_PATH);
}

void AEIUnitAI::FollowWalk(const FVector& To, double Limit)
{
	// A new request ends the walk it replaces, and that walk's completion clears
	// whatever follow state is showing. The goal is published after it: _follow_tick
	// measures from order.walk, so a lost goal would set a new one every other tick.
	bFollowMove = false;
	State = EState::Idle;
	Unit()->bRunning = Unit()->bGaitRun;  // a party unit follows at its gait
	++PartyFollowWalks;
	// unit.gd _follow_walk: the grid route keeps to the walk's budget; a longer way round is no follow walk.
	if (EINavQuery::UsesGrid(this)) GridLimit = Limit;
	if (MoveToLocation(To, 20.0f, false, true, true, true, nullptr, true) == EPathFollowingRequestResult::RequestSuccessful)
	{
		State = EState::Ordered;
		bFollowMove = true;
		FollowGoal = To;
	}
}

void AEIUnitAI::PartyFollowTick()
{
	AEIUnit* U = Unit();
	AEIUnit* L = PartyLeader.Get();
	if (!U || !L || !L->IsAlive())
	{
		PartyLeader.Reset();
		bFollowAction = false;
		if (bFollowMove && State == EState::Ordered)
		{
			StopMovement();
			State = EState::Idle;
		}
		bFollowMove = false;
		return;
	}
	// follow_engage: a party leader's plain move suppresses the follower's
	// engagement. An NPC's scripted walk does not.
	const AEIUnitAI* LAI = Cast<AEIUnitAI>(L->GetController());
	if (U->bAggressive && !(L->bPlayerUnit && LAI && LAI->OnPlainMove()))
	{
		AEIUnit* T = PartyTarget();
		if (!T)
		{
			T = PartyCallTarget();
		}
		if (T)
		{
			++PartyFollowEngages;
			StopPartyOnEngage(T);
			UEIAudioSubsystem::Ack(U, ei::acks::DECIDE_TO_ATTACK);
			if (State == EState::Ordered)
			{
				StopMovement();
			}
			bFollowMove = false;
			Fight(T);  // the follow order stays; it resumes once the fight is over
			return;
		}
	}
	// _outside_village_move on a follow order: the step out of the circle fails the order.
	if (FollowCircle.r > 0.0f && State == EState::Ordered && bFollowMove)
	{
		const FVector Here = EILogicAt(U), Next = Here + U->GetVelocity() * ei::play::LogicTick;
		if (ei::controls::outsideCircle(FollowCircle, float(Here.X) / 100.0f, -float(Here.Y) / 100.0f, float(Next.X) / 100.0f, -float(Next.Y) / 100.0f))
		{
			StopMovement();
			State = EState::Idle;
			bFollowMove = false;
			PartyLeader.Reset();
			++VillageFollowStops;
			bOrderFailed = true;
			UEIAudioSubsystem::Ack(U, ei::acks::NO_PATH);
			return;
		}
	}
	// ACC-2457ef6: the Player motivation (0x5d4c32) starts the Follow action only while the party is out of danger;
	// one already running keeps on. The engage check above is UpdateCombat's and runs either way.
	if (!bFollowAction)
	{
		if (PartyInDanger(U)) return;
		bFollowAction = true;
	}
	// _follow_tick: the check runs once the counter reaches 8.
	if (FollowCounter++ < 8)
	{
		return;
	}
	const ei::play::Tuning& Tn = ei::play::tuning();
	const FVector Pos = EILogicAt(U), LPos = EILogicAt(L);
	const float D = float(FVector::Dist(Pos, LPos)) / 100.0f;
	const FVector Goal = State == EState::Ordered && bFollowMove ? FollowGoal : Pos;
	const FVector LVel = L->GetVelocity();
	const auto XY=[](const FVector& P) { return ei::Vec2{float(P.X/100),float(P.Y/100)}; };
	// AUD-dd3f833: game.exe 5d6f90 and unit.gd follow_walking take the walking branch for the leader's move order (a
	// move, or a follow's walk), not its speed: a leader turning on the spot before its route, or held on a paused
	// one, is still walking. A leader without the AI (direct motion) is judged by its velocity.
	++FollowDecisions;
	if (LAI ? LAI->State == EState::Ordered : LVel.Size2D() > 10.0f)
	{
		++FollowWalkingDecisions;
		ei::partyfollow::Prediction Prediction;
		bool bPredicted = LAI && EIPartyFollowPath::Sample(*LAI,Prediction);
		if (!bPredicted && LVel.Size2D() <= 10.0f)
		{
			// future_pos: where the leader stands while it has no route to forecast.
			Prediction.fill(XY(LPos));
			bPredicted = true;
		}
		if (bPredicted)
		{
			const auto Choice=ei::partyfollow::walking(XY(Pos),XY(LPos),XY(Goal),D,
				Tn.followMinDist,Tn.followMaxDist,Prediction);
			const auto At=[&](ei::Vec2 P) { return FVector(P.x*100.0,P.y*100.0,LPos.Z); };
			if (Choice.kind==ei::partyfollow::Kind::Lead)
			{
				FollowWalk(At(Choice.goal), Choice.limit); FollowCounter=6;
			}
			else if (Choice.kind==ei::partyfollow::Kind::Aside)
			{
				auto Try=[&](ei::Vec2 P,float Limit)
				{
					const FVector To=At(P);
					const UPathFollowingComponent* PFC=GetPathFollowingComponent();
					const bool bGridWalk=EINavQuery::UsesGrid(this);
					// Keep an already valid identical move rather than repeatedly
					// aborting/reordering a stationary P40 (route-end prediction).
					if (State==EState::Ordered && bFollowMove && PFC &&
						PFC->GetStatus()==EPathFollowingStatus::Moving && PFC->HasValidPath() &&
						FVector::DistSquared2D(FollowGoal,To)<=1.0 &&
						(bGridWalk || EIPartyFollowPath::Admit(*PFC->GetPath(),To,Limit))) return true;
					const FNavPathSharedPtr Path=EIPartyFollowPath::Plan(*this,To,Limit);
					if (!Path.IsValid()) return false;
					// Finish the previous native callback before publishing the new
					// follow state. Submit the very path admitted above, no replanner.
					bFollowMove=false; State=EState::Idle; StopMovement();
					FAIMoveRequest Request(To);
					Request.SetUsePathfinding(true); Request.SetAllowPartialPath(false);
					Request.SetAcceptanceRadius(20); Request.SetReachTestIncludesAgentRadius(false);
					Request.SetReachTestIncludesGoalRadius(false);
					// The motor plans the admitted route again from the same place (_follow_walk).
					if (bGridWalk) GridLimit=Limit;
					if (!(bGridWalk ? MoveTo(Request).Code!=EPathFollowingRequestResult::Failed : RequestMove(Request,Path).IsValid())) return false;
					State=EState::Ordered; bFollowMove=true; FollowGoal=To;
					U->bRunning=U->bGaitRun; ++PartyFollowWalks;
					return true;
				};
				if (Try(Choice.goal,Choice.limit) ||
					(Choice.allowFallback && Try(Choice.fallback,Choice.fallbackLimit))) FollowCounter=6;
			}
			return;
		}
		// Keep the existing lead-only behavior for external/direct movement
		// with no supported native route. Never invent a velocity-only sidestep.
		const FVector P5 = LPos + LVel * (5.0f * ei::play::LogicTick);
		const float E = float(FVector::Dist2D(Pos, P5)) / 100.0f;
		if ((E >= D || E >= Tn.followMinDist) && FVector::Dist2D(P5, Goal) / 100.0f > Tn.followMaxDist)
		{
			FollowWalk(P5, 3.0 * D + 10.0);
			FollowCounter = 6;
		}
		return;
	}

	switch (ei::play::followStep(D, float(FVector::Dist2D(Goal, LPos)) / 100.0f))
	{
	case ei::play::FollowStep::Stop:
		if (State == EState::Ordered && bFollowMove)
		{
			StopMovement();
			State = EState::Idle;
		}
		bFollowMove = false;
		break;
	case ei::play::FollowStep::Walk:
		FollowWalk(LPos, 3.0 * D + 10.0);
		FollowCounter = 0;
		break;
	default:
		break;
	}
}

bool AEIUnitAI::FollowersFar(float K) const
{
	const AEIUnit* U = Unit();
	for (TActorIterator<AEIUnitAI> It(GetWorld()); It; ++It)
	{
		const AEIUnit* F = It->Unit();
		if (*It != this && F && F->IsAlive() && It->FollowsOwnPartyLeader(U)
			&& ei::play::followerFar(float(FVector::Dist(EILogicAt(F), EILogicAt(U))) / 100.0f, K))
		{
			return true;
		}
	}
	return false;
}

bool AEIUnitAI::PartyInDanger(const AEIUnit* Member)
{
	const int64 Owner = EICoopCommand::Commander(Member);
	if (Owner < 0) return false;
	return InDangerAmong(Member->GetWorld(), [Owner](const AEIUnit* P) { return EICoopCommand::Commands(Owner, P); });
}

bool AEIUnitAI::InDangerAmong(UWorld* World, TFunctionRef<bool(const AEIUnit*)> InParty)
{
	if (!World) return false;
	for (TActorIterator<AEIUnitAI> It(World); It; ++It)
	{
		const AEIUnit* U = It->Unit();
		if (!U || !U->IsAlive()) continue;
		if (InParty(U))
		{
			// UnitServer::IsFighting includes offensive spell orders, even
			// a cast aimed at a point with no current attack target.
			if (It->IsCasting() && It->HostileAct()) return true;
			const AEIUnit* Aim = It->State == EState::Fighting ? It->CurrentTarget() : nullptr;
			if (Aim && Aim->IsAlive()) return true;  // 0x54b580: an attack order on a living target
			continue;
		}
		// A unit hostile to the party unit with its aggression on it, from that unit's nearby list.
		const AEIUnit* T = It->CurrentTarget();
		if (T && T->IsAlive() && InParty(T) && It->IsHostile(T)
			&& ei::play::dangerReach(float(FVector::Dist(EILogicAt(U), EILogicAt(T))) / 100.0f,
				T->SightCm() * T->SightFactor() / 100.0f, T->HearingRange()))
		{
			return true;
		}
	}
	return false;
}

void AEIUnitAI::OrderSwarm(const FVector& Goal, const FVector& Point, bool bRun, int32 Aim)
{
	OrderMove(Goal, bRun);
	if (State == EState::Ordered)
	{
		bSwarm = true;
		SwarmPoint = Point;
		SwarmAim = Aim >= 0 && Aim < 6 ? Aim : -1;
		SwarmIn = 0.0f;
	}
}

void AEIUnitAI::ScriptStop()
{
	if (State == EState::Dead)
	{
		return;
	}
	ActiveAttackOrder = 0;
	AiCastAttackTarget.Reset();
	++ScriptStops;
	++MoveOrderGeneration;
	DeferredMove = EDeferredMove::None;
	RetryUntil = -1.0;
	State = EState::Idle;
	Glances.Reset();
	Target.Reset();
	DetachBlow();
	StopMovement();
}

void AEIUnitAI::OnGridDisplaced()
{
	// The mechanism interrupts a cast that has not paid. Paid effects are
	// already scheduled in the spell subsystem; phase two is NPC recovery.
	if (State == EState::Casting && CastPhase < 2)
	{
		State = EState::Idle;
		CastPhase = 0;
		CastTarget.Reset();
		CastSpell.Reset();
		CastItem.Reset();
		bHostileCast = bCastInPlace = bCastNotified = bCastRequiresKnownSpell = false;
		bAiCast = bCastThen = bCalmLookKept = false;
		CalmLookKept.Reset();
		AiChooseTick = -1;
		if (AEIUnit* U = Unit()) U->bRunning = false;
	}
	StopMovement();
}

bool AEIUnitAI::ScriptResetTarget(bool bKeepOrdersWithoutLogic)
{
	// AIBrain::ResetBehaviour clears perception before looking up the
	// current alarm slot, including on party units without descriptors.
	ForgetNoticed();
	RestoreSuspicion(FEISavedSuspicion{});
	AEIUnit* U = Unit();
	const bool bAlive = U && U->IsAlive() && State != EState::Dead;
	const bool bHasLogic = bAlive && !U->bPlayerUnit && Logics.IsValidIndex(LogicIdx);
	if (!bHasLogic && bKeepOrdersWithoutLogic) return false;
	ScriptStop();
	if (!bAlive)
	{
		return false;
	}
	PartyLeader.Reset();
	bFollowMove = false;
	if (!bHasLogic)
	{
		return false;
	}
	// Native 5d7c30 reuses the selected descriptor and its alarm index.
	const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	FVector AlarmAt = Net ? Net->AlarmPoint(LogicIdx) : FVector::ZeroVector;
	AlarmAt.Z = EILogicAt(U).Z;
	bScriptCalm = false;
	ScriptPoint = FVector::ZeroVector;
	ScriptStay = -1.0f;
	FollowTarget.Reset();
	SwitchLogic(LogicIdx, AlarmAt);
	return true;
}

void AEIUnitAI::ScriptCalm(int32 Model, const FVector& Point, float Radius, float InStay, AEIUnit* Leader)
{
	if (State == EState::Dead)
	{
		return;
	}
	Configure(Model, Radius, Point, nullptr);
	ScriptStay = InStay;
	bScriptCalm = true;
	ScriptPoint = Point;
	FollowTarget = Leader;
	if ((Model == 1 || Model == 2 || Model == 3) && (IsOrdered() || IsCasting())) return;
	if (State != EState::Fighting && State != EState::Fleeing)
	{
		StopMovement();
		Glances.Reset();
		State = EState::Idle;
		RetryIn = 0.0f;
	}
}

void AEIUnitAI::OrderAttack(AEIUnit* NewTarget, int32 Aim, bool bRun)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	if (U && NewTarget && NewTarget != U && NewTarget->IsAlive()
		&& ei::play::cannotReachHigh(NewTarget->MoveClass(), NewTarget->Stats.Altitude, U->Stats.HeldWeaponType))
	{
		// unit.gd attack: a flier out of reach; the order is dropped (0xc).
		++TooHighRefusals;
		UEIAudioSubsystem::Ack(U, ei::acks::TOO_HIGH);
		return;
	}
	if (State != EState::Dead && NewTarget && NewTarget->IsAlive())
	{
		// ACC-2457ef6: the original PlayerMode keeps its leader through attack, use and cast orders (unit_ai_modes.cpp CommandAttack/CommandUse/CommandCast); the unit follows again once idle.
		if (!U || !U->bPlayerUnit) PartyLeader.Reset();
		bFollowMove = false;
		ActiveAttackOrder = ++AttackOrderSequence;
		AiCastAttackTarget.Reset();
		if (U && U->bPlayerUnit) CommandedTarget = NewTarget;  // ACC-9bf084d: CommandAttack 0x5d3c30 keeps it
		Fight(NewTarget);
		// GitHub #257: the original starts the queued attack before the wanted posture (UpdateOrders), and
		// ChangeMoveMode builds no transition under an attack, so a stance ordered in the same pause is taken
		// at once. A cross begun at this moment has shown no frame; it is dropped.
		if (U) U->DropUnshownCross();
		ChaseGoal.Reset();  // unit.gd command: a new order drops the old walk, also a repeat of the same attack
		StrikeAim = Aim >= 0 && Aim < 6 ? Aim : -1;
		bAttackRun = bRun;
		if (U)
		{
			U->bRunning |= bRun && U->Stance == ei::play::StanceStand;
		}
	}
}

float AEIUnitAI::LootReachTo(const AEIUnit* Corpse) const
{
	return ei::play::lootReach(Unit()->BodyRadius() / 100.0f, Corpse->BodyRadius() / 100.0f) * 100.0f;
}

int64 AEIUnitAI::UseObjectKey(const FVector& At) const
{
	const AEILever* Lever = UseTarget.Get();
	return Lever && FVector::DistSquared2D(EILogicAt(Lever), At) < 1.0 ? Lever->Nid : -1;
}

float AEIUnitAI::UseReachTo(const AEILever* Lever) const
{
	// _interact_reach: own use radius (figure radius + 0.05 m) + the object's radius - 0.1 m. The use radius is the
	// figure's, apart from the movement radius: a party unit's extra 0.2 m does not enter it (Port audit AUD-364895b).
	return Unit()->UseRadius() * 100.0f + Lever->UseRadius() - 10.0f;
}

void AEIUnitAI::StopWalkForInteraction()
{
	// StopMovement completes the old request synchronously. Its callback
	// must run before the new interaction publishes an approach or use phase.
	DeferredMove = EDeferredMove::None;
	RetryUntil = -1.0;
	State = EState::Idle;
	StopMovement();
}

void AEIUnitAI::StopPartyOnEngage(const AEIUnit* Engaged)
{
	AEIUnit* U = Unit();
	// The commanded target's engage returns before the party loop (0x5d4170's first branch).
	if (!U || !U->bPlayerUnit || (Engaged && Engaged == CommandedTarget.Get()) || PartyInDanger(U)) return;
	const int64 Seat = EICoopCommand::Commander(U);
	TArray<AEIUnitAI*> Party;
	for (TActorIterator<AEIUnitAI> It(GetWorld()); It; ++It)
	{
		const AEIUnit* M = It->Unit();
		if (*It != this && M && M->IsAlive() && EICoopCommand::Commands(Seat, M)) Party.Add(*It);
	}
	// 0x5d4600: the engaging unit's follow group, its leaders up the chain, then (repeated until nothing joins)
	// every unit of the owner whose leader is in the group. A unit walking on an order of its own has no leader.
	TSet<const AEIUnit*> Group{U};
	for (const AEIUnit* L = PartyLeader.Get(); L && !Group.Contains(L);)
	{
		Group.Add(L);
		const AEIUnitAI* LeaderAI = Cast<AEIUnitAI>(L->GetController());
		L = LeaderAI ? LeaderAI->PartyLeaderUnit() : nullptr;
	}
	for (bool bJoined = true; bJoined;)
	{
		bJoined = false;
		for (AEIUnitAI* M : Party)
		{
			if (!Group.Contains(M->Unit()) && M->PartyLeaderUnit() && Group.Contains(M->PartyLeaderUnit()))
			{
				Group.Add(M->Unit());
				bJoined = true;
			}
		}
	}
	for (AEIUnitAI* It : Party)
	{
		if (!Group.Contains(It->Unit())) continue;
		// The brain's action reset to none, unless it attacks (3) or uses or casts (4); fear is not the Player's.
		const bool bFollowing = It->State == EState::Idle && It->PartyLeader.IsValid() && It->bFollowAction;
		if (It->State != EState::Ordered && !bFollowing) continue;
		It->StopWalkForInteraction();
		It->bFollowMove = It->bFollowAction = false;
		It->bSwarm = It->bSwarmChecked = It->bSwarmWaiting = false;
		It->MoveGroup.Reset();
		++It->PartyEngageStops;
	}
}

void AEIUnitAI::BeginLeverUse(AEILever* Lever, bool bRunning)
{
	StopWalkForInteraction();
	State = EState::Looting;
	bStealing = false;
	bReviving = false;
	Glances.Reset();
	Target.Reset();
	DetachBlow();
	LootTarget.Reset();
	UseTarget = Lever;
	LootPhase = 0;
	Unit()->bRunning = bRunning;
}

bool AEIUnitAI::FindLeverUseSpot(const AEILever* Lever)
{
	bUseSpot = false;
	const AEIUnit* U = Unit();
	if (!Lever || !U) return true;
	TArray<FVector> Spots;
	const TArray<FVector> All = Lever->UseSpots(U->UseRadius());
	for (const FVector& Spot : All)
	{
		FVector Open;
		if (EINavQuery::Project(this, U, Spot, 0.0f, Open, FVector(20.0, 20.0, 400.0), this)) Spots.Add(Spot);
	}
	if (ei::play::useSpotsFallBack(All.Num(), Spots.Num()))
	{
		++UseSpotFallbacks;
		return true;
	}
	if (Spots.IsEmpty()) return true;
	// CL-683: a unit already within reach of an open spot uses it from there (PlanAction plans within 0.2 m). The
	// path search from a spot to itself finds no route, which failed the order of a unit standing on its spot.
	for (const FVector& Spot : Spots)
	{
		if (FVector::Dist2D(EILogicAt(U), Spot) <= ei::play::UseSpotReach * 100.0f)
		{
			UseSpot = FVector(Spot.X, Spot.Y, EILogicAt(U).Z);
			bUseSpot = true;
			return true;
		}
	}
	int32 Best = MAX_int32;
	double BestLength = 1e30;
	for (const FVector& Spot : Spots)
	{
		EINavQuery::FPathOptions Options;
		EINavQuery::FPath Path;
		if (!EINavQuery::FindPath(this, U, EILogicAt(U), Spot, Options, Path)) continue;
		// The path must end within 0.2 m of the spot (the grid moves an unreachable goal; Recast may end short).
		if (Path.bPartial || FVector::Dist2D(Path.End, Spot) >= ei::play::UseSpotReach * 100.0f) continue;
		const int32 Cost = Path.TurnCost >= 0 ? Path.TurnCost : 0;
		if (Cost > Best || (Cost == Best && Path.LengthM >= BestLength)) continue;
		Best = Cost;
		BestLength = Path.LengthM;
		UseSpot = FVector(Spot.X, Spot.Y, EILogicAt(U).Z);
		bUseSpot = true;
	}
	return bUseSpot;
}

void AEIUnitAI::OrderUseLever(AEILever* Lever, bool bRun)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	if (State == EState::Dead || !U || !Lever || !Lever->IsUsable())
	{
		return;
	}
	if (State == EState::Looting && UseTarget.Get() == Lever)
	{
		U->bRunning |= bRun;
		return;
	}
	BeginLeverUse(Lever, U->OrderRuns(bRun));
	// PAR-c087c61: a lever with use spots is used only from one the unit can reach (game.exe FindUseSpot): it walks
	// there; none reachable, and the order fails ("no path"), as from the far side of a one-sided gate.
	if (!FindLeverUseSpot(Lever))
	{
		++UseSpotFails;
		UseTarget.Reset();
		FailNoPath(EILogicAt(Lever));
		return;
	}
	if (bUseSpot)
	{
		if (FVector::Dist2D(EILogicAt(U), UseSpot) <= ei::play::UseSpotReach * 100.0f)
		{
			LootPhase = 1;
			return;
		}
		if (MoveToLocation(UseSpot, ei::play::UseSpotReach * 100.0f * 0.5f, false, true, true, true, nullptr, true)
			== EPathFollowingRequestResult::Failed)
		{
			++LeverWalksGaveUp;
			UseTarget.Reset();
			FailNoPath(UseSpot);
		}
		return;
	}
	// _check_interactions uses the object as soon as the unit is inside the reach.
	const bool bGrid = EINavQuery::UsesGrid(this);
	const float Stop = FMath::Max(30.0f, UseReachTo(Lever) - (bGrid ? 1.0f : 10.0f));
	if (FVector::Dist2D(EILogicAt(U), EILogicAt(Lever)) <= Stop)
	{
		LootPhase = 1;
		return;
	}
	// The grid walks to the object itself with its footprint lifted (find_object_path).
	// The object's collision cuts a hole in the navmesh: walk to the navigable
	// point nearest it (ei::play::useApproachSearch) rather than into the hole.
	FVector Goal = EILogicAt(Lever);
	float Accept = Stop;
	if (bGrid)
	{
		GridObject = Lever->Nid;
	}
	else
	{
		const float Search = ei::play::useApproachSearch(UseReachTo(Lever) / 100.0f) * 100.0f;
		FVector Spot;
		if (EINavQuery::Project(this, U, Goal, Search / 100.0f, Spot, FVector(Search, Search, 400.0f), this))
		{
			Goal = Spot;
			Accept = FMath::Min(Stop, FMath::Max(30.0f, float(FVector::Dist2D(Goal, EILogicAt(Lever))) - 10.0f));
			++UseApproachPoints;
		}
	}
	if (MoveToLocation(Goal, Accept, false, true, true, true, nullptr, true) == EPathFollowingRequestResult::Failed)
	{
		// _use_lever: no path to the object ends the order with "no path".
		++LeverWalksGaveUp;
		LeverGaveUpCm = float(FVector::Dist2D(EILogicAt(U), EILogicAt(Lever)));
		LeverReachCm = UseReachTo(Lever);
		UseTarget.Reset();
		FailNoPath(Goal);
	}
}

float AEIUnitAI::LootApproachRadius(const AEIUnit* Corpse) const
{
	const AEIUnit* U = Unit();
	if (!U || !Corpse) return 0.0f;
	const float Reach = CorpseLootReachCm(*U, *Corpse);
	// Keep the minimum approach buffer inside reach for small figures too.
	return FMath::Min(FMath::Max(30.0f, Reach - 10.0f), Reach - 1.0f);
}

void AEIUnitAI::OrderLoot(AEIUnit* Corpse, bool bRun)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	if (State == EState::Dead || !U || !Corpse || !Corpse->IsLootable())
	{
		return;
	}
	// ACC-2457ef6: the original PlayerMode keeps its leader through attack, use and cast orders (unit_ai_modes.cpp CommandAttack/CommandUse/CommandCast); the unit follows again once idle.
	if (!U || !U->bPlayerUnit) PartyLeader.Reset();
	bFollowMove = false;
	if (State == EState::Looting && LootTarget.Get() == Corpse)
	{
		U->bRunning |= bRun;  // a second click upgrades the walk, the pickup is not restarted
		return;
	}
	StopWalkForInteraction();
	++LootOrders;
	State = EState::Looting;
	bStealing = false;
	bReviving = false;
	UseTarget.Reset();
	Glances.Reset();
	Target.Reset();
	DetachBlow();
	LootTarget = Corpse;
	LootPhase = 0;
	U->bRunning = U->OrderRuns(bRun);
	// Session "loot": once actually within reach, use the corpse in place.
	if (FVector::Dist2D(EILogicAt(U), EILogicAt(Corpse)) < CorpseLootReachCm(*U, *Corpse))
	{
		LootPhase = 1;
		return;
	}
	MoveToLocation(EILogicAt(Corpse), LootApproachRadius(Corpse), false, true, true, true, nullptr, true);
}

void AEIUnitAI::OrderCast(const FString& Spell, AEIUnit* CastOn, const FVector& Point, const FString& Item, bool bInPlace, bool bRequireKnownSpell, int32 ItemSlot)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (State == EState::Dead || !U || !U->IsAlive() || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		return;
	}
	const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*Spell));
	if (!P.proto)
	{
		return;
	}
	// _do_cast: a feebleminded unit refuses ("Can't cast spells"); a potion
	// (quick item 8) is still drunk.
	if (U->CannotCast() && !(!Item.IsEmpty() && ei::shops::quickKind(*Data->Game().db, TCHAR_TO_UTF8(*Item)) == 8))
	{
		// PAR-b7b2d32: MayCast refuses a unit flagged NoCasting (Feeblemind) and TellParty says SpellTooComplex
		// (ei-rebuild combat_orders.cpp:44-52, :181-184); NoMana 0x0F is only the cast without stamina.
		++CastRefusals;
		CastRefusalAck = ei::acks::SPELL_TOO_COMPLEX;
		UEIAudioSubsystem::Ack(U, ei::acks::SPELL_TOO_COMPLEX);
		return;
	}
	ActiveAttackOrder = 0;
	AiCastAttackTarget.Reset();
	// ACC-2457ef6: the original PlayerMode keeps its leader through attack, use and cast orders (unit_ai_modes.cpp CommandAttack/CommandUse/CommandCast); the unit follows again once idle.
	if (!U || !U->bPlayerUnit) PartyLeader.Reset();
	bFollowMove = false;
	Glances.Reset();
	Target.Reset();
	DetachBlow();
	LootTarget.Reset();
	UseTarget.Reset();
	bStealing = false;
	bReviving = false;
	StopMovement();
	// The chooser attaches a new continuation only after this order is accepted.
	bAiCast = bCastThen = bCalmLookKept = false;
	CalmLookKept.Reset();
	++CastOrders;
	State = EState::Casting;
	CastSpell = Spell;
	bCastInPlace = bInPlace;
	bHostileCast = ei::music::hostileCast(P.code);
	CastItem = Item;
	CastItemSlot = ItemSlot;
	bCastRequiresKnownSpell = bRequireKnownSpell;
	CastTarget = CastOn;
	CastPoint = CastOn ? EILogicAt(CastOn) : Point;
	CastRange = float(P.range) * 100.0f;
	CastPhase = 0;
	// GameUnit.command: "can't cast" when the stamina is short (said once), else the cast acknowledgement.
	bCastNotified = Item.IsEmpty() && U->Mana < ei::spells::castCost(P.mana, U->Stats.Intel, U->bPlayerUnit);
	if (bCastNotified && bInPlace && CastOn == U && U->bPlayerUnit)
	{
		// Game.direct_cast releases a held walk for a self-cast waiting on stamina.
		U->StopDirectSteering();
		U->GetCharacterMovement()->StopMovementImmediately();
		EICoopCommand::HoldSelfCast(*U);
	}
	UEIAudioSubsystem::Ack(U, bCastNotified ? ei::acks::CANT_CAST : ei::acks::CAST);
}

void AEIUnitAI::CastTick(float DeltaSeconds)
{
	++CastTicks;
	AEIUnit* U = Unit();
	if (CastPhase == 2)
	{
		// An AI cast is over once its clip is: the unit goes back to what it did.
		if (!U->InAction())
		{
			AiCastDone(false);
		}
		return;
	}
	// Paid casts finish above. Before approaching, turning or spending, apply
	// the same party knowledge rule as an attack (unit.gd _do_cast).
	if (AEIUnit* T = CastTarget.Get(); T && T->IsAlive() && !PartyKnows(T))
	{
		++CastsLost;
		++PartyTargetsLost;
		StopMovement();
		U->bRunning = false;
		CastTarget.Reset();
		CastItem.Reset();
		State = EState::Idle;
		UEIAudioSubsystem::Ack(U, ei::acks::NO_TARGET);
		if (bAiCast) AiCastDone(false);
		return;
	}
	if (bAiCast && AiCastFrom == EAiFrom::Fight && CastPhase == 0 && !U->CannotCast() && LogicTick() != AiChooseTick)
	{
		// rechoose: while an AI cast order runs, once per logic tick.
		AiChooseTick = LogicTick();
		if (AiChoose(EAiFrom::Fight))
		{
			return;
		}
	}
	AEIUnit* T = CastTarget.Get();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if ((!CastTarget.IsExplicitlyNull() && (!T || !T->IsAlive())) || !Data || !Data->IsOpen() || !Data->Game().db)
	{
		++CastsLost;
		StopMovement();
		State = EState::Idle;
		if (bAiCast)
		{
			AiCastDone(false);
		}
		return;
	}
	// Only the player's learned spell orders depend on the current loadout.
	// Aiming a wand or potion and scripted/AI magic have their own admission.
	const bool bLostKnownSpell = bCastRequiresKnownSpell && !U->CanUseSpell(CastSpell);
	const bool bBlockedByFeeblemind = U->CannotCast() &&
		(CastItem.IsEmpty() || ei::shops::quickKind(*Data->Game().db, TCHAR_TO_UTF8(*CastItem)) != 8);
	if (bLostKnownSpell || bBlockedByFeeblemind)
	{
		StopMovement();
		U->bRunning = false;
		State = EState::Idle;
		CastTarget.Reset();
		CastItem.Reset();
		if (bLostKnownSpell)
		{
			++CastsLost;
		}
		else
		{
			++CastRefusals;
			CastRefusalAck = ei::acks::SPELL_TOO_COMPLEX;  // PAR-b7b2d32, as the order's refusal
			UEIAudioSubsystem::Ack(U, ei::acks::SPELL_TOO_COMPLEX);
		}
		if (bAiCast) AiCastDone(false);
		return;
	}
	const FVector At = T ? EILogicAt(T) : CastPoint;
    // Direct casts never commandeer movement, including a target that moved
    // away while the request waited for the current clip or turn to finish.
    if(ei::direct::inPlaceOutOfRange(bCastInPlace,float(FVector::Dist2D(EILogicAt(U),At)),CastRange))
    {
        ++CastRefusals; StopMovement(); U->bRunning=false;
        CastTarget.Reset(); CastItem.Reset(); State=EState::Idle;
        UEIAudioSubsystem::Ack(U,ei::acks::CANT_CAST);
        return;
    }
	if (CastPhase == 0)
	{
		// Check a traced NPC spell's sight once in range (GH-303). Both approaches use
		// the same path and gait, including a change of gait while the path is active.
		const bool bOutOfRange = FVector::Dist2D(EILogicAt(U), At) > CastRange;
		const bool bBlocked = !bOutOfRange && !U->bPlayerUnit && !CastSightClear(CastSpell, T, At);
		if (bOutOfRange || bBlocked)
		{
			if (bBlocked) ++SightBlockedCasts;
			const bool bStartPath = GetMoveStatus() == EPathFollowingStatus::Idle;
			if (!U->bPlayerUnit)
			{
				// GH-368. Walk to a friend chosen in calm_tick until an enemy is noticed.
				// Diplomacy can make different sides friendly. Keep the party's chosen gait.
				const bool bWalk = bAiCast && AiCastFrom == EAiFrom::Calm && T && U->RelationToSide(T->Side) == 0
					&& !IsAlert() && !HasNoticedHostile();
				const bool bRun = !bWalk;
				if (bStartPath || U->bRunning != bRun)
				{
					U->bRunning = bRun;
					U->UpdateLocomotionSpeed(false);
				}
			}
			if (bStartPath)
			{
				// Follow the whole path and check range above. A 3D acceptance
				// radius equal to the spell range can brake short on a slope.
				const float Accept = CastWalkAccept;
				const EPathFollowingRequestResult::Type R = T ? MoveToActor(T, Accept, false, true, true, nullptr, true)
					: MoveToLocation(At, Accept, false, true, true, true, nullptr, true);
				if (bBlocked && R != EPathFollowingRequestResult::RequestSuccessful)
				{
					CastFoundNoWay();
				}
				else if (R == EPathFollowingRequestResult::Failed)
				{
					++CastNoPath;
					bOrderFailed = true;
					UEIAudioSubsystem::Ack(U, ei::acks::NO_PATH);
					State = EState::Idle;
					if (bAiCast) AiCastDone(true);
				}
			}
			return;
		}
		StopMovement();
		CastPhase = 1;
	}
	if (U->InAction())
	{
		return;
	}
    if(bCastInPlace && U->Stance!=ei::play::StanceStand)
    {
        if(!U->SetStance(ei::play::StanceStand))
        {
            ++CastRefusals; State=EState::Idle;
            UEIAudioSubsystem::Ack(U,ei::acks::CANT_CAST);
        }
        return;
    }
	// Humanoid casts are authored standing or kneeling. Finish the prone
	// transition before turning, spending stamina, or starting the spell.
	if (U->NeedsCastPosture())
	{
		if (!U->SetStance(ei::play::StanceKneel))
		{
			++CastRefusals;
			UEIAudioSubsystem::Ack(U, ei::acks::CANT_CAST);
			State = EState::Idle;
			if (bAiCast) AiCastDone(false);
		}
		return;
	}
	// _do_cast: elif _update_pose(): return. An alert unit still relaxed crosses to its combat stance and casts in it:
	// a mage who noticed the hero cast at once in her calm clip, 0.8 s early (zone_gz8g_orc_mage).
	if (U->StandingCrossDue(U->GetVelocity().Size2D()))
	{
		return;
	}
	// Self-casting has no direction: the facing stays.
	if (T != U)
	{
		const FVector To = At - EILogicAt(U);
		FRotator R = U->GetActorRotation();
		R.Yaw = FMath::FixedTurn(R.Yaw, To.Rotation().Yaw, U->TurnRate * DeltaSeconds);
		U->SetActorRotation(R);
		if (To.Size2D() > 1.0f && FMath::Abs(FMath::FindDeltaAngleDegrees(R.Yaw, To.Rotation().Yaw)) > 0.5f)
		{
			return;
		}
	}
	const ei::spells::Spell P = ei::spells::parse(*Data->Game().db, TCHAR_TO_UTF8(*CastSpell));
	// A belt item's spell costs no stamina; the item is used up instead (gone: no cast).
	const float Cost = CastItem.IsEmpty() ? ei::spells::castCost(P.mana, U->Stats.Intel, U->bPlayerUnit) : 0.0f;
	// PAR-5f4ba87: the item and the stamina are only checked here; the cast pays at its release (0x54ee10).
	const auto ItemUsable = [&]()
	{
		const int32 QI = U->FindQuick(CastItem, CastItemSlot);
		if (QI < 0) return false;
		const ei::Database& Db = *Data->Game().db;
		const std::string Id = TCHAR_TO_UTF8(*U->QuickItems[QI]);
		if (!ei::shops::isWand(Db, Id)) return true;
		const std::string WandSpell = ei::shops::spellOf(Id);
		return ei::shops::charge(Db, Id) >= (WandSpell.empty() ? 0.0f : float(ei::spells::parse(Db, WandSpell).mana));
	};
	if (!CastItem.IsEmpty() && !ItemUsable())
	{
		++CastsLost;
		CastItem.Reset();
		State = EState::Idle;
		return;
	}
	// unit.gd _sandbox_mana: a sandbox profile's party never waits for stamina (the tick fills it again).
	if (U->bPlayerUnit && EIRulesProfiles::SandboxRule("sandbox_mana", U) == 1)
	{
		U->Mana = FMath::Max(U->Mana, Cost);
	}
	if (U->Mana < Cost)
	{
		// Stay until enough stamina comes back; another order ends the wait.
		if (!bCastNotified)
		{
			UEIAudioSubsystem::Ack(U, ei::acks::CANT_CAST);
			bCastNotified = true;
		}
		++CastWaits;
		return;
	}
	LastCastManaLeft = U->Mana - Cost;  // what the release leaves
	int32 Frames = -1, HitFrame = -1;
	const float Len = U->PlayCast(Frames, HitFrame, ei::spells::castNoticed(P));
	// actions(): the unit's actions x the worst arm's wound factor.
	const double ProtoActions = ei::Database::number(*P.proto, "actions", 0.0f);
	const ei::spells::CastPlan Plan = ei::spells::castPlan(ProtoActions, U->Actions(), Frames, HitFrame,
		U->Stats.CastAnimSpeed, Len > 0.0f ? Len : 1.2f);
	U->HoldCast(Plan.hold, float(Plan.fire) * ei::play::LogicTick, Len, HitFrame);
	NoteUIPaidCast(T, FMath::Max(FMath::Max(Len, 0.6f) + float(Plan.hold) * ei::play::LogicTick,
		float(Plan.fire) * ei::play::LogicTick));
	LastCastPose = U->Stance;
	LastCastClip = U->Figure->CurrentClip();
	LastCastFire = Plan.fire;
	LastCastHold = Plan.hold;
	LastCastC = int32(FMath::RoundToInt(ProtoActions * 15.0 / U->Actions()));
	LastCastCost = Cost;
	++CastsStarted;
	if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
	{
		// cast_fx: the school's casting particles for the cast ("castfx").
		Spells->CastStartFx(U, CastSpell, float(Plan.fire) * ei::play::LogicTick);
		// WorldTimers._tick: a timer queued in this tick first runs down on the next one.
		Spells->CastAfter(U, CastSpell, T, At, float(Plan.fire + 1) * ei::play::LogicTick, false, Cost, CastItem, CastItemSlot);
	}
	if (bAiCast)
	{
		CastPhase = 2;
		return;
	}
	State = EState::Idle;
}

// ei-rebuild PlanAction's plan range: the reach plus 0.5 m (and the target's predicted walk, which the impact-time
// measure here already includes by measuring where the victim is).
static constexpr float StealPlanSlackCm = 50.0f;

float AEIUnitAI::StealReachTo(const AEIUnit* Victim) const
{
	return ei::play::stealReach(Unit()->BodyRadius() / 100.0f, Victim->BodyRadius() / 100.0f) * 100.0f;
}

void AEIUnitAI::OrderSteal(AEIUnit* Victim, bool bRun)
{
	bOrderFailed = false;  // unit.gd order(): a new order (AUD-5db09b1)
	AEIUnit* U = Unit();
	if (State == EState::Dead || !U || !Victim || !Victim->IsAlive() || Victim == U)
	{
		return;
	}
	// ACC-2457ef6: the original PlayerMode keeps its leader through attack, use and cast orders (unit_ai_modes.cpp CommandAttack/CommandUse/CommandCast); the unit follows again once idle.
	if (!U || !U->bPlayerUnit) PartyLeader.Reset();
	bFollowMove = false;
	StopWalkForInteraction();
	UseTarget.Reset();
	++StealOrders;
	State = EState::Looting;
	bStealing = true;
	bReviving = false;
	Glances.Reset();
	Target.Reset();
	DetachBlow();
	LootTarget = Victim;
	LootPhase = 0;
	U->bRunning = U->OrderRuns(bRun) && U->Stance == ei::play::StanceStand;
	const float Stop = FMath::Max(30.0f, StealReachTo(Victim) - 10.0f);
	if (FVector::Dist2D(EILogicAt(U), EILogicAt(Victim)) <= Stop)
	{
		LootPhase = 1;
		return;
	}
	LastMoveResult = int32(MoveToActor(Victim, Stop, false, true, true, nullptr, true));
}

void AEIUnitAI::Hate(AEIUnit* Thief)
{
	AEIUnit* U = Unit();
	if (!U || !Thief || State == EState::Dead)
	{
		return;
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->Hate(U, Thief->Side, true);
	}
	if (State != EState::Fighting && State != EState::Fleeing && CanFight())
	{
		Fight(Thief);
	}
}

void AEIUnitAI::HateAttacker(AEIUnit* Attacker)
{
	if (!EIArenaHooks::Scope(Unit(), Attacker, true)) return;
	AEIUnit* U = Unit();
	UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	if (U && Attacker && Net && State != EState::Dead && Attacker != U && U->RelationToSide(Attacker->Side) != 0)
	{
		Net->Hate(U, Attacker->Side, true);
	}
}

bool AEIUnitAI::HatesSide(int32 Side) const
{
	const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	return Net && Net->Hates(Unit(), Side);
}

ETeamAttitude::Type AEIUnitAI::GetTeamAttitudeTowards(const AActor& Other) const
{
	const AEIUnit* O = Cast<AEIUnit>(&Other);
	const AEIUnit* U = Unit();
	if (!U || GetWorld() != Other.GetWorld() || (O && !EIArenaHooks::Scope(U, O, true))) return ETeamAttitude::Neutral;
	return U->GetTeamAttitudeTowards(Other);
}

bool AEIUnitAI::IsHostile(const AEIUnit* Other) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_IsHostile);
	return Other && Other != GetPawn() && GetTeamAttitudeTowards(*Other) == ETeamAttitude::Hostile;
}

bool AEIUnitAI::CanFight() const
{
	const AEIUnit* U = Unit();
	return U && (U->bPlayerUnit || Mots.fight);
}

bool AEIUnitAI::EngagesByItself() const
{
	const AEIUnit* U = Unit();
	return U && !bDirectControlled && (!U->bPlayerUnit || U->bAggressive);
}

bool AEIUnitAI::IsKiter() const
{
	const AEIUnit* U = Unit();
	return U && ei::play::kites(U->Stats.bRanged, U->MoveClass(), U->Stats.bHasSpells, !U->Body.empty && ei::play::legsBlockRunning(U->Body),
		U->LegFactor());  // the unit's one leg rule (a flier's legs never slow it, ACC-a21dc30)
}

bool AEIUnitAI::IsFree() const
{
	// Monsters break off anything calm; the party only when idle.
	const AEIUnit* U = Unit();
	return U && CanFight() && (U->bPlayerUnit ? State == EState::Idle
		: (State != EState::Fighting && State != EState::Dead && State != EState::Ordered && State != EState::Fleeing));
}

void AEIUnitAI::SetMotivations(int32 InLogicModel, int32 Aggression, bool bHero)
{
	Mots = ei::play::motivations(InLogicModel, Aggression, bHero);
	bScriptMotivations = false;
}

void AEIUnitAI::SwitchLogic(int32 Index, const FVector& AlarmPoint)
{
	AEIUnit* U = Unit();
	if (!U || U->bPlayerUnit || !Logics.IsValidIndex(Index) || State == EState::Dead)
	{
		return;
	}
	LogicIdx = Index;
	++LogicSwitches;
	const FEIUnitLogic& L = Logics[Index];
	// The help and hostility-spread radius follows the descriptor on every switch (alarm, load restore, ResetTarget);
	// ai.gd reads it from the current descriptor at the call (Port audit AUD-a75d43c).
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this)) Net->SetHelpRadius(U, L.HelpRadius);
	Configure(L.LogicModel, L.GuardRadius, L.LogicModel == 5 ? AlarmPoint : L.Home, &L.Patrol);
	SetMotivations(L.LogicModel, L.Aggression, false);
	StopMovement();
	Target.Reset();
	Glances.Reset();
	DetachBlow();
	SuspHold = -1.0f;
	bFleeWalk = false;
	State = EState::Idle;
	RetryIn = 0.0f;
	U->bRunning = false;
	// PAR-47bbadd: the descriptor switch (5d6630 -> 58d5d0, ai.gd wake_unit) puts a unit whose new descriptor is always
	// active into the update set at once, so a far guard sent to an alarm point walks there. Before, a frozen unit
	// took the new descriptor and stood still until the party came within its wake radius.
	if (L.bAlwaysActive)
		if (UEIObjectActivity* Activity = UEIObjectActivity::Get(this)) Activity->WakeUnit(U);
}

void AEIUnitAI::AlertBy(int32 Reason)
{
	const AEIUnit* U = Unit();
	if (!U || U->bPlayerUnit)
	{
		return;
	}
	const int32 Cond = Logics.IsValidIndex(LogicIdx) ? Logics[LogicIdx].AlarmCond : 0;
	const bool bAlert = Reason == 0 ? (Cond == 0 || Cond == 2) : Reason == 1 ? Cond == 1 : Cond == 2;
	if (UEIHostilitySubsystem* Net = bAlert ? UEIHostilitySubsystem::Get(this) : nullptr)
	{
		Net->Alert(Unit());
	}
}

bool AEIUnitAI::CastClipEnded() const
{
	const AEIUnit* U = Unit();
	return State == EState::Casting && CastPhase == 2 && U && !U->InAction();
}

double AEIUnitAI::SimNow() const
{
	const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	return Net ? Net->SimTimeNow() : 0.0;
}

int32 AEIUnitAI::LogicTick() const
{
	const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
	if (!Net) return 0;
	// The arena skips campaign hostility processing, but the world still
	// advances its simulation clock at the same fixed tick rate.
	return EIArenaHooks::IsArena(this) ? FMath::RoundToInt32(Net->SimTimeNow() / ei::play::LogicTick) : Net->LogicTicks;
}

namespace
{
ei::Vec2 ToEI2D(const FVector& P) { return {float(P.X / 100.0), float(-P.Y / 100.0)}; }
FVector FromEI(const ei::Vec2& P, double Z) { return FVector(P.x * 100.0, -P.y * 100.0, Z); }
}

void AEIUnitAI::Suspect(const FVector& At, float Level, float Delta)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Suspect);
	const AEIUnit* U = Unit();
	if (!U || U->bPlayerUnit || State == EState::Dead)
	{
		return;
	}
	if (ei::play::suspect(Susp, ToEI2D(At), Level, Delta, LogicTick()))
	{
		++Suspected;
		SuspSetAt = SimNow();
	}
}

void AEIUnitAI::QueueCorpse(AEIUnit* Corpse)
{
	if (!Corpse || Unit() == nullptr || Unit()->bPlayerUnit || !Mots.corpse)
	{
		return;
	}
	PendingCorpses.AddUnique(Corpse);
	++CorpsesQueued;
	// The immediate cue; the body leaves the queue when it is investigated.
	Suspect(EILogicAt(Corpse), ei::play::CorpseSuspicion, -3.0f);
}

bool AEIUnitAI::InvestigableCorpse(const AEIUnit* Watcher, const AEIUnit* Corpse)
{
	// AUD-574251d: bLooted is not asked. A full theft sets it on a living unit, which then kept its later body
	// from every guard; the collected corpse it otherwise marks is destroyed with it.
	return Corpse && !Corpse->IsAlive() && !Corpse->bScriptHidden && (!Watcher || Watcher->RelationToSide(Corpse->Side) == 0);
}

void AEIUnitAI::InvestigateCorpses()
{
	const AEIUnit* U = Unit();
	if (PendingCorpses.IsEmpty() || !U || U->bPlayerUnit || !Mots.corpse || !Mots.suspicion || State == EState::Fighting
		|| State == EState::Dead || !ei::play::corpseQueueOpen(Susp, LogicTick()))
	{
		return;
	}
	while (!PendingCorpses.IsEmpty())
	{
		const AEIUnit* C = PendingCorpses[0].Get();
		// Gone from the world (collected), hidden by the script (not the unit fog's
		// hiding), alive again or no longer a friend: dropped.
		if (!InvestigableCorpse(U, C))
		{
			PendingCorpses.RemoveAt(0);
			continue;
		}
		if (ei::play::takeCorpse(Susp, ToEI2D(EILogicAt(C)), LogicTick()))
		{
			PendingCorpses.RemoveAt(0);
			++CorpsesTaken;
			SuspicionTrace += FString::Printf(TEXT(" %d:corpse"), LogicTick());
		}
		break;
	}
}

float AEIUnitAI::SuspicionLevel() const
{
	// _susp_level: floor((time - t0) / TICK) on the double sum, not the tick count.
	return Susp.has ? ei::play::suspicionLevel(Susp, Susp.t0 + int32(FMath::FloorToDouble((SimNow() - SuspSetAt) / 0.055))) : -1e30f;
}

void AEIUnitAI::NoticeThreat(AEIUnit* Threat)
{
	if (Threat && Threat->IsAlive() && IsHostile(Threat))
	{
		++ThreatsNoticed;
		// ai.gd tick: the warning puts it in the noticed list; Aggression's think picks it on the next tick.
		Noticed.Add(Threat);
	}
}

void AEIUnitAI::SaveSuspicion(FEISavedSuspicion& Out) const
{
	Out = FEISavedSuspicion();
	// _save_investigation: the queue and the bodies already seen (by their
	// spawn records), so a load neither finds a body again nor drops one.
	for (const TWeakObjectPtr<AEIUnit>& C : PendingCorpses)
	{
		if (C.IsValid() && !C->IsAlive() && C->SpawnIndex >= 0)
		{
			Out.PendingCorpses.Add(C->SpawnIndex);
		}
	}
	for (const TWeakObjectPtr<AEIUnit>& C : SeenCorpses)
	{
		if (C.IsValid() && C->SpawnIndex >= 0)
		{
			Out.SeenCorpses.Add(C->SpawnIndex);
		}
	}
	ei::play::SavedSuspicion R;
	if (!ei::play::saveSuspicion(Susp, LogicTick(), R))
	{
		return;
	}
	Out.bHas = true;
	Out.bActive = R.active;
	Out.bBusy = R.busy;
	Out.Pos = FVector2D(R.pos.x, R.pos.y);
	Out.Dest = FVector2D(R.dest.x, R.dest.y);
	Out.L0 = R.l0;
	Out.Delta = R.delta;
	Out.M = R.m;
	Out.Age0 = R.age0;
	Out.AgeLast = R.ageLast;
	Out.bCorpse = R.corpse;
	for (const ei::play::SuspicionGlance& G : R.look)
	{
		Out.LookYaw.Add(G.yaw);
		Out.LookTicks.Add(G.ticks);
	}
	Out.OrderKind = State != EState::Suspicious ? 1 : SuspHold >= 0.0f ? 3 : GetMoveStatus() != EPathFollowingStatus::Idle ? 2 : 1;
	Out.GlanceYaw = SuspYaw;
	Out.GlanceLeft = FMath::Max(SuspHold, 0.0f);
}

void AEIUnitAI::RestoreSuspicion(const FEISavedSuspicion& In)
{
	Susp = ei::play::Suspicion();
	SuspHold = -1.0f;
	bSuspMoveFailed = false;
	bSuspicionRestored = false;
	PendingCorpses.Reset();
	SeenCorpses.Reset();
	if (!In.PendingCorpses.IsEmpty() || !In.SeenCorpses.IsEmpty())
	{
		TMap<int32, AEIUnit*> BySpawn;
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (It->SpawnIndex >= 0)
			{
				BySpawn.Add(It->SpawnIndex, *It);
			}
		}
		for (const int32 I : In.PendingCorpses)
		{
			if (AEIUnit** C = BySpawn.Find(I))
			{
				PendingCorpses.Add(*C);  // a body still alive by then is dropped when taken
			}
		}
		for (const int32 I : In.SeenCorpses)
		{
			if (AEIUnit** C = BySpawn.Find(I))
			{
				SeenCorpses.Add(*C);
			}
		}
		RestoredCorpseRefs += PendingCorpses.Num() + SeenCorpses.Num();
	}
	ei::play::SavedSuspicion R;
	R.active = In.bActive;
	R.busy = In.bBusy;
	R.pos = {float(In.Pos.X), float(In.Pos.Y)};
	R.dest = {float(In.Dest.X), float(In.Dest.Y)};
	R.l0 = In.L0;
	R.delta = In.Delta;
	R.m = In.M;
	R.age0 = In.Age0;
	R.ageLast = In.AgeLast;
	R.corpse = In.bCorpse;
	for (int32 I = 0; I < FMath::Min(In.LookYaw.Num(), In.LookTicks.Num()); ++I)
	{
		R.look.push_back({In.LookYaw[I], In.LookTicks[I]});
	}
	AEIUnit* U = Unit();
	if (!In.bHas || !U || !U->IsAlive() || !ei::play::restoreSuspicion(Susp, R, LogicTick()))
	{
		return;
	}
	bSuspicionRestored = true;
	SuspRestoredTick = LogicTick();
	// PAR-28bc18f: SuspicionLevel reads the age from the clock (SimNow() - SuspSetAt), which restore did not set, so a
	// loaded suspicion read its age from the clock's origin. The saved age is the ticks since t0; the micro-second
	// keeps the floor on that tick.
	SuspSetAt = SimNow() - double(LogicTick() - Susp.t0) * 0.055 - 1e-6;
	if (Susp.active && Mots.suspicion && State != EState::Fighting && State != EState::Ordered)
	{
		// The saved investigation order: the walk goes on with its glances and level.
		State = EState::Suspicious;
		Glances.Reset();
		U->bRunning = true;
		SuspicionTrace += FString::Printf(TEXT(" %d:resume%s"), LogicTick(), Susp.busy ? TEXT("-spot") : TEXT(""));
		if (In.OrderKind == 3)
		{
			SuspYaw = In.GlanceYaw;
			SuspHold = In.GlanceLeft;
		}
		else if (In.OrderKind != 1)
		{
			SuspicionWalk(Susp.busy ? Susp.dest : Susp.pos);
		}
	}
}

void AEIUnitAI::SuspicionGo(const ei::Vec2& Dest)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_SuspicionGo);
	ei::play::suspicionGo(Susp, Dest, LogicTick(), [this] { return EITestRolls::Roll(EITestRolls::EPurpose::Suspicion, Unit(), [] { return uint32(FMath::Rand()) ^ (uint32(FMath::Rand()) << 15); }); });
	bSuspMoveFailed = false;
	SuspHold = -1.0f;
	++SuspicionMoves;
	SuspicionTrace += FString::Printf(TEXT(" %d:go%s"), LogicTick(), Dest.x == Susp.pos.x && Dest.y == Susp.pos.y ? TEXT("") : TEXT("-spot"));
	SuspicionWalk(Dest);
}

void AEIUnitAI::SuspicionWalk(const ei::Vec2& Dest)
{
	AEIUnit* U = Unit();
	// _susp_go: nearest_walkable, its default 6 m and the standing human's class.
	FVector Goal = FromEI(Dest, EILogicAt(U).Z);
	FVector Loc;
	if (EINavQuery::Project(this, nullptr, Goal, 6.0f, Loc, FVector(200.0f, 200.0f, 1000.0f)))
	{
		Goal = Loc;
	}
	if (Dest.x == Susp.pos.x && Dest.y == Susp.pos.y)
	{
		SuspPointGoal = Goal;
	}
	// Within 1 m counts as there (_investigate), so two units sent to one point both arrive. The grid's
	// search moves a taken goal itself, and its walk ends at the spot, as unit.gd's does.
	MoveToLocation(Goal, EINavQuery::UsesGrid(this) ? 5.0f : 90.0f, false, true, true, true, nullptr, true);
}

void AEIUnitAI::MoveFearWalk(const FVector& Goal)
{
	FleeWalkGoal = Goal;
	bFleeWalk = true;
	const auto Result = MoveToLocation(Goal, EINavQuery::UsesGrid(this) ? 5.0f : 30.0f,
		false, true, true, true, nullptr, true);
	FleeWalkRequest = Result == EPathFollowingRequestResult::RequestSuccessful
		? GetCurrentMoveRequestID() : FAIRequestID::InvalidRequest;
}

bool AEIUnitAI::CanEvaluateFear(const AEIUnit* U) const
{
	return U && !U->bPlayerUnit && Mots.fear >= 0
		&& State != EState::Dead && State != EState::Ordered && State != EState::Looting && State != EState::Casting;
}

bool AEIUnitAI::FearLogic()
{
	AEIUnit* U = Unit();
	if (!CanEvaluateFear(U))
	{
		PendingFearAttacker.Reset();
		return false;
	}
	if (bRestoreFleeWalkDue)
	{
		// A saved retreat waits for its movement backend and the current action lock.
		return true;
	}
	// ai.gd _fear_priority: the nearest noticed enemy, not the current target.
	AEIUnit* Threat = NextEnemy();
	if (!Threat && State == EState::Fighting && Target.IsValid() && Target->IsAlive())
	{
		Threat = Target.Get();
	}
	ei::play::FearInput In;
	In.kiter = IsKiter();
	In.fighting = State == EState::Fighting;
	const bool bActiveMove = GetMoveStatus() != EPathFollowingStatus::Idle && GetCurrentMoveRequestID().IsValid();
	In.walking = !In.fighting && bActiveMove;
	In.fleeing = State == EState::Fleeing && bFleeWalk && bActiveMove;
	In.threat = Threat != nullptr;
	In.pos = ToEI2D(EILogicAt(U));
	In.z = float(U->FeetLocation().Z / 100.0);  // 5d2960 squares the unit's own z in its suspicion radius test
	In.threatPos = Threat ? ToEI2D(EILogicAt(Threat)) : ei::Vec2{};
	// The hit hook posts the source. Fear reads it once on this unit's decision,
	// including an ally, before comparing the resulting perception priorities.
	if (const AEIUnit* A = PendingFearAttacker.Get())
	{
		const FVector At = EILogicAt(A);
		Suspect(At, ei::play::HitSuspicion, -2.0f);
		// 5d2960: r grows from the 3D distance to the attacker x 1.5 (AUD-34ba622).
		const double Dz = A->FeetLocation().Z - U->FeetLocation().Z;
		In.attackerDist = float(FMath::Sqrt(FVector::DistSquared2D(At, EILogicAt(U)) + Dz * Dz) / 100.0);
	}
	PendingFearAttacker.Reset();
	In.fearOn = State == EState::Fleeing;
	// danger_at over the lasting walls and fog (UEISpellSubsystem::DangerAtEI).
	const UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this);
	if (SpellSystem && SpellSystem->HasDangers())
	{
		In.danger = [SpellSystem,U](ei::Vec2 P) { return SpellSystem->DangerFor(U, P); };
	}
	// PAR-e75bf61: a flier takes no new shelter in a lasting spell area (5d2960); the same rule as fearPriority's.
	In.flier = U->MoveClass() == 0 && U->Stats.Altitude >= 0.5f;
	ei::play::FearState Probe = Fear;
	const bool bDanger = ei::play::fearDanger(Probe, In);
	// Fear(1) uses the nearest perceived party unit by planar distance.
	// The campaign registry also covers player pets and session guest heroes.
	if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
		Mots.fear == 1 && !Threat && !bDanger && Fear.r > 0.0f && Net)
	{
		const FVector Here = EILogicAt(U);
		double BestDist2 = FMath::Square(double(Fear.r) * 100.0);
		const AEIUnit* Closest = nullptr;
		for (const TWeakObjectPtr<AEIUnit>& Row : Net->RegisteredUnits())
		{
			const AEIUnit* Candidate = Row.Get();
			if (!Candidate || !Candidate->bPlayerUnit || !Candidate->IsAlive()
				|| Candidate->bAbsent || Candidate->bScriptHidden)
			{
				continue;
			}
			const double Dist2 = FVector::DistSquared2D(EILogicAt(Candidate), Here);
			// 5d2960: the nearest party unit of the noticed list, not one seen this tick (GitHub #253).
			if (Dist2 < BestDist2 && HasNoticed(Candidate))
			{
				BestDist2 = Dist2;
				Closest = Candidate;
			}
		}
		if (Closest) Suspect(EILogicAt(Closest), ei::play::HitSuspicion, -2.0f);
	}
	In.suspicion = Susp.has;
	In.suspicionLevel = SuspicionLevel();
	In.suspicionPos = Susp.pos;
	auto Rand = [U](float Lo, float Hi) { return EITestRolls::RollRange(EITestRolls::EPurpose::Flee, U, Lo, Hi, [&] { return FMath::Lerp(Lo, Hi, EIArenaHooks::Random(U)); }); };
	auto Reach = [this, U, Threat](ei::Vec2 Spot, ei::Vec2& End)
	{
		const FVector To = FromEI(Spot, EILogicAt(U).Z);
		EINavQuery::FPath Path;
		if (!EINavQuery::SpotPath(this, U, To, Path, DefaultNavigationFilterClass) || FVector::Dist2D(Path.End, To) >= 100.0)
		{
			return false;
		}
		// FindFlightPoint: a spot the unit could not shoot from is no kiting spot (ACC-46dcd5b).
		if (Threat && !KiteSpotUsable(Threat, Path.End))
		{
			return false;
		}
		End = ToEI2D(Path.End);
		return true;
	};
	const int32 Fp = ei::play::fearPriority(Fear, In, Rand, Reach);
	FearDangers += Fp == ei::play::FearDanger && !Threat ? 1 : 0;
	// rechoose: under an attack order only kiting takes over, a revenge unit's answer included.
	const bool bNoFoes = (!EngagesOnNotice() && State != EState::Fighting) || !Threat;
	if (!ei::play::fearTakesOver(Fp, bNoFoes, Mots.suspicion, Susp.has && Susp.active ? Susp.m : -1e30f, State == EState::Fleeing))
	{
		// A restored retreat already had a destination. Losing its old
		// threat during reload does not hand that request to a calm order.
		if (!Threat && In.fleeing && RestoredFleeRequest.IsValid()
			&& RestoredFleeRequest == GetCurrentMoveRequestID())
		{
			return true;
		}
		if (State == EState::Fleeing)
		{
			// Fear leave clears the combat flag; Aggression may take over at once.
			++FearsEnded;
			State = EState::Idle;
			RetryIn = 0.0f;
			U->bRunning = false;
			Glances.Reset();
			bFleeWalk = false;
			if (Threat && CanFight())
			{
				Fight(Threat);
			}
		}
		return false;
	}
	if (State != EState::Fleeing)
	{
		bHoldStepThisTick = State == EState::Fighting;
		++FearsEntered;
		RouteIndex = 0;  // the calm motivation starts over (ai.gd remove_meta "calm")
		AlertBy(2);
		State = EState::Fleeing;
		U->bRunning = true;  // Fear enter sets the combat flag
		Glances.Reset();
		Target.Reset();
		DetachBlow();
		bFleeWalk = false;
		StopMovement();
		In.fleeing = false;
	}
	if (Threat)
	{
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->CallForHelp(U, Threat);
		}
	}
	const ei::play::FearMove M = ei::play::fearStep(Fear, In, Mots.fear, Rand);
	if (M.clearSuspicion)
	{
		Susp = ei::play::Suspicion{};
	}
	if (M.walk)
	{
		// _fear_tick orders dest itself: on the grid its search relocates a closed goal.
		FVector Goal = FromEI(M.dest, EILogicAt(U).Z);
		FVector Loc;
		if (EINavQuery::Project(this, nullptr, Goal, 0.0f, Loc, FVector(200.0f, 200.0f, 1000.0f)))
		{
			Goal = Loc;
		}
		Glances.Reset();
		++FearWalks;
		FearKites += Fp >= ei::play::FearKite ? 1 : 0;
		FearDangerWalks += !Threat && Fp == ei::play::FearDanger ? 1 : 0;
		MoveFearWalk(Goal);
		return true;
	}
	// _calm_busy holds the think after the last glance was dropped (busy = false), and the one after goes on.
	if (GetMoveStatus() == EPathFollowingStatus::Idle && Glances.IsEmpty() && SimNow() > GlancesEndedAt + 0.08)
	{
		// _fear_tick idle: a protective buff or heal (list B, no other buffs) first.
		if (HasAiSpells() && !AiOpts.b.empty() && AiChoose(EAiFrom::Fear))
		{
			return true;
		}
		// A look round biased towards the point: (point - spot) / (2 |point - spot|).
		bFleeWalk = false;
		FVector2D Bias = FVector2D::ZeroVector;
		if (M.hasPoint)
		{
			const FVector2D D(M.point.x - In.pos.x, M.point.y - In.pos.y);
			Bias = D.Size() > 0.0 ? D / (2.0 * D.Size()) : FVector2D::ZeroVector;
		}
		StartGlances(FVector2D(Bias.X, -Bias.Y), 40.0f, true);  // EI axes to UE
		bFleeGlanceNew = true;  // _calm_go on this think; the unit turns from the next tick
		++FearGlances;
	}
	return true;
}

void AEIUnitAI::SuspicionLogic()
{
	AEIUnit* U = Unit();
	// Aggression comes first; orders and looting hold the unit.
	if (!U || !Susp.has || !Mots.suspicion || LogicModel == 6 || State == EState::Fighting || State == EState::Dead || State == EState::Ordered || State == EState::Looting || State == EState::Casting)
	{
		return;
	}
	const FVector Point = FromEI(Susp.pos, EILogicAt(U).Z);
	// The point is kept at z = 0 and the original measures from the unit's real height (ACC-2c6eb93).
	const FVector Off = (EILogicAt(U) - Point) / 100.0;
	const float Dist = ei::play::noticedPointDistance(float(Off.X), float(Off.Y), float(U->FeetLocation().Z / 100.0));
	const bool bMoving = GetMoveStatus() != EPathFollowingStatus::Idle;
	const bool bFailedIdle = !bMoving && SuspHold < 0.0f && bSuspMoveFailed;
	switch (ei::play::suspicionStep(Susp, LogicTick(), Dist, bFailedIdle))
	{
	case ei::play::SuspicionStep::None:
		return;
	case ei::play::SuspicionStep::End:
		if (State == EState::Suspicious)
		{
			SuspicionTrace += FString::Printf(TEXT(" %d:end"), LogicTick());
			// Leaving clears the combat stance; the calm motivation takes over.
			++SuspicionsEnded;
			U->bRunning = false;
			SuspHold = -1.0f;
			StopMovement();
			State = EState::Idle;
			RetryIn = 0.0f;
		}
		return;
	case ei::play::SuspicionStep::Enter:
		++SuspicionsEntered;
		RouteIndex = 0;
		AlertBy(2);
		UEIAudioSubsystem::React(U, ei::acks::NPC_SUSPICION);
		State = EState::Suspicious;
		Glances.Reset();
		U->bRunning = true;  // the combat flag set on entering makes it run
		SuspicionGo(Susp.pos);
		return;
	case ei::play::SuspicionStep::Active:
		break;
	}
	if (State != EState::Suspicious)
	{
		// Back from a fight with the suspicion still current.
		State = EState::Suspicious;
		Glances.Reset();
		U->bRunning = true;
		SuspicionGo(Susp.pos);
		return;
	}
	SuspicionNearest = SuspicionNearest < 0.0f ? Dist * 100.0f : FMath::Min(SuspicionNearest, Dist * 100.0f);
	const float AtGoal = FMath::Min(Dist, float(FVector::Dist2D(EILogicAt(U), SuspPointGoal) / 100.0));
	const float DX = Susp.dest.x - Susp.pos.x, DY = Susp.dest.y - Susp.pos.y;
	if (Susp.busy && DX * DX + DY * DY > 0.2f)
	{
		SuspicionGo(Susp.pos);  // a picked spot: back to the point
		return;
	}
	if (bMoving || SuspHold >= 0.0f)
	{
		return;  // the walk or a glance under way
	}
	if (AtGoal > 1.0f && !Susp.busy)
	{
		SuspicionGo(Susp.pos);
		return;
	}
	if (bSuspMoveFailed && AtGoal > 1.0f)
	{
		Susp.look.clear();  // the look round stops when the walk failed more than 1 m away
	}
	if (!Susp.look.empty())
	{
		const ei::play::SuspicionGlance G = Susp.look.front();
		Susp.look.erase(Susp.look.begin());
		SuspYaw = -FMath::RadiansToDegrees(G.yaw);  // EI axes (x, -y)
		SuspHold = G.ticks * ei::play::LogicTick;
		++SuspicionGlances;
		SuspicionTrace += FString::Printf(TEXT(" %d:glance%d"), LogicTick(), G.ticks);
		return;
	}
	if (Susp.busy)
	{
		Susp.busy = false;
		SuspicionTrace += FString::Printf(TEXT(" %d:idle(%.1fm,m%.0f)"), LogicTick(), AtGoal, Susp.m);
		return;
	}
	// Idle at the point: a spot within 5 m of it.
	FVector Spot;
	if (!EINavQuery::Ready(this))
	{
		// The zone's navigation is still being built (a load's first ticks): the
		// search waits; a failure then is no failed search (it cost the restored
		// investigation 5 a try and ended it at once).
		return;
	}
	// From the point as walked to: the raw one may lie off this unit's navmesh.
	const FVector SpotCentre = EINavQuery::UsesGrid(this) ? FromEI(Susp.pos, SuspPointGoal.Z) : SuspPointGoal;
	if (!EINavQuery::FindSpot(this, Unit(), SpotCentre, 5.0f, SpotCool, Spot, this))
	{
		Susp.m -= 5.0f;
		SuspicionTrace += FString::Printf(TEXT(" %d:nospot"), LogicTick());
		return;
	}
	++SuspicionSearches;
	SuspicionGo(ToEI2D(Spot));
}

bool AEIUnitAI::PartyKnows(const AEIUnit* Other) const
{
	return PartyKnows(Other, [](const AEIUnit* X) { return int64(EICoopCommand::Commander(X)); });
}

bool AEIUnitAI::PartyKnows(const AEIUnit* Other, TFunctionRef<int64(const AEIUnit*)> CommanderOf) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_PartyKnows);
	const AEIUnit* U = Unit();
	// 54dd70 / 5cb7f0: same side or same owner stays known; NPC pursuit and the arena board rules are unchanged.
	// AUD-fe1c096: another LMP player's unit, or a unit only another player's party notices, is not known to this
	// issuer (any player unit and every player's notices counted before).
	if (!U || !U->bPlayerUnit || !Other || EIArenaHooks::IsArena(U) || Other->Side == U->Side) return true;
	const int64 Issuer = CommanderOf(U);
	if (Other->bPlayerUnit && CommanderOf(Other) == Issuer) return true;
	// unit.gd party_knows also accepts a target shown to the issuer.
	if (UEIUnitFogSubsystem::VisibleToPlayer(Other, Issuer)) return true;
	// unit.gd party_knows: the noticed list, which outlasts a look away, and not only what the unit senses this instant.
	if (HasNoticed(Other) || Sees(Other)) return true;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		// 66e0f0: the player's group, filled from that player's own units' notices.
		if (*It == U || !It->bPlayerUnit || !It->IsAlive() || CommanderOf(*It) != Issuer) continue;
		const AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController());
		if (AI && (AI->HasNoticed(Other) || AI->Sees(Other))) return true;
	}
	return false;
}

bool AEIUnitAI::Sees(const AEIUnit* Other) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Sees);
	if (!EIArenaHooks::Scope(Unit(), Other, true)) return false;
	if (EIArenaHooks::Knows(Unit(), Other)) return true;
	const AEIUnit* U = Unit();
	if (!U || !Other || Other == U || State == EState::Dead)
	{
		return false;
	}
	if (const UAIPerceptionComponent* P = PerceptionComponent.Get(); P && EIArenaHooks::IsArena(U))
	{
		if (const FActorPerceptionInfo* Info = P->GetActorInfo(*Other); Info && Info->HasAnyCurrentStimulus())
		{
			return true;
		}
	}
	return SensesNow(Other);
}

bool AEIUnitAI::SensesNow(const AEIUnit* Other) const
{
	if (!EIArenaHooks::Scope(Unit(), Other, true)) return false;
	if (EIArenaHooks::Knows(Unit(), Other)) return true;
	const AEIUnit* U = Unit();
	if (!U || !Other || Other == U || State == EState::Dead)
	{
		return false;
	}
	// The vision arc, peripheral vision and life sense: CanBeSeenFrom.
	FVector Eyes;
	FRotator Dir;
	U->GetActorEyesViewPoint(Eyes, Dir);
	const FVector SeerAt = U->LogicLocation();
	Eyes.X = SeerAt.X;
	Eyes.Y = SeerAt.Y;
	FCanBeSeenFromContext Ctx;
	Ctx.ObserverLocation = Eyes;
	Ctx.IgnoreActor = U;
	FVector At;
	int32 LoS = 0, Async = 0;
	float Strength = 0.0f;
	return const_cast<AEIUnit*>(Other)->CanBeSeenFrom(Ctx, At, LoS, Async, Strength) == UAISense_Sight::EVisibilityResult::Visible;
}

void AEIUnitAI::NoticeKiller(AEIUnit* Killer)
{
	++KillersNoticed;
	if (Killer && Killer->IsAlive() && IsHostile(Killer))
	{
		Notice(Killer);
		if (IsFree() && EngagesByItself() && (Unit()->bPlayerUnit || EngagesOnNotice()))
		{
			++HostilityFights;
			Fight(Killer);
		}
	}
}

void AEIUnitAI::OnHostilityChanged()
{
	if (!IsFree())
	{
		return;
	}
	if (AEIUnit* E = EngagesByItself() ? EngageTarget() : nullptr)
	{
		++HostilityFights;
		StopPartyOnEngage(E);  // ACC-9bf084d: a player unit's engage is UpdateCombat's (an NPC returns at once)
		Fight(E);
	}
}

bool AEIUnitAI::UseCrossIn(AEIUnit* U, bool bLoot, const TCHAR* Action)
{
	// unit.gd _do_use: from the pose it shows into kneeling (ST_WARRY), when the model has the use clip and the cross.
	UseCrossFrom = -1;
	if (!U || !ei::revive::useKneels(bLoot, U->Stance == ei::play::StanceKneel, U->Stance == ei::play::StanceCrawl,
		!U->PickActionClip(Action).IsEmpty())) return false;
	const uint32 From = U->PoseState();
	if (U->PlayPickedAction(KneelCrossClip(U, From, ei::anim::ST_WARRY), TEXT("cross")) <= 0.0f) return false;
	UseCrossFrom = int64(From);
	LootPhase = 5;
	++UseCrossesIn;
	return true;
}

void AEIUnitAI::EndUse(AEIUnit* U)
{
	// After the use clip, the cross back to the pose it knelt from (phase 6), else the order ends now.
	if (UseCrossFrom >= 0 && U)
	{
		LootPhase = 6;
		return;
	}
	UseCrossFrom = -1;
	State = EState::Idle;
}

void AEIUnitAI::LeverTick(float DeltaSeconds)
{
	AEIUnit* U = Unit();
	AEILever* Lever = UseTarget.Get();
	if (!Lever || !Lever->IsUsable())
	{
		UseTarget.Reset();
		EndUse(U);
		return;
	}
	if (LootPhase == 1 || LootPhase == 7)
	{
		const FVector To = EILogicAt(Lever) - EILogicAt(U);
		FRotator R = U->GetActorRotation();
		R.Yaw = FMath::FixedTurn(R.Yaw, To.Rotation().Yaw, U->TurnRate * DeltaSeconds);
		U->SetActorRotation(R);
		if (To.Size2D() > 1.0f && FMath::Abs(FMath::FindDeltaAngleDegrees(R.Yaw, To.Rotation().Yaw)) > 0.5f)
		{
			return;
		}
		if (LootPhase == 1 && UseCrossIn(U, false, TEXT("science"))) return;  // kneels first (AUD-59ddebe)
		const float Len = U->PlayAction(TEXT("science"));
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const int32 HitFrame = Len > 0.0f && Data ? Data->AdbHitFrame(U->Figure->Template(), U->Figure->CurrentClip()) : -1;
		const int32 HitTicks = ei::anim::hitTicks(HitFrame, U->Stats.AnimSpeed);
		ImpactIn = FMath::Min(HitTicks > 0 ? HitTicks * ei::play::LogicTick : Len, Len);  // unit.gd: no marker, the end (AUD-3fec396)
		LootPhase = 2;
		return;
	}
	if (LootPhase == 2 && (ImpactIn -= DeltaSeconds) < 0.0f)
	{
		ImpactIn = -1.0f;
		// Recheck at contact in case the operator lost or received a key on the way.
		const auto ScriptIds = EICampaignLeverQuestIds(this, EICoopCommand::Commander(U));
		if (ei::play::leverScienceOk(Lever->Rules.science, U->ScienceValue(), ScriptIds))
		{
			Lever->SetState(-1);
			Lever->ConsumeUse();  // normal consumption; source-gated authored recall keeps permission
			++LeverUses;
		}
		else
		{
			++LeverUsesFailed;
			UEIAudioSubsystem::Ack(Unit(), ei::acks::SCIENCE_FAILED);
		}
		UseTarget.Reset();
		EndUse(U);
		U->bRunning = false;
	}
}

bool AEIUnitAI::CorpseUseTaken(const AEIUnit* Corpse) const
{
	// 54c760: a live actor whose action is the use on this target and that is in its use (the clip has begun).
	if (!Corpse || !GetWorld())
	{
		return false;
	}
	for (TActorIterator<AEIUnitAI> It(GetWorld()); It; ++It)
	{
		const AEIUnitAI* Other = *It;
		const AEIUnit* OtherUnit = Other != this ? Other->Unit() : nullptr;
		if (OtherUnit && OtherUnit->IsAlive() && Other->State == EState::Looting && Other->LootTarget.Get() == Corpse
			&& !Other->bStealing && !Other->bReviving && Other->UseTarget.IsExplicitlyNull() && Other->LootPhase >= 2)
		{
			return true;
		}
	}
	return false;
}

void AEIUnitAI::LootTick(float DeltaSeconds)
{
	// AUD-59ddebe: the crossing into kneeling plays out before the use clip, the use clip before the cross back.
	if (LootPhase == 5 || LootPhase == 6)
	{
		AEIUnit* Self = Unit();
		if (Self && Self->InAction()) return;
		if (LootPhase == 5)
		{
			LootPhase = 7;
		}
		else
		{
			if (Self && Self->IsAlive()) Self->PlayPickedAction(KneelCrossClip(Self, ei::anim::ST_WARRY, uint32(UseCrossFrom)), TEXT("cross"));
			++UseCrossesBack;
			UseCrossFrom = -1;
			LootPhase = 0;
			State = EState::Idle;
			return;
		}
	}
	if (!UseTarget.IsExplicitlyNull())  // a lever use (a destroyed lever ends it there)
	{
		LeverTick(DeltaSeconds);
		return;
	}
	if (bReviving)  // remake option "revive" (EIRevive.cpp)
	{
		ReviveTick(DeltaSeconds);
		return;
	}
	AEIUnit* U = Unit();
	AEIUnit* Corpse = LootTarget.Get();
	if (!Corpse || (bStealing ? !Corpse->IsAlive() : !Corpse->IsLootable()))
	{
		bStealing = false;
		LootTarget.Reset();
		EndUse(U);
		return;
	}
	if (LootPhase == 1 || LootPhase == 7)
	{
		// _do_use: turn to the body, then the loot clip; the action runs at its hit frame.
		const FVector To = EILogicAt(Corpse) - EILogicAt(U);
		FRotator R = U->GetActorRotation();
		R.Yaw = FMath::FixedTurn(R.Yaw, To.Rotation().Yaw, U->TurnRate * DeltaSeconds);
		U->SetActorRotation(R);
		if (To.Size2D() > 1.0f && FMath::Abs(FMath::FindDeltaAngleDegrees(R.Yaw, To.Rotation().Yaw)) > 0.5f)
		{
			return;
		}
		// The original's use entry (54d960) refuses a corpse another living actor is already using (54c760) and
		// ends this order; the first to start the use takes the body (AUD-c89332d: both looters played the clip).
		if (!bStealing && CorpseUseTaken(Corpse))
		{
			++LootsRefusedTaken;
			LootTarget.Reset();
			LootPhase = 0;
			EndUse(U);
			U->bRunning = false;
			return;
		}
		const TCHAR* UseAction = bStealing ? TEXT("steal") : U->Stance != 0 ? TEXT("loot_kneel") : TEXT("loot");
		if (LootPhase == 1 && UseCrossIn(U, !bStealing, UseAction)) return;  // kneels first (AUD-59ddebe)
		// unit.gd _do_use: a kneeling or crawling looter takes modifier 53 (bow / crossbow 22).
		const float Len = U->PlayAction(UseAction);
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const int32 HitFrame = Len > 0.0f && Data ? Data->AdbHitFrame(U->Figure->Template(), U->Figure->CurrentClip()) : -1;
		const int32 HitTicks = ei::anim::hitTicks(HitFrame, U->Stats.AnimSpeed);
		ImpactIn = FMath::Min(HitTicks > 0 ? HitTicks * ei::play::LogicTick : Len, Len);  // unit.gd: no marker, the end (AUD-3fec396)
		LootPhase = 2;
		return;
	}
	if (LootPhase == 2 && (ImpactIn -= DeltaSeconds) < 0.0f)
	{
		ImpactIn = -1.0f;
		if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
		{
			if (bStealing && FVector::Dist2D(EILogicAt(U), EILogicAt(Corpse)) > StealReachTo(Corpse) + StealPlanSlackCm)
			{
				// PAR-b1b92f5: the victim walked out of reach during the turn and the clip. game.exe drops an acting
				// unit's plan once its target is beyond the plan's range (UpdateState 5499f0 -> ActionInReach 549d40 ->
				// EndOrder 549690), so UseSkill (54f000) never runs: nothing is stolen and no failure is marked.
				++StealsLeftReach;
			}
			else if (bStealing)
			{
				GS->TakeTheft(U, Corpse);
				++StealsDone;
			}
			else
			{
				// AUD-06e4492: only a collected body counts and makes the looter's noise (the original's corpse
				// action sounds after the removal); a refused LMP body does neither.
				if (GS->TakeLoot(U, Corpse))
				{
					++LootsTaken;
					if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
					{
						Net->Noise(U, U->HearingDetect() * 1.5f);
					}
				}
			}
		}
		LootTarget.Reset();
		bStealing = false;
		EndUse(U);
		U->bRunning = false;
	}
}

void AEIUnitAI::OnAttacked(AEIUnit* Attacker)
{
	if (!EIArenaHooks::Scope(Unit(), Attacker, true)) return;
	// hit_hook without an attacker (a lasting spell's tick): the victim still calls for help at itself.
	if (!Attacker)
	{
		PendingFearAttacker.Reset();
		if (AEIUnit* Victim = Unit(); Victim && State != EState::Dead && !Victim->bPlayerUnit)
		{
			if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
			{
				Net->CallForHelpHere(Victim);
			}
			AlertBy(1);  // ACC-9bf084d: 0x5d7e90 alerts an alarm-condition-1 unit with no attacker too
		}
		return;
	}
	AEIUnit* Me = Unit();
	if (!Me || Attacker == Me || State == EState::Dead)
	{
		return;
	}
	const bool bNonFriend = Me->RelationToSide(Attacker->Side) != 0;
	if (bNonFriend)
	{
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->CallForHelp(Me, Attacker);
		}
		LastAttacker = Attacker;
		LastAttackedTick = LogicTick();
	}
	// ACC-9bf084d: game.exe's hit handler 0x5d7e90 skips only the call to allies (5d5990) for an allied attacker;
	// a unit whose alarm condition is 1 is alerted by any hit, a friend's included.
	AlertBy(1);
	const bool bDeferToFear = CanEvaluateFear(Me);
	PendingFearAttacker = bDeferToFear ? Attacker : nullptr;
	if (!bDeferToFear && bNonFriend && State != EState::Fleeing)
	{
		Suspect(EILogicAt(Attacker), ei::play::HitSuspicion, -2.0f);
	}
	if (bNonFriend && State == EState::Fleeing)
	{
		return;  // Fear will read the hit, while this order still declines retaliation.
	}
	if (Attacker->IsAlive() && IsHostile(Attacker))
	{
		Notice(Attacker);
	}
	if (Me->bPlayerUnit)
	{
		// on_player_attacked: a defensive unit says so at every hit; an aggressive
		// one answers through its engage check, once it has no order.
		if (!Me->bAggressive)
		{
			++Me->DefenceAcks;
			UEIAudioSubsystem::Ack(Me, ei::acks::ATTACKED_IN_DEFENCE);
		}
		return;
	}
	// on_attacked: a motivation that fights answers an enemy, whatever order the
	// unit walks; a fight or a cast order keeps going (ai.gd skips "attack", "cast").
	if (Attacker->IsAlive() && CanFight() && IsHostile(Attacker) && EngagesByItself() && State != EState::Fighting
		&& (State != EState::Casting || CastPhase == 2) && State != EState::Fleeing)  // a cast's clip has no order left
	{
		StopMovement();
		bSwarm = false;
		Fight(Attacker);
		Me->CrossAtDraw();
	}
}

void AEIUnitAI::Notice(AEIUnit* Other)
{
	bool bKnown = false;
	Noticed.Add(Other, &bKnown);
	AEIUnit* U = Unit();
	// ai.gd perceive: every newly noticed enemy of an NPC is a call for help.
	if (!bKnown && U && !U->bPlayerUnit && !EIArenaHooks::IsArena(U) && IsHostile(Other))
	{
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->CallForHelp(U, Other);
		}
	}
}

void AEIUnitAI::RefreshNoticeCandidates()
{
	NoticeCandidates.Reset();
	FriendCandidates.Reset();
	NoticeCandidatesDue = SimNow() + double((EITestRolls::Roll(EITestRolls::EPurpose::Notice, Unit(), [] { return FMath::Rand(); }) & 3) + 8) * 0.055;
	const AEIUnit* U = Unit();
	const AEIPlayGameMode* Mode = GetWorld() ? GetWorld()->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
	if (!U || !Mode)
	{
		return;
	}
	const FVector Here = EILogicAt(U);
	// _notice_candidates: the cells up to the first D reaching p, whoever stands in them.
	const double Senses = double(SensesCm(*U)) / 100.0;  // sense(2) with its buffs (CL-202)
	const int32 CellX = ei::campaignai::noticeCell(float(Here.X / 100.0)), CellY = ei::campaignai::noticeCell(float(-Here.Y / 100.0));
	TArray<AEIUnit*> Listed;
	std::vector<std::pair<int, int>> Offsets;
	// GH-302: a screen session keeps the guests' heroes out of Mode->Units (the host's records), but they stand in
	// the zone like any unit (world.gd notice_units_near walks every unit), so they are candidates too.
	TArray<AEIUnit*> Field = Mode->Units;
	if (const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
		for (AEIUnit* G : Session->GuestHeroes())
			if (G && G->GetWorld() == GetWorld()) Field.AddUnique(G);
	for (AEIUnit* E : Field)
	{
		if (!E || E == U)
		{
			continue;
		}
		const FVector There = EILogicAt(E);
		const int DX = ei::campaignai::noticeCell(float(There.X / 100.0)) - CellX, DY = ei::campaignai::noticeCell(float(-There.Y / 100.0)) - CellY;
		if (ei::campaignai::noticeCellListed(Senses * 2.0 / 32.0, DX, DY))
		{
			Listed.Add(E);
			Offsets.push_back({DX, DY});
		}
	}
	// world.gd notice_units_near: the original's cell order, not the registry's (Port audit AUD-62b310f).
	for (const size_t I : ei::campaignai::noticeOrder(Offsets))
	{
		AEIUnit* E = Listed[int32(I)];
		FriendCandidates.Add(E);
		// 5ca5a0 / ai.gd perceive: an NPC discovers living hostiles and party units, a party unit every living unit;
		// hostility is asked again only for the help call and the fight (Port audit AUD-ef3b3ab).
		if (E->IsAlive() && (U->bPlayerUnit || E->bPlayerUnit || IsHostile(E)))
		{
			NoticeCandidates.Add(E);
		}
	}
}

void AEIUnitAI::NoticedTick()
{
	const AEIUnit* U = Unit();
	if (!U || EIArenaHooks::IsArena(U))
	{
		return;
	}
	// player_perceive: the list is pruned first, then the new ones join; what joins stays for this tick.
	const FVector At = EILogicAt(U);
	for (auto It = Noticed.CreateIterator(); It; ++It)
	{
		AEIUnit* E = It->Get();
		if (!E || !E->IsAlive())
		{
			It.RemoveCurrent();
			continue;
		}
		// Original 5caa00: living hostiles stay known to NPCs; detection range
		// is for discovery, not an already provoked pursuit.
		const bool bHostile = IsHostile(E);
		const AEIUnitAI* EAI = Cast<AEIUnitAI>(E->GetController());
		const bool bFightsThis = EAI && EAI->State == EState::Fighting && EAI->Target.Get() == U;  // _fights: it is after this unit
		const float D = FVector::Dist(At, EILogicAt(E));
		if (!ei::campaignai::keepsNoticed(U->bPlayerUnit, bHostile, bFightsThis, D, NoticeRadius(E, !U->bPlayerUnit), ei::campaignai::lifeReachCm(U->LifeSense(), E->LifeDetect(), U->bPlayerUnit)))
		{
			if (bHostile)
			{
				Suspect(EILogicAt(E), ei::play::HitSuspicion, -2.0f);
			}
			It.RemoveCurrent();
		}
	}
	// unit.gd: a story walk (an NPC's order) neither thinks nor looks until it ends.
	const bool bStoryWalk = !U->bPlayerUnit && State == EState::Ordered;
	// player_perceive looks every tick. The sight sense alone answers in its own time
	// (seconds, in the checks), so it cannot be what discovers a unit.
	if (!bStoryWalk)
	{
		if (SimNow() >= NoticeCandidatesDue)
		{
			RefreshNoticeCandidates();
		}
		for (const TWeakObjectPtr<AEIUnit>& Candidate : NoticeCandidates)
		{
			AEIUnit* E = Candidate.Get();
			if (E && E->IsAlive() && !Noticed.Contains(Candidate) && SensesNow(E))
			{
				Notice(E);
			}
		}
		// player_perceive: a party observer scans everyone and files a dead unit it perceives under seen_corpses
		// (IsUnitVisible's visible group and the fog read them; Port audit AUD-0bd6cae: nothing filled them).
		if (U->bPlayerUnit)
		{
			for (const TWeakObjectPtr<AEIUnit>& Candidate : FriendCandidates)
			{
				AEIUnit* E = Candidate.Get();
				if (E && !E->IsAlive() && !E->bScriptHidden && !SeenCorpses.Contains(Candidate) && SensesNow(E))
				{
					SeenCorpses.Add(Candidate);
				}
			}
		}
	}
}

void AEIUnitAI::AddKnownTo(TArray<AActor*>& Out) const
{
	const AEIUnit* U = Unit();
	// ai.gd reads the noticed list and nothing else: the sight sense answers on its own schedule, and past
	// the rule that a story walk does not look. It still drives the arena, which has no noticed list.
	if (const UAIPerceptionComponent* P = PerceptionComponent.Get(); P && EIArenaHooks::IsArena(U))
	{
		P->GetCurrentlyPerceivedActors(UAISense_Sight::StaticClass(), Out);
	}
	EIArenaHooks::Known(const_cast<AEIUnit*>(U), Out);
	for (const TWeakObjectPtr<AEIUnit>& E : Noticed)
	{
		if (AEIUnit* Live = E.Get())
		{
			Out.AddUnique(Live);
		}
	}
}

void AEIUnitAI::NoticedUnits(TArray<AEIUnit*>& Out, bool bIncludePendingDeaths) const
{
	for (const TWeakObjectPtr<AEIUnit>& E : Noticed)
	{
		AEIUnit* Live = E.Get();
		if (Live && (bIncludePendingDeaths || Live->IsAlive()))
		{
			Out.Add(Live);
		}
	}
}

bool AEIUnitAI::HasNoticed(const AEIUnit* Other) const
{
	return Other && Noticed.Contains(const_cast<AEIUnit*>(Other));
}

bool AEIUnitAI::HasNoticedHostile() const
{
	TArray<AActor*> Known;
	AddKnownTo(Known);
	for (AActor* A : Known)
	{
		const AEIUnit* E = Cast<AEIUnit>(A);
		if (E && E->IsAlive() && IsHostile(E))
		{
			return true;
		}
	}
	return false;
}

const AEIUnit* AEIUnitAI::NearestNoticedHostile() const
{
	TArray<AActor*> Known;
	AddKnownTo(Known);
	const AEIUnit* U = Unit();
	const AEIUnit* Best = nullptr;
	double BestD = TNumericLimits<double>::Max();
	for (AActor* A : Known)
	{
		const AEIUnit* E = Cast<AEIUnit>(A);
		if (U && E && E->IsAlive() && IsHostile(E))
		{
			const double D = FVector::DistSquared2D(EILogicAt(E), EILogicAt(U));
			if (D < BestD)
			{
				Best = E;
				BestD = D;
			}
		}
	}
	return Best;
}

bool AEIUnitAI::WillWalk() const
{
	if (GetMoveStatus() != EPathFollowingStatus::Idle)
	{
		return true;
	}
	const AEIUnit* U = Unit();
	const AEIUnit* T = Target.Get();
	// One standing to let its target come is idle (_set_action), and crosses to its combat stance.
	return State == EState::Fighting && U && T && T->IsAlive() && !bWaitingForTarget
		&& FVector::Dist2D(EILogicAt(U), EILogicAt(T)) > Reach(T);
}

bool AEIUnitAI::CanReactFor(float Seconds) const
{
	// _can_react_for: not when standing in an attack whose next strike comes first.
	return !(State == EState::Fighting && GetMoveStatus() != EPathFollowingStatus::Moving && Cooldown < Seconds);
}

void AEIUnitAI::OnDied()
{
	if (HeroOrderTrace) HeroOrderTrace->Event(*this, TEXT("ai_on_died_before_transition"));
	ClearUICombat();
	State = EState::Dead;
	DeferredMove = EDeferredMove::None;
	RetryUntil = -1.0;
	// unit.gd die(): orders.clear(), a direct attack waiting for its swing with them (direct_bow_orc tick 229).
	CancelDirectInput();
	bDirectStrikeDue = false;
	DirectImpactIn = -1.0f;
	DirectStrikeWeapon = {};
	DetachedBlowIn = -1.0f;
	bBlowCommitted = false;
	StopMovement();
	Target.Reset();
	GetPerceptionComponent()->SetSenseEnabled(UAISense_Sight::StaticClass(), false);
}

void AEIUnitAI::OnTargetPerception(AActor* Actor, FAIStimulus Stimulus)
{
	if (HeroOrderTrace) HeroOrderTrace->Perception(*this, Actor, Stimulus.WasSuccessfullySensed(), Stimulus.Type == UAISense::GetSenseID<UAISense_Sight>());
	AEIUnit* U = Unit();
	AEIUnit* Other = Cast<AEIUnit>(Actor);
	if (!EIArenaHooks::Scope(U, Other, true)) return;
	// Neutral units are perceived as well; only a hostile one is noticed.
	if (!U || !Other || !Other->IsAlive() || !Stimulus.WasSuccessfullySensed() || !IsHostile(Other))
	{
		return;
	}
	if (Other->bPlayerUnit && !U->bPlayerUnit)
	{
		++PartySighted;
		const float D = FVector::Dist(EILogicAt(U), EILogicAt(Other));
		FirstPartySightDistance = FirstPartySightDistance < 0.0f ? D : FMath::Min(FirstPartySightDistance, D);
	}
	// Outside the arena NoticedTick looks, on the logic tick; this event has no schedule of its own to keep.
	if (!EIArenaHooks::IsArena(U))
	{
		return;
	}
	if (U->bPlayerUnit || State != EState::Ordered)
	{
		Notice(Other);
	}
	// The party engages through its own check (ai.gd _player_target, Tick). A
	// story walk does not stop to think on sight (unit.gd); a revenge unit waits for a blow.
	if (!U->bPlayerUnit && IsFree() && State != EState::Looting && State != EState::Casting && EngagesOnNotice() && EngagesByItself())
	{
		Fight(Other);
	}
}

void AEIUnitAI::Fight(AEIUnit* NewTarget)
{
	if (!EIArenaHooks::Scope(Unit(), NewTarget, true)) return;
	AEIUnit* U = Unit();
	if (!U || !NewTarget)
	{
		return;
	}
	StrikeAim = -1;
	bAttackRun = false;
	if (State != EState::Fighting || Target.Get() != NewTarget)
	{
		ChaseGoal.Reset();
		// GH-349. WillWalk can run between the order and Approach's first tick. Only
		// the previous opponent was coming to us, so let this fight decide anew.
		bWaitingForTarget = false;
		FightIssuedTick = LogicTick();
	}
	Target = NewTarget;
	bAiCast = false;
	if (State != EState::Fighting)
	{
		// PAR-2d32bee: a loot, steal or lever countdown (ImpactIn of the use clip, never a committed blow) ends with
		// the use it timed, as every other order ends it (DetachBlow). FightTick counted it down and landed it as a
		// free blow on the new target: a hit roll with no swing and no cooldown, then the normal strike.
		DetachBlow();
		RouteIndex = 0;
		AlertBy(2);
		UEIAudioSubsystem::React(U, ei::acks::NPC_AGGRESSION);  // entering Aggression
	}
	State = EState::Fighting;
	Glances.Reset();
	// The attack order's combat flag runs any unit outside the party; a party
	// unit approaches at its gait (SyncMoveModes; OrderAttack adds the double-click).
	U->bRunning = ei::play::orderRuns(true, U->bPlayerUnit, U->bGaitRun, false, true);
	RepathIn = 0.0f;
}

float AEIUnitAI::Reach(const AEIUnit* T) const
{
	// ActionDistance (decompile 0x54c070, a unit target; rebuild combat.cpp:250-257): both body radii plus the weapon's
	// or the natural range, for every attack. PAR-38858e1: a ranged attacker shot from its bare range (Godot's
	// ai.gd reach), about a metre closer than the original.
	return MeleeReach(T, Unit()->Stats.Range);
}

float AEIUnitAI::MeleeReach(const AEIUnit* T, float WeaponRange) const
{
	const AEIUnit* U = Unit();
	// melee_reach: both body radii + max(weapon / natural range, 0.6 m, 0.2 m between two player units).
	return U->BodyRadius() + T->BodyRadius() + FMath::Max(WeaponRange, U->bPlayerUnit && T->bPlayerUnit ? 20.0f : 60.0f);
}

AEIUnit* AEIUnitAI::NextEnemy() const
{
	TArray<AActor*> Seen;
	AddKnownTo(Seen);
	AEIUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	for (AActor* A : Seen)
	{
		AEIUnit* E = Cast<AEIUnit>(A);
		const float D = E ? FVector::DistSquared(EILogicAt(E), EILogicAt(GetPawn())) : 0.0f;
		if (E && E->IsAlive() && !E->bScriptHidden && IsHostile(E) && !IsAiIgnored(E) && D < BestD)
		{
			Best = E;
			BestD = D;
		}
	}
	return Best;
}

AEIUnit* AEIUnitAI::EngageTarget()
{
	const AEIUnit* U = Unit();
	if (!U || EIArenaHooks::IsArena(U))
	{
		return NextEnemy();
	}
	if (U->bPlayerUnit)
	{
		return PartyTarget();
	}
	return EngagesOnNotice() ? NextEnemy() : nullptr;
}

float AEIUnitAI::SensesCm(const AEIUnit& E)
{
	const AEIUnitAI* AI = Cast<AEIUnitAI>(E.GetController());
	return FMath::Max(AI ? AI->SightRadius() * E.SightFactor() : E.SightCm() * E.SightFactor(), E.LifeSense() * 100.0f);
}

bool AEIUnitAI::InAggression(const AEIUnit* Other) const
{
	const AEIUnitAI* AI = Other && !Other->bPlayerUnit ? Cast<AEIUnitAI>(Other->GetController()) : nullptr;
	if (!AI || !AI->Mots.fight)
	{
		return false;
	}
	if (AI->Mots.revenge && AI->State != EState::Fighting && AI->State != EState::Casting)
	{
		return false;  // a revenge unit is only in Aggression while it answers a blow
	}
	// The player motivation's candidate test (0x5d4170 over 0x5cb480): the NPC notices a living unit it hates
	// (its alert byte, brain+0x18c) and the target its Aggression chose (0x5d5f20) is of a side this unit counts as
	// an ally. That pick is always one it hates (0x5cb260 -> 0x530150): a script's Attack on a unit it does not
	// hate is not it. CL-153: gz1h's Attack(Horror, Kir) while side 6 is neutral to the players made the Horror,
	// fighting the Portal guards, a candidate for every aggressive hero near it; the original's Horror picks a guard.
	if (!AI->HasNoticedHostile())
	{
		return false;
	}
	if (AI->State == EState::Fighting && AI->Target.IsValid())
	{
		const AEIUnit* Pick = AI->IsHostile(AI->Target.Get()) ? AI->Target.Get() : AI->NearestNoticedHostile();
		return Pick && Unit()->RelationToSide(Pick->Side) == 0;
	}
	return true;
}

AEIUnit* AEIUnitAI::SwarmTarget() const
{
	const AEIUnit* U = Unit();
	TArray<AActor*> Seen;
	AddKnownTo(Seen);
	AEIUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	for (AActor* A : Seen)
	{
		AEIUnit* E = Cast<AEIUnit>(A);
		if (!E || !E->IsAlive() || E->bPlayerUnit || !IsHostile(E)
			|| !ei::play::swarmCandidate(float(FVector::Dist2D(EILogicAt(E), SwarmPoint)) / 100.0f, InAggression(E)))
		{
			continue;
		}
		const float D = FVector::DistSquared(EILogicAt(E), EILogicAt(U));
		if (D < BestD)
		{
			Best = E;
			BestD = D;
		}
	}
	return Best ? Best : PartyCallTarget();
}

bool AEIUnitAI::PlayerRules() const
{
	const AEIUnit* U = Unit();
	const bool bPost = LogicModel == 1 || LogicModel == 2 || LogicModel == 3 || LogicModel == 5 || LogicModel == 6;
	return U && (U->bPlayerUnit ? !(bScriptCalm && bPost) : Mots.player && !bPost);
}

AEIUnit* AEIUnitAI::PartyCallTarget() const
{
	const AEIUnit* U = Unit();
	if (!U || !PlayerRules())
	{
		return nullptr;
	}
	AEIUnit* Best = nullptr;
	float BestD = TNumericLimits<float>::Max();
	const int64 Commander = EICoopCommand::Commander(U);
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (*It == U || !It->IsAlive() || It->bPlayerUnit != U->bPlayerUnit) continue;
		const AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController());
		AEIUnit* E = AI && AI->State == EState::Fighting ? AI->Target.Get() : nullptr;
		if (!E || !E->IsAlive() || E->bPlayerUnit == U->bPlayerUnit || !IsHostile(E)
			|| !ei::play::answersPartyCall(float(FVector::Dist2D(EILogicAt(*It), EILogicAt(U))) / 100.0f))
		{
			continue;
		}
		// PlayerCallForHelp listens to the current commander's units. Unowned NPCs use their side.
		if (Commander >= 0 ? EICoopCommand::Commander(*It) != Commander : It->Side != U->Side) continue;
		const float D = FVector::DistSquared(EILogicAt(E), EILogicAt(U));
		if (D < BestD)
		{
			Best = E;
			BestD = D;
		}
	}
	return Best;
}

void AEIUnitAI::ShotArrives(AEIUnit* T, const ei::direct::Shot& Record)
{
	ResolveHitWith(T, &Record, true, false);
}

// BuildAttackHit (0054f630) replaces a player's attack record at mode
// two and above. An in-flight attack keeps the record it already rolled.
static bool ScriptedWholeBodyHit(const AEIUnit& U)
{
	return U.bPlayerUnit && AEIPlayGameMode::GodModeLevelFor(U) >= 2;
}

bool AEIUnitAI::RollBlow(AEIUnit* T, int32 Aim, bool bBackstab, const ei::direct::Shot* Carried,
	const FEISavedDirectWeapon* DirectWeapon)
{
	AEIUnit* U = Unit();
	const FEIUnitStats& A = U->Stats;
	// Original 00522b80 tests fire, acid and lightning on the prepared attack.
	const auto DamageFactor = [&](int32 Index)
	{
		if (Carried) return Carried->types[Index];
		if (DirectWeapon) return DirectWeapon->DamageTypes.IsValidIndex(Index) ? DirectWeapon->DamageTypes[Index] : 0.0f;
		// The prepared attack's types: a named unit's held item, as the blow samples (BlowDamageRange, PAR-274086e).
		float RangeMin = 0, RangeMax = 0;
		TArray<float> RangeTypes;
		U->BlowDamageRange(RangeMin, RangeMax, RangeTypes);
		return RangeTypes.IsValidIndex(Index) ? RangeTypes[Index] : 0.0f;
	};
	if ((!Carried && ScriptedWholeBodyHit(*U)) ||
		DamageFactor(3) != 0.0f || DamageFactor(4) != 0.0f || DamageFactor(5) != 0.0f)
	{
		LastHitAdjust = FVector2D::ZeroVector;
		return true;
	}
	const FEIUnitStats& D = T->Stats;
	std::optional<ei::direct::Accuracy> Accuracy;
	if (DirectWeapon) Accuracy = ei::direct::Accuracy{DirectWeapon->AttackRating, DirectWeapon->HitRandom};
	else if (Carried) Accuracy = Carried->accuracy;
	const float Spread = Accuracy ? Accuracy->spread : A.HitRandom;
	const int32 B = ei::play::hitSpreadSteps(Spread);
	// strike_roll: a backstab lands without a roll.
	const int32 Residue = !bBackstab && Spread > 0.0f ? EITestRolls::Roll(EITestRolls::EPurpose::Hit, U, [&] { return EIArenaHooks::RandomRange(U, 0, B); }) : 0;
	// attack_value / defence_value: the ratings x the difficulty (unnamed units).
	const int32 Level = EIArenaHooks::Difficulty(U, EIDifficultyLevel());
	// Named units holding a weapon item rate from it; bows defend nothing (AEIUnit::AttackRating / DefenceRating).
	const int32 AttackValue = Accuracy ? Accuracy->rating : U->AttackRating(Level);
	const int32 DefenceValue = T->DefenceRating(Level);
	DifficultyRolls += (!Accuracy && AttackValue != int32(A.ToHit)) || DefenceValue != int32(D.Parry) ? 1 : 0;
	// Use the units' footing so a raised floor contributes to the original 3D distance.
	FVector Separation = EILogicAt(T) - EILogicAt(U);
	Separation.Z = T->FeetLocation().Z - U->FeetLocation().Z;
	const float HitDistance = float(Separation.Length() / 100.0);
	// 555bd0 adds AttackParams.speed (weapon weight), not the attack rate (ACC-edd7267).
	const auto HitSpeed = [](const AEIUnit* X)
	{
		return ei::play::hitSpeed(ei::play::namedUnit(X->ScriptId, X->bPlayerUnit), X->Stats.bArmed,
			X->Stats.HeldWeaponWeight, X->Stats.ProtoWeaponWeight);
	};
	const ei::Vec2 Adjust = ei::play::hitAdjustment(HitDistance, T->UseRadius(), HitSpeed(U), HitSpeed(T));
	LastHitAdjust = FVector2D(Adjust.x, Adjust.y);
	return bBackstab || ei::play::hitRoll(AttackValue, Spread, Residue, Adjust, ei::play::aimPenalty(Aim)) >= float(DefenceValue);
}

void AEIUnitAI::ResolveHit(AEIUnit* T, const ei::direct::Shot* Carried, bool bBackstab)
{
	ResolveHitWith(T, Carried, false, bBackstab);
}

AEIUnitAI::FBlowDamage AEIUnitAI::SampleBlowDamage(bool bBackstab, const FEISavedDirectWeapon* DirectWeapon) const
{
	AEIUnit* U = Unit();
	const FEIUnitStats& A = U->Stats;
	// AUD-f0e3349: a named unit's held item supplies the damage and factors (54f630); the arena keeps its budget.
	// The range shared with the unit panel (AEIUnit::BlowDamageRange, PAR-274086e).
	float RangeMin = 0, RangeMax = 0;
	TArray<float> RangeTypes;
	const bool bNamed = !DirectWeapon && U->BlowDamageRange(RangeMin, RangeMax, RangeTypes);
	const float Min = DirectWeapon ? DirectWeapon->DamageMin : RangeMin;
	const float Max = DirectWeapon ? DirectWeapon->DamageMax : RangeMax;
	const auto& Types = DirectWeapon ? DirectWeapon->DamageTypes : RangeTypes;
	const float BackstabPerk = DirectWeapon ? DirectWeapon->BackstabPerk : A.BackstabPerk;
	float Damage;
	if (EIArenaHooks::IsArena(U))
	{
		Damage = FMath::Lerp(Min, Max, EIArenaHooks::Random(U));
	}
	else if (EITestRolls::On())
	{
		Damage = FMath::Lerp(Min, Max, float(EITestRolls::ValueByStrike(EITestRolls::EPurpose::Damage, U)));
	}
	else if (bNamed)
	{
		Damage = FMath::FRandRange(Min, Max);  // the held item's continuous sampler (0x6a2da0)
	}
	else
	{
		// The prototype's whole hundredths of its range, no draw without one (54f630, AUD-77162e8).
		const int32 Steps = ei::play::damageSteps(Max - Min);
		Damage = Steps > 0 ? ei::play::damageAt(Min, FMath::RandRange(0, Steps - 1)) : Min;
	}
	FBlowDamage Result;
	Result.Raw = U->ScaleBlowDamage(Damage);
	for (int32 I = 0; I < int32(Result.Types.size()); ++I)
	{
		Result.Types[I] = Types.IsValidIndex(I) ? Types[I] : (I == 2 ? 1.0f : 0.0f);
	}
	Result.BackstabFactor = bBackstab ? ei::play::backstabFactor(BackstabPerk) : 1.0f;
	Result.bRanged = DirectWeapon ? DirectWeapon->bRanged : A.bRanged;
	Result.bShotFlies = Result.bRanged && (DirectWeapon || ei::play::shotCarriesBlow(U->Stats.HeldWeaponType));
	if (ScriptedWholeBodyHit(*U))
	{
		// ResetDamageInfo (00522b40): 0x7c23d70a, all seven types, all
		// locations. Keep the attack's melee or ranged delivery.
		Result.Raw = 3.40282359e36f;
		Result.Types.fill(1.0f);
		Result.BackstabFactor = 1.0f;
		Result.bAllLocations = true;
	}
	return Result;
}

void AEIUnitAI::ResolveHitWith(AEIUnit* T, const ei::direct::Shot* Carried, bool bArrival, bool bCommittedBackstab,
	const FGuid& LaunchWeapon, const FBlowDamage* Committed, const FEISavedDirectWeapon* DirectWeapon)
{
	if (!EIArenaHooks::Scope(Unit(), T, true)) return;
	AEIUnit* U = Unit();
	const bool bRanged = DirectWeapon ? DirectWeapon->bRanged : Committed ? Committed->bRanged : U->Stats.bRanged;
	// PAR-f6bed84 (Q-172, owner 2026-12-09): game.exe 0x54f450 launches a missile only from a held bow or crossbow;
	// a natural ranged attack (the goblin sling, the unmodr dart) lands at the hit frame like a blow, and the client
	// draws no stone or dart, only the clip (desktop-ff9osgi's game.exe check, 2026-12-09). Before: its damage flew in
	// a missile.
	const bool bProjectile = bRanged && !Carried && (DirectWeapon || (Committed ? Committed->bShotFlies
		: ei::play::shotCarriesBlow(U->Stats.HeldWeaponType)));
	const bool bBackstab = bCommittedBackstab && !Carried && !bRanged;
	if (!bArrival)
	{
		++Strikes;
		if (UEIHostilitySubsystem* Net = !bBackstab ? UEIHostilitySubsystem::Get(this) : nullptr)
		{
			// _strike noise: detect(3), the buffs included.
			Net->Noise(U, U->HearingDetect() * 2.0f);
		}
	}
	const int32 Aim = Carried ? Carried->aim : bRollCarried ? CarriedAim : T == Target.Get() ? StrikeAim : -1;
	// _resolve_hit: the weapon's enchantment after the blow or the launch, hit
	// or miss; then (549ec0), once the aimed part is no longer intact, the
	// order's later blows are unaimed: after a miss, a blow at a part already
	// gone, or a shot's launch too (the part as it stands before the arrow lands).
	ON_SCOPE_EXIT
	{
		if (bArrival) return;  // the launch's, already done
		if (Carried || DirectWeapon) U->WeaponSpellFromShot(T, LaunchWeapon);
		else U->WeaponSpell(T);
		if (!Carried)
		if (Aim >= 0 && StrikeAim == Aim && ei::play::aimAfterBlow(T->Body, Aim) < 0)
		{
			StrikeAim = -1;
			++AimDropped;
		}
	};
	// An ordered swing or shot has already rolled. A direct shot checks its launch damage types at contact.
	const bool bLands = bArrival || (bRollCarried && !Carried ? bCarriedLands : RollBlow(T, Aim, bBackstab, Carried, DirectWeapon));
	if (!bArrival)
	{
		AimedBlows += Aim >= 0 ? 1 : 0;
	}
	// The shot uses the committed attacker record. The victim's armour and
	// body are evaluated when the shot arrives.
	if (bProjectile)
	{
		const FBlowDamage Damage = Committed ? *Committed : SampleBlowDamage(false);
		// 0x54f970 / 0x54f450: the part flies in the arrow's record, rolled now if not aimed; 0x525070 refuses it if
		// it is gone on arrival (AUD-fdbd701). A miss keeps -1.
		const int32 Part = bLands && Aim < 0 && !Damage.bAllLocations ? ei::play::strikePart(T->Body, Aim, BodyPartDraw(T, U)) : Aim;
		ei::direct::Shot Record{Damage.Raw, Damage.Types, Part};
		Record.allLocations = Damage.bAllLocations;
		// AUD-d59c337: a miss rolled at the swing's start sounded at the clip's sound frame; one rolled now sounds now.
		if (!bLands && !(bRollCarried && !Carried))
		{
			UEIAudioSubsystem::Miss(U);
		}
		Shoot(T, bLands, Record);
		return;
	}
	if (!bLands)
	{
		// unit_sounds.gd: a character's missed blow sounds "weapons\miss.wav", at the clip's sound frame when the miss was
		// rolled at the swing's start (AUD-d59c337), else now.
		if (!(bRollCarried && !Carried)) UEIAudioSubsystem::Miss(U);
		if (AEIUnitAI* TAI = Cast<AEIUnitAI>(T->GetController()))
		{
			TAI->HateAttacker(U);
			TAI->OnAttacked(U);
		}
		return;
	}
	++Hits;
	// Combat.melee: the struck armour spells as the blow lands (a shot's when it arrives).
	if (!bProjectile)
	{
		T->ArmorSpells(true);
		if (!T->IsAlive())
		{
			return;
		}
	}
	FBlowDamage Damage;
	if (!Carried) Damage = Committed ? *Committed : SampleBlowDamage(bBackstab, DirectWeapon);
	const float Raw = Carried ? Carried->raw : Damage.Raw;
	const std::array<float, 7>& Types = Carried ? Carried->types : Damage.Types;
	// PAR-0d7af67: the part drawn when the swing was planned, struck as it stands now (nothing if it was severed).
	const int32 Struck = !Carried && Aim < 0 && Damage.Part >= 0 ? Damage.Part : Aim;
	ApplyLandedHit(this, T, Raw, Types, Struck, bBackstab, Damage.BackstabFactor, (EILogicAt(T) - EILogicAt(U)).GetSafeNormal(),
		Struck != Aim, Carried ? Carried->allLocations : Damage.bAllLocations);
}

void AEIUnitAI::ApplyLandedHit(AEIUnitAI* Self, AEIUnit* T, float Raw, const std::array<float, 7>& Types, int32 Aim,
	bool bBackstab, float BackstabFactor, const FVector& Direction, bool bPlannedPart, bool bAllLocations)
{
	AEIUnit* U = Self ? Self->Unit() : nullptr;
	if (bAllLocations)
	{
		// UnitStats::ApplyHit location 6 divides the hit among all working
		// parts. Use the normal damage gate (including co-op and immunity).
		FEIHitDamageEvent Event;
		Event.Damage = Raw;
		Event.ShotDirection = Direction;
		Event.DamageTypeClass = UDamageType::StaticClass();
		Event.HitInfo.Item = INDEX_NONE;
		Event.HitFlags = 4;
		T->TakeDamage(Raw, Event, Self, U);
		return;
	}
	AEIUnit* Context = U ? U : T;  // the arena's difficulty, rolls and armour floor: either side is in it
	const FEIUnitStats& D = T->Stats;
	const int32 Level = EIArenaHooks::Difficulty(Context, EIDifficultyLevel());
	std::array<float, 7> Armour{};
	for (int32 I = 0; I < 7; ++I)
	{
		Armour[I] = T->Protection(I);  // natural armour plus fire / acid / lightning protection effects
	}
	// Combat.absorb: the natural armour x the difficulty's Absorption (outside the party).
	const float ArmourK = ei::play::difficulty(Level, ei::play::DifficultyKey::Absorption,
		ei::play::namedUnit(T->ScriptId, T->bPlayerUnit), T->bPlayerUnit);
	for (float& V : Armour)
	{
		V *= ArmourK;
	}
	const int32 Part = ei::play::aimedPart(T->Body, Aim, BodyPartDraw(T, Context));
	if (Self)
	{
		Self->LastHitPart = Part;
	}
	if (Part < 0)
	{
		if (Self)
		{
			++(bPlannedPart ? Self->PlannedPartGoneBlows : Self->AimGoneBlows);
		}
		// The aimed part is gone (ACC-24b89a2): game.exe 5254b0 first takes the natural protection off each type and
		// wears the weapon by what it stopped, then 525070 refuses the part (state < 2) and nothing is damaged. 553f40
		// answers that 0 as it answers a blow the armour stopped: the diplomacy hit and the victim's alert. Before, the
		// port returned here with no wear and no answer.
		const ei::play::HitAbsorb Stopped = ei::play::absorbHit(Raw, Types, Armour, {},
			EIArenaHooks::ArmorMinimum(Context, UEIGameplaySettings::ArmorMinimumFraction()), 1.0f);
		FEIHitDamageEvent Event;
		Event.Damage = 0.0f;
		Event.ShotDirection = Direction;
		Event.DamageTypeClass = UDamageType::StaticClass();
		Event.HitInfo.Item = INDEX_NONE;
		Event.HitFlags = Types[5] != 0.0f ? 4 : 0;
		T->TakeDamage(0.0f, Event, Self, U);
		if (U && !T->Invulnerable())
		{
			U->WearWeapon(Stopped.wear.weapon);
		}
		return;
	}
	if (Self)
	{
		Self->AimedPartHits += !bPlannedPart && Aim >= 0 && Part == Aim ? 1 : 0;
	}
	const int32 Group = ei::play::partGroup(Part);
	// The layers worn on that group, outer first, broken pieces left out (Combat.worn_layers): a hero's pieces, and a
	// keyed human map unit's kit (PAR-021a3b8, DamageSlot 0x525070); no other unit's layers absorb.
	std::vector<ei::play::WornLayer> Pieces;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(T);
	const TArray<FString>& Worn = T->WornArmors();
	const bool bOwnPieces = &Worn == &T->Armors;
	if (!Worn.IsEmpty() && Data && Data->Game().db)
	{
		std::vector<std::string> Ids;
		std::vector<float> Lost;
		for (int32 I = 0; I < Worn.Num(); ++I)
		{
			Ids.push_back(TCHAR_TO_UTF8(*Worn[I]));
			Lost.push_back(bOwnPieces && T->ArmorWear.IsValidIndex(I) ? T->ArmorWear[I] : 0.0f);
		}
		Pieces = ei::play::wornLayerItems(*Data->Game().db, Ids, Group, &Lost);
	}
	// The optional armour formula keeps 20 % of each incoming type (Combat.armor_minimum); then the backstab's
	// x (BackstabAdd + the bs perk / 100), the per-type damage too.
	const ei::play::HitAbsorb Hit = ei::play::absorbHit(Raw, Types, Armour, Pieces,
		EIArenaHooks::ArmorMinimum(Context, UEIGameplaySettings::ArmorMinimumFraction()), bBackstab ? BackstabFactor : 1.0f);
	const std::array<float, 7>& Left = Hit.perType;
	const ei::play::Wear& Wear = Hit.wear;
	const float WithWorn = Hit.damage;
	const float Armoured = Hit.armoured;
	if (const float Plain = Hit.plain; Armoured > Plain + 1e-4f)
	{
		++ArmorFloorBlows;
		ArmorFloorAdded += Armoured - Plain;
		if (ArmorFloorLog.Num() < 6)
		{
			auto Row = [](const std::array<float, 7>& V)
			{
				return FString::Printf(TEXT("%g,%g,%g,%g,%g,%g,%g"), V[0], V[1], V[2], V[3], V[4], V[5], V[6]);
			};
			FString LayerText;
			for (const ei::play::WornLayer& L : Pieces)
			{
				LayerText += Row(L.sum) + TEXT(";");
			}
			ArmorFloorLog.Add(FString::Printf(TEXT("raw=%g types=%s armour=%s layers=%s -> %g %g"), Raw, *Row(Types), *Row(Armour), *LayerText, Plain, Armoured));
		}
	}
	if (bBackstab && Self)
	{
		++Self->Backstabs;
		Self->BackstabDamage += WithWorn;
	}
	if (!Pieces.empty() && Self)
	{
		Self->WornAbsorbed += Hit.wornStopped;  // before the multiplier, at the same floor (AUD-37f3d8f)
	}
	// A point damage event carries the struck part (FHitResult::Item) and the
	// damage per type; a blow the armour stopped still lands with 0.
	FEIHitDamageEvent Event;
	Event.Damage = WithWorn;
	Event.ShotDirection = Direction;
	Event.DamageTypeClass = UDamageType::StaticClass();
	Event.HitInfo.Item = Part;
	Event.Types = Left;
	// hit_flags: 1 a backstab, 4 the original type's electrical factor (before armour).
	Event.HitFlags = (bBackstab ? 1 : 0) | (Types[5] != 0.0f ? 4 : 0);
	const float Applied = T->TakeDamage(WithWorn, Event, Self, U);
	// Combat.apply_wear: the defender's pieces, the attacker's weapon in hand (none once the shooter is gone). A keyed
	// map unit's kit is not its own list: its pieces take no wear here (PAR-021a3b8).
	if (bOwnPieces) T->WearArmor(Wear);
	else
	{
		ei::play::Wear Kept = Wear;
		Kept.armors.clear();
		T->WearArmor(Kept);
	}
	if (U && !T->Invulnerable())  // AUD-017aa7f: no wear on a hit an invulnerable victim rejected
	{
		U->WearWeapon(Wear.weapon);
	}
	if (Applied > 0.0f && T->IsAlive())
	{
		T->ArmorSpells(false);
	}
}

float AEIUnit::LogicHit(const std::array<float, 7>& Types, float ToHit, float Damage, int32 Part)
{
	const int32 Level = EIDifficultyLevel();
	if (!IsAlive() || float(DefenceRating(Level)) > ToHit)
	{
		return 0.0f;
	}
	std::array<float, 7> Armour{};
	const float ArmourK = ei::play::difficulty(Level, ei::play::DifficultyKey::Absorption, ei::play::namedUnit(ScriptId, bPlayerUnit), bPlayerUnit);
	for (int32 I = 0; I < 7; ++I)
	{
		Armour[I] = Protection(I) * ArmourK;
	}
	std::vector<ei::play::WornLayer> Pieces;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Armors.IsEmpty() && Data && Data->Game().db)
	{
		std::vector<std::string> Ids;
		std::vector<float> Lost;
		for (int32 I = 0; I < Armors.Num(); ++I)
		{
			Ids.push_back(TCHAR_TO_UTF8(*Armors[I]));
			Lost.push_back(ArmorWear.IsValidIndex(I) ? ArmorWear[I] : 0.0f);
		}
		Pieces = ei::play::wornLayerItems(*Data->Game().db, Ids, ei::play::partGroup(Part), &Lost);
	}
	std::array<float, 7> Left{};
	ei::play::Wear Wear;
	const float Dealt = ei::play::absorbWear(Damage, Types, Armour, Pieces, EIArenaHooks::ArmorMinimum(this, UEIGameplaySettings::ArmorMinimumFraction()), &Left, &Wear);
	FEIHitDamageEvent Event;
	Event.Damage = Dealt;
	Event.DamageTypeClass = UDamageType::StaticClass();
	Event.HitInfo.Item = Part;
	Event.Types = Left;
	Event.HitFlags = Types[5] != 0.0f ? 4 : 0;
	TakeDamage(Dealt, Event, nullptr, nullptr);
	WearArmor(Wear);
	return Dealt;
}

void AEIUnitAI::Shoot(AEIUnit* T, bool bHit, const ei::direct::Shot& Record)
{
	AEIUnit* U = Unit();
	// ParticleFx.ranged_point: the hand or sling that holds the missile, else
	// in front of the shooter at about chest height.
	const FString Rig = U->Figure ? U->Figure->Template().ToLower() : FString();
	const TCHAR* Mount = Rig == TEXT("unmodr") ? TEXT("rh3.tube00") : Rig == TEXT("unmogo") ? TEXT("sling")
		: U->Figure && U->Figure->WeaponType() == TEXT("bow") ? TEXT("lh3") : TEXT("rh3");
	FVector From;
	if (!U->PartPoint(Mount, From))
	{
		From = EILogicAt(U) + U->GetActorForwardVector() * (U->BodyRadius() + 10.0f)
			+ FVector(0, 0, U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.4f);
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// The exact check starts the arrow at a point both engines agree on: the hand is presentation.
	if (EITestRolls::On())
	{
		EITestRolls::Note(TEXT("arrow"), From);
		if (EITestRolls::bSharedArrowStart)
		{
			From = U->FeetLocation() + FVector(0.0, 0.0, 100.0);
		}
	}
	if (AEIMissile* M = GetWorld()->SpawnActor<AEIMissile>(AEIMissile::StaticClass(), From, FRotator::ZeroRotator, Params))
	{
		M->Launch(U, T, bHit, Record);
		++Shots;
	}
}

void AEIUnitAI::FightTick(float DeltaSeconds)
{
	AEIUnit* U = Unit();
	AEIUnit* T = Target.Get();
	if (ImpactIn >= 0.0f && (ImpactIn -= DeltaSeconds) <= LogicSumSlack)
	{
		// The blow belongs to the swing: its target and planned reach (_pending_hit), on the tick it counts down to.
		ImpactIn = -1.0f;
		AEIUnit* Struck = bBlowCommitted ? BlowTarget.Get() : T;
		float Limit2 = bBlowCommitted ? BlowReach2 : (T ? FMath::Square(Reach(T) + 60.0f) : -1.0f);
		bRollCarried = bBlowCommitted;
		bCarriedLands = bBlowLands;
		CarriedAim = BlowAim;
		const bool bBackstab = bBlowCommitted && bBlowBackstab;
		bBlowCommitted = false;
		if (EIArenaHooks::IsArena(U) && (!Struck || !Struck->IsAlive()))
		{
			// ArenaCombatEffects.redirect_strike rolls again against the new victim.
			Struck = EIArenaHooks::Redirect(U);
			Limit2 = -1.0f;
			bRollCarried = false;
		}
		const FBlowDamage* Committed = bRollCarried && BlowDamage.Raw > 0.0f ? &BlowDamage : nullptr;
		LandBlow(Struck, Limit2, bBackstab, Committed);
		bRollCarried = false;
	}
	// CL-410 (Q-55, owner 2026-11-29): during the wind-up the striker turns toward the unit its blow is for, at its
	// turn rate. Look only: the blow still lands by distance as 549d40's escape test does, and a target that ran
	// behind the striker within the planned limit is still hit, now with the body facing it. The host's facing is
	// the replicated one, so every seat draws the same turn.
	if (ImpactIn >= 0.0f)
	{
		const AEIUnit* Facing = bBlowCommitted ? BlowTarget.Get() : T;
		const FVector To = Facing && Facing->IsAlive() ? EILogicAt(Facing) - EILogicAt(U) : FVector::ZeroVector;
		if (To.SizeSquared2D() > 1.0)
		{
			FRotator R = U->GetActorRotation();
			R.Yaw = FMath::FixedTurn(R.Yaw, To.Rotation().Yaw, U->TurnRate * DeltaSeconds);
			U->SetActorRotation(R);
		}
	}
	// _anim_lock: nothing else happens until the clip has played out.
	if (U->InAction())
	{
		return;
	}
	if (!T || !T->IsAlive())
	{
		// _do_attack: a dead target ends the order; think picks the next one on the next tick.
		if (ImpactIn < 0.0f)
		{
			if (ei::play::forgetsNoticedAfterFight(!U->bPlayerUnit, true))
			{
				Susp = ei::play::Suspicion{};  // AggressionMode::Leave: ForgetNoticed
				++FightEndForgets;
			}
			State = EState::Idle;
			U->bRunning = false;
			RetryIn = 0.0f;
			PartyCallIn = 0.0f;
		}
		return;
	}
	if (!PartyKnows(T))
	{
		StopMovement();
		U->bRunning = false;
		// A committed blow still gets its scheduled contact above; loss must
		// not turn it into another approach or another strike.
		if (ImpactIn >= 0.0f) return;
		++PartyTargetsLost;
		Target.Reset();
		ChaseGoal.Reset();
		State = EState::Idle;
		UEIAudioSubsystem::Ack(U, ei::acks::NO_TARGET);
		return;
	}
	// unit.gd _do_attack: a target of another side that is no enemy (a revenge
	// target, such as a script Attack's) is dropped once out of notice (the lose
	// sight radius, x 1.05), for a suspicion of its spot. A blow under way lands first.
	if (ImpactIn < 0.0f && !U->bPlayerUnit && T->Side != U->Side && !IsHostile(T)
		&& ei::play::dropsLostTarget(true, U->Side, T->Side, false, Sees(T)))
	{
		++LostTargetsDropped;
		const FVector At = EILogicAt(T);
		Target.Reset();
		StopMovement();
		State = EState::Idle;
		U->bRunning = false;
		Suspect(At, ei::play::HitSuspicion, -2.0f);
		return;
	}
	if (!U->bPlayerUnit && Mots.fight && ImpactIn < 0.0f && !U->InAction() && LogicTick() != AiChooseTick && HasAiOptions())
	{
		// rechoose: an Aggression unit once per logic tick, over every noticed
		// enemy and option (not in the middle of a blow); Revenge keeps its attacker.
		AiChooseTick = LogicTick();
		if (AiChoose(EAiFrom::Fight) && (State != EState::Fighting || !Target.IsValid()))
		{
			if (State == EState::Casting && FightIssuedTick == LogicTick())
			{
				CastTick(DeltaSeconds);
			}
			return;
		}
		T = Target.Get();
	}
	const FVector ToTarget = EILogicAt(T) - EILogicAt(U);
	const float Dist = ToTarget.Size2D();
	const float R = Reach(T);
	if (Dist <= R) bArenaOpening = false;
	// _do_attack: a target hidden or up out of reach since the order ends it.
	if (T->bScriptHidden)
	{
		StopMovement();
		Target.Reset();
		ChaseGoal.Reset();
		State = EState::Idle;
		U->bRunning = false;
		return;
	}
	if (ei::play::cannotReachHigh(T->MoveClass(), T->Stats.Altitude, U->Stats.HeldWeaponType))
	{
		++TooHighRefusals;
		StopMovement();
		Target.Reset();
		ChaseGoal.Reset();
		State = EState::Idle;
		U->bRunning = false;
		UEIAudioSubsystem::Ack(U, ei::acks::TOO_HIGH);
		return;
	}
	// ai.gd rechoose: moving combatants reach allies the first call did not.
	if (!U->bPlayerUnit && !EIArenaHooks::IsArena(U) && LogicTick() >= HelpNextTick)
	{
		HelpNextTick = LogicTick() + 26;
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->CallForHelp(U, T);
		}
	}
	const bool bRanged = U->Stats.bRanged;
	const bool bTargetMoving = TargetStepping(T);
	// 54ca40 (GitHub #252): ExecuteOrder 54d960 plans a melee strike on every tick, for every unit, before it
	// approaches: a moving target is struck where it will be at the clip's impact tick (an incoming one before
	// it is in reach), one in reach and in front from where it stands, after the turn. The plan tests the
	// strike line and the height itself; a plan that fails approaches, as the original does.
	// -EINoStrikePlan: strikes only in reach, after a stop and a turn (the port before #252), to compare.
	static const bool bStrikePlans = !FParse::Param(FCommandLine::Get(), TEXT("EINoStrikePlan"));
	// Arena fighters approach until first reach. A predicted impact on an
	// incoming opponent would also stop the opening walk short (unit.gd).
	const bool bPlanning = bStrikePlans && !bArenaOpening && !bRanged && Cooldown <= 0.0f && ImpactIn < 0.0f && U->MoveClass() != 0 && T->MoveClass() != 0
		&& Dist < R + 600.0f;  // the search reaches (round(pi / turn) + 3 + hit) ticks of the target's way
	ei::play::StrikePlan Plan;
	if (bPlanning)
	{
		const FString Weapon = U->Figure ? U->Figure->WeaponType() : FString();
		if (PlannedStrikeClip.IsEmpty() || PlannedClipWeapon != Weapon)
		{
			PlannedStrikeClip = U->PickActionClip(TEXT("attack"));
			PlannedClipWeapon = Weapon;
			KeptPlan = {};
		}
		// 54d960 starts the planned strike as soon as 54ca40 finds it: the unit turns to the plan's point and strikes
		// after its delay, without a new plan on the way (CL-251).
		if (KeptPlan.ok && KeptPlanTarget.Get() == T && LogicTick() <= KeptPlanStartTick)
		{
			Plan = KeptPlan;
			Plan.delay = KeptPlanStartTick - LogicTick();
		}
		else if (PlanMeleeStrike(T, PlannedStrikeClip, Plan))
		{
			KeptPlan = Plan;
			KeptPlanTarget = T;
			KeptPlanStartTick = LogicTick() + Plan.delay;
		}
		else
		{
			KeptPlan = {};
		}
	}
	const bool bHigh = !bRanged && Dist <= R && !MeleeHeightClear(T);
	// CanActFrom (rebuild combat/combat_sight.cpp:160-189): a melee blow needs no living unit in the way and is
	// never struck through one (ACC-4c45a95: the port struck anyway after 2 s); any attack beyond sqrt(10) m
	// needs the AI map's line of sight (ACC-a16fabe). A refused attack approaches or replans.
	const bool bSightClear = Dist > R || AttackSightClear(T);
	SightBlockedAttacks += bSightClear ? 0 : 1;
	const bool bLineClear2 = bSightClear && (bRanged || bPlanning || Dist > R || StrikeClear(T));
	LineBlockedFor = bLineClear2 ? 0.0f : LineBlockedFor + DeltaSeconds;
	const bool bBlocked = !bLineClear2;
	if ((bPlanning ? !Plan.ok : Dist > R) || bBlocked || bHigh || (Cooldown > 0.0f && bTargetMoving))
	{
		if (!bLogicFrame)
		{
			return;  // _approach is part of the unit's tick: it plans on a tick, the step is the grid's
		}
		Approach(T, bHigh ? float(FVector::Dist(EILogicAt(T), EILogicAt(U))) : Dist, R, bBlocked);
		return;
	}
	if (GetMoveStatus() != EPathFollowingStatus::Idle)
	{
		StopMovement();
	}
	// A unit sneaks up and stands up to strike, and its clip plays first.
	if (Cooldown <= 0.0f && ImpactIn < 0.0f && U->Stance != ei::play::StanceStand)
	{
		U->bGaitRun = false;
		StoodToStrike += U->SetStance(ei::play::StanceStand) ? 1 : 0;
		if (U->InAction())
		{
			return;
		}
	}
	// A planned strike turns to the point of the impact.
	const FVector ToStrike = Plan.ok ? FVector(Plan.point.x * 100.0f, Plan.point.y * 100.0f, 0.0f) - FVector(EILogicAt(U).X, EILogicAt(U).Y, 0.0)
		: FVector(ToTarget.X, ToTarget.Y, 0.0);
	FRotator Rot = U->GetActorRotation();
	if (ToStrike.SizeSquared2D() > UE_KINDA_SMALL_NUMBER)
	{
		Rot.Yaw = FMath::FixedTurn(Rot.Yaw, ToStrike.Rotation().Yaw, U->TurnRate * DeltaSeconds);
		U->SetActorRotation(Rot);
	}
	if (ToStrike.SizeSquared2D() > UE_KINDA_SMALL_NUMBER && FMath::Abs(FMath::FindDeltaAngleDegrees(Rot.Yaw, ToStrike.Rotation().Yaw)) > FMath::RadiansToDegrees(0.01f))
	{
		return;  // _do_attack waits for the unit to face its target.
	}
	if (Plan.ok && Plan.delay > 0)
	{
		return;  // the plan's strike starts once the unit faces the point (a delay of 0)
	}
	// A strike starts on a tick, in unit.gd and in the original: on a frame between two, every blow would come
	// up to a tick early, and the sum shows as a strike rate.
	if (!bLogicFrame)
	{
		return;
	}
	if (Cooldown <= 0.0f && ImpactIn < 0.0f && U->StandingCrossDue(U->GetVelocity().Size2D()))
	{
		// _update_pose(true, true): the strike is queried in the combat stance, and a unit relaxed
		// so far crosses first, once the strike can be planned from here.
		bWaitingForTarget = true;
		return;
	}
	if (Cooldown <= 0.0f && ImpactIn < 0.0f)
	{
		// _attack_cd = max(strike delay ticks x TICK, clip length). The blow lands
		// at the ADB record's hit frame (GameUnit._hit_ticks), else half the clip.
		// The clip chosen once: it supplies both the impact horizon and the strike.
		FString StrikeClip = bPlanning ? PlannedStrikeClip : U->PickActionClip(TEXT("attack"));
		if (bPlanning)
		{
			PlannedStrikeClip.Reset();  // the next strike picks again
			KeptPlan = {};
			StrikesPredicted += Dist > R;
		}
		const float Len = U->PlayPickedAction(StrikeClip, TEXT("attack"));
		// The swing locks the unit for its clip. game.exe has no minimum (ACC-71015af: ExecuteOrder 0x54d960 times the
		// next attack with no clamp, and orders wait only for the clip's steps, 0x549160 / 0x5499f0), as the
		// direct-control strike (EIDirectCombat). Godot's 0.6 s stays only for a unit with no attack clip.
		const float Swing = Len > 0.0f ? Len : 0.6f;
		U->HoldActionAtLeast(Swing);
		const FEIUnitStats& S = U->Stats;
		// actions(): the unit's actions x the worst arm's wound factor.
		const int32 Delay = ei::play::strikeDelayTicks(S.bArmed ? S.WeaponActions : S.TuningActions, U->Actions(), S.bArmed);
		Cooldown = FMath::Max(Delay * ei::play::LogicTick, Swing);
		// ACC-71015af: the original keeps the next attack time apart from the swing and rescales it when the rate
		// changes (UnitServer::RefreshVitals: remaining x old / new rate, rounded).
		StrikeDelayLeft = Delay * ei::play::LogicTick;
		StrikeClipLeft = Swing;
		StrikeDelayRate = U->Actions();
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const int32 HitFrame = Data ? Data->AdbHitFrame(U->Figure->Template(), U->Figure->CurrentClip()) : -1;
		const int32 HitTicks = ei::anim::hitTicks(HitFrame, S.AnimSpeed);
		ImpactIn = HitTicks > 0 ? HitTicks * ei::play::LogicTick : FMath::Max(ei::play::LogicTick, (Len > 0.0f ? Len : 1.2f) * 0.5f);
		bBlowCommitted = true;
		BlowTarget = T;
		BlowReach2 = Plan.ok ? Plan.limit2 * 10000.0f : StrikeLimit2(T, R, ImpactIn);
		// The roll and backstab belong to this blow. EI axes are x, -y.
		const AEIUnitAI* TAI = Cast<AEIUnitAI>(T->GetController());
		const FVector F = T->GetActorForwardVector();
		// The feet in 3D: 530a60 normalises the full vector, so a height difference narrows the rear cone (AUD-8091e63).
		const FVector TFeet = EILogicAt(T) - FVector(0.0, 0.0, T->GetSimpleCollisionHalfHeight());
		const FVector UFeet = EILogicAt(U) - FVector(0.0, 0.0, U->GetSimpleCollisionHalfHeight());
		bBlowBackstab = ei::play::backstabs(U->bPlayerUnit && !S.bRanged, TAI && TAI->IsAlert(), {float(F.X), float(-F.Y)},
			{float(TFeet.X), float(-TFeet.Y), float(TFeet.Z)}, {float(UFeet.X), float(-UFeet.Y), float(UFeet.Z)});
		BlowAim = StrikeAim;
		bBlowLands = RollBlow(T, BlowAim, bBlowBackstab);
		U->bStrikeMiss = !bBlowLands;  // AUD-d59c337: sounded at the clip's sound frame
		// The original attack record captures weapon damage and buffs before impact.
		// Arena boards retain their seeded draw order at release and impact.
		BlowDamage = EIArenaHooks::IsArena(U) ? FBlowDamage{} : SampleBlowDamage(bBlowBackstab);
		if (!EIArenaHooks::IsArena(U)) DrawCommittedPart(T);
		NoteUICommittedHit(T, ImpactIn, Len);
		ImpactsFromFrame += HitTicks > 0;
	}
}

void AEIUnitAI::DropPendingBlow()
{
	BlowsDropped += (bBlowCommitted && ImpactIn >= 0.0f) || DetachedBlowIn >= 0.0f ? 1 : 0;
	bBlowCommitted = false;
	ImpactIn = -1.0f;
	DetachedBlowIn = -1.0f;
	DetachedBlowTarget.Reset();
}

void AEIUnitAI::DetachBlow()
{
	// _pending_hit belongs to the swing, not the order: a new order waits for the
	// clip (ActionLockTick) and the blow still lands.
	if (bBlowCommitted && ImpactIn >= 0.0f)
	{
		DetachedBlowIn = ImpactIn;
		DetachedBlowTarget = BlowTarget;
		DetachedBlowReach2 = BlowReach2;
		bDetachedLands = bBlowLands;
		bDetachedBackstab = bBlowBackstab;
		DetachedAim = BlowAim;
		DetachedBlowDamage = BlowDamage;
		++BlowsDetached;
	}
	bBlowCommitted = false;
	ImpactIn = -1.0f;
}

void AEIUnitAI::DrawCommittedPart(const AEIUnit* T)
{
	// 0x54f970 (only from 0x54ca40, the plan builders' step; FinishAction 0x549ec0 and DeliverAttack 0x54f450 never
	// call it): an unaimed swing's part is drawn from the 20-entry table when the swing is planned, and the blow keeps
	// it. Before, the port drew it at impact, so a part severed meanwhile was never the one struck.
	BlowDamage.Part = -1;
	if (T && bBlowLands && BlowAim < 0 && !T->Body.empty && !BlowDamage.bAllLocations)
	{
		BlowDamage.Part = ei::play::strikePart(T->Body, -1, BodyPartDraw(T, Unit()));
	}
}

void AEIUnitAI::LandBlow(AEIUnit* T, float Reach2, bool bBackstab, const FBlowDamage* Committed)
{
	AEIUnit* U = Unit();
	if (!U || !T || !T->IsAlive())
	{
		return;  // a dead target means no blow (the arena redirects before this)
	}
	// 549d40: a target that left the planned reach by the impact escapes the blow.
	const bool bRanged = Committed ? Committed->bRanged : U->Stats.bRanged;
	if ((Reach2 >= 0.0f && FVector::DistSquared2D(EILogicAt(T), EILogicAt(U)) >= Reach2)
		|| (!bRanged && !MeleeHeightClear(T)))
	{
		++BlowsEscaped;
		// AUD-d59c337: a miss rolled at the swing's start has its sound at the clip's sound frame, target gone or not.
		return;
	}
	ResolveHitWith(T, nullptr, false, bBackstab, FGuid(), Committed);
}

bool AEIUnitAI::PlanMeleeStrike(const AEIUnit* T, const FString& Clip, ei::play::StrikePlan& Plan)
{
	const AEIUnit* U = Unit();
	Plan = {};
	if (!U || !T)
	{
		return false;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const int32 Frame = Data && !Clip.IsEmpty() && U->Figure ? Data->AdbHitFrame(U->Figure->Template(), Clip) : -1;
	ei::play::StrikeQuery Q;
	// Metres and ticks in UE's own x, y (the heading's frame).
	const FVector At = EILogicAt(U), To = EILogicAt(T);
	Q.at = {float(At.X) / 100.0f, float(At.Y) / 100.0f};
	Q.heading = FMath::DegreesToRadians(float(U->GetActorRotation().Yaw));
	Q.turnPerTick = FMath::DegreesToRadians(U->TurnRate) * ei::play::LogicTick;
	Q.reach = Reach(T) / 100.0f;
	Q.hitTicks = FMath::Max(1, ei::anim::hitTicks(Frame, U->Stats.AnimSpeed));
	Q.target = {float(To.X) / 100.0f, float(To.Y) / 100.0f};
	Q.targetMoving = TargetStepping(T);
	// GH-294: 54ca40's in-reach limit takes the target's speed from 52f920 (vtable +0xec): its gait's speed from
	// its stats, standing or running, not how fast it moves this tick.
	Q.targetSpeedPerTick = TargetGaitSpeed(T) / 100.0f * ei::play::LogicTick;
	Q.future = [this, T](int Ticks)
	{
		const FVector F = TargetFuture(T, Ticks);
		return ei::Vec2{float(F.X) / 100.0f, float(F.Y) / 100.0f};
	};
	Q.clear = [this, T](ei::Vec2 P, int Ticks)
	{
		const FVector Point(P.x * 100.0f, P.y * 100.0f, EILogicAt(T).Z);
		return MeleeHeightClear(T) && StrikeLineClear(T, Point, Ticks);
	};
	Plan = ei::play::planStrike(Q);
	return Plan.ok;
}

float AEIUnitAI::StrikeLimit2(const AEIUnit* T, float R, float ImpactSeconds) const
{
	// _strike_limit2: reach + 0.5 m, and for a target in reach in front of the unit also the way its gait goes
	// before the impact (54ca40: 0.5 x ticks x 52f920's speed, twice the step a tick; standing or moving: GH-294).
	const AEIUnit* U = Unit();
	float Limit = R + 50.0f;
	const FVector To = (EILogicAt(T) - EILogicAt(U)).GetSafeNormal2D();
	const float D = float(FVector::Dist2D(EILogicAt(T), EILogicAt(U)));
	if (D <= R && FVector::DotProduct(U->GetActorForwardVector().GetSafeNormal2D(), To) > 0.5f)
	{
		Limit += ImpactSeconds * TargetGaitSpeed(T);
	}
	return Limit * Limit;
}

float AEIUnitAI::TargetGaitSpeed(const AEIUnit* T)
{
	// 52f920: the speed byte of the unit's movement mode (its stance's, run or walk), scaled by its tuning, in cm/s
	// here; the same gait choice that sets the unit's move speed (AEIUnit's MaxWalkSpeed, without water).
	return T ? (T->bRunning && T->CanRun() ? T->RunSpeed : T->WalkSpeed) : 0.0f;
}

bool AEIUnitAI::TargetStepping(const AEIUnit* T) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_TargetStepping);
	if (UEIGridNav* Grid = EINavQuery::UsesGrid(this) ? UEIGridNav::Get(this) : nullptr)
	{
		return Grid->Stepping(T);
	}
	return T->GetVelocity().SizeSquared2D() > 1.0f;
}

FVector AEIUnitAI::TargetFuture(const AEIUnit* T, int32 Ticks) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_TargetFuture);
	FVector At;
	if (UEIGridNav* Grid = EINavQuery::UsesGrid(this) ? UEIGridNav::Get(this) : nullptr)
	{
		if (Grid->FuturePos(T, Ticks, At))
		{
			return At;
		}
	}
	return EILogicAt(T) + T->GetVelocity() * double(Ticks * ei::play::LogicTick);
}

bool AEIUnitAI::KiteSpotUsable(const AEIUnit* T, const FVector& End) const
{
	const AEIUnit* U = Unit();
	if (!U || !T)
	{
		return false;
	}
	if (ei::play::cannotReachHigh(T->MoveClass(), T->Stats.Altitude, U->Stats.HeldWeaponType))
	{
		return false;
	}
	const FVector At(End.X, End.Y, EILogicAt(U).Z);
	if (FVector::Dist2D(At, EILogicAt(T)) > Reach(T))
	{
		return false;
	}
	// AttackSightClear from the spot: within sqrt(10) m untested, else the grid's sight ray eye to eye.
	if (FVector::DistSquared2D(At, EILogicAt(T)) < 10.0 * 100.0 * 100.0)
	{
		return true;
	}
	const UEIGridNav* Grid = UEIGridNav::Get(this);
	if (!Grid || !Grid->AppliesTo(this))
	{
		return true;
	}
	const auto Eye = [](const AEIUnit* X, const FVector& Feet)
	{
		return Feet + FVector(0.0, 0.0, ei::play::eyeOffset(X->GetSimpleCollisionHalfHeight(), X->Stance, !X->IsAlive()));
	};
	const FVector Feet = U->FeetLocation() + (At - EILogicAt(U));
	return Grid->SightRay(Eye(U, Feet), Eye(T, T->FeetLocation())) >= 0.1f;
}

bool AEIUnitAI::CastSightClear(const FString& Spell, const AEIUnit* T, const FVector& Point) const
{
	const AEIUnit* U = Unit();
	const ei::Database* Db = UEIGameDataSubsystem::Db(this);
	if (!U || !Db || T == U)
	{
		return true;
	}
	const ei::spells::Spell P = ei::spells::parse(*Db, TCHAR_TO_UTF8(*Spell));
	if (!P.proto || ei::Database::number(*P.proto, "require_trace", 0.0) == 0.0)
	{
		return true;
	}
	const UEIGridNav* Grid = UEIGridNav::Get(this);
	if (!Grid || !Grid->AppliesTo(this))
	{
		return true;  // no AI map here: nothing to test against
	}
	const auto Eye = [](const AEIUnit* X)
	{
		return X->FeetLocation() + FVector(0.0, 0.0, ei::play::eyeOffset(X->GetSimpleCollisionHalfHeight(), X->Stance, !X->IsAlive()));
	};
	FVector To;
	if (T)
	{
		// minDistanceSq: (standing heights + 0.3)^2, the heights the capsules' full heights.
		const double Near = 2.0 * (U->GetSimpleCollisionHalfHeight() + T->GetSimpleCollisionHalfHeight()) + 30.0;
		if (FVector::DistSquared2D(EILogicAt(U), EILogicAt(T)) < Near * Near)
		{
			return true;
		}
		To = Eye(T);
	}
	else
	{
		To = FVector(Point.X, Point.Y, Point.Z + 100.0);
	}
	return Grid->SightRay(Eye(U), To) >= 0.1f;
}

bool AEIUnitAI::AttackSightClear(const AEIUnit* T) const
{
	const AEIUnit* U = Unit();
	if (!U || !T)
	{
		return true;
	}
	// OutOfSightRange (CanActFrom, PAR-93ec8fc): a non-player unit attacks nothing beyond 1.05 x its current sight
	// range (night and weather lower it); it closes in instead. The arena keeps Godot's rule, which has no such test.
	if (!U->bPlayerUnit && !EIArenaHooks::IsArena(U)
		&& ei::fog::outOfSightRange(float(FVector::Dist2D(EILogicAt(U), EILogicAt(T))) / 100.0f,
			ei::fog::range(U->SightCm() / 100.0f, U->SightFactor(), U->LifeSense())))
	{
		return false;
	}
	// Within sqrt(10) m (minDistanceSq 10) the line is not tested.
	if (FVector::DistSquared2D(EILogicAt(U), EILogicAt(T)) < 10.0 * 100.0 * 100.0)
	{
		return true;
	}
	const UEIGridNav* Grid = UEIGridNav::Get(this);
	if (!Grid || !Grid->AppliesTo(this))
	{
		return true;  // no AI map here (an arena board, a map without the grid): nothing to test against
	}
	const auto Eye = [](const AEIUnit* X)
	{
		const float HalfZ = X->GetSimpleCollisionHalfHeight();
		return X->FeetLocation() + FVector(0.0, 0.0, ei::play::eyeOffset(HalfZ, X->Stance, !X->IsAlive()));
	};
	return Grid->SightRay(Eye(U), Eye(T)) >= 0.1f;
}

bool AEIUnitAI::StrikeClear(const AEIUnit* T)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_StrikeClear);
	// Only the current-position fallback shares a result within this tick.
	const int32 Tick = LogicTick();
	if (ClearTick != Tick)
	{
		ClearTick = Tick;
		bLineClear = StrikeLineClear(T, EILogicAt(T), 0);
	}
	return bLineClear;
}

bool AEIUnitAI::StrikeLineClear(const AEIUnit* T, const FVector& At, int32 ImpactTicks) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_StrikeLineClear);
	const AEIUnit* U = Unit();
	const bool bPredict = ImpactTicks > 0;
	if (bPredict && (U->Stats.Range >= 300.0f || U->Stats.HeldWeaponType == 5 || U->Stats.HeldWeaponType == 6))
	{
		return true;  // Native54c2f0 skips the short-melee blocker scan.
	}
	const FVector From = EILogicAt(U);
	const FVector Delta = At - From;
	const float Dist = Delta.Size2D();
	if (Dist < 1.0f)
	{
		return true;
	}
	// No living blocker 10 - 90 % along the line and within 0.3 m of it.
	const FVector Dir = Delta.GetSafeNormal2D();
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		if (*It == U || *It == T || !It->IsAlive())
		{
			continue;
		}
		const FVector Rel = (bPredict ? TargetFuture(*It, ImpactTicks) : EILogicAt(*It)) - From;
		const double Along = (Rel.X * Dir.X + Rel.Y * Dir.Y) / Dist;
		if (Along > 0.1 && Along < 0.9 && FMath::Abs(Rel.X * Dir.Y - Rel.Y * Dir.X) < 30.0)
		{
			return false;
		}
	}
	return true;
}

bool AEIUnitAI::MeleeHeightClear(const AEIUnit* T) const
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_MeleeHeightClear);
	// _melee_height_clear: separate storeys are out of reach however close in plan.
	const AEIUnit* U = Unit();
	const float UHeight = U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 2.0f;
	const float THeight = T->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 2.0f;
	const float A = float(EILogicAt(U).Z) - UHeight * 0.5f;
	const float B = float(EILogicAt(T).Z) - THeight * 0.5f;
	return FMath::Max(A - B - THeight, B - A - UHeight) <= Reach(T);
}

void AEIUnitAI::Approach(AEIUnit* T, float D, float R, bool bLineBlocked)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Approach);
	AEIUnit* U = Unit();
	const float Tick = ei::play::LogicTick;
	const FVector Me = EILogicAt(U);
	const FVector Goal = EILogicAt(T);
	const bool bMoving = !bArenaOpening && TargetStepping(T);
	// The remake decides once per 55 ms logic tick.
	if (ApproachTick == LogicTick())
	{
		return;
	}
	ApproachTick = LogicTick();
	bWaitingForTarget = false;
	// _approach: a party unit at its gait, any other runs; a double-clicked attack
	// runs while standing.
	U->bRunning = U->Stance == ei::play::StanceStand && (U->bGaitRun || !U->bPlayerUnit || bAttackRun);
	// _approach reads speed() after setting the gait. The stale walk here made the first plan's arrival
	// about 2.5 s away, and a chaser kept to a target's old spot until then.
	U->UpdateLocomotionSpeed(false);
	const float V = U->GetCharacterMovement()->GetMaxSpeed() * Tick;  // cm a tick, the gait
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (bLineBlocked)
	{
		// _approach plans round the unit in the way: a spot round the target with a clear line.
		if (GetMoveStatus() == EPathFollowingStatus::Idle && (RepathIn -= Tick) <= 0.0f)
		{
			const FVector Back = (Me - Goal).GetSafeNormal2D();
			const float Side = (GetUniqueID() & 1) ? 60.0f : -60.0f;
			MoveToLocation(Goal + Back.RotateAngleAxis(Side, FVector::UpVector) * R * 0.9f, 15.0f, false, true, true, true, nullptr, true);
			RepathIn = 0.5f;
		}
		return;
	}
	// A moving target that will come within reach by itself in the ticks left of
	// the strike delay + 16: the unit stands and lets it come.
	const int32 W = FMath::RoundToInt(Cooldown / Tick) + 16;
	if (bMoving && W > 0)
	{
		const FVector Future = TargetFuture(T, W);
		if (V > 0.0f && (float(FVector::Dist2D(Me, Future)) - R) / V < float(W))
		{
			if (GetMoveStatus() != EPathFollowingStatus::Idle)
			{
				StopMovement();
			}
			ChaseGoal.Reset();
			bWaitingForTarget = true;
			return;
		}
	}
	// _approach: world.time >= _arrive_t - 16 x TICK, on the same double sum.
	const double Now = SimNow();
	const bool bHasPath = GetMoveStatus() != EPathFollowingStatus::Idle && ChaseGoal.Get() == T;
	if (bHasPath && Now < ChaseArriveAt - 16.0 * 0.055)
	{
		return;
	}
	// It heads for where the target will be on arrival: round((d - reach) / closing)
	// ticks ahead, 2 .. 64; a target running away closes slower, one coming faster.
	const float TargetStep = bMoving ? float(T->GetCharacterMovement()->GetMaxSpeed()) * Tick : 0.0f;
	const FVector ToT = (Goal - Me).GetSafeNormal2D();
	const float Closing = V - TargetStep * float(FVector::DotProduct(T->GetActorForwardVector().GetSafeNormal2D(), ToT));
	// ACC-53f4846: the original's metres over AI cells a tick (ei::nav::chaseLeadTicks).
	const int32 Ticks = ei::nav::chaseLeadTicks(float((D - R) / 100.0), Closing / 100.0f);
	const FVector At = bArenaOpening ? Goal : TargetFuture(T, Ticks);
	if (bHasPath && FVector::Dist2D(ChasePoint, At) < (D + 100.0f) * 0.1f)
	{
		return;
	}
	// _approach has no other limit on a replan. The navmesh search is dearer, so it alone keeps one:
	// on the grid it held a chaser to a target's old spot for half a second after each plan.
	if (!EINavQuery::UsesGrid(this) && (RepathIn -= Tick) > 0.0f && bHasPath)
	{
		return;
	}
	// _path_to: the target's stamp lifts; outside the party the search has a limit.
	GridTarget = T;
	GridLimit = U->bPlayerUnit ? 1e6 : 3.0 * FVector::Dist(Me, Goal) / 100.0 + 15.0;
	FAIMoveRequest Chase(At);
	Chase.SetUsePathfinding(true);
	Chase.SetAllowPartialPath(true);
	Chase.SetNavigationFilter(DefaultNavigationFilterClass);
	Chase.SetCanStrafe(true);
	// 54d140 paths to the target's own predicted point (0.999 of it, 0.001 of the unit) with no stop on reach: the
	// unit keeps closing until ExecuteOrder's strike plan (54ca40) finds a strike (CL-251; it stopped at reach - 30 cm).
	Chase.SetAcceptanceRadius(10.0f);
	Chase.SetReachTestIncludesAgentRadius(false);
	Chase.SetReachTestIncludesGoalRadius(false);
	FNavPathSharedPtr Path;
	const FPathFollowingRequestResult Move = MoveTo(Chase, &Path);
	LastMoveResult = int32(Move.Code);
	ChasePoint = At;
	ChaseGoal = T;
	ChaseArriveAt = Now + Ticks * 0.055;
	RepathIn = 0.5f;
	// _approach: no path, a path ending out of reach, or (outside the party) one
	// too long for this distance ends the order. The runtime navmesh only covers
	// the party's surroundings and may still be building: that is no refusal.
	const bool bBuilding = Nav && Nav->IsNavigationBuildInProgress();
	if (bBuilding || (D > 3500.0f && !EINavQuery::UsesGrid(this)))
	{
		return;
	}
	if (Move.Code == EPathFollowingRequestResult::AlreadyAtGoal)
	{
		return;
	}
	bool bNoWay = Move.Code == EPathFollowingRequestResult::Failed;
	if (!bNoWay && Path.IsValid() && !Path->GetPathPoints().IsEmpty())
	{
		bNoWay = FVector::Dist2D(Path->GetPathPoints().Last().Location, At) > R
			|| (!U->bPlayerUnit && Path->GetLength() > 3.0f * FVector::Dist(Me, Goal) + 1500.0f);
	}
	if (bNoWay)
	{
		FailAttack(T);
	}
}

void AEIUnitAI::FailAttack(AEIUnit* T)
{
	// _fail_order(NO_WAY_TO_ATTACK); the target is not asked again for 20 ticks (ai.gd).
	AEIUnit* U = Unit();
	++AttackWaysFailed;
	bOrderFailed = true;
	StopMovement();
	AiIgnore(T, 0x14);
	Target.Reset();
	ChaseGoal.Reset();
	State = EState::Idle;
	RetryIn = 0.0f;
	if (U)
	{
		U->bRunning = false;
		UEIAudioSubsystem::Ack(U, ei::acks::NO_WAY_TO_ATTACK);
	}
}

FAIRequestID AEIUnitAI::OrdinaryMoveRequest() const
{
	const AEIUnit* U = Unit();
	return State == EState::Ordered && !bDirectControlled && !bFollowMove && !bSwarm && U && !U->bScriptControlled
		? GetCurrentMoveRequestID() : FAIRequestID::InvalidRequest;
}

bool AEIUnitAI::IsStepping() const
{
	const AEIUnit* U = Unit();
	return U && GetMoveStatus() == EPathFollowingStatus::Moving && TargetStepping(U);
}

bool AEIUnitAI::RefreshPostureRoute(const AEIUnit* U)
{
	if (!PostureRouteRequest.IsValid() || U->InAction()) return true;
	const FAIRequestID Request = PostureRouteRequest;
	PostureRouteRequest = FAIRequestID::InvalidRequest;
	// A newer or cancelled order owns its own movement class and route.
	if (Request.GetID() != GetCurrentMoveRequestID().GetID()) return true;
	auto* Following = Cast<UEIPathFollowingComponent>(GetPathFollowingComponent());
	const FNavPathSharedPtr Path = Following ? Following->GetPath() : nullptr;
	if (!Path.IsValid()) return true;
	if (Following->bGridMotor)
	{
		TArray<FVector> Points;
		UEIGridNav* Grid = UEIGridNav::Get(this);
		if (!Grid || !Grid->ReplanPostureRoute(this, Points))
		{
			Following->FailPostureRepath(Request);
			return false;
		}
		Path->GetPathPoints().Reset(Points.Num());
		for (const FVector& Point : Points) Path->GetPathPoints().Emplace(Point);
	}
	else if (ANavigationData* Nav = Path->GetNavigationDataUsed())
	{
		// Keep the current actor goal and query policy, changing its stance filter.
		Path->SetFilter(UNavigationQueryFilter::GetQueryFilter(*Nav, this, DefaultNavigationFilterClass));
		FPathFindingQuery Query(Path.ToSharedRef());
		Query.StartLocation = U->GetNavAgentLocation();
		const FPathFindingResult Result = Nav->FindPath(Query.NavAgentProperties, Query.SetPathInstanceToUpdate(Path));
		if (!Result.IsSuccessful() || (Result.IsPartial() && !Query.bAllowPartialPaths))
		{
			Following->FailPostureRepath(Request);
			return false;
		}
		Path->UpdateLastRepathGoalLocation();
	}
	else
	{
		return true;  // externally supplied scripted path has no navigation query
	}
	Path->SetTimeStamp(GetWorld()->GetTimeSeconds());
	Path->DoneUpdating(ENavPathUpdateType::NavigationChanged);
	return true;
}

void AEIUnitAI::ActionLockTick(const AEIUnit* U)
{
	RefreshPostureRoute(U);
	// The current human move can continue during an admitted moving hit.
	const bool bLocked = !bDirectControlled && U->BlocksOrderedMovement();
	const EPathFollowingStatus::Type Status = GetMoveStatus();
	if (bLocked && Status == EPathFollowingStatus::Moving)
	{
		PauseMove(GetCurrentMoveRequestID());
		bLockPaused = true;
	}
	else if (!bLocked && bLockPaused)
	{
		bLockPaused = false;
		if (Status == EPathFollowingStatus::Paused && !bSwarmWaiting)
		{
			ResumeMove(GetCurrentMoveRequestID());
		}
	}
}

void AEIUnitAI::OrderProgressTick(const AEIUnit* U, float DeltaSeconds)
{
	// The remake's walk ends exactly on its path's last cell or plans again when
	// blocked. A walk that stops getting closer here (a unit on the goal, a capsule
	// orbiting it) must not run forever.
	// The grid's route may lead away from its goal for as long as the way round takes.
	if (State != EState::Ordered || bFollowMove || bSwarmWaiting || GetMoveStatus() != EPathFollowingStatus::Moving || U->InAction() || EINavQuery::UsesGrid(this))
	{
		ProgressBest = TNumericLimits<float>::Max();
		ProgressStalled = 0.0f;
		return;
	}
	const float Remain = float(FVector::Dist2D(EILogicAt(U), OrderGoal));
	if (ProgressGoal != OrderGoal || Remain < ProgressBest - 10.0f)
	{
		ProgressGoal = OrderGoal;
		ProgressBest = Remain;
		ProgressStalled = 0.0f;
		return;
	}
	ProgressStalled += DeltaSeconds;
	if (Remain <= 120.0f && ProgressStalled >= 0.5f)
	{
		++WalkArrivalsClosed;
		StopMovement();  // OnMoveCompleted: arrived as near as the goal allows
	}
	else if (ProgressStalled >= 2.0f)
	{
		ProgressStalled = 0.0f;
		ProgressBest = TNumericLimits<float>::Max();
		if (++OrderReplans > 5)
		{
			StopMovement();
			FailNoPath(OrderGoal);
			return;
		}
		++WalkStallReplans;
		MoveOrFail(OrderGoal);
	}
}

bool AEIUnitAI::PickGuardSpot(FVector& Out)
{
	// _guard: a spot round the post; after 100 failed tries one round the unit itself.
	AEIUnit* U = Unit();
	const float R = GuardRadius / 100.0f;
	if (!EINavQuery::FindSpot(this, U, Home, R, SpotCool, Out, this))
	{
		if (!EINavQuery::UsesGrid(this) || !U || ++GuardSpotFails < 101
			|| !EINavQuery::FindSpot(this, U, EILogicAt(U), R, SpotCool, Out, this))
		{
			return false;
		}
	}
	GuardSpotFails = 0;
	return true;
}

float AEIUnitAI::AiReg(const char* Section, const char* Key, float Fallback) const
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	return Data ? Data->Game().aiValue(Section, Key, Fallback) : Fallback;
}

float AEIUnitAI::FollowDistance() const
{
	const AEIUnit* U = Unit();
	const AEIUnit* L = FollowTarget.Get();
	return LogicModel == 6 && U && L && L->IsAlive() ? float(FVector::Dist(EILogicAt(U), EILogicAt(L))) / 100.0f : -1.0f;
}

float AEIUnitAI::LookStay(bool bRestFlag) const
{
	// Models 3 (and 2 without a route) are sentries, 1 and 5 guards.
	const bool bSentry = LogicModel == 3 || LogicModel == 2;
	if (!bSentry && ScriptStay >= 0.0f)
	{
		return ScriptStay;
	}
	return AiReg("Logic", bSentry && !bRestFlag ? "SentryStayTime" : "GuardStayTime", 10.0f);
}

void AEIUnitAI::StartGlances(const FVector2D& Bias, float TMax, bool bKeepState, bool bRestFlag)
{
	// (rand & 3) + 1 glances, each held tmax/4 .. tmax ticks (ai.gd _calm_go);
	// resting, one glance of n x tmax.
	Glances.Reset();
	bRestHold = false;
	int32 N = EITestRolls::On() ? (int32(EITestRolls::Value(EITestRolls::EPurpose::GlanceCount, Unit())) & 3) + 1 : FMath::RandRange(1, 4);
	const AEIUnit* U = Unit();
	static const bool bNoRest = FParse::Param(FCommandLine::Get(), TEXT("EINoRest"));
	const bool bRest = !bNoRest && U && U->Figure && ei::play::restsOnGlance(bRestFlag, IsAlert(), TCHAR_TO_UTF8(*U->Figure->Template()));
	if (bRest)
	{
		TMax *= float(N);
		N = 1;
	}
	const FVector Spot = bLookSpotSet ? LookSpot : (U ? EILogicAt(U) : FVector::ZeroVector);
	bLookSpotSet = false;
	const UEIGridNav* LookRay = UEIGridNav::Get(this);
	LookRay = LookRay && LookRay->AppliesTo(this) ? LookRay : nullptr;
	const AEIMapActor* LookGround = LookRay ? LookRay->MapAt(Spot) : nullptr;  // an Autochess board's own map (CL-186)
	const double SpotEyeZ = (LookGround ? double(LookGround->HeightAtEI(float(Spot.X / 100.0), float(-Spot.Y / 100.0))) : Spot.Z / 100.0) * 100.0 + 140.0;
	for (int32 I = 0; I < N; ++I)
	{
		// _calm_go: the first of up to seven directions whose ray, 1.4 m over the ground at the spot and two metres out, is clear.
		FVector2D V = FVector2D::ZeroVector;
		for (int32 K = 0; K < 7; ++K)
		{
			// Unreal's y is the game's -y: the check's turn of the circle is mirrored to mean the same direction.
			const float A = (EITestRolls::On() ? 1.0f - float(EITestRolls::Value(EITestRolls::EPurpose::GlanceAngle, U)) : FMath::FRand()) * UE_TWO_PI;
			V = FVector2D(FMath::Cos(A) + Bias.X, FMath::Sin(A) + Bias.Y);
			const FVector From(Spot.X, Spot.Y, SpotEyeZ);
			if (K == 6 || !LookRay || LookRay->SightRay(From, From + FVector(V.X, V.Y, 0.0) * 200.0) >= 1.0f)
			{
				break;
			}
		}
		Glances.Add({float(FMath::RadiansToDegrees(FMath::Atan2(V.Y, V.X))),
			// whole ticks: _calm_busy's deadline
			FMath::RoundToFloat(EITestRolls::RollRange(EITestRolls::EPurpose::GlanceTime, U, TMax * 0.25f, TMax, [&] { return FMath::FRandRange(TMax * 0.25f, TMax); })) * ei::play::LogicTick, 0.0f, bRest});
	}
	GlanceUntil = -1.0;
	bGlanceTurns = false;
	if (!bKeepState)
	{
		State = EState::Glancing;
	}
}

void AEIUnitAI::SetSupportPost(const FVector& Point)
{
	SupportPost.set(ToEI2D(Point));
}

void AEIUnitAI::SaveActionState(FEISavedUnit& Out) const
{
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	const auto Ref = [Mode](const AEIUnit* T, int32& Party, int32& Spawn, FGuid& Pet, FString& Guest)
	{
		Party = Spawn = -1;
		Pet.Invalidate();
		Guest.Reset();
		if (T && Mode)
		{
			Party = Mode->PartySaveRow(T);  // PAR-8ed5a32: the saved row, not the live index
			Spawn = Party < 0 ? T->SpawnIndex : -1;
			if (T->bPet) Pet = T->PetId;
			else if (Party < 0 && Spawn < 0) Guest = Mode->GuestKeyOf(T);  // CL-1114
		}
	};
	Out.PhaseZone = Mode ? Mode->CurrentZone : FString();
	Out.PhaseCooldown = FMath::Max(Cooldown, 0.0f);
	Out.PhaseLeverNid = -1;
	Out.PhaseLeverUse = -1;
	Out.PhaseLeverImpactIn = -1.0f;
	Out.bPhaseLeverRun = false;
	Out.PhaseLeverClipTime = -1.0f;
	Out.PhaseLeverClipRate = 1.0f;
	if (const AEILever* Lever = UseTarget.Get(); Unit() && State == EState::Looting && Mode && Mode->Map
		&& Lever && Lever->Nid >= 0 && Mode->Map->FindLever(Lever->Nid) == Lever
		&& ((LootPhase >= 0 && LootPhase <= 2) || LootPhase == 5 || LootPhase == 7)
		&& (LootPhase != 2 || (FMath::IsFinite(ImpactIn) && ImpactIn >= 0.0f)))
	{
		Out.PhaseLeverNid = Lever->Nid;
		Out.PhaseLeverUse = LootPhase == 5 || LootPhase == 7 ? 1 : LootPhase;  // the load kneels again (AUD-59ddebe)
		Out.PhaseLeverImpactIn = LootPhase == 2 ? ImpactIn : -1.0f;
		Out.bPhaseLeverRun = Unit()->bRunning;
		if (LootPhase == 2 && Unit()->InActionClip() && Unit()->Figure)
		{
			Out.PhaseLeverClipTime = Unit()->Figure->ClipTime();
			Out.PhaseLeverClipRate = Unit()->Figure->ClipRate();
		}
	}
	Out.AttackPet.Invalidate();
	Out.PhaseBlowPet.Invalidate();
	Out.AttackGuest.Reset();
	Out.PhaseBlowGuest.Reset();
	Out.PhaseCastBarGuest.Reset();
	// The paid cast's enemy-bar relationship (campaign_state.gd phase "cast_target" / "cast_left", AUD-bcf6aea).
	Out.PhaseCastBarParty = Out.PhaseCastBarSpawn = -1;
	Out.PhaseCastBarPet.Invalidate();
	Out.PhaseCastBarLeft = 0.0f;
	if (const AEIUnit* Bar = UICastTarget.Get(); Bar && Bar->IsAlive() && UICastUntil > GetWorld()->GetTimeSeconds())
	{
		Ref(Bar, Out.PhaseCastBarParty, Out.PhaseCastBarSpawn, Out.PhaseCastBarPet, Out.PhaseCastBarGuest);
		Out.PhaseCastBarLeft = float(UICastUntil - GetWorld()->GetTimeSeconds());
	}
	Out.PhaseDirectIn = DirectImpactIn;
	Out.PhaseDirectWeapon = DirectImpactIn >= 0.0f ? DirectStrikeWeapon : FEISavedDirectWeapon{};
	if (DirectImpactIn >= 0.0f)
	{
		Out.PhaseDirectDirection = DirectStrikeDirection;
		Out.PhaseDirectAim = DirectStrikeAim;
		Out.bPhaseDirectView = bDirectStrikeView;
		if (bDirectStrikeView)
		{
			Out.PhaseDirectViewOffset = DirectStrikeViewOffset;
			Out.PhaseDirectViewDirection = DirectStrikeViewDirection;
		}
	}
	for (const TWeakObjectPtr<AEIUnit>& Known : Noticed)
	{
		if (const AEIUnit* K = Known.Get(); K && K->IsAlive())
		{
			int32 Party = -1, Spawn = -1;
			FGuid Pet;
			FString Guest;
			Ref(K, Party, Spawn, Pet, Guest);  // a pet by its key, as the attack target (PAR-105bfef: before, lost as (-1, -1))
			Out.NoticedParty.Add(Party);
			Out.NoticedSpawn.Add(Spawn);
			Out.NoticedPet.Add(Pet);
			Out.NoticedGuest.Add(Guest);
		}
	}
	// PAR-fafc114: the calls and noises still on their way to this unit (ei-rebuild AIMemory::Save's heard calls).
	if (const UEIHostilitySubsystem* Net = GetWorld()->GetSubsystem<UEIHostilitySubsystem>(); Net && Unit())
	{
		for (const ei::play::DelayedSound& S : Net->SoundsFor(Unit()))
		{
			int32 Party = -1, Spawn = -1;
			FGuid Pet;
			FString Guest;
			Ref(Net->SoundThreat(S), Party, Spawn, Pet, Guest);
			Out.HeardAt.Add(FVector2D(S.at.x, S.at.y));
			Out.HeardTicks.Add(S.ticks);
			Out.HeardThreatParty.Add(Party);
			Out.HeardThreatSpawn.Add(Spawn);
			Out.HeardThreatPet.Add(Pet);
			Out.HeardThreatGuest.Add(Guest);
		}
	}
	const auto SaveBlowDamage = [&Out](const FBlowDamage& Damage)
	{
		Out.PhaseBlowRawDamage = Damage.Raw;
		Out.PhaseBlowDamageTypes.Reset();
		if (Damage.Raw > 0.0f) Out.PhaseBlowDamageTypes.Append(Damage.Types.data(), int32(Damage.Types.size()));
		Out.PhaseBlowBackstabFactor = Damage.BackstabFactor;
		Out.bPhaseBlowRanged = Damage.bRanged;
		Out.bPhaseBlowAllLocations = Damage.bAllLocations;
	};
	if (bBlowCommitted && ImpactIn >= 0.0f)
	{
		Out.PhaseBlowIn = ImpactIn;
		Ref(BlowTarget.Get(), Out.PhaseBlowParty, Out.PhaseBlowSpawn, Out.PhaseBlowPet, Out.PhaseBlowGuest);
		Out.PhaseBlowReach2 = BlowReach2;
		Out.bPhaseBlowLands = bBlowLands;
		Out.bPhaseBlowBackstab = bBlowBackstab;
		Out.PhaseBlowAim = BlowAim;
		SaveBlowDamage(BlowDamage);
	}
	else if (DetachedBlowIn >= 0.0f)
	{
		Out.PhaseBlowIn = DetachedBlowIn;
		Ref(DetachedBlowTarget.Get(), Out.PhaseBlowParty, Out.PhaseBlowSpawn, Out.PhaseBlowPet, Out.PhaseBlowGuest);
		Out.PhaseBlowReach2 = DetachedBlowReach2;
		Out.bPhaseBlowLands = bDetachedLands;
		Out.bPhaseBlowBackstab = bDetachedBackstab;
		Out.PhaseBlowAim = DetachedAim;
		SaveBlowDamage(DetachedBlowDamage);
	}
	const AEIUnit* U = Unit();
	Out.bFearWalk = U && !U->bPlayerUnit && State == EState::Fleeing
		&& (bRestoreFleeWalkDue || (bFleeWalk && FleeWalkRequest.IsValid()
			&& FleeWalkRequest == GetCurrentMoveRequestID() && GetMoveStatus() != EPathFollowingStatus::Idle));
	if (Out.bFearWalk)
	{
		Out.FearWalkTo = FleeWalkGoal;
		Out.bFearWalkRun = U->bRunning;
		Out.FearWalkRadius = Fear.r;
		Out.FearWalkSpread = Fear.j;
		Out.bFearWalkDanger = Fear.hasDanger;
		Out.FearWalkDanger = FVector2D(Fear.danger.x, Fear.danger.y);
	}
	Out.FollowVillageCircle = U && U->bPlayerUnit && PartyLeader.IsValid() && FollowCircle.r > 0.0f
		? FVector(FollowCircle.x, FollowCircle.y, FollowCircle.r) : FVector::ZeroVector;
	if (U && State == EState::Fighting)
	{
		Ref(Target.Get(), Out.AttackParty, Out.AttackSpawn, Out.AttackPet, Out.AttackGuest);
		// GH-251: a player unit's attack (its order, or the Player motivation's own engage) is kept as well.
		Out.bPhaseAttackOrder = U->bPlayerUnit && ActiveAttackOrder != 0;
		Out.PhaseAttackAim = Out.bPhaseAttackOrder ? StrikeAim : -1;
		Out.bPhaseAttackRun = Out.bPhaseAttackOrder && bAttackRun;
	}
	// GH-251: a player unit's own move order (a follow and a script move have records of their own).
	// A walk in danger keeps the follow leader (ACC-2457ef6) and is still the unit's own move.
	Out.bPhaseMove = U && U->bPlayerUnit && State == EState::Ordered && !bFollowMove && !OrderGoal.ContainsNaN();
	Out.PhaseMoveGoal = Out.bPhaseMove ? OrderGoal : FVector::ZeroVector;
	Out.bPhaseMoveRun = Out.bPhaseMove && U->bRunning;
	// A calm cast keeps the look it interrupted.
	const bool bKept = bCalmLookKept && State == EState::Casting;
	if (bKept || State == EState::Glancing || (State == EState::Walking && bLookRolled))
	{
		Out.bCalmBusy = true;
		for (const FGlanceStep& G : bKept ? CalmLookKept : Glances)
		{
			Out.CalmLook.Add({G.Yaw, G.Hold, G.TurnRate, G.bRest});
		}
		const double Until = bKept ? CalmLookUntil : GlanceUntil;
		Out.CalmUntilLeft = Until >= 0.0 ? FMath::Max(Until - SimNow(), 0.0) : -1.0;
		Out.bCalmWalk = State == EState::Walking;
		Out.CalmWalkTo = LookSpot;
	}
	if (U && Mode) Mode->KeepWaitingFight(*U, Out);
}

void AEIUnitAI::ResumeSavedFearWalk(const FEISavedUnit& In)
{
	AEIUnit* U = Unit();
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!In.bFearWalk || !U || U->bPlayerUnit || !U->IsAlive() || Mots.fear < 0
		|| !Mode || In.PhaseZone != Mode->CurrentZone || In.FearWalkTo.ContainsNaN())
	{
		return;
	}
	State = EState::Fleeing;
	Glances.Reset();
	bCalmWalkDue = false;
	bFleeWalk = false;
	FleeWalkRequest = FAIRequestID::InvalidRequest;
	RestoredFleeRequest = FAIRequestID::InvalidRequest;
	bRestoreFleeWalkDue = true;
	FleeWalkGoal = In.FearWalkTo;
	U->bRunning = In.bFearWalkRun;
	Fear = {};
	if (FMath::IsFinite(In.FearWalkRadius) && In.FearWalkRadius > 0.0f)
		Fear.r = In.FearWalkRadius;
	if (FMath::IsFinite(In.FearWalkSpread) && In.FearWalkSpread >= 0.0f)
		Fear.j = In.FearWalkSpread;
	const FVector2f Danger(In.FearWalkDanger);
	if (In.bFearWalkDanger && FMath::IsFinite(Danger.X) && FMath::IsFinite(Danger.Y))
	{
		Fear.hasDanger = true;
		Fear.danger = {Danger.X, Danger.Y};
	}
}

void AEIUnitAI::RestoreCalm(const FEISavedUnit& In)
{
	if (!In.bCalmBusy)
	{
		return;
	}
	Glances.Reset();
	for (const FEISavedGlance& G : In.CalmLook)
	{
		Glances.Add({G.Yaw, G.Hold, G.TurnRate, G.bRest});
	}
	GlanceUntil = In.CalmUntilLeft >= 0.0f ? SimNow() + double(In.CalmUntilLeft) : -1.0;
	bGlanceTurns = false;
	// The rest pose comes back with its hold: the glance tick latches it on the think that sets a rest row's deadline
	// and drops it with the row, so a running deadline on a rest row is a rest under way (campaign_state.gd keeps
	// "resting"; AUD-be37b35: the latch stayed off and the NPC stood for the rest of the hold).
	bRestHold = GlanceUntil >= 0.0 && !Glances.IsEmpty() && Glances[0].bRest;
	if (In.bCalmWalk)
	{
		LookSpot = In.CalmWalkTo;
		bCalmWalkDue = true;
	}
	State = EState::Glancing;
	if (Glances.IsEmpty())
	{
		GlancesEndedAt = SimNow();
	}
}

void AEIUnitAI::ResumeSavedAction(const FEISavedUnit& In, AEIUnit* AttackTarget, AEIUnit* BlowVictim, AEILever* Lever,
	AEIUnit* CastBarTarget)
{
	AEIUnit* U = Unit();
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!U || !U->IsAlive())
	{
		return;
	}
	ResumeSavedAttack(In, AttackTarget);
	// replay_restored: only in the zone it was saved in.
	if (Mode && In.PhaseZone == Mode->CurrentZone)
	{
		U->RestoreActionPhase(In.PhaseLock, In.PhaseClip, In.PhaseKind, In.PhaseCrossFrom, In.PhaseClipTime, In.PhaseClipRate);
		U->RestoreCastHold(In.PhaseCastHoldAt, In.PhaseCastHoldLeft);
		U->RestoreCastDelay(In.PhaseCastPreClip, In.PhaseCastPreLeft);
		Cooldown = In.PhaseCooldown;
		StrikeDelayLeft = 0.0f;  // the saved cooldown is not split into delay and swing
		// GH-251: the hero's move order goes on (deferred behind a resumed clip, as a live order is).
		if (In.bPhaseMove && U->bPlayerUnit && !In.PhaseMoveGoal.ContainsNaN())
		{
			// ACC-2457ef6: a walk saved with a follow leader was ordered in danger, which kept the leader; the load
			// restored that leader with the F orders first, and the walk keeps it whatever the danger is now.
			const TWeakObjectPtr<AEIUnit> Kept = PartyLeader;
			TGuardValue<bool> RestoreMove(bRestoringMove, true);  // the restored walk waits behind the restored clip
			OrderMove(In.PhaseMoveGoal, In.bPhaseMoveRun);
			PartyLeader = Kept;
		}
		if (IsValid(Lever) && !Lever->IsActorBeingDestroyed() && Lever->IsUsable())
		{
			if (In.PhaseLeverUse == 0)
			{
				// The old path is transient. Replan from the restored position
				// using the same Grid/Recast admission as a live order.
				OrderUseLever(Lever, In.bPhaseLeverRun);
				if (UseTarget.Get() == Lever) U->bRunning = In.bPhaseLeverRun;
			}
			else if (In.PhaseLeverUse == 1 || (In.PhaseLeverUse == 2
				&& FMath::IsFinite(In.PhaseLeverImpactIn) && In.PhaseLeverImpactIn >= 0.0f))
			{
				BeginLeverUse(Lever, In.bPhaseLeverRun);
				LootPhase = In.PhaseLeverUse;
				if (LootPhase == 2)
				{
					ImpactIn = In.PhaseLeverImpactIn;
					if (U->InActionClip() && U->Figure && !In.PhaseClip.IsEmpty()
						&& FMath::IsFinite(In.PhaseLeverClipTime) && In.PhaseLeverClipTime >= 0.0f
						&& FMath::IsFinite(In.PhaseLeverClipRate) && In.PhaseLeverClipRate > 0.0f)
					{
						U->Figure->Resume(In.PhaseClip, In.PhaseLeverClipRate, In.PhaseLeverClipTime);
					}
				}
			}
		}
		if (In.PhaseDirectIn >= 0.0f && FMath::IsFinite(In.PhaseDirectIn)
			&& FMath::IsFinite(In.PhaseDirectDirection.SizeSquared()) && !In.PhaseDirectDirection.IsNearlyZero()
			&& (!In.PhaseDirectWeapon.bPresent || In.PhaseDirectWeapon.IsValid()))
		{
			// DirectMeleeTick consumes this timer. The current control mode and its live view belong to the player.
			DirectImpactIn = In.PhaseDirectIn;
			DirectStrikeWeapon = In.PhaseDirectWeapon;
			DirectStrikeDirection = In.PhaseDirectDirection.GetSafeNormal();
			DirectStrikeAim = In.PhaseDirectAim >= 0 && In.PhaseDirectAim < 6 ? In.PhaseDirectAim : -1;
			bDirectStrikeDue = false;
			bDirectAlert = true;
			const FVector OffsetM = In.PhaseDirectViewOffset / 100.0;
			const FVector& View = In.PhaseDirectViewDirection;
			bDirectStrikeView = In.bPhaseDirectView && ei::direct::validView(
				{float(OffsetM.X), float(OffsetM.Y), float(OffsetM.Z)}, {float(View.X), float(View.Y), float(View.Z)});
			if (bDirectStrikeView)
			{
				DirectStrikeViewOffset = In.PhaseDirectViewOffset;
				DirectStrikeViewDirection = View.GetSafeNormal();
			}
		}
		ResumeSavedBlow(In, BlowVictim, CastBarTarget);
	}
}

void AEIUnitAI::ResumeSavedAttack(const FEISavedUnit& In, AEIUnit* AttackTarget)
{
	AEIUnit* U = Unit();
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!U || !U->IsAlive()) return;
	// resume_ai_state: the AI's attack on its target again.
	if (!U->bPlayerUnit && AttackTarget && AttackTarget->IsAlive() && !AttackTarget->bScriptHidden)
	{
		Fight(AttackTarget);
	}
	// GH-251: a player unit's attack goes on in the zone it was saved in (its target is that zone's unit): the
	// player's order with its aim and run, else the engage it had taken by itself.
	else if (U->bPlayerUnit && AttackTarget && AttackTarget != U && AttackTarget->IsAlive() && !AttackTarget->bScriptHidden
		&& Mode && In.PhaseZone == Mode->CurrentZone)
	{
		if (In.bPhaseAttackOrder) OrderAttack(AttackTarget, In.PhaseAttackAim, In.bPhaseAttackRun);
		else Fight(AttackTarget);
	}
}

void AEIUnitAI::ResumeSavedBlow(const FEISavedUnit& In, AEIUnit* BlowVictim, AEIUnit* CastBarTarget)
{
	AEIUnit* U = Unit();
	if (!U || !U->IsAlive()) return;
	// The enemy bars' relationships come back with the action (campaign_state.gd replays _pending_hit and
	// _cast_bar_target / _cast_bar_until): a blow under way and a paid cast keep their target's bar (AUD-bcf6aea).
	const double Now = GetWorld()->GetTimeSeconds();
	if (CastBarTarget && CastBarTarget->IsAlive() && FMath::IsFinite(In.PhaseCastBarLeft) && In.PhaseCastBarLeft > 0.0f)
	{
		UICastTarget = CastBarTarget;
		UICastUntil = Now + In.PhaseCastBarLeft;
	}
	if (In.PhaseBlowIn >= 0.0f && FMath::IsFinite(In.PhaseBlowIn) && BlowVictim)
	{
		UIHitTarget = BlowVictim;
		UIHitUntil = Now + In.PhaseBlowIn;
	}
	if (In.PhaseBlowIn >= 0.0f && BlowVictim && DetachedBlowIn < 0.0f)
	{
		DetachedBlowIn = In.PhaseBlowIn;
		DetachedBlowTarget = BlowVictim;
		DetachedBlowReach2 = In.PhaseBlowReach2;
		bDetachedLands = In.bPhaseBlowLands;
		if (AEIUnit* Striker = Unit()) Striker->bStrikeMiss = !bDetachedLands;  // AUD-d59c337: its frame sounds it
		bDetachedBackstab = In.bPhaseBlowBackstab;
		DetachedAim = In.PhaseBlowAim;
		DetachedBlowDamage = {};
		if (FMath::IsFinite(In.PhaseBlowRawDamage) && In.PhaseBlowRawDamage >= 1.0f
			&& In.PhaseBlowDamageTypes.Num() == int32(DetachedBlowDamage.Types.size())
			&& !In.PhaseBlowDamageTypes.ContainsByPredicate([](float Factor) { return !FMath::IsFinite(Factor); })
			&& FMath::IsFinite(In.PhaseBlowBackstabFactor) && In.PhaseBlowBackstabFactor > 0.0f)
		{
			DetachedBlowDamage.Raw = In.PhaseBlowRawDamage;
			FMemory::Memcpy(DetachedBlowDamage.Types.data(), In.PhaseBlowDamageTypes.GetData(),
				DetachedBlowDamage.Types.size() * sizeof(float));
			DetachedBlowDamage.BackstabFactor = In.PhaseBlowBackstabFactor;
			DetachedBlowDamage.bRanged = In.bPhaseBlowRanged;
			DetachedBlowDamage.bAllLocations = In.bPhaseBlowAllLocations;
			DetachedBlowDamage.bShotFlies = In.bPhaseBlowRanged && ei::play::shotCarriesBlow(U->Stats.HeldWeaponType);
		}
	}
}

void AEIUnitAI::SaveSupportPost(FEISavedUnit& Out) const
{
	Out.bSupportPost = SupportPost.valid;
	Out.SupportPostFrom = FVector2D(SupportPost.from.x, SupportPost.from.y);
	Out.SupportPostTo = FVector2D(SupportPost.to.x, SupportPost.to.y);
}

void AEIUnitAI::SavePatrol(FEISavedUnit& Out) const
{
	const int32 N = Route.Num();
	// A shortened script route may still hold its former cursor. Save
	// the equivalent last point so the next walk wraps to point zero.
	if (LogicModel == 2 && bScriptCalm && N > 0 && RouteIndex >= N)
	{
		Out.PatrolPoint = N - 1;
		return;
	}
	Out.PatrolPoint = LogicModel == 2 && N > 0 && Route.IsValidIndex(RouteIndex) ? (bPatrolWalk ? (RouteIndex + N - 1) % N : RouteIndex) : -1;
}

void AEIUnitAI::RestorePatrol(const FEISavedUnit& In)
{
	// Port audit AUD-b9c9cec: the cursor was not saved, so a loaded patroller set off for point 1 again.
	if (Route.IsValidIndex(In.PatrolPoint))
	{
		RouteIndex = In.PatrolPoint;
	}
}

void AEIUnitAI::RestoreSupportPost(const FEISavedUnit& In)
{
	SupportPost = {};
	if (In.bSupportPost && FMath::IsFinite(In.SupportPostFrom.X) && FMath::IsFinite(In.SupportPostFrom.Y)
		&& FMath::IsFinite(In.SupportPostTo.X) && FMath::IsFinite(In.SupportPostTo.Y))
	{
		SupportPost.valid = true;
		SupportPost.from = {float(In.SupportPostFrom.X), float(In.SupportPostFrom.Y)};
		SupportPost.to = {float(In.SupportPostTo.X), float(In.SupportPostTo.Y)};
	}
}

void AEIUnitAI::RollLookForWalk(const FVector& Dest)
{
	LookSpot = Dest;
	bLookSpotSet = true;
	const bool bRest = ei::play::restRoll(EITestRolls::Roll(EITestRolls::EPurpose::Rest, Unit(), [] { return uint32(FMath::Rand()); }));
	StartGlances(GlanceBias, LookStay(bRest) * 15.0f, true, bRest);
	bLookRolled = true;
}

void AEIUnitAI::StartCalm()
{
	bLookRolled = false;
	AEIUnit* U = Unit();
	if (!U || (U->bPlayerUnit && !bScriptCalm))
	{
		State = EState::Idle;
		return;
	}
	++CalmStarts;
	U->bRunning = bScriptRun;
	bPatrolWalk = false;
	if (LogicModel == 2 && Route.IsEmpty())
	{
		// ACC-9bf084d: game.exe's patrol given no points (0x5d16b0, 'Unit %i has no patrol points') adds one at the
		// unit (0x5d12b0: each coordinate (round(2 m) + 0.5) * 0.5, the point's looks empty) and patrols it.
		const FVector At = EILogicAt(U);
		const auto Cell = [](double M) { return (double(float(FMath::RoundHalfToEven(float(M) * 2.0f))) + 0.5) * 0.5; };
		FEIPatrolPoint Own;
		Own.Location = FVector(Cell(At.X / 100.0) * 100.0, -Cell(-At.Y / 100.0) * 100.0, At.Z);
		Route.Add(Own);
		RouteIndex = 0;
	}
	if (LogicModel == 2 && !Route.IsEmpty())
	{
		// _patrol: the next point (index + 1, wrapping; the first walk goes to point 1).
		RouteIndex = RouteIndex >= Route.Num() - 1 ? 0 : RouteIndex + 1;
		SetSupportPost(Route[RouteIndex].Location);
		bPatrolWalk = true;
		PatrolFrom = EILogicAt(U);
		State = EState::Walking;
		if (FVector::Dist2D(EILogicAt(U), Route[RouteIndex].Location) <= 50.0f)
		{
			ArrivePatrolPoint();  // there: the move ends at once
			return;
		}
		MoveToLocation(Route[RouteIndex].Location, EINavQuery::UsesGrid(this) ? 5.0f : 30.0f, false, true, true, true, nullptr, true);  // _calm_go: to the point itself
	}
	else if (LogicModel == 1 || LogicModel == 5)
	{
		SetSupportPost(Home);
		FVector Spot;
		if (!PickGuardSpot(Spot))
		{
			// The navmesh around the unit may still be building; _guard tries again each think.
			RetryIn = EINavQuery::UsesGrid(this) ? 0.0f : 1.0f;
			State = EState::Idle;
			return;
		}
		// The look round is biased outwards: d = spot - point, times |d| / radius * 0.5.
		FVector2D D = FVector2D(Spot - Home) / 100.0f;
		const float R = GuardRadius / 100.0f;
		GlanceBias = R > 0.0f ? D * (D.Size() / R * 0.5f) : FVector2D::ZeroVector;
		RollLookForWalk(Spot);
		State = EState::Walking;
		MoveToLocation(Spot, EINavQuery::UsesGrid(this) ? 5.0f : 30.0f, false, true, true, true, nullptr, true);  // _calm_go: to the spot itself
	}
	else if (LogicModel == 6)
	{
		// Follow (unit.gd _follow_tick): set off once the leader is more than
		// FollowMaxDist from where the follower stands and stop within
		// FollowMinDist (3D, unit centres); UE's goal actor tracks a walking leader.
		// PAR-423494f: a dead leader is no leader (UpdateFollow, ei-rebuild unit_ai.cpp:469-473: `target->IsDead()`
		// stops the action, so the follower stands where it is and never walks to the body).
		const AEIUnit* L = FollowTarget.Get();
		const float D = L && !L->bScriptHidden && L->IsAlive() ? float(FVector::Dist(EILogicAt(U), EILogicAt(L))) / 100.0f : -1.0f;
		if (D >= 0.0f && ei::play::followStep(D, D) == ei::play::FollowStep::Walk)
		{
			State = EState::Walking;
			U->bRunning = bScriptRun || L->bRunning;
			++FollowWalks;
			// PAR-ea82e4a: a leader far above or below and near on the ground (a bridge, a ledge) is 3D-far but already
			// reached on the grid, whose MoveTo answers AlreadyAtGoal (or Failed) without a completion. The follower
			// stood in Walking for good; it waits and looks again as when the leader is near.
			const EPathFollowingRequestResult::Type R =
				MoveToActor(const_cast<AEIUnit*>(L), ei::play::tuning().followMinDist * 100.0f, false, true, true, nullptr, true);
			if (R != EPathFollowingRequestResult::RequestSuccessful && State == EState::Walking)
			{
				State = EState::Idle;
				RetryIn = 0.3f;
			}
		}
		else
		{
			State = EState::Idle;
			RetryIn = 0.3f;
		}
	}
	else if (LogicModel == 2 || LogicModel == 3)
	{
		SetSupportPost(Home);
		GlanceBias = FVector2D::ZeroVector;
		// ai.gd _calm_go: over 0.5 m a walk to the post itself (scripts wait for a sentry
		// within 0.2 m of it, the Gipat village's pig for one); nearer, the move ends at once.
		if (FVector::Dist2D(EILogicAt(U), Home) > 50.0f)
		{
			RollLookForWalk(Home);
			State = EState::Walking;
			MoveToLocation(Home, 5.0f, false, true, true, true, nullptr, true);
		}
		else
		{
			const bool bRest = ei::play::restRoll(EITestRolls::Roll(EITestRolls::EPurpose::Rest, Unit(), [] { return uint32(FMath::Rand()); }));
			StartGlances(GlanceBias, LookStay(bRest) * 15.0f, false, bRest);
		}
	}
	else
	{
		State = EState::Idle;  // logic models 0 and 4 have no calm motivation
		RetryIn = 1e9f;
	}
}

void AEIUnitAI::OnMoveCompleted(FAIRequestID RequestID, const FPathFollowingResult& Result)
{
	if (RequestID == FleeWalkRequest) FleeWalkRequest = FAIRequestID::InvalidRequest;
	if (RequestID == RestoredFleeRequest) RestoredFleeRequest = FAIRequestID::InvalidRequest;
	if (HeroOrderTrace) HeroOrderTrace->Completion(*this, RequestID, Result, true);
	ON_SCOPE_EXIT { if (HeroOrderTrace) HeroOrderTrace->Completion(*this, RequestID, Result, false); };
	const bool bEndingReplacedMove = DeferredMove == EDeferredMove::Start;
	const uint32 CompletedOrder = MoveOrderGeneration;
	// UE also marks an engine InvalidPath completion UserAbort. Only the explicit
	// cancellation details distinguish Stop, owner completion and replacement.
	const bool bRecastPathInvalidated = Result.Code == EPathFollowingResult::Aborted
		&& Result.HasFlag(FPathFollowingResultFlags::InvalidPath)
		&& !Result.HasFlag(FPathFollowingResultFlags::MovementStop | FPathFollowingResultFlags::OwnerFinished
			| FPathFollowingResultFlags::NewRequest | FPathFollowingResultFlags::ForcedScript)
		&& !EINavQuery::UsesGrid(this);
	Super::OnMoveCompleted(RequestID, Result);
	if (bRecastPathInvalidated && (CompletedOrder != MoveOrderGeneration || GetCurrentMoveRequestID().IsValid()))
	{
		return;  // a completion callback installed a new order
	}
	const bool bOrderPathFailed = Result.Code != EPathFollowingResult::Success
		&& (Result.Code != EPathFollowingResult::Aborted || bRecastPathInvalidated);
	// CL-684: a walk to a lever, body or pocket that ends out of reach says "no path", as the original does
	// (ContinueAction and ApproachTarget of ei-rebuild's combat_tick.cpp, for every use order). It ended silently when
	// units shut the hero in on the way. A walk that was stopped or replaced says nothing.
	const bool bWalkGaveUp = bOrderPathFailed || Result.IsSuccess();
	if (bEndingReplacedMove || DeferredMove == EDeferredMove::Start)
	{
		return;  // the old request's completion cannot end the pending order
	}
	if (State == EState::Walking && bPatrolWalk)
	{
		// _calm_busy: a failed walk ending over 1 m from the point drops its
		// glances; the next tick walks on to the following point.
		const APawn* P = GetPawn();
		if (!Result.IsSuccess() && !EINavQuery::Ready(this))
		{
			// The runtime navmesh is still being built (nearest the player
			// first): try the same point again shortly.
			State = EState::Idle;
			RouteIndex = (RouteIndex + Route.Num() - 1) % FMath::Max(1, Route.Num());
			RetryIn = 1.0f;
			++NavNotReady;
			return;
		}
		if (!Result.IsSuccess() && P && Route.IsValidIndex(RouteIndex)
			&& FVector::Dist2D(EILogicAt(P), Route[RouteIndex].Location) > 100.0f)
		{
			++PatrolFailed;
			FString Why = Result.ToString();
			FVector Spot;
			const bool bOnNav = EINavQuery::Project(this, Unit(), Route[RouteIndex].Location, 2.0f, Spot, FVector(200.0f, 200.0f, 1000.0f));
			Why += FString::Printf(TEXT(" point %s navmesh, %s class %d"), bOnNav ? TEXT("on") : TEXT("off"),
				*Unit()->Figure->Template(), Unit()->Figure->MoveClass());
			PatrolFailReasons.FindOrAdd(Why)++;
			State = EState::Idle;
			RetryIn = 0.2f;  // the AI tick
			return;
		}
		ArrivePatrolPoint();
	}
	else if (State == EState::Walking && LogicModel == 6)
	{
		State = EState::Idle;
		RetryIn = 0.3f;
	}
	else if (State == EState::Walking && bLookRolled)
	{
		// The sentry's and guard's look round, drawn as the walk started (a patrol point has its own).
		bLookRolled = false;
		GlanceUntil = -1.0;
		State = EState::Glancing;
	}
	else if (State == EState::Walking)
	{
		const bool bRest = ei::play::restRoll(EITestRolls::Roll(EITestRolls::EPurpose::Rest, Unit(), [] { return uint32(FMath::Rand()); }));
		StartGlances(GlanceBias, LookStay(bRest) * 15.0f, false, bRest);
	}
	else if (State == EState::Suspicious)
	{
		const bool bSettling = !EINavQuery::Ready(this)
			|| (bSuspicionRestored && LogicTick() - SuspRestoredTick < RestoreSettleTicks);
		if (!Result.IsSuccess() && bSettling && GetPawn())
		{
			// The runtime navmesh is still being built, or a load's navigation is
			// settling (its first walk ends Invalid): no failed walk (that cost the
			// restored investigation 50 and ended it); a short hold facing as it
			// is, then the logic walks again.
			bSuspMoveFailed = false;
			SuspYaw = GetPawn()->GetActorRotation().Yaw;
			SuspHold = 0.5f;
			++NavNotReady;
			SuspicionTrace += FString::Printf(TEXT(" %d:navwait"), LogicTick());
		}
		else
		{
			bSuspMoveFailed = !Result.IsSuccess();
		}
	}
	else if (State == EState::Looting && LootPhase == 0 && UseTarget.IsValid() && bUseSpot)
	{
		// PAR-c087c61: a use spot is used from within 0.2 m of it (PlanAction), else the walk gave up.
		const APawn* P = GetPawn();
		if (P && FVector::Dist2D(EILogicAt(P), UseSpot) <= ei::play::UseSpotReach * 100.0f) LootPhase = 1;
		else
		{
			++LeverWalksGaveUp;
			State = EState::Idle;
			UseTarget.Reset();
			if (bWalkGaveUp) FailNoPath(UseSpot);
		}
	}
	else if (State == EState::Looting && LootPhase == 0 && UseTarget.IsValid())
	{
		const APawn* P = GetPawn();
		const float D = P ? float(FVector::Dist2D(EILogicAt(P), EILogicAt(UseTarget.Get()))) : 1e9f;
		// The original lifts the object's own footprint for the approach, as the grid
		// does: only the reach counts. On Recast its collision cuts a hole in the navmesh,
		// so a walk that reached the nearest navigable point of the lever counts as arrived
		// (up to 3 m beyond the reach).
		if (EINavQuery::UsesGrid(this) ? D < UseReachTo(UseTarget.Get())
			: ei::play::useApproachArrived(D / 100.0f, UseReachTo(UseTarget.Get()) / 100.0f, Result.IsSuccess()))
		{
			LootPhase = 1;
		}
		else
		{
			++LeverWalksGaveUp;
			LeverGaveUpCm = D;
			LeverReachCm = UseReachTo(UseTarget.Get());
			const FVector LeverAt = EILogicAt(UseTarget.Get());
			State = EState::Idle;
			UseTarget.Reset();
			if (bWalkGaveUp) FailNoPath(LeverAt);
		}
	}
	else if (State == EState::Looting && LootPhase == 0)
	{
		const AEIUnit* Corpse = LootTarget.Get();
		const AEIUnit* U = Unit();
		bool bReached = false;
		if (Corpse && U)
		{
			const double Distance = FVector::Dist2D(EILogicAt(U), EILogicAt(Corpse));
			if (bReviving)
			{
				// AUD-72b58c1: Godot's _check_interactions drops a failed approach and begins the revival only inside
				// the interaction reach (revive.gd begin); the steal's 20 cm slack let a blocked helper start it beyond.
				bReached = Result.IsSuccess() && Distance < LootReachTo(Corpse);
			}
			else if (bStealing)
			{
				bReached = Distance <= StealReachTo(Corpse) + 20.0f;
			}
			else
			{
				// _check_interactions drops a failed approach and uses strict
				// figure interaction reach, without navigation clearance.
				bReached = Result.IsSuccess() && Distance < CorpseLootReachCm(*U, *Corpse);
			}
		}
		if (bReached)
		{
			LootPhase = 1;
		}
		else
		{
			// A pocket can walk away from an open road: only a lost path is one for a thief.
			const bool bSayNoPath = bStealing ? bOrderPathFailed : bWalkGaveUp;
			StealsGaveUp += bStealing ? 1 : 0;
			State = EState::Idle;
			LootTarget.Reset();
			bStealing = false;
			bReviving = false;
			if (bSayNoPath && Corpse) FailNoPath(EILogicAt(Corpse));
		}
	}
	else if (State == EState::Ordered && bFollowMove)
	{
		State = EState::Idle;
		bFollowMove = false;
	}
	else if (State == EState::Ordered && !bSwarm && Result.IsSuccess() && GetPawn() && EINavQuery::UsesGrid(this)
		&& FVector::Dist2D(EILogicAt(GetPawn()), OrderGoal) > 75.0f && OrderLegs < 64
		&& ei::play::groupMoveRetry(GetWorld()->GetTimeSeconds(), RetryUntil, RetryAt, GroupMemberNear()))
	{
		// _do_move: a route that ended short of the order while the group's stamps
		// stood in the way plans again in 0.2 s, while a walking member is within 6 m.
		++OrderLegs;
		++GroupMoveRetries;
		RetryGoal = OrderGoal;
	}
	else if (State == EState::Ordered && !bSwarm && GetPawn()
		&& !EINavQuery::UsesGrid(this) && FVector::Dist2D(EILogicAt(GetPawn()), OrderGoal) > 200.0f && OrderLegs < 64
		&& (Result.Code == EPathFollowingResult::Success
			|| (bOrderPathFailed && !EINavQuery::Ready(this)
				&& GetWorld()->GetTimeSeconds() - OrderIssuedAt < 20.0)))
	{
		// The remake's grid covers the whole map; the runtime navmesh only the
		// party's surroundings. A partial walk's end (or a navmesh still being
		// built) is a leg of the order, not its end: go on from here.
		++OrderLegs;
		++WalkLegsContinued;
		RetryGoal = OrderGoal;
		RetryAt = GetWorld()->GetTimeSeconds() + (Result.Code == EPathFollowingResult::Success ? ei::play::LogicTick : 0.25f);
		RetryUntil = FMath::Max(RetryUntil, RetryAt);
	}
	else if (State == EState::Ordered && !bSwarm && bOrderPathFailed
		&& OrderReplans < 5 && GetPawn() && FVector::Dist2D(EILogicAt(GetPawn()), OrderGoal) > 100.0f)
	{
		// _do_move: a walk that lost its path plans again from where it is on
		// the next AI tick (Tick: MoveOrFail); none at all is "no path".
		++OrderReplans;
		++MoveReplans;
		UE_LOG(LogTemp, Verbose, TEXT("EI move replan: %s %s"), *GetNameSafe(GetPawn()), *Result.ToString());
		RetryGoal = OrderGoal;
		RetryAt = GetWorld()->GetTimeSeconds() + ei::play::LogicTick;
		RetryUntil = FMath::Max(RetryUntil, RetryAt);
	}
	else if (State == EState::Ordered && !bSwarm && bOrderPathFailed
		&& GetPawn() && FVector::Dist2D(EILogicAt(GetPawn()), OrderGoal) > 100.0f)
	{
		FailNoPath(OrderGoal);  // the replans ran out
	}
	else if (State == EState::Ordered)
	{
		// unit.gd _do_move ends the order; think is on the next tick: the idle branch of Tick looks then.
		State = EState::Idle;
		PartyCallIn = 0.0f;
	}
}

void AEIUnitAI::CastFoundNoWay()
{
	++CastNoPath;
	StopMovement();
	State = EState::Idle;
	// PAR-dcb1ae8: AiCastDone reads CastTarget for _fail_order's 15-tick ignore, so it runs before the reset (before:
	// the target was already gone and the next choice took the same blocked foe).
	if (bAiCast) AiCastDone(true);
	CastTarget.Reset();
	CastItem.Reset();
}

void AEIUnitAI::ArrivePatrolPoint()
{
	// PAR-c2527d0: point RouteIndex is reached and its glances are no part of the walk. A save then records this
	// point (SavePatrol), and a calm cast ending in them does not send the unit back to it (AiCastDone).
	bPatrolWalk = false;
	if (!Route.IsValidIndex(RouteIndex))
	{
		StartGlances(FVector2D::ZeroVector, 40.0f);
		return;
	}
	++PatrolArrivals;
	if (const APawn* P = GetPawn())
	{
		PatrolWalked += FVector::Dist2D(PatrolFrom, EILogicAt(P));
		PatrolMissed += FVector::Dist2D(Route[RouteIndex].Location, EILogicAt(P));
	}
	const TArray<FEIGlance>& Given = Route[RouteIndex].Glances;
	if (Given.IsEmpty())
	{
		StartGlances(FVector2D::ZeroVector, 40.0f);  // stay -1: tmax 40 ticks
	}
	else
	{
		// The point's own glances (a zero hold just turns).
		// A point's rest flag (action_flag bit 0) rests any unit (_calm_busy).
		Glances.Reset();
		bRestHold = false;
		for (const FEIGlance& G : Given)
		{
			Glances.Add({G.Yaw, G.Hold, G.TurnRate, G.bRest && !FParse::Param(FCommandLine::Get(), TEXT("EINoRest"))});
		}
		GlanceUntil = -1.0;
		State = EState::Glancing;
	}
}

bool AEIUnitAI::DistantAIThinks(const AEIUnit* U)
{
	// DistantAI.should_think: registry numbers stagger the work; relevance is
	// rechecked at every ordinary decision tick.
	++DistantStep;
	static const bool bForced = FParse::Param(FCommandLine::Get(), TEXT("EIDistantAI"));
	if (!bForced || U->bPlayerUnit)
	{
		return true;
	}
	const UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this);
	const AEIPlayGameMode* Mode = GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
	if (!Fog || !Fog->IsActive() || !Mode || Mode->Party.IsEmpty())
	{
		return true;  // _full_world: it needs fog of war in single player
	}
	const bool bAttentive = State != EState::Idle || U->InAction() || U->HP < U->Stats.MaxHP || U->bScriptControlled || !U->Buffs.empty() || !Noticed.IsEmpty() || UEIBriefingSubsystem::IsCast(U);
	float Closest = FLT_MAX;
	for (const AEIUnit* P : Mode->Party)
	{
		if (P && P->IsAlive() && !P->bScriptHidden)
		{
			Closest = FMath::Min(Closest, float(FVector::Dist2D(EILogicAt(P), EILogicAt(U))) / 100.0f);
		}
	}
	const int32 Period = ei::camera::distantInterval(Closest, bAttentive || Closest == FLT_MAX);
	if (Period > 1 && (DistantStep + U->GetUniqueID()) % uint32(Period) != 0)
	{
		++DistantSkips;
		return false;
	}
	return true;
}

// world.gd unit_rows: the zone's units, then the party, so a party unit's think reads this tick's steps. Unreal's own
// order follows when each tick function was last enabled, which any wake stirs.
void AEIUnitAI::OrderTickAmongUnits(const AEIUnit* U)
{
	bTickOrdered = true;
	bTickOrderedAsParty = U->bPlayerUnit;
	if (EIArenaHooks::IsArena(U))
	{
		return;
	}
	for (TActorIterator<AEIUnitAI> It(GetWorld()); It; ++It)
	{
		const AEIUnit* Other = It->Unit();
		if (*It == this || !Other)
		{
			continue;
		}
		RemoveTickPrerequisiteActor(*It);  // from before this unit joined or left the party
		It->RemoveTickPrerequisiteActor(this);
		if (Other->bPlayerUnit != U->bPlayerUnit)
		{
			(U->bPlayerUnit ? this : *It)->AddTickPrerequisiteActor(U->bPlayerUnit ? *It : this);
		}
	}
}

void AEIUnitAI::StepRemarks()
{
	AEIUnit* U = Unit();
	if (const int32 Said = ei::acks::stepRemarks(Remarks); Said && U)
	{
		++RemarksSaid;
		UEIAudioSubsystem::SayRemark(U, Said);
	}
	if (!Remarks.active || !U) return;
	// The speaker's nearby list (AI +0xa78), its allied units (the per-side mask at world+0x12c64).
	for (const TWeakObjectPtr<AEIUnit>& Near : FriendCandidates)
	{
		const AEIUnit* E = Near.Get();
		AEIUnitAI* Other = E && E != U && E->IsAlive() && U->RelationToSide(E->Side) == 0 ? Cast<AEIUnitAI>(E->GetController()) : nullptr;
		if (Other && Other->Remarks.level < Remarks.active) Other->Remarks.level = Remarks.active;
	}
}

void AEIUnitAI::Tick(float DeltaSeconds)
{
	if (!UEIAuthoritySubsystem::HasSimulationAuthority(this)) return;
	Super::Tick(DeltaSeconds);
	++AiTicks;
	if (HeroOrderTrace) HeroOrderTrace->Sample(*this);
	AEIUnit* U = Unit();
	if (!U || State == EState::Dead)
	{
		return;
	}
	if (!bTickOrdered || bTickOrderedAsParty != U->bPlayerUnit)
	{
		OrderTickAmongUnits(U);
	}
	// Whichever way this tick ends, the unit's step comes after its thinking and before the next unit's.
	ON_SCOPE_EXIT
	{
		if (AEIUnit* Stepped = Unit())
		{
			if (UEIGridNav* Steps = UEIGridNav::Get(this))
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Step);
				Steps->StepWithAI(Stepped, DeltaSeconds, bHoldStepThisTick);
				bHoldStepThisTick = false;
			}
		}
	};
	StepRemarks();  // 0x5aea80, from the unit tick 0x552300
	// unit.gd _tick: _regenerate, then the run's drain, then the step (Port audit AUD-e061c23).
	if (EIArenaHooks::Active(U)) U->RegenPulse(DeltaSeconds);
	// Unit::SetStunned's Frozen (rebuild combat/combat_update.cpp:128, :176, :230-241): a stunned unit takes no
	// orders and every timer of its path, clip and action waits; it is still hit and still regenerates
	// (ACC-99c04d2). Its step is held and its move paused until the stun ends.
	if (U->IsStunned())
	{
		++StunnedTicks;
		bHoldStepThisTick = true;
		if (!bStunPaused && GetMoveStatus() == EPathFollowingStatus::Moving)
		{
			PauseMove(GetCurrentMoveRequestID());
			bStunPaused = true;
		}
		return;
	}
	if (bStunPaused)
	{
		bStunPaused = false;
		if (GetMoveStatus() == EPathFollowingStatus::Paused)
		{
			ResumeMove(GetCurrentMoveRequestID());
		}
	}
	U->SpendRunStamina(DeltaSeconds);
	// GameUnit._tick: an attack's cooldown also expires after a move or a stop. It
	// runs on below zero: _approach's wait is over about 0.9 s after the strike is due.
	if (StrikeDelayLeft > LogicSumSlack && StrikeDelayRate > 0.0f && U->Actions() != StrikeDelayRate)
	{
		// A haste or slow cast mid-swing reschedules the pending strike (ACC-71015af).
		StrikeDelayLeft = ei::play::rescaledStrikeTicks(StrikeDelayLeft / ei::play::LogicTick, StrikeDelayRate, U->Actions())
			* ei::play::LogicTick;
		StrikeDelayRate = U->Actions();
		Cooldown = FMath::Max(StrikeDelayLeft, StrikeClipLeft);
		++StrikeRescales;
	}
	StrikeDelayLeft -= DeltaSeconds;
	StrikeClipLeft -= DeltaSeconds;
	Cooldown -= DeltaSeconds;
	if (FMath::Abs(Cooldown) <= LogicSumSlack)
	{
		Cooldown = 0.0f;  // unit.gd _tick: the strike is due on its tick, whatever the sum's last bit says
	}
	DirectMeleeTick(DeltaSeconds);
	TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Body);  // the tick past the step (profiling: EIAI_* scopes)
	if (DetachedBlowIn >= 0.0f && (DetachedBlowIn -= DeltaSeconds) <= LogicSumSlack)
	{
		DetachedBlowIn = -1.0f;
		AEIUnit* Struck = DetachedBlowTarget.Get();
		DetachedBlowTarget.Reset();
		bRollCarried = true;
		bCarriedLands = bDetachedLands;
		CarriedAim = DetachedAim;
		const FBlowDamage* Committed = DetachedBlowDamage.Raw > 0.0f ? &DetachedBlowDamage : nullptr;
		LandBlow(Struck, DetachedBlowReach2, bDetachedBackstab, Committed);
		bRollCarried = false;
	}
	ActionLockTick(U);
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_OrderProgress);
		OrderCircleTick(U);
		PadWalkTick(U);
		OrderProgressTick(U, DeltaSeconds);
	}
	if (!bSightSource)
	{
		// The unit as a sight target. Neither the pawn auto-registration nor a
		// BeginPlay registration of these deferred-spawned units reached the
		// sight sense (it observed only the camera pawn); after setup it does.
		bSightSource = UAIPerceptionSystem::RegisterPerceptionStimuliSource(this, UAISense_Sight::StaticClass(), U);
		++SightSourceRegistrations;
	}
	if (State != EState::Ordered)
	{
		DeferredMove = EDeferredMove::None;
	}
	else if (DeferredMove != EDeferredMove::None && !U->InAction())
	{
		const EDeferredMove Ready = DeferredMove;
		DeferredMove = EDeferredMove::None;
		if (Ready == EDeferredMove::Start)
		{
			StartOrderPath();
		}
		else
		{
			FailNoPath(OrderGoal);
		}
	}
	if (RetryUntil >= 0.0 && (State != EState::Ordered || GetWorld()->GetTimeSeconds() >= RetryAt))
	{
		if (State == EState::Ordered)
		{
			if (!U->InAction())
			{
				MoveOrFail(RetryGoal);
			}
		}
		else
		{
			RetryUntil = -1.0;  // another order or the AI took over
		}
	}
	// Keep the deadlines due during a clip. Follow and swarm may change the
	// target, replace a move or release its cohesion hold once the clip ends.
	// AUD-56ccc17: one check per 55 ms AI tick at any frame rate and speed (the original advances the Follow counter
	// once per AI update): a frame longer than a tick runs every check due and keeps the remainder. A clip holds
	// the AI updates, so a deadline due in it fires once after it, not once for every tick it lasted.
	const auto Following = [this] { return PartyLeader.IsValid() && (State == EState::Idle || (State == EState::Ordered && bFollowMove)); };
	if (Following())
	{
		FollowIn -= DeltaSeconds;
		if (U->InAction()) FollowIn = FMath::Max(FollowIn, -0.5f * ei::play::LogicTick);
		while (FollowIn <= 0.0f && !U->InAction() && Following())
		{
			FollowIn += ei::play::LogicTick;
			++FollowChecks;
			TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_PartyFollow);
			PartyFollowTick();
		}
	}
	else
	{
		bFollowAction = false;  // ACC-2457ef6: another action replaced the Follow action
		if (!PartyLeader.IsExplicitlyNull() && !PartyLeader.IsValid())
		{
			PartyLeader.Reset();  // the leader is gone
		}
	}
	if (State == EState::Ordered && bSwarm)
	{
		SwarmIn -= DeltaSeconds;
		if (U->InAction()) SwarmIn = FMath::Max(SwarmIn, -0.5f * ei::play::LogicTick);
	}
	while (State == EState::Ordered && bSwarm && SwarmIn <= 0.0f && !U->InAction())
	{
		// swarm_tick: the engage check on every AI tick of the walk, in
		// either stance; the attack replaces the move. Group cohesion first:
		// a follower farther than FollowMaxDist x 2 + 1 holds the walk (at the
		// order, or with WAIT_FOLLOW while walking) until all are within
		// x 1.4 + 1; none of it while the party is in danger (game.exe's MoveTo 0x5d4b0d, ACC-2457ef6).
		SwarmIn += ei::play::LogicTick;  // the remainder stays (AUD-56ccc17)
		++SwarmChecks;
		TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Swarm);
		bool bWait = bSwarmWaiting;
		if (PartyInDanger(Unit()))
		{
			bWait = false;
		}
		else if (!bSwarmChecked)
		{
			bWait = FollowersFar(2.0f);
		}
		else if (bWait)
		{
			bWait = FollowersFar(1.4f);
		}
		else if (FollowersFar(2.0f))
		{
			bWait = true;
			++SwarmWaits;
			UEIAudioSubsystem::Ack(Unit(), ei::acks::WAIT_FOLLOW);
		}
		bSwarmChecked = true;
		if (bWait != bSwarmWaiting)
		{
			bSwarmWaiting = bWait;
			if (bWait)
			{
				PauseMove(GetCurrentMoveRequestID());
			}
			else
			{
				ResumeMove(GetCurrentMoveRequestID());
			}
		}
		if (AEIUnit* T = SwarmTarget())
		{
			const int32 Aim = SwarmAim;
			if (bSwarmWaiting)
			{
				ResumeMove(GetCurrentMoveRequestID());
			}
			bSwarm = bSwarmWaiting = false;
			++SwarmEngages;
			StopPartyOnEngage(T);
			UEIAudioSubsystem::Ack(Unit(), ei::acks::DECIDE_TO_ATTACK);
			StopMovement();
			OrderAttack(T, Aim);
			CommandedTarget.Reset();  // a GoTo's own engage (UpdateCombat), not an attack order
		}
	}
	if (bRestoreFleeWalkDue)
	{
		if (State != EState::Fleeing || Mots.fear < 0)
		{
			bRestoreFleeWalkDue = false;
		}
		else if (!U->InAction() && EINavQuery::Ready(this))
		{
			// A ready backend gets one attempt. Failure leaves the next
			// decision free to plan a new retreat or resume calm behavior.
			bRestoreFleeWalkDue = false;
			MoveFearWalk(FleeWalkGoal);
			bFleeWalk = FleeWalkRequest.IsValid();
			RestoredFleeRequest = FleeWalkRequest;
		}
	}
	if (bCalmWalkDue)
	{
		// CampaignState.apply_ai_state: the calm walk's order again.
		bCalmWalkDue = false;
		bLookRolled = true;
		State = EState::Walking;
		MoveToLocation(LookSpot, EINavQuery::UsesGrid(this) ? 5.0f : 30.0f, false, true, true, true, nullptr, true);
	}
	if (UEIBriefingSubsystem::IsCast(U))
	{
		// AI.think / calm_tick: a conversation's cast holds its own logic while
		// it talks; the staging walks it is given go on.
		return;
	}
	if (CastClipEnded())
	{
		AiCastDone(false);
	}
	// unit.gd _tick: the tick after a clip thinks first. A real frame between logic ticks cannot start a strike
	// (bLogicFrame), so the think below comes first without moving this unit's ticks.
	bool bThought = false;
	bLogicFrame = false;
	// world.gd runs one tick for every unit: on the grid a unit thinks on the frame its step falls due, and reads
	// the others as of this tick. A clock of its own put its think up to a tick ahead of the steps, so it read a
	// chasing wolf a step old and struck a tick late, 8 cm further on (pack, at 60 Hz with no shared start).
	int32 Thinks = 0;
	if (const UEIGridNav* Clock = UEIGridNav::Get(this); Clock && Clock->AppliesTo(this))
	{
		Thinks = Clock->TicksDue(DeltaSeconds);
	}
	else
	{
		for (SuspClock += DeltaSeconds; SuspClock >= ei::play::LogicTick; SuspClock -= ei::play::LogicTick)
		{
			++Thinks;
		}
	}
	for (int32 Think = 0; Think < Thinks; ++Think)
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Think);
		bLogicFrame = true;
		U->TerrainGaitTick();  // UpdateSneak: costly ground makes a run walk (ACC-7fcc3b4)
		if (!DistantAIThinks(U))
		{
			continue;  // development probe: a quiet, far NPC decides less often
		}
		// A clip ends the tick before think, but every unit looks through it: game.exe's think 5d53b0 updates the
		// perception (5cb700) before its acting return (state 5), NPCs as well as the party (ACC-8174a24; before:
		// only player_perceive did).
		if (U->InAction())
		{
			NoticedTick();
			continue;
		}
		bThought = true;
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Notice);
			NoticedTick();
		}
		// Fear first (its priority beats Suspection when it takes over).
		if (!FearLogic())
		{
			// think: Aggression before Suspection, every logic tick, whatever
			// ended the last order (an alarm, a script, a finished story walk).
			if (!U->bPlayerUnit && IsFree() && State != EState::Looting && State != EState::Casting && EngagesOnNotice() && EngagesByItself())
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_NextEnemy);
				if (AEIUnit* Foe = ReachableEnemy())  // GH-250: only a foe in reach interrupts Suspection
				{
					Fight(Foe);
				}
			}
			if (State != EState::Fighting)
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Suspicion);
				InvestigateCorpses();
				SuspicionLogic();
			}
		}
		{
			TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_CalmCast);
			CalmCastLogic();
		}
		// ai.gd chatter: none while suspicious or afraid, none for the party; only the guard, patrol, sentry and
		// fighting motivations roll (ei::acks::chatterAck, ACC-9bf084d).
		if (const int32 Line = ei::acks::chatterAck(LogicModel, State == EState::Fighting);
			Line && !U->bPlayerUnit && State != EState::Suspicious && State != EState::Fleeing && State != EState::Dead
			&& ei::acks::chatterRoll(EITestRolls::Roll(EITestRolls::EPurpose::Chatter, U, [] { return FMath::Rand(); })))
		{
			UEIAudioSubsystem::React(U, Line);
		}
	}
	DirectStrikeTick(DeltaSeconds);
	// unit.gd _tick: a turn, a hold and an idle's next decision wait the clip out.
	if (U->InAction() && (State == EState::Suspicious || State == EState::Idle || State == EState::Fleeing || State == EState::Glancing))
	{
		RetryIn -= DeltaSeconds;
		PartyCallIn -= DeltaSeconds;
		return;
	}
	switch (State)
	{
	case EState::Suspicious:
		if (SuspHold >= 0.0f)
		{
			FRotator R = U->GetActorRotation();
			R.Yaw = FMath::FixedTurn(R.Yaw, SuspYaw, U->TurnRate * DeltaSeconds);
			U->SetActorRotation(R);
			if (FMath::Abs(FMath::FindDeltaAngleDegrees(R.Yaw, SuspYaw)) < 0.1f && (SuspHold -= DeltaSeconds) < 0.0f)
			{
				SuspHold = -1.0f;
			}
		}
		break;
	case EState::Idle:
		// calm_tick is part of think: a unit looks first, so a calm glance never turns it
		// away from what it would have noticed on this tick.
		// GH-247: a calm motivation outranks the Player one, so a villager whose scripted walk ended short walks
		// to its post again (the original's Sentry tick re-issues the walk whenever its state is 0).
		if (!PlayerRules() && (RetryIn -= DeltaSeconds) <= 0.0f)
		{
			if (bThought)
			{
				StartCalm();
			}
		}
		else if (PlayerRules() && EngagesByItself() && !PartyLeader.IsValid() && bThought)
		{
			// The Player motivation's engage check, every AI tick while idle, and never between ticks:
			// an enemy it sees, else one a party unit within PlayerCallForHelp
			// fights (-EINoPartyCall: seen enemies only).
			static const bool bNoPartyCall = FParse::Param(FCommandLine::Get(), TEXT("EINoPartyCall"));
			PartyCallIn = ei::play::LogicTick;
			AEIUnit* Next = PartyTarget();
			if (!Next && !bNoPartyCall && (Next = PartyCallTarget()) != nullptr)
			{
				++PartyCallJoins;
			}
			if (Next)
			{
				StopPartyOnEngage(Next);
				UEIAudioSubsystem::Ack(U, ei::acks::DECIDE_TO_ATTACK);  // _player: ack 0x1c "decide to attack"
				Fight(Next);
				FightTick(DeltaSeconds);  // unit.gd: think queues the order and _tick carries it out in this tick
			}
		}
		break;
	case EState::Fleeing:
		if (Glances.IsEmpty() || GetMoveStatus() != EPathFollowingStatus::Idle || bFleeGlanceNew)
		{
			bFleeGlanceNew = false;
			break;
		}
		[[fallthrough]];
	case EState::Glancing:
	{
		// ai.gd _calm_busy, one step a think: the rotate order; on the next think the deadline; on reaching
		// it the glance is dropped; on the next think the next rotate, or with none left busy = false; and
		// on the think after that the next _calm_go (the idle branch here, or FearLogic for a Fear look).
		if (Glances.IsEmpty())
		{
			if (bThought && SimNow() > GlancesEndedAt)
			{
				State = EState::Idle;
				RetryIn = 0.0f;
			}
			break;
		}
		FRotator R = U->GetActorRotation();
		const float Rate = Glances[0].TurnRate > 0.0f ? Glances[0].TurnRate : U->TurnRate;
		const bool bTurning = FMath::Abs(FMath::FindDeltaAngleDegrees(R.Yaw, Glances[0].Yaw)) > 0.0573f;
		// A step of _calm_busy is a think, not a frame: frames between ticks only carry on a turn.
		if (GlanceUntil >= 0.0)
		{
			// A deadline set stands, whatever turned the unit meanwhile (a calm cast).
			if (bThought && SimNow() >= GlanceUntil)
			{
				GlanceUntil = -1.0;
				Glances.RemoveAt(0);
				bRestHold = false;  // the next glance's turn is the next order
				bGlanceTurns = false;
				if (Glances.IsEmpty())
				{
					GlancesEndedAt = SimNow();
				}
			}
		}
		else if (bTurning)
		{
			bGlanceTurns = bGlanceTurns || bThought;
			if (bGlanceTurns)
			{
				R.Yaw = FMath::FixedTurn(R.Yaw, Glances[0].Yaw, Rate * DeltaSeconds);
				U->SetActorRotation(R);
			}
		}
		else if (bThought)
		{
			GlanceUntil = SimNow() + double(FMath::RoundToInt(Glances[0].Hold / ei::play::LogicTick)) * 0.055;
			if (Glances[0].bRest && !bRestHold && State == EState::Glancing)
			{
				bRestHold = true;  // the Rest order 0xb: posture 4 until the next order
				++RestGlances;
			}
		}
		break;
	}
	case EState::Fighting:
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(EIAI_Fight);
		FightTick(DeltaSeconds);
		break;
	}
	case EState::Casting:
		CastTick(DeltaSeconds);
		break;
	case EState::Looting:
		if (LootPhase == 0 && bStealing)
		{
			// The "follow" approach: the victim may walk on; steal once inside the reach.
			const AEIUnit* Victim = LootTarget.Get();
			const APawn* P = GetPawn();
			if (!Victim || !Victim->IsAlive())
			{
				StopMovement();
				State = EState::Idle;
				bStealing = false;
			}
			else if (P && FVector::Dist2D(EILogicAt(P), EILogicAt(Victim)) <= StealReachTo(Victim))
			{
				StopMovement();
				LootPhase = 1;
			}
		}
		if (LootPhase > 0)
		{
			LootTick(DeltaSeconds);
		}
		break;
	case EState::Walking:
		// PAR-423494f: a follower on its way stops where it is when its leader dies (UpdateFollow's StopAction).
		if (LogicModel == 6 && !bPatrolWalk)
		{
			const AEIUnit* L = FollowTarget.Get();
			if (L && !L->IsAlive())
			{
				StopMovement();
				State = EState::Idle;
				RetryIn = 0.3f;
			}
		}
		break;
	default:
		break;
	}
}
