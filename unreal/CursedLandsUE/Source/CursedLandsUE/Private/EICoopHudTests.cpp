#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopGameMode.h"
#include "EICoopPlayerController.h"
#include "EICameraPawn.h"
#include "EICoopState.h"
#include "EIHUD.h"
#include "EIDaylightSubsystem.h"
#include "EIUnit.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "EIOptions.h"
#include "EIGamepadSubsystem.h"
#include "EIGamepadWheel.h"
#include "EIUnitPanelDetails.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPanelGaitSpeedTest,"CursedLands.Coop.Player.PanelGaitSpeed",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext)|EAutomationTestFlags::EngineFilter)
bool FEIPanelGaitSpeedTest::RunTest(const FString& Parameters)
{
    // AUD-e355c89: the Attributes speed of a party unit took a one-off running move (bRunning) for the gait. The
    // panel both seats show (EIBuildPanelDetails) reads the selected gait, as the original's per-unit gait slot.
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    ON_SCOPE_EXIT{World->DestroyWorld(false);};
    AEIUnit* U=World->SpawnActor<AEIUnit>();
    if(!TestNotNull(TEXT("unit"),U))return false;
    U->Body.empty=true;U->Stats.RaceWalk=0.16f;U->Stats.RaceRun=0.40f;U->Stats.TuningMove=1.0f;U->Stance=0;
    const auto Speed=[&]{return EIBuildPanelDetails(*U,true).Attributes.Speed;};
    U->bGaitRun=false;U->bRunning=false;const float Walk=Speed();
    U->bRunning=true;
    TestEqual(TEXT("a walking hero's one-off run keeps the walk speed (before: the run's)"),Speed(),Walk);
    U->bGaitRun=true;
    TestTrue(TEXT("the selected run gait shows the run speed"),Speed()>Walk);
    U->bRunning=false;
    TestTrue(TEXT("between moves too"),Speed()>Walk);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPadWheelModifierTest,"CursedLands.Coop.Player.PadWheelModifier",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext)|EAutomationTestFlags::EngineFilter)
