#if WITH_DEV_AUTOMATION_TESTS
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// ACC-71015af: an AI strike locked the attacker for max(clip, 0.6 s) (Godot's `len = maxf(len, 0.6)`). game.exe has
// no such floor: ExecuteOrder (0x54d960) times the next attack as now + ROUND(base x 15 / rate) ticks with no clamp,
// and orders only run again once the action states (0x5494d0 5, 0x549160 3, 0x5499f0 6) have played the clip's
// steps. The only stock attack clip under 0.6 s is the Will-o'-wisp's (unmowi 'uattack', 0.495 s): a fast one now
// swings again after its own clip, as the original and the direct-control strike (EIDirectCombat) do.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISwingLockTest, "CursedLands.Campaign.Combat.SwingLockIsTheClip",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISwingLockTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
            {
                GI = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("base campaign game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    const FEIUnitStats Stats = Data->UnitStats(TEXT("WillowispM1"));
    if (!TestTrue(TEXT("the Will-o'-wisp prototype and figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Wisp = World->SpawnActor<AEIUnit>(FVector(0, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnit* Target = World->SpawnActor<AEIUnit>(FVector(60, 0, 200), FRotator::ZeroRotator, Spawn);
    AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("combat actors"), Wisp && Target && AI)) return false;
    Wisp->Prototype = TEXT("WillowispM1");
    Wisp->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Wisp->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the unmowi figure"), Wisp->SetupGear(Look) && Wisp->Figure)) return false;
    AI->Possess(Wisp);
    Target->HP = Target->Stats.MaxHP = 1.0e6f;
    Target->Body.empty = true;
    Wisp->HP = Wisp->Stats.MaxHP = 1.0e6f;
    Wisp->Side = 0;
    Target->Side = 1;
    // A hasted wisp: its strike interval (2 ticks) is shorter than any of its clips, so the clip is the lock.
    Wisp->Stats.bArmed = false;
    Wisp->Stats.Actions = Wisp->Stats.TuningActions * 15.0f / 2.0f;

    AI->OrderAttack(Target);
    constexpr float Step = ei::play::LogicTick;
    int32 Swings = 0, Short = 0;
    float Last = 0.0f;
    for (int32 Tick = 0; Tick < 600 && Swings < 24; ++Tick)
    {
        // The unit's own tick runs its action lock down; the controller's starts the strikes.
        static_cast<AActor*>(Wisp)->Tick(Step);
        static_cast<AActor*>(AI)->Tick(Step);
        const float Now = AI->StrikeCooldown();
        if (Now > Last + 0.5f * Step)
        {
            // A strike began on this tick: its lock is its clip (one tick of it may already be spent).
            const float Clip = Wisp->Figure->ClipLength();
            ++Swings;
            Short += Clip < 0.6f ? 1 : 0;
            if (Now > Clip + 0.001f || Now < Clip - Step - 0.001f || Wisp->ActionSeconds() > Clip + 0.001f)
                AddError(FString::Printf(TEXT("swing %d (%s, clip %.3f s): next strike in %.3f s, action lock %.3f s"),
                    Swings, *Wisp->Figure->CurrentClip(), Clip, Now, Wisp->ActionSeconds()));
        }
        Last = Now;
    }
    AddInfo(FString::Printf(TEXT("%d swings, %d with a clip under 0.6 s; AI strikes %d, hits %d; target %.0f HP at %.0f cm"),
        Swings, Short, AI->Strikes, AI->Hits, Target->HP, FVector::Dist(Wisp->GetActorLocation(), Target->GetActorLocation())));
    TestTrue(TEXT("the wisp swings repeatedly"), Swings >= 4);
    TestTrue(TEXT("its short attack clip came up"), Short > 0);
    return !HasAnyErrors();
}
#endif
