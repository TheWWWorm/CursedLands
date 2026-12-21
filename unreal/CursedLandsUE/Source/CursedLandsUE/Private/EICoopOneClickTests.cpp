#if WITH_DEV_AUTOMATION_TESTS
// CL-428. The first retained actor judges hostility for the whole click. OneClickParty checks the
// ordered actors in both views using live guest rows. Followers exercises delivery to the authority.
#include "EICampaignViewController.h"
#include "EICoopCommandFacade.h"
#include "EIFormats_controls.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* OneClickGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}
}

// A party of a hero (hostile to the enemy's side) and a companion at peace with it (a tamed side), as
// CursedLands.Coop.Architecture.OneCursorHostility. The click's judge is the first of the selection on both seats, and its
// hostility is the cursor's; a guest's click carries its whole selection, first first, in the field and a direct view.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneClickHostilityTest, "CursedLands.Coop.Architecture.OneClickHostility",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneClickHostilityTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (UGameInstance* GI = OneClickGame()) World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("world hostility service"), Hostility)) return false;
    auto* Host = World->SpawnActor<AEIPlayerController>();
    if (!TestNotNull(TEXT("host controller"), Host)) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TArray<AEIUnit*> Units;
    for (int32 I = 0; I < 3; ++I)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>(FVector(1000 + 150 * I, -1000, 0), FRotator::ZeroRotator, Spawn);
        // The isolated world never begins play, so nothing auto-possesses the unit: give it its AI as play would.
        if (U && !U->GetController()) U->SpawnDefaultController();
        if (!TestNotNull(TEXT("unit"), U) || !TestNotNull(TEXT("the unit's AI"), Cast<AEIUnitAI>(U->GetController()))) return false;
        U->Prototype = TEXT("Human Hero");
        U->Stats.MaxHP = 50;
        U->HP = 50;
        Units.Add(U);
    }
    AEIUnit* Hero = Units[0];
    AEIUnit* Companion = Units[1];
    AEIUnit* Enemy = Units[2];
    Hero->bPlayerUnit = Companion->bPlayerUnit = true;
    Hero->SetSide(1);
    Companion->SetSide(2);
    Enemy->SetSide(7);
    for (AEIUnit* U : Units) Hostility->Register(U);
    Hostility->RestoreMask(Hero, {7});
    Hostility->RestoreMask(Companion, {7});
    Companion->PeaceSides.Add(7);
    if (!TestTrue(TEXT("the hero is hostile to the enemy, the companion at peace with it"),
        AEICampaignViewController::FieldEnemyOf(Hero, Enemy) && !AEICampaignViewController::FieldEnemyOf(Companion, Enemy))) return false;

    // The judge: the first of the selection still there (game.gd selected[0] after _keep_selection). The host's OrderOn
    // runs UnitClick for its FirstSelected, the authority's GuestClick for FirstOf(the guest's selection).
    struct FCase {const TCHAR* Name; TArray<TWeakObjectPtr<AEIUnit>> Selected; const AEIUnit* First; bool bHostile;};
    const TWeakObjectPtr<AEIUnit> Gone;
    for (const FCase& Case : TArray<FCase>{{TEXT("the hero first"), {Hero, Companion}, Hero, true},
        {TEXT("the companion first"), {Companion, Hero}, Companion, false},
        {TEXT("a departed entry, then the companion"), {Gone, Companion, Hero}, Companion, false},
        {TEXT("nobody selected"), {}, nullptr, false}})
    {
        const AEIUnit* First = AEIPlayerController::FirstOf(Case.Selected);
        TestTrue(FString::Printf(TEXT("%s: the first of the selection judges"), Case.Name), First == Case.First);
        const auto C = EICoopCommand::UnitClick(Host, Enemy, First, 0);
        TestEqual(FString::Printf(TEXT("%s: the click's hostility"), Case.Name), C.hostile, Case.bHostile);
        TestEqual(FString::Printf(TEXT("%s: the cursor's rule (FieldEnemyOf)"), Case.Name), C.hostile,
            AEICampaignViewController::FieldEnemyOf(First, Enemy));
        TestEqual(FString::Printf(TEXT("%s: an attack only on hostility"), Case.Name),
            ei::controls::orderOn(C) == ei::controls::Order::Attack, Case.bHostile);
    }

    // With no acting selection in a village, the live villager can still speak to that player's leader.
    for (const int64 Owner : {int64(0), int64(1)})
    {
        FEISeatUnit Village;
        Village.bTalkReady = Village.bTalks = Village.bAlive = true;
        ei::controls::Click Talk;
        Talk.village = Talk.unit = true;
        EICoopCommand::ReadClickTarget(Talk, Village, Owner, false);
        TestTrue(TEXT("both seats read a talkable villager"), ei::controls::orderOn(Talk) == ei::controls::Order::Talk);
        Village.bTalks = false;
        EICoopCommand::ReadClickTarget(Talk, Village, Owner, false);
        const auto Quiet = ei::controls::orderOn(Talk);
        TestTrue(TEXT("the same quiet village click plays feedback"), Quiet == ei::controls::Order::None && ei::controls::talkClickSounds(Talk, Quiet));
    }
    return !HasAnyErrors();
}
#endif
