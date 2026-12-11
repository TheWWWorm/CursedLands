#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

// GitHub #325 (after #137): a hero ordered across an open field met a wandering hare that crossed the route after it
// was planned, and the order ended short of its goal. A small unit walking across an ordered hero's route, from any
// side and at any speed, must not end the order: the hero goes round it and arrives.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMoveThroughWandererTest, "CursedLands.Campaign.Movement.WandererCrossingKeepsTheOrder",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMoveThroughWandererTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestTrue(TEXT("grid, map and hostility"), Mode && Grid && Grid->Applies() && Map && Hostility)) return false;
    Mode->CurrentZone = TEXT("gz1g");
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (I * 8)); };
    Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat field"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Mode->Map = Map;
    if (!TestTrue(TEXT("grid ready"), Grid->EnsureReady())) return false;

    struct FSubject { AEIUnit* Unit = nullptr; AEIUnitAI* AI = nullptr; };
    const auto Spawn = [&](const FVector& At, int32 Side, bool bPlayer, float Walk, float Run, float Radius)
    {
        FSubject S;
        const FTransform Transform(FRotator::ZeroRotator, At);
        S.Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if (!S.Unit) return S;
        S.Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        S.Unit->Side = Side;
        S.Unit->FinishSpawning(Transform);
        S.Unit->bPlayerUnit = bPlayer;
        S.Unit->HP = S.Unit->Stats.MaxHP = 100.0f;
        S.Unit->Body.empty = true;
        S.Unit->WalkSpeed = Walk;
        S.Unit->RunSpeed = Run;
        S.Unit->TurnRate = 720.0f;
        if (S.Unit->Figure) S.Unit->Figure->FigureRadius = Radius;
        S.Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        S.Unit->SetActorTickEnabled(false);
        S.AI = World->SpawnActor<AEIUnitAI>();
        if (S.AI) { S.AI->SetActorTickEnabled(false); S.AI->Possess(S.Unit); }
        Hostility->Register(S.Unit, 0.0f);
        Grid->AddUnit(S.Unit);
        return S;
    };
    // A hare walks through a point of the hero's route from every side and at several speeds, timed to reach it as the
    // hero does (from behind too: a faster hare catches him up). None of them is in the route the hero planned.
    const auto GridAt = [&](const AEIUnit* Unit)
    {
        const auto* Row = Grid->RowOf(Unit);
        const ei::Vec2 P = Row ? Grid->View()->unit(Row->Handle).pos : ei::Vec2{};
        return FVector(P.x * 100.0, -P.y * 100.0, 150.0);
    };
    constexpr double Y = -1600.0;
    constexpr float HeroRun = 350.0f;
    int32 Runs = 0, Short = 0, Met = 0;
    FString Worst;
    for (const double CrossX : {1300.0, 2100.0})
        for (const float HareSpeed : {90.0f, 240.0f, 450.0f})
            for (int32 Angle = 0; Angle < 360; Angle += 30)
            {
                const double Rad = FMath::DegreesToRadians(double(Angle));
                const FVector Dir(FMath::Cos(Rad), FMath::Sin(Rad), 0.0);
                const FVector Cross(CrossX, Y, 150.0);
                const double Arrive = (CrossX - 500.0) / HeroRun;
                const double Reach = FMath::Min(600.0, HareSpeed * Arrive);
                const int32 StartTick = FMath::Max(0, FMath::RoundToInt((Arrive - Reach / HareSpeed) / ei::play::LogicTick));
                const FSubject Hero = Spawn(FVector(500, Y, 150), 2, true, 240.0f, HeroRun, 0.5f);
                const FSubject Hare = Spawn(Cross - Dir * Reach, 0, false, HareSpeed, HareSpeed, 0.45f);
                ON_SCOPE_EXIT
                {
                    for (const FSubject& S : {Hero, Hare}) { if (IsValid(S.AI)) S.AI->Destroy(); if (IsValid(S.Unit)) S.Unit->Destroy(); }
                    Grid->LogicTick(World->GetTimeSeconds());
                };
                if (!TestTrue(TEXT("units"), Hero.AI && Hare.AI)) return false;
                ++Runs;
                const FVector Goal(3500, Y, 150);
                Hero.AI->OrderMove(Goal, true);
                double MinGap = 1e9;
                bool bEnded = false;
                for (int32 Tick = 0; Tick < 400 && !bEnded; ++Tick)
                {
                    if (Tick == StartTick) Hare.AI->OrderMove(Cross + Dir * 600.0, HareSpeed > 240.0f);
                    World->Tick(LEVELTICK_TimeOnly, ei::play::LogicTick);
                    Grid->LogicTick(World->GetTimeSeconds());
                    static_cast<AActor*>(Hero.AI)->Tick(ei::play::LogicTick);
                    static_cast<AActor*>(Hare.AI)->Tick(ei::play::LogicTick);
                    bEnded = !Hero.AI->IsOrdered();
                    MinGap = FMath::Min(MinGap, FVector::Dist2D(GridAt(Hero.Unit), GridAt(Hare.Unit)));
                }
                const double Left = FVector::Dist2D(GridAt(Hero.Unit), Goal);
                Met += MinGap < 110.0 ? 1 : 0;
                if (Left >= 100.0 || Hero.AI->OrderFailed())
                {
                    ++Short;
                    Worst += FString::Printf(TEXT(" [cross %.0f, hare %.0f cm/s from %d deg: %.0f cm left%s, closest %.0f cm]"), CrossX,
                        HareSpeed, Angle, Left, Hero.AI->OrderFailed() ? TEXT(", failed") : TEXT(""), MinGap);
                }
            }
    AddInfo(FString::Printf(TEXT("%d crossings, %d met the hero within 110 cm, %d ended short"), Runs, Met, Short));
    // Before: some crossings ended the order where the hero met the hare, short of the goal.
    TestEqual(TEXT("every crossing order reaches its goal:") + Worst, Short, 0);
    // The sweep is a real test only if hares do cut into the hero's way.
    TestTrue(TEXT("hares meet the hero"), Met >= Runs / 4);

    // A hare that stops (its glance) right by the moving hero: placed standing on his way ahead, at his shoulder, in
    // his turn or behind him, small (a hare's figure is about 0.25 m), and left standing or walking off a few ticks
    // later. The hero goes round it or past it and arrives; the order never ends short or with "no path".
    int32 Placed = 0, PlacedShort = 0;
    FString PlacedWorst;
    const int32 GridFailures0 = Grid->Failures;
    for (const float HareRadius : {0.25f, 0.45f})
        for (const bool bFlees : {false, true})
        for (const int32 StandTicks : {3, 1000})
            for (const double Ahead : {-60.0, 0.0, 40.0, 80.0, 140.0, 220.0})
                for (const double Side : {-90.0, -45.0, 0.0, 45.0, 90.0})
                {
                    const FSubject Hero = Spawn(FVector(500, Y, 150), 2, true, 240.0f, HeroRun, 0.5f);
                    const FSubject Hare = Spawn(FVector(500, Y + 3000.0, 150), 0, false, 240.0f, 240.0f, HareRadius);
                    ON_SCOPE_EXIT
                    {
                        for (const FSubject& S : {Hero, Hare}) { if (IsValid(S.AI)) S.AI->Destroy(); if (IsValid(S.Unit)) S.Unit->Destroy(); }
                        Grid->LogicTick(World->GetTimeSeconds());
                    };
                    if (!TestTrue(TEXT("units"), Hero.AI && Hare.AI)) return false;
                    ++Placed;
                    const FVector Goal(3500, Y, 150);
                    Hero.AI->OrderMove(Goal, true);
                    bool bEnded = false;
                    int32 PlacedAt = -1;
                    for (int32 Tick = 0; Tick < 900 && !bEnded; ++Tick)
                    {
                        if (PlacedAt < 0 && GridAt(Hero.Unit).X > 1200.0)
                        {
                            const FVector At = GridAt(Hero.Unit) + FVector(Ahead, Side, 0.0);
                            Hare.Unit->SetActorLocation(At);
                            Grid->SyncPlacedUnit(Hare.Unit);
                            PlacedAt = Tick;
                        }
                        // Walking off sideways, or fleeing ahead along the hero's way (slower than him).
                        if (PlacedAt >= 0 && Tick == PlacedAt + StandTicks)
                            Hare.AI->OrderMove(GridAt(Hare.Unit) + (bFlees ? FVector(2600.0, 0.0, 0.0) : FVector(0.0, 900.0, 0.0)), false);
                        World->Tick(LEVELTICK_TimeOnly, ei::play::LogicTick);
                        Grid->LogicTick(World->GetTimeSeconds());
                        static_cast<AActor*>(Hero.AI)->Tick(ei::play::LogicTick);
                        static_cast<AActor*>(Hare.AI)->Tick(ei::play::LogicTick);
                        bEnded = !Hero.AI->IsOrdered();
                    }
                    const double Left = FVector::Dist2D(GridAt(Hero.Unit), Goal);
                    if (Left >= 100.0 || Hero.AI->OrderFailed())
                    {
                        ++PlacedShort;
                        PlacedWorst += FString::Printf(TEXT(" [%share r %.2f %s at %+.0f,%+.0f cm: %.0f cm left%s]"), bFlees ? TEXT("fleeing ") : TEXT(""), HareRadius,
                            StandTicks < 100 ? TEXT("glancing") : TEXT("standing"), Ahead, Side, Left,
                            Hero.AI->OrderFailed() ? TEXT(", no path") : TEXT(""));
                    }
                }
    AddInfo(FString::Printf(TEXT("%d placed hares, %d ended short; grid failures %d"), Placed, PlacedShort, Grid->Failures - GridFailures0));
    TestEqual(TEXT("a hare stopping by the hero never ends his order:") + PlacedWorst, PlacedShort, 0);

    // GH-325 (owner, Q-126: a temporary moving obstacle allows a bounded retry toward the original destination): hares
    // standing round the hero's goal shut every way in for a moment, then walk off. Before: the hero's plan or replan
    // found no way in and the order ended ("no path", or silently short at the partial route's end); now the hero
    // keeps the goal, plans again as a fresh order for a while and arrives once the way opens.
    int32 Rings = 0, RingsShort = 0;
    FString RingWorst;
    for (const int32 OpenTicks : {6, 18, 30})
        for (const double RingCm : {110.0, 130.0})  // 12 hares of 0.9 m, 0.58 and 0.68 m apart: no gap the hero fits through
        {
            const FVector Goal(2600, Y, 150);
            const FSubject Hero = Spawn(FVector(500, Y, 150), 2, true, 240.0f, HeroRun, 0.5f);
            TArray<FSubject> Ring;
            constexpr int32 Count = 12;
            for (int32 I = 0; I < Count; ++I)
            {
                const double A = I * 2.0 * PI / Count;
                Ring.Add(Spawn(Goal + FVector(FMath::Cos(A) * RingCm, FMath::Sin(A) * RingCm, 0.0), 0, false, 240.0f, 240.0f, 0.45f));
            }
            ON_SCOPE_EXIT
            {
                if (IsValid(Hero.AI)) Hero.AI->Destroy();
                if (IsValid(Hero.Unit)) Hero.Unit->Destroy();
                for (const FSubject& S : Ring) { if (IsValid(S.AI)) S.AI->Destroy(); if (IsValid(S.Unit)) S.Unit->Destroy(); }
            };
            if (!TestTrue(TEXT("ring units"), Hero.AI != nullptr)) return false;
            ++Rings;
            const int32 Waits0 = Grid->RetryWaits;
            Hero.AI->OrderMove(Goal, true);
            bool bEnded = false;
            int32 ClosedAt = -1;
            for (int32 Tick = 0; Tick < 900 && !bEnded; ++Tick)
            {
                // The ring opens OpenTicks after the hero first comes within 3 m of it: each hare walks straight out.
                if (ClosedAt < 0 && FVector::Dist2D(GridAt(Hero.Unit), Goal) < 300.0) ClosedAt = Tick;
                if (ClosedAt >= 0 && Tick == ClosedAt + OpenTicks)
                    for (const FSubject& S : Ring) S.AI->OrderMove(Goal + (GridAt(S.Unit) - Goal).GetSafeNormal2D() * 1500.0, false);
                World->Tick(LEVELTICK_TimeOnly, ei::play::LogicTick);
                Grid->LogicTick(World->GetTimeSeconds());
                static_cast<AActor*>(Hero.AI)->Tick(ei::play::LogicTick);
                for (const FSubject& S : Ring) static_cast<AActor*>(S.AI)->Tick(ei::play::LogicTick);
                bEnded = !Hero.AI->IsOrdered();
            }
            const double Left = FVector::Dist2D(GridAt(Hero.Unit), Goal);
            double RingLeft = 1e9;  // how far the ring's nearest hare stands from the goal at the end
            for (const FSubject& S : Ring) RingLeft = FMath::Min(RingLeft, FVector::Dist2D(GridAt(S.Unit), Goal));
            AddInfo(FString::Printf(TEXT("ring %.0f cm, open after %d: hero %.0f cm from the goal, nearest hare %.0f cm, waits %d"), RingCm, OpenTicks,
                Left, RingLeft, Grid->RetryWaits - Waits0));
            // The ring did shut the way: the hero's route ended short and he waited (before: the order ended there).
            TestTrue(FString::Printf(TEXT("the %.0f cm ring made the hero wait"), RingCm), Grid->RetryWaits > Waits0);
            if (Left >= 100.0 || Hero.AI->OrderFailed())
            {
                ++RingsShort;
                RingWorst += FString::Printf(TEXT(" [ring %.0f cm, open after %d ticks: %.0f cm left%s]"), RingCm, OpenTicks, Left,
                    Hero.AI->OrderFailed() ? TEXT(", no path") : TEXT(""));
            }
        }
    AddInfo(FString::Printf(TEXT("%d rings round the goal, %d ended short"), Rings, RingsShort));
    TestEqual(TEXT("a way shut for a moment by units does not end the order:") + RingWorst, RingsShort, 0);

    // ACC-99c04d2: a stunned hero stands where he is, and walks on when the stun ends.
    {
        const FSubject Hero = Spawn(FVector(500, Y, 150), 2, true, 240.0f, HeroRun, 0.5f);
        ON_SCOPE_EXIT
        {
            if (IsValid(Hero.AI)) Hero.AI->Destroy();
            if (IsValid(Hero.Unit)) Hero.Unit->Destroy();
        };
        if (!TestTrue(TEXT("a hero to stun"), Hero.AI != nullptr)) return false;
        const auto Steps = [&](int32 Count)
        {
            for (int32 I = 0; I < Count; ++I)
            {
                World->Tick(LEVELTICK_TimeOnly, ei::play::LogicTick);
                Grid->LogicTick(World->GetTimeSeconds());
                static_cast<AActor*>(Hero.AI)->Tick(ei::play::LogicTick);
            }
        };
        Hero.AI->OrderMove(FVector(3500, Y, 150), true);
        Steps(20);
        TestTrue(TEXT("he runs before it"), GridAt(Hero.Unit).X > 600.0);
        ei::spells::Buff Stun;
        Stun.stun = true;
        Stun.ticks = 40;
        Stun.value = 16.0f;
        Hero.Unit->AddBuff("stun", Stun);
        if (!TestTrue(TEXT("he is stunned"), Hero.Unit->IsStunned())) return false;
        Steps(2);
        const double Stopped = GridAt(Hero.Unit).X;
        Steps(20);
        TestEqual(TEXT("he stays where he is (before: he ran on)"), GridAt(Hero.Unit).X, Stopped, 1.0);
        for (int32 I = 0; I < 45; ++I) Hero.Unit->TickBuffs();
        TestFalse(TEXT("the stun ends"), Hero.Unit->IsStunned());
        Steps(30);
        TestTrue(TEXT("and he runs on"), GridAt(Hero.Unit).X > Stopped + 100.0);
    }
    return !HasAnyErrors();
}
#endif
