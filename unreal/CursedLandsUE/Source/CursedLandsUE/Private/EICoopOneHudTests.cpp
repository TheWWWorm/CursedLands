#if WITH_DEV_AUTOMATION_TESTS
// CL-368, CL-362: the HUD parts under the menus and the minimap's red markers are one rule for the host and every
// guest seat, as Godot's (GameHUD._open_menu's frozen frame on every peer; Minimap._draw_marks' is_enemy(u, mine[0])
// with game.gd my_units for the local player on every peer).
#include "EICoopSessionPlayerController.h"
#include "EIHUD.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
UGameInstance* OneHudGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}
UWorld* OneHudWorld(UGameInstance* GI)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!World) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    return World;
}
}

// CL-368: the host's DrawHUD left out the action strip, the village name, the targeting line and the strip's tip under
// its Esc menu, objectives screen and route map; the guest's DrawCoopHUD drew the strip and its tip under all of them
// and the targeting line under its objectives and map. Both now draw them through AEIHUD::DrawUnderMenus, each seat
// saying only which of its screens are up (SeatMenusOver). Tab is pressed on both seats (the objectives request is out,
// the page not back yet, as the host's IsObjectivesOpen counts it): neither seat draws the parts, and what a strip and
// a targeting line showed before is cleared on both.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneUnderMenusTest, "CursedLands.Coop.Architecture.OneUnderMenus",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneUnderMenusTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneHudGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OneHudWorld(GI);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    // The host's menus live on its play mode, installed without InitGame (no campaign is loaded).
    World->InitializeActorsForPlay(FURL());
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("the host's play mode"), World->SetGameMode(URL))) return false;
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host mode and both seats"), Mode && Host && Guest)) return false;
    FActorSpawnParameters HostOwned = Spawn, GuestOwned = Spawn;
    HostOwned.Owner = Host;
    GuestOwned.Owner = Guest;
    auto* HostHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, HostOwned);
    auto* GuestHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, GuestOwned);
    if (!TestTrue(TEXT("each seat's HUD"), HostHud && GuestHud)) return false;

    // The controller can place a pointer beyond the physical monitor. A spell
    // tip must anchor at the same position that picked the cell on either seat.
    const auto CheckTip = [this](const TCHAR* Label, AEIHUD& Hud, AEICampaignViewController* PC)
    {
        auto* Canvas = NewObject<UCanvas>(&Hud);
        Canvas->ClipX = 3840;
        Canvas->ClipY = 2160;
        Hud.SetCanvas(Canvas, nullptr);
        Hud.BeginPanelText();
        ON_SCOPE_EXIT { Hud.ReleasePanelText(); Hud.SetCanvas(nullptr, nullptr); PC->PlacedCursor.Reset(); };
        if (!TestTrue(TEXT("the panel is ready for its tip"), Hud.PanelText.IsValid() && Hud.GetOwningPlayerController() == PC)) return;
        PC->PlacedCursor = FVector2D(3760, 1640);
        Hud.TipLines = {TEXT("Healing")};
        Hud.DrawTip(nullptr, 2.0f);
        TestTrue(Label, Hud.TipAnchor == FVector2f(3760, 1640));
    };
    CheckTip(TEXT("host spell tip at the placed cursor"), *HostHud, Host);
    CheckTip(TEXT("guest spell tip at the placed cursor"), *GuestHud, Guest);

    TestFalse(TEXT("host: no menu over the field"), Host->SeatMenusOver());
    TestFalse(TEXT("guest: no menu over the field"), Guest->SeatMenusOver());
    // CL-932: sharing the rule must not let one seat's pending request cover the other's field.
    Mode->bObjectivesPending = true;
    TestTrue(TEXT("host alone requested objectives"), Host->SeatMenusOver());
    TestFalse(TEXT("guest still sees the field"), Guest->SeatMenusOver());
    Mode->bObjectivesPending = false;
    Guest->bGuestObjectivesPending = true;
    TestTrue(TEXT("guest alone requested objectives"), Guest->SeatMenusOver());
    TestFalse(TEXT("host still sees the field"), Host->SeatMenusOver());
    Mode->bObjectivesPending = true;
    ON_SCOPE_EXIT {Mode->bObjectivesPending = false; Guest->bGuestObjectivesPending = false;};
    TestTrue(TEXT("host: the objectives screen covers the field"), Host->SeatMenusOver());
    TestTrue(TEXT("guest: the objectives screen covers the field (before: the guest drew its strip under it)"), Guest->SeatMenusOver());

    const auto Check = [this](const TCHAR* Seat, AEIHUD& Hud, AEICampaignViewController* PC)
    {
        const auto Say = [Seat](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), Seat, What); };
        // Last frame's field: a two-cell strip, a waiting spell's line and a persona title.
        Hud.StripShown = 2;
        Hud.TargetingLine = TEXT("Cast: click a target");
        Hud.VillageNameShown = TEXT("Sergeant");
        Hud.DrawUnderMenus(PC, true, 1.0f);
        TestEqual(*Say(TEXT("no strip under the menus")), Hud.StripShown, 0);
        TestTrue(*Say(TEXT("no targeting line under the menus")), Hud.TargetingLine.IsEmpty());
        TestTrue(*Say(TEXT("no village name under the menus")), Hud.VillageNameShown.IsEmpty());
    };
    Check(TEXT("host"), *HostHud, Host);
    Check(TEXT("guest"), *GuestHud, Guest);
    return !HasAnyErrors();
}

