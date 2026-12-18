#if WITH_DEV_AUTOMATION_TESTS
// CL-970, CL-972: an online autochess guest's fighter does not simulate; the host's rows carry its body. The guest had
// its own death (another fall than the host's) and its own cut-off parts, and never showed a wound. The unit the host
// strikes and the unit a guest updates from its row now go through the same functions.
#include "EIGameData.h"
#include "EIReplicaPlayback.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "EIMapActor.h"
#include "EIFormats_ambient.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestFighterBodyTest, "CursedLands.Arena.Online.GuestFighterShowsTheHostsBody",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuestFighterBodyTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("protagonist prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    const auto Spawn = [&](const FVector& At, float Yaw) -> AEIUnit*
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto* Unit = World->SpawnActor<AEIUnit>(At, FRotator(0.f, Yaw, 0.f), Params);
        if (!Unit) return nullptr;
        Unit->Prototype = TEXT("Human Hero");
        Unit->ApplyStats(Stats);
        FEIUnitSpawn Look;
        Look.Prototype = Unit->Prototype;
        Look.Template = Stats.Figure;
        Look.Complexion = Stats.Complexion;
        return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
    };
    AEIUnit* Host = Spawn(FVector::ZeroVector, 0.f);
    AEIUnit* Guest = Spawn(FVector(500, 0, 0), 0.f);
    AEIUnit* Foe = Spawn(FVector(-100, 0, 0), 0.f);
    if (!TestTrue(TEXT("the fighters"), Host && Guest && Foe)) return false;
    Guest->SetActorTickEnabled(false);  // as OnlineBuildFighters leaves it
    const auto Send = [&]
    {
        TArray<float> Health;
        TArray<int32> States;
        for (const auto& Part : Host->Body.parts) { Health.Add(Part.cur); States.Add(int32(Part.state)); }
        return Guest->TakeDecidedBody(Health, States);
    };
    const auto Wounds = [](const AEIUnit* Unit)
    {
        FString Out;
        for (int32 I = 0; I < 6; ++I) Out += FString::FromInt(Unit->Figure->WoundLevelsShown()[I]);
        return Out;
    };
    TestEqual(TEXT("a whole body has nothing to show"), Send(), 0);
    const FString Whole = Wounds(Guest);
    auto& Torso = Host->Body.parts[1];
    Torso.cur = Torso.max * 0.2f;
    Host->Tick(0.01f);
    Send();
    TestNotEqual(TEXT("the host's figure is wounded"), Wounds(Host), Whole);
    TestEqual(TEXT("the guest's figure shows the host's wounds"), Wounds(Guest), Wounds(Host));
    // CL-983: the host's magic on the body: the maximum health and the build follow.
    {
        ei::spells::Buff Strong;
        Strong.ticks = 500;Strong.hpMul = 1.5f;Strong.strength = 1.f;Strong.value = 1.f;
        Host->Buffs["strength"] = Strong;
        Host->RefreshBuffs();
        TArray<FEISavedEffect> Effects;
        Host->SaveEffects(Effects);
        Guest->TakeEffects(Effects);
        TestTrue(TEXT("the host's maximum rose"), Host->Stats.MaxHP > Stats.MaxHP * 1.2f);
        TestEqual(TEXT("the guest's maximum"), Guest->Stats.MaxHP, Host->Stats.MaxHP, 0.01f);
        TestTrue(TEXT("the guest's build"), Guest->FigureComplexion().Equals(Host->FigureComplexion(), 1e-4));
        Host->Buffs.clear();Host->RefreshBuffs();
        Guest->TakeEffects({});
        TestEqual(TEXT("and back"), Guest->Stats.MaxHP, Host->Stats.MaxHP, 0.01f);
    }
    // CL-984: the host's poses and clips play back as a co-op replica's do; a figure on the world clock counts game time.
    {
        FEIReplicaPlayback Playback;
        FEICoopMotion Motion;
        Motion.Feet=FVector(0,0,0);Motion.HostTime=10.;Motion.Clip=Guest->Figure->CurrentClip();
        Playback.Restart(Motion,true);
        TestTrue(TEXT("a far place is a jump"),FEIReplicaPlayback::Jumps(FVector::ZeroVector,FVector(700,0,0),1.)
            && !FEIReplicaPlayback::Jumps(FVector::ZeroVector,FVector(700,0,0),2.));
        Motion.Feet=FVector(100,0,0);Motion.HostTime=10.1;Motion.Pose=.2f;
        TestTrue(TEXT("the next pose is held"),Playback.Push(Motion,true));
        TestFalse(TEXT("once"),Playback.Push(Motion,true));
        double Frame=0;bool bBetween=false,bReached=false;FEIReplicaPlayback::FTimedClip Clip;float Ahead=0;ei::coop::TimedPose Pose;
        for(int I=0;I<60;++I)
        {
            Pose=Playback.Advance(1./60,1.,Frame);
            bBetween|=Pose.x>5&&Pose.x<95;
            bReached|=Playback.Reach(Clip,Ahead);
        }
        TestTrue(TEXT("the walk passes between the poses to the newest"),bBetween&&FMath::IsNearlyEqual(Pose.x,100.,1e-3));
        TestTrue(TEXT("its clip is reached with it"),bReached&&Clip.Pose==.2f);
    }
    // An arm comes off on the host; the guest counts it once, however many rows repeat it.
    auto& Arm = Host->Body.parts[2];
    Arm.cur = 0.f;
    Arm.state = 1;  // severed
    const int32 Cut = Host->ShowCutParts(0);
    TestTrue(TEXT("the host's arm is off"), Cut != 0);
    TestEqual(TEXT("the guest cuts off the same parts"), Send(), Cut);
    TestEqual(TEXT("the same figure mask"), Guest->Figure->SeveredMask(), Host->Figure->SeveredMask());
    TestEqual(TEXT("the next row cuts nothing more"), Send(), 0);
    TestEqual(TEXT("counted once"), Guest->PartsSevered, Host->PartsSevered);
    Host->TakeDamage(1e6f, FPointDamageEvent(), nullptr, Foe);
    Guest->DieInClip(Host->Figure->CurrentClip());
    TestTrue(TEXT("both are dead"), !Host->IsAlive() && !Guest->IsAlive());
    TestEqual(TEXT("in one fall"), Guest->Figure->CurrentClip(), Host->Figure->CurrentClip());
    // CL-977: one speed limit for a walking body. CL-979: one reading of the added files' load modes.
    TestTrue(TEXT("a walk moves, a drift does not"), ei::ambient::shownMoving(10.5) && !ei::ambient::shownMoving(9.5));
    EEIMobLoad Mode = EEIMobLoad::Repeat;
    TestTrue(TEXT("an old save has no modes"), EIReadMobLoad({}, 2, 1, Mode) && Mode == EEIMobLoad::Once);
    TestTrue(TEXT("a listed mode"), EIReadMobLoad({0, 2}, 2, 1, Mode) && Mode == EEIMobLoad::ObjectsOnly);
    TestFalse(TEXT("a list of another length"), EIReadMobLoad({0}, 2, 1, Mode));
    TestFalse(TEXT("an unknown mode"), EIReadMobLoad({0, 3}, 2, 1, Mode));
    return !HasAnyErrors();
}
#endif
