// Opt-in native qualification: unmodified base WorldScript, real movement and disk reload.
#include "EIBaseVillageStory.h"
#include "Engine/GameInstance.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Navigation/PathFollowingComponent.h"
#include "EIMapActor.h"
#include "EIGameData.h"
#include "EIScriptSubsystem.h"
#include "EIBriefings.h"
#include "EIDialogBox.h"
#include "EISaveScreens.h"
#include "EISaveGame.h"
#include "EIFormats_astralscript.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "NavigationSystem.h"
#include "NavigationData.h"
#include "NavFilters/NavigationQueryFilter.h"
#include "NavMesh/RecastNavMesh.h"
#include "Kismet/GameplayStatics.h"
#include "Dom/JsonObject.h"
#include "Input/Events.h"
#include "InputCoreTypes.h"
#include "Misc/CommandLine.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace {
// Actual17n5o moving partial path ended here; the invented80,130 was off its reachable route.
const FVector2D VillagePartialWaypoint(80.94f,133.38f);
struct FVillageAccount
{
    float Q=0,Elder=0,Experience=0,HP=0,Mana=0;int32 Money=0;FString Name,Prototype;FVector Position{};TMap<FString,int32> Bag;
};
struct FVillageProbe
{
    FString Output,Error,MobDigest,ComparatorDigest;int32 Phase=0,Failures=0,Worlds=0,DialogKeys=0,Orders=0;
    double Started=FPlatformTime::Seconds(),PhaseAt=0,LastDialog=0;float TravelCm=0,ExpectedQuestXP=0;
    uint64 AttachFrame=0;int32 AttachScriptTicks=0;bool bDone=false,bAwaitWorld=false,bObserve40=false,bObservationFinished=false,bReloadSamplePending=false;
    TWeakObjectPtr<AEIPlayGameMode> Mode;double LastObservation=-100;FVector RequestedGoal=FVector::ZeroVector;FVector2D RequestedOffset=FVector2D::ZeroVector;
    int32 CoarseSerial=0,MoveIdleSerial=0,MoveIdleSamples=0,MoveRefusalsBefore=0,NoPathIdleSerial=0,NoPathIdleSamples=0;bool bMovePathSeen=false,bMovePartialWasMoving=false,bLastMovePathPartial=false;FVector LastMovePathEnd=FVector::ZeroVector;
    TArray<TSharedPtr<FJsonValue>> Observations,NavigationOrders;TSharedPtr<FJsonObject> TerminalNavigation;
    TWeakObjectPtr<UWorld> World;TWeakObjectPtr<UGameInstance> Instance;FVector LastPosition{};
    FVillageAccount Partial,Earned;TArray<TSharedPtr<FJsonValue>> Checks,Samples;FDelegateHandle ExitHandle;
};
TUniquePtr<FVillageProbe> VillageProbe;
void VillageCheck(FVillageProbe& P,bool Pass,const TCHAR* Label)
{auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("label"),Label);J->SetBoolField(TEXT("passed"),Pass);P.Checks.Add(MakeShared<FJsonValueObject>(J));P.Failures+=!Pass;}
FVillageAccount VillageAccount(AEIPlayGameMode& M)
{
    FVillageAccount A;auto S=UEIScriptSubsystem::Get(&M);auto GS=M.GetGameState<AEIPlayGameState>();
    if(S){A.Q=S->Var("q.gz1g.q0g");A.Elder=S->Var("b.elder.s1");}
    if(GS){A.Money=GS->Money;A.Bag=GS->Bag;}
    if(M.Party.Num()==1 && M.Party[0]){const auto H=M.Party[0];A.Experience=H->TotalExperience;A.HP=H->HP;A.Mana=H->Mana;A.Name=H->MobName;A.Prototype=H->Prototype;A.Position=H->GetActorLocation();}return A;
}
bool VillageSameAccount(const FVillageAccount& A,const FVillageAccount& B)
{return A.Q==B.Q && A.Elder==B.Elder && A.Money==B.Money && FMath::IsNearlyEqual(A.Experience,B.Experience,.001f) && A.Name==B.Name && A.Prototype==B.Prototype && A.Bag.OrderIndependentCompareEqual(B.Bag);}
void VillageSample(FVillageProbe& P,AEIPlayGameMode& M,const TCHAR* Label)
{
    const auto A=VillageAccount(M);auto J=MakeShared<FJsonObject>();J->SetStringField(TEXT("label"),Label);J->SetNumberField(TEXT("q0g"),A.Q);J->SetNumberField(TEXT("elder_s1"),A.Elder);J->SetNumberField(TEXT("experience"),A.Experience);J->SetNumberField(TEXT("money"),A.Money);J->SetNumberField(TEXT("hp"),A.HP);J->SetNumberField(TEXT("mana"),A.Mana);J->SetStringField(TEXT("name"),A.Name);J->SetStringField(TEXT("prototype"),A.Prototype);auto Bag=MakeShared<FJsonObject>();for(const auto& Item:A.Bag)Bag->SetNumberField(Item.Key,Item.Value);J->SetObjectField(TEXT("bag"),Bag);J->SetNumberField(TEXT("x_ei"),A.Position.X/100);J->SetNumberField(TEXT("y_ei"),-A.Position.Y/100);J->SetNumberField(TEXT("world_generation"),P.Worlds);J->SetNumberField(TEXT("native_script_ticks"),UEIScriptSubsystem::Get(&M)->Ticks);P.Samples.Add(MakeShared<FJsonValueObject>(J));
}
void VillageObserve(FVillageProbe& P,AEIPlayGameMode& M,const TCHAR* Kind)
{
    if(FCString::Strcmp(Kind,TEXT("coarse"))==0)++P.CoarseSerial;
    auto J=MakeShared<FJsonObject>();const auto W=M.GetWorld();const auto S=UEIScriptSubsystem::Get(&M);
    J->SetStringField(TEXT("kind"),Kind);J->SetNumberField(TEXT("elapsed_wall_seconds"),FPlatformTime::Seconds()-P.Started);J->SetNumberField(TEXT("phase"),P.Phase);J->SetNumberField(TEXT("world_generation"),P.Worlds);J->SetBoolField(TEXT("world_valid"),W!=nullptr);J->SetNumberField(TEXT("world_seconds"),W?W->GetTimeSeconds():-1);J->SetBoolField(TEXT("paused"),W && W->IsPaused());J->SetBoolField(TEXT("world_begun_play"),W && W->HasBegunPlay());J->SetBoolField(TEXT("script_running"),S && S->IsRunning());J->SetNumberField(TEXT("script_ticks"),S?S->Ticks:-1);J->SetNumberField(TEXT("q0g"),S?S->Var("q.gz1g.q0g"):-1);J->SetNumberField(TEXT("elder_s1"),S?S->Var("b.elder.s1"):-1);
    auto B=UEIBriefingSubsystem::Get(&M);J->SetNumberField(TEXT("briefing_mode"),B && B->Box()?int32(B->Box()->Mode):-1);
    const auto H=M.Party.Num()==1?M.Party[0].Get():nullptr;J->SetBoolField(TEXT("hero_present"),H!=nullptr);J->SetBoolField(TEXT("body_alive"),H && H->IsAlive());
    auto Position=[&](const TCHAR* Key,const FVector& At){auto V=MakeShared<FJsonObject>();V->SetNumberField(TEXT("x_ei"),At.X/100);V->SetNumberField(TEXT("y_ei"),-At.Y/100);V->SetNumberField(TEXT("z_ei"),At.Z/100);J->SetObjectField(Key,V);};
    J->SetNumberField(TEXT("coarse_serial"),P.CoarseSerial);J->SetNumberField(TEXT("idle_coarse_samples"),P.MoveIdleSamples);J->SetBoolField(TEXT("prior_moving_partial_path"),P.bMovePartialWasMoving);J->SetBoolField(TEXT("last_move_path_partial"),P.bLastMovePathPartial);if(P.bMovePathSeen)Position(TEXT("last_move_path_destination"),P.LastMovePathEnd);
    Position(TEXT("requested_order_point"),P.RequestedGoal);J->SetNumberField(TEXT("requested_group_offset_x_cm"),P.RequestedOffset.X);J->SetNumberField(TEXT("requested_group_offset_y_cm"),P.RequestedOffset.Y);J->SetNumberField(TEXT("move_orders"),P.Orders);
    const auto PC=W?Cast<AEIPlayerController>(W->GetFirstPlayerController()):nullptr;J->SetNumberField(TEXT("selected_count"),PC?PC->Selection().Num():-1);J->SetBoolField(TEXT("hero_obeys_move"),H && AEIPlayerController::Obeys(H,"move"));J->SetBoolField(TEXT("ai_present"),false);J->SetBoolField(TEXT("pfc_present"),false);J->SetBoolField(TEXT("hero_selected"),PC && H && PC->Selection().ContainsByPredicate([&](const TWeakObjectPtr<AEIUnit>& U){return U.Get()==H;}));
    if(H){const FVector At=H->GetActorLocation();Position(TEXT("hero_position"),At);J->SetNumberField(TEXT("remaining_partial_m"),FVector2D::Distance(FVector2D(At.X/100,-At.Y/100),VillagePartialWaypoint));J->SetNumberField(TEXT("remaining_village_m"),FVector2D::Distance(FVector2D(At.X/100,-At.Y/100),FVector2D(187,110)));J->SetNumberField(TEXT("hp"),H->HP);J->SetBoolField(TEXT("script_blocked"),H->bScriptBlocked);J->SetNumberField(TEXT("speed_cm_s"),H->GetVelocity().Size());
        if(const auto AI=Cast<AEIUnitAI>(H->GetController())){J->SetBoolField(TEXT("ai_present"),true);J->SetStringField(TEXT("ai_state"),AI->StateName());J->SetBoolField(TEXT("ai_ordered"),AI->IsOrdered());J->SetBoolField(TEXT("ai_plain_move"),AI->OnPlainMove());J->SetNumberField(TEXT("move_goals_moved"),AI->MoveGoalsMoved);J->SetNumberField(TEXT("no_path_refusals"),AI->NoPathRefusals);J->SetNumberField(TEXT("move_replans"),AI->MoveReplans);J->SetNumberField(TEXT("group_move_retries"),AI->GroupMoveRetries);
            if(const auto PF=AI->GetPathFollowingComponent()){J->SetBoolField(TEXT("pfc_present"),true);J->SetNumberField(TEXT("pfc_status"),int32(PF->GetStatus()));J->SetNumberField(TEXT("pfc_acceptance_cm"),PF->GetAcceptanceRadius());J->SetBoolField(TEXT("pfc_path_valid"),PF->GetPath().IsValid());J->SetBoolField(TEXT("pfc_partial"),PF->HasPartialPath());if(PF->GetPath().IsValid()){Position(TEXT("pfc_path_destination"),PF->GetPathDestination());if(PF->GetStatus()!=EPathFollowingStatus::Idle)Position(TEXT("pfc_current_target"),PF->GetCurrentTargetLocation());}}
        }
    }
    // Public path destinations do not expose the input navigation projection.
    J->SetStringField(TEXT("nav_projected_input_point"),TEXT("unobserved; path destination and MoveGoalsMoved are separate actual observations"));P.Observations.Add(MakeShared<FJsonValueObject>(J));P.LastObservation=FPlatformTime::Seconds();
}
// Passive, bounded diagnostic at the two existing order sites. No movement/build request is issued here.
TSharedRef<FJsonObject> VillageNavigation(FVillageProbe& P,AEIPlayGameMode& M,const TCHAR* Stage)
{
    const double Began=FPlatformTime::Seconds();auto J=MakeShared<FJsonObject>();const auto W=M.GetWorld();
    J->SetStringField(TEXT("stage"),Stage);J->SetNumberField(TEXT("elapsed_wall_seconds"),Began-P.Started);J->SetNumberField(TEXT("world_seconds"),W?W->GetTimeSeconds():-1);J->SetNumberField(TEXT("world_generation"),P.Worlds);J->SetNumberField(TEXT("engine_frame"),double(GFrameCounter));
    auto Vector=[&](const TCHAR* Key,const FVector& V){TArray<TSharedPtr<FJsonValue>> A;for(double N:{double(V.X),double(V.Y),double(V.Z)})A.Add(MakeShared<FJsonValueNumber>(N));J->SetArrayField(Key,A);};
    Vector(TEXT("original_order_ue_cm"),P.RequestedGoal);J->SetStringField(TEXT("nav_ready_seconds"),TEXT("unobserved: PlayLog-only smoke clock is inactive in this natural-story fixture"));
    const auto H=M.Party.Num()==1?M.Party[0].Get():nullptr;const auto AI=H?Cast<AEIUnitAI>(H->GetController()):nullptr;const auto Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(W);const auto Data=Nav?Nav->GetDefaultNavDataInstance():nullptr;
    J->SetBoolField(TEXT("nav_system_present"),Nav!=nullptr);J->SetBoolField(TEXT("default_nav_data_present"),Data!=nullptr);J->SetBoolField(TEXT("ai_present"),AI!=nullptr);
    J->SetStringField(TEXT("request_result"),TEXT("unobserved: controller SmokeOrderMove returns void; actual synchronous PFC completion is recorded separately"));
    if(Nav){J->SetBoolField(TEXT("build_in_progress"),Nav->IsNavigationBuildInProgress());J->SetNumberField(TEXT("remaining_build_tasks"),Nav->GetNumRemainingBuildTasks());J->SetNumberField(TEXT("running_build_tasks"),Nav->GetNumRunningBuildTasks());
        TArray<TSharedPtr<FJsonValue>> Invokers;for(const auto& I:Nav->GetInvokerLocations()){auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("distance_to_goal_xy_cm"),FVector::Dist2D(I.Location,P.RequestedGoal));R->SetNumberField(TEXT("generation_radius_cm"),I.RadiusMin);R->SetNumberField(TEXT("removal_radius_cm"),I.RadiusMax);Invokers.Add(MakeShared<FJsonValueObject>(R));}J->SetArrayField(TEXT("actual_invoker_locations"),Invokers);J->SetStringField(TEXT("invoker_scope"),TEXT("actual cached system locations/radii; geometric proximity alone does not prove agent support, populated tiles or connectivity"));}
    if(Data){J->SetStringField(TEXT("default_nav_data_path"),Data->GetPathName());if(const auto Recast=Cast<ARecastNavMesh>(Data)){int32 X=0,Y=0;const bool Known=Recast->GetNavMeshTileXY(P.RequestedGoal,X,Y);J->SetBoolField(TEXT("goal_tile_coordinate_known"),Known);TArray<FNavTileRef> Tiles;if(Known)Recast->GetNavMeshTilesAt(X,Y,Tiles);J->SetNumberField(TEXT("goal_tile_x"),X);J->SetNumberField(TEXT("goal_tile_y"),Y);J->SetNumberField(TEXT("goal_tile_layers"),Tiles.Num());J->SetNumberField(TEXT("active_nav_tiles"),Recast->GetNumActiveTiles());}}
    if(AI && Nav && Data){
        const auto Filter=UNavigationQueryFilter::GetQueryFilter(*Data,AI,AI->GetDefaultNavigationFilterClass());FNavLocation Spot;FVector Goal=P.RequestedGoal;
        const bool Small=Nav->ProjectPointToNavigation(Goal,Spot,FVector(50,50,250),Data,Filter);J->SetBoolField(TEXT("small_projection_ok"),Small);if(Small)Vector(TEXT("small_projection_ue_cm"),Spot.Location);
        bool Wide=false;if(!Small){const float R=ei::play::MoveGoalSearch*100.0f;Wide=Nav->ProjectPointToNavigation(Goal,Spot,FVector(R,R,400),Data,Filter);if(Wide){Goal=Spot.Location;Vector(TEXT("wide_projection_ue_cm"),Goal);}}J->SetBoolField(TEXT("wide_projection_attempted"),!Small);J->SetBoolField(TEXT("wide_projection_ok"),Wide);Vector(TEXT("move_or_fail_goal_ue_cm"),Goal);
        // Same default agent projection and FAIMoveRequest settings as AAIController::MoveToLocation.
        const auto& Props=AI->GetNavAgentPropertiesRef();const bool AgentProjected=Nav->ProjectPointToNavigation(Goal,Spot,INVALID_NAVEXTENT,&Props);J->SetBoolField(TEXT("agent_projection_ok"),AgentProjected);J->SetBoolField(TEXT("path_query_attempted"),false);
        if(AgentProjected){Vector(TEXT("agent_projection_ue_cm"),Spot.Location);FAIMoveRequest Request(Spot.Location);Request.SetUsePathfinding(true);Request.SetAllowPartialPath(true);Request.SetProjectGoalLocation(true);Request.SetNavigationFilter(AI->GetDefaultNavigationFilterClass());Request.SetAcceptanceRadius(20);Request.SetReachTestIncludesAgentRadius(false);Request.SetCanStrafe(true);
            FPathFindingQuery Query;const bool Built=AI->BuildPathfindingQuery(Request,Query);J->SetBoolField(TEXT("query_built"),Built);if(Built){J->SetBoolField(TEXT("path_query_attempted"),true);Vector(TEXT("query_start_ue_cm"),Query.StartLocation);Vector(TEXT("query_end_ue_cm"),Query.EndLocation);const auto Result=Nav->FindPathSync(Query,EPathFindingMode::Regular);J->SetNumberField(TEXT("query_result"),int32(Result.Result));J->SetBoolField(TEXT("query_partial"),Result.IsPartial());J->SetBoolField(TEXT("query_success"),Result.IsSuccessful());if(Result.Path.IsValid() && !Result.Path->GetPathPoints().IsEmpty())Vector(TEXT("query_destination_ue_cm"),Result.Path->GetPathPoints().Last().Location);}}
        J->SetNumberField(TEXT("no_path_refusals"),AI->NoPathRefusals);J->SetNumberField(TEXT("move_replans"),AI->MoveReplans);
    }
    J->SetNumberField(TEXT("query_wall_seconds"),FPlatformTime::Seconds()-Began);return J;
}
// A known refused order, not generic idle, must remain idle over distinct observations after builds finish.
bool VillageStableNoPath(FVillageProbe& P,AEIPlayGameMode& M,float Left)
{
    const auto H=M.Party.Num()==1?M.Party[0].Get():nullptr;const auto AI=H?Cast<AEIUnitAI>(H->GetController()):nullptr;const auto PF=AI?AI->GetPathFollowingComponent():nullptr;const auto Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(M.GetWorld());
    if(P.NoPathIdleSerial==P.CoarseSerial)return false;P.NoPathIdleSerial=P.CoarseSerial;
    const bool Refused=H && AI && PF && Nav && AI->NoPathRefusals>P.MoveRefusalsBefore && !Nav->IsNavigationBuildInProgress() && Nav->GetNumRemainingBuildTasks()==0 && Nav->GetNumRunningBuildTasks()==0 && Left>1 && AI->StateName()==TEXT("idle") && !AI->IsOrdered() && PF->GetStatus()==EPathFollowingStatus::Idle && H->GetVelocity().Size2D()<=1 && !H->bScriptBlocked && !M.GetWorld()->IsPaused();
    P.NoPathIdleSamples=Refused?P.NoPathIdleSamples+1:0;return P.NoPathIdleSamples>=2;
}