bool FEIPadWheelModifierTest::RunTest(const FString& Parameters)
{
    // AUD-a0a5146: confirming a wheel entry cleared the held input before running it, so a spell or belt use with the
    // modifier held took the plain path. Both seats' pad actions read ActionModifier, which keeps it for the entry.
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    ON_SCOPE_EXIT{World->DestroyWorld(false);};
    auto* Pad=World->GetSubsystem<UEIGamepadSubsystem>();
    if(!TestNotNull(TEXT("pad"),Pad))return false;
    for(bool Held:{true,false})
    {
        Pad->Wheel=SNew(SEIGamepadWheel);
        Pad->Wheel->bOpen=true;
        bool Ran=false,Seen=!Held;
        SEIGamepadWheel::FItem Item;Item.Label=TEXT("spell");Item.Run=[&]{Ran=true;Seen=Pad->ActionModifier();};
        Pad->Wheel->Items.Add(Item);Pad->Wheel->Selected=0;
        Pad->State.clear();
        if(Held)Pad->State.press("mod",0,ei::pad::Route::Field,1);
        Pad->CloseWheel(true);
        TestTrue(TEXT("the picked entry ran"),Ran);
        TestEqual(Held?TEXT("the held modifier reaches the entry (before: cleared)"):TEXT("no modifier, none seen"),Seen,Held);
        TestFalse(TEXT("after the entry the live state answers again"),Pad->ActionModifier());
        Pad->Wheel.Reset();
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopHudPlayerTest,"CursedLands.Coop.Player.NormalHUD",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter | EAutomationTestFlags::NonNullRHI)
bool FEICoopHudPlayerTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI=nullptr;
    if(GEngine)for(const auto& Context:GEngine->GetWorldContexts())if(auto W=Context.World();W && W->GetGameInstance()){GI=W->GetGameInstance();break;}
    if(!TestNotNull(TEXT("real loaded game instance"),GI))return false;
    auto Viewport=GI->GetGameViewportClient();if(!TestTrue(TEXT("actual viewport identity"),Viewport && Viewport->GetGameInstance()==GI))return false;
    auto Data=GI->GetSubsystem<UEIGameDataSubsystem>();FString DataError;
    if(!TestTrue(TEXT("actual spells database opened for native HUD requirements"),
        Data && Data->EnsureOpen(UEIGameDataSubsystem::DefaultRoot(),DataError) && Data->Game().db!=nullptr))return false;
    const auto Healing=ei::spells::parse(*Data->Game().db,"healing");
    if(!TestTrue(TEXT("real healing prototype targets a unit, not a ground point"),
        Healing.proto && !Healing.point && (Healing.flags&0x10000000u)!=0))return false;
    TestNull(TEXT("zt7 is a tutorial topic, never a spells database prototype"),ei::spells::parse(*Data->Game().db,"zt7").proto);
    const int32 PlayerCount=GI->GetNumLocalPlayers();const auto OriginalWorld=GI->GetWorld();
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("actual isolated actor world"),World))return false;
    auto& Context=GEngine->CreateNewWorldContext(EWorldType::Game);Context.SetCurrentWorld(World);World->SetGameInstance(GI);
    const auto OriginalCursor = Viewport->GetSoftwareCursorWidget(EMouseCursor::Custom);
    ULocalPlayer* Player=nullptr;AEICoopPlayerController* PC=nullptr;
    ON_SCOPE_EXIT
    {
        Viewport->SetSoftwareCursorWidget(EMouseCursor::Custom, OriginalCursor);
        if(PC)PC->Player=nullptr;
        if(Player){Player->PlayerRemoved();Player->PlayerController=nullptr;Player->ViewportClient=nullptr;}
        const bool Begun=World->HasBegunPlay();TestEqual(TEXT("fixture EndPlay before destruction"),World->EndPlay(EEndPlayReason::Quit),Begun);
        World->DestroyWorld(false);if(GEngine->GetWorldContextFromWorld(World))GEngine->DestroyWorldContext(World);
        TestNull(TEXT("fixture context removed"),GEngine->GetWorldContextFromWorld(World));
        TestTrue(TEXT("no shared game-instance context rebind or player-slot mutation"),GI->GetWorld()==OriginalWorld && GI->GetNumLocalPlayers()==PlayerCount);
    };
    // Initialize registration before controllers. Install an actual authority
    // mode afterwards without invoking opt-in InitGame/StartPlay or listening.
    // This is a local actor/component test; real transport has separate cases.
    World->InitializeActorsForPlay(FURL());
    TestTrue(TEXT("actors initialized without rebinding OwningGameInstance"),World->AreActorsInitialized() && Context.OwningGameInstance==nullptr);
    FURL URL(nullptr,TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EICoopGameMode"),TRAVEL_Absolute);
    if(!TestTrue(TEXT("actual world authority mode installed"),World->SetGameMode(URL)))return false;
    auto Mode=World->GetAuthGameMode<AEICoopGameMode>();PC=World->SpawnActor<AEICoopPlayerController>();
    if(!TestTrue(TEXT("actual registered mode/controller"),Mode && PC && PC->IsActorInitialized() && World->GetFirstPlayerController()==PC))return false;
    TestTrue(TEXT("normal mode chooses the real game HUD class"),Mode->HUDClass==AEIHUD::StaticClass());
    Player=NewObject<ULocalPlayer>(GEngine);Player->PlayerAdded(Viewport,INDEX_NONE);PC->Player=Player;Player->PlayerController=PC;
    TestTrue(TEXT("native local player satisfies Engine ClassWithin and reciprocal identity"),Player->GetOuter()->IsA(Player->GetClass()->ClassWithin) && Player->GetPlayerController(World)==PC && Player->GetGameInstance()==GI);
    PC->ClientSetHUD(Mode->HUDClass);auto HUD=Cast<AEIHUD>(PC->GetHUD());
    if(!TestNotNull(TEXT("actual controller owns ordinary game HUD"),HUD))return false;
    FActorSpawnParameters Spawn;Spawn.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
    auto Own=World->SpawnActor<AEIUnit>(FVector(1200,-2300,100),FRotator::ZeroRotator,Spawn);
    auto Other=World->SpawnActor<AEIUnit>(FVector(2200,-3300,100),FRotator::ZeroRotator,Spawn);
    if(!TestTrue(TEXT("actual owned/foreign gameplay bodies"),Own && Other))return false;
    Other->ScriptId = 666666;
    TestTrue(TEXT("the Curse is red in gz20g with no living observer"),Other->IsRedOnMinimap(nullptr,TEXT("gz20g")));
    TestFalse(TEXT("the same identifier in a different zone has ordinary hostility"),Other->IsRedOnMinimap(nullptr,TEXT("gz19g")));
    Other->ScriptId = 0;
    TestFalse(TEXT("a neutral unit in the ending chamber keeps its normal color"),Other->IsRedOnMinimap(nullptr,TEXT("gz20g")));
    for(auto Unit:{Own,Other})
    {
        Unit->bPlayerUnit=true;Unit->Prototype=TEXT("Human Hero");Unit->Stats.MaxHP=30;Unit->HP=20;Unit->Stats.MaxMana=1000;Unit->Mana=1000;
        Unit->Stats.Intel=100;Unit->Skills.Init(100,6);
        Unit->Spells={TEXT("zt7")};
        TestFalse(TEXT("known tutorial topic cannot satisfy real native spell requirements"),Unit->CanUseSpell(TEXT("zt7")));
        Unit->Spells={TEXT("healing")};Unit->SetNameSource(TEXT("HUD unit"),{ei::unitview::NameKind::Literal,"HUD unit"});
    }
    auto& State=*Mode->CoopAuthority;const ei::coop::Manifest Manifest{3,"cursed_lands","fixture-content",ei::coopview::Rules};
    State.Core=MakeUnique<ei::coop::Authority>(Manifest);State.Core->begin_world(1,"gz1g",{0,0,100,100});State.Core->grant(10,0);State.Core->grant(20,1);State.Core->allow_world_commands();
    State.Entities.Add(10,Own);State.Entities.Add(20,Other);State.HostEntity=10;State.GuestEntity=20;State.Loaded=true;
    PC->RefreshHUD();
    TestTrue(TEXT("real host context uses actual local identity and server ledger"),PC->HUDContext().ready && PC->HUDContext().player==0 && PC->HUDContext().epoch==1);
    TestTrue(TEXT("initial normal selection contains owned hero only"),PC->HUDSelection().selected()==std::vector<uint64_t>{10});
    TestFalse(TEXT("normal selection refuses foreign hero"),PC->SelectHUD(20));
    {
        // PAR-5ed02a7: the shared FieldFaceClick on this seat (the guest's SeatSelectClicked): Shift on an own face
        // toggles its unit, as game.exe ToggleMember (0x6379a0); a plain click selects it alone. Before, Shift replaced.
        auto Mate=World->SpawnActor<AEIUnit>(FVector(1300,-2300,100),FRotator::ZeroRotator,Spawn);
        if(!TestNotNull(TEXT("a second own unit"),Mate))return false;
        Mate->bPlayerUnit=true;Mate->Prototype=TEXT("Human Hero");Mate->Stats.MaxHP=30;Mate->HP=20;
        State.Core->grant(30,0);State.Entities.Add(30,Mate);PC->RefreshHUD();
        const auto Face=[&](bool bAdd){PC->FieldLastFace=0;PC->FieldLastFaceTime=-1.0;return PC->FieldFaceClick(30,Mate,true,bAdd);};
        const int32 Said=PC->FieldSelectedSaid;  // PAR-67988e6: the shared "Selected" of a face that ends chosen
        TestTrue(TEXT("Shift+face is a click"),Face(true)==EIFaceClick::Click);
        TestTrue(TEXT("Shift+face adds the unit to the selection"),PC->HUDSelection().selected()==std::vector<uint64_t>{10,30});
        TestEqual(TEXT("guest: the added unit says Selected (before: silent)"),PC->FieldSelectedSaid,Said+1);
        Face(true);
        TestTrue(TEXT("Shift+face again takes it out"),PC->HUDSelection().selected()==std::vector<uint64_t>{10});
        TestEqual(TEXT("guest: one taken out says nothing"),PC->FieldSelectedSaid,Said+1);
        Face(false);
        TestTrue(TEXT("a plain face click selects it alone"),PC->HUDSelection().selected()==std::vector<uint64_t>{30});
        TestEqual(TEXT("guest: and it says Selected"),PC->FieldSelectedSaid,Said+2);
        TestTrue(TEXT("the hero again"),PC->SelectHUD(10) && PC->HUDSelection().selected()==std::vector<uint64_t>{10});
        PC->FieldLastFace=0;PC->FieldLastFaceTime=-1.0;
        State.Entities.Remove(30);State.HUDViews.erase(30);Mate->Destroy();PC->RefreshHUD();
    }
    TestTrue(TEXT("foreign inspect uses readonly record without borrowing ownership"),PC->InspectHUD(20) && PC->HUDSelection().selected()==std::vector<uint64_t>{10});
    int32 W=0,H=0;PC->GetViewportSize(W,H);if(!TestTrue(TEXT("actual viewport dimensions for normal UI hit testing"),W>0 && H>0))return false;
    auto Cells=ei::coophud::faces({{PC->HUDView(10),true,0},{PC->HUDView(20),true,1}},PC->HUDContext());
    if(!TestEqual(TEXT("both actual player faces represented"),int32(Cells.size()),2))return false;
    const auto Foreign=ei::coophud::pixels(Cells[1].cell,float(W),float(H));const float X=Foreign.x+Foreign.w*.5f,Y=Foreign.y+Foreign.h*.5f;
    TestTrue(TEXT("foreign face consumes normal HUD click"),HUD->ClickHud(X,Y));
    TestTrue(TEXT("foreign face single click preserves command selection"),PC->HUDSelection().selected()==std::vector<uint64_t>{10});
    TestTrue(TEXT("foreign double click uses normal follow action"),HUD->ClickHud(X,Y) && PC->HUDSelection().followed()==20);
    {
        // CL-532: the shared routing's unit panel body (UnitPanel._has_point, 185 x 225) takes the press on every seat;
        // the guest's own copy stopped at 180 x 220.
        const float K=ei::hud::topScale(float(W),float(H));
        TestTrue(TEXT("the unit panel's body edge takes a guest's press"),HUD->ClickHud(183.f*K,223.f*K));
        TestFalse(TEXT("past the body the press reaches the field"),HUD->ClickHud(188.f*K,300.f*K));
    }
    if (auto* Day = UEIDaylightSubsystem::Get(World))
    {
        const auto PreviousZone = Day->Zone;
        ON_SCOPE_EXIT { Day->Zone = PreviousZone; };
        Day->Zone.type = "brief";
        TestFalse(TEXT("campaign briefing removes field widgets"), HUD->FieldWidgetsVisible());
        TestEqual(TEXT("a hidden portrait cannot aim at an ally"), HUD->FieldFaceKeyAt(*PC,X,Y,W,H), uint64(0));
        TestFalse(TEXT("a hidden unit panel cannot consume a village click"), HUD->ClickHud(5,5));
        TestFalse(TEXT("a hidden panel does not override the village cursor"), HUD->CursorOverHud(5,5,W,H));
    }
    if(!TestTrue(TEXT("actual native spell requirements permit known fixture spell"),Own->CanUseSpell(TEXT("healing"))))return false;
    PC->HUDSpell(0);if(!TestTrue(TEXT("normal spell key arms only owned caster"),PC->SeatArmedSpell()==TEXT("healing")))return false;
    TestTrue(TEXT("the hovered party portrait is a legal unit-spell target"),HUD->FieldFaceKeyAt(*PC,X,Y,W,H)==20 && PC->HUDCastRequest(20,nullptr).has_value());
    const FVector Ground(1200,-2300,0);
    TestFalse(TEXT("ground hover is invalid for a unit spell"),PC->HUDCastRequest(0,&Ground).has_value());
    ei::coop::Command NoTarget;NoTarget.actor=10;NoTarget.action=ei::coop::Action::Cast;NoTarget.spell="healing";NoTarget.x=12;NoTarget.y=23;
    TestFalse(TEXT("unit spell on ground is consumed without sending an invalid authority request"),PC->SubmitHUD(NoTarget));
    TestEqual(TEXT("invalid target consumes no sequence"),State.LocalSequence,uint64(0));
    TestTrue(TEXT("armed normal face click targets before selection/follow"),HUD->ClickHud(X,Y));
    if(!TestEqual(TEXT("one normal UI request enters the authority queue"),State.Pending.Num(),1))return false;
    const auto& Input=State.Pending[0];
    TestTrue(TEXT("actual UI cast keeps owned actor and foreign target"),Input.LocalHost && Input.Value.command.actor==10 && Input.Value.command.target==20 && Input.Value.command.action==ei::coop::Action::Cast);
    TestTrue(TEXT("portrait target converts actual UE centimetres to EI metres"),Input.Value.command.x==22 && Input.Value.command.y==33);
    TestTrue(TEXT("successful cast clears targeting without changing selection"),PC->SeatArmedSpell().IsEmpty() && PC->HUDSelection().selected()==std::vector<uint64_t>{10});
    Own->Buffs["fixture-silence"].noCast=true;
    Mode->MetadataFor(10,Own);
    const auto* Silenced=PC->HUDView(10);
    TestTrue(TEXT("a temporary silence preserves learned-spell usability in the HUD view"),
        Silenced && Silenced->spells.size()==1 && Silenced->spells[0].usable);
    PC->HUDSpell(0);
    TestTrue(TEXT("silenced spell cannot arm or dispatch"),PC->SeatArmedSpell().IsEmpty() && State.Pending.Num()==1);
    Own->Buffs.clear();
    Mode->MetadataFor(10,Own);
    PC->HUDSpell(0);
    TestTrue(TEXT("spell can be aimed when silence wears off"),PC->HUDCastRequest(20,nullptr).has_value());
    PC->CancelHUDTarget();
    {
        const int32 Queued=State.Pending.Num();
        PC->SelfCastKey={};
        PC->HUDSpell(0);
        TestTrue(TEXT("the field aim previews a self cast"),PC->FieldCanAimPending(10));
        TestEqual(TEXT("preview starts no self-cast hold"),PC->SelfCastKey.Caster,uint64(0));
        TestTrue(TEXT("the field aim submits a self cast"),PC->FieldAimPending(10, nullptr));
        TestEqual(TEXT("direct aim and the portrait cast start the same self-cast hold"),PC->SelfCastKey.Caster,uint64(10));
        TestEqual(TEXT("one submission from the field"),State.Pending.Num(),Queued+1);
        State.Pending.SetNum(Queued);
        PC->SelfCastKey={};
    }
    {
        // CL-468: the spell keys run game.gd _spell_shortcut on this seat as on every other (FieldSpellShortcut): the
        // first tap picks the spell, the second casts a friendly one on the caster (the double tap's self-cast).
        const int32 OldTap=EIOptions::Get("spell_double_tap_self");
        ON_SCOPE_EXIT{EIOptions::Set("spell_double_tap_self",OldTap);};
        EIOptions::Set("spell_double_tap_self",1);
        FString Spell;
        TestTrue(TEXT("the shortcut reads the caster's spell on this seat"),PC->SeatCasterSpell(10,0,Spell) && Spell==TEXT("healing"));
        const int32 Queued=State.Pending.Num(),Taps=PC->SpellDoubleTaps;
        PC->FieldSpellShortcut(0,false);
        TestTrue(TEXT("the first tap picks the spell"),PC->SeatArmedSpell()==TEXT("healing") && State.Pending.Num()==Queued);
        PC->FieldSpellShortcut(0,false);
        TestEqual(TEXT("the second tap casts on the caster"),PC->SpellDoubleTaps,Taps+1);
        if(TestEqual(TEXT("one cast request"),State.Pending.Num(),Queued+1))
            TestTrue(TEXT("the cast's target is the caster"),State.Pending.Last().Value.command.actor==10 && State.Pending.Last().Value.command.target==10);
        State.Pending.SetNum(Queued);
        PC->CancelHUDTarget();
    }
    const uint64 Sequence=State.LocalSequence;
    ei::coop::Command Forged;Forged.action=ei::coop::Action::Stop;Forged.actor=20;
    TestFalse(TEXT("foreign actor never reaches native queue through HUD facade"),PC->SubmitHUD(Forged));TestEqual(TEXT("foreign UI input consumes no authority sequence"),State.LocalSequence,Sequence);
    // S stops in the classic key layout; with the modern camera's WASD it pans and stops nothing (the guest playtest
    // fix): the profile's layout must not decide this check.
    const int32 OldStyle=EIOptions::Get("camera_style"),OldWasd=EIOptions::Get("cam_wasd");
    ON_SCOPE_EXIT{EIOptions::Set("camera_style",OldStyle);EIOptions::Set("cam_wasd",OldWasd);};
    EIOptions::Set("camera_style",1);EIOptions::Set("cam_wasd",1);
    PC->HUDStop();TestEqual(TEXT("WASD camera: S pans and enqueues no stop"),State.Pending.Num(),1);
    EIOptions::Set("cam_wasd",0);
    PC->HUDStop();TestEqual(TEXT("normal stop key enqueues one owned intent"),State.Pending.Num(),2);
    TestTrue(TEXT("normal stop is server-stamped and owned"),State.Pending.Last().Value.command.actor==10 && State.Pending.Last().Value.command.action==ei::coop::Action::Stop && State.Pending.Last().Value.sequence==Sequence+1);
    {
        // AUD-d6357a2: S steers back in a direct view; it is no tactical Stop there.
        const int32 Queued = State.Pending.Num();
        PC->GuestDirect.Entity = 10;
        PC->HUDStop();
        TestEqual(TEXT("S in a direct view enqueues no stop (before: one Stop per selected unit)"), State.Pending.Num(), Queued);
        PC->GuestDirect.Entity = 0;
    }
    // CL-503: S runs the co-op seats' one stop (SeatStopSelection), which skips a dead selected unit.
    {
        const int32 Pending=State.Pending.Num();
        // CL-514: the local seat's my_units (SeatOwnLiving) counts its living own unit; the base answered none.
        TestTrue(TEXT("the local seat has a living own unit"),PC->FieldHasOwnUnits());
        Own->Kill();State.HUDViews.erase(10);
        const auto* Dead=PC->HUDView(10);
        TestTrue(TEXT("the selected unit's view shows it dead"),Dead && !Dead->alive);
        PC->HUDStop();
        TestEqual(TEXT("S stops no dead unit (before: it stopped every selected record)"),State.Pending.Num(),Pending);
        Own->Rise(1.0f);Own->HP=20;State.HUDViews.erase(10);
        TestTrue(TEXT("the risen unit is selected again"),PC->SelectHUD(10));
    }
    const int32 SavedControlMode = EIOptions::Get("control_mode");
    auto* Pad = UEIGamepadSubsystem::Get(PC);
    if (!TestNotNull(TEXT("local co-op pad input"), Pad)) return false;
    const bool WasDriving = Pad->State.driving;
    ON_SCOPE_EXIT { Pad->State.driving = WasDriving; EIOptions::Keep("control_mode", SavedControlMode); };
    EIOptions::Keep("control_mode", 0);
    Pad->State.driving = true;
    PC->Tick(0.f);
    TestEqual(TEXT("Auto enters third person for the local guest pad"), PC->DirectViewMode(), 2);
    Pad->State.driving = false;
    PC->Tick(0.f);
    TestEqual(TEXT("Auto returns to tactical when the guest uses its keyboard"), PC->DirectViewMode(), 1);
    auto* Camera = PC->HUDCameraPawn();
    if (!TestNotNull(TEXT("local field camera"), Camera)) return false;
    // AUD-e309a92: with Camera follow off a guest's follow is one centring on the place its subject stood at. Before, it
    // was asked for again on every tick, so the view went on after the moving subject.
    {
        const int32 SavedFollow = EIOptions::Get("cam_follow"), SavedStyle = EIOptions::Get("camera_style");
        const FVector Stood = Other->GetActorLocation();
        ON_SCOPE_EXIT
        {
            EIOptions::Set("cam_follow", SavedFollow);
            EIOptions::Set("camera_style", SavedStyle);
            Other->SetActorLocation(Stood);
            PC->StopFollowHUD();
            PC->TickHUD(0.f);
        };
        EIOptions::Set("cam_follow", 0);
        EIOptions::Set("camera_style", 1);
        if (!TestFalse(TEXT("the field takes this seat's camera"), PC->FieldViewBlocked())) return false;
        TestTrue(TEXT("the other hero is followed"), PC->FollowHUD(20));
        PC->PlacedCursor = FVector2D(W / 2, H / 2);
        PC->bShowMouseCursor = true;
        PC->TickHUD(0.f);
        PC->PlacedCursor.Reset();
        const auto Installed = Viewport->GetSoftwareCursorWidget(EMouseCursor::Custom);
        TestTrue(TEXT("the local player owns the viewport"), PC->GetLocalPlayer() == Player && Player->ViewportClient == Viewport);
        TestTrue(TEXT("the tactical guest has the pointer"), PC->bShowMouseCursor);
        TestTrue(TEXT("the guest installs a software cursor"), Installed.IsValid());
        TestTrue(TEXT("the guest uses its own widget"), Installed != OriginalCursor);
        TestEqual(TEXT("the guest selects the game strip"), int32(PC->CurrentMouseCursor.GetValue()), int32(EMouseCursor::Custom));
        TestEqual(TEXT("the guest asks Slate for the game strip"), int32(PC->GetMouseCursor()), int32(EMouseCursor::Custom));
        TestTrue(TEXT("the camera centres once"), Camera->IsCentring() && !Camera->IsFollowing());
        TestTrue(TEXT("on where the hero stood"), Camera->CentringGoal().Equals(Stood, 1.0));
        Other->SetActorLocation(Stood + FVector(500, 0, 0));
        PC->TickHUD(0.f);
        TestTrue(TEXT("the hero walked on: the goal stays (before: it moved along every tick)"), Camera->CentringGoal().Equals(Stood, 1.0));
        TestTrue(TEXT("a second request"), PC->FollowHUD(20));
        PC->TickHUD(0.f);
        TestTrue(TEXT("centres on where it stands now"), Camera->CentringGoal().Equals(Stood + FVector(500, 0, 0), 1.0));
    }
    const int32 SavedZoom = EIOptions::Get("cam_zoom_speed");
    ON_SCOPE_EXIT { EIOptions::Set("cam_zoom_speed", SavedZoom); };
    EIOptions::Set("cam_zoom_speed", 75);
    Camera->SetDistance(2400.f);
    PC->FieldCameraWheel(1.f);
    TestEqual(TEXT("modern guest wheel uses double speed at 75"), Camera->GetCameraDistance(), 2400.f * .85f * .85f, .01f);
    PC->FieldCameraWheel(-1.f);
    TestEqual(TEXT("opposite tactical notch restores distance"), Camera->GetCameraDistance(), 2400.f, .01f);
    TestEqual(TEXT("device changes preserve the Auto preference"), EIOptions::Get("control_mode"), 0);
    // A chosen view is switch_view's: it waits for can_switch (FieldDirectSwitchReady, CL-452; direct_control.gd:309-310),
    // which this world, not the session's, never gives. The option's view is active()'s wants and asks nothing.
    const bool bCanSwitch = PC->FieldDirectSwitchReady();
    PC->SeatPadView(2);PC->Tick(0.f);
    TestEqual(TEXT("manual view selection leaves Auto when the field can switch"), EIOptions::Get("control_mode"), bCanSwitch ? 2 : 0);
    if (!bCanSwitch) {EIOptions::Keep("control_mode", 2);PC->ApplyControlMode();PC->Tick(0.f);}
    TestEqual(TEXT("the third-person option holds"), EIOptions::Get("control_mode"), 2);
    TestEqual(TEXT("normal controller enters direct targeting"),PC->DirectViewMode(),2);
    FMinimalViewInfo BeforeWheel, AfterWheel;
    Camera->CalcCamera(0.f, BeforeWheel);
    PC->FieldCameraWheel(1.f);
    Camera->CalcCamera(0.f, AfterWheel);
    // CL-495: the shoulder zoom asks direct_control.gd handle_input's gate (FieldDirectControlAllowed), which this
    // isolated world may refuse (the pad's field gate); the tactical distance is kept either way.
    TestEqual(TEXT("shoulder wheel moves the eye forward by 30 cm where direct control is allowed"),
        FVector::DotProduct(AfterWheel.Location - BeforeWheel.Location, BeforeWheel.Rotation.Vector()), PC->FieldDirectControlAllowed() ? 30. : 0., .1);
    TestEqual(TEXT("shoulder wheel preserves tactical distance"), Camera->GetCameraDistance(), 2400.f, .01f);
    PC->bDirectPointer = true;
    PC->FieldCameraWheel(-1.f);
    Camera->CalcCamera(0.f, BeforeWheel);
    TestTrue(TEXT("pointer wheel preserves shoulder view"), BeforeWheel.Location.Equals(AfterWheel.Location, .01));
    PC->bDirectPointer = false;
    PC->SeatPadView(3); PC->Tick(0.f);
    PC->FieldCameraWheel(-1.f);
    TestEqual(TEXT("first-person wheel preserves tactical distance"), Camera->GetCameraDistance(), 2400.f, .01f);
    PC->SeatPadView(2); PC->Tick(0.f);
    PC->HUDSpell(0);
    // These teleports occur in one automation frame; invalidate its cached pose.
    const FVector OriginalTarget=Other->GetActorLocation();
    Other->SetActorLocation(Own->GetActorLocation()+FVector((Healing.range+10)*100,0,0));Mode->MetadataFor(20,Other);State.HUDViews.erase(20);
    TestFalse(TEXT("direct cast refuses target outside spell range"),PC->HUDCastRequest(20,nullptr).has_value());
    TestTrue(TEXT("refused direct cast keeps the selected spell"),PC->SeatArmedSpell()==TEXT("healing"));
    Other->SetActorLocation(Own->GetActorLocation()+FVector(100,0,0));Mode->MetadataFor(20,Other);State.HUDViews.erase(20);
    const auto DirectCast=PC->HUDCastRequest(20,nullptr);
    if(TestTrue(TEXT("direct cast admits a nearby target in place"),DirectCast.has_value() && DirectCast->inPlace))
        TestTrue(TEXT("ordered command preserves direct cast mode"),PC->SubmitHUD(*DirectCast) && State.Pending.Last().Value.command.inPlace);
    PC->CancelHUDTarget();Other->SetActorLocation(OriginalTarget);
    State.Core->grant(10,1);Mode->MetadataFor(10,Own);PC->RefreshHUD();
    TestTrue(TEXT("regrant invalidates normal command selection immediately"),PC->HUDSelection().selected().empty());
    const int32 Before=State.Pending.Num();PC->HUDStop();TestEqual(TEXT("unowned normal UI cannot queue a late stop"),State.Pending.Num(),Before);
    State.Loaded=false;PC->RefreshHUD();TestFalse(TEXT("unready normal HUD never enables input"),PC->HUDContext().ready);
    int32 Bodies=0;for(TActorIterator<AEIUnit> It(World);It;++It)++Bodies;
    TestEqual(TEXT("normal readonly UI creates no extra gameplay bodies"),Bodies,2);
    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPadWheelTapTest,"CursedLands.Coop.Player.PadWheelTapKeepsTheRing",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext)|EAutomationTestFlags::EngineFilter)
