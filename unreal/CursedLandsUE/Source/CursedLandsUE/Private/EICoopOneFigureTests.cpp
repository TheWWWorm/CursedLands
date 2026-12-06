#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EICoopViewWire.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "Components/CapsuleComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* CoopFigureGameInstance()
{
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}

UWorld* CoopFigureWorld(UGameInstance* GI)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!World) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    return World;
}
}

// CL-397: the host's unit and a guest's replica each set up their world figure by hand, and the replica's copy had
// drifted: it never turned on the hidden-pose cache (SetHiddenPoseDeferred, -EINoHiddenPoseCache) the unit's has.
// Both now call UEIFigureComponent::SetupWorldFigure. A unit's figure, a replica's and the figure a replica builds
// for a new look (PrepareFigure) must carry the same setup: the weapon mask, the cache, the -90 yaw basis on the
// body's root. The old replica figures had no deferred hidden pose.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneWorldFigureTest, "CursedLands.Coop.Architecture.OneWorldFigure",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneWorldFigureTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = CoopFigureGameInstance();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    UWorld* World = CoopFigureWorld(GI);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    auto* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("a host unit and a guest replica with figures"), Unit && Replica && Unit->Figure && Replica->Figure)) return false;
    FEICoopLook Look;
    Look.Prototype = TEXT("Human Hero");Look.Template = Stats.Figure;Look.Complexion = Stats.Complexion;
    UEIFigureComponent* Dressed = Replica->PrepareFigure(Look);
    if (!TestNotNull(TEXT("the replica's figure for a new look"), Dressed)) return false;
    ON_SCOPE_EXIT {if (IsValid(Dressed)) Dressed->DestroyComponent();};

    const bool bCache = !FParse::Param(FCommandLine::Get(), TEXT("EINoHiddenPoseCache"));
    const auto Check = [&](const TCHAR* Seat, const UEIFigureComponent* Figure, const USceneComponent* Root)
    {
        TestTrue(FString::Printf(TEXT("%s: the unarmed-clip weapon mask"), Seat), Figure->bWeaponMask);
        TestTrue(FString::Printf(TEXT("%s: the hidden-pose cache as the unit's"), Seat), Figure->HiddenPoseDeferred() == bCache);
        TestTrue(FString::Printf(TEXT("%s: the models' -90 yaw basis"), Seat),
            Figure->GetRelativeRotation().Equals(FRotator(0.0f, -90.0f, 0.0f), 0.01f));
        TestTrue(FString::Printf(TEXT("%s: on the body's root"), Seat), Figure->GetAttachParent() == Root);
    };
    Check(TEXT("host unit"), Unit->Figure, Unit->GetCapsuleComponent());
    Check(TEXT("guest replica"), Replica->Figure, Replica->GetRootComponent());
    Check(TEXT("guest replica, new look"), Dressed, Replica->GetRootComponent());
    // The seats' own primitives stay theirs: the replica plays on real time, the unit on the world clock.
    TestTrue(TEXT("the replica's figures keep real time"), Replica->Figure->bReplicaRealTime && Dressed->bReplicaRealTime);
    TestFalse(TEXT("the unit's figure keeps the world clock"), Unit->Figure->bReplicaRealTime);
    return !HasAnyErrors();
}

