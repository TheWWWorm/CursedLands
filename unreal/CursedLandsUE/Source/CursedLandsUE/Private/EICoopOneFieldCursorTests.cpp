#if WITH_DEV_AUTOMATION_TESTS
#include "EIControlGuide.h"
#include "EICoopHudState.h"
#include "EICoopSessionPlayerController.h"
#include "EIFormats_cursor.h"
#include "EIGamepadSubsystem.h"
#include "EIHUD.h"
#include "EIOptions.h"
#include "EIPlayerController.h"
#include "EITouchActions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"

namespace
{
UWorld* OneFieldCursorWorld(FAutomationTestBase& Test)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance(); break;}
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!Test.TestNotNull(TEXT("isolated two-seat world"), World)) return nullptr;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (GI) World->SetGameInstance(GI);
    return World;
}
}

// CL-365: Game._update_cursor's gates and facts were written once per seat before the shared ei::cursor::field:
// the host's UpdateGameCursor (EIGameCursor.cpp) and the guest's HUDCursorKind / HUDCursorFacts (EICoopHudInput.cpp,
// EICoopGuestScreens.cpp). The guest drew the scroll arrows in a direct view, where Godot's camera rig does not scroll
// (camera_rig.gd _process hands the camera to direct.apply_camera before _edge_scroll) and the host did not either; the
// host ignored the touch bar's Force move / attack (Game._forced_mode puts touch_force first), the guest its Force move.
// Both seats now run FieldCursorKind, whose shared facts (FieldCursorHover) each seat reads here from the same state.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFieldCursorTest, "CursedLands.Coop.Architecture.OneFieldCursor",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFieldCursorTest::RunTest(const FString& Parameters)
{
    UWorld* World = OneFieldCursorWorld(*this);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host and guest seats"), Host && Guest)) return false;
    if (FPlatformMisc::SupportsTouchInput())
    {
        AddWarning(TEXT("a touch platform has no scroll edges on any seat; the edge cases are skipped"));
    }
    const int32 OldBorder = EIOptions::Get("scroll_border");
    ON_SCOPE_EXIT {EIOptions::Set("scroll_border", OldBorder);};
    EIOptions::Set("scroll_border", 10);
    constexpr int32 W = 800, H = 600;
    constexpr float X = 3.0f, Y = 300.0f;  // on the left edge, halfway down
    const bool bEdges = !FPlatformMisc::SupportsTouchInput();
    const auto View = [&](int32 Mode) {Host->DirectMode = Mode; Guest->DirectMode = Mode;};
    const auto Gesture = [&](bool bOn) {Host->FieldGesture.active = bOn; Guest->FieldGesture.active = bOn;};
    const auto Force = [&](int32 Touch) {Host->TouchForce = Touch; Guest->TouchForce = Touch;};
    const auto Mode = [&](EIFieldTargetMode Target, bool bOn) {Host->SetFieldTargetMode(Target, bOn); Guest->SetFieldTargetMode(Target, bOn);};
    ON_SCOPE_EXIT {View(1); Gesture(false); Force(0); Mode(EIFieldTargetMode::Follow, false); Mode(EIFieldTargetMode::Science, false);};
    Host->Selected.Reset();
    View(1);

    // Both seats read the same facts from the same state; every case checks them alike and against the rule.
    const auto Facts = [&](const TCHAR* When, int32 EdgeX, bool bAlt, bool bCtrl, ei::cursor::FieldHover::Pending Pending, bool bPointer = true)
    {
        ei::cursor::FieldHover HostF, GuestF;
        Host->FieldCursorHover(X, Y, W, H, HostF, bPointer);
        Guest->FieldCursorHover(X, Y, W, H, GuestF, bPointer);
        const auto Say = [When](const TCHAR* Seat, const TCHAR* What) { return FString::Printf(TEXT("%s: %s: %s"), When, Seat, What); };
        const auto Check = [&](const TCHAR* Seat, const ei::cursor::FieldHover& F)
        {
            TestEqual(*Say(Seat, TEXT("the edge across")), int32(F.edgeX), bEdges ? EdgeX : 0);
            TestEqual(*Say(Seat, TEXT("no edge up or down")), int32(F.edgeY), 0);
            TestEqual(*Say(Seat, TEXT("Force move (Alt)")), F.alt, bAlt);
            TestEqual(*Say(Seat, TEXT("Force attack (Ctrl)")), F.ctrl, bCtrl);
            TestEqual(*Say(Seat, TEXT("no aim")), int32(F.aim), -1);
            TestEqual(*Say(Seat, TEXT("the armed choice")), int32(F.pending), int32(Pending));
            TestEqual(*Say(Seat, TEXT("nobody selected")), int32(F.selectedCount), 0);
            TestFalse(*Say(Seat, TEXT("no selection")), F.selected);
        };
        Check(TEXT("host"), HostF);
        Check(TEXT("guest"), GuestF);
        TestEqual(*Say(TEXT("both"), TEXT("the village alike")), GuestF.village, HostF.village);
    };
    using EPending = ei::cursor::FieldHover::Pending;
    Facts(TEXT("tactical at the left edge"), -1, false, false, EPending::None);
    Facts(TEXT("no pointer state (the probes' rule)"), 0, false, false, EPending::None, false);
    // AUD-3fefdea (pad_field.gd rig.pad_no_edge): the pad drives without its pointer, the hidden mouse rests at the
    // edge: no arrow and no scroll on either seat; with the seat's pad pointer on, the edge counts again.
    if (UEIGamepadSubsystem* Pad = UEIGamepadSubsystem::Get(World); TestNotNull(TEXT("the world's pad"), Pad))
    {
        const bool bWasDriving = Pad->State.driving, bWasEnabled = Pad->State.config.enabled;
        ON_SCOPE_EXIT {Pad->State.driving = bWasDriving; Pad->State.config.enabled = bWasEnabled; Host->bGamepadPointer = false; Guest->bGamepadPointer = false;};
        Pad->State.driving = Pad->State.config.enabled = true;
        Host->bGamepadPointer = Guest->bGamepadPointer = false;
        TestTrue(TEXT("the pad drives without a pointer: no edge scroll on either seat"),
            UEIGamepadSubsystem::NoEdgeScroll(Host) && UEIGamepadSubsystem::NoEdgeScroll(Guest));
        // AUD-d83bb06 (unit_panel.gd ignore_hover): nor does the hidden mouse name the unit panel's unit.
        TestTrue(TEXT("the pad drives without a pointer: the unit panel ignores the hover on either seat"),
            UEIGamepadSubsystem::IgnoresHover(Host) && UEIGamepadSubsystem::IgnoresHover(Guest));
        Facts(TEXT("the pad drives without its pointer: no scroll arrow"), 0, false, false, EPending::None);
        Host->bGamepadPointer = Guest->bGamepadPointer = true;
        TestFalse(TEXT("the pad pointer is on: the host's edges count"), UEIGamepadSubsystem::NoEdgeScroll(Host));
        TestFalse(TEXT("the pad pointer is on: the guest's edges count"), UEIGamepadSubsystem::NoEdgeScroll(Guest));
        TestFalse(TEXT("the pad pointer is on: the panel reads its hover"), UEIGamepadSubsystem::IgnoresHover(Host) || UEIGamepadSubsystem::IgnoresHover(Guest));
        Facts(TEXT("the pad's pointer at the edge: the scroll arrow"), -1, false, false, EPending::None);
        Pad->State.driving = false;
        Host->bGamepadPointer = Guest->bGamepadPointer = false;
        Facts(TEXT("the mouse again: the scroll arrow"), -1, false, false, EPending::None);
    }
    View(3);
    Facts(TEXT("first person: no scroll arrow (before: the guest's showed in any view)"), 0, false, false, EPending::None);
    View(2);
    Facts(TEXT("third person: no scroll arrow (before: the guest's showed in any view)"), 0, false, false, EPending::None);
    View(1);
    Gesture(true);
    Facts(TEXT("a held field gesture owns the pointer"), 0, false, false, EPending::None);
    Gesture(false);
    Force(1);
    Facts(TEXT("the touch bar's Force move (before: the host ignored it)"), -1, true, false, EPending::None);
    Force(2);
    Facts(TEXT("the touch bar's Force attack (before: the host ignored it)"), -1, false, true, EPending::None);
    // AUD-5d20d7b: an aim armed with the touch force. The cursor shows the order the click gives (forcedMode: the
    // touch force first); before, the cursor read the aim's attack image while the click moved the party.
    Host->WheelAim = Guest->WheelAim = 4;
    ON_SCOPE_EXIT {Host->WheelAim = Guest->WheelAim = -1;};
    Force(1);
    Facts(TEXT("Force move over an armed aim: the move cursor"), -1, true, false, EPending::None);
    Force(2);
    Facts(TEXT("Force attack over an armed aim: the attack cursor"), -1, false, true, EPending::None);
    Host->WheelAim = Guest->WheelAim = -1;
    Force(0);
    Mode(EIFieldTargetMode::Follow, true);
    Facts(TEXT("Follow armed"), -1, false, false, EPending::Follow);
    Mode(EIFieldTargetMode::Follow, false);
    Mode(EIFieldTargetMode::Science, true);
    Facts(TEXT("Use/Steal armed"), -1, false, false, EPending::Science);
    Mode(EIFieldTargetMode::Science, false);

    // The host's whole rule at its own pointer (no unit, no interface): the arrow at the edge only in the tactical view.
    const bool bOpen = EIControlGuide::LocalUIAvailable(*Host, false);
    if (!bOpen) AddWarning(TEXT("the window is not active: every seat shows the plain arrow; only the shared facts are checked"));
    Host->PlacedCursor = FVector2D(X, Y);
    ON_SCOPE_EXIT {Host->PlacedCursor.Reset();};
    View(1);
    TestEqual(TEXT("host, tactical at the edge: the scroll arrow"), int32(Host->FieldCursorKind(X, Y, W, H)),
        int32(bOpen && bEdges ? ei::cursor::Left : ei::cursor::Default));
    View(3);
    TestEqual(TEXT("host, first person at the edge: no scroll arrow"), int32(Host->FieldCursorKind(X, Y, W, H)), int32(ei::cursor::Default));
    View(1);
    // A guest seat with no field yet (no context, no replicas) draws the plain arrow (SeatCursorCovered).
    TestEqual(TEXT("a guest seat with no field yet: the plain arrow"), int32(Guest->FieldCursorKind(X, Y, W, H)), int32(ei::cursor::Default));
    return true;
}

