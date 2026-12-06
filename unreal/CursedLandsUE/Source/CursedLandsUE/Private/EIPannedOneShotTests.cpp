#if WITH_DEV_AUTOMATION_TESTS
// AUD-4707db2: Unreal plays the original's 2D sounds as a spatialized source 1 m from the listener (PanPoint). An
// ambient bed is moved as the listener moves, but a randomized MOB one-shot kept its first world point for the whole
// sample: a pan of 50 put it 50 cm to one side, and moving the listener 1 m along that axis put it on the other side.
// Godot and the original pass a stereo pan with no world position. A panned one-shot now follows the listener while
// it plays (FollowPannedOneShots, run by every listener update). This places one, moves and turns the listener.
#include "EIAudioSubsystem.h"
#include "Components/AudioComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPannedOneShotTest, "CursedLands.Campaign.Audio.PannedOneShotKeepsItsSide",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIPannedOneShotTest::RunTest(const FString& Parameters)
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
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("the audio"), Audio)) return false;

    // A playing one-shot at pan 50 (the original's left of the view), as Play2DPanned starts it.
    AActor* Holder = World->SpawnActor<AActor>();
    UAudioComponent* Sound = NewObject<UAudioComponent>(Holder);
    Sound->RegisterComponent();
    Audio->ListenerAt = FVector(1000.0, 2000.0, 300.0);
    Audio->ListenerForward = FVector(1.0, 0.0, 0.0);
    Audio->ListenerRight = FVector(0.0, 1.0, 0.0);
    Sound->SetWorldLocation(Audio->PanPoint(50.0f));
    Audio->PannedOneShots.Add({Sound, 50.0f});
    const auto Side = [&] { return FVector::DotProduct(Sound->GetComponentLocation() - Audio->ListenerAt, Audio->ListenerRight); };
    const double First = Side();
    TestTrue(TEXT("pan 50 is half a metre to one side"), FMath::IsNearlyEqual(FMath::Abs(First), 50.0, 0.5));

    // The listener moves 1 m towards the sound's side: before, the sound stayed and was then 50 cm on the other side.
    Audio->ListenerAt += Audio->ListenerRight * FMath::Sign(First) * 100.0;
    Audio->FollowPannedOneShots();
    TestEqual(TEXT("after the move it is on the same side, as far"), Side(), First, 0.5);
    // The view turns half round: the pan is still to the view's same side.
    Audio->ListenerForward = -Audio->ListenerForward;
    Audio->ListenerRight = -Audio->ListenerRight;
    Audio->FollowPannedOneShots();
    TestEqual(TEXT("after a turn it keeps the view's side"), Side(), First, 0.5);
    TestEqual(TEXT("one metre from the listener"), FVector::Dist(Sound->GetComponentLocation(), Audio->ListenerAt), 100.0, 0.5);

    // A finished one-shot (destroyed) leaves the list.
    Sound->DestroyComponent();
    Audio->FollowPannedOneShots();
    TestEqual(TEXT("a finished sound is dropped"), Audio->PannedOneShots.Num(), 0);
    return !HasAnyErrors();
}
#endif