// CL-396: "throw a severed limb only from a body drawn in the last 0.5 s" was restated by AEIUnit::TakeDamage, the
// replica's ApplyViewWounds and the online-arena guest's frame. All three now ask UEIFigureComponent::ThrowsSevered
// (through ShowSevered). The one rule answers the same for a unit and a replica: quiet when never drawn, drawn
// 0.6 s ago, or on a baseline (not fresh); a throw when drawn 0.4 s ago.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneSeveredThrowTest, "CursedLands.Coop.Architecture.OneSeveredThrow",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneSeveredThrowTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = CoopFigureGameInstance();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = CoopFigureWorld(GI);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    auto* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("a host unit and a guest replica"), Unit && Replica && Unit->Figure && Replica->Figure)) return false;
    // Each body's drawn primitive: the unit's capsule, a mesh on the replica (an undressed replica draws nothing).
    auto* Drawn = NewObject<UStaticMeshComponent>(Replica);
    Drawn->SetupAttachment(Replica->GetRootComponent());Drawn->RegisterComponent();
    World->TimeSeconds = 10.0;  // a never-drawn body's render time (0) is long past
    struct FSeat { const TCHAR* Name; AActor* Body; UPrimitiveComponent* Primitive; };
    const FSeat Seats[] = {{TEXT("host unit"), Unit, Unit->GetCapsuleComponent()}, {TEXT("guest replica"), Replica, Drawn}};
    for (const FSeat& Seat : Seats)
    {
        AActor* Body = Seat.Body;
        UPrimitiveComponent* Primitive = Seat.Primitive;
        TestFalse(FString::Printf(TEXT("%s: never drawn, no throw"), Seat.Name), UEIFigureComponent::ThrowsSevered(Body, true));
        Primitive->SetLastRenderTime(9.4f);
        TestFalse(FString::Printf(TEXT("%s: drawn 0.6 s ago, no throw"), Seat.Name), UEIFigureComponent::ThrowsSevered(Body, true));
        Primitive->SetLastRenderTime(9.6f);
        TestTrue(FString::Printf(TEXT("%s: drawn 0.4 s ago, a throw"), Seat.Name), UEIFigureComponent::ThrowsSevered(Body, true));
        TestFalse(FString::Printf(TEXT("%s: a baseline is quiet"), Seat.Name), UEIFigureComponent::ThrowsSevered(Body, false));
    }
    TestFalse(TEXT("no body, no throw"), UEIFigureComponent::ThrowsSevered(nullptr, true));
    // ShowSevered asks the figure's own body; a figure with no model has nothing to cut or throw.
    TestEqual(TEXT("an undressed figure throws nothing"), Replica->Figure->ShowSevered(1, true), 0);
    return !HasAnyErrors();
}

