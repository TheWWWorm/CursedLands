#if WITH_DEV_AUTOMATION_TESTS
// AUD-6b7d526: a save kept a script particle source's creation command and its whole MoveParticleSource, so a load
// put the source back at its creation point and started the move again (a trap's fireball saved mid-flight reached
// its impact point late). The original keeps the move's progress on the live source; a save now keeps the point the
// source reached and the ticks its move has left (ei::scriptworldfx::settleMotion).
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIParticleMoveSaveTest, "CursedLands.Campaign.Fx.SavedMoveProgress",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIParticleMoveSaveTest::RunTest(const FString& Parameters)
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
    AEIParticles* Fx = AEIParticles::Find(World);
    if (!Fx) Fx = World->SpawnActor<AEIParticles>();
    AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
    UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("particles, a map and the script"), Fx && Map && Script)) return false;

    // The script's commands: a fireball at (10, 10, 1) sent to (22, 10, 1) in 12 ticks (the builtins run them).
    const auto Num = [](float N) { FEIScriptValue V; V.Kind = 1; V.Num = N; return V; };
    TArray<FEISavedScriptFxCommand> Made;
    {
        FEISavedScriptFxCommand& C = Made.AddDefaulted_GetRef();
        C.Name = TEXT("CreateParticleSource"); C.Id = 5;
        C.Args = {Num(5), Num(10), Num(10), Num(1), Num(1)};
        FEIScriptValue Name; Name.Kind = 2; Name.Str = TEXT("fireball"); C.Args.Add(Name);
        FEISavedScriptFxCommand& M = Made.AddDefaulted_GetRef();
        M.Name = TEXT("MoveParticleSource"); M.Id = 5;
        M.Args = {Num(5), Num(22), Num(10), Num(1), Num(12)};
    }
    if (!TestTrue(TEXT("the commands run"), Script->ApplyReplicaWorldFx(Made, Map))) return false;
    const auto Motion = [&](ei::Vec3& At, int32& Left)
    {
        const int32* Id = Script->ParticleSources.Find(5);
        return Id && Fx->EffectMotion(*Id, At, Left);
    };
    ei::Vec3 At;
    int32 Left = 0;
    if (!TestTrue(TEXT("the source moves"), Motion(At, Left) && Left == 12)) return false;

    // Five ticks of the flight, then a save.
    const int32 Steps = Fx->ScriptMoveSteps;
    for (int32 I = 0; I < 50 && Fx->ScriptMoveSteps - Steps < 5; ++I) static_cast<AActor*>(Fx)->Tick(0.055f);
    ei::Vec3 Saved;
    int32 SavedLeft = 0;
    if (!TestTrue(TEXT("part way"), Motion(Saved, SavedLeft) && SavedLeft == 7 && Saved.x > 14.0f)) return false;
    // A guest's copy keeps the commands as they were made (its replica steps compare them).
    TArray<FEISavedScriptFxCommand> Guest;
    Script->WorldFxRecords(Guest);
    TestTrue(TEXT("the guest's records are the script's"), Guest.Num() == 2 && Guest[0].Args[1].Num == 10.0f && Guest[1].Args[4].Num == 12.0f);
    UEISaveGame* Save = NewObject<UEISaveGame>();
    const int32 Settled = Script->MotionsSettled;
    Script->SaveThreads(*Save);
    TestEqual(TEXT("the save keeps its progress"), Script->MotionsSettled, Settled + 1);

    // The load: the source goes on from where it was (before: back at x 10 with 12 ticks).
    if (!TestTrue(TEXT("the restore"), Script->RestoreWorldFx(*Save))) return false;
    ei::Vec3 Back;
    int32 BackLeft = 0;
    if (!TestTrue(TEXT("the restored source"), Motion(Back, BackLeft))) return false;
    TestTrue(TEXT("at the point it reached"), FMath::IsNearlyEqual(Back.x, Saved.x, 0.01f) && FMath::IsNearlyEqual(Back.y, Saved.y, 0.01f));
    TestEqual(TEXT("with the ticks it had left"), BackLeft, SavedLeft);
    const int32 After = Fx->ScriptMoveSteps;
    for (int32 I = 0; I < 50 && Fx->ScriptMoveSteps - After < SavedLeft; ++I) static_cast<AActor*>(Fx)->Tick(0.055f);
    TestTrue(TEXT("and it reaches the end on time"), Motion(Back, BackLeft) && BackLeft == 0 && FMath::IsNearlyEqual(Back.x, 22.0f, 0.01f));

    return !HasAnyErrors();
}
#endif