bool FEIPadWheelTapTest::RunTest(const FString& Parameters)
{
    // AUD-8467cc2: the opener's release confirms only after a stick flick or a D-pad step since the ring opened (pad_field.gd
    // _flicked). AUD-b428dee: a second RT closes the open system wheel.
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    ON_SCOPE_EXIT{World->DestroyWorld(false);};
    auto* Pad=World->GetSubsystem<UEIGamepadSubsystem>();
    if(!TestNotNull(TEXT("pad"),Pad))return false;
    ON_SCOPE_EXIT{Pad->Wheel.Reset();};
    const auto Send=[&](const char* Action,ei::pad::Phase Phase)
    {
        ei::pad::Event E;
        E.action=Action;E.phase=Phase;E.route=ei::pad::Route::Field;E.token=Pad->RouteToken;
        Pad->Dispatch(E);
    };
    int32 Ran=0;
    Pad->Wheel=SNew(SEIGamepadWheel);
    Pad->Wheel->bOpen=true;Pad->Wheel->Opener="context";Pad->Wheel->bFlicked=false;
    SEIGamepadWheel::FItem Move;Move.Label=TEXT("Move here");Move.Run=[&]{++Ran;};
    Pad->Wheel->Items.Add(Move);Pad->Wheel->Selected=0;  // the ring preselects its first entry
    Send("context",ei::pad::Phase::Up);  // a tap: no stick, no D-pad
    TestEqual(TEXT("a tap on the opener runs nothing (before: the preselected entry)"),Ran,0);
    TestTrue(TEXT("and the ring stays open"),Pad->Wheel.IsValid()&&Pad->Wheel->bOpen);
    Send("down",ei::pad::Phase::Down);  // a D-pad step chooses
    TestTrue(TEXT("the step counts as a choice"),Pad->Wheel->bFlicked);
    Send("context",ei::pad::Phase::Up);
    TestEqual(TEXT("the release after a choice confirms it"),Ran,1);
    TestFalse(TEXT("and the ring closes"),Pad->Wheel->bOpen);

    // The system wheel: RT again closes it.
    Pad->Wheel=SNew(SEIGamepadWheel);
    Pad->Wheel->bOpen=true;Pad->Wheel->Opener="system";
    Send("system",ei::pad::Phase::Down);
    TestFalse(TEXT("a second RT closes the system wheel (before: it stayed open)"),Pad->Wheel->bOpen);
    return !HasAnyErrors();
}

