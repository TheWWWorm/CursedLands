#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopReplica.h"
#include "EIFigureComponent.h"
#include "EIFlyingNumber.h"
#include "EIGameData.h"
#include "EIHitFeedback.h"
#include "EIParticles.h"
#include "EIUnit.h"
#include "EICoopViewWire.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-326: a hit's number, electrical spark and blood had a host copy (AEIUnit::TakeDamage, SprayBlood: the spark on
// the capsule, the blood on the struck bone) and a guest copy (PresentHitFeedback: both from fixed points on the
// replica's root, no fog-dip numbers). Both seats now run EIHitFeedback::Present on their own body: the number with
// its label flags, the spark (game.electrical_hit: bone 7) and the blood (PART_BONES), a late-heard hit played forward
// and dropped once its effect is over.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneHitFeedbackTest, "CursedLands.Coop.Architecture.OneHitFeedback",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneHitFeedbackTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
    auto* Replica = World->SpawnActor<AEICoopReplica>(FVector(300, 0, 0), FRotator::ZeroRotator, Spawn);
    auto* Fx = World->SpawnActor<AEIParticles>();
    if (!TestTrue(TEXT("a host unit, a guest replica and particles"), Unit && Replica && Fx && Unit->Figure && Replica->Figure)) return false;
    Unit->Prototype = TEXT("Human Hero");Unit->ApplyStats(Stats);
    FEIUnitSpawn Body;Body.Prototype = Unit->Prototype;Body.Template = Stats.Figure;Body.Complexion = Stats.Complexion;
    if (!TestTrue(TEXT("the host unit's figure"), Unit->SetupGear(Body))) return false;
    Unit->HP = Stats.MaxHP;Unit->bPlayerUnit = true;
    // The guest's body: the host unit's own record and pose on a replica (its view gives the shown radius).
    FEICoopSpawn Admit;
    Admit.View = EICoopViewWire::Capture(*Unit, 9, 1);
    Admit.View.Look.Template = Stats.Figure;
    Admit.Motion = EICoopViewWire::CaptureMotion(*Unit, 9, 1);
    Admit.Motion.Feet = Replica->GetActorLocation();
    if (!TestTrue(TEXT("the replica receives a live baseline"), Replica->Initialize(Admit) && Replica->ReadView() && Replica->Figure)) return false;

    struct FSeat { const TCHAR* Name; AActor* Body; TArray<FEIFlyingNumber>* Numbers; };
    const FSeat Seats[] = {{TEXT("host unit"), Unit, &Unit->FlyingNumbers}, {TEXT("guest replica"), Replica, &Replica->FlyingNumbers}};
    for (const FSeat& Seat : Seats)
    {
        Seat.Numbers->Reset();
        FEIHitShown Hit;
        Hit.Number = 7;Hit.Flags = 2 | 4;Hit.BloodPart = 0;Hit.BloodType = 1;Hit.BloodLoss = 0.5f;
        const int32 Before = Fx->Spawned;
        const int32 Counted = Unit->FlyingNumbersAdded;
        const double Now = World->GetRealTimeSeconds();
        TestEqual(FString::Printf(TEXT("%s: a head hit by lightning sparks and bleeds"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, Fx, nullptr), EIHitFeedback::Blood | EIHitFeedback::Spark);
        TestEqual(FString::Printf(TEXT("%s: two effects on the body"), Seat.Name), Fx->Spawned - Before, 2);
        // PAR-f91a243: the shock lights the struck figure for 4 ticks on either seat (before: sparks only).
        UEIFigureComponent* Fig = Seat.Body == Unit ? Unit->Figure.Get() : Replica->Figure.Get();
        TestTrue(FString::Printf(TEXT("%s: the shocked figure is lit"), Seat.Name), Fig->LitBy(UEIFigureComponent::LitShock));
        Fig->AdvanceFlash(3.0f * AEIParticles::TickSeconds);
        TestTrue(FString::Printf(TEXT("%s: still lit after 3 ticks"), Seat.Name), Fig->LitBy(UEIFigureComponent::LitShock));
        Fig->AdvanceFlash(1.5f * AEIParticles::TickSeconds);
        TestFalse(FString::Printf(TEXT("%s: dark again after 4"), Seat.Name), Fig->LitBy(UEIFigureComponent::LitShock));
        // CL-473: a unit counts the number it shows (the report's hero_flying_numbers); TakeDamage no longer added it
        // through AddFlyingNumber, so the count stayed 0.
        if (Seat.Body == Unit) TestEqual(TEXT("host unit: the shown number is counted"), Unit->FlyingNumbersAdded, Counted + 1);
        if (TestEqual(FString::Printf(TEXT("%s: one number"), Seat.Name), Seat.Numbers->Num(), 1))
        {
            TestEqual(FString::Printf(TEXT("%s: the number"), Seat.Name), (*Seat.Numbers)[0].Number, 7);
            TestEqual(FString::Printf(TEXT("%s: CRITICAL, the spark bit is not a label"), Seat.Name), int32((*Seat.Numbers)[0].Flags), 2);
        }
        // Heard 0.45 s late (8 ticks): the spark's 7 are over, the spray's 11 are not; the number starts when it was.
        Hit.AgeSeconds = 0.45f;
        TestEqual(FString::Printf(TEXT("%s: a late hit only bleeds"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, Fx, nullptr), int32(EIHitFeedback::Blood));
        TestEqual(FString::Printf(TEXT("%s: from when it happened"), Seat.Name), Seat.Numbers->Last().Start, Now - 0.45, 1e-4);
        Hit.AgeSeconds = 0.7f;
        TestEqual(FString::Printf(TEXT("%s: a hit heard after both effects ended shows only its number"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, Fx, nullptr), 0);
        TestEqual(FString::Printf(TEXT("%s: three numbers"), Seat.Name), Seat.Numbers->Num(), 3);
        // No part lost HP: no blood (a miss or a spell on the whole body).
        Hit.AgeSeconds = 0.0f;Hit.BloodPart = INDEX_NONE;Hit.Flags = 0;
        TestEqual(FString::Printf(TEXT("%s: no part, no blood"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, Fx, nullptr), 0);
        // CL-473: an online arena guest's replay of the host's number: no particles of its own (they come as the
        // host's fx events), the number with its label flags only.
        Hit.Flags = 2 | 4;Hit.BloodPart = 0;
        const int32 Quiet = Fx->Spawned;
        TestEqual(FString::Printf(TEXT("%s: the arena replay makes no particles"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, nullptr, nullptr), 0);
        TestEqual(FString::Printf(TEXT("%s: none"), Seat.Name), Fx->Spawned, Quiet);
        // CL-985: the flash is the figure's own, no particle: the arena guest's fighter lights up too.
        TestTrue(FString::Printf(TEXT("%s: the arena replay lights the figure"), Seat.Name), Fig->LitBy(UEIFigureComponent::LitShock));
        Fig->AdvanceFlash(1.0f);
        TestEqual(FString::Printf(TEXT("%s: its number's label flags"), Seat.Name), int32(Seat.Numbers->Last().Flags), 2);

        // CL-506: a body this seat cannot see (the host's fog, a guest's hidden replica) gets no number, spark or spray,
        // one rule on both seats. Before: the host showed both, a guest got nothing at all (not even the sound).
        if (Seat.Body == Unit) Unit->bFogged = true; else Replica->SetActorHiddenInGame(true);
        const int32 Unseen = Fx->Spawned, UnseenNumbers = Seat.Numbers->Num();
        Hit.AgeSeconds = 0.0f;
        TestEqual(FString::Printf(TEXT("%s: unseen, nothing shown"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, Fx, nullptr), 0);
        TestEqual(FString::Printf(TEXT("%s: unseen, no particles"), Seat.Name), Fx->Spawned, Unseen);
        TestEqual(FString::Printf(TEXT("%s: unseen, no number"), Seat.Name), Seat.Numbers->Num(), UnseenNumbers);
        TestFalse(FString::Printf(TEXT("%s: unseen, the blood alone shows no spray"), Seat.Name),
            EIHitFeedback::PresentBlood(*Seat.Body, Hit, Fx, nullptr));
        if (Seat.Body == Unit) Unit->bFogged = false; else Replica->SetActorHiddenInGame(false);
        TestEqual(FString::Printf(TEXT("%s: seen again, it shows"), Seat.Name),
            EIHitFeedback::Present(*Seat.Body, Hit, *Seat.Numbers, Fx, nullptr), EIHitFeedback::Blood | EIHitFeedback::Spark);
    }
    return !HasAnyErrors();
}
#endif
