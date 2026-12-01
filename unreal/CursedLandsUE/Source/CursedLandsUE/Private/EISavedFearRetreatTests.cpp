#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EITestRolls.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"
#include "UObject/UnrealType.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignFearRetreatSaveTest, "CursedLands.Campaign.AI.SavedFearRetreat",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignFearRetreatSaveTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated campaign save world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    auto* Script = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("actual mode, Grid, map, script and hostility systems"),
        Mode && Map && Grid && Grid->Applies() && Hostility && Script))
        return false;
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain for deterministic path endpoints"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    if (!TestTrue(TEXT("campaign Grid built"), Grid->EnsureReady())) return false;

    const FEIUnitStats Hero = Data->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock unit appearance"), Hero.bFound && !Hero.Figure.IsEmpty())) return false;
    const auto Spec = [&](const TCHAR* Name, FVector Position, int32 Side)
    {
        FEIUnitSpawn S;
        S.Name = Name;
        S.Prototype = TEXT("Human Hero");
        S.Template = Hero.Figure;
        S.Complexion = Hero.Complexion;
        S.Location = Position;
        S.Side = Side;
        return S;
    };
    auto FearSpec = Spec(TEXT("frightened NPC"), FVector(2600, -2500, 0), 1);
    FearSpec.Nid = 7021;
    FearSpec.LogicModel = 1;
    FearSpec.Aggression = 2;
    FearSpec.Yaw = 180.0f;
    auto CalmSpec = Spec(TEXT("calm NPC"), FVector(2600, -4300, 0), 2);
    CalmSpec.Nid = 7022;
    Map->UnitSpawns = {FearSpec, CalmSpec};

    AEIUnit* Fleeing = nullptr;
    AEIUnit* Calm = nullptr;
    AEIUnit* Threat = nullptr;
    AEIUnitAI* FleeAI = nullptr;
    AEIUnitAI* CalmAI = nullptr;
    const auto Recreate = [&]
    {
        for (AEIUnit* U : {Fleeing, Calm, Threat})
        {
            if (!U) continue;
            // Real loads get a new identity lookup with the new world.
            // These repeated restores replace actors within one test world.
            Script->ForgetRemovedUnit(U);
            Mode->RemoveUnit(U);
        }
        Fleeing = Mode->SpawnUnit(FearSpec, false);
        Calm = Mode->SpawnUnit(CalmSpec, false);
        Threat = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2250, -2500, 0), 0), true);
        if (!Fleeing || !Calm || !Threat) return false;
        Fleeing->SpawnIndex = 0;
        Calm->SpawnIndex = 1;
        Mode->Units.AddUnique(Fleeing);
        Mode->Units.AddUnique(Calm);
        Threat->bAggressive = false;
        Mode->Party.Add(Threat);
        FleeAI = Cast<AEIUnitAI>(Fleeing->GetController());
        CalmAI = Cast<AEIUnitAI>(Calm->GetController());
        Fleeing->HoldActionAtMost(0.0f);
        Calm->HoldActionAtMost(0.0f);
        return FleeAI && CalmAI;
    };
    if (!TestTrue(TEXT("actual fearful and calm NPCs plus a party threat"), Recreate())) return false;
    Hostility->RestoreMask(Fleeing, {0});
    FleeAI->NoticeThreat(Threat);
    FleeAI->Fear.r = 13.0f;
    if (!TestTrue(TEXT("production FearLogic posts an actual retreat against the noticed threat"),
        FleeAI->NextEnemy() == Threat && FleeAI->FearLogic() && FleeAI->IsFleeing()
        && FleeAI->GetMoveStatus() == EPathFollowingStatus::Moving && Fleeing->bRunning))
        return false;
    FVector2D RetreatEnd;
    if (!TestTrue(TEXT("active retreat has a concrete native path endpoint"), Grid->PathEnd(Fleeing, RetreatEnd)
        && RetreatEnd.X > FearSpec.Location.X / 100.0))
        return false;
    const float SavedRadius = FleeAI->Fear.r, SavedSpread = FleeAI->Fear.j;

    const FVector CalmGoal(3300, -4300, 150);
    CalmAI->RollLookForWalk(CalmGoal);
    CalmAI->State = AEIUnitAI::EState::Walking;
    if (!TestEqual(TEXT("ordinary calm walk uses the actual Grid request"),
        int32(CalmAI->MoveToLocation(CalmGoal, 5.0f, false, true, true, true, nullptr, true)),
        int32(EPathFollowingRequestResult::RequestSuccessful)))
        return false;
    FVector2D CalmEnd;
    if (!TestTrue(TEXT("calm control has a distinct route endpoint"), Grid->PathEnd(Calm, CalmEnd))) return false;

    auto* Save = Mode->MakeSaveGame(false);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("ordinary full save is serialized"),
        Save && Save->Units.Num() == 2 && Save->Party.Num() == 1 && UGameplayStatics::SaveGameToMemory(Save, Bytes)))
        return false;
    auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("actual tagged archive restores with the active campaign rules"),
        Loaded && EIRulesProfiles::Compatible(*Loaded) && Loaded->Units.Num() == 2 && Loaded->Units[1].bCalmWalk))
        return false;

    // Keep Zak's saved identity and notice locator. A script-hidden Zak is
    // rebound normally but cannot drive Fear after the reload.
    auto* NoThreat = DuplicateObject<UEISaveGame>(Loaded, GetTransientPackage());
    NoThreat->Party[0].bScriptHidden = true;
    const auto Step = [](AEIUnitAI* AI) { static_cast<AActor*>(AI)->Tick(ei::play::LogicTick); };
    for (int32 Case = 0; Case < 3; ++Case)
    {
        const bool bKeepThreat = Case == 0;
        const bool bRouteCompletes = Case != 2;
        const FString Label = bKeepThreat ? TEXT("same-zone reload with noticed threat")
            : bRouteCompletes ? TEXT("same-zone reload without a visible threat") : TEXT("same-zone reload with blocked path");
        if (!TestTrue(Label + TEXT(" spawns fresh actors"), Recreate())) return false;
        Mode->RestoreSnapshot(bKeepThreat ? *Loaded : *NoThreat, {});
        if (!TestFalse(Label + TEXT(" accepts saved identities"), Mode->bScriptIdentityRestoreFailed)) return false;
        TestTrue(Label + TEXT(" restores Zak and his notice locator"),
            Threat->IsAlive() && Threat->bScriptHidden == !bKeepThreat && FleeAI->HasNoticed(Threat));
        TestEqual(Label + TEXT(" only a visible hostile actor can drive Fear"),
            FleeAI->NextEnemy(), bKeepThreat ? Threat : nullptr);
        TestTrue(Label + TEXT(" restores the Fear motive and running gait before the first decision"),
            FleeAI->IsFleeing() && Fleeing->bRunning);
        TestEqual(Label + TEXT(" restores fear radius"), FleeAI->Fear.r, SavedRadius);
        TestEqual(Label + TEXT(" restores fear spread"), FleeAI->Fear.j, SavedSpread);
        Fleeing->HoldActionAtLeast(0.2f);
        Step(FleeAI);
        TestTrue(Label + TEXT(" active clip lock delays the restored route"),
            Fleeing->InAction() && FleeAI->IsFleeing() && FleeAI->GetMoveStatus() == EPathFollowingStatus::Idle);
        Fleeing->HoldActionAtMost(0.0f);
        Step(FleeAI);
        FVector2D Actual;
        TestTrue(Label + TEXT(" first restored request uses the original endpoint"),
            FleeAI->IsFleeing() && FleeAI->GetMoveStatus() == EPathFollowingStatus::Moving
            && Grid->PathEnd(Fleeing, Actual) && Actual.Equals(RetreatEnd, 0.001));
        const FAIRequestID Request = FleeAI->GetCurrentMoveRequestID();
        for (int32 Tick = 0; Tick < 3; ++Tick) Step(FleeAI);
        TestTrue(Label + TEXT(" does not reroll or replace the restored request"),
            Request.IsValid() && FleeAI->GetCurrentMoveRequestID() == Request && FleeAI->FearWalks == 0);
        if (!bKeepThreat)
        {
            auto* Path = Cast<UEIPathFollowingComponent>(FleeAI->GetPathFollowingComponent());
            if (TestTrue(Label + TEXT(" has the restored Grid request to finish"),
                Path && Request.IsValid() && Path->GetCurrentRequestId() == Request))
                Path->FinishGridMove(bRouteCompletes);
            Step(FleeAI);
            TestTrue(Label + TEXT(" releases the ended request and returns to ordinary decisions"),
                !FleeAI->NextEnemy() && !FleeAI->IsFleeing() && FleeAI->GetCurrentMoveRequestID() != Request);
        }

        Step(CalmAI);
        FVector2D ActualCalm;
        TestTrue(Label + TEXT(" ordinary calm replay remains a calm route"),
            !CalmAI->IsFleeing() && CalmAI->GetMoveStatus() == EPathFollowingStatus::Moving
            && Grid->PathEnd(Calm, ActualCalm) && ActualCalm.Equals(CalmEnd, 0.001));
    }

    if (!TestTrue(TEXT("fresh actors for hit timing during active Fear"), Recreate())) return false;
    Hostility->RestoreMask(Fleeing, {0});
    FleeAI->NoticeThreat(Threat);
    if (!TestTrue(TEXT("original hostile starts a real fear retreat before a later hit"),
        FleeAI->FearLogic() && FleeAI->IsFleeing() && FleeAI->GetCurrentMoveRequestID().IsValid()))
        return false;
    auto* SecondEnemy = Mode->SpawnUnit(Spec(TEXT("new hostile hitter"), FVector(3500, -2500, 0), 0), false);
    auto* Ally = Mode->SpawnUnit(Spec(TEXT("friendly hitter"), FVector(2600, -1600, 0), 1), false);
    if (!TestTrue(TEXT("different hostile and friendly hit sources"),
        SecondEnemy && Ally && FleeAI->IsHostile(SecondEnemy) && !FleeAI->IsHostile(Ally)
        && Fleeing->RelationToSide(Ally->Side) == 0))
        return false;

    TGuardValue<int32> RestoreHitTick(Hostility->LogicTicks, Hostility->LogicTicks);
    const auto ExpectPoint = [this, FleeAI](const TCHAR* Label, const FVector& At)
    {
        TestTrue(Label, FleeAI->Susp.has && FMath::IsNearlyEqual(FleeAI->Susp.pos.x, float(At.X / 100.0))
            && FMath::IsNearlyEqual(FleeAI->Susp.pos.y, float(-At.Y / 100.0)));
    };
    const FVector OldPoint(2500, -2700, 0);
    FleeAI->Suspect(OldPoint, 250.0f, -1.0f);
    FleeAI->OnAttacked(SecondEnemy);
    ExpectPoint(TEXT("hostile hit after the decision keeps the old point until the next Fear evaluation"), OldPoint);
    ++Hostility->LogicTicks;
    Step(FleeAI);
    ExpectPoint(TEXT("next Fear decision reads the later hostile hit position"), SecondEnemy->GetActorLocation());
    TestTrue(TEXT("hostile hit suspicion starts at 1000 with decay 2 at the decision tick"),
        FleeAI->Susp.l0 == ei::play::HitSuspicion && FleeAI->Susp.delta == -2.0f
        && FleeAI->Susp.t0 == Hostility->LogicTicks && FleeAI->IsFleeing());

    Fleeing->HoldActionAtLeast(0.2f);
    FleeAI->OnAttacked(Ally);
    for (int32 Locked = 0; Locked < 3; ++Locked)
    {
        ++Hostility->LogicTicks;
        Step(FleeAI);
    }
    ExpectPoint(TEXT("friendly hit stays pending while the fear decision is action-locked"), SecondEnemy->GetActorLocation());
    Fleeing->HoldActionAtMost(0.0f);
    ++Hostility->LogicTicks;
    Step(FleeAI);
    ExpectPoint(TEXT("first unlocked Fear decision reads the friendly hit position"), Ally->GetActorLocation());
    TestTrue(TEXT("friendly hit updates suspicion without acquiring the ally or starting retaliation"),
        FleeAI->Susp.l0 == ei::play::HitSuspicion && FleeAI->Susp.delta == -2.0f
        && FleeAI->Susp.t0 == Hostility->LogicTicks && !FleeAI->HasNoticed(Ally) && FleeAI->IsFleeing());
    const int32 PerceptionTick = Hostility->LogicTicks;
    ++Hostility->LogicTicks;
    Step(FleeAI);
    TestTrue(TEXT("a consumed hit does not refresh suspicion every decision"),
        FleeAI->Susp.t0 == PerceptionTick
        && ei::play::suspicionLevel(FleeAI->Susp, Hostility->LogicTicks) == ei::play::HitSuspicion - 2.0f);

    if (!TestTrue(TEXT("ordinary hit control has no Fear and its attacker is not a friend"),
        CalmAI->FearFlag() < 0 && Calm->RelationToSide(SecondEnemy->Side) != 0))
        return false;
    CalmAI->OnAttacked(SecondEnemy);
    TestTrue(TEXT("non-Fear NPC still records ordinary hit suspicion immediately"),
        CalmAI->Susp.has && CalmAI->Susp.l0 == ei::play::HitSuspicion && CalmAI->Susp.t0 == Hostility->LogicTicks);

    auto* Legacy = DuplicateObject<UEISaveGame>(NoThreat, GetTransientPackage());
    if (const auto* Field = FindFProperty<FBoolProperty>(FEISavedUnit::StaticStruct(), TEXT("bFearWalk")))
        Field->SetPropertyValue_InContainer(&Legacy->Units[0], false);
    if (!TestTrue(TEXT("legacy-default control spawns the original actors"), Recreate())) return false;
    Mode->RestoreSnapshot(*Legacy, {});
    if (!TestFalse(TEXT("legacy control accepts saved identities"), Mode->bScriptIdentityRestoreFailed)) return false;
    TestTrue(TEXT("legacy default does not invent a retreat"),
        !FleeAI->IsFleeing() && FleeAI->GetMoveStatus() == EPathFollowingStatus::Idle);

    if (!TestTrue(TEXT("arrival control spawns the original actors"), Recreate())) return false;
    {
        TGuardValue<bool> Arrival(Mode->bArrival, true);
        Mode->RestoreSnapshot(*NoThreat, {});
        if (!TestFalse(TEXT("arrival control accepts saved identities"), Mode->bScriptIdentityRestoreFailed)) return false;
        TestTrue(TEXT("arrival does not replay an old zone's retreat even for the same zone name"),
            !FleeAI->IsFleeing() && FleeAI->GetMoveStatus() == EPathFollowingStatus::Idle);
    }
    const auto NearSpec = Spec(TEXT("near elevated party unit"), FVector(3850, -4850, 800), 0);
    const auto FarSpec = Spec(TEXT("far ground party unit"), FVector(2950, -4850, 0), 0);
    auto* First = Mode->SpawnUnit(FarSpec, true);
    auto* Second = Mode->SpawnUnit(NearSpec, true);
    ON_SCOPE_EXIT
    {
        Mode->RemoveUnit(First);
        Mode->RemoveUnit(Second);
    };
    if (!TestTrue(TEXT("two player-controlled units are registered in a fixed order"),
        First && Second && First->HostilityId >= 0 && First->HostilityId < Second->HostilityId)) return false;
    const FVector FarPose = First->GetActorLocation();
    const FVector NearPose = Second->GetActorLocation();
    const auto PlaceCandidate = [Grid](AEIUnit* Candidate, const FVector& At)
    {
        Candidate->SetActorLocation(At, false, nullptr, ETeleportType::TeleportPhysics);
        Candidate->SetLogicSpot(At);
        Candidate->NoteLogicDrawn(At);
        Grid->SyncPlacedUnit(Candidate);
    };
    // The same two identities exchange positions. Whichever actor an iterator
    // visits first, that actor is the farther one in one of the visible cases.
    for (int32 Case = 0; Case < 3; ++Case)
    {
        const bool bFarFirst = Case != 1;
        const bool bHideNear = Case == 2;
        const FString Label = bHideNear ? TEXT("unseen nearer party candidate")
            : bFarFirst ? TEXT("earlier party candidate is farther") : TEXT("earlier party candidate is nearer");
        AEIUnit* Far = bFarFirst ? First : Second;
        AEIUnit* Near = bFarFirst ? Second : First;
        PlaceCandidate(Far, FarPose);
        PlaceCandidate(Near, NearPose);
        auto ObserverSpec = Spec(TEXT("Fear(1) observer"), FVector(3600, -4850, 0), 1);
        ObserverSpec.LogicModel = 3;
        ObserverSpec.Aggression = 3;
        auto* Observer = Mode->SpawnUnit(ObserverSpec, false);
        ON_SCOPE_EXIT { Mode->RemoveUnit(Observer); };
        if (!TestNotNull(Label + TEXT(" spawns a real observer"), Observer)) return false;
        auto* ObserverAI = Cast<AEIUnitAI>(Observer->GetController());
        Observer->Stats.LifeSense = 20.0f;
        Near->Stats.LifeDetect = Far->Stats.LifeDetect = 1.0f;
        const FVector Origin = EILogicAt(Observer);
        if (!TestTrue(Label + TEXT(" uses strict Fear(1) perception and a planar/3D ordering disagreement"),
            ObserverAI && ObserverAI->FearFlag() == 1 && !ObserverAI->NextEnemy()
            && ObserverAI->Sees(Near) && ObserverAI->Sees(Far)
            && FVector::DistSquared2D(Origin, EILogicAt(Near)) < FVector::DistSquared2D(Origin, EILogicAt(Far))
            && FVector::DistSquared(Origin, EILogicAt(Near)) > FVector::DistSquared(Origin, EILogicAt(Far))))
            return false;
        if (bHideNear)
        {
            Near->SetScriptHidden(true);
            if (!TestFalse(Label + TEXT(" is no longer sensed"), ObserverAI->Sees(Near))) return false;
        }
        // GitHub #253: Fear(1) reads the noticed party units (5d2960), which perception lists every tick before the
        // AI thinks; a hidden unit is not listed.
        ObserverAI->NoticeCandidatesDue = -1.0;
        ObserverAI->NoticedTick();
        const FVector Chosen = EILogicAt(bHideNear ? Far : Near);
        TestTrue(Label + TEXT(" selected nearest eligible party point"),
            ObserverAI->FearLogic() && ObserverAI->Susp.has
            && FMath::IsNearlyEqual(ObserverAI->Susp.pos.x, float(Chosen.X / 100.0))
            && FMath::IsNearlyEqual(ObserverAI->Susp.pos.y, float(-Chosen.Y / 100.0)));
        FVector2D End;
        TestTrue(Label + TEXT(" flees along a real route away from the selected point"),
            ObserverAI->IsFleeing() && Grid->PathEnd(Observer, End)
            && (End.X - Origin.X / 100.0) * (Chosen.X - Origin.X) < 0.0);
        Near->SetScriptHidden(false);
    }

    // Keep the class-3 archer inside the walkable border. Centered flee
    // rolls put the priority probe 2 m beyond the west map edge.
    auto ArcherSpec = Spec(TEXT("walking archer"), FVector(300, -2500, 0), 1);
    ArcherSpec.LogicModel = 1;
    ArcherSpec.Aggression = 0;
    ArcherSpec.Yaw = -90.0f;
    auto* Archer = Mode->SpawnUnit(ArcherSpec, false);
    auto* CloseThreat = Mode->SpawnUnit(Spec(TEXT("nearby enemy"), FVector(600, -2500, 0), 0), false);
    if (!TestTrue(TEXT("walking archer and nearby threat are available"), Archer && CloseThreat)) return false;
    auto* ArcherAI = Cast<AEIUnitAI>(Archer->GetController());
    Archer->Stats.bRanged = true;
    Archer->Stats.bHasSpells = false;
    Archer->HoldActionAtMost(0.0f);
    Hostility->RestoreMask(Archer, {0});
    if (!TestTrue(TEXT("archer has both Aggression and kiting Fear"), ArcherAI && ArcherAI->CanFight()
        && ArcherAI->EngagesOnNotice() && ArcherAI->IsKiter() && ArcherAI->FearFlag() >= 0))
        return false;
    ArcherAI->NoticeThreat(CloseThreat);
    if (!TestEqual(TEXT("both decisions see the same nearby hostile"), ArcherAI->NextEnemy(), CloseThreat)) return false;

    const FVector EdgeCandidate(-200, -2500, 0);
    EINavQuery::FPath RetreatProbe;
    if (!TestTrue(TEXT("map edge refuses the authored retreat candidate"),
        !Grid->SpotPath(Archer, EdgeCandidate, RetreatProbe)
        || FVector::DistSquared2D(RetreatProbe.End, EdgeCandidate) >= FMath::Square(100.0)))
        return false;

    if (!TestFalse(TEXT("no external gameplay roll fixture is active"), EITestRolls::On())) return false;
    const auto Rolls = MakeShared<FJsonObject>();
    const auto Defaults = MakeShared<FJsonObject>();
    Defaults->SetArrayField(TEXT("flee"), {MakeShared<FJsonValueNumber>(0.5)});
    Rolls->SetObjectField(TEXT("default"), Defaults);
    EITestRolls::Configure(Rolls);
    ON_SCOPE_EXIT { EITestRolls::Configure(nullptr); };

    const int32 QueriesBeforeIdle = Grid->Queries;
    TestFalse(TEXT("stationary archer yields to Aggression if its retreat spot is unreachable"), ArcherAI->FearLogic());
    TestEqual(TEXT("stationary archer makes a retreat spot query"), Grid->Queries, QueriesBeforeIdle + 1);

    const FVector PatrolGoal(800, -3500, 150);
    ArcherAI->RollLookForWalk(PatrolGoal);
    ArcherAI->State = AEIUnitAI::EState::Walking;
    if (!TestTrue(TEXT("archer has a real calm movement request within the walkable border"),
        ArcherAI->MoveToLocation(PatrolGoal, 5.0f, false, true, true, true, nullptr, true)
            == EPathFollowingRequestResult::RequestSuccessful
        && ArcherAI->GetMoveStatus() == EPathFollowingStatus::Moving && !ArcherAI->bFleeWalk))
        return false;

    const int32 QueriesBeforeWalk = Grid->Queries;
    TestTrue(TEXT("ordinary walking archer takes kiting priority even though the retreat spot is unreachable"),
        ArcherAI->FearLogic() && ArcherAI->IsFleeing() && ArcherAI->FearKites == 1);
    TestEqual(TEXT("ordinary walk grants kiting priority without a preliminary spot query"), Grid->Queries, QueriesBeforeWalk);
    return !HasAnyErrors();
}
#endif
