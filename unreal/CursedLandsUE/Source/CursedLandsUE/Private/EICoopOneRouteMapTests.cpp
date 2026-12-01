#if WITH_DEV_AUTOMATION_TESTS
#include "EICamp.h"
#include "EICoopSessionPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EISaveScreens.h"
#include "EITravelMap.h"
#include "EIZoneObjectives.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// CL-366 / CL-367: the route map's objectives page, its camp / Esc / objectives buttons and its cover had a host copy
// (AEIPlayGameMode::OpenTravelObjectives, OpenTravelMap's lambdas) and a guest copy (GuestTravelObjectives, the Travel
// event's lambdas, the controller Tick's uncover). Only the host's page asked whether its pick was still wanted
// (AUD-e7a3ebb), only the guest's camp button asked Session.camp_available, and the map's Tick knew only the camp:
// it uncovered the map under the objectives page the next frame and gave the map the page's keyboard. Every seat now
// binds its map with AEITravelMap::BindSeat and opens the page with SEIZoneObjectives::OpenTravelForSeat
// (game_hud.gd _show_travel and travel_map.gd open_objectives on every peer).
namespace
{
struct FRouteMapWorld
{
    UWorld* World = nullptr;
    FRouteMapWorld()
    {
        UGameInstance* GI = nullptr;
        if (GEngine)
            for (const FWorldContext& Context : GEngine->GetWorldContexts())
                if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance(); break;}
        const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
            .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
        World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
        if (!World) return;
        GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
        if (GI) World->SetGameInstance(GI);
    }
    ~FRouteMapWorld()
    {
        if (!World) return;
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    }
    template <class T> T* Spawn() const
    {
        FActorSpawnParameters Params;
        Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        return World->SpawnActor<T>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
    }
};
}  // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneRouteMapTest, "CursedLands.Coop.Architecture.OneRouteMapButtons",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneRouteMapTest::RunTest(const FString& Parameters)
{
    const FRouteMapWorld Setup;
    if (!TestNotNull(TEXT("isolated world"), Setup.World)) return false;
    UEICampSubsystem* Camp = UEICampSubsystem::Get(Setup.World);
    if (!TestNotNull(TEXT("the camp"), Camp)) return false;
    const TSharedRef<SEIZoneObjectives> Page = SNew(SEIZoneObjectives);
    struct FSeat
    {
        const TCHAR* Name;
        AEITravelMap* Map;
        int32 Pages = 0, Menus = 0;
        FString Zone;
    };
    FSeat Seats[] = {{TEXT("host"), Setup.Spawn<AEITravelMap>()}, {TEXT("guest"), Setup.Spawn<AEITravelMap>()}};
    for (FSeat& S : Seats)
    {
        const auto Say = [&S](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), S.Name, What); };
        if (!TestNotNull(*Say(TEXT("a route map")), S.Map)) return false;
        ON_SCOPE_EXIT {S.Map->bOpen = false;};
        S.Map->BindSeat([&S](const FString& Zone) { ++S.Pages; S.Zone = Zone; }, [&S] { ++S.Menus; });
        TestTrue(*Say(TEXT("camp, Esc and objectives are bound")), bool(S.Map->OnCamp) && bool(S.Map->OnMenu) && bool(S.Map->OnObjectives));
        S.Map->OnObjectives(TEXT("gz2r"));
        TestTrue(*Say(TEXT("a piece opens the seat's page")), S.Pages == 1 && S.Zone == TEXT("gz2r"));
        S.Map->OnMenu();
        TestEqual(*Say(TEXT("Esc opens the seat's menu")), S.Menus, 1);
        // Session.camp_available does not hold here (no open route map, no village, no guest session): the camp
        // stays shut and the map uncovered (before: the host's button opened it without asking).
        if (TestFalse(*Say(TEXT("no camp available here")), Camp->CampAvailable()))
        {
            S.Map->OnCamp();
            TestFalse(*Say(TEXT("the camp is refused: the map stays uncovered")), S.Map->IsCovered());
            TestFalse(*Say(TEXT("and the camp shut")), Camp->IsOpen());
        }
        // The cover: the objectives page holds it; its close, or its loss, ends it (before: the map's Tick knew only
        // the camp and uncovered the map under the page the next frame).
        S.Map->bOpen = true;
        S.Map->SetCovered(true);
        S.Map->CoverPage = Page;
        Page->bUp = true;
        S.Map->Tick(0.0f);
        TestTrue(*Say(TEXT("the page keeps the map covered")), S.Map->IsCovered());
        Page->bUp = false;
        S.Map->Tick(0.0f);
        TestFalse(*Say(TEXT("the page's close uncovers it")), S.Map->IsCovered());
        S.Map->SetCovered(true);
        S.Map->CoverPage.Reset();
        S.Map->Tick(0.0f);
        TestFalse(*Say(TEXT("a page gone leaves no cover")), S.Map->IsCovered());
        // CL-510: the map's close takes its travel page with it (game_hud.gd _close_travel frees the map's children)
        // on every seat; before, only the guest's event closed it, and closed the camp too.
        S.Map->bOpen = true;
        S.Map->CoverPage = Page;
        Page->bUp = true;
        Page->Mode = SEIZoneObjectives::EMode::Travel;
        S.Map->Close();
        TestFalse(*Say(TEXT("the map's close closes its objectives page")), Page->IsUp());
        TestEqual(*Say(TEXT("one page closed with the map")), S.Map->PagesClosedWithMap, 1);
        TestFalse(*Say(TEXT("and lets the page go")), S.Map->CoverPage.IsValid());
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTravelObjectivesTest, "CursedLands.Coop.Architecture.OneTravelObjectives",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTravelObjectivesTest::RunTest(const FString& Parameters)
{
    const FRouteMapWorld Setup;
    if (!TestNotNull(TEXT("isolated world"), Setup.World)) return false;
    AEIPlayGameMode* Mode = Setup.Spawn<AEIPlayGameMode>();
    auto* Host = Setup.Spawn<AEIPlayerController>();
    auto* Guest = Setup.Spawn<AEICoopSessionPlayerController>();
    AEITravelMap* GuestMap = Setup.Spawn<AEITravelMap>();
    if (!TestTrue(TEXT("both seats and their maps"), Mode && Host && Guest && GuestMap)) return false;
    Mode->TravelMap = Setup.Spawn<AEITravelMap>();
    if (!TestNotNull(TEXT("the host's map"), Mode->TravelMap.Get())) return false;
    TSharedPtr<SEIZoneObjectives> GuestScreen;
    TSharedPtr<FEIFrozenFrame> GuestFrame;
    bool bGuestPending = false;
    struct FSeat
    {
        const TCHAR* Name;
        APlayerController* PC;
        AEITravelMap* Map;
        TSharedPtr<SEIZoneObjectives>& Screen;
        TSharedPtr<FEIFrozenFrame>& Backdrop;
        bool& bPending;
    };
    const FSeat Seats[] = {
        {TEXT("host"), Host, Mode->TravelMap.Get(), Mode->Objectives, Mode->ObjectivesFrame, Mode->bObjectivesPending},
        {TEXT("guest"), Guest, GuestMap, GuestScreen, GuestFrame, bGuestPending}};
    int32 Confirms = 0;
    for (const FSeat& S : Seats)
    {
        const auto Say = [&S](const TCHAR* What) { return FString::Printf(TEXT("%s: %s"), S.Name, What); };
        ON_SCOPE_EXIT {S.Map->bOpen = false; S.Screen.Reset(); S.Backdrop.Reset(); S.bPending = false;};
        const auto Open = [&S, &Confirms]
        {
            SEIZoneObjectives::OpenTravelForSeat(S.PC, S.Map, TEXT("gz2r"), [&Confirms](const FString&, int32, float) { ++Confirms; },
                S.Screen, S.Backdrop, S.bPending);
        };
        // A closed map takes no pick: nothing waits and no frame is taken.
        Open();
        TestFalse(*Say(TEXT("a closed map: nothing waits")), S.bPending);
        TestFalse(*Say(TEXT("a closed map: no frame")), S.Backdrop.IsValid());
        // An open map under a page already up takes no second one.
        S.Map->bOpen = true;
        S.Screen = SNew(SEIZoneObjectives);
        S.Screen->bUp = true;
        Open();
        TestFalse(*Say(TEXT("a page up: nothing waits")), S.bPending);
        S.Screen->bUp = false;
        // A pick waiting for its frame keeps it: a second press takes no new frame.
        S.Backdrop = MakeShared<FEIFrozenFrame>();
        S.bPending = true;
        const FEIFrozenFrame* Pick = S.Backdrop.Get();
        Open();
        TestTrue(*Say(TEXT("the waiting pick keeps its frame")), S.Backdrop.Get() == Pick);
        // The capture's rule (AUD-e7a3ebb), the same on both seats' state: only the pick still waiting, its map open.
        TestTrue(*Say(TEXT("the waiting pick opens its page")), SEIZoneObjectives::TravelPageWanted(Pick, S.Backdrop, S.bPending, S.Map));
        FEIFrozenFrame Other;
        TestFalse(*Say(TEXT("a replaced pick: no page (before: the guest's capture opened it)")),
            SEIZoneObjectives::TravelPageWanted(&Other, S.Backdrop, S.bPending, S.Map));
        S.Map->bOpen = false;
        TestFalse(*Say(TEXT("the map was closed (Stay here): no page")), SEIZoneObjectives::TravelPageWanted(Pick, S.Backdrop, S.bPending, S.Map));
        S.Map->bOpen = true;
        S.bPending = false;
        TestFalse(*Say(TEXT("nothing pending: no page")), SEIZoneObjectives::TravelPageWanted(Pick, S.Backdrop, S.bPending, S.Map));
    }
    // The host's own check is the shared rule.
    Mode->TravelMap->bOpen = true;
    Mode->ObjectivesFrame = MakeShared<FEIFrozenFrame>();
    Mode->bObjectivesPending = true;
    TestTrue(TEXT("host: TravelObjectivesWanted is the shared rule"), Mode->TravelObjectivesWanted(Mode->ObjectivesFrame.Get()));
    Mode->TravelMap->bOpen = false;
    Mode->ObjectivesFrame.Reset();
    Mode->bObjectivesPending = false;
    TestEqual(TEXT("no pick travelled"), Confirms, 0);
    return !HasAnyErrors();
}
#endif
