#if WITH_DEV_AUTOMATION_TESTS
// CL-421: F7 over a party face (PartyFaces.wiki_context, party_faces.gd:321 on every peer) asked the host's face strip
// (AEIHUD::WikiContextAt: HostFaceAt / FaceUnits) on every seat, so a co-op seat's own faces (CoopFaceAt) had no
// creature page. FieldWikiContextAt now asks the seat's SeatCursorFace, the face primitive its cursor already uses.
// CL-422: the cursor's attack test (game.gd _update_cursor: world.is_enemy(selected[0], u) on every peer) was the
// host's first selected unit on the host and the guest's hero on a guest (FEICoopGuestView::Hostile). One rule now,
// AEICampaignViewController::FieldEnemyOf: the host asks it, the authority's view carries it per guest unit.
#include "EICampaignViewController.h"
#include "EICoopGameMode.h"
#include "EICoopGuest.h"
#include "EICoopGuestTypes.h"
#include "EICoopPlayerController.h"
#include "EICoopState.h"
#include "EIFormats_hud.h"
#include "EIHostilitySubsystem.h"
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"

namespace
{
UGameInstance* OneFaceWikiGame()
{
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) return Existing->GetGameInstance();
    return nullptr;
}
}

// A co-op seat (AEICoopPlayerController: its faces are CoopFaceAt's, the SeatCursorFace a session guest inherits) on
// the local authority's field, and a host seat whose HUD holds the strip DrawPartyFaces leaves. F7 over each seat's own
// face names that unit's creature page on both; before, the co-op seat got nothing.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneFaceWikiTest, "CursedLands.Coop.Architecture.OneFaceWikiContext",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneFaceWikiTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = OneFaceWikiGame();
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    UGameViewportClient* Viewport = GI->GetGameViewportClient();
    if (!TestTrue(TEXT("the game's viewport"), Viewport && Viewport->GetGameInstance() == GI)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
        .CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ULocalPlayer* Player = nullptr;
    AEICoopPlayerController* Coop = nullptr;
    ON_SCOPE_EXIT
    {
        if (Coop) Coop->Player = nullptr;
        if (Player) {Player->PlayerRemoved(); Player->PlayerController = nullptr; Player->ViewportClient = nullptr;}
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        if (GEngine->GetWorldContextFromWorld(World)) GEngine->DestroyWorldContext(World);
    };
    World->InitializeActorsForPlay(FURL());
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EICoopGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("the co-op authority mode"), World->SetGameMode(URL))) return false;
    auto* Mode = World->GetAuthGameMode<AEICoopGameMode>();
    Coop = World->SpawnActor<AEICoopPlayerController>();
    if (!TestTrue(TEXT("the mode and the co-op seat"), Mode && Coop && World->GetFirstPlayerController() == Coop)) return false;
    Player = NewObject<ULocalPlayer>(GEngine);
    Player->PlayerAdded(Viewport, INDEX_NONE);
    Coop->Player = Player;
    Player->PlayerController = Coop;
    FActorSpawnParameters Spawn;
    Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* Host = World->SpawnActor<AEIPlayerController>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* HostHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* CoopHud = World->SpawnActor<AEIHUD>(FVector::ZeroVector, FRotator::ZeroRotator, Spawn);
    auto* Own = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Other = World->SpawnActor<AEIUnit>(FVector(2200, -3300, 100), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("the host seat, both HUDs and two party bodies"), Host && HostHud && CoopHud && Own && Other)) return false;
    Host->MyHUD = HostHud; HostHud->PlayerOwner = Host;
    Coop->MyHUD = CoopHud; CoopHud->PlayerOwner = Coop;
    for (AEIUnit* Unit : {Own, Other})
    {
        Unit->bPlayerUnit = true; Unit->Prototype = TEXT("Human Hero"); Unit->Stats.MaxHP = 30; Unit->HP = 20;
        Unit->SetNameSource(TEXT("Face unit"), {ei::unitview::NameKind::Literal, "Face unit"});
    }
    auto& State = *Mode->CoopAuthority;
    const ei::coop::Manifest Manifest{3, "cursed_lands", "fixture-content", ei::coopview::Rules};
    State.Core = MakeUnique<ei::coop::Authority>(Manifest);
    State.Core->begin_world(1, "gz1g", {0, 0, 100, 100});
    State.Core->grant(10, 0);
    State.Core->grant(20, 1);
    State.Core->allow_world_commands();
    State.Entities.Add(10, Own); State.Entities.Add(20, Other);
    State.HostEntity = 10; State.GuestEntity = 20; State.Loaded = true;
    Coop->RefreshHUD();
    if (!TestTrue(TEXT("the co-op seat reads its field"), ei::coophud::valid(Coop->HUDContext()))) return false;
    const ei::unitview::Record* OwnView = Coop->HUDView(10);
    if (!TestTrue(TEXT("the seat's own unit's record with its prototype"), OwnView && !OwnView->appearance.prototype.empty())) return false;
    const FString CoopPage = TEXT("creature/") + FString(UTF8_TO_TCHAR(OwnView->appearance.prototype.c_str())).ToLower();

    constexpr int32 W = 1280, H = 720;
    const auto Find = [&](int32 Step, TFunctionRef<bool(float, float)> Hit, FVector2D& At)
    {
        for (int32 PY = H - 1; PY >= 0; PY -= Step)
            for (int32 PX = 0; PX < W; PX += Step)
                if (Hit(float(PX), float(PY))) {At = FVector2D(PX, PY); return true;}
        return false;
    };
    FVector2D CoopAt = FVector2D::ZeroVector, HostAt = FVector2D::ZeroVector;
    if (TestTrue(TEXT("the co-op seat's own face on screen"),
        Find(4, [&](float PX, float PY) { return CoopHud->FieldFaceKeyAt(*Coop, PX, PY, W, H) == 10; }, CoopAt)))
    {
        FString Page, Item;
        TestTrue(TEXT("co-op seat: its own face is a subject (before: only the host's strip was asked)"),
            Coop->FieldWikiContextAt(float(CoopAt.X), float(CoopAt.Y), W, H, Page, Item));
        TestEqual(TEXT("co-op seat: the face's creature page"), Page, CoopPage);
        TestEqual(TEXT("co-op seat: no item"), Item, FString());
    }
    // The host's strip as DrawPartyFaces leaves it: one cell and its unit.
    HostHud->DrawnFaces.Cells.assign(1, ei::hud::faceCell(0, 1));
    HostHud->DrawnFaces.Faces.Add({AEIPlayerController::KeyOf(Own), Own, true});
    HostHud->FacesDrawn = 1;
    if (TestTrue(TEXT("the host's face on screen"),
        Find(2, [&](float PX, float PY) { return HostHud->DrawnFaceAt(float(W), float(H), PX, PY) == 0; }, HostAt)))
    {
        TestTrue(TEXT("host: the face's unit at the seat's viewport size"), HostHud->FaceUnitAt(float(HostAt.X), float(HostAt.Y), float(W), float(H)) == Own);
        FString Page, Item;
        TestTrue(TEXT("host: its face is a subject"), Host->FieldWikiContextAt(float(HostAt.X), float(HostAt.Y), W, H, Page, Item));
        TestEqual(TEXT("host: the face's creature page"), Page, FString(TEXT("creature/human hero")));
        TestEqual(TEXT("host: no item"), Item, FString());
    }
    return !HasAnyErrors();
}

