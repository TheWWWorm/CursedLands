// Controlled engine before-reproducer: no copied reach math or AI workaround.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnitAI.h"
#include "EIPathFollowingComponent.h"
#include "EIUnit.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Navigation/PathFollowingComponent.h"
#include "NavigationData.h"
#include "NavigationSystem.h"
#include "EIFormats.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Serialization/JsonSerializer.h"

namespace
{
FVector EIPathFixtureActorForNav(const FVector& DesiredNav,const FVector& ActorAt,const FVector& NavAt)
{
    // Collision-disabled fixtures cannot use GetSimpleCollisionHalfHeight:
    // the simple collision cylinder can be zero while nav feet are not centre.
    return DesiredNav+(ActorAt-NavAt);
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPathFollowingCompletionTest, "CursedLands.Navigation.ActorGoalCompletion",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)

bool FEIPathFollowingCompletionTest::RunTest(const FString& Parameters)
{
    if (!TestNotNull(TEXT("engine context registry"),GEngine)) return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if (!TestNotNull(TEXT("actual isolated native world"),World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    // The context must outlive actors/components and world cleanup. EndPlay
    // begins teardown even when this deliberately unstarted test world returns
    // false; never fake BeginPlay just to make EndPlay return true.
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    TestTrue(TEXT("PFC fixture owns engine world context"),GEngine->GetWorldContextFromWorld(World)!=nullptr);
    TestFalse(TEXT("PFC fixture does not force BeginPlay"),World->HasBegunPlay());
    TSharedRef<FJsonObject> Report=MakeShared<FJsonObject>();
    Report->SetNumberField(TEXT("schema"),1);
    Report->SetBoolField(TEXT("boundary_component_active"),true);
    TArray<TSharedPtr<FJsonValue>> Cases;
    bool bAnyPrematureSuccess=false;
    auto RunCase=[&](const TCHAR* Label,float Corner,float Acceptance)
    {
        TSharedRef<FJsonObject> Row=MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("case"),Label); Cases.Add(MakeShared<FJsonValueObject>(Row));
        auto Spawn=[&](const FVector& Centre)
        {
            const FTransform At(FRotator::ZeroRotator,Centre);
            auto* U=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),At,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (U) { U->AutoPossessAI=EAutoPossessAI::Disabled; U->FinishSpawning(At); U->SetActorEnableCollision(false); U->SetActorTickEnabled(false); U->HP=100; U->GetCharacterMovement()->SetComponentTickEnabled(false); U->GetCharacterMovement()->SetMovementMode(MOVE_Walking); }
            return U;
        };
        AEIUnit* Unit=Spawn(FVector(1000,1000,300));
        AEIUnit* Goal=Spawn(FVector(1240,1000,300));
        AEIUnitAI* AI=World->SpawnActor<AEIUnitAI>();
        ON_SCOPE_EXIT { if(AI) AI->Destroy(); if(Unit) Unit->Destroy(); if(Goal) Goal->Destroy(); };
        if (!TestTrue(TEXT("native actor-goal pair and controller"),Unit && Goal && AI)) return;
        AI->SetActorTickEnabled(false); AI->Possess(Unit);
        UPathFollowingComponent* PFC=AI->GetPathFollowingComponent();
        if (!TestTrue(TEXT("native boundary path follower"),PFC && PFC->GetClass()==UEIPathFollowingComponent::StaticClass())) return;
        TestTrue(TEXT("movement authority available without a physics tick"),PFC->HasMovementAuthority());
        const FVector Start=Unit->GetNavAgentLocation(),End=Goal->GetNavAgentLocation();
        TArray<FVector> Points{Start};
        if (Corner>0) Points.Add(Start+FVector(Corner,0,0));
        Points.Add(End);
        FNavPathSharedPtr Path(new FNavigationPath(Points));
        FAIMoveRequest Request(Goal);
        Request.SetUsePathfinding(true); Request.SetAllowPartialPath(true);
        Request.SetAcceptanceRadius(Acceptance);
        Request.SetReachTestIncludesAgentRadius(false); Request.SetReachTestIncludesGoalRadius(false);
        Request.SetCanStrafe(true);
        TestTrue(TEXT("complete scripted path accepted by real PFC"),Path->IsValid() && !Path->IsPartial());
        TestTrue(TEXT("actual target exactly matches final path point"),Path->GetEndLocation().Equals(End,.001));
        TestTrue(TEXT("initial distance exactly240cm"),FMath::IsNearlyEqual(FVector::Dist2D(Start,End),240.,.001));
        Row->SetNumberField(TEXT("path_point_count"),Points.Num());
        Row->SetBoolField(TEXT("partial"),Path->IsPartial());
        Row->SetNumberField(TEXT("path_end_error_cm"),FVector::Dist(Path->GetEndLocation(),End));
        Row->SetNumberField(TEXT("acceptance_cm"),Request.GetAcceptanceRadius());
        Row->SetBoolField(TEXT("includes_agent_radius"),Request.IsReachTestIncludingAgentRadius());
        Row->SetBoolField(TEXT("includes_goal_radius"),Request.IsReachTestIncludingGoalRadius());
        Row->SetNumberField(TEXT("capsule_radius_cm"),Unit->GetCapsuleComponent()->GetScaledCapsuleRadius());
        Row->SetNumberField(TEXT("capsule_half_height_cm"),Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
        Row->SetNumberField(TEXT("initial_distance_cm"),FVector::Dist2D(Start,End));
        TArray<TSharedPtr<FJsonValue>> PathJSON;
        for(const FVector& P:Points)
        {
            TSharedRef<FJsonObject> V=MakeShared<FJsonObject>(); V->SetNumberField(TEXT("x"),P.X); V->SetNumberField(TEXT("y"),P.Y); V->SetNumberField(TEXT("z"),P.Z);
            PathJSON.Add(MakeShared<FJsonValueObject>(V));
        }
        Row->SetArrayField(TEXT("path_points"),PathJSON);
        int32 Completions=0; bool bPremature=false;
        TArray<TSharedPtr<FJsonValue>> Events;
        const FDelegateHandle Handle=PFC->OnRequestFinished.AddLambda([&](FAIRequestID Id,const FPathFollowingResult& Result)
        {
            ++Completions;
            const bool bReached=PFC->HasReached(Request);
            const double Distance=FVector::Dist2D(Unit->GetNavAgentLocation(),Goal->GetNavAgentLocation());
            TSharedRef<FJsonObject> Event=MakeShared<FJsonObject>();
            Event->SetNumberField(TEXT("request_id"),Id.GetID());
            Event->SetNumberField(TEXT("code"),int32(Result.Code)); Event->SetNumberField(TEXT("flags"),Result.Flags);
            Event->SetBoolField(TEXT("has_reached_actor_request"),bReached);
            Event->SetBoolField(TEXT("did_move_reach_goal"),PFC->DidMoveReachGoal());
            Event->SetNumberField(TEXT("distance_cm"),Distance); Events.Add(MakeShared<FJsonValueObject>(Event));
            bPremature|=Result.IsSuccess() && !bReached;
        });
        // Unbind outside the callback before abort/destroy can emit more events.
        ON_SCOPE_EXIT { PFC->OnRequestFinished.Remove(Handle); AI->StopMovement(); };
        const FAIRequestID Move=PFC->RequestMove(Request,Path);
        if(!TestTrue(TEXT("real RequestMove returns a live request"),Move.IsValid())) return;
        Row->SetNumberField(TEXT("request_id"),Move.GetID());
        TestEqual(TEXT("PFC starts Moving"),int32(PFC->GetStatus()),int32(EPathFollowingStatus::Moving));
        TestFalse(TEXT("actual actor request starts outside acceptance"),PFC->HasReached(Request));
        TestEqual(TEXT("initial segment starts at point0"),PFC->GetCurrentPathIndex(),uint32(0));
        const FVector Intermediate=PFC->GetCurrentTargetLocation();
        TestTrue(TEXT("first target is the actual first path edge"),Intermediate.Equals(Points[1],.001));
        Row->SetNumberField(TEXT("initial_target_distance_cm"),FVector::Dist2D(Start,Intermediate));
        Row->SetNumberField(TEXT("initial_target_to_final_cm"),FVector::Dist2D(Intermediate,End));
        Row->SetNumberField(TEXT("initial_path_index"),PFC->GetCurrentPathIndex());
        Row->SetBoolField(TEXT("initial_has_reached_actor_request"),PFC->HasReached(Request));
        PFC->TickComponent(.016f,LEVELTICK_All,nullptr);
        Row->SetNumberField(TEXT("first_tick_completions"),Completions);
        Row->SetNumberField(TEXT("first_tick_status"),int32(PFC->GetStatus()));
        Row->SetNumberField(TEXT("first_tick_path_index"),PFC->GetCurrentPathIndex());
        Row->SetNumberField(TEXT("first_tick_actor_motion_cm"),FVector::Dist(Unit->GetNavAgentLocation(),Start));
        Row->SetBoolField(TEXT("first_tick_has_reached_actor_request"),PFC->HasReached(Request));
        TestTrue(TEXT("no pawn motion is needed to exercise real completion"),Unit->GetNavAgentLocation().Equals(Start,.001));
        if (Corner!=90 || Acceptance!=160)
            TestEqual(TEXT("control does not complete at the initial240cm"),Completions,0);
        // Functional invariant deliberately FAILS on the unfixed stock engine.
        // Do not replace it with an expectation that the bad Success occurred.
        TestFalse(TEXT("Success must satisfy the original actor-goal HasReached request"),bPremature);
        bAnyPrematureSuccess|=bPremature;
        if(PFC->GetStatus()==EPathFollowingStatus::Moving)
        {
            Unit->SetActorLocation(Goal->GetActorLocation()-FVector(Acceptance*.5,0,0),false,nullptr,ETeleportType::TeleportPhysics);
            TestTrue(TEXT("normal final-distance control genuinely reaches actor request"),PFC->HasReached(Request));
            for(int32 Tick=0;Tick<4 && PFC->GetStatus()==EPathFollowingStatus::Moving;++Tick)
                PFC->TickComponent(.016f,LEVELTICK_All,nullptr);
            TestEqual(TEXT("normal final-distance control emits exactly one completion"),Completions,1);
            TestTrue(TEXT("normal final-distance control completes successfully"),PFC->DidMoveReachGoal());
            TestFalse(TEXT("normal final-distance control never emits false Success"),bPremature);
        }
        Row->SetBoolField(TEXT("premature_success"),bPremature);
        Row->SetArrayField(TEXT("completion_events"),Events);
    };
    RunCase(TEXT("three_point_short_last_edge"),90,160);
    RunCase(TEXT("two_point_same_goal"),0,160);
    RunCase(TEXT("three_point_long_last_edge"),20,160);
    RunCase(TEXT("three_point_smaller_acceptance"),90,40);
    TArray<TSharedPtr<FJsonValue>> GoalControls;
    auto RunGoalControl=[&](const TCHAR* Label,bool bPoint,bool bMoving,bool bStock,bool AgentRadius,bool GoalRadius,bool bDefaults)
    {
        TSharedRef<FJsonObject> Row=MakeShared<FJsonObject>(); Row->SetStringField(TEXT("case"),Label);
        GoalControls.Add(MakeShared<FJsonValueObject>(Row));
        auto Spawn=[&](const FVector& Centre)
        {
            const FTransform At(FRotator::ZeroRotator,Centre);
            auto U=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),At,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if(U){U->AutoPossessAI=EAutoPossessAI::Disabled;U->FinishSpawning(At);U->SetActorEnableCollision(false);U->SetActorTickEnabled(false);U->HP=100;U->GetCharacterMovement()->SetComponentTickEnabled(false);U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);}
            return U;
        };
        // Both radius flags include real capsule overlap. Keep that control
        // genuinely outside the request too, verified by native HasReached.
        const float Separation=(!bDefaults && AgentRadius && GoalRadius)?320.f:240.f;
        AEIUnit* U=Spawn(FVector(2000,2000,300)); AEIUnit* T=Spawn(FVector(2000+Separation,2000,300));
        AAIController* C=bStock?World->SpawnActor<AAIController>():World->SpawnActor<AEIUnitAI>();
        ON_SCOPE_EXIT {if(C)C->Destroy();if(U)U->Destroy();if(T)T->Destroy();};
        if(!TestTrue(TEXT("goal control native actors"),U && T && C))return;
        C->SetActorTickEnabled(false);C->Possess(U);auto PFC=C->GetPathFollowingComponent();
        if(!TestTrue(TEXT("goal control uses requested native component class"),PFC && PFC->GetClass()==(bStock?UPathFollowingComponent::StaticClass():UEIPathFollowingComponent::StaticClass())))return;
        const FVector Start=U->GetNavAgentLocation(),End=T->GetNavAgentLocation();
        TArray<FVector> Points{Start};if(!bMoving)Points.Add(Start+FVector(90,0,0));Points.Add(End);
        FNavPathSharedPtr Path(new FNavigationPath(Points));
        FAIMoveRequest Request;
        if(bPoint)Request.SetGoalLocation(End);else Request.SetGoalActor(T);
        Request.SetUsePathfinding(true);Request.SetAllowPartialPath(true);
        if(!bDefaults){Request.SetAcceptanceRadius(160);Request.SetReachTestIncludesAgentRadius(AgentRadius);Request.SetReachTestIncludesGoalRadius(GoalRadius);}
        Request.SetCanStrafe(true);
        const float Requested=Request.GetAcceptanceRadius();
        const bool IncludesAgent=Request.IsReachTestIncludingAgentRadius(),IncludesGoal=Request.IsReachTestIncludingGoalRadius();
        int32 Completions=0;bool Premature=false;TArray<TSharedPtr<FJsonValue>> Events;
        const auto Handle=PFC->OnRequestFinished.AddLambda([&](FAIRequestID Id,const FPathFollowingResult& Result)
        {
            ++Completions;const bool Reached=PFC->HasReached(Request);Premature|=Result.IsSuccess() && !Reached;
            TSharedRef<FJsonObject> Event=MakeShared<FJsonObject>();Event->SetNumberField(TEXT("id"),Id.GetID());
            Event->SetNumberField(TEXT("code"),int32(Result.Code));Event->SetNumberField(TEXT("flags"),Result.Flags);
            Event->SetBoolField(TEXT("has_reached_request"),Reached);Event->SetBoolField(TEXT("did_move_reach_goal"),PFC->DidMoveReachGoal());
            Event->SetNumberField(TEXT("actor_distance_cm"),FVector::Dist2D(U->GetNavAgentLocation(),T->GetNavAgentLocation()));
            Events.Add(MakeShared<FJsonValueObject>(Event));
        });
        ON_SCOPE_EXIT {PFC->OnRequestFinished.Remove(Handle);C->StopMovement();};
        const auto Id=PFC->RequestMove(Request,Path);
        if(!TestTrue(TEXT("goal control real RequestMove"),Id.IsValid()))return;
        TestFalse(TEXT("goal control initially outside original request"),PFC->HasReached(Request));
        if(bMoving)
        {
            // Reach the old final point while the actor has moved another240cm.
            // The native last-segment cache is stale; the request itself is live.
            T->AddActorWorldOffset(FVector(240,0,0),false,nullptr,ETeleportType::TeleportPhysics);
            U->AddActorWorldOffset(FVector(240,0,0),false,nullptr,ETeleportType::TeleportPhysics);
            TestTrue(TEXT("moving control stands exactly at old final path point"),U->GetNavAgentLocation().Equals(End,.001));
            TestFalse(TEXT("moving actor remains outside actual request"),PFC->HasReached(Request));
        }
        const FVector BeforeTick=U->GetNavAgentLocation();
        Row->SetStringField(TEXT("goal_kind"),bPoint?TEXT("point"):TEXT("actor"));
        Row->SetBoolField(TEXT("moving_actor"),bMoving);Row->SetBoolField(TEXT("stock_before"),bStock);Row->SetBoolField(TEXT("defaults"),bDefaults);
        Row->SetNumberField(TEXT("request_id"),Id.GetID());Row->SetNumberField(TEXT("requested_acceptance"),Requested);
        Row->SetNumberField(TEXT("resolved_acceptance"),PFC->GetAcceptanceRadius());
        Row->SetBoolField(TEXT("includes_agent_radius"),IncludesAgent);Row->SetBoolField(TEXT("includes_goal_radius"),IncludesGoal);
        Row->SetNumberField(TEXT("pre_tick_actor_distance_cm"),FVector::Dist2D(BeforeTick,T->GetNavAgentLocation()));
        PFC->TickComponent(.016f,LEVELTICK_All,nullptr);
        Row->SetNumberField(TEXT("first_tick_completions"),Completions);
        Row->SetNumberField(TEXT("tick_motion_cm"),FVector::Dist(BeforeTick,U->GetNavAgentLocation()));
        TestTrue(TEXT("goal control observes without a pawn motion tick"),BeforeTick.Equals(U->GetNavAgentLocation(),.001));
        TestEqual(TEXT("original requested acceptance unchanged"),Request.GetAcceptanceRadius(),Requested);
        TestEqual(TEXT("original agent-radius flag unchanged"),Request.IsReachTestIncludingAgentRadius(),IncludesAgent);
        TestEqual(TEXT("original goal-radius flag unchanged"),Request.IsReachTestIncludingGoalRadius(),IncludesGoal);
        if(bStock)
        {
            TestEqual(TEXT("same-DLL stock counterfactual completes at intermediate corner"),Completions,1);
            TestTrue(TEXT("same-DLL stock counterfactual preserves actual before failure"),Premature);
        }
        else
        {
            TestEqual(TEXT("corrected goal control never finishes outside original request"),Completions,0);
            TestFalse(TEXT("corrected goal control has no false Success"),Premature);
            const FVector Final=bPoint?End:T->GetNavAgentLocation();
            const float Resolved=PFC->GetAcceptanceRadius();
            const FVector DesiredNav=Final+FVector(-Resolved*.5,0,0);
            const FVector ActorBefore=U->GetActorLocation(),NavBefore=U->GetNavAgentLocation();
            const FVector DesiredActor=EIPathFixtureActorForNav(DesiredNav,ActorBefore,NavBefore);
            auto Position=[&](const TCHAR* Key,const FVector& Value)
            {
                TSharedRef<FJsonObject> V=MakeShared<FJsonObject>();
                V->SetNumberField(TEXT("x"),Value.X);V->SetNumberField(TEXT("y"),Value.Y);V->SetNumberField(TEXT("z"),Value.Z);
                Row->SetObjectField(Key,V);
            };
            Position(TEXT("actor_before_final"),ActorBefore);Position(TEXT("nav_before_final"),NavBefore);
            Position(TEXT("actor_from_nav_delta"),ActorBefore-NavBefore);
            Position(TEXT("desired_nav"),DesiredNav);Position(TEXT("desired_actor"),DesiredActor);
            Position(TEXT("goal_actor"),T->GetActorLocation());Position(TEXT("goal_nav"),T->GetNavAgentLocation());
            Row->SetNumberField(TEXT("simple_collision_half_height_cm"),U->GetSimpleCollisionHalfHeight());
            Row->SetNumberField(TEXT("scaled_capsule_half_height_cm"),U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
            U->SetActorLocation(DesiredActor,false,nullptr,ETeleportType::TeleportPhysics);
            Position(TEXT("actual_final_actor"),U->GetActorLocation());Position(TEXT("actual_final_nav"),U->GetNavAgentLocation());
            const double PositionError=FVector::Dist(U->GetNavAgentLocation(),DesiredNav);
            Row->SetNumberField(TEXT("final_nav_roundtrip_error_cm"),PositionError);
            TestTrue(TEXT("actual final nav position matches requested nav point"),PositionError<.001);
            TestTrue(TEXT("goal control genuinely reaches original request"),PFC->HasReached(Request));
            for(int Tick=0;Tick<4 && PFC->GetStatus()==EPathFollowingStatus::Moving;++Tick)PFC->TickComponent(.016f,LEVELTICK_All,nullptr);
            TestEqual(TEXT("goal control has exactly one actual final completion"),Completions,1);
            TestTrue(TEXT("goal control actual final completion Success"),PFC->DidMoveReachGoal());
            TestFalse(TEXT("goal control final completion matches original request"),Premature);
        }
        Row->SetBoolField(TEXT("premature_success"),Premature);Row->SetArrayField(TEXT("events"),Events);
    };
    RunGoalControl(TEXT("stock_same_dll_before"),false,false,true,false,false,false);
    RunGoalControl(TEXT("point_final_goal"),true,false,false,false,false,false);
    RunGoalControl(TEXT("moving_actor_last_segment"),false,true,false,false,false,false);
    RunGoalControl(TEXT("native_request_defaults"),false,false,false,false,false,true);
    for(int Flags=0;Flags<4;++Flags)
        RunGoalControl(*FString::Printf(TEXT("radius_flags_%d"),Flags),false,false,false,(Flags&1)!=0,(Flags&2)!=0,false);
    // Real engine reentrancy: this world deliberately has no navigation system.
    // No completion is injected. Native MoveToLocation produces synchronous Invalid.
    TestNull(TEXT("nested failure fixture has no navigation system"),FNavigationSystem::GetCurrent<UNavigationSystemV1>(World));
    auto Replans=MakeShared<FJsonObject>();TArray<TSharedPtr<FJsonValue>> ReplanControls;
    auto RunNestedFailure=[&](const TCHAR* Label,bool GroupAdjacent,bool StopAfterQueue,bool CancelInCallback)
    {
        auto Row=MakeShared<FJsonObject>();Row->SetStringField(TEXT("case"),Label);ReplanControls.Add(MakeShared<FJsonValueObject>(Row));
        auto Spawn=[&](FVector Centre){const FTransform At(FRotator::ZeroRotator,Centre);auto U=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),At,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);if(U){U->AutoPossessAI=EAutoPossessAI::Disabled;U->FinishSpawning(At);U->SetActorEnableCollision(false);U->SetActorTickEnabled(false);U->GetCharacterMovement()->SetComponentTickEnabled(false);U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);U->HP=100;U->bPlayerUnit=true;U->bAggressive=false;}return U;};
        auto U=Spawn(FVector(3000,3000,300));auto AI=World->SpawnActor<AEIUnitAI>();AEIUnit* Other=nullptr;AEIUnitAI* OtherAI=nullptr;
        ON_SCOPE_EXIT {if(OtherAI)OtherAI->Destroy();if(Other)Other->Destroy();if(AI)AI->Destroy();if(U)U->Destroy();};
        if(!TestTrue(TEXT("nested failure real native pawn/controller"),U && AI))return;
        AI->SetActorTickEnabled(false);AI->Possess(U);auto PF=AI->GetPathFollowingComponent();if(!TestNotNull(TEXT("nested failure real PFC"),PF))return;
        if(GroupAdjacent){Other=Spawn(FVector(3100,3000,300));OtherAI=World->SpawnActor<AEIUnitAI>();if(!TestTrue(TEXT("group adjacent native pair"),Other && OtherAI))return;OtherAI->SetActorTickEnabled(false);OtherAI->Possess(Other);OtherAI->State=AEIUnitAI::EState::Ordered;}
        TSharedPtr<FEIGroupMove> Group;
        if (GroupAdjacent)
        {
            Group = MakeShared<FEIGroupMove>();
            Group->Members = {U, Other};
            AI->MoveGroup = OtherAI->MoveGroup = Group;
        }
        TestEqual(TEXT("native group-near control"),AI->GroupMemberNear(),GroupAdjacent);
        TArray<TSharedPtr<FJsonValue>> Events;int32 Calls=0;
        const auto Handle=PF->OnRequestFinished.AddLambda([&](FAIRequestID Id,const FPathFollowingResult& Result){auto Event=MakeShared<FJsonObject>();Event->SetNumberField(TEXT("request_id"),Id.GetID());Event->SetNumberField(TEXT("code"),int32(Result.Code));Event->SetNumberField(TEXT("flags"),uint32(Result.Flags));Event->SetNumberField(TEXT("order_replans_at_callback"),AI->OrderReplans);Events.Add(MakeShared<FJsonValueObject>(Event));if(CancelInCallback)AI->ScriptStop();});
        ON_SCOPE_EXIT {PF->OnRequestFinished.Remove(Handle);AI->StopMovement();};
        const double Now=World->GetTimeSeconds();AI->OrderMove(FVector(5000,3000,300),false,Group);++Calls;
        Row->SetBoolField(TEXT("group_adjacent"),GroupAdjacent);Row->SetBoolField(TEXT("ordered_after_first"),AI->IsOrdered());Row->SetNumberField(TEXT("first_replans"),AI->OrderReplans);Row->SetNumberField(TEXT("first_retry_delay_s"),AI->RetryAt-Now);Row->SetNumberField(TEXT("first_no_path_refusals"),AI->NoPathRefusals);Row->SetNumberField(TEXT("first_group_retries"),AI->GroupMoveRetries);
        if(CancelInCallback)
        {
            TestFalse(TEXT("completion callback cancellation stays stopped"),AI->IsOrdered());
            TestTrue(TEXT("callback cancellation leaves no queued retry"),AI->RetryUntil<0);
            TestEqual(TEXT("callback cancellation does not refuse the superseded move"),AI->NoPathRefusals,0);
            TestEqual(TEXT("callback cancellation does not start the group fallback"),AI->GroupMoveRetries,0);
            const int32 BeforeTick=Events.Num();
            AI->Tick(0);
            TestEqual(TEXT("callback cancellation emits no further path request"),Events.Num(),BeforeTick);
        }
        else
        {
            TestTrue(TEXT("synchronous Invalid retains actual ordered replan"),AI->IsOrdered());TestEqual(TEXT("first Invalid consumes one existing replan"),AI->OrderReplans,1);TestEqual(TEXT("queued Invalid is not final no-path"),AI->NoPathRefusals,0);TestEqual(TEXT("nested queue does not reset group fallback clock"),AI->GroupMoveRetries,0);
            TestTrue(TEXT("existing next-tick deadline unchanged"),FMath::IsNearlyEqual(AI->RetryAt-Now,double(ei::play::LogicTick),.000001));TestTrue(TEXT("actual pending retry is valid"),AI->RetryUntil>=AI->RetryAt && AI->RetryAt>Now);
            // Ordinary Tick before the due time cannot request another path.
            const int32 BeforeTick=Events.Num();AI->Tick(0);TestEqual(TEXT("early ordinary AI tick does not dispatch retry"),Events.Num(),BeforeTick);
            if(StopAfterQueue)
            {AI->ScriptStop();AI->Tick(0);TestFalse(TEXT("ordinary Stop cancels queued move"),AI->IsOrdered());TestTrue(TEXT("normal AI tick retires stopped queue"),AI->RetryUntil<0);TestEqual(TEXT("Stop emits no extra Invalid request"),Events.Num(),BeforeTick);}
            else
            {
                // Explicitly drive the production retry entry, not synthetic completions or clock writes.
                // These six request calls test the existing finite budget; early Tick above tests timing.
                for(int32 Attempt=1;Attempt<5;++Attempt){AI->MoveOrFail(AI->RetryGoal);++Calls;TestTrue(TEXT("remaining existing replans stay ordered"),AI->IsOrdered());TestEqual(TEXT("each real Invalid consumes one replan"),AI->OrderReplans,Attempt+1);}
                AI->MoveOrFail(AI->RetryGoal);++Calls;TestEqual(TEXT("existing replan budget is still five"),AI->OrderReplans,5);TestFalse(TEXT("sixth real Invalid exhausts order"),AI->IsOrdered());TestTrue(TEXT("exhaustion emits final no-path"),AI->NoPathRefusals>0);
                AI->Tick(0);TestTrue(TEXT("exhausted order has no queued retry"),AI->RetryUntil<0);
            }
        }
        for(const auto& Event:Events){const auto E=Event->AsObject();TestEqual(TEXT("actual engine no-nav result Invalid"),int32(E->GetNumberField(TEXT("code"))),int32(EPathFollowingResult::Invalid));TestEqual(TEXT("actual Invalid has no fabricated extra flags"),int32(E->GetNumberField(TEXT("flags"))),0);}
        Row->SetNumberField(TEXT("production_request_calls"),Calls);Row->SetNumberField(TEXT("final_replans"),AI->OrderReplans);Row->SetNumberField(TEXT("final_no_path_refusals"),AI->NoPathRefusals);Row->SetBoolField(TEXT("final_ordered"),AI->IsOrdered());Row->SetBoolField(TEXT("final_retry_cleared"),AI->RetryUntil<0);Row->SetArrayField(TEXT("events"),Events);
    };
    RunNestedFailure(TEXT("solo_five_budget"),false,false,false);
    RunNestedFailure(TEXT("adjacent_group_keeps_nested_schedule"),true,false,false);
    RunNestedFailure(TEXT("ordinary_stop_cancels_queue"),false,true,false);
    RunNestedFailure(TEXT("completion_callback_cancels_queue"),false,false,true);
    RunNestedFailure(TEXT("group_completion_callback_cancels_queue"),true,false,true);
    Replans->SetArrayField(TEXT("controls"),ReplanControls);Report->SetObjectField(TEXT("nested_failure_replan"),Replans);
    Report->SetArrayField(TEXT("goal_controls"),GoalControls);
    Report->SetArrayField(TEXT("cases"),Cases);
    Report->SetBoolField(TEXT("premature_success_observed"),bAnyPrematureSuccess);
    Report->SetBoolField(TEXT("production_ai_modified"),true);
    FString Output;
    if(FParse::Value(FCommandLine::Get(),TEXT("EIPathFollowingCompletionProbe="),Output))
    {
        FString JSON; FJsonSerializer::Serialize(Report,TJsonWriterFactory<>::Create(&JSON));
        IFileManager::Get().MakeDirectory(*FPaths::GetPath(Output),true);
        TestTrue(TEXT("native completion receipt serialized"),FFileHelper::SaveStringToFile(JSON,*Output));
    }
    return true;
}
#endif
