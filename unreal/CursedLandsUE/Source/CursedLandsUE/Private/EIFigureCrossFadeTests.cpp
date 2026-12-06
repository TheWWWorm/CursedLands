#if WITH_DEV_AUTOMATION_TESTS
// AUD-2776ce1: a cross-fade composed both clips' poses and then lerped each part's position on its own, so a part
// attached to a turning parent came closer to it half way (a 1 m link at a 90 degree turn: 0.707 m). The parts' keys
// now blend and then compose through the hierarchy (ei::anim::poseBlend), as the remake's player blends the keys.
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureCrossFadeTest, "CursedLands.Figure.CrossFadeKeepsAttachments",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

namespace
{
TArray<FTransform> PartPose(UEIFigureComponent& F)
{
    TArray<FTransform> Out;
    for (const UStaticMeshComponent* Part : F.Parts()) Out.Add(Part ? Part->GetRelativeTransform() : FTransform::Identity);
    return Out;
}

// Part J's place in part I's frame: what a rigid link (a part and its parent) keeps in every pose.
FVector Offset(const TArray<FTransform>& Pose, int32 I, int32 J)
{
    return Pose[I].GetRotation().UnrotateVector(Pose[J].GetLocation() - Pose[I].GetLocation());
}
}  // namespace

bool FEIFigureCrossFadeTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("a human prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0.0, 0.0, 100.0), FRotator::ZeroRotator);
    if (!TestNotNull(TEXT("a hero"), Unit)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    FEIUnitSpawn Look;
    Look.Prototype = Unit->Prototype;
    Look.Template = Stats.Figure;
    Look.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("its figure"), Unit->SetupGear(Look) && Unit->Figure)) return false;
    UEIFigureComponent* F = Unit->Figure;

    // Two clips far apart, each 0.5 s in: the standing idle and the death.
    const FString Idle = F->CurrentClip(), Death = Unit->PickActionClip(TEXT("death"));
    if (!TestTrue(TEXT("an idle and a death clip"), !Idle.IsEmpty() && !Death.IsEmpty() && Idle != Death && F->HasClip(Death)))
        return false;
    F->Resume(Idle, 1.0f, 0.5f);
    const TArray<FTransform> A = PartPose(*F);
    F->Resume(Death, 1.0f, 0.5f);
    const TArray<FTransform> B = PartPose(*F);
    // From the idle into the death with a 1 s fade, 0.5 s on: both clips 0.5 s in, each weighing half.
    F->Play(Idle, 1.0f, 0.0f, true);
    F->Play(Death, 1.0f, 1.0f, true);
    F->TickComponent(0.5f, LEVELTICK_All, nullptr);
    if (!TestEqual(TEXT("the death is 0.5 s in"), F->ClipTime(), 0.5f)) return false;
    const TArray<FTransform> Mid = PartPose(*F);
    if (!TestTrue(TEXT("every pose has every part"), A.Num() > 2 && A.Num() == B.Num() && A.Num() == Mid.Num())) return false;

    // The rigid links: part pairs whose offset is the same in both clips (a part and its parent, and any chain the two
    // clips hold alike). A blend of the keys keeps each link's length; a blend of the composed positions shortened
    // the links whose parent turned between the clips.
    int32 Links = 0, Turned = 0;
    double Worst = 0.0;
    FString WorstPair;
    for (int32 I = 0; I < A.Num(); ++I)
        for (int32 J = 0; J < A.Num(); ++J)
        {
            if (I == J) continue;
            const FVector LA = Offset(A, I, J), LB = Offset(B, I, J);
            if (LA.Size() < 5.0 || !LA.Equals(LB, 0.01)) continue;
            ++Links;
            const FVector WA = A[J].GetLocation() - A[I].GetLocation(), WB = B[J].GetLocation() - B[I].GetLocation();
            Turned += FVector::Dist(WA, WB) > 0.5 * LA.Size() ? 1 : 0;
            const double Error = FMath::Abs(FVector::Dist(Mid[I].GetLocation(), Mid[J].GetLocation()) - LA.Size());
            if (Error > Worst) { Worst = Error; WorstPair = FString::Printf(TEXT("%d-%d (%.1f cm)"), I, J, LA.Size()); }
        }
    AddInfo(FString::Printf(TEXT("links %d, turned %d, worst length change half way %.3f cm at %s"), Links, Turned, Worst, *WorstPair));
    TestTrue(TEXT("the clips turn some links far (the case a position blend shortens)"), Turned > 0);
    TestTrue(TEXT("half way through the fade every link keeps its length"), Worst < 0.05);
    return !HasAnyErrors();
}
#endif