// A guest's party: its hero (hostile to the enemy's side) and a companion at peace with that side (a tamed side,
// world.is_enemy_side's "peace"). Whichever unit is selected first, the host's rule (FieldEnemyOf) and a guest's read
// of the authority's view (AddPartyHostile into PartyHostile, PartyHostileTo for its first selected unit) agree; the
// old guest answered from its hero's list for any selection, so with the companion first it showed the attack cursor.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneCursorHostilityTest, "CursedLands.Coop.Architecture.OneCursorHostility",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneCursorHostilityTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
        .ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    if (UGameInstance* GI = OneFaceWikiGame()) World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false); GEngine->DestroyWorldContext(World);};
    auto* Hostility = UEIHostilitySubsystem::Get(World);
    if (!TestNotNull(TEXT("world hostility service"), Hostility)) return false;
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
    TestFalse(TEXT("nobody selected: no hostility"), AEICampaignViewController::FieldEnemyOf(nullptr, Enemy));

    // The authority's view for this guest, as PublishGuest builds it over the field's units.
    constexpr int64 HeroId = 1, CompanionId = 2, EnemyId = 3;
    const TArray<TPair<const AEIUnit*, int64>> Party{{Hero, HeroId}, {Companion, CompanionId}};
    FEICoopGuestView View;
    for (const auto& Entry : TArray<TPair<const AEIUnit*, int64>>{{Hero, HeroId}, {Companion, CompanionId}, {Enemy, EnemyId}})
        EICoopGuest::AddPartyHostile(Party, Entry.Key, Entry.Value, View.PartyHostile);
    TestTrue(TEXT("the hero's list holds the enemy (the old guest's one list)"), View.PartyHostileTo(HeroId, EnemyId));

    struct FCase {const TCHAR* Name; TArray<AEIUnit*> Selected; bool bHostile;};
    for (const FCase& Case : TArray<FCase>{{TEXT("the hero first"), {Hero, Companion}, true},
        {TEXT("the companion first (before: the guest's hero answered)"), {Companion, Hero}, false},
        {TEXT("the companion alone"), {Companion}, false}, {TEXT("nobody"), {}, false}})
    {
        const AEIUnit* First = Case.Selected.IsEmpty() ? nullptr : Case.Selected[0];
        const bool bHost = AEICampaignViewController::FieldEnemyOf(First, Enemy);
        const int64 FirstId = First == Hero ? HeroId : First == Companion ? CompanionId : 0;
        const bool bGuest = FirstId != 0 && View.PartyHostileTo(FirstId, EnemyId);
        TestEqual(FString::Printf(TEXT("%s: the host's cursor hostility"), Case.Name), bHost, Case.bHostile);
        TestEqual(FString::Printf(TEXT("%s: a guest's, from the authority's view"), Case.Name), bGuest, Case.bHostile);
    }
    return !HasAnyErrors();
}
#endif
