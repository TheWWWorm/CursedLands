#if WITH_DEV_AUTOMATION_TESTS
// CL-554: on a co-op guest the heal rose from under the ground or showed as a speck at the legs, and the cast's
// wind-up circled the feet. The effects a body carries are sized from the body (ParticleFx carrier_size: its centre
// above the carrier point, half its diagonal, its height). Both seats read it from the actor's colliding bounds:
// a host unit's capsule, but a guest's replica has no collision, so its box was empty: the centre at the map's
// zero height, 10 cm wide and tall. One body box (EIUnitView::BodyBox) now serves both: a host unit and a replica
// of the same hero, standing 5 m up, size the heal (0x2006), the wind-up (0x202e) and lasting effects (fire protection 0x2017,
// regeneration 0x2048) alike, and a missile aims at the replica's middle, not the map's origin.
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIUnrealConvert.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestCarrierGeometryTest, "CursedLands.Coop.Replica.CarriedFxFitTheBody",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuestCarrierGeometryTest::RunTest(const FString& Parameters)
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
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FEIUnitStats Stats = Game->GetSubsystem<UEIGameDataSubsystem>()->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("the hero's figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    AEIParticles* Fx = World->SpawnActor<AEIParticles>();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    // Both bodies stand 5 m up: an empty box put the replica's effects at the map's zero height, under its feet.
    const double Ground = 500.0;
    AEIUnit* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, Ground + 100.0), FRotator::ZeroRotator, Spawn);
    AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>(FVector(600, 0, Ground), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("particles, a host unit and a guest replica"), Fx && Unit && Replica && Unit->Figure && Replica->Figure)) return false;
    Unit->Prototype = TEXT("Human Hero");
    Unit->ApplyStats(Stats);
    Unit->HP = Stats.MaxHP;
    Unit->bPlayerUnit = true;
    FEIUnitSpawn Body;
    Body.Prototype = Unit->Prototype;
    Body.Template = Stats.Figure;
    Body.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the host unit's figure"), Unit->SetupGear(Body))) return false;
    // The host's capsule settles on the ground: its feet at 5 m.
    Unit->SetActorLocation(FVector(0, 0, Ground + Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()));
    FEICoopSpawn Admit;
    Admit.View = EICoopViewWire::Capture(*Unit, 70, 1);
    Admit.View.Look.Template = Stats.Figure;
    Admit.Motion = EICoopViewWire::CaptureMotion(*Unit, 70, 1);
    Admit.Motion.Feet = Replica->GetActorLocation();
    if (!TestTrue(TEXT("the replica admitted with the hero's look"), Replica->Initialize(Admit) && Replica->ReadView())) return false;
    // Initialize builds the replica's figure from the look the host sent.
    TestEqual(TEXT("the same shown height"), Replica->VisualHalfHeight(), Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight(), 0.01f);
    TestEqual(TEXT("the unit's feet at 5 m"), Unit->FeetLocation().Z, Ground, 0.5);

    // The one body box: the replica's is the unit's capsule moved to its feet.
    FVector UnitCentre, UnitExtent, ReplicaCentre, ReplicaExtent;
    EIUnitView::BodyBox(Unit, UnitCentre, UnitExtent);
    EIUnitView::BodyBox(Replica, ReplicaCentre, ReplicaExtent);
    TestTrue(TEXT("the unit's box is its capsule"), UnitExtent.Equals(FVector(Unit->GetCapsuleComponent()->GetScaledCapsuleRadius(),
        Unit->GetCapsuleComponent()->GetScaledCapsuleRadius(), Unit->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()), 0.01));
    TestTrue(TEXT("the replica's box is as large (before: empty)"), ReplicaExtent.Equals(UnitExtent, 0.01));
    TestEqual(TEXT("its centre as high over its feet"), ReplicaCentre.Z - Replica->GetActorLocation().Z, UnitCentre.Z - Unit->FeetLocation().Z, 0.5);

    // The effects each seat carries: the same size data on both bodies.
    const auto Carried = [&](int32 Type, AActor* Carrier) -> const AEIParticles::FEffect*
    {
        const int32 Before = Fx->Effects.Num();
        if (!Fx->SpawnOnOwn(Type, Carrier, 1.0f, 60) || Fx->Effects.Num() != Before + 1) return nullptr;
        return &Fx->Effects.Last();
    };
    for (const int32 Type : {0x2006, 0x202e, 0x2017, 0x2048})
    {
        const FString Name = FString::Printf(TEXT("0x%x"), Type);
        const AEIParticles::FEffect* OnUnit = Carried(Type, Unit);
        if (!TestNotNull(*(Name + TEXT(" on the host unit")), OnUnit)) continue;
        const ei::fx::Emitter Host = OnUnit->Emitter;
        const AEIParticles::FEffect* OnReplica = Carried(Type, Replica);
        if (!TestNotNull(*(Name + TEXT(" on the guest replica")), OnReplica)) continue;
        const ei::fx::Emitter& Guest = OnReplica->Emitter;
        TestTrue(*(Name + TEXT(": the host's body is a man's")), Host.carrierHeight > 1.0f && Host.carrierRadius > 0.5f);
        // The heal and the wind-up are carried at the feet: the centre about 0.9 m above them.
        if (Type == 0x2006 || Type == 0x202e) TestTrue(*(Name + TEXT(": its centre above the feet")), Host.carrierCentre > 0.5f);
        TestEqual(*(Name + TEXT(": the same centre over the carrier point (before: minus 5 m)")), Guest.carrierCentre, Host.carrierCentre, 0.01f);
        TestEqual(*(Name + TEXT(": the same radius (before: 0.1 m)")), Guest.carrierRadius, Host.carrierRadius, 0.01f);
        TestEqual(*(Name + TEXT(": the same height (before: 0.1 m)")), Guest.carrierHeight, Host.carrierHeight, 0.01f);
    }
    // The particles rise on the replica as on the unit: after a second the heal's reach above the feet is alike.
    for (int32 I = 0; I < 18; ++I) Fx->Tick(AEIParticles::TickSeconds);
    TestTrue(TEXT("the replica carries visible healing particles"), Fx->AttachedVisibleParticles(0x2006, Replica->GetRootComponent()) > 0);

    // A missile aimed at the replica flies to its middle, not the map's origin.
    FVector Middle, Extent;
    EIUnitView::BodyBox(Replica, Middle, Extent);
    TestTrue(TEXT("the replica's middle is on its body"), FVector::Dist(Middle, Replica->GetActorLocation()) < 200.0
        && Middle.Z > Replica->GetActorLocation().Z + 50.0);

    // CL-573: a toad's acid ray at the guest's hero, presented from the host's cue: the missile homes on the replica's
    // middle and lands there. Before, it flew past the hero towards the map's origin (5 m under the caster here).
    UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
    if (TestNotNull(TEXT("the spells subsystem"), Spells))
    {
        const FVector From = Unit->GetActorLocation();
        const int32 Flights = Spells->FxFlights, Landed = Spells->FxFlightsLanded;
        Spells->PresentCue(TEXT("acid_ray"), 1, Unit->FeetLocation(), From, Replica->GetActorLocation(), {}, Unit, Replica);
        TestEqual(TEXT("the acid ray's flight starts at the cue"), Spells->FxFlights, Flights + 1);
        FVector Last = From;
        for (int32 I = 0; I < 400 && Spells->FxFlightsLanded == Landed; ++I)
        {
            // The flight's particles as the flight places them (AEIParticles::PlaceEffect).
            for (const AEIParticles::FEffect& E : Fx->Effects)
                if (E.Emitter.type == 0x2012) Last = EIUnreal::ToUnreal(E.At);
            Spells->PresentationTick(ei::play::LogicTick);
        }
        TestEqual(TEXT("the acid ray lands"), Spells->FxFlightsLanded, Landed + 1);
        TestTrue(*FString::Printf(TEXT("its last flight point is at the replica's middle (%s; middle %s)"), *Last.ToString(), *Middle.ToString()),
            FVector::Dist(Last, Middle) < 120.0);

        // ONE-1a21d9d: a lasting effect is carried on the same bone point on both seats, and a joiner's replay starts
        // warm. Before, a replica's followed its root with no bone and no prewarm: the glow stood at its feet.
        for (const TCHAR* Code : {TEXT("prot_fire"), TEXT("regeneration"), TEXT("silence"), TEXT("eagle_sight"), TEXT("speed")})
        {
            const int32 Type = ei::spells::magicFxType(TCHAR_TO_UTF8(Code));
            const auto Shown = [&](AActor* Carrier, int32& OutWarm) -> const AEIParticles::FEffect*
            {
                const int32 Warm = Fx->PrewarmUpdates;
                Spells->PresentMagicFx(Carrier, Code, 20.0f, 1.0f, true, false, false);
                OutWarm = Fx->PrewarmUpdates - Warm;
                const AEIParticles::FEffect* Newest = nullptr;  // the bodies may still carry one from above
                for (const AEIParticles::FEffect& E : Fx->Effects)
                    if (E.Emitter.type == Type && E.Carrier.Get() == Carrier && E.StopTick > Fx->Ticks + 200) Newest = &E;
                return Newest;
            };
            int32 HostWarm = 0, GuestWarm = 0;
            const AEIParticles::FEffect* OnUnit = Shown(Unit, HostWarm);
            if (!TestNotNull(*FString::Printf(TEXT("%s on the host unit"), Code), OnUnit)) continue;
            const int32 Bone = OnUnit->Emitter.bone;
            const double Above = EIUnreal::ToUnreal(OnUnit->At).Z - Unit->FeetLocation().Z;
            const AEIParticles::FEffect* OnReplica = Shown(Replica, GuestWarm);
            if (!TestNotNull(*FString::Printf(TEXT("%s is carried by the guest's replica (before: it followed its root)"), Code), OnReplica)) continue;
            TestEqual(*FString::Printf(TEXT("%s: on the same bone"), Code), OnReplica->Emitter.bone, Bone);
            TestEqual(*FString::Printf(TEXT("%s: as high above the feet"), Code), EIUnreal::ToUnreal(OnReplica->At).Z - Replica->GetActorLocation().Z, Above, 25.0);
            TestTrue(*FString::Printf(TEXT("%s: the replay is warmed alike (%d, %d; before: none on the replica)"), Code, HostWarm, GuestWarm),
                HostWarm == 30 && GuestWarm == 30);
        }
    }
    return !HasAnyErrors();
}
#endif
