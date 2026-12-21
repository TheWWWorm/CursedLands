#if WITH_DEV_AUTOMATION_TESTS
// PAR-c936bcf: every AI killer raised its kill remark, also a guard killing a monster or one monster side killing
// another. game.exe (553ac0) raises it only when the victim belongs to a player.
#include "EIAudioSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINpcKillRemarkTest, "CursedLands.Campaign.AI.KillRemarkNeedsAPlayersVictim",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINpcKillRemarkTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    AEIUnit* Guard = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    AEIUnit* Monster = World->SpawnActor<AEIUnit>(FVector(200, 0, 0), FRotator::ZeroRotator, Spawn);
    AEIUnit* Hero = World->SpawnActor<AEIUnit>(FVector(400, 0, 0), FRotator::ZeroRotator, Spawn);
    UEIAudioSubsystem* Audio = World->GetSubsystem<UEIAudioSubsystem>();
    if (!TestTrue(TEXT("units and audio"), Guard && Monster && Hero && Audio)) return false;
    for (AEIUnit* U : {Guard, Monster, Hero})
    {
        U->Stats.MaxHP = 50;
        U->HP = 50;
    }
    Hero->bPlayerUnit = true;
    TestTrue(TEXT("the killer is alive"), Guard->IsAlive());

    const int32 Before = Audio->ReactsRequested;
    Monster->TakeDamage(500.0f, FDamageEvent(), nullptr, Guard);
    TestFalse(TEXT("the monster died"), Monster->IsAlive());
    TestEqual(TEXT("a guard killing a monster raises no kill remark (before: it did)"), Audio->ReactsRequested, Before);
    Hero->TakeDamage(500.0f, FDamageEvent(), nullptr, Guard);
    TestFalse(TEXT("the hero died"), Hero->IsAlive());
    TestEqual(TEXT("killing a player's unit raises it"), Audio->ReactsRequested, Before + 1);
    return !HasAnyErrors();
}

// PAR-dcfa2e9, game.exe 0x5aea80: a group entering Aggression together says one line; its nearby allies stay muted
// while the remark is active (20 steps), and an enemy unit nearby is not muted. Before: every unit said it.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEINpcRemarkGroupTest, "CursedLands.Campaign.AI.RemarkSpeaksForAllies",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEINpcRemarkGroupTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (Context.World() && Context.World()->GetGameInstance()) { Game = Context.World()->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("game instance"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TArray<AEIUnit*> Pack;
    TArray<AEIUnitAI*> Minds;
    for (int32 I = 0; I < 4; ++I)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(200.0 * I, 0, 0), FRotator::ZeroRotator, Spawn);
        AEIUnitAI* AI = World->SpawnActor<AEIUnitAI>();
        if (!TestTrue(TEXT("a unit with its AI"), U && AI)) return false;
        AI->Possess(U);
        U->Stats.MaxHP = U->HP = 50;
        U->Side = I < 3 ? 2 : 3;  // three wolves and an enemy of theirs
        Pack.Add(U);
        Minds.Add(AI);
    }
    for (AEIUnitAI* AI : Minds)
        for (AEIUnit* U : Pack)
            if (U != AI->GetPawn()) AI->FriendCandidates.Add(U);
    // One tick: all four enter Aggression and step in the unit order.
    for (AEIUnit* U : Pack) UEIAudioSubsystem::React(U, ei::acks::NPC_AGGRESSION);
    for (AEIUnitAI* AI : Minds) AI->StepRemarks();
    TestEqual(TEXT("the first wolf speaks"), Minds[0]->RemarksSaid, 1);
    TestEqual(TEXT("its allies stay muted (before: each said the line)"), Minds[1]->RemarksSaid + Minds[2]->RemarksSaid, 0);
    TestEqual(TEXT("the enemy beside them is not muted"), Minds[3]->RemarksSaid, 1);
    // The allies raise it again within the 20 steps: still muted; once the remark ends, one may speak.
    int32 Steps = 0;
    for (; Steps < 30 && Minds[1]->RemarksSaid == 0; ++Steps)
    {
        UEIAudioSubsystem::React(Pack[1], ei::acks::NPC_AGGRESSION);
        for (AEIUnitAI* AI : Minds) AI->StepRemarks();
    }
    TestEqual(TEXT("muted for the rest of the 20 steps"), Steps, 19);
    TestEqual(TEXT("the first wolf said one line in all"), Minds[0]->RemarksSaid, 1);
    // A higher remark (a kill) speaks over an active one.
    UEIAudioSubsystem::React(Pack[2], ei::acks::NPC_KILL);
    for (AEIUnitAI* AI : Minds) AI->StepRemarks();
    TestEqual(TEXT("a kill remark speaks over the active aggression"), Minds[2]->RemarksSaid, 1);

    // ai.gd _react uses noticed_for. The listener remembers a speaker after turning away.
    auto* Mixer = UEIAudioSubsystem::Get(World);
    if (!TestNotNull(TEXT("party mixer"), Mixer)) return false;
    auto* Speaker = Pack[0];
    auto* Witness = Minds[3];
    Pack[3]->bPlayerUnit = true;
    Speaker->SetActorLocation(FVector(100000.0, 0, 0), false, nullptr, ETeleportType::TeleportPhysics);
    Speaker->SetLogicSpot(Speaker->GetActorLocation());
    Speaker->NoteLogicDrawn(Speaker->GetActorLocation());
    Witness->ForgetNoticed();
    if (!TestFalse(TEXT("the speaker is now outside perception"), Witness->Sees(Speaker))) return false;
    const auto Requests = [&]() { return Mixer->AcksByCode.FindRef(ei::acks::NPC_AGGRESSION); };
    const int32 Before = Requests();
    UEIAudioSubsystem::SayRemark(Speaker, ei::acks::NPC_AGGRESSION);
    TestEqual(TEXT("a stranger far away stays silent"), Requests(), Before);
    Witness->RestoreNoticed(Speaker);
    UEIAudioSubsystem::SayRemark(Speaker, ei::acks::NPC_AGGRESSION);
    TestEqual(TEXT("a remembered speaker needs no second distance test"), Requests(), Before + 1);
    Speaker->bScriptHidden = true;
    const int32 Heard = Requests();
    UEIAudioSubsystem::SayRemark(Speaker, ei::acks::NPC_AGGRESSION);
    TestEqual(TEXT("a script can hide the remembered speaker"), Requests(), Heard);
    Speaker->bScriptHidden = false;
    Witness->ForgetNoticed();
    UEIAudioSubsystem::SayRemark(Speaker, ei::acks::NPC_AGGRESSION);
    TestEqual(TEXT("forgetting the speaker ends that admission"), Requests(), Heard);
    TestFalse(TEXT("a private kill cannot use the noticed NPC path"), UEIAudioSubsystem::HearRemark(Pack[3], ei::acks::NPC_KILL));
    TestFalse(TEXT("a reaction cannot request item sounds"), UEIAudioSubsystem::HearRemark(Speaker, ei::acks::WEAPON_CRITICAL));
    TestFalse(TEXT("a missing speaker cannot react"), UEIAudioSubsystem::HearRemark(nullptr, ei::acks::NPC_KILL));
    return !HasAnyErrors();
}
#endif