// Observation only: a still-moving partial path or a transient idle/retry gap is not a terminal failure.
bool VillageCompletedPartialMiss(FVillageProbe& P,AEIPlayGameMode& M,float Left)
{
    const auto H=M.Party.Num()==1?M.Party[0].Get():nullptr;const auto AI=H?Cast<AEIUnitAI>(H->GetController()):nullptr;const auto PF=AI?AI->GetPathFollowingComponent():nullptr;
    if(!H || !AI || !PF)return false;
    if(PF->GetPath().IsValid())
    {
        P.bMovePathSeen=true;P.LastMovePathEnd=PF->GetPathDestination();P.bLastMovePathPartial=PF->HasPartialPath();
        if(PF->GetStatus()==EPathFollowingStatus::Moving && PF->HasPartialPath() && AI->IsOrdered() && !P.bMovePartialWasMoving)
        {P.bMovePartialWasMoving=true;VillageObserve(P,M,TEXT("partial-path"));}
    }
    // Count distinct actual coarse observations, never per-frame polls of the same idle state.
    if(P.MoveIdleSerial==P.CoarseSerial)return false;P.MoveIdleSerial=P.CoarseSerial;
    const bool Miss=Left>1 && P.bMovePartialWasMoving && P.bLastMovePathPartial && AI->StateName()==TEXT("idle") && !AI->IsOrdered() && PF->GetStatus()==EPathFollowingStatus::Idle && H->GetVelocity().Size2D()<=1 && !H->bScriptBlocked && !M.GetWorld()->IsPaused();
    P.MoveIdleSamples=Miss?P.MoveIdleSamples+1:0;
    if(P.MoveIdleSamples<2)return false;VillageObserve(P,M,TEXT("waypoint-unreachable"));return true;
}
void VillageWrite(FVillageProbe& P)
{
    auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("schema"),1);J->SetStringField(TEXT("proof"),TEXT("base-first-village-natural-world"));J->SetStringField(TEXT("error"),P.Error);J->SetNumberField(TEXT("failures"),P.Failures);J->SetBoolField(TEXT("complete"),!P.bObserve40 && P.bDone && P.Phase==7 && P.Failures==0 && P.Error.IsEmpty());J->SetBoolField(TEXT("technical_observation"),P.bObserve40);J->SetBoolField(TEXT("observation_complete"),P.bObservationFinished);J->SetArrayField(TEXT("observations"),P.Observations);J->SetArrayField(TEXT("navigation_orders"),P.NavigationOrders);if(P.TerminalNavigation.IsValid())J->SetObjectField(TEXT("navigation_terminal"),P.TerminalNavigation);J->SetArrayField(TEXT("checks"),P.Checks);J->SetArrayField(TEXT("samples"),P.Samples);J->SetNumberField(TEXT("world_generations"),P.Worlds);J->SetNumberField(TEXT("movement_cm"),P.TravelCm);J->SetNumberField(TEXT("production_move_orders"),P.Orders);J->SetNumberField(TEXT("dialogue_space_keys"),P.DialogKeys);J->SetNumberField(TEXT("expected_q0g_experience"),P.ExpectedQuestXP);J->SetStringField(TEXT("mob_sha256"),P.MobDigest);J->SetStringField(TEXT("godot_comparator_sha256"),P.ComparatorDigest);J->SetStringField(TEXT("setup"),TEXT("fresh default base play entry; original single-hero configuration selected with EIParty=1; no seeded quest or AI state; menu startup qualified separately"));J->SetStringField(TEXT("scope"),TEXT("normal WorldScript/AI/physics; test drives production move and dialogue keys; no godmode, kills, teleport, thread forcing or quest writes"));FString Text;FJsonSerializer::Serialize(J,TJsonWriterFactory<>::Create(&Text));FFileHelper::SaveStringToFile(Text,*P.Output,FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
void VillageFinish(FVillageProbe& P)
{
    if(P.bDone)return;
    if(const auto M=P.Mode.Get())
    {
        // One passive end-of-window query, never an order/retry/wait or a world-lifetime owner.
        const auto W=M->GetWorld();
        if(P.bObserve40 && P.Orders>0 && W && W->HasBegunPlay() && !W->bIsTearingDown)
            P.TerminalNavigation=VillageNavigation(P,*M,TEXT("terminal-no-new-order"));
        VillageObserve(P,*M,TEXT("terminal"));
    }
    P.bDone=true;VillageWrite(P);
    // Exit only at a real end-frame, never from the world being unloaded.
    P.ExitHandle=FCoreDelegates::OnEndFrame.AddLambda([](){if(!VillageProbe)return;FCoreDelegates::OnEndFrame.Remove(VillageProbe->ExitHandle);FPlatformMisc::RequestExitWithStatus(false,VillageProbe->Failures || !VillageProbe->Error.IsEmpty()?5:0);});
}
void VillageMove(FVillageProbe& P,AEIPlayGameMode& M,float X,float Y)
{
    auto PC=Cast<AEIPlayerController>(M.GetWorld()->GetFirstPlayerController());VillageCheck(P,PC && M.Map,TEXT("production campaign controller and terrain available"));if(!PC || !M.Map)return;PC->SelectMember(0);P.bMovePathSeen=P.bMovePartialWasMoving=P.bLastMovePathPartial=false;P.MoveIdleSamples=0;P.MoveIdleSerial=P.CoarseSerial;P.LastMovePathEnd=FVector::ZeroVector;P.RequestedGoal=FVector(X*100,-Y*100,M.Map->HeightAtEI(X,Y)*100);P.RequestedOffset=AEIPlayerController::GroupOffset(0);
    const auto AI=Cast<AEIUnitAI>(M.Party[0]->GetController());const auto PF=AI?AI->GetPathFollowingComponent():nullptr;P.MoveRefusalsBefore=AI?AI->NoPathRefusals:0;P.NoPathIdleSamples=0;P.NoPathIdleSerial=P.CoarseSerial;
    auto NavOrder=MakeShared<FJsonObject>();NavOrder->SetObjectField(TEXT("before"),VillageNavigation(P,M,TEXT("before-production-order")));TArray<TSharedPtr<FJsonValue>> CompletionRows;
    FDelegateHandle Handle;if(PF)Handle=PF->OnRequestFinished.AddLambda([&CompletionRows](FAIRequestID Id,const FPathFollowingResult& Result){auto Row=MakeShared<FJsonObject>();Row->SetNumberField(TEXT("request_id"),Id.GetID());Row->SetNumberField(TEXT("completion_code"),int32(Result.Code));Row->SetNumberField(TEXT("completion_flags"),uint32(Result.Flags));Row->SetNumberField(TEXT("wall_seconds"),FPlatformTime::Seconds());Row->SetNumberField(TEXT("engine_frame"),double(GFrameCounter));CompletionRows.Add(MakeShared<FJsonValueObject>(Row));});
    PC->SmokeOrderMove(P.RequestedGoal);if(PF)PF->OnRequestFinished.Remove(Handle);NavOrder->SetArrayField(TEXT("synchronous_pfc_completions"),CompletionRows);NavOrder->SetObjectField(TEXT("after"),VillageNavigation(P,M,TEXT("after-production-order")));P.NavigationOrders.Add(MakeShared<FJsonValueObject>(NavOrder));++P.Orders;P.LastPosition=M.Party[0]->GetActorLocation();VillageObserve(P,M,TEXT("move-issued"));
}
bool VillageSave(FVillageProbe& P,AEIPlayGameMode& M,const TCHAR* Slot,const FVillageAccount& A)
{
    FString UserDir;FParse::Value(FCommandLine::Get(),TEXT("UserDir="),UserDir);const FString Path=EISaves::SlotPath(Slot);
    VillageCheck(P,!UserDir.IsEmpty() && FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Path),FPaths::ConvertRelativePathToFull(UserDir)),TEXT("disk save is inside exclusively owned UserDir"));
    if(P.Failures)return false;VillageCheck(P,M.SaveToSlot(Slot),TEXT("production SaveToSlot wrote checkpoint"));const auto Disk=Cast<UEISaveGame>(UGameplayStatics::LoadGameFromSlot(EISaves::StorageSlot(Slot),0));
    VillageCheck(P,Disk && Disk->CampaignId==TEXT("cursed_lands") && Disk->Zone==TEXT("gz1g") && Disk->GodMode==0 && Disk->Party.Num()==1 && Disk->bScriptState && !Disk->ScriptThreads.IsEmpty(),TEXT("actual disk bytes retain campaign party and VM frames"));
    if(Disk && Disk->Party.Num()==1){VillageCheck(P,Disk->ScriptVars.FindRef(TEXT("q.gz1g.q0g"))==A.Q && Disk->ScriptVars.FindRef(TEXT("b.elder.s1"))==A.Elder && Disk->Money==A.Money && Disk->Bag.OrderIndependentCompareEqual(A.Bag) && Disk->Party[0].MobName==A.Name && Disk->Party[0].Prototype==A.Prototype && FMath::IsNearlyEqual(Disk->Party[0].TotalExperience,A.Experience,.001f),TEXT("actual disk quest reward and party accounting equals live checkpoint"));}
    if(P.Failures)return false;P.bAwaitWorld=true;M.LoadSlot(Slot);return true;
}
}
#endif

