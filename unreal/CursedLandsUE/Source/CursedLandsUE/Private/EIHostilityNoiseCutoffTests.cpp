#if WITH_DEV_AUTOMATION_TESTS
// AUD-5ce4f43: the original's noise query admits d^2 < 50^2 only: a listener at exactly 50 m does not hear.
#include "EIFormats_arena_terrain.h"
#include "EIHostilitySubsystem.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHostilityNoiseCutoffTest, "CursedLands.Campaign.AI.NoiseCutoffIsStrict",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHostilityNoiseCutoffTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT { World->DestroyWorld(false); };
    auto* Net = World->GetSubsystem<UEIHostilitySubsystem>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestTrue(TEXT("hostility service and map"), Net && Map)) return false;
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value) {for (int32 I = 0; I < 4; ++I) Header[Offset + I] = uint8(Value >> (I * 8));};
    Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});
    Map->SetRelation(5, 3, 2);  // side 5 hates side 3: its units are the noise's enemies

    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    const auto Make = [&](int32 Side, const FVector& At) -> AEIUnit*
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator, Spawn);
        AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
        if (!U || !AI) return nullptr;
        AI->Possess(U);
        U->SetSide(Side);
        U->HP = U->Stats.MaxHP = 50.0f;
        U->Stats.Hearing = 100.0f;  // a hearing product far beyond 50 m
        Net->Register(U);
        return U;
    };
    AEIUnit* Source = Make(3, FVector(0, 0, 100));
    AEIUnit* Inside = Make(5, FVector(4999, 0, 100));   // 49.99 m
    AEIUnit* Exactly = Make(5, FVector(-5000, 0, 100)); // 50.00 m
    AEIUnit* Outside = Make(5, FVector(0, 5001, 100));  // 50.01 m
    if (!TestTrue(TEXT("a source and three listeners"), Source && Inside && Exactly && Outside)) return false;
    if (!TestTrue(TEXT("they hate the source"), Cast<AEIUnitAI>(Inside->GetController())->IsHostile(Source))) return false;

    const int32 Before = Net->NoiseHearers;
    Net->Noise(Source, 2.0f);
    TestEqual(TEXT("only the listener inside 50 m hears (before: the one at exactly 50 m too)"), Net->NoiseHearers - Before, 1);
    return !HasAnyErrors();
}
#endif
