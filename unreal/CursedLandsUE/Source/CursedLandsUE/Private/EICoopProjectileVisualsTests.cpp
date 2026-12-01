#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopProjectileVisuals.h"
#include "EICoopSessionPlayerController.h"
#include "EIMissile.h"
#include "EICoopGuest.h"
#include "EIFormats_coop_snapshots.h"
#include "UObject/Class.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopProjectileVisualsTest, "CursedLands.Coop.Session.WeaponProjectileVisuals",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopProjectileVisualsTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated projectile world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Client = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Ordered = World->SpawnActor<AEIMissile>();
    auto* Direct = World->SpawnActor<AEIMissile>();
    if (!TestTrue(TEXT("real session controller and physical projectiles"), Client && Ordered && Direct)) return false;

    const int32 Launched = AEIMissile::Launched, DirectLaunched = AEIMissile::DirectLaunched;
    const int32 Arrived = AEIMissile::Arrived, DirectArrived = AEIMissile::DirectArrived;
    ON_SCOPE_EXIT
    {
        AEIMissile::Launched = Launched;
        AEIMissile::DirectLaunched = DirectLaunched;
        AEIMissile::Arrived = Arrived;
        AEIMissile::DirectArrived = DirectArrived;
    };
    Ordered->Launch(nullptr, nullptr, true, {});
    Direct->LaunchDirect(nullptr, FVector::ForwardVector, {}, 3000.0f);
    EICoopProjectileVisuals::FAuthority Host;
    Host.Capture(*World, 1.0);
    TArray<EICoopProjectileVisuals::FPose> Initial;
    if (!TestTrue(TEXT("authority captures both live launch types"), EICoopProjectileVisuals::Decode(Host.Encode(4, 10), Initial) && Initial.Num() == 2)) return false;
    const auto* DirectRow = Initial.FindByPredicate([](const auto& Row) { return Row.bDirect; });
    if (!TestNotNull(TEXT("free-aim shot is distinguished"), DirectRow)) return false;
    const int64 DirectId = DirectRow->Id;

    const FVector Mid(1120, 18, 123);
    const FRotator Flight(12, 20, 31);
    Direct->SetActorLocationAndRotation(Mid, Flight);
    Host.Capture(*World, 1.06);
    Client->PendingGameplay.Epoch = 4;
    Client->PendingGameplay.Baseline = 10;
    const FEICoopGuestEvent Midflight = Host.Encode(4, 10);
    const UFunction* SnapshotRpc=Client->FindFunction(TEXT("ClientVisualSnapshot"));
    TestTrue(TEXT("replaceable snapshots use an unreliable client RPC"),SnapshotRpc &&
        SnapshotRpc->HasAnyFunctionFlags(FUNC_NetClient) && !SnapshotRpc->HasAnyFunctionFlags(FUNC_NetReliable));
    const auto Packed=EICoopGuest::Pack(Midflight);
    TestTrue(TEXT("actual projectile snapshot is bounded"),!Packed.IsEmpty() && Packed.Num()<=int32(ei::coop::VisualSnapshotSend::MaxDocument));
    ei::coop::VisualSnapshotReceive Receive;std::vector<uint8_t> Complete;
    const int32 Chunk=int32(ei::coop::VisualSnapshotSend::Chunk);
    for(int32 At=((Packed.Num()-1)/Chunk)*Chunk;At>=0;At-=Chunk) {
        const bool Ready=Receive.accept(4,10,1,Packed.Num(),At,Packed.GetData()+At,FMath::Min(Chunk,Packed.Num()-At),Complete);
        TestEqual(TEXT("compressed state applies only after the last missing chunk"),Ready,At==0);
    }
    TArray<uint8> Joined;Joined.Append(Complete.data(),int32(Complete.size()));
    FEICoopGuestEvent Decoded;
    if(!TestTrue(TEXT("native visual payload survives bounded reassembly"),EICoopGuest::Unpack(Decoded,Joined)))return false;
    Client->ApplyProjectileVisuals(Decoded);
    TestEqual(TEXT("late baseline installs both active arrows"), Client->ProjectileVisuals.Num(), 2);
    auto* Visual = Client->ProjectileVisuals.FindRef(DirectId).Get();
    if (!TestNotNull(TEXT("client visual retains the authoritative ID"), Visual)) return false;
    TestTrue(TEXT("late baseline starts at the current authority transform"),
        Visual->GetActorLocation().Equals(Mid) && Visual->GetActorRotation().Equals(Flight));
    TestTrue(TEXT("visible mesh has no collision or actor simulation"),
        Visual->Shaft && Visual->Shaft->GetStaticMesh() && Visual->IsReplicaVisual() && Visual->IsDirectShot()
        && !Visual->GetActorEnableCollision() && !Visual->IsActorTickEnabled());
    Visual->Tick(1.0f);
    TestFalse(TEXT("manually invoking tick cannot run contact or expiry on the replica"), Visual->IsActorBeingDestroyed());
    TestEqual(TEXT("guest visuals never increment authoritative launch counters"), AEIMissile::Launched, Launched + 2);
    TestEqual(TEXT("guest visuals never increment authoritative arrival counters"), AEIMissile::Arrived, Arrived);

    const FVector Later(1650, 31, 190);
    Direct->SetActorLocation(Later);
    Host.Capture(*World, 1.12);
    Client->PendingGameplay.Baseline = 11;
    Client->ApplyProjectileVisuals(Host.Encode(4, 10));
    TestTrue(TEXT("old baseline cannot move the visual"), Visual->GetActorLocation().Equals(Mid));
    const FEICoopGuestEvent Rebaseline = Host.Encode(4, 11);
    Client->ApplyProjectileVisuals(Rebaseline);
    TestTrue(TEXT("same-world rebaseline moves the original visual in place"),
        Client->ProjectileVisuals.FindRef(DirectId).Get() == Visual && Visual->GetActorLocation().Equals(Later));

    FEICoopGuestEvent Corrupt = Rebaseline;
    ++Corrupt.Entities[1];
    Corrupt.Hours[0] = std::numeric_limits<float>::quiet_NaN();
    Client->ApplyProjectileVisuals(Corrupt);
    TestEqual(TEXT("invalid payload cannot advance the revision"), Client->ProjectileVisualRevision, Rebaseline.Entities[1]);
    Corrupt = Rebaseline;
    Corrupt.Entities[3] = Corrupt.Entities[2];
    TArray<EICoopProjectileVisuals::FPose> Discard;
    TestFalse(TEXT("duplicate visual IDs are rejected"), EICoopProjectileVisuals::Decode(Corrupt, Discard));
    Corrupt.Slots.SetNum(EICoopProjectileVisuals::MaxVisuals + 1);
    TestFalse(TEXT("oversized frames are rejected"), EICoopProjectileVisuals::Decode(Corrupt, Discard));

    Ordered->Destroy();
    Direct->Destroy();
    Host.Capture(*World, 1.18);
    Client->ApplyProjectileVisuals(Host.Encode(4, 11));
    TestTrue(TEXT("the authority removing both arrows clears both visuals"), Client->ProjectileVisuals.IsEmpty());
    TestTrue(TEXT("the removed visual is destroyed"), Visual->IsActorBeingDestroyed());
    Client->ApplyProjectileVisuals(Rebaseline);
    TestTrue(TEXT("a stale in-flight frame cannot resurrect a finished shot"), Client->ProjectileVisuals.IsEmpty());
    Client->ResetProjectileVisuals();
    Client->PendingGameplay.Epoch = 5;
    Client->ApplyProjectileVisuals(Rebaseline);
    TestTrue(TEXT("a new world rejects a previous epoch's active shots"), Client->ProjectileVisuals.IsEmpty());
    return true;
}
#endif
