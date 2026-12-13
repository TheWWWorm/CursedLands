#if WITH_DEV_AUTOMATION_TESTS
// AUD-17b5828: a severed limb's sink moved a full frame's step each tick, the first on the tick the sink began (its
// clock at zero) and the last past its end: from 32.9 s, a 300 ms step and eight of 250 ms sank it 40.25 cm, not the
// configured 35. The depth now follows the sink's clamped progress.
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EIFormats.h"
#include "EISeveredLimb.h"
#include "Engine/StaticMesh.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISeveredLimbSinkTest, "CursedLands.Campaign.Combat.SeveredLimbSinkDepth",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISeveredLimbSinkTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEISeveredLimb* Limb = World->SpawnActor<AEISeveredLimb>(FVector(0.0, 0.0, 500.0), FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("a severed limb"), Limb)) return false;

    Limb->Tick(32.9f);  // resting
    const double Rest = Limb->GetActorLocation().Z;
    Limb->Tick(0.3f);   // the sink begins on this tick
    TestEqual(TEXT("nothing sinks on the tick the sink begins (before: 5.25 cm)"), Limb->GetActorLocation().Z, Rest, 0.01);
    double Last = Rest;
    int32 Steps = 0;
    while (IsValid(Limb) && !Limb->IsActorBeingDestroyed() && Steps < 20)
    {
        Last = Limb->GetActorLocation().Z;
        Limb->Tick(0.25f);
        ++Steps;
        if (!Limb->IsActorBeingDestroyed()) Last = Limb->GetActorLocation().Z;
        else Last = Limb->GetActorLocation().Z;
    }
    TestTrue(TEXT("it is removed at the sink's end"), Limb->IsActorBeingDestroyed());
    TestEqual(TEXT("after the configured 2 s (8 steps of 250 ms)"), Steps, 8);
    TestEqual(TEXT("exactly the configured depth (before: 40.25 cm)"), Rest - Last, double(ei::play::LimbSinkDepth * 100.0f), 0.01);
    return !HasAnyErrors();
}

// AUD-a80d06d: the limb's body was one box along the world axes round the parts' world bounds, so a turned, tilted or
// bent limb rested on the box's empty corners, floating above the ground. Each part now has its own mesh box oriented
// with it (the first the root, the others welded to it): a bent two-section limb, its upper part turned 45 degrees and
// tilted 30, its lower part bent off at 90 degrees.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISeveredLimbBoxTest, "CursedLands.Campaign.Combat.SeveredLimbBoxHugsParts",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISeveredLimbBoxTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
    if (!TestNotNull(TEXT("the engine's 1 m cube"), Cube)) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AActor* Body = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Spawn);
    if (!TestNotNull(TEXT("a body"), Body)) return false;
    const auto MakePart = [&](const FTransform& Pose) {
        UStaticMeshComponent* Part = NewObject<UStaticMeshComponent>(Body);
        if (!Body->GetRootComponent()) Body->SetRootComponent(Part);
        Part->SetStaticMesh(Cube);
        Part->RegisterComponent();
        Part->SetWorldTransform(Pose);
        return Part;
    };
    const FTransform Upper(FRotator(30.0, 45.0, 0.0), FVector(200.0, -100.0, 300.0), FVector(0.2, 0.2, 0.8));
    const FTransform Lower(FRotator(30.0, 45.0, 90.0), FVector(200.0, -100.0, 250.0), FVector(0.15, 0.15, 0.6));
    UStaticMeshComponent* UpperPart = MakePart(Upper);
    UStaticMeshComponent* LowerPart = MakePart(Lower);
    AEISeveredLimb* Limb = World->SpawnActor<AEISeveredLimb>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestNotNull(TEXT("a severed limb"), Limb)) return false;
    Limb->Launch({UpperPart, LowerPart}, FVector::ZeroVector, 0.0f);
    TArray<UBoxComponent*> Boxes;
    Limb->GetComponents(Boxes);
    if (!TestEqual(TEXT("one box per part (before: one box round both)"), Boxes.Num(), 2)) return false;
    const FVector Extent = Limb->Box->GetUnscaledBoxExtent();
    // The upper part's own box: 10 x 10 x 40 cm half extents (before: the world bounds round both parts).
    TestTrue(FString::Printf(TEXT("the root box is the upper part's own (%s)"), *Extent.ToString()),
        Extent.Equals(FVector(10.0, 10.0, 40.0), 0.5));
    TestTrue(TEXT("oriented with the upper part"), Limb->GetActorQuat().Equals(Upper.GetRotation(), 1e-4));
    TestTrue(TEXT("centred on the upper part"), Limb->GetActorLocation().Equals(Upper.GetLocation(), 0.5));
    const UBoxComponent* Second = Boxes[0] == Limb->Box ? Boxes[1] : Boxes[0];
    TestTrue(FString::Printf(TEXT("the lower part's own box (%s)"), *Second->GetUnscaledBoxExtent().ToString()),
        Second->GetUnscaledBoxExtent().Equals(FVector(7.5, 7.5, 30.0), 0.5));
    TestTrue(TEXT("oriented with the lower part"), Second->GetComponentQuat().Equals(Lower.GetRotation(), 1e-4));
    TestTrue(TEXT("centred on the lower part"), Second->GetComponentLocation().Equals(Lower.GetLocation(), 0.5));
    TestTrue(TEXT("attached to the root, so it welds to the body"), Second->GetAttachParent() == Limb->Box);
    TestTrue(TEXT("a shape that auto-welds (ShapeComponent default)"), Second->BodyInstance.bAutoWeld);
    TestEqual(TEXT("the same collision as the root"), Second->GetCollisionProfileName(), Limb->Box->GetCollisionProfileName());
    TestEqual(TEXT("the camera passes through it too"), Second->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
    // AUD-8b8867d: nor does the root box stop the camera or a sight trace.
    TestEqual(TEXT("the camera passes through the root box"), Limb->Box->GetCollisionResponseToChannel(ECC_Camera), ECR_Ignore);
    TestEqual(TEXT("and a sight trace does"), Limb->Box->GetCollisionResponseToChannel(ECC_Visibility), ECR_Ignore);
    const double Volume = 8.0 * (Extent.X * Extent.Y * Extent.Z + 7.5 * 7.5 * 30.0);
    const double WorldBox = (UpperPart->Bounds.GetBox() + LowerPart->Bounds.GetBox()).GetVolume();
    TestTrue(FString::Printf(TEXT("tighter than the world-axis box (%.0f vs %.0f cm3)"), Volume, WorldBox), Volume < WorldBox * 0.4);
    return !HasAnyErrors();
}
#endif
