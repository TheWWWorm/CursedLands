#if WITH_DEV_AUTOMATION_TESTS
#include "EIUnitAI.h"
#include "EIUnit.h"
#include "EIPlayGameMode.h"
#include "EICoopCommandFacade.h"
#include "EIMapActor.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_coop.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopDirectInputTest,"CursedLands.Coop.Architecture.DirectInputAdmission",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEICoopDirectInputTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())
        if(auto* Open=Context.World();Open && Open->GetGameInstance()){Game=Open->GetGameInstance();break;}
    if(!TestNotNull(TEXT("native game instance"),Game))return false;
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated authority"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);World->SetGameInstance(Game);
    ON_SCOPE_EXIT{World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    const FURL URL(nullptr,TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"),TRAVEL_Absolute);
    if(!TestTrue(TEXT("campaign mode"),World->SetGameMode(URL)))return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode=World->GetAuthGameMode<AEIPlayGameMode>();
    if(!TestNotNull(TEXT("command authority"),Mode))return false;
    for(bool Remote:{false,true})
    {
        const FTransform Pose(FVector(Remote?20000:0,0,200));
        auto* U=World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(),Pose,nullptr,nullptr,ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        if(!TestNotNull(TEXT("test character"),U))return false;
        U->AutoPossessAI=EAutoPossessAI::Disabled;U->bPlayerUnit=true;U->Stats.MaxHP=U->HP=100;U->FinishSpawning(Pose);
        auto* AI=World->SpawnActor<AEIUnitAI>();if(!TestNotNull(TEXT("unit action owner"),AI))return false;
        AI->Possess(U);AI->SetDirectControlled(true);
        const FVector ViewOffset(-300,20,100),ViewDirection(.6,0,-.8);
        if(Remote){ei::coop::Command C;C.action=ei::coop::Action::DirectMove;C.hasView=true;C.viewOffset={-3,.2f,1};C.viewDirection={.6f,0,-.8f};EICoopCommand::Execute(*Mode,*U,nullptr,C,false);}
        else AI->UpdateDirectAim(ViewOffset,ViewDirection);
        U->HoldActionAtLeast(1);
        const auto Submit=[&](float X,float Y,int Aim)
        {
            if(!Remote){AI->SubmitDirectAttack(FVector(X,Y,0),Aim,false);return;}
            ei::coop::Command C;C.action=ei::coop::Action::DirectAttack;C.x=X;C.y=-Y;C.aim=Aim;
            EICoopCommand::Execute(*Mode,*U,nullptr,C,false);
        };
        Submit(1,0,1);Submit(0,1,4);
        if (Remote)
        {
            const FVector2D Steer(.6, -.3);
            U->DirectSteer = Steer;
            U->DirectSteerUntil = World->GetRealTimeSeconds() + .125;
            const double Lease = U->DirectSteerUntil;
            ei::coop::Command Look;
            Look.action = ei::coop::Action::DirectLook;
            Look.aim = 300;
            Look.hasView = true;
            Look.viewDirection = {0, 1, 0};
            EICoopCommand::Execute(*Mode, *U, nullptr, Look, false);
            TestTrue(TEXT("turn updates the live combat ray"), AI->DirectAimDirection().Equals(FVector::RightVector));
            TestTrue(TEXT("look preserves ongoing steering"), U->DirectSteer.Equals(Steer));
            TestEqual(TEXT("look cannot extend the movement lease"), U->DirectSteerUntil, Lease);
            U->DirectSteer = FVector2D::ZeroVector;
        }
        else AI->UpdateDirectAim(FVector::ZeroVector, FVector::RightVector);
        TestTrue(TEXT("busy tap retained by both entry points"),AI->DirectInputPending());
        TestEqual(TEXT("replacement queue is bounded"),AI->DirectBufferPosts,2);
        TestEqual(TEXT("latest direction retained"),AI->DirectInputs.input.y,1.f);
        TestEqual(TEXT("latest aim retained"),AI->DirectInputs.input.aim,4);
        AI->TickDirectInput();TestEqual(TEXT("busy action cannot consume input"),AI->DirectBufferFired,0);
        U->HoldActionAtMost(0);AI->TickDirectInput();
        TestTrue(TEXT("input enters normal strike lifecycle"),AI->DirectStrikeDue());
        TestTrue(TEXT("queued melee keeps the tap eye and direction after the camera turns"),
            AI->bDirectStrikeView && AI->DirectStrikeViewOffset.Equals(ViewOffset, 1e-3)
            && AI->DirectStrikeViewDirection.Equals(ViewDirection, 1e-4));
        TestTrue(TEXT("the live view still points in the new direction"), AI->DirectAimDirection().Equals(FVector::RightVector));
        TestFalse(TEXT("consumed exactly once"),AI->DirectInputPending());
        AI->TickDirectInput();TestEqual(TEXT("one trailing strike"),AI->DirectBufferFired,1);
        Submit(1,0,2);
        if(Remote){ei::coop::Command C;C.action=ei::coop::Action::DirectCancelAttack;EICoopCommand::Execute(*Mode,*U,nullptr,C,false);}
        else AI->CancelDirectInput();
        TestFalse(TEXT("pointer/overlay cancellation removes trailing input"),AI->DirectInputPending());
        TestTrue(TEXT("cancellation preserves committed strike"),AI->DirectStrikeDue());
        AI->DirectImpactIn=.25f;
        Submit(1,0,2);AI->SetDirectControlled(false);
        TestFalse(TEXT("control release clears queue"),AI->DirectInputPending());
        // AUD-3a5232a: before, the accepted unstarted strike stayed due and committed with control off.
        TestFalse(TEXT("control release discards the unstarted strike"),AI->DirectStrikeDue());
        TestEqual(TEXT("a swing already under way still lands"),AI->DirectImpactIn,.25f);
        AI->DirectImpactIn=-1.f;
        TestFalse(TEXT("released unit rejects stale submit"),AI->SubmitDirectAttack(FVector::ForwardVector,0,false));
        AI->SetDirectControlled(true);Submit(1,0,2);U->bScriptBlocked=true;AI->TickDirectInput();
        TestFalse(TEXT("script block clears queued input"),AI->DirectInputPending());
        if (Remote)
        {
            // PAR-d32b5c5: a guest's let-go releases its unit whatever has become of it, as the host's own let-go
            // (SeatDirectLetGo) and Godot's direct_control do. Before, the facade refused a blocked, hidden or dead unit's
            // release, and the revived hero stayed direct-controlled, without self-defence.
            ei::coop::Command Release;Release.action=ei::coop::Action::DirectRelease;
            for (const int32 Case : {0, 1, 2})
            {
                const FString Label = Case == 0 ? TEXT("script-blocked") : Case == 1 ? TEXT("script-hidden") : TEXT("fallen");
                AI->SetDirectControlled(true);
                U->bScriptBlocked = Case == 0;
                U->bScriptHidden = Case == 1;
                if (Case == 2) U->Kill();
                TestTrue(TEXT("the guest's release of a ") + Label + TEXT(" unit is admitted"), EICoopCommand::CanExecute(*Mode, U, nullptr, Release));
                EICoopCommand::Execute(*Mode, *U, nullptr, Release, false);
                TestFalse(TEXT("the ") + Label + TEXT(" unit is its AI's again"), AI->bDirectControlled);
            }
        }
    }
    for (bool Remote : {false, true})
    {
        int32 ControlTicks = 0;
        for (bool Turn : {false, true})
        {
            auto* Fighter = World->SpawnActor<AEIUnit>();
            Fighter->bPlayerUnit = true;
            Fighter->HP = Fighter->Stats.MaxHP = 100;
            Fighter->TurnRate = 90;
            auto* Combat = World->SpawnActor<AEIUnitAI>();
            Combat->Possess(Fighter);
            Combat->SetDirectControlled(true);
            Fighter->SetActorRotation(FRotator(0, 45, 0));
            Fighter->GetCharacterMovement()->bOrientRotationToMovement = false;
            TestTrue(TEXT("accept the aimed strike"), Combat->SubmitDirectAttack(FVector::ForwardVector, 3, false));
            ei::coop::Command Move;
            Move.action = ei::coop::Action::DirectMove;
            Move.y = -1;
            int32 Ticks = 0;
            while (Combat->DirectStrikeDue() && Ticks < 30)
            {
                const float Heading = Turn ? 135.f : 0.f;
                Move.aim = FMath::RoundToInt(Heading * 10);
                if (Remote) EICoopCommand::Execute(*Mode, *Fighter, nullptr, Move, false);
                else Fighter->ApplyDirectSteering(*Combat, nullptr, FVector::RightVector, false, Heading, ei::play::LogicTick);
                Combat->DirectStrikeTick(ei::play::LogicTick);
                ++Ticks;
            }
            const FString Label = FString::Printf(TEXT("%s %s"), Remote ? TEXT("guest") : TEXT("host"), Turn ? TEXT("turning") : TEXT("fixed"));
            AddInfo(FString::Printf(TEXT("%s committed %d swing(s) after %d logic ticks"), *Label, Combat->DirectSwings, Ticks));
            TestEqual(Label + TEXT(" commits one swing"), Combat->DirectSwings, 1);
            TestTrue(Label + TEXT(" turns to the submitted strike heading"), FMath::Abs(Fighter->GetActorRotation().Yaw) < .51f);
            TestEqual(Label + TEXT(" retains the aimed limb"), Combat->DirectAimNow(), 3);
            if (Turn) TestEqual(Label + TEXT(" commits on the control's tick"), Ticks, ControlTicks);
            else ControlTicks = Ticks;
            TestTrue(Label + TEXT(" keeps strafing during the swing"), Fighter->DirectSteer.Equals(FVector2D(0, 1)));
            if (Remote)
            {
                Move.y = 0;
                EICoopCommand::Execute(*Mode, *Fighter, nullptr, Move, false);
            }
            else Fighter->StopDirectSteering();
            TestFalse(Label + TEXT(" restores the prior orientation policy"), Fighter->GetCharacterMovement()->bOrientRotationToMovement);
            TestTrue(Label + TEXT(" releases the legs"), Fighter->DirectSteer.IsNearlyZero() && !Fighter->IsDirectSteering());
        }
    }
    // The explicit exit intent reaches the same native move lifecycle. A peer's
    // stale position cannot force a centre-point replan or bypass exit validation.
    Mode->Map=World->SpawnActor<AEIMapActor>();
    auto* Day=UEIDaylightSubsystem::Get(Mode);
    if(!TestNotNull(TEXT("exit geometry"),Day))return false;
    ei::daylight::ZoneExit Exit;Exit.to="gz2g";Exit.hasRemove=true;
    Exit.removeRect[0]=0;Exit.removeRect[1]=0;Exit.removeRect[2]=10;Exit.removeRect[3]=10;
    Day->Zone.exits={Exit};
    auto* Unit=World->SpawnActor<AEIUnit>();Unit->bPlayerUnit=true;Unit->HP=Unit->Stats.MaxHP=100;
    auto* AI=World->SpawnActor<AEIUnitAI>();AI->Possess(Unit);
    Unit->SetActorLocation(FVector(500,-500,200));
    ei::coop::Command Move;Move.action=ei::coop::Action::Move;Move.actor=1;Move.x=5;Move.y=5;Move.aim=0;
    TestTrue(TEXT("open exit interaction accepted"),EICoopCommand::CanExecute(*Mode,Unit,nullptr,Move));
    const auto Serial=AI->MoveOrderSerial();
    EICoopCommand::Execute(*Mode,*Unit,nullptr,Move,false);
    TestEqual(TEXT("already inside exit does not replace route"),AI->MoveOrderSerial(),Serial);
    Move.aim=1;
    TestFalse(TEXT("mismatched exit index refused"),EICoopCommand::CanExecute(*Mode,Unit,nullptr,Move));
    Move.aim=0;Move.x=20;
    TestFalse(TEXT("exit index cannot bless ordinary ground"),EICoopCommand::CanExecute(*Mode,Unit,nullptr,Move));
    Move.x=5;Move.aim=-1;
    EICoopCommand::Execute(*Mode,*Unit,nullptr,Move,false);
    TestTrue(TEXT("ordinary move retains path lifecycle even inside exit"),AI->MoveOrderSerial()>Serial);
    const auto Ordinary=AI->MoveOrderSerial();Move.aim=0;
    Unit->SetActorLocation(FVector(2000,-500,200));
    EICoopCommand::Execute(*Mode,*Unit,nullptr,Move,false);
    TestTrue(TEXT("outside exit still approaches through normal movement"),AI->MoveOrderSerial()>Ordinary);
    Day->Zone.exits[0].to="none";
    TestFalse(TEXT("one-way entrance cannot be used as an exit"),EICoopCommand::CanExecute(*Mode,Unit,nullptr,Move));
    return !HasAnyErrors();
}
#endif
