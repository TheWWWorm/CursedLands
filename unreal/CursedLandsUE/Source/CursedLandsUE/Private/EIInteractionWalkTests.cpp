#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGameplaySettings.h"
#include "EIFigureComponent.h"
#include "EIGridNav.h"
#include "EILever.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIPlayerController.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "NavigationData.h"
#include "Templates/UnrealTemplate.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIInteractionWalkReplacementTest, "CursedLands.Campaign.Interaction.WalkReplacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIInteractionWalkReplacementTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance for the isolated campaign authority"), Game)) return false;
    TGuardValue<int32> ReviveOption(GetMutableDefault<UEIGameplaySettings>()->Revive, 1);

    enum class EInteraction { Loot, Lever, Steal, Revive };
    const auto RunBackend = [&](bool bGrid)
    {
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
            .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
        auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!TestNotNull(TEXT("isolated interaction world"), World)) return;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        World->SetGameInstance(Game);
        ON_SCOPE_EXIT
        {
            World->EndPlay(EEndPlayReason::Quit);
            World->DestroyWorld(false);
            GEngine->DestroyWorldContext(World);
        };
        auto* Grid = UEIGridNav::Get(World);
        if (bGrid)
        {
            const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
            if (!TestTrue(TEXT("actual campaign mode"), World->SetGameMode(URL))) return;
            World->InitializeActorsForPlay(URL);
            auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
            auto* Map = World->SpawnActor<AEIMapActor>();
            if (!TestTrue(TEXT("campaign with actual map and Grid"), Mode && Map && Grid && Grid->Applies())) return;
            Mode->CurrentZone = TEXT("gz1g");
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
            if (!TestTrue(TEXT("actual flat grid terrain"), Terrain != nullptr)) return;
            std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
            std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
            Map->InitializeQueryFixture(std::move(Terrain), {}, {});
            Mode->Map = Map;
            if (!TestTrue(TEXT("Grid ready for real move requests"), Grid->EnsureReady())) return;
        }
        else
        {
            World->SetGameState(World->SpawnActor<AEIPlayGameState>());
            if (!TestFalse(TEXT("engine path follower fixture does not use Grid"), EINavQuery::UsesGrid(World))) return;
        }
        if (!TestNotNull(TEXT("actual loot and theft settlement state"), World->GetGameState<AEIPlayGameState>())) return;

        auto* Host = World->SpawnActor<AEIPlayerController>();
        if (!TestNotNull(TEXT("party controller for revival"), Host)) return;
        World->AddController(Host);
        double LaneY = -1000;
        const auto Run = [&](EInteraction Interaction, const TCHAR* Name, bool bFar, bool bOldWalk, bool bPreviousLever = false, bool bShutIn = false)
        {
            const FString Label = FString(bGrid ? TEXT("Grid ") : TEXT("engine PFC ")) + Name
                + (bFar ? TEXT(" far") : TEXT(" near"))
                + (bPreviousLever ? TEXT(" replacing lever approach") : bOldWalk ? TEXT(" replacing walk") : TEXT(" from idle"));
            const FVector From(1000, LaneY, 150);
            LaneY -= 350;
            const FVector At = From + FVector(bFar ? 600 : 10, 0, 0);
            const auto SpawnUnit = [&](const FVector& Centre, bool bPlayer, bool bDead)
            {
                const FTransform Transform(FRotator::ZeroRotator, Centre);
                auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
                    ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
                if (!U) return U;
                U->AutoPossessAI = EAutoPossessAI::Disabled;
                U->bPlayerUnit = bPlayer;
                U->FinishSpawning(Transform);
                U->Stats.MaxHP = 100.0f;
                U->HP = 100.0f;
                U->TurnRate = 720.0f;
                U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
                if (bDead) U->Kill();
                return U;
            };
            auto* Unit = SpawnUnit(From, true, false);
            auto* AI = World->SpawnActor<AEIUnitAI>();
            AEIUnit* Target = nullptr;
            AEILever* Lever = nullptr;
            AEILever* PreviousLever = nullptr;
            if (bPreviousLever)
            {
                FActorSpawnParameters Spawn;
                Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                PreviousLever = World->SpawnActor<AEILever>(From + FVector(600, 0, 0), FRotator::ZeroRotator, Spawn);
                if (PreviousLever) PreviousLever->Nid = 501;
            }
            if (Interaction == EInteraction::Lever)
            {
                FActorSpawnParameters Spawn;
                Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
                Lever = World->SpawnActor<AEILever>(At, FRotator::ZeroRotator, Spawn);
                if (Lever) Lever->Nid = 500;
            }
            else
            {
                Target = SpawnUnit(At, Interaction == EInteraction::Revive, Interaction != EInteraction::Steal);
            }
            ON_SCOPE_EXIT
            {
                if (IsValid(AI)) AI->Destroy();
                if (IsValid(Unit)) Unit->Destroy();
                if (IsValid(Target)) Target->Destroy();
                if (IsValid(Lever)) Lever->Destroy();
                if (IsValid(PreviousLever)) PreviousLever->Destroy();
            };
            if (!TestTrue(Label + TEXT(" has actual actor and eligible interaction target"),
                Unit && AI && (Lever ? Lever->IsUsable() : Target && (Interaction != EInteraction::Loot || Target->IsLootable()))))
                return;
            if (Interaction == EInteraction::Revive) Host->SetParty({Unit, Target});
            else Host->SetParty({Unit});
            AI->Possess(Unit);
            auto* Path = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
            if (!TestTrue(Label + TEXT(" has its normal native path follower"), Path && AI->GetPawn() == Unit)) return;

            if (bPreviousLever)
            {
                if (!TestTrue(Label + TEXT(" has a usable prior lever"), PreviousLever && PreviousLever->IsUsable())) return;
                AI->OrderUseLever(PreviousLever, false);
                if (!TestTrue(Label + TEXT(" is approaching the prior lever"), AI->UseTarget.Get() == PreviousLever
                    && AI->LootPhase == 0 && Path->GetStatus() == EPathFollowingStatus::Moving)) return;
            }
            else if (bOldWalk)
            {
                const FVector Goal = From + FVector(0, -650, 0);
                if (bGrid)
                {
                    AI->OrderMove(Goal, false);
                }
                else
                {
                    // Feed a real path to the engine follower. This exercises
                    // its regular Stop/Abort delegates without needing Recast tiles.
                    const FVector NavStart = Unit->GetNavAgentLocation();
                    FNavPathSharedPtr Walk = MakeShared<FNavigationPath>(TArray<FVector>{NavStart, NavStart + Goal - From});
                    FAIMoveRequest Request(Goal);
                    Request.SetAcceptanceRadius(20.0f);
                    Path->RequestMove(Request, Walk);
                }
                if (!TestEqual(Label + TEXT(" begins with an actual moving path"),
                    int32(Path->GetStatus()), int32(EPathFollowingStatus::Moving))) return;
            }
            const FAIRequestID Old = Path->GetCurrentRequestId();
            if (!TestEqual(Label + TEXT(" old path ID matches fixture state"), Old.IsValid(), bOldWalk)) return;

            struct FCompletion { FAIRequestID Id; EPathFollowingResult::Type Code; FString Order; };
            TArray<FCompletion> Finished;
            const FDelegateHandle Trace = Path->OnRequestFinished.AddLambda([&](FAIRequestID Id, const FPathFollowingResult& Result)
            {
                Finished.Add({Id, Result.Code, AI->OrderKind()});
            });
            ON_SCOPE_EXIT { Path->OnRequestFinished.Remove(Trace); };
            switch (Interaction)
            {
            case EInteraction::Loot: AI->OrderLoot(Target, false); break;
            case EInteraction::Lever: AI->OrderUseLever(Lever, false); break;
            case EInteraction::Steal: AI->OrderSteal(Target, false); break;
            case EInteraction::Revive: AI->OrderRevive(Target, false); break;
            }

            TestEqual(Label + TEXT(" ends only the old request during order posting"), Finished.Num(), bOldWalk ? 1 : 0);
            if (bOldWalk && !Finished.IsEmpty())
            {
                TestEqual(Label + TEXT(" completion names the previous walk ID"), Finished[0].Id.GetID(), Old.GetID());
                TestEqual(Label + TEXT(" previous walk was aborted"), int32(Finished[0].Code), int32(EPathFollowingResult::Aborted));
                TestTrue(Label + TEXT(" old completion runs before the use state is published"), Finished[0].Order != TEXT("use"));
            }
            TestEqual(Label + TEXT(" publishes the use order"), FString(AI->OrderKind()), FString(TEXT("use")));
            TestTrue(Label + TEXT(" keeps the correct interaction target"),
                Lever ? AI->UseTarget.Get() == Lever : AI->LootTarget.Get() == Target);

            if (bPreviousLever)
            {
                TestTrue(Label + TEXT(" clears the previous lever before the theft ticks"), AI->UseTarget.IsExplicitlyNull());
            }

            const FAIRequestID Approach = Path->GetCurrentRequestId();
            if (bShutIn)
            {
                // CL-684: units shut the walker in half way. The order ends and the unit says so ("no path"), as the
                // original's use orders do; it ended silently. A walk stopped on purpose says nothing.
                if (!TestTrue(FString::Printf(TEXT("%s is on its way (order %s phase %d path %d)"), *Label, AI->OrderKind(), AI->LootPhase, int32(Path->GetStatus())), AI->LootPhase == 0 && Path->GetStatus() == EPathFollowingStatus::Moving)) return;
                const int32 Before = AI->NoPathRefusals;
                Unit->SetActorLocation(From + (At - From) * 0.5, false, nullptr, ETeleportType::TeleportPhysics);
                Path->FinishGridMove(false);
                TestEqual(Label + TEXT(" shut in says no path once"), AI->NoPathRefusals, Before + 1);
                TestTrue(Label + TEXT(" shut in fails the order"), AI->OrderFailed());
                TestNotEqual(Label + TEXT(" shut in ends the order"), FString(AI->OrderKind()), FString(TEXT("use")));
                switch (Interaction)
                {
                case EInteraction::Loot: AI->OrderLoot(Target, false); break;
                case EInteraction::Lever: AI->OrderUseLever(Lever, false); break;
                case EInteraction::Steal: AI->OrderSteal(Target, false); break;
                case EInteraction::Revive: AI->OrderRevive(Target, false); break;
                }
                TestFalse(Label + TEXT(" a new order clears the failure"), AI->OrderFailed());
                AI->StopMovement();
                TestEqual(Label + TEXT(" a stopped walk says nothing"), AI->NoPathRefusals, Before + 1);
                TestFalse(Label + TEXT(" a stopped walk is no failure"), AI->OrderFailed());
                return;
            }
            if (bFar)
            {
                TestEqual(Label + TEXT(" starts phase-zero approach"), AI->LootPhase, 0);
                if (TestTrue(Label + TEXT(" starts a different native request for the new target"),
                    Approach.IsValid() && Approach.GetID() != Old.GetID() && Path->GetStatus() == EPathFollowingStatus::Moving))
                {
                    Unit->SetActorLocation(At - FVector(1, 0, 0), false, nullptr, ETeleportType::TeleportPhysics);
                    Path->FinishGridMove(true);
                    if (TestEqual(Label + TEXT(" then completes the new request once"), Finished.Num(), bOldWalk ? 2 : 1))
                    {
                        TestEqual(Label + TEXT(" approach completion names its own ID"), Finished.Last().Id.GetID(), Approach.GetID());
                        TestEqual(Label + TEXT(" approach completes successfully"), int32(Finished.Last().Code), int32(EPathFollowingResult::Success));
                    }
                }
            }
            TestFalse(Label + TEXT(" no walking request remains during use"), Path->GetCurrentRequestId().IsValid());
            if (bGrid)
            {
                FVector2D OldEnd;
                TestFalse(Label + TEXT(" no old Grid route can resume"), Grid->PathEnd(Unit, OldEnd));
            }
            if (!TestEqual(Label + TEXT(" advances to the turn-and-use phase"), AI->LootPhase, 1)
                || FString(AI->OrderKind()) != TEXT("use"))
                return;

            const int32 PreviousLeverState = PreviousLever ? PreviousLever->State() : 0;
            const FVector UseAt = Unit->GetActorLocation();
            AI->LootTick(ei::play::LogicTick);
            if (Interaction == EInteraction::Revive)
            {
                TestEqual(Label + TEXT(" enters the real held revival action"), AI->RevivePhase(), 3);
                AI->LootTick(ei::play::LogicTick);
                TestTrue(Label + TEXT(" records held revival progress"), AI->ReviveProgress() >= 0.0f);

                Target->MercNumber = 0;
                for (AEIUnit* Member : {Unit, Target})
                {
                    Member->Experience = Member->TotalExperience = 50.0f;
                    Member->ExperienceDebt = 0.0f;
                    Member->Stats.Str = Member->Stats.Dex = Member->Stats.Intel = 25.0f;
                    Member->Stats.HealthPerk = Member->Stats.ManaPerk = 0;
                    Member->Stats.MaxHP = Member->Stats.MaxMana = 30.0f;
                    Member->Mana = bOldWalk ? 0.0f : 15.0f;
                    Member->HP = Member->IsAlive() ? 30.0f : 0.0f;
                    if (bGrid)
                    {
                        Member->Body = ei::play::makeBody({ei::play::PartSpec{}, {1, 0, 1, 1.0f}, {}, {}, {}, {}}, 30.0f);
                        Member->Body.parts[1].cur = Member->HP;
                    }
                    else Member->Body.empty = true;
                }
                TestTrue(Label + TEXT(" downed mercenary is eligible for the award"), Target->SharesExperience());
                Unit->GainExperience(150.0f);
                Target->GainExperience(150.0f);
                TestEqual(Label + TEXT(" downed XP matches the living recipient"), Target->TotalExperience, Unit->TotalExperience);
                TestTrue(Label + TEXT(" award actually raises the living maxima"), Unit->Stats.MaxHP > 30.0f && Unit->Stats.MaxMana > 30.0f);
                TestEqual(Label + TEXT(" downed maximum waits for revival"), Target->Stats.MaxMana, 30.0f);

                AI->LootTick(10.0f);
                TestEqual(Label + TEXT(" completes the assisted revival once"), AI->RevivesDone, 1);
                TestTrue(Label + TEXT(" revives at the absolute stock health"), Target->IsAlive() && FMath::IsNearlyEqual(Target->HP, 1.0f, 0.0001f));
                TestEqual(Label + TEXT(" refreshed maximum health matches living XP control"), Target->Stats.MaxHP, Unit->Stats.MaxHP);
                TestEqual(Label + TEXT(" refreshed maximum mana matches living XP control"), Target->Stats.MaxMana, Unit->Stats.MaxMana);
                TestEqual(Label + TEXT(" restored stamina keeps the same fraction"), Target->Mana, Unit->Mana);
                if (bGrid)
                {
                    TestEqual(Label + TEXT(" torso maximum follows the living body"), Target->Body.parts[1].max, Unit->Body.parts[1].max);
                    TestTrue(Label + TEXT(" body and displayed revival HP agree"), FMath::IsNearlyEqual(ei::play::bodyHp(Target->Body), 1.0f, 0.0001f));
                }
            }
            else
            {
                AI->LootTick(10.0f);
                if (Interaction == EInteraction::Lever)
                    TestEqual(Label + TEXT(" settles one real lever use"), AI->LeverUses, 1);
                else if (Interaction == EInteraction::Loot)
                    TestEqual(Label + TEXT(" settles one real corpse pickup"), AI->LootsTaken, 1);
                else
                    TestEqual(Label + TEXT(" settles one real theft attempt"), AI->StealsDone, 1);
            }
            if (PreviousLever)
            {
                TestEqual(Label + TEXT(" never dispatches the previous lever use"), AI->LeverUses, 0);
                TestEqual(Label + TEXT(" keeps the previous lever state"), PreviousLever->State(), PreviousLeverState);
            }
            TestTrue(Label + TEXT(" position stays fixed through the use"), Unit->GetActorLocation().Equals(UseAt));
            TestFalse(Label + TEXT(" no older path reappears after use"), Path->GetCurrentRequestId().IsValid());
        };

        for (const bool bOldWalk : {false, true})
        {
            if (bGrid)
            {
                Run(EInteraction::Loot, TEXT("loot"), true, bOldWalk);
                Run(EInteraction::Lever, TEXT("lever"), true, bOldWalk);
            }
            Run(EInteraction::Loot, TEXT("loot"), false, bOldWalk);
            Run(EInteraction::Lever, TEXT("lever"), false, bOldWalk);
            Run(EInteraction::Steal, TEXT("theft"), false, bOldWalk);
            Run(EInteraction::Revive, TEXT("revival"), false, bOldWalk);
        }
        if (bGrid) Run(EInteraction::Steal, TEXT("theft"), false, true, true);
        if (bGrid)
        {
            LaneY = -1000;  // the lanes are free again; the next ones would leave the 64 m map
            Run(EInteraction::Loot, TEXT("shut-in loot"), true, false, false, true);
            Run(EInteraction::Lever, TEXT("shut-in lever"), true, false, false, true);
            Run(EInteraction::Steal, TEXT("shut-in theft"), true, false, false, true);
            Run(EInteraction::Revive, TEXT("shut-in revival"), true, false, false, true);
        }

        enum class ELootPathEnd { Success, Partial, Failed };
        double LootLaneY = -1200.0;
        auto* State = World->GetGameState<AEIPlayGameState>();
        const float BoundaryCm = ei::play::lootReach(0.4f, 0.5f) * 100.0f;
        TestTrue(TEXT("retained exact figure radii give a 61.5 cm corpse interaction"),
            FMath::IsNearlyEqual(BoundaryCm, 61.5f, 0.0001f));
        const auto RunLootRange = [&](const TCHAR* Name, double Distance, ELootPathEnd End, bool bExpectedPickup)
        {
            const FString Label = FString(bGrid ? TEXT("Grid corpse ") : TEXT("Recast PFC corpse ")) + Name;
            const FVector From(3000, LootLaneY, 150);
            LootLaneY -= 400.0;
            const FVector CorpseAt = From + FVector(600, 0, 0);
            const FVector StopAt = CorpseAt - FVector(Distance, 0, 0);
            const auto SpawnBody = [&](const FVector& At, bool bPlayer, float FigureRadius)
            {
                const FTransform Transform(FRotator::ZeroRotator, At);
                auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
                    ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
                if (!U) return U;
                U->AutoPossessAI = EAutoPossessAI::Disabled;
                U->bPlayerUnit = bPlayer;
                U->bAggressive = false;
                U->FinishSpawning(Transform);
                U->Stats.MaxHP = U->HP = 100.0f;
                U->Body.empty = true;
                U->TurnRate = 720.0f;
                U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
                if (!bPlayer) U->Kill();
                if (U->Figure) U->Figure->FigureRadius = FigureRadius;
                return U;
            };
            auto* Unit = SpawnBody(From, true, 0.4f);
            auto* Corpse = SpawnBody(CorpseAt, false, 0.5f);
            auto* AI = World->SpawnActor<AEIUnitAI>();
            ON_SCOPE_EXIT
            {
                if (IsValid(AI)) AI->Destroy();
                if (IsValid(Unit)) Unit->Destroy();
                if (IsValid(Corpse)) Corpse->Destroy();
            };
            if (!TestTrue(Label + TEXT(" uses real units with an actual corpse and figure radii"),
                Unit && Corpse && AI && Corpse->IsLootable() && Unit->Figure && Corpse->Figure
                && Unit->Figure->FigureRadius == 0.4f && Corpse->Figure->FigureRadius == 0.5f))
                return;
            if (!TestTrue(Label + TEXT(" navigation radii include the old 20 cm player padding"),
                FMath::IsNearlyEqual(Unit->BodyRadius(), 60.0f, 0.001f)
                && FMath::IsNearlyEqual(Corpse->BodyRadius(), 50.0f, 0.001f)))
                return;
            Corpse->Loot = {TEXT("potion 2 [2]"), TEXT("money [7]")};
            AI->Possess(Unit);
            auto* Path = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
            if (!TestNotNull(Label + TEXT(" native path follower"), Path)) return;
            if (bGrid)
            {
                AI->OrderLoot(Corpse, false);
            }
            else
            {
                // Supply a deterministic endpoint to the normal engine follower.
                // Tile generation is outside this arrival/settlement fixture.
                const FVector NavStart = Unit->GetNavAgentLocation();
                const FVector NavStop = NavStart + StopAt - From;
                const FVector NavGoal = End == ELootPathEnd::Partial ? NavStart + CorpseAt - From : NavStop;
                auto Walk = MakeShared<FNavigationPath>(TArray<FVector>{NavStart, NavStop}, nullptr);
                Walk->MarkReady();
                Walk->SetIsPartial(End == ELootPathEnd::Partial);
                Walk->EnableRecalculationOnInvalidation(false);
                FAIMoveRequest Request(NavGoal);
                Request.SetAcceptanceRadius(10.0f);
                Request.SetAllowPartialPath(End == ELootPathEnd::Partial);
                Request.SetReachTestIncludesAgentRadius(false);
                Request.SetReachTestIncludesGoalRadius(false);
                AI->RequestMove(Request, Walk);
                AI->State = AEIUnitAI::EState::Looting;
                AI->LootTarget = Corpse;
                AI->LootPhase = 0;
            }
            const FAIRequestID Request = Path->GetCurrentRequestId();
            if (!TestTrue(Label + TEXT(" starts at 6 m with a genuine phase-zero approach request"),
                AI->LootPhase == 0 && AI->LootTarget.Get() == Corpse && Request.IsValid()
                && Path->GetStatus() == EPathFollowingStatus::Moving))
                return;
            if (End == ELootPathEnd::Partial)
            {
                if (!TestTrue(Label + TEXT(" carries the actual partial-path flag"), Path->GetPath()->IsPartial())) return;
            }
            TArray<FPathFollowingResult> Results;
            const FDelegateHandle Handle = Path->OnRequestFinished.AddLambda(
                [&](FAIRequestID Id, const FPathFollowingResult& Result)
                {
                    TestEqual(Label + TEXT(" completion belongs to the loot approach"), Id.GetID(), Request.GetID());
                    Results.Add(Result);
                });
            ON_SCOPE_EXIT { Path->OnRequestFinished.Remove(Handle); };
            Unit->SetActorLocation(StopAt, false, nullptr, ETeleportType::TeleportPhysics);
            if (bGrid)
                Path->FinishGridMove(End != ELootPathEnd::Failed);
            else
            {
                if (End == ELootPathEnd::Failed) Path->GetPath()->Invalidate();
                Path->TickComponent(0.0f, LEVELTICK_All, &Path->PrimaryComponentTick);
            }
            if (!TestEqual(Label + TEXT(" receives exactly one native completion"), Results.Num(), 1)) return;
            TestEqual(Label + TEXT(" completion reports expected success or failure"),
                Results[0].IsSuccess(), End != ELootPathEnd::Failed);
            if (End == ELootPathEnd::Partial)
                TestFalse(Label + TEXT(" partial success did not reach the requested corpse goal"), Path->DidMoveReachGoal());
            if (End == ELootPathEnd::Failed && !bGrid)
                TestTrue(Label + TEXT(" engine failure is an invalidated path"),
                    Results[0].HasFlag(FPathFollowingResultFlags::InvalidPath));
            const double ActualDistance = FVector::Dist2D(Unit->GetActorLocation(), Corpse->GetActorLocation());
            TestTrue(Label + TEXT(" completion occurs at the exact fixture distance"), FMath::IsNearlyEqual(ActualDistance, Distance, 0.000001));
            const int32 BeforeItems = State->Bag.FindRef(TEXT("potion 2"));
            const auto BeforeMoney = State->Money;
            TestEqual(Label + TEXT(" only admitted arrival starts turn and use"),
                FString(AI->OrderKind()), bExpectedPickup ? FString(TEXT("use")) : FString());
            if (FString(AI->OrderKind()) == TEXT("use") && AI->LootPhase > 0)
            {
                AI->LootTick(ei::play::LogicTick);
                AI->LootTick(10.0f);
            }
            const int32 Items = State->Bag.FindRef(TEXT("potion 2")) - BeforeItems;
            const auto Money = State->Money - BeforeMoney;
            TestEqual(Label + TEXT(" only admitted arrival transfers the corpse stack"), Items, bExpectedPickup ? 2 : 0);
            TestEqual(Label + TEXT(" only admitted arrival transfers corpse money"), int32(Money), bExpectedPickup ? 7 : 0);
            TestEqual(Label + TEXT(" only admitted arrival consumes the corpse"), AI->LootsTaken, bExpectedPickup ? 1 : 0);
            if (!bExpectedPickup && IsValid(Corpse))
                TestEqual(Label + TEXT(" refused corpse retains both loot records"), Corpse->Loot.Num(), 2);
            AddInfo(Label + FString::Printf(TEXT(" distance %.6f cm result %d partial %d items %d money %d"),
                ActualDistance, int32(Results[0].Code), End == ELootPathEnd::Partial ? 1 : 0, Items, int32(Money)));
        };
        RunLootRange(TEXT("strictly inside"), 50.0, ELootPathEnd::Success, true);
        RunLootRange(TEXT("exact boundary"), BoundaryCm, ELootPathEnd::Success, false);
        RunLootRange(TEXT("90 cm with path end"), 90.0, bGrid ? ELootPathEnd::Success : ELootPathEnd::Partial, false);
        RunLootRange(TEXT("90 cm with failed path"), 90.0, ELootPathEnd::Failed, false);
        RunLootRange(TEXT("inside with failed path"), 50.0, ELootPathEnd::Failed, false);
    };
    RunBackend(true);
    RunBackend(false);
    return !HasAnyErrors();
}
#endif
