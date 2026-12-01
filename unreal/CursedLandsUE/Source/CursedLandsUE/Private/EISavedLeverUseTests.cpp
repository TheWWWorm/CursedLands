#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIPathFollowingComponent.h"
#include "EIPlayGameMode.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "UObject/UnrealType.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedLeverUseTest, "CursedLands.Campaign.Interaction.SavedLeverUse",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSavedLeverUseTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World());
                Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands"))
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("open base campaign supplies native figures and lever data"), Game && Data)) return false;
    const auto ChestSource = ei::Mob::load(Data->Game().readFile("maps/zone7chest.mob"));
    const auto Chest = std::find_if(ChestSource.objects.begin(), ChestSource.objects.end(), [](const ei::MobObject& Object)
    {
        return Object.kind == "LEVER" && Object.nid == 1000252;
    });
    if (!TestTrue(TEXT("stock authored chest is a real lever record"), Chest != ChestSource.objects.end())) return false;
    constexpr int64 TargetId = 1000252, OtherId = 1000353;
    auto TargetSpec = *Chest;
    TargetSpec.rotation = {};
    TargetSpec.position = {28, 28, 0};
    TargetSpec.leverState = 0;
    TargetSpec.leverStates = 2;
    TargetSpec.leverCycled = false;
    TargetSpec.leverScience = {1, 0, 0};
    auto OtherSpec = TargetSpec;
    OtherSpec.nid = OtherId;
    OtherSpec.position = {28, 34, 0};
    ei::Mob Fixture;
    Fixture.objects = {TargetSpec, OtherSpec};

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native campaign world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Grid = UEIGridNav::Get(World);
    if (!TestTrue(TEXT("campaign mode with actual map and Grid"), Mode && Map && Grid && Grid->Applies())) return false;
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("gz7g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone7");
    Map->SceneryFactory = [Fixture] { return Fixture; };
    Map->bCollision = true;
    Map->bWind = false;
    Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
    {
        auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
        if (Terrain)
        {
            Terrain->texturesCount = 0;
            Terrain->textureSize = Terrain->tileSize = 1;
            std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
            std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
        }
        return Terrain;
    };
    FString Error;
    if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone7"), TEXT("zone7"), false, false, Error))
    {
        AddError(Error);
        return false;
    }
    auto* Target = Map->FindLever(TargetId);
    auto* Other = Map->FindLever(OtherId);
    if (!TestTrue(TEXT("both identical-looking mechanisms are independently registered and usable"),
        Target && Other && Target != Other && Target->IsUsable() && Other->IsUsable() && Grid->EnsureReady()))
        return false;

    const auto Hero = Data->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock hero figure supplies the science clip"), Hero.bFound && !Hero.Figure.IsEmpty())) return false;
    AEIUnit* Unit = nullptr;
    AEIUnitAI* AI = nullptr;
    const auto SpawnHero = [&](const FVector& Ground, float Yaw)
    {
        if (Unit) Mode->RemoveUnit(Unit);
        FEIUnitSpawn S;
        S.Name = TEXT("Zak");
        S.Prototype = TEXT("Human Hero");
        S.Template = Hero.Figure;
        S.Complexion = Hero.Complexion;
        S.Location = Ground;
        S.Yaw = Yaw;
        Unit = Mode->SpawnUnit(S, true);
        if (Unit)
        {
            Mode->Party.Add(Unit);
            Unit->bAggressive = false;
            Unit->HoldActionAtMost(0.0f);
            Unit->TurnRate = 180.0f;
        }
        AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
        return AI != nullptr;
    };
    const auto Archive = [&]() -> UEISaveGame*
    {
        auto* Save = Mode->MakeSaveGame(false);
        TArray<uint8> Bytes;
        if (!Save || !UGameplayStatics::SaveGameToMemory(Save, Bytes)) return nullptr;
        return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    };
    constexpr float Step = ei::play::LogicTick;
    const auto Advance = [&](float Dt)
    {
        static_cast<AActor*>(AI)->Tick(Dt);
        if (Unit->Figure) Unit->Figure->TickComponent(Dt, LEVELTICK_All, nullptr);
        Unit->HoldActionAtMost(FMath::Max(0.0f, Unit->ActionSeconds() - Dt));
    };
    const auto Finish = [&](const FString& Label, bool bApproaching)
    {
        if (!TestEqual(Label + TEXT(" has the live use order"), FString(AI->OrderKind()), FString(TEXT("use")))) return -1;
        if (bApproaching)
        {
            auto* Path = Cast<UEIPathFollowingComponent>(AI->GetPathFollowingComponent());
            if (!TestTrue(Label + TEXT(" has a real Grid approach request"),
                Path && Path->GetCurrentRequestId().IsValid() && Path->GetStatus() == EPathFollowingStatus::Moving)) return -1;
            const FVector At = Target->GetActorLocation();
            Unit->SetActorLocation(FVector(At.X - 5, At.Y, Unit->GetActorLocation().Z), false, nullptr, ETeleportType::TeleportPhysics);
            Path->FinishGridMove(true);
        }
        const int32 Uses = AI->LeverUses;
        const int32 Switches = Target->Switches;
        int32 Steps = 0;
        while (AI->LeverUses == Uses && Steps < 200)
        {
            Advance(Step);
            ++Steps;
        }
        TestEqual(Label + TEXT(" commits exactly one lever use"), AI->LeverUses, Uses + 1);
        TestTrue(Label + TEXT(" switches and consumes only the exact archived mechanism"),
            Target->Switches == Switches + 1 && Target->State() == 1 && !Target->IsUsable()
            && Other->State() == 0 && Other->IsUsable());
        return AI->LeverUses == Uses + 1 ? Steps : -1;
    };

    enum class EStage { Approach, Turn, Windup };
    UEISaveGame* PendingWindup = nullptr;
    UEISaveGame* AfterImpact = nullptr;
    const FVector LeverAt = Target->GetActorLocation();
    const FVector Near(LeverAt.X - 10, LeverAt.Y, 0);
    const FVector Far(LeverAt.X - 600, LeverAt.Y, 0);
    for (const EStage Stage : {EStage::Approach, EStage::Turn, EStage::Windup})
    {
        const bool bApproach = Stage == EStage::Approach;
        const FString Label = bApproach ? TEXT("approach") : Stage == EStage::Turn ? TEXT("turn") : TEXT("science windup");
        Target->Restore(0, 0.0f, true);
        if (!TestTrue(Label + TEXT(" starts with the actual stock hero"), SpawnHero(bApproach ? Far : Near, 0.0f)))
            return false;
        const float Facing = (EILogicAt(Target) - EILogicAt(Unit)).Rotation().Yaw;
        Unit->SetActorRotation(FRotator(0.0f, Facing + (Stage == EStage::Turn ? 90.0f : 0.0f), 0.0f));
        AI->OrderUseLever(Target, bApproach);
        if (Stage == EStage::Turn)
        {
            Advance(Step);
            const double RemainingTurn = FMath::Abs(FMath::FindDeltaAngleDegrees(Unit->GetActorRotation().Yaw, Facing));
            if (!TestTrue(FString::Printf(TEXT("turn snapshot still has %.2f degrees to turn before the clip"), RemainingTurn),
                RemainingTurn > 1.0 && RemainingTurn < 89.0 && !Unit->InAction())) return false;
        }
        if (Stage == EStage::Windup)
        {
            Advance(0.01f);
            if (!TestTrue(TEXT("science has started and advanced without changing the mechanism"),
                Unit->InActionClip() && Unit->Figure && Unit->Figure->ClipTime() > 0.0f
                && AI->LeverUses == 0 && Target->IsUsable())) return false;
        }
        const float ClipTime = Unit->Figure ? Unit->Figure->ClipTime() : 0.0f;
        const FString Clip = Unit->Figure ? Unit->Figure->CurrentClip() : FString();
        const float Lock = Unit->ActionSeconds();
        const bool bRunning = Unit->bRunning;
        auto* Saved = Archive();
        if (!TestTrue(Label + TEXT(" survives native tagged serialization"),
            Saved && EIRulesProfiles::Compatible(*Saved) && Saved->Party.Num() == 1 && Saved->Levers.Num() == 2))
            return false;
        const int32 LiveSteps = Finish(Label + TEXT(" uninterrupted"), bApproach);
        if (LiveSteps < 0) return false;
        if (Stage == EStage::Windup)
        {
            PendingWindup = Saved;
            AfterImpact = Archive();
            if (!TestNotNull(TEXT("save just after impact"), AfterImpact)) return false;
        }
        Target->Restore(0, 0.0f, true);
        if (!TestTrue(Label + TEXT(" restores over a fresh hero"), SpawnHero(Far, 90.0f))) return false;
        Mode->RestoreSnapshot(*Saved, {});
        Unit->TurnRate = 180.0f;
        TestEqual(Label + TEXT(" restores running gait for the pending use"), Unit->bRunning, bRunning);
        if (Stage == EStage::Windup)
        {
            TestEqual(TEXT("science reload retains the same clip"), Unit->Figure->CurrentClip(), Clip);
            TestTrue(TEXT("science reload resumes at the saved clip time and action lock"),
                FMath::IsNearlyEqual(Unit->Figure->ClipTime(), ClipTime, 0.0001f)
                && FMath::IsNearlyEqual(Unit->ActionSeconds(), Lock, 0.0001f));
        }
        TestEqual(Label + TEXT(" reaches impact on the same step after reload"),
            Finish(Label + TEXT(" reloaded"), bApproach), LiveSteps);
    }

    if (!TestTrue(TEXT("after-impact restore uses a fresh hero"), SpawnHero(Far, 0.0f))) return false;
    Target->Restore(0, 0.0f, true);
    Mode->RestoreSnapshot(*AfterImpact, {});
    const int32 PostImpactSwitches = Target->Switches;
    for (int32 Tick = 0; Tick < 30; ++Tick) Advance(Step);
    TestTrue(TEXT("already-fired impact remains disabled without a duplicate switch"),
        Target->State() == 1 && !Target->IsUsable() && Target->Switches == PostImpactSwitches && AI->LeverUses == 0);

    auto* Legacy = DuplicateObject<UEISaveGame>(PendingWindup, GetTransientPackage());
    FEISavedUnit Defaults;
    for (const TCHAR* Name : {TEXT("PhaseLeverNid"), TEXT("PhaseLeverUse"), TEXT("PhaseLeverImpactIn"),
        TEXT("bPhaseLeverRun"), TEXT("PhaseLeverClipTime"), TEXT("PhaseLeverClipRate")})
        if (const auto* Property = FindFProperty<FProperty>(FEISavedUnit::StaticStruct(), Name))
            Property->CopyCompleteValue(Property->ContainerPtrToValuePtr<void>(&Legacy->Party[0]),
                Property->ContainerPtrToValuePtr<void>(&Defaults));
    if (!TestTrue(TEXT("legacy-equivalent restore uses a fresh hero"), SpawnHero(Far, 0.0f))) return false;
    Mode->RestoreSnapshot(*Legacy, {});
    for (int32 Tick = 0; Tick < 30; ++Tick) Advance(Step);
    TestTrue(TEXT("older clip-only record never invents a pending lever use"), AI->LeverUses == 0 && Target->IsUsable());

    if (!TestTrue(TEXT("selected lever was actually removed while its same-template decoy remains"),
        Map->RemoveQueryObject(TargetId) && !Map->FindLever(TargetId) && Map->FindLever(OtherId) == Other)) return false;
    if (!TestTrue(TEXT("missing target restore uses a fresh hero"), SpawnHero(Far, 0.0f))) return false;
    Mode->RestoreSnapshot(*PendingWindup, {});
    for (int32 Tick = 0; Tick < 30; ++Tick) Advance(Step);
    TestTrue(TEXT("missing target never binds to the decoy"),
        AI->LeverUses == 0 && FString(AI->OrderKind()) != TEXT("use") && Other->IsUsable() && Other->State() == 0);
    return !HasAnyErrors();
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignSavedClipTimeTest, "CursedLands.Campaign.Combat.SavedClipTime",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignSavedClipTimeTest::RunTest(const FString& Parameters)
{
    // GH-251: a load restarted a locked clip (a swing, a cast, a script animation) from its first frame and the
    // remaining lock cut it off a few frames in. The record keeps the clip's time and rate and the load resumes it.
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
    if (!TestTrue(TEXT("open campaign supplies a native figure"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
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
    if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("campaign mode"), Mode)) return false;
    Mode->CurrentZone = TEXT("gz1g");
    const auto Hero = Data->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock hero figure"), Hero.bFound && !Hero.Figure.IsEmpty())) return false;
    const auto Spawn = [&](double Y)
    {
        FEIUnitSpawn S;
        S.Name = TEXT("Zak");
        S.Prototype = TEXT("Human Hero");
        S.Template = Hero.Figure;
        S.Complexion = Hero.Complexion;
        S.Location = FVector(0.0, Y, 0.0);
        return Mode->SpawnUnit(S, true);
    };
    AEIUnit* Live = Spawn(0.0);
    AEIUnit* Loaded = Spawn(3000.0);
    if (!TestTrue(TEXT("two heroes with figures and controllers"), Live && Loaded && Live->Figure && Loaded->Figure
        && Cast<AEIUnitAI>(Live->GetController()) && Cast<AEIUnitAI>(Loaded->GetController()))) return false;
    const FString Clip = TEXT("uspecial02");
    if (!TestTrue(TEXT("the hero has the action clip"), Live->Figure->HasClip(Clip))) return false;
    // In the middle of a locked action clip at 1.5x.
    Live->RestoreActionPhase(1.0f, Clip, 4, -1);
    Live->Figure->Resume(Clip, 1.5f, 0.4f);
    FEISavedUnit Record;
    Live->SaveState(Record);
    TestEqual(TEXT("the record keeps the clip"), Record.PhaseClip, Clip);
    TestTrue(TEXT("and where it was"), FMath::IsNearlyEqual(Record.PhaseClipTime, 0.4f, 0.0001f) && FMath::IsNearlyEqual(Record.PhaseClipRate, 1.5f, 0.0001f));
    Cast<AEIUnitAI>(Loaded->GetController())->ResumeSavedAction(Record, nullptr, nullptr);
    TestEqual(TEXT("the load plays the same clip"), Loaded->Figure->CurrentClip(), Clip);
    TestTrue(TEXT("from the saved time, not its first frame"), FMath::IsNearlyEqual(Loaded->Figure->ClipTime(), 0.4f, 0.0001f));
    TestTrue(TEXT("at the saved rate"), FMath::IsNearlyEqual(Loaded->Figure->ClipRate(), 1.5f, 0.0001f));
    TestTrue(TEXT("with the remaining lock"), FMath::IsNearlyEqual(Loaded->ActionSeconds(), Record.PhaseLock, 0.0001f));
    // GH-251: a hero's unfinished move order is kept and given again on load.
    AEIUnitAI* LiveAI = Cast<AEIUnitAI>(Live->GetController());
    AEIUnitAI* LoadedAI = Cast<AEIUnitAI>(Loaded->GetController());
    const FVector Goal(4000.0, 500.0, 0.0);
    LiveAI->OrderMove(Goal, true);
    FEISavedUnit Walk;
    Live->SaveState(Walk);
    TestTrue(TEXT("the record keeps the hero's move order"), Walk.bPhaseMove && Walk.PhaseMoveGoal.Equals(Goal, 1.0));
    LoadedAI->ResumeSavedAction(Walk, nullptr, nullptr);
    TestTrue(TEXT("the load gives the same order again"), LoadedAI->ScriptMoveGoal().Equals(Goal, 1.0));
    TestTrue(TEXT("running as it was"), Loaded->bRunning == Walk.bPhaseMoveRun);
    // GH-251: and its attack order on an enemy, with the aim and run.
    AEIUnit* Foe = World->SpawnActor<AEIUnit>(FVector(600.0, 0.0, 0.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("an enemy"), Foe)) return false;
    Foe->HP = Foe->Stats.MaxHP = 50.0f;
    Foe->Side = 1;
    LiveAI->OrderAttack(Foe, 2, true);
    FEISavedUnit Strike;
    Live->SaveState(Strike);
    TestTrue(TEXT("the record keeps the hero's attack order"), Strike.bPhaseAttackOrder && Strike.PhaseAttackAim == 2 && Strike.bPhaseAttackRun);
    LoadedAI->ResumeSavedAction(Strike, Foe, nullptr);
    TestEqual(TEXT("the load attacks the same enemy"), LoadedAI->CurrentTarget(), Foe);
    TestTrue(TEXT("as the player's order"), LoadedAI->IsAttackOrdered());
    // An older record (no time) restarts the clip as before.
    Record.PhaseClipTime = -1.0f;
    Loaded->RestoreActionPhase(Record.PhaseLock, Record.PhaseClip, Record.PhaseKind, -1, Record.PhaseClipTime, Record.PhaseClipRate);
    TestTrue(TEXT("an older record restarts it"), FMath::IsNearlyEqual(Loaded->Figure->ClipTime(), 0.0f, 0.0001f));
    return !HasAnyErrors();
}

#endif