// PAR-f8c713d: the touch aim popup marks the seat's armed part every frame, as touch_actions.gd set_pressed_no_signal
// (game.touch_aim == i); before, a part was lit only by its own press, and a reopened popup marked nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneTouchAimLitTest, "CursedLands.Coop.Architecture.OneTouchAimLit",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneTouchAimLitTest::RunTest(const FString& Parameters)
{
    UWorld* World = OneFieldCursorWorld(*this);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host and guest seats"), Host && Guest)) return false;
    ON_SCOPE_EXIT {Host->WheelAim = Guest->WheelAim = -1;};
    for (const bool bHost : {true, false})
    {
        const FString N = bHost ? TEXT("host") : TEXT("guest");
        AEICampaignViewController* Seat = bHost ? static_cast<AEICampaignViewController*>(Host) : Guest;
        TSharedRef<SEITouchActions> Bar = SNew(SEITouchActions).Controller(Seat);
        int32& Armed = bHost ? Host->WheelAim : Guest->WheelAim;
        Armed = 0;  // "Head" armed before the popup opens again
        Bar->ToggleAim();
        if (!TestTrue(N + TEXT(": the aim popup is open"), Bar->IsPopupOpen() && Bar->IsAimOpen())) continue;
        TestTrue(N + TEXT(": the armed Head is lit on reopening (before: nothing)"), Bar->EntryLit(TEXT("Head")));
        TestFalse(N + TEXT(": Body is not"), Bar->EntryLit(TEXT("Body")));
        Armed = 4;
        TestTrue(N + TEXT(": the light follows the armed part"), Bar->EntryLit(TEXT("L leg")) && !Bar->EntryLit(TEXT("Head")));
        Armed = -1;
        TestFalse(N + TEXT(": nothing armed, nothing lit"), Bar->EntryLit(TEXT("L leg")));
    }
    return !HasAnyErrors();
}

