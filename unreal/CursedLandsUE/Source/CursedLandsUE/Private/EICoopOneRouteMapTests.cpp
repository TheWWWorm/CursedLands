#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EISeatScreens.h"
#include "EICoopGuest.h"
#include "EICoopSessionIdentity.h"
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
        // The game can change the leader or close the map before the captured frame comes back.
        S.Map->BindChoices(true, AEITravelMap::FChoice());
        Open();
        const auto OldOffer = S.Backdrop;
        TestTrue(*Say(TEXT("a real pick has a frame")), OldOffer.IsValid());
        S.Map->OpenOffer = 71;
        TObjectPtr<AEITravelMap> Slot = S.Map;
        TestTrue(*Say(TEXT("a new leader on the same offer keeps this map")),
            AEITravelMap::OpenForSeat(*S.PC, Slot, TEXT("edge"), {}, {}, false, AEITravelMap::FChoice(), 71));
        TestTrue(*Say(TEXT("the page belongs to that same offer")), S.Backdrop == OldOffer && Slot == S.Map);
        TestFalse(*Say(TEXT("a pending page follows the loss of leadership")), S.Screen->bMayConfirm);
        S.Map->BindChoices(true, AEITravelMap::FChoice());
        TestTrue(*Say(TEXT("leadership can be regained on this offer")), S.Screen->bMayConfirm);
        S.Map->Close();
        TestFalse(*Say(TEXT("closing cancels a page still waiting for its frame")), S.bPending || S.Screen->IsUp());
        TestFalse(*Say(TEXT("closing releases the seat's captured frame")), S.Backdrop.IsValid());
        TestFalse(*Say(TEXT("the next map starts without a cover")), S.Map->IsCovered());
        S.Map->bOpen = true;
        TestFalse(*Say(TEXT("the next offer cannot reopen the old page")),
            SEIZoneObjectives::TravelPageWanted(OldOffer.Get(), S.Backdrop, S.bPending, S.Map));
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
// PAR-9f7fc04: the travel map took only Esc; H, quick save and quick load fell to the field, which the open map
// blocks, so they did nothing. travel_map.gd handles them on every peer: H opens the map's guide page, quick save /
// load work in single player only. Both seats now run the one AEICampaignViewController::FieldTravelKey.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTravelKeysTest, "CursedLands.Coop.Architecture.OneTravelKeys",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTravelKeysTest::RunTest(const FString& Parameters)
{
    const FRouteMapWorld Setup;
    if (!TestNotNull(TEXT("isolated world"), Setup.World)) return false;
    auto* Host = Setup.Spawn<AEIPlayerController>();  // the first controller: the map's seat
    auto* Guest = Setup.Spawn<AEICoopSessionPlayerController>();
    AEITravelMap* Map = Setup.Spawn<AEITravelMap>();
    if (!TestTrue(TEXT("seats and map"), Host && Guest && Map)) return false;
    if (Setup.World->GetFirstPlayerController() != Host) Setup.World->AddController(Host);
    const bool bWas = EICoopSessionIdentity::MenuSession();
    ON_SCOPE_EXIT { EICoopSessionIdentity::SetMenuSession(bWas); };
    TestEqual(TEXT("F5 is quick save"), AEITravelMap::KeyAction(EKeys::F5), FString(TEXT("quicksave")));
    TestEqual(TEXT("F8 is quick load"), AEITravelMap::KeyAction(EKeys::F8), FString(TEXT("quickload")));
    TestEqual(TEXT("H is the help key"), AEITravelMap::KeyAction(EKeys::H), FString(TEXT("tutorial_script")));
    TestTrue(TEXT("Escape is the menu's"), AEITravelMap::KeyAction(EKeys::Escape).IsEmpty());

    // Single player: the map's F5 reaches its seat (before: nothing took it).
    EICoopSessionIdentity::SetMenuSession(false);
    TestTrue(TEXT("the map takes F5"), Map->Key(EKeys::F5));
    TestEqual(TEXT("and its seat quick-saves"), Host->FieldTravelQuicks, 1);
    TestTrue(TEXT("the map takes H"), Map->Key(EKeys::H));
    TestEqual(TEXT("and its seat opens the map's help"), Host->FieldTravelHelps, 1);
    // A network game, on either seat: help works, the quick keys are taken and do nothing.
    EICoopSessionIdentity::SetMenuSession(true);
    for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
    {
        const int32 Quicks = Seat->FieldTravelQuicks, Helps = Seat->FieldTravelHelps;
        TestTrue(TEXT("network game: quick save is taken"), Seat->FieldTravelKey(TEXT("quicksave"), false));
        TestTrue(TEXT("network game: quick load is taken"), Seat->FieldTravelKey(TEXT("quickload"), false));
        TestEqual(TEXT("and nothing is saved or loaded"), Seat->FieldTravelQuicks, Quicks);
        TestTrue(TEXT("help works on every seat"), Seat->FieldTravelKey(TEXT("tutorial_script"), true));
        TestEqual(TEXT("help counted"), Seat->FieldTravelHelps, Helps + 1);
        TestFalse(TEXT("other keys stay the field's"), Seat->FieldTravelKey(TEXT("spell1"), false));
    }
    TestEqual(TEXT("the guest sent no quick order"), Guest->GuestQuickSent, 0);
    return !HasAnyErrors();
}

