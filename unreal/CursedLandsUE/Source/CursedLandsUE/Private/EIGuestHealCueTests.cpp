#if WITH_DEV_AUTOMATION_TESTS
// CL-138: a co-op guest saw no healing. The host's spell cue reached the guest, whose world has replicas, not units;
// the shared CastFx then spawned the heal (0x2006) at a bare point, and sp_healing emits nothing without a carrier.
// The cue now carries the effect on the healed replica, as the host carries it on the unit.
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "EIGameData.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestHealCueTest, "CursedLands.Coop.Replica.HealCueOnReplica",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuestHealCueTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated guest world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    AEIParticles* Fx = World->SpawnActor<AEIParticles>();
    const FVector At(1000.0, -2000.0, 0.0);
    AEICoopReplica* Healed = World->SpawnActor<AEICoopReplica>(At, FRotator::ZeroRotator);
    AEICoopReplica* Far = World->SpawnActor<AEICoopReplica>(At + FVector(5000.0, 0.0, 0.0), FRotator::ZeroRotator);
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (!TestTrue(TEXT("particles, replicas and spells"), Fx && Healed && Far && Spells && Healed->GetRootComponent())) return false;

    const auto Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
    auto* Native = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("authority body for a real baseline"), Native)) return false;
    Native->Stats = Stats;
    Native->HP = Stats.MaxHP;
    Native->Prototype = TEXT("Human Hero");
    Native->bPlayerUnit = true;
    const auto Admit = [&](AEICoopReplica* Replica, int64 Entity)
    {
        FEICoopSpawn Spawn;
        Spawn.View = EICoopViewWire::Capture(*Native, Entity, 1);
        Spawn.View.Look.Template = Stats.Figure;
        Spawn.Motion = EICoopViewWire::CaptureMotion(*Native, Entity, 1);
        Spawn.Motion.Feet = Replica->GetActorLocation();
        return Replica->Initialize(Spawn) && Replica->ReadView() && Replica->ReadView()->alive;
    };
    if (!TestTrue(TEXT("caster and recipient receive a live baseline"), Admit(Healed, 50) && Admit(Far, 51))) return false;
    Spells->PresentCue(TEXT("healing"), UEISpellSubsystem::CastStartCue,
        Far->GetActorLocation(), Far->GetActorLocation(), At, {}, Far, Healed, 12);
    for (int32 I = 0; I < 3; ++I) Fx->Tick(AEIParticles::TickSeconds);
    ei::Vec3 Centre;
    TestTrue(TEXT("guest sees the healing wind-up at the caster's feet"), Fx->LastOrderMarkAt(0x202e, Centre)
        && FVector::Dist(EIUnreal::ToUnreal(Centre), Far->GetActorLocation()) < 2.0f);
    // The host's cue names the healed body (its entity id, resolved by the guest to this replica); the cast point is
    // 3 m away, as a moving target's replica can be, and the body is still the one healed.
    Spells->PresentCue(TEXT("healing"), 1, At + FVector(300.0, 0.0, 0.0), At + FVector(300.0, 0.0, 100.0), At + FVector(300.0, 0.0, 0.0),
        TArray<AActor*>{Healed});
    for (int32 I = 0; I < 12; ++I) Fx->Tick(AEIParticles::TickSeconds);
    TestTrue(TEXT("the healed replica carries visible healing particles"), Fx->AttachedVisibleParticles(0x2006, Healed->GetRootComponent()) > 0);
    TestTrue(TEXT("the impact starts at the recipient's feet despite the displaced cast point"), Fx->LastOrderMarkAt(0x2006, Centre)
        && FVector::Dist(EIUnreal::ToUnreal(Centre), Healed->GetActorLocation()) < 2.0f);
    TestEqual(TEXT("a replica far from the heal gets none"), Fx->AttachedVisibleParticles(0x2006, Far->GetRootComponent()), 0);
    return !HasAnyErrors();
}
#endif