// CL-395: what a figure keeps across a rebuild had two lists. The unit's in-place RebuildFigure carried the clip and
// the severed chains, the replica's CommitFigure the clip and the direct gait. Both now keep FEIFigureCarry
// (CaptureCarry, RestoreCarry). A rebuild on each seat keeps the clip's time and rate, the severed chains and the gait.
// The old replica lost the severed mask: its new figure showed the limbs whole and the next live wound update threw
// them again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFigureRebuildTest, "CursedLands.Coop.Architecture.OneFigureRebuild",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFigureRebuildTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = CoopFigureGameInstance();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const int32 OldSevered = EIOptions::Get("gfx_severed_limbs");
    EIOptions::Set("gfx_severed_limbs", 1);
    ON_SCOPE_EXIT { EIOptions::Set("gfx_severed_limbs", OldSevered); };
    if (!TestTrue(TEXT("severed limbs shown"), EIGraphicsSettings::On("gfx_severed_limbs"))) return false;
    UWorld* World = CoopFigureWorld(GI);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    auto* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("a host unit and a guest replica"), Unit && Replica && Unit->Figure && Replica->Figure)) return false;
    Unit->Prototype = TEXT("Human Hero");Unit->ApplyStats(Stats);
    FEIUnitSpawn Body;Body.Prototype = Unit->Prototype;Body.Template = Stats.Figure;Body.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the host unit's figure"), Unit->SetupGear(Body))) return false;
    FEICoopLook Look;Look.Prototype = TEXT("Human Hero");Look.Template = Stats.Figure;Look.Complexion = Stats.Complexion;
    UEIFigureComponent* First = Replica->PrepareFigure(Look);
    if (!TestNotNull(TEXT("the replica's figure"), First)) return false;
    Replica->CommitFigure(First, Look);

    const FString Run = Unit->Figure->FindClip({TEXT("crun"), TEXT("crun01")});
    if (!TestFalse(TEXT("the hero has a running clip"), Run.IsEmpty())) return false;
    const FString Walk = Unit->Figure->FindClip({TEXT("cwalk"), TEXT("cwalk01")});
    if (!TestTrue(TEXT("the hero has a walking clip"), !Walk.IsEmpty() && Walk != Run)) return false;
    FEIFigureGait Gait;
    Gait.Clip = Run;Gait.Pose.weight = 1;Gait.Pose.phase = .2f;Gait.Moving = Gait.Running = true;Gait.Speed = 3;
    constexpr int32 Cut = 1 << 2;
    // Each seat's figure plays the run at a time and rate of its own, one chain cut, the direct gait on.
    const auto Dress = [&](const TCHAR* Seat, UEIFigureComponent* Figure)
    {
        // AUD-c232ba6: halfway through a fade from the walk into the run.
        Figure->Resume(Walk, 1.0f, .2f);
        Figure->Play(Run, .75f, .4f, true);
        Figure->TickComponent(.2f, LEVELTICK_All, nullptr);
        Figure->SetSevered(Cut, false);
        Figure->RestoreDirectGait(Gait);
        const FEIFigureCarry Before = Figure->CaptureCarry();
        TestEqual(*FString::Printf(TEXT("%s: the cut chain shown"), Seat), Before.Severed, Cut);
        TestEqual(*FString::Printf(TEXT("%s: the gait on"), Seat), Before.Gait.Clip, Run);
        TestTrue(*FString::Printf(TEXT("%s: mid-fade from the walk"), Seat), Before.BlendFrom == Walk && Before.BlendLeft > 0.0f && Before.BlendLeft < Before.BlendTotal);
        return Before;
    };
    const auto Check = [&](const TCHAR* Seat, const FEIFigureCarry& Before, const UEIFigureComponent* Figure)
    {
        const FEIFigureCarry After = Figure->CaptureCarry();
        TestEqual(*FString::Printf(TEXT("%s: the clip goes on"), Seat), After.Clip, Before.Clip);
        TestEqual(*FString::Printf(TEXT("%s: at its time"), Seat), After.Time, Before.Time, 1e-4f);
        TestEqual(*FString::Printf(TEXT("%s: at its rate"), Seat), After.Rate, Before.Rate, 1e-4f);
        TestEqual(*FString::Printf(TEXT("%s: the severed chain stays cut"), Seat), After.Severed, Before.Severed);
        TestEqual(*FString::Printf(TEXT("%s: the gait's lower clip"), Seat), After.Gait.Clip, Before.Gait.Clip);
        TestEqual(*FString::Printf(TEXT("%s: the gait's phase"), Seat), After.Gait.Pose.phase, Before.Gait.Pose.phase, 1e-4f);
        TestEqual(*FString::Printf(TEXT("%s: the gait's weight"), Seat), After.Gait.Pose.weight, Before.Gait.Pose.weight, 1e-4f);
        TestTrue(*FString::Printf(TEXT("%s: still moving"), Seat), After.Gait.Moving == Before.Gait.Moving);
        // AUD-c232ba6: the fade goes on (before: cut, the pose snapped to the run).
        TestEqual(*FString::Printf(TEXT("%s: still fading from the walk"), Seat), After.BlendFrom, Before.BlendFrom);
        TestEqual(*FString::Printf(TEXT("%s: the walk at its time"), Seat), After.BlendFromTime, Before.BlendFromTime, 1e-4f);
        TestEqual(*FString::Printf(TEXT("%s: the fade's remainder"), Seat), After.BlendLeft, Before.BlendLeft, 1e-4f);
        TestEqual(*FString::Printf(TEXT("%s: the fade's length"), Seat), After.BlendTotal, Before.BlendTotal, 1e-4f);
    };

    // The host: training or a build effect rebuilds the unit's figure in place.
    const FEIFigureCarry UnitBefore = Dress(TEXT("host unit"), Unit->Figure);
    const int32 Rebuilds = Unit->FigureRebuilds;
    Unit->RebuildFigure(true);
    TestEqual(TEXT("host unit: the figure was rebuilt"), Unit->FigureRebuilds, Rebuilds + 1);
    Check(TEXT("host unit"), UnitBefore, Unit->Figure);

    // The guest: a new look (the trained build) replaces the replica's figure.
    const FEIFigureCarry ReplicaBefore = Dress(TEXT("guest replica"), Replica->Figure);
    FEICoopLook Trained = Look;Trained.Complexion = FVector(0.0, 0.55, 0.9);
    UEIFigureComponent* Second = Replica->PrepareFigure(Trained);
    if (!TestNotNull(TEXT("the replica's figure for the new look"), Second)) return false;
    Replica->CommitFigure(Second, Trained);
    TestTrue(TEXT("guest replica: the new figure is shown"), Replica->Figure == Second);
    Check(TEXT("guest replica"), ReplicaBefore, Replica->Figure);
    return !HasAnyErrors();
}