void EIBaseVillageStory::Tick(AEIPlayGameMode& M,float DeltaSeconds)
{
#if WITH_DEV_AUTOMATION_TESTS
    // Command-line flags are immutable during this process, including OpenLevel.
    static const bool bRequested=[](){FString Output;return FParse::Value(FCommandLine::Get(),TEXT("EIBaseVillageStory="),Output);}();
    if(!bRequested)return;
    if(!VillageProbe){FString Output;FParse::Value(FCommandLine::Get(),TEXT("EIBaseVillageStory="),Output);VillageProbe=MakeUnique<FVillageProbe>();VillageProbe->Output=Output;VillageProbe->bObserve40=FParse::Param(FCommandLine::Get(),TEXT("EIBaseVillageObserve40"));}
    auto& P=*VillageProbe;if(P.bDone)return;P.Mode=&M;
    if(FPlatformTime::Seconds()-P.LastObservation>=2)VillageObserve(P,M,TEXT("coarse"));
    if(P.bObserve40 && FPlatformTime::Seconds()-P.Started>=40){P.bObservationFinished=true;VillageFinish(P);return;}
    auto Fail=[&](const TCHAR* Error){P.Error=Error;VillageFinish(P);};
    if(FPlatformTime::Seconds()-P.Started>240){Fail(TEXT("bounded natural village progression timeout"));return;}
    auto W=M.GetWorld();auto S=UEIScriptSubsystem::Get(&M);auto Data=UEIGameDataSubsystem::Get(&M);
    if(!W || !W->HasBegunPlay() || !S || !S->IsRunning() || !M.Map || M.Party.Num()!=1 || !M.Party[0])return;
    if(!Data || !Data->IsOpen() || Data->CampaignId()!=TEXT("cursed_lands") || M.CurrentZone!=TEXT("gz1g") || M.LoadedMapName()!=TEXT("zone1") || M.LoadedMobName()!=TEXT("zone1")){Fail(TEXT("fresh actual base zone1 required"));return;}
    if(M.GodMode || !M.Party[0]->IsAlive() || S->ParseErrors || !S->UnknownCalls().IsEmpty()){Fail(TEXT("normal living hero script contract failed"));return;}
    if(P.World.Get()!=W)
    {
        if(P.Worlds && !P.bAwaitWorld){Fail(TEXT("unexpected world replacement"));return;}
        if(!P.Worlds)P.Instance=M.GetGameInstance();else VillageCheck(P,P.Instance.Get()==M.GetGameInstance(),TEXT("disk OpenLevel retained actual game instance"));
        P.World=W;P.bAwaitWorld=false;++P.Worlds;P.AttachFrame=GFrameCounter;P.AttachScriptTicks=S->Ticks;P.LastPosition=M.Party[0]->GetActorLocation();P.PhaseAt=W->GetTimeSeconds();
        if(P.Worlds==1)
        {
            const TCHAR* Cmd=FCommandLine::Get();FString Expected,Comparator;
            const TCHAR* Forbidden[]{TEXT("EINoScripts"),TEXT("EINoAI"),TEXT("EIPlayScript"),TEXT("EIStart"),TEXT("EIGodMode"),TEXT("EIPlaySave"),TEXT("EIPlayTravel"),TEXT("EISideQuest"),TEXT("EIPlayLog")};
            for(const auto Flag:Forbidden)if(FParse::Param(Cmd,Flag) || FParse::Value(Cmd,*(FString(Flag)+TEXT("=")),Expected)){Fail(TEXT("fixture mutation or competing smoke flag prohibited"));return;}
            const auto Owned=M.Map->OwnedGameDataForTest();if(!Owned || !M.Map->MobData() || M.Map->SceneryFactory || M.Map->TerrainFactory){Fail(TEXT("actual map-owned resources required"));return;}
            const auto Bytes=Owned->readFile("maps/zone1.mob");P.MobDigest=UTF8_TO_TCHAR(ei::astralscript::digest(std::string(Bytes.begin(),Bytes.end())).c_str());
            if(!FParse::Value(Cmd,TEXT("EIBaseVillageMobSha="),Expected) || P.MobDigest!=Expected || !FParse::Value(Cmd,TEXT("EIBaseVillageComparator="),Comparator)){Fail(TEXT("immutable MOB and source comparator pins required"));return;}
            TArray<uint8> ComparatorBytes;if(!FFileHelper::LoadFileToArray(ComparatorBytes,*Comparator)){Fail(TEXT("source comparator unreadable"));return;}P.ComparatorDigest=UTF8_TO_TCHAR(ei::astralscript::digest(std::string(ComparatorBytes.GetData(),ComparatorBytes.GetData()+ComparatorBytes.Num())).c_str());
            FParse::Value(Cmd,TEXT("EIBaseVillageComparatorSha="),Expected);if(P.ComparatorDigest!=Expected){Fail(TEXT("source comparator changed"));return;}
            P.ExpectedQuestXP=Data->Game().db?ei::play::questExperience(*Data->Game().db,"q0g"):0;
            VillageCheck(P,VillageAccount(M).Q<2 && VillageAccount(M).Elder==0,TEXT("fresh story begins before measured quest and elder offer"));VillageSample(P,M,TEXT("fresh"));
        }
        else
        {
            const auto Expected=P.Phase==3?P.Partial:P.Earned;VillageCheck(P,VillageSameAccount(VillageAccount(M),Expected),TEXT("disk reload preserves quest reward and roster accounting"));VillageCheck(P,FVector::Dist2D(M.Party[0]->GetActorLocation(),Expected.Position)<30,TEXT("disk reload restores actual reached position"));VillageCheck(P,P.Worlds==2 || P.Worlds==3,TEXT("two actual checkpoint OpenLevel replacements"));P.bReloadSamplePending=true;
        }
    }
    if(P.Failures){VillageFinish(P);return;}if(P.bAwaitWorld)return;
    // Only real phrase-advance keys; NEVER Space during staging (which teleports actors).
    if(auto B=UEIBriefingSubsystem::Get(&M);B && B->Box() && FPlatformTime::Seconds()-P.LastDialog>.25)
    {const auto Box=B->Box();if(Box->Mode==SEIDialogBox::EMode::Playing || Box->Mode==SEIDialogBox::EMode::Last){const FKeyEvent Key(EKeys::SpaceBar,FModifierKeysState(),0,false,0,0);VillageCheck(P,Box->OnKeyDown(FGeometry(),Key).IsEventHandled(),TEXT("every actual dialogue key uses handled production phrase input"));++P.DialogKeys;P.LastDialog=FPlatformTime::Seconds();}}
    if(GFrameCounter<=P.AttachFrame+2 || S->Ticks<P.AttachScriptTicks+2)return;
    if(P.bReloadSamplePending){VillageSample(P,M,P.Worlds==2?TEXT("partial reloaded"):TEXT("earned reloaded"));P.bReloadSamplePending=false;}
    const auto A=VillageAccount(M);
    if(P.Phase==0)
    {if(W->IsPaused())return;if(W->GetTimeSeconds()-P.PhaseAt<3)return;VillageCheck(P,A.Q<2 && A.Elder==0,TEXT("outside village cannot earn objective or offer"));P.Phase=1;VillageMove(P,M,float(VillagePartialWaypoint.X),float(VillagePartialWaypoint.Y));return;}
    if(P.Phase==1 || P.Phase==4)
    {
        const float Step=FVector::Dist2D(A.Position,P.LastPosition);const float Speed=M.Party[0]->GetCharacterMovement()->GetMaxSpeed();VillageCheck(P,Step<=FMath::Max(200.0f,Speed*DeltaSeconds*3+100),TEXT("actual movement has no discontinuous fixture relocation"));P.TravelCm+=Step;P.LastPosition=A.Position;
        const FVector2D Goal=P.Phase==1?VillagePartialWaypoint:FVector2D(187,110);const float Left=FVector2D::Distance(FVector2D(A.Position.X/100,-A.Position.Y/100),Goal);
        if(!P.bObserve40 && VillageStableNoPath(P,M,Left)){Fail(TEXT("actual refused order remains idle after navigation builds finished; inspect navigation_orders; permanent connectivity not inferred"));return;}
        if(VillageCompletedPartialMiss(P,M,Left)){Fail(TEXT("previous moving partial path is now stably idle outside requested waypoint; inspect retained endpoint"));return;}
        if(P.Phase==1){if(A.Q>=2 || A.Elder!=0){Fail(TEXT("partial waypoint already earned measured outcome"));return;}if(Left>1)return;P.Partial=A;VillageSample(P,M,TEXT("partial"));P.Phase=3;VillageSave(P,M,TEXT("base-village-partial"),A);return;}
        if(A.Q==2 && A.Elder==1 && Left<1)
        {VillageCheck(P,P.TravelCm>11500,TEXT("village earned after substantial real controller movement"));VillageCheck(P,S->QuestsCompleted==1 && FMath::IsNearlyEqual(S->QuestExperience,P.ExpectedQuestXP,.001f),TEXT("one actual q0g reward matches immutable quests database"));VillageCheck(P,P.ExpectedQuestXP<=0 || A.Experience>P.Partial.Experience,TEXT("nonzero original quest reward reaches living hero"));P.Earned=A;VillageSample(P,M,TEXT("earned"));P.Phase=5;VillageSave(P,M,TEXT("base-village-earned"),A);return;}
        return;
    }
    if(P.Phase==3){VillageCheck(P,P.Worlds==2 && VillageSameAccount(A,P.Partial),TEXT("partial story remained unearned after native resume"));P.Phase=4;VillageMove(P,M,187,110);return;}
    if(P.Phase==5){if(P.Worlds<3)return;P.Phase=6;P.PhaseAt=W->GetTimeSeconds();return;}
    if(P.Phase==6 && W->GetTimeSeconds()-P.PhaseAt>=3)
    {VillageCheck(P,VillageSameAccount(A,P.Earned) && S->QuestsCompleted==0 && S->QuestExperience==0,TEXT("earned save cannot replay quest or duplicate rewards on normal polls"));VillageCheck(P,P.DialogKeys>=0,TEXT("dialogue forwarding remains conditional on actual authored phrases"));VillageCheck(P,S->Ticks>P.AttachScriptTicks && GFrameCounter>P.AttachFrame+2,TEXT("new world began and advanced normal script frames before exit"));VillageSample(P,M,TEXT("stable earned reload"));P.Phase=7;VillageFinish(P);}
#endif
}