// CL-364: WikiPointerContext (EIWikiFlow.cpp) wrote the F7 lookup order out once for a guest and once for the host:
// the item under the pointer, the interface's own key, then off the interface the creature under it. Godot runs one
// GameHUD._unhandled_key_input on every peer (WikiContext.hovered, then WikiContext.for_unit). Both seats now run
// FieldWikiContextAt; only the pointer and the unit's prototype are theirs. Each seat here has its own HUD with the
// same belt and spell cells.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneWikiPointerContextTest, "CursedLands.Coop.Architecture.OneWikiPointerContext",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneWikiPointerContextTest::RunTest(const FString& Parameters)
{
    UWorld* World = OneFieldCursorWorld(*this);
    if (!World) return false;
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* HostHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* GuestHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("host and guest seats with their HUDs"), Host && Guest && HostHud && GuestHud)) return false;
    Host->MyHUD = HostHud; HostHud->PlayerOwner = Host;
    Guest->MyHUD = GuestHud; GuestHud->PlayerOwner = Guest;
    constexpr int32 W = 1280, H = 720;
    for (AEIHUD* Hud : {HostHud, GuestHud})
    {
        Hud->DialSize = 64.0f;
        Hud->BeltItems.Init(FString(), 8);
        Hud->BeltItems[2] = TEXT("potion_heal");
        Hud->SpellCells = {TEXT("Fireball")};
    }
    // A screen point whose HUD lookup answers as wanted (the host's HUD; the guest's is the same).
    const auto Find = [&](TFunctionRef<bool(float, float)> Hit, FVector2D& At)
    {
        for (int32 PY = H - 1; PY >= 0; PY -= 3)
            for (int32 PX = 0; PX < W; PX += 3)
                if (Hit(float(PX), float(PY))) {At = FVector2D(PX, PY); return true;}
        return false;
    };
    const auto Both = [&](const TCHAR* When, const FVector2D& At, bool bFound, const FString& Page, const FString& Item)
    {
        for (AEICampaignViewController* Seat : TArray<AEICampaignViewController*>{Host, Guest})
        {
            const TCHAR* Name = Seat == Host ? TEXT("host") : TEXT("guest");
            FString GotPage, GotItem;
            TestEqual(*FString::Printf(TEXT("%s: %s: a subject"), When, Name), Seat->FieldWikiContextAt(float(At.X), float(At.Y), W, H, GotPage, GotItem), bFound);
            TestEqual(*FString::Printf(TEXT("%s: %s: the page"), When, Name), GotPage, Page);
            TestEqual(*FString::Printf(TEXT("%s: %s: the item"), When, Name), GotItem, Item);
        }
    };
    FVector2D Belt, Spell;
    if (TestTrue(TEXT("a belt cell on screen"), Find([&](float PX, float PY) { return HostHud->WikiItemAt(PX, PY, W, H) == TEXT("potion_heal"); }, Belt)))
        Both(TEXT("over the belt item"), Belt, true, FString(), TEXT("potion_heal"));
    if (TestTrue(TEXT("a spell cell on screen"), Find([&](float PX, float PY) { return HostHud->WikiItemAt(PX, PY, W, H) == TEXT("spell:Fireball"); }, Spell)))
        Both(TEXT("over the spell cell"), Spell, true, FString(), TEXT("spell:Fireball"));
    // The middle of the screen: no interface and, with no pointer on either seat, no unit under it: the home page.
    Both(TEXT("over the field with no unit"), FVector2D(W / 2, H / 3), false, FString(), FString());
    // No HUD: nothing on either seat.
    Host->MyHUD = nullptr; Guest->MyHUD = nullptr;
    Both(TEXT("without a HUD"), Belt, false, FString(), FString());
    return true;
}
#endif