// PAR-2b7917d, PAR-cb7b965 (pad_field.gd _wheel_action): what a button does while a wheel is open. L3 again closes the gait
// ring, Menu closes any wheel (and opens the seat's menu), LB / RB on a ring other than the action and system wheels give
// way to the spells or items wheel, A confirms and B closes on the press (a long press works).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIPadWheelButtonsTest, "CursedLands.Coop.Player.PadWheelButtons",
    (EAutomationTestFlags::EditorContext|EAutomationTestFlags::ClientContext)|EAutomationTestFlags::EngineFilter)
bool FEIPadWheelButtonsTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated world"),World))return false;
    ON_SCOPE_EXIT{World->DestroyWorld(false);};
    auto* Pad=World->GetSubsystem<UEIGamepadSubsystem>();
    if(!TestNotNull(TEXT("pad"),Pad))return false;
    ON_SCOPE_EXIT{Pad->Wheel.Reset();};
    const auto Send=[&](const char* Action,ei::pad::Phase Phase)
    {
        ei::pad::Event E;
        E.action=Action;E.phase=Phase;E.route=ei::pad::Route::Field;E.token=Pad->RouteToken;  // the token moves each time a wheel closes
        Pad->Dispatch(E);
    };
    int32 Ran=0;
    const auto Open=[&](const char* Opener)
    {
        Pad->Wheel=SNew(SEIGamepadWheel);
        Pad->Wheel->bOpen=true;Pad->Wheel->Opener=Opener;Pad->Wheel->bFlicked=false;
        SEIGamepadWheel::FItem Item;Item.Label=TEXT("entry");Item.Run=[&]{++Ran;};
        Pad->Wheel->Items.Add(Item);Pad->Wheel->Selected=0;
        return Pad->Wheel.IsValid()&&Pad->Wheel->bOpen;
    };
    const auto IsOpen=[&]{return Pad->Wheel.IsValid()&&Pad->Wheel->bOpen;};

    // PAR-2b7917d: L3 again closes the gait ring; on another ring it is nothing.
    if(!TestTrue(TEXT("the gait ring is open"),Open("gait")))return false;
    Send("gait",ei::pad::Phase::Down);
    TestTrue(TEXT("control: the L3 press alone does nothing"),IsOpen());
    Send("gait",ei::pad::Phase::Tap);
    TestFalse(TEXT("L3 again closes the gait ring (before: it stayed open)"),IsOpen());
    TestEqual(TEXT("and runs no entry"),Ran,0);
    if(!TestTrue(TEXT("the target ring is open"),Open("context")))return false;
    Send("gait",ei::pad::Phase::Tap);
    TestTrue(TEXT("L3 on the target ring closes nothing"),IsOpen());
    // Menu closes any wheel and runs no entry (the seat's menu action needs a controller, which this bare world has not).
    Send("menu",ei::pad::Phase::Down);
    TestFalse(TEXT("Menu closes the open wheel (before: swallowed)"),IsOpen());
    TestEqual(TEXT("and runs no entry"),Ran,0);
    // LB / RB: the target ring gives way, the action wheels turn their pages.
    if(!TestTrue(TEXT("the target ring is open again"),Open("context")))return false;
    Send("actions",ei::pad::Phase::Down);
    TestFalse(TEXT("LB on the target ring closes it for the spells wheel (before: it stayed the same ring)"),IsOpen());
    if(!TestTrue(TEXT("the gait ring is open again"),Open("gait")))return false;
    Send("items",ei::pad::Phase::Down);
    TestFalse(TEXT("RB on the gait ring closes it for the items wheel (before: it stayed the same ring)"),IsOpen());
    if(!TestTrue(TEXT("the actions wheel is open"),Open("actions")))return false;
    Send("items",ei::pad::Phase::Down);
    TestTrue(TEXT("RB on the actions wheel turns its page and keeps the wheel (no close)"),IsOpen());

    // PAR-cb7b965: A confirms and B closes on the press; the release does nothing more.
    if(!TestTrue(TEXT("a ring with a chosen entry is open"),Open("context")))return false;
    Send("interact",ei::pad::Phase::Tap);
    TestEqual(TEXT("a short release alone confirms nothing now"),Ran,0);
    TestTrue(TEXT("and leaves the ring"),IsOpen());
    Send("interact",ei::pad::Phase::Down);
    TestEqual(TEXT("A on the press confirms the entry (before: only a short release did)"),Ran,1);
    TestFalse(TEXT("and closes the ring"),IsOpen());
    if(!TestTrue(TEXT("the ring is open for B"),Open("context")))return false;
    Send("cancel",ei::pad::Phase::Tap);
    TestTrue(TEXT("B's release alone closes nothing"),IsOpen());
    Send("cancel",ei::pad::Phase::Down);
    TestFalse(TEXT("B on the press closes the ring (before: only a short release did)"),IsOpen());
    TestEqual(TEXT("B ran no entry"),Ran,1);
    return !HasAnyErrors();
}

#endif