// CL-362: the host's DrawMinimap took the first living party unit it commands as mine[0]; PublishGuest took a guest's
// hero, else its first listed follower, and sent its red markers in two lists (QuickCastEnemies or MinimapOnlyEnemies)
// that the guest's HUD joined. Both now ask AEIHUD::MinimapObserver over the seat's roster (game.gd my_units: living,
// commanded by the seat, roster order) and send one MinimapRed list of AEIUnit::IsRedOnMinimap towards it. Here: a
// fallen hero, a unit no player commands, then two companions on sides 1 and 2, and an enemy that hates side 1 only.
// In this world no session runs, so every party unit is the host's (commander 0) and none is a guest's.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneMinimapRedTest, "CursedLands.Coop.Architecture.OneMinimapRed",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneMinimapRedTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneHudGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UWorld* World = OneHudWorld(GI);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("world hostility service"), Hostility)) return false;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    TArray<AEIUnit*> Units;
    for (int32 I = 0; I < 5; ++I)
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
    AEIUnit* Stranger = Units[1];
    AEIUnit* First = Units[2];
    AEIUnit* Second = Units[3];
    AEIUnit* Enemy = Units[4];
    for (AEIUnit* U : {Hero, First, Second}) U->bPlayerUnit = true;
    Hero->SetSide(1);
    Stranger->SetSide(1);
    First->SetSide(1);
    Second->SetSide(2);
    Enemy->SetSide(7);
    Hostility->Register(Enemy);
    Hostility->RestoreMask(Enemy, {1});
    const auto* EnemyAI = Cast<AEIUnitAI>(Enemy->GetController());
    if (!TestTrue(TEXT("the enemy hates side 1, not side 2"), EnemyAI->IsHostile(First) && !EnemyAI->IsHostile(Second))) return false;
    // CL-516: the bars' hostility is one rule towards the seat's lead on both seats. The enemy hates side 1 (the lead
    // First), First does not hate it; a fogged enemy stays hostile there (before: a guest's incoming half was the
    // quick casts' visible-enemy list, which drops it).
    {
        bool bOut = true, bIn = false;
        AEIHUD::EnemyBarHostility(*Enemy, First, bOut, bIn);
        TestTrue(TEXT("the enemy is hostile to the lead"), bIn);
        TestEqual(TEXT("the lead's own hostility is its AI's"), bOut, Cast<AEIUnitAI>(First->GetController())->IsHostile(Enemy));
        Enemy->SetFogged(true);
        AEIHUD::EnemyBarHostility(*Enemy, First, bOut, bIn);
        TestTrue(TEXT("a fogged enemy is still hostile to the lead"), bIn);
        TestFalse(TEXT("the quick casts' list leaves it out (the guest's old incoming half)"), AEIPlayerController::IsVisibleEnemy(*Enemy, *First, 0));
        Enemy->SetFogged(false);
        AEIHUD::EnemyBarHostility(*Enemy, Second, bOut, bIn);
        TestFalse(TEXT("the enemy does not hate side 2"), bIn);
        AEIHUD::EnemyBarHostility(*Enemy, nullptr, bOut, bIn);
        TestFalse(TEXT("no lead, no hostility"), bOut || bIn);
    }
    Hero->Kill();
    if (!TestFalse(TEXT("the hero has fallen"), Hero->IsAlive())) return false;

    // The host's party in PartyUnits order and a guest's roster as PublishGuest lists it (its hero, then FollowersOf).
    const TArray<const AEIUnit*> Roster{Hero, Stranger, First, Second};
    const FString Zone = TEXT("gz1g");
    TestTrue(TEXT("mine[0] is the first living unit the seat commands: not the fallen hero nor a unit no one commands"),
        AEIHUD::MinimapObserver(Roster, 0) == First);
    TestNull(TEXT("a guest's seat commands none of the host's units"), AEIHUD::MinimapObserver(Roster, 1));
    TestTrue(TEXT("red towards mine[0]"), Enemy->IsRedOnMinimap(AEIHUD::MinimapObserver(Roster, 0), Zone));
    First->Kill();
    TestTrue(TEXT("mine[0] moves to the next living companion"), AEIHUD::MinimapObserver(Roster, 0) == Second);
    TestFalse(TEXT("no longer red: the enemy does not hate the new mine[0]'s side"),
        Enemy->IsRedOnMinimap(AEIHUD::MinimapObserver(Roster, 0), Zone));
    Second->Kill();
    TestNull(TEXT("no living unit: no mine[0]"), AEIHUD::MinimapObserver(Roster, 0));
    TestFalse(TEXT("without mine[0] an ordinary enemy is not red"), Enemy->IsRedOnMinimap(nullptr, Zone));
    Enemy->ScriptId = 666666;
    TestTrue(TEXT("the Curse in its chamber stays red without mine[0]"), Enemy->IsRedOnMinimap(nullptr, TEXT("gz20g")));
    return !HasAnyErrors();
}
#endif