// CL-394: the replica guessed the head fit from its complexions (!PortraitComplexion.Equals(Complexion)) while the
// host's unit fits a party member's face uniformly (bPreserveFace = bPlayerUnit). The view now carries the host
// figure's decision (Appearance::preserveFace, FEICoopLook::PreserveFace) and each figure takes it through SetupFace.
// A party hero whose face complexion equals its body's (the old guess: a per-axis fit) and an authored unit with a
// prototype face over another build (the old guess: uniform) get the host's fit on the guest, on both wire paths.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneHeadFitTest, "CursedLands.Coop.Architecture.OneHeadFit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneHeadFitTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = CoopFigureGameInstance();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    UWorld* World = CoopFigureWorld(GI);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("a guest replica"), Replica)) return false;
    struct FCase { const TCHAR* Name; bool bParty; FVector Body; };
    const FCase Cases[] = {
        {TEXT("party hero, face and body of one build"), true, Stats.Complexion},
        {TEXT("authored unit, prototype face over another build"), false, FVector(0.0, 0.55, 0.9)}};
    int64 Entity = 70;
    for (const FCase& Case : Cases)
    {
        const auto What = [&](const TCHAR* Check) { return FString::Printf(TEXT("%s: %s"), Case.Name, Check); };
        auto* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
        if (!TestNotNull(*What(TEXT("a host unit")), Unit)) return false;
        Unit->bPlayerUnit = Case.bParty;Unit->Prototype = TEXT("Human Hero");Unit->ApplyStats(Stats);
        Unit->Stats.MaxHP = 30;Unit->HP = 30;
        FEIUnitSpawn Body;Body.Prototype = Unit->Prototype;Body.Template = Stats.Figure;Body.Complexion = Case.Body;
        Body.bUsePrototypeFace = true;
        if (!TestTrue(*What(TEXT("the host's figure")), Unit->SetupGear(Body))) return false;
        TestTrue(*What(TEXT("the host fits a party member's face uniformly")), Unit->Figure->bPreserveFace == Case.bParty);

        const FEICoopViewMetadata Sent = EICoopViewWire::Capture(*Unit, ++Entity, 1);
        TestFalse(*What(TEXT("the host publishes a portrait face")), Sent.Look.PortraitTemplate.IsEmpty());
        TestTrue(*What(TEXT("the complexions would have guessed the other fit")),
            !Sent.Look.PortraitComplexion.Equals(Sent.Look.Complexion) == !Case.bParty);
        TestTrue(*What(TEXT("the view carries the host's fit")), Sent.Look.PreserveFace == Unit->Figure->bPreserveFace);
        const ei::coopview::Metadata Decoded = EICoopViewWire::Decode(Sent, 1);
        TestTrue(*What(TEXT("the decoded view keeps it")), Decoded.appearance.preserveFace == Unit->Figure->bPreserveFace);

        // A new look on the guest's replica.
        UEIFigureComponent* Shown = Replica->PrepareFigure(Sent.Look);
        if (!TestNotNull(*What(TEXT("the guest's figure")), Shown)) return false;
        TestTrue(*What(TEXT("the guest fits the head as the host")), Shown->bPreserveFace == Unit->Figure->bPreserveFace);
        TestTrue(*What(TEXT("the same face complexion")), Shown->PortraitComplexion.Equals(Unit->Figure->PortraitComplexion, 1e-4));
        Shown->DestroyComponent();

        // A replica's baseline from the host's decoded view and pose (the read-view path).
        auto* Seen = World->SpawnActor<AEICoopReplica>(FVector(600, 0, 0), FRotator::ZeroRotator, Spawn);
        if (!TestNotNull(*What(TEXT("a read-view replica")), Seen)) return false;
        if (!TestTrue(*What(TEXT("the replica takes the host's baseline")),
            Seen->InitializeReadView(Decoded, EICoopViewWire::CaptureMotion(*Unit, Entity, Sent.Version), 1))) return false;
        TestTrue(*What(TEXT("the read-view replica fits the head as the host")), Seen->Figure->bPreserveFace == Unit->Figure->bPreserveFace);
    }
    return !HasAnyErrors();
}
#endif
