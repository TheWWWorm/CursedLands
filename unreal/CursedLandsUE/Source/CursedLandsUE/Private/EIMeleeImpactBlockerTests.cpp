#if WITH_DEV_AUTOMATION_TESTS
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMeleeImpactBlockerTest, "CursedLands.Campaign.Combat.MeleeImpactBlockers",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMeleeImpactBlockerTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with original figure data"), Game)) return false;
    auto* Data = Game->GetSubsystem<UEIGameDataSubsystem>();
    const FEIUnitStats Human = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("human figure prototype"), Human.bFound && !Human.Figure.IsEmpty())) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated melee world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };

    enum class ECase { MovingOff, MovingOn, Stationary, IncomingBearing, LongMelee, Unaligned, Ranged, StationaryLong };
    double Lane = 0.0;
    const auto Check = [&](ECase Case, const TCHAR* Label, bool bExpected)
    {
        const FVector Origin(0.0, Lane, 200.0);
        Lane += 2000.0;
        const auto Spawn = [&](const FVector& At, double Yaw)
        {
            const FTransform Transform(FRotator(0.0, Yaw, 0.0), At);
            auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (U)
            {
                U->AutoPossessAI = EAutoPossessAI::Disabled;
                U->FinishSpawning(Transform);
            }
            return U;
        };
        auto* Attacker = Spawn(Origin, Case == ECase::Unaligned ? 5.0 : 0.0);
        auto* Target = Spawn(Origin + FVector(120.0, 0.0, 0.0), 180.0);
        auto* Blocker = Spawn(Origin + FVector(60.0, 0.0, 0.0), 0.0);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!TestTrue(TEXT("real attacker, victim and intervening unit"), Attacker && Target && Blocker && AI)) return;

        Attacker->bPlayerUnit = true;
        Attacker->Side = 0;
        Target->Side = 1;
        Target->SetFogged(false);
        Attacker->ApplyStats(Human);
        FEIUnitSpawn Look;
        Look.Prototype = TEXT("Human Hero");
        Look.Template = Human.Figure;
        Look.Complexion = Human.Complexion;
        if (!TestTrue(TEXT("authored attack figure"), Attacker->SetupGear(Look))) return;
        Attacker->Stats.Range = Case == ECase::LongMelee ? 300.0f : 100.0f;
        Attacker->Stats.Reach = 300.0f;
        Attacker->Stats.HeldWeaponType = Case == ECase::Ranged ? 5 : 0;
        Attacker->Stats.bRanged = Case == ECase::Ranged;
        // Every valid ADB hit frame becomes one logic tick. The clip and hit record still come from the game data.
        Attacker->Stats.AnimSpeed = 1000.0f;

        AI->Possess(Attacker);
        if (Case == ECase::IncomingBearing)
        {
            const float Reach = AI->Reach(Target);
            const double EndX = Reach - 5.0;
            const double EndY = EndX * .008;
            Target->SetActorLocation(Origin + FVector(Reach + 20.0, 0.0, 0.0));
            Target->GetCharacterMovement()->Velocity = FVector(-25.0, EndY, 0.0) / ei::play::LogicTick;
            // Outside the current line and inside the slightly rotated line to the predicted endpoint.
            Blocker->SetActorLocation(Origin + FVector(EndX * .5, 30.2, 0.0));
        }
        else if (Case == ECase::MovingOn || Case == ECase::LongMelee || Case == ECase::Ranged)
        {
            Blocker->SetActorLocation(Origin + FVector(60.0, 55.0, 0.0));
            Blocker->GetCharacterMovement()->Velocity = FVector(0.0, -55.0, 0.0) / ei::play::LogicTick;
        }
        else if (Case == ECase::MovingOff || Case == ECase::Unaligned)
        {
            Blocker->GetCharacterMovement()->Velocity = FVector(0.0, 55.0, 0.0) / ei::play::LogicTick;
        }
        AI->Fight(Target);
        const int32 Ticks = Case == ECase::StationaryLong ? 60 : 1;
        for (int32 I = 0; I < Ticks && !AI->bBlowCommitted; ++I)
        {
            AI->bLogicFrame = true;
            AI->FightTick(ei::play::LogicTick);
        }
        if (Case == ECase::StationaryLong)
            TestTrue(FString::Printf(TEXT("the line stays shut for more than two seconds (%.2f)"), AI->LineBlockedFor), AI->LineBlockedFor > 2.0f);
        TestEqual(Label, AI->bBlowCommitted, bExpected);
        if (AI->bBlowCommitted)
        {
            TestTrue(TEXT("authored hit frame scheduled a strike on the next logic tick"),
                Data->AdbHitFrame(Attacker->Figure->Template(), Attacker->Figure->CurrentClip()) >= 0
                && FMath::IsNearlyEqual(AI->ImpactIn, ei::play::LogicTick));
        }
    };

    Check(ECase::MovingOff, TEXT("aligned melee commits while the blocker moves away"), true);
    Check(ECase::MovingOn, TEXT("aligned melee waits for the blocker entering at impact"), false);
    Check(ECase::Stationary, TEXT("stationary blocker still prevents the strike"), false);
    // ACC-4c45a95: a line shut for two seconds was struck through.
    Check(ECase::StationaryLong, TEXT("and goes on preventing it"), false);
    Check(ECase::IncomingBearing, TEXT("incoming target uses the line to its predicted bearing"), false);
    Check(ECase::LongMelee, TEXT("three-metre natural or weapon range skips predicted blockers"), true);
    Check(ECase::Unaligned, TEXT("unaligned melee still checks current positions"), false);
    Check(ECase::Ranged, TEXT("ranged windup bypasses the melee blocker scan"), true);
    return true;
}
#endif
