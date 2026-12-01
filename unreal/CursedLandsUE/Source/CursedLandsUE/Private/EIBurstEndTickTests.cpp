#if WITH_DEV_AUTOMATION_TESTS
// AUD-e92b4e9: Strength and Weakness end with a burst after the effect's duration. Its countdown took a float tick
// length (0.055 s) off the seconds each logic tick and came out a tick late: a 100-tick Strength ended on tick 100 (its
// gameplay counter and end sound, integer ticks) and burst on tick 101. The burst now counts the same whole ticks.
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBurstEndTickTest, "CursedLands.Campaign.Spells.BurstEndsOnEffectTick",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBurstEndTickTest::RunTest(const FString& Parameters)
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
    if (!TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign authority"), Mode)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    AEIParticles* Fx = AEIParticles::Find(World);
    if (!Fx) Fx = World->SpawnActor<AEIParticles>();
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("map, particles and spells"), Mode->Map && Fx && Spells)) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    AEIUnit* Zak = World->SpawnActor<AEIUnit>(FVector(1000.0, -1000.0, 100.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("the hero"), Zak)) return false;
    Zak->Prototype = TEXT("Human Hero");
    Zak->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Zak->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("its figure"), Zak->SetupGear(Look) && Zak->Figure && Zak->IsAlive())) return false;

    // The end burst fires on the tick the effect's end sound plays (the gameplay counter's tick).
    for (const int32 Ticks : {100, 37, 182})
    {
        for (const TCHAR* Code : {TEXT("strength"), TEXT("weak")})
        {
            const FString Label = FString::Printf(TEXT("%s over %d ticks"), Code, Ticks);
            const int32 Before = Spells->FxSpawns;
            Spells->PresentMagicFx(Zak, Code, Ticks * ei::play::LogicTick, 2.0f, false, true, false);
            if (!TestEqual(Label + TEXT(": the start burst"), Spells->FxSpawns, Before + 1)) continue;
            const int32 SoundsBefore = Spells->SoundEnds;
            int32 BurstTick = -1, SoundTick = -1;
            for (int32 Tick = 1; Tick <= Ticks + 3; ++Tick)
            {
                const int32 Spawns = Spells->FxSpawns, Ends = Spells->SoundEnds;
                Spells->EffectPresentationTick();
                if (BurstTick < 0 && Spells->FxSpawns > Spawns) BurstTick = Tick;
                if (SoundTick < 0 && Spells->SoundEnds > Ends) SoundTick = Tick;
            }
            TestEqual(Label + TEXT(": the end burst on the last tick (before: one tick later)"), BurstTick, Ticks);
            if (Spells->SoundEnds > SoundsBefore)
            {
                TestEqual(Label + TEXT(": with the end sound"), BurstTick, SoundTick);
            }
        }
    }
    return !HasAnyErrors();
}
#endif