// PAR-8b25809: the guest's travel event dropped the options' cross-island and return-trip fields, so a guest's map drew
// neither button (travel_map.gd shows them on every peer, disabled for all but the leader, over "The party leader
// chooses the destination."). The event now carries every field, and a read-only map's route buttons pick nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTravelExtrasTest, "CursedLands.Coop.Architecture.GuestTravelExtras",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTravelExtrasTest::RunTest(const FString& Parameters)
{
    TArray<FEITravelOption> Sent;
    FEITravelOption Plain, Cross, Back;
    Plain.Zone = TEXT("gz2r"); Plain.Title = TEXT("Swamp"); Plain.Entrance = 2; Plain.Hours = 3.5f;
    Cross.Zone = TEXT("hz1g"); Cross.Title = TEXT("Ingos shore"); Cross.bCross = true;
    Back.Zone = TEXT("gz1g"); Back.Title = TEXT("Village"); Back.ReturnAllod = TEXT("gipath"); Back.bRevisit = true;
    Sent = {Plain, Cross, Back};
    FEICoopGuestEvent Event;
    EICoopGuest::PackTravelOptions(Sent, Event);
    const TArray<FEITravelOption> Got = EICoopGuest::UnpackTravelOptions(Event);
    if (!TestEqual(TEXT("every option reaches the guest"), Got.Num(), 3)) return false;
    for (int32 I = 0; I < 3; ++I)
    {
        const FString Say = FString::Printf(TEXT("option %d "), I);
        TestTrue(Say + TEXT("keeps its zone, title, entrance and hours"), Got[I].Zone == Sent[I].Zone && Got[I].Title == Sent[I].Title
            && Got[I].Entrance == Sent[I].Entrance && FMath::IsNearlyEqual(Got[I].Hours, Sent[I].Hours));
        TestTrue(Say + TEXT("keeps its return allod, revisit and cross-island flags (before: dropped)"),
            Got[I].ReturnAllod == Sent[I].ReturnAllod && Got[I].bRevisit == Sent[I].bRevisit && Got[I].bCross == Sent[I].bCross);
    }
    const FRouteMapWorld Setup;
    if (!TestNotNull(TEXT("isolated world"), Setup.World)) return false;
    AEITravelMap* Map = Setup.Spawn<AEITravelMap>();
    if (!TestNotNull(TEXT("a route map"), Map)) return false;
    int32 Picks = 0;
    Map->Options = Got;
    Map->OnPicked = [&Picks](const FEITravelOption&) { ++Picks; };
    Map->bReadOnly = true;
    TestFalse(TEXT("a guest's return-trip button picks nothing (before: it picked)"), Map->PressExtra(2));
    TestFalse(TEXT("nor its cross-island one"), Map->PressExtra(1));
    TestEqual(TEXT("no pick on the guest's map"), Picks, 0);
    Map->bReadOnly = false;
    TestTrue(TEXT("the leader's button picks"), Map->PressExtra(2));
    TestEqual(TEXT("one pick"), Picks, 1);
    return true;
}
// GPA-spells-1 (Session.camp_available = shop_available or map_open): the camp is available while the route map is open,
// wherever the party stood when it opened, not only in a village.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWorldMapCampTest, "CursedLands.Campaign.Camp.WorldMapCampAvailable",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIWorldMapCampTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("a game instance with the original data"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    UEICampSubsystem* Camp = UEICampSubsystem::Get(World);
    AEITravelMap* Map = World->SpawnActor<AEITravelMap>();
    if (!TestTrue(TEXT("campaign mode, camp and a route map"), Mode && Camp && Map)) return false;
    ON_SCOPE_EXIT { Map->bOpen = false; Mode->TravelMap = nullptr; };
    // Preconditions: a field, not a village, no stand-in and no guest, so only the map can make the camp available.
    if (!TestFalse(TEXT("the isolated zone is not a village"), UEIBriefingSubsystem::IsVillage(Camp))) return false;
    Mode->TravelMap = nullptr;
    if (!TestFalse(TEXT("no map bound: no camp (no stand-in, no guest, no village)"), Camp->CampAvailable())) return false;

    Mode->TravelMap = Map;
    Map->bOpen = false;
    TestFalse(TEXT("the map is bound but shut: no camp"), Camp->CampAvailable());
    // A route offer can arrive before the general world update. Camp opens with the offer.
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    FEISeatScreens Screens;
    if (!TestTrue(TEXT("guest map storage"), Guest && Guest->SeatScreens(Screens) && Screens.Map)) return false;
    *Screens.Map = Map;
    if (!TestFalse(TEXT("guest has no map snapshot yet"), Guest->GuestRecord().bMapOpen)) return false;
    TestFalse(TEXT("guest: a closed map in the field gives no camp"), Guest->FieldCampAvailable());
    Map->bOpen = true;
    TestTrue(TEXT("the route map open: the camp is available in the field (before: a village only)"), Camp->CampAvailable());
    TestTrue(TEXT("guest: the map event has opened its screen"), Guest->SeatMapUp());
    TestTrue(TEXT("guest: the open map offers camp before a snapshot"), Guest->FieldCampAvailable());
    TestTrue(TEXT("guest: the same open map enables Inventory before a bag row"), Guest->FieldInventoryReady());
    Map->bOpen = false;
    TestFalse(TEXT("shut again: the camp is gone"), Camp->CampAvailable());
    TestFalse(TEXT("guest: the closed map also removes the camp"), Guest->FieldCampAvailable());
    TestFalse(TEXT("guest: the field inventory waits for its bag"), Guest->FieldInventoryReady());
    return !HasAnyErrors();
}

#endif
