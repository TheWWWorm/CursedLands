#if WITH_DEV_AUTOMATION_TESTS
#include "EIControlGuide.h"
#include "EICameraPawn.h"
#include "EIPlayGameMode.h"
#include "EICoopTestSeat.h"
#include "EICoopReplica.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopState.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/Function.h"
#include "UObject/CoreNet.h"

// CL-430: the direct-control guide frame (direct_control.gd's Reticle context and _update_feedback) was two copies: the
// host's UpdateDirectFeedback and a guest's GuestControlGuide, sharing only CombatFeedback. The host ticked its hits on
// the platform clock and built its feedback without the guide's usable; the guest's usable added its own leader checks
// (present, alive, visible, canSelectOwned) over EIControlGuide::Available, which the host's DrawControlGuide used
// alone, and its feedback read the world's pause. Godot runs one _update_feedback and one Reticle on every peer
// (direct_control.gd:52-61, 876-908: leader(), usable(), GameSound.blocked(u), DirectCombat.preview). Both seats now
// run FieldControlGuide over their primitives: the leader's body (the host's unit, the guest's replica fed by the host's
// rows through the packed wire), the pointer, the follow marker, the armed spell's test, the hostility and melee target,
// and the leader held as the authority decides.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopOneControlGuideTest, "CursedLands.Coop.Architecture.OneControlGuide",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopOneControlGuideTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance();break;}
    if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero figure exists"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated two-seat world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};

    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("native campaign mode installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    constexpr int64 Entity = 41, Epoch = 3;
    int64 Serial = 0;
    // The host seat: its controller and the leader it drives in first person (the guest's hero, granted to player 1).
    EICoopTestSeat::Set(World, NM_Standalone);
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto* HostCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    auto* GuestCam = World->SpawnActor<AEICameraPawn>(FVector(1000, -2000, 300), FRotator::ZeroRotator, Spawn);
    if (!TestTrue(TEXT("both field cameras exist"), HostCam && GuestCam)) return false;
    auto* Unit = World->SpawnActor<AEIUnit>(FVector(1200, -2300, 100), FRotator::ZeroRotator, Spawn);
    auto* Host = World->SpawnActor<AEIPlayerController>();
    if (!TestTrue(TEXT("host unit and controller"), Unit && Host)) return false;
    // The isolated world never begins play, so nothing auto-possesses the unit: give it its AI as play would.
    if (!Unit->GetController()) Unit->SpawnDefaultController();
    auto* AI = Cast<AEIUnitAI>(Unit->GetController());
    if (!TestNotNull(TEXT("the leader's AI"), AI)) return false;
    Unit->bPlayerUnit = true;Unit->Prototype = TEXT("Human Hero");
    Unit->Stats.MaxHP = 30;Unit->HP = 20;Unit->Stats.MaxMana = 12;Unit->Mana = 6;
    Host->Selected.Reset();Host->Selected.Add(Unit);
    Host->DirectMode = 3;Host->DirectUnit = Unit;Host->bDirectPointer = false;

    // The guest seat: its controller and the replica the host's rows feed.
    EICoopTestSeat::Set(World, NM_Client);
    auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("guest controller, map and replica"), Guest && Map && Replica)) return false;
    Host->SetPawn(HostCam);
    Host->SetViewTarget(HostCam);
    Guest->HUDCamera = GuestCam;
    Guest->SetViewTarget(GuestCam);
    auto& Client = *Guest->CoopClient;
    Client.Baseline = true;Client.Epoch = Epoch;Client.LocalPlayer = 1;Client.Owned = Entity;
    Guest->ReplicaMap = Map;Guest->bHeldPresentation = true;Guest->bGuestInventoryReady = true;
    auto& Saved = Guest->GuestState;
    Saved.bHero = true;
    Saved.TutorialEpoch = Epoch;
    Saved.TutorialHero = Entity;
    Saved.Hero.Prototype = TEXT("Human Hero");Saved.Hero.HP = 20;Saved.Hero.MaxHP = 30;Saved.Hero.bDead = false;
    Saved.Clock = 1;

    // A row as the host sends it: captured from the unit, through FEICoopMotion::NetSerialize.
    const auto Wire = [&](const FEICoopMotion& In)
    {
        FNetBitWriter Writer(nullptr, 65536);
        FEICoopMotion Copy = In, Out;
        bool bOk = true;
        Copy.NetSerialize(Writer, nullptr, bOk);
        FNetBitReader Reader(nullptr, Writer.GetData(), Writer.GetNumBits());
        Out.NetSerialize(Reader, nullptr, bOk);
        TestTrue(TEXT("the row crosses the packed wire"), bOk && !Reader.IsError());
        return Out;
    };
    auto Meta = EICoopViewWire::Capture(*Unit, Entity, 1);
    Meta.Version = 1;Meta.Owner = 1;Meta.Party = true;Meta.MaxHealth = 30;Meta.MaxStamina = 12;
    Meta.Look.Prototype = TEXT("Human Hero");Meta.Look.Template = Stats.Figure;Meta.Look.Complexion = Stats.Complexion;
    const auto Send = [&]()
    {
        EICoopTestSeat::Set(World, NM_Standalone);
        const auto Row = Wire(EICoopViewWire::CaptureMotion(*Unit, Entity, Meta.Version));
        EICoopTestSeat::Set(World, NM_Client);
        if (++Serial == 1) return Replica->InitializeReadView(EICoopViewWire::Decode(Meta, Epoch), Row, Serial);
        return Replica->ApplyViewMotion(Epoch, Serial, Row) == ei::coopview::Decision::Accepted;
    };
    // The host's unit changed: its row's facts (the action bits) go out in a new metadata version.
    const auto Publish = [&](bool bHeld)
    {
        Unit->bScriptBlocked = bHeld;
        EICoopTestSeat::Set(World, NM_Standalone);
        Meta.EnabledActions = EICoopViewWire::Capture(*Unit, Entity, 1).EnabledActions;
        ++Meta.Version;
        EICoopTestSeat::Set(World, NM_Client);
        return TestTrue(TEXT("the changed row arrives"), Replica->ApplyViewMetadata(Epoch, Meta) == ei::coopview::Decision::Accepted);
    };
    if (!TestTrue(TEXT("the guest's replica takes the host's first row"), Send())) return false;
    Guest->Replicas.Add(Entity, Replica);
    if (!TestNotNull(TEXT("the guest reads its hero's own view"), Guest->GuestOwnView(Entity))) return false;
    TestTrue(TEXT("the guest selects its hero"), Guest->SelectHUD(Entity));
    Guest->DirectMode = 3;Guest->GuestDirect.Entity = Entity;Guest->bDirectPointer = false;
    ON_SCOPE_EXIT {Unit->bScriptBlocked = false;};

    const auto Say = [](const TCHAR* Seat, const FString& What) { return FString::Printf(TEXT("%s: %s"), Seat, *What); };
    const auto Seats = [&](TFunctionRef<void(const TCHAR*, AEICampaignViewController&)> Check)
    {
        Check(TEXT("host"), *Host);
        Check(TEXT("guest"), *Guest);
    };
    // A new engine frame with its feedback due (the isolated world's clock does not run).
    const auto Guide = [](AEICampaignViewController& Seat) -> const FEIControlGuideFrame&
    {
        Seat.FieldGuideFrameAt = 0;
        Seat.FieldGuideDue = 0.0;
        return Seat.FieldControlGuide();
    };

    // Each seat reads its own leader's body: the host its unit, the guest the replica.
    Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
    {
        EIUnitView::Presentation Source;
        float Heading = 0.0f;
        TestTrue(*Say(Seat, TEXT("its leader's body")), PC.SeatDirectSource(Source, Heading) && Source.Actor);
    });

    // Reticle._draw's context, one rule on every seat: active(), the pointer, usable / can_switch as
    // EIControlGuide::Available (before: the guest's usable asked its own leader checks besides).
    for (const bool bPointer : {false, true})
    {
        Host->bDirectPointer = bPointer;Guest->bDirectPointer = bPointer;
        const FString When = bPointer ? TEXT("the pointer shown") : TEXT("mouse look");
        Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
        {
            const FEIControlGuideFrame& Frame = Guide(PC);
            const bool bAvailable = EIControlGuide::Available(PC);
            TestTrue(*Say(Seat, When + TEXT(": a direct view")), Frame.Context.direct);
            TestEqual(*Say(Seat, When + TEXT(": the pointer")), Frame.Context.pointer, bPointer);
            TestEqual(*Say(Seat, When + TEXT(": usable is Available")), Frame.Context.usable, bAvailable);
            TestEqual(*Say(Seat, When + TEXT(": can_switch is Available")), Frame.Context.canSwitch, bAvailable);
            TestEqual(*Say(Seat, When + TEXT(": the reticle")), ei::controlguide::presentation(Frame.Context).reticle,
                bAvailable && !bPointer);
            TestEqual(*Say(Seat, When + TEXT(": the village")), Frame.Village, false);
        });
    }
    Host->bDirectPointer = false;Guest->bDirectPointer = false;
    Host->DirectMode = 1;Guest->DirectMode = 1;
    Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
    {
        TestFalse(*Say(Seat, TEXT("a tactical view: no direct context")), Guide(PC).Context.direct);
    });
    Host->DirectMode = 3;Guest->DirectMode = 3;

    // _hit_until: the leader's blow lands (its contacts grow, the guest's in the host's next row): the hit ticks on both
    // seats, from the same rule (before: the host's on the platform clock, the guest's by its own entity and epoch).
    Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
    {
        TestFalse(*Say(Seat, TEXT("no blow yet: no hit ticks")), Guide(PC).HitMarked);
    });
    ++AI->DirectContacts;
    if (!TestTrue(TEXT("the host's next row carries the contact"), Send())) return false;
    Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
    {
        TestTrue(*Say(Seat, TEXT("the blow lands: the hit ticks")), Guide(PC).HitMarked);
    });

    // GameSound.blocked(u): the leader held by a script, as the authority decides; the host's unit, the guest's view
    // of it (the attack order refused). The authority also rechecks orders at execution (CL-359).
    if (!Publish(false)) return false;
    TestFalse(TEXT("host: a free leader is not held"), Host->SeatDirectLeaderBlocked());
    TestFalse(TEXT("guest: the view's free leader is not held"), Guest->SeatDirectLeaderBlocked());
    if (!Publish(true)) return false;
    TestTrue(TEXT("host: a script holds the leader"), Host->SeatDirectLeaderBlocked());
    TestTrue(TEXT("guest: the published hold blocks direct orders"), Guest->SeatDirectLeaderBlocked());
    TestTrue(TEXT("host: field session is ready"), Host->SeatFieldSession());
    TestFalse(TEXT("guest: no terrain baseline in the isolated world"), Guest->SeatFieldSession());
    TestEqual(TEXT("host: the crosshair resolves the driven body"), Host->SeatUnitKey(Unit), Host->SeatDirectHeld());
    TestEqual(TEXT("guest: the crosshair resolves the driven body"), Guest->SeatUnitKey(Replica), Guest->SeatDirectHeld());
    int32 Shown = 0;
    Seats([&](const TCHAR* Seat, AEICampaignViewController& PC)
    {
        const FEIControlGuideFrame& Frame = Guide(PC);
        if (!ei::controlguide::presentation(Frame.Context).reticle) return;
        ++Shown;
        TestTrue(*Say(Seat, TEXT("a held leader previews nothing")), Frame.Kind == ei::controlguide::Kind::Neutral && Frame.Status.IsEmpty());
    });
    if (!Publish(false)) return false;
    // This replica has rows, but no terrain. The real pair exercises both paused reticles on a loaded map.
    Saved.Clock = 0;
    TestTrue(TEXT("guest: reads the paused host clock"), Guest->SeatFieldPaused());
    TestFalse(TEXT("guest: no preview through the loading cover"), ei::controlguide::presentation(Guide(*Guest).Context).reticle);
    Saved.Clock = 1;
    TestFalse(TEXT("guest: reads the resumed host clock"), Guest->SeatFieldPaused());
    if (EIControlGuide::LocalUIAvailable(*Host))
        TestEqual(TEXT("the ready seat exercised the held preview"), Shown, 1);
    else AddWarning(TEXT("the local UI has no focus for the held preview"));
    return !HasAnyErrors();
}
#endif
