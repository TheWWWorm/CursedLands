#if WITH_DEV_AUTOMATION_TESTS
// CL-428: Game.order_on judges a unit click's attack as world.is_enemy(selected[0], u) and issues it to the whole
// selection (game.gd:1149-1159), from a direct view's interact too (direct_control.gd:738). The host's OrderOn judged
// against FirstSelected; the authority's GuestClick against the unit the guest's order named, through UnitClick's own
// copy of the hostility test. Both now judge the first of the selection the order goes to (AEIPlayerController::FirstOf)
// by the cursor's rule, FieldEnemyOf (CL-422). A guest in a direct view sent its click without its selection, so the
// authority ordered and looked for a reviver among its leader alone; AddClickSelection names the selection in every view.
// CursedLands.Coop.Guest.Followers runs the authority's GuestClick end to end on a guest's two-unit selection.
#include "EICampaignViewController.h"
#include "EICoopCommandFacade.h"
#include "EICoopGuestTypes.h"
#include "EICoopHudState.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_controls.h"
#include "EIFormats_coop_hud.h"
#include "EIFormats_coopguest.h"
#include "EIFormats_unit_view.h"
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
// One of the guest's own living party units as the authority's view gives it, in this world epoch.
ei::unitview::Record OneClickOwnUnit(uint64 Entity, uint64 Epoch, int64 Player)
{
    ei::unitview::Record R;
    R.identity.entity = Entity;
    R.identity.epoch = Epoch;
    R.identity.revision = 1;
    R.identity.owner = Player;
    R.party = R.alive = R.visible = true;
    R.health = R.maxHealth = 50.f;
    return R;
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
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestTrue(TEXT("both seats' controllers"), Host && Guest)) return false;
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

    // A guest's click names its whole selection, its first first, in the field and a direct view alike (before: none in
    // a direct view). Another field order names none.
    constexpr uint64 Epoch = 3;
    ei::coophud::Context Own;
    Own.epoch = Epoch;
    Own.player = 1;
    Own.ready = true;
    auto& Selection = Guest->CoopHUD->Selection;
    Selection.prepare(Own);
    if (!TestTrue(TEXT("the guest selects its companion, then its hero"),
        Selection.select(OneClickOwnUnit(42, Epoch, 1)) && Selection.select(OneClickOwnUnit(41, Epoch, 1), true))) return false;
    ON_SCOPE_EXIT {Guest->GuestDirect.Entity = 0;};
    for (const int64 Direct : {int64(0), int64(42)})
    {
        Guest->GuestDirect.Entity = Direct;
        const TCHAR* View = Direct ? TEXT("a direct view") : TEXT("the field");
        FEICoopGuestOrder Click;
        Click.Kind = uint8(ei::coopguest::Order::Click);
        Guest->AddClickSelection(Click);
        TestTrue(FString::Printf(TEXT("%s: the click names the whole selection, its first first"), View),
            Click.Selection == TArray<int64>{42, 41});
        FEICoopGuestOrder Steal;
        Steal.Kind = uint8(ei::coopguest::Order::Steal);
        Guest->AddClickSelection(Steal);
        TestTrue(FString::Printf(TEXT("%s: a steal names no selection"), View), Steal.Selection.IsEmpty());
    }
    return !HasAnyErrors();
}
#endif
