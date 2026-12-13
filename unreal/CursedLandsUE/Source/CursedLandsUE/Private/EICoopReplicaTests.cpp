#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopReplica.h"
#include "EICoopTestSeat.h"
#include "EIQuestBird.h"
#include "Components/CapsuleComponent.h"
#include "EIFigureComponent.h"
#include "EIOrderMarks.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIHeroLights.h"
#include "EIWorldPresentation.h"
#include "EIMapActor.h"
#include "EIRainSnow.h"
#include "EITornadoes.h"
#include "EIQuestLights.h"
#include "EICoopViewWire.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionCharacter.h"
#include "EICoopGuest.h"
#include "EIUnitView.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "EIGraphicsSettings.h"
#include "EIRenderLighting.h"
#include "EIDirectAim.h"
#include "EIEquipmentView.h"
#include "EICharacterView.h"
#include "EICamp.h"
#include "EIPlayGameState.h"
#include "EIPlayGameMode.h"
#include "EIAudioSubsystem.h"
#include "EIGamepadSubsystem.h"
#include "EIAuthoritySubsystem.h"
#include "EIGridNav.h"
#include "EIHostilitySubsystem.h"
#include "EIObjectActivity.h"
#include "EIScriptSubsystem.h"
#include "EITraps.h"
#include "EIUnitFog.h"
#include "EISpells.h"
#include "EIDaylightSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Net/RepLayout.h"
#include "UObject/CoreNet.h"
#include "Components/SceneComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopReplicaPoseTest, "CursedLands.Coop.Replica.PlainPose",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopReplicaPoseTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real native data"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero model"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("real isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestNotNull(TEXT("actual plain replica"), Replica)) return false;
    TestNotNull(TEXT("constructor supplies root"), Replica->GetRootComponent());
    FEICoopSpawn Spawn;
    Spawn.Motion.Entity = 50;
    Spawn.Motion.Feet = FVector(100, 200, 300);
    Spawn.Motion.Yaw = 25;
    Spawn.Motion.HP = 30;
    Spawn.Motion.Mana = 12;
    Spawn.Owner = 1;
    Spawn.Template = Stats.Figure;
    Spawn.Prototype = TEXT("Human Hero");
    Spawn.Complexion = Stats.Complexion;
    Spawn.Armors = Stats.Wears;
    if (!Stats.Weapon.IsEmpty()) Spawn.Weapons.Add(Stats.Weapon);
    if (!TestTrue(TEXT("real appearance initialization"), Replica->Initialize(Spawn))) return false;
    TestEqual(TEXT("baseline applies actual actor position"), Replica->GetActorLocation(), Spawn.Motion.Feet);
    auto Motion = Spawn.Motion;
    Motion.Feet += FVector(300, -100, 50);
    Motion.HP = 20;
    Motion.Mana = 4;
    Replica->Apply(Motion);
    TestEqual(TEXT("snapshot changes actual actor position"), Replica->GetActorLocation(), Motion.Feet);
    TestEqual(TEXT("snapshot changes actual health display"), Replica->HP, 20.f);
    TestEqual(TEXT("snapshot changes actual stamina display"), Replica->Mana, 4.f);
    // The camera aligns before the figure's post-update animation tick. A new
    // running pose must still satisfy that same frustum without another camera call.
    auto* Figure=Replica->Figure.Get();
    const FString Run=Figure->FindClip({TEXT("crun"),TEXT("run")});
    TestFalse(TEXT("original hero has a running clip"),Run.IsEmpty());
    Figure->SetEyeView(true);
    TestTrue(TEXT("original hero collar is closed"),Figure->EyeTorsoClosed());
    const FVector Eye=Replica->GetActorLocation()+FVector(0,0,165);
    const FVector Right(0,1,0),Bottom(.5,0,.8660254);
    Figure->AlignEyeBody(Eye,Right,Bottom);
    for(int32 Frame=0;Frame<20;++Frame) {
        Figure->Resume(Run,1.f,Frame*.025f);
        const FVector Before=Figure->EyeShift();
        Figure->AlignEyeBody(Eye,Right,Bottom);
        TestTrue(TEXT("late running pose already obeys the camera collar constraint"),Before.Equals(Figure->EyeShift(),.01));
    }
    Figure->SetEyeView(false);
    World->GetWorldSettings()->SetTimeDilation(2.f);
    Figure->Resume(Run,2.f,0.f);
    Figure->TickComponent(.1f,LEVELTICK_All,nullptr);
    TestTrue(TEXT("replica animation does not apply replicated 2x dilation twice"),FMath::IsNearlyEqual(Figure->ClipTime(),.1f,.001f));
    Motion.Gait.Clip=Run;
    Motion.Gait.Pose.weight=1;
    Motion.Gait.Pose.phase=.2f;
    Motion.Gait.Moving=true;
    Motion.Gait.Running=true;
    Motion.Gait.Speed=3;
    Motion.Gait.ClockScale=0;
    Replica->Apply(Motion);
    Figure->TickComponent(.1f,LEVELTICK_All,nullptr);
    TestTrue(TEXT("paused baseline holds the host gait and its phase"),Figure->CaptureDirectGait().Identical(&Motion.Gait,0));
    Motion.Gait.ClockScale=2;
    Replica->Apply(Motion);
    Figure->TickComponent(.1f,LEVELTICK_All,nullptr);
    TestNotEqual(TEXT("unpaused lower track plays between packets"),Figure->CaptureDirectGait().Pose.phase,Motion.Gait.Pose.phase);
    Motion.Gait={};
    Motion.Visible=false;
    Replica->Apply(Motion);
    TestTrue(TEXT("hidden baseline clears the previous gait"),Figure->CaptureDirectGait().Clip.IsEmpty());
    World->GetWorldSettings()->SetTimeDilation(1.f);
    int32 GameplayUnits = 0;
    for (TActorIterator<AEIUnit> It(World); It; ++It) ++GameplayUnits;
    TestEqual(TEXT("presentation allocates no gameplay units"), GameplayUnits, 0);
    return true;
}
// 2026-11-16 co-op playtest: allies stood several times over on the guest. A replica whose look
// changes (a loot, re-dressing) replaces its figure; the parts were separate components of the
// actor, so destroying the old figure reparented them to the root, frozen in their last pose.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopReplicaFigureTeardownTest, "CursedLands.Coop.Replica.FigureTeardown",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopReplicaFigureTeardownTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real native data"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero model"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("real isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto Replica = World->SpawnActor<AEICoopReplica>();
    if (!TestNotNull(TEXT("actual replica"), Replica)) return false;
    FEICoopSpawn Spawn;
    Spawn.Motion.Entity = 51;
    Spawn.Owner = 1;
    Spawn.Template = Stats.Figure;
    Spawn.Prototype = TEXT("Human Hero");
    Spawn.Complexion = Stats.Complexion;
    Spawn.Armors = Stats.Wears;
    if (!Stats.Weapon.IsEmpty()) Spawn.Weapons.Add(Stats.Weapon);
    if (!TestTrue(TEXT("real appearance"), Replica->Initialize(Spawn))) return false;
    UEIFigureComponent* Old = Replica->Figure;
    const int32 Parts = Old->OwnPartsAlive();
    TestTrue(TEXT("the figure has parts"), Parts > 0);
    auto LiveMeshes = [Replica]
    {
        TArray<UStaticMeshComponent*> Meshes;
        Replica->GetComponents<UStaticMeshComponent>(Meshes);
        int32 N = 0;
        for (auto* M : Meshes) N += IsValid(M) ? 1 : 0;
        return N;
    };
    TestTrue(TEXT("its parts are components of the actor"), LiveMeshes() >= Parts);
    // What CommitFigure does to the figure it replaces.
    Old->DestroyComponent();
    TestEqual(TEXT("no part outlives its figure"), LiveMeshes(), 0);
    TestEqual(TEXT("the destroyed figure holds no part"), Old->OwnPartsAlive(), 0);
    return true;
}
// CL-140/277: a fully hidden body can keep its existing material. At reveal
// both seats need the current fog and spell opacity before their next tick.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFogHiddenMaterialsTest, "CursedLands.Campaign.Fog.HiddenMaterials",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIFogHiddenMaterialsTest::RunTest(const FString& Parameters)
{
    UGameInstance* Instance = nullptr;
    for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* W = Context.World(); W && W->GetGameInstance()) { Instance = W->GetGameInstance(); break; }
    auto* Data = Instance ? Instance->GetSubsystem<UEIGameDataSubsystem>() : nullptr;
    if (!TestTrue(TEXT("open original game data"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original humanoid figure"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Instance);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* Host = World->SpawnActor<AEIUnit>();
    auto* Guest = World->SpawnActor<AEICoopReplica>();
    if (!TestTrue(TEXT("both seat bodies"), Host && Guest)) return false;
    FEICoopMotion Motion;
    Motion.Visible = false;
    Motion.Fogged = true;
    for (UEIFigureComponent* Figure : {Host->Figure.Get(), Guest->Figure.Get()})
    {
        if (!TestTrue(TEXT("original figure with a material-bearing body"),
            Figure->SetupGear(Stats.Figure, TEXT("Human Hero"), {}, Stats.Complexion, {}) && Figure->Parts().Num() > 0)) return false;
    }
    const auto FirstDrawn = [](UEIFigureComponent* Figure) -> UStaticMeshComponent*
    {
        for (UStaticMeshComponent* Part : Figure->Parts())
            if (Part && Part->GetStaticMesh() && Part->GetMaterial(0)) return Part;
        return nullptr;
    };
    auto* HostPart = FirstDrawn(Host->Figure);
    auto* GuestPart = FirstDrawn(Guest->Figure);
    if (!TestTrue(TEXT("actual material slots on both seats"), HostPart && GuestPart)) return false;
    auto* HostMaterial = HostPart->GetMaterial(0);
    auto* GuestMaterial = GuestPart->GetMaterial(0);
    Host->SetActorTickEnabled(false);
    Host->SetFogged(true);
    Guest->Apply(Motion);
    Host->Buffs["invisible"].ticks = 1000;
    Host->SnapFogFade();
    Guest->ApplyEffects({{TEXT("invisible"), {}, 1000}});
    TestTrue(TEXT("both bodies hidden"), Host->IsHidden() && Guest->IsHidden());
    TestTrue(TEXT("no material allocated on hidden host unit"), HostPart->GetMaterial(0) == HostMaterial);
    TestTrue(TEXT("no material allocated on hidden guest unit"), GuestPart->GetMaterial(0) == GuestMaterial);
    Host->SetActorTickEnabled(true);
    Host->SetFogged(false);
    Motion.Visible = true;
    Motion.Fogged = false;
    Guest->Apply(Motion);
    TestTrue(TEXT("both bodies revealed"), !Host->IsHidden() && !Guest->IsHidden());
    const auto CheckStealth = [&](float Expected)
    {
        for (auto* Part : {HostPart, GuestPart})
        {
            float Actual = -1;
            const auto* Material = Part->GetMaterial(0);
            TestTrue(TEXT("material exposes the stealth parameter"), Material && Material->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Stealth")), Actual));
            TestEqual(TEXT("material has current fog and spell opacity"), Actual, Expected);
        }
    };
    CheckStealth(1.f);
    TestTrue(TEXT("a stationary guest schedules the reveal fade"), Guest->IsActorTickEnabled());
    for (float Dt : {.25f, .75f})
    {
        static_cast<AActor*>(Host)->Tick(Dt);
        Guest->Tick(Dt);
        CheckStealth(Dt == .25f ? .75f : .5f);
    }
    TestFalse(TEXT("a stationary guest sleeps after completing its reveal"), Guest->IsActorTickEnabled());
    Host->SetFogged(true);
    Motion.Fogged = true;
    Motion.Visible = false;
    Guest->Apply(Motion);
    TestTrue(TEXT("the last visible guest pose keeps ticking into fog"), Guest->IsActorTickEnabled());
    static_cast<AActor*>(Host)->Tick(1.f);
    if (Guest->IsActorTickEnabled()) Guest->Tick(1.f);
    TestTrue(TEXT("both bodies finish fading out without another snapshot"), Host->IsHidden() && Guest->IsHidden());
    Host->SetFogged(false);
    Motion.Fogged = false;
    Motion.Visible = true;
    Guest->Apply(Motion);
    static_cast<AActor*>(Host)->Tick(1.f);
    if (Guest->IsActorTickEnabled()) Guest->Tick(1.f);
    Host->SetActorTickEnabled(false);
    Host->SetFogged(true);
    Host->SetFogged(false);
    CheckStealth(.5f);
    Host->SetActorTickEnabled(true);
    Host->SetFogged(true);
    static_cast<AActor*>(Host)->Tick(.075f);
    Host->SetScriptHidden(true);
    Host->SetActorTickEnabled(false);
    Host->SetFogged(false);
    TestTrue(TEXT("clearing fog preserves a frozen script hide"), Host->IsHidden());
    Host->SetScriptHidden(false);
    CheckStealth(.5f);
    Host->Buffs.clear();
    Host->SnapFogFade();
    Guest->ApplyEffects({});
    TestTrue(TEXT("host ordinary material restored"), HostPart->GetMaterial(0)->GetMaterial() == HostMaterial->GetMaterial());
    TestTrue(TEXT("guest ordinary material restored"), GuestPart->GetMaterial(0)->GetMaterial() == GuestMaterial->GetMaterial());
    return !HasAnyErrors();
}
// AUD-1db614d: a conversation shows its whole cast on the host's screen; the units the fog still hides there
// stay hidden for guests, and a reset of the fog clears the mark.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopReplicaTalkFogTest, "CursedLands.Coop.Replica.TalkFog",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopReplicaTalkFogTest::RunTest(const FString& Parameters)
{
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr,
        true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("real isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    AEIUnit* Unit = World->SpawnActor<AEIUnit>();
    if (!TestNotNull(TEXT("a unit"), Unit)) return false;
    Unit->SetFogged(false);
    TestTrue(TEXT("seen: shown to peers"), EICoopViewWire::CaptureMotion(*Unit, 50, 1).Visible);
    Unit->SetFogged(false, true);
    TestFalse(TEXT("talk-revealed: the host draws it"), Unit->bFogged);
    TestTrue(TEXT("talk-revealed: fogged for peers"), Unit->FoggedForPeers());
    TestFalse(TEXT("talk-revealed: hidden in the guests' motion"), EICoopViewWire::CaptureMotion(*Unit, 50, 1).Visible);
    Unit->SetFogged(false);
    TestFalse(TEXT("a reset clears the mark"), Unit->FoggedForPeers());
    TestTrue(TEXT("shown again"), EICoopViewWire::CaptureMotion(*Unit, 50, 1).Visible);
    Unit->SetFogged(true);
    TestFalse(TEXT("fogged: hidden"), EICoopViewWire::CaptureMotion(*Unit, 50, 1).Visible);
    return true;
}
// CL-225: the character preview on either seat shows the build the unit's magic gives it, as the field does
// (Unit.figure_info: figure_complexion). A strength buff widened the hero in the world; the preview kept it narrow.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopCharacterViewBuildTest, "CursedLands.Coop.Architecture.CharacterViewBuild",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopCharacterViewBuildTest::RunTest(const FString& Parameters)
{
    AEIUnit* Hero = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance())
            for (TActorIterator<AEIUnit> It(Existing); It; ++It)
                if (It->bPlayerUnit && It->IsAlive()) {Hero = *It;break;}
    if (!TestTrue(TEXT("loaded original campaign hero"), Hero != nullptr)) return false;
    const auto Build = [](const ei::unitview::Record& Look) {return FVector(Look.appearance.complexion[0], Look.appearance.complexion[1], Look.appearance.complexion[2]);};
    const ei::spells::Buffs Before = Hero->Buffs;
    ON_SCOPE_EXIT {Hero->Buffs = Before;Hero->RefreshBuffs();};
    ei::spells::Buff Strength;
    Strength.ticks = 1000;
    Strength.hpMul = 1.5f;
    Hero->AddBuff("strength", Strength);
    const FVector Shown = Hero->FigureComplexion();
    if (!TestFalse(TEXT("the strength buff widens the field figure"), Shown.Equals(Hero->SpawnRecord.Complexion, 1e-4))) return false;
    TestTrue(TEXT("the field figure took the buffed build"), Hero->ShownComplexion.Equals(Shown, 1e-4));
    // The host's own unit, and a guest's view of it: the record and the unit view the host sends.
    const auto Host = EICharacterView::FromNative(Hero);
    TestTrue(TEXT("the host's preview shows the buffed build"), Build(Host.Look).Equals(Shown, 1e-4));
    FEISavedUnit Record;
    EICoopSessionCharacter::Snapshot(*Hero, Record);
    const ei::unitview::Record HostView = EIUnitView::ReadNative(*Hero, {}, {}, true);
    const auto Guest = EICharacterView::FromRecord(Hero, Record, 99, 7, &HostView);
    TestTrue(TEXT("a guest's preview shows the same buffed build"), Build(Guest.Look).Equals(Shown, 1e-4));
    const auto Bare = EICharacterView::FromRecord(Hero, Record, 99, 7);
    TestTrue(TEXT("without a unit view the record's own build stands"), Build(Bare.Look).Equals(Record.LookComplexion, 1e-4));
    return true;
}

// CL-36: a live-state refresh must not behave like loading the character again.
// Run against the actual original hero rig, not a mock serializer or source check.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestStateIsolationTest, "CursedLands.Coop.Architecture.GuestStateIsolation",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopGuestStateIsolationTest::RunTest(const FString& Parameters)
{
    UGameInstance* Instance = nullptr;
    AEIUnit* Source = nullptr;
    if (GEngine) for (const auto& Context : GEngine->GetWorldContexts())
        if (auto* Existing = Context.World(); Existing && Existing->GetGameInstance())
            for (TActorIterator<AEIUnit> It(Existing); It; ++It)
                if (It->bPlayerUnit) {Instance = Existing->GetGameInstance();Source = *It;break;}
    if (!TestTrue(TEXT("loaded original campaign hero"), Instance && Source)) return false;
    FEISavedUnit Record;
    EICoopSessionCharacter::Snapshot(*Source, Record);
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated guest world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Instance);
    ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
    auto* PC = World->SpawnActor<AEICoopSessionPlayerController>();
    if (!TestNotNull(TEXT("actual guest controller"), PC)) return false;
    // CL-690: visual lane 3 gets ahead of the second batch of introductions.
    PC->PendingGameplay.Epoch=3;PC->PendingGameplay.Baseline=7;
    FEICoopGuestEvent Effects;
    Effects.Entity=3;Effects.Entities={7,1,77};Effects.Names={TEXT("silence")};
    Effects.Values={FString()};Effects.Numbers={80};Effects.Hours={1.f};
    PC->ApplyGuestEffects(Effects);
    Effects.Names[0]=TEXT("stench");
    PC->ApplyGuestEffects(Effects);
    auto* Late=World->SpawnActor<AEICoopReplica>();
    PC->InstallGuestReplica(77,Late);
    TestTrue(TEXT("late introduction inherits first accepted revision"),Late->Effects.contains("silence"));
    Effects.Entities={7,2};Effects.Names.Reset();Effects.Values.Reset();Effects.Numbers.Reset();Effects.Hours.Reset();
    PC->ApplyGuestEffects(Effects);
    TestTrue(TEXT("next complete revision clears it"),Late->Effects.empty());
    Effects.Entities={7,3};Effects.Slots={256,4};
    for(int32 Unit=13;Unit<=77;++Unit)
        for(const TCHAR* Name:{TEXT("stench"),TEXT("haste"),TEXT("shield"),TEXT("silence")}) {
            Effects.Entities.Add(Unit);Effects.Names.Add(Name);Effects.Values.Add(FString());
            Effects.Numbers.Add(80);Effects.Hours.Add(1.f);
        }
    PC->ApplyGuestEffects(Effects);
    TestTrue(TEXT("65th unit has all four effects"),Late->Effects.size()==4 && Late->Effects.contains("silence"));
    Effects.Entities[1]=4;
    Effects.Names.Last()=TEXT("slow");
    Effects.Slots.Pop();
    PC->ApplyGuestEffects(Effects);
    TestTrue(TEXT("missing final page preserves entire revision"),Late->Effects.contains("silence"));
    Effects.Slots.Add(4);
    PC->ApplyGuestEffects(Effects);
    TestTrue(TEXT("intact retry replaces final row"),Late->Effects.contains("slow") && !Late->Effects.contains("silence"));
    PC->Replicas.Remove(77);Late->Destroy();
    PC->GuestState.Hero = Record;
    PC->GuestState.bHero=true;PC->bGuestInventoryReady=true;
    const auto EquipmentWithoutActor=EIEquipmentView::Read(PC);
    TestFalse(TEXT("equipment reader does not materialize a menu actor"),bool(TActorIterator<AEIUnit>(World)));
    TestTrue(TEXT("guest equipment is readable before any hidden character exists"),EquipmentWithoutActor.Ready && EquipmentWithoutActor.Quick==Record.QuickItems && !EquipmentWithoutActor.Weapons.IsEmpty());
    TestFalse(TEXT("inventory without a field actor is read-only"), EquipmentWithoutActor.Allowed);
    TestEqual(TEXT("preview cannot select a weapon"), EIEquipmentView::Resolve(EquipmentWithoutActor,EquipmentWithoutActor,0), INDEX_NONE);
    TestEqual(TEXT("preview cannot use a belt item"), EIEquipmentView::ResolveQuick(EquipmentWithoutActor,EquipmentWithoutActor,0), INDEX_NONE);
    const auto LocalCharacter=EICharacterView::FromNative(Source);
    const auto RemoteCharacter=EICharacterView::FromRecord(PC,Record,99,7);
    TestTrue(TEXT("camp reads character content without any hidden actor"),RemoteCharacter.Ready && !TActorIterator<AEIUnit>(World));
    TestTrue(TEXT("local and received camp inventory agree"),LocalCharacter.Weapons==RemoteCharacter.Weapons && LocalCharacter.Armors==RemoteCharacter.Armors && LocalCharacter.Spells==RemoteCharacter.Spells);
    TestTrue(TEXT("local and received training agree"),LocalCharacter.Training.skills==RemoteCharacter.Training.skills && LocalCharacter.Training.perks==RemoteCharacter.Training.perks);
    auto Cached=RemoteCharacter;
    auto Updated=Record;
    for(int32 I=0;I<32;++I)
    {
        Updated.HP=FMath::Max(1.f,Record.HP-float(I%3));Updated.Experience=Record.Experience+I;
        Cached=EICharacterView::FromRecord(PC,Updated,99,7,nullptr,&Cached);
    }
    TestEqual(TEXT("live UI refreshes never recalculate unchanged training/equipment stats"),Cached.StatsEvaluations,uint32(1));
    TestEqual(TEXT("cached stats do not hide changed experience"),Cached.Experience,Updated.Experience);
    Updated.Grants={1,2,3};
    if(Updated.Grants==Record.Grants)Updated.Grants[0]++;
    Cached=EICharacterView::FromRecord(PC,Updated,99,7,nullptr,&Cached);
    TestEqual(TEXT("a genuine training grant recalculates once"),Cached.StatsEvaluations,uint32(2));
    const auto Uncached=EICharacterView::FromRecord(PC,Updated,99,7);
    TestEqual(TEXT("incremental training stats match a fresh projection"),Cached.Stats.Intel,Uncached.Stats.Intel);
    Updated.Weapons.Reset();Updated.WeaponInstances.Reset();Updated.WeaponCellInstances.Reset();Updated.WeaponSlots.Reset();
    Cached=EICharacterView::FromRecord(PC,Updated,99,7,nullptr,&Cached);
    TestEqual(TEXT("equipment removal recalculates once"),Cached.StatsEvaluations,uint32(Record.Weapons.IsEmpty()?2:3));
    TestEqual(TEXT("camp damage uses common stats calculation"),RemoteCharacter.Stats.DamageMin,LocalCharacter.Stats.DamageMin);
    TestEqual(TEXT("camp load uses common carried equipment"),RemoteCharacter.Stats.Load,LocalCharacter.Stats.Load);
    TestTrue(TEXT("camp does not restore deployed natural armour"),RemoteCharacter.Stats.Armour==LocalCharacter.Stats.Armour);
    if(auto* Camp=UEICampSubsystem::Get(World))
    {
        UEICampSubsystem::FActing Acting(*Camp,Source,0);
        const auto* First=Camp->Character();
        if(TestNotNull(TEXT("native camp reader"),First))
        {
            const FEICharacterView Drawn=*First;
            const float SavedExperience=Source->Experience;
            Source->Experience+=17;
            Camp->TrainCharacter(Drawn,false,false,TEXT("not_a_skill"));
            TestEqual(TEXT("a second action in one frame sees fresh native state"),Camp->Character()->Experience,Source->Experience);
            Source->Experience=SavedExperience;
        }
    }

    TestEqual(TEXT("camp preserves received health maximum"),RemoteCharacter.Stats.MaxHP,Record.MaxHP);
    TestTrue(TEXT("record identity survives unrelated content change"),RemoteCharacter.SameCharacter(RemoteCharacter));
    auto ReplacedCharacter=RemoteCharacter;ReplacedCharacter.Equipment.Epoch++;
    TestFalse(TEXT("camp preview cannot cross worlds"),RemoteCharacter.SameCharacter(ReplacedCharacter));
    ReplacedCharacter=RemoteCharacter;ReplacedCharacter.Equipment.Entity++;
    TestFalse(TEXT("camp preview cannot cross selected characters"),RemoteCharacter.SameCharacter(ReplacedCharacter));
    // Exercise actual state application, including the receive/apply order gate.
    World->SetGameState(World->SpawnActor<AEIPlayGameState>());
    PC->PendingView=PC->GuestState;PC->bPendingView=true;PC->GuestSequence=2;
    PC->PendingView.Acknowledged=1;PC->GuestViewSerial=10;
    const int64 Revision=PC->GuestCharacterRevision();
    PC->ApplyGuestView();
    TestEqual(TEXT("receiving an older answer does not advance displayed revision"),PC->GuestCharacterRevision(),Revision);
    PC->PendingView.Acknowledged=2;PC->ApplyGuestView();
    TestEqual(TEXT("deferred application advances displayed revision"),PC->GuestCharacterRevision(),Revision+1);
    for(int32 I=0;I<32;++I)
    {
        PC->PendingView.Hero.HP=FMath::Max(1.f,Record.HP-float(I%3));PC->bPendingView=true;PC->ApplyGuestView();
    }
    TestFalse(TEXT("state application never creates a second gameplay character"),bool(TActorIterator<AEIUnit>(World)));
    TestEqual(TEXT("state application retains latest pools"),PC->GuestRecord().Hero.HP,PC->PendingView.Hero.HP);

    // Preserve the independent save/character restoration regression: a native
    // fixture can still update incrementally without rebuilding unchanged gear.
    bool Failed=false;
    auto* Character=AEIPlayGameMode::SpawnUnitIn(World,Source->SpawnRecord,true,&Failed);
    if(!TestTrue(TEXT("native restore fixture"),Character && !Failed))return false;
    Character->SetActorHiddenInGame(true);Character->bScriptHidden=true;  // kept out of the shown bodies until below
    EIUnitView::ApplyCharacterRecord(*Character,Record,true);
    {
        // UI production must not inherit world/save invalidation. Exercise the
        // actual projection, reflected equality, compression and frame codec.
        FEISavedUnit BeforeSave,AfterSave,UI;
        const FTransform BeforeTransform=Character->GetActorTransform();
        auto* ProducerAI=Cast<AEIUnitAI>(Character->GetController());
        if(!ProducerAI){ProducerAI=World->SpawnActor<AEIUnitAI>();if(ProducerAI)ProducerAI->Possess(Character);}
        if(!TestNotNull(TEXT("live authority action state for producer regression"),ProducerAI))return false;
        EICoopSessionCharacter::Snapshot(*Character,BeforeSave);
        EICharacterView::CaptureRecord(*Character,UI);
        FEICoopGuestView View;View.bHero=true;View.Hero=UI;
        EICoopGuest::FViewProducer Producer;TArray<uint8> Encoded;
        TestTrue(TEXT("initial UI view encoded"),Producer.Encode(View,false,Encoded));
        const auto SavedProjection=EICharacterView::FromRecord(Character,BeforeSave,1,1);
        const auto UIProjection=EICharacterView::FromRecord(Character,UI,1,1);
        TestTrue(TEXT("dedicated capture retains equipment and training"),SavedProjection.Weapons==UIProjection.Weapons
            && SavedProjection.Armors==UIProjection.Armors && SavedProjection.Training.skills==UIProjection.Training.skills
            && SavedProjection.Equipment.Instances==UIProjection.Equipment.Instances);
        TestEqual(TEXT("dedicated capture retains maximum health"),UIProjection.Stats.MaxHP,SavedProjection.Stats.MaxHP);
        // Reproduce the prior publisher, including its post-save reset list.
        // Position was already removed there; action phase still dirtied it.
        TArray<uint8> LegacyPrevious;int32 LegacyChanged=0;
        const double LegacyStart=FPlatformTime::Seconds();
        for(int32 I=0;I<32;++I) {
            Character->HoldActionAtLeast(float(I+1));
            FEICoopGuestView Legacy;Legacy.bHero=true;
            EICoopSessionCharacter::Snapshot(*Character,Legacy.Hero);
            Legacy.Hero.Location=FVector::ZeroVector;Legacy.Hero.Yaw=0;
            Legacy.Hero.HP=FMath::RoundToFloat(Legacy.Hero.HP);Legacy.Hero.Mana=FMath::RoundToFloat(Legacy.Hero.Mana);
            Legacy.Hero.Effects.Reset();Legacy.Hero.Loot.Reset();Legacy.Hero.Hostility.Reset();
            Legacy.Hero.PartFractions.Reset();Legacy.Hero.PartStates.Reset();
            auto Bytes=EICoopGuest::Pack(Legacy);if(Bytes!=LegacyPrevious)++LegacyChanged;
            LegacyPrevious=MoveTemp(Bytes);
        }
        const double LegacyMs=(FPlatformTime::Seconds()-LegacyStart)*1000;
        TestEqual(TEXT("old save-based publisher dirties UI for all action phases"),LegacyChanged,32);
        const double CaptureStart=FPlatformTime::Seconds();
        for(int32 I=0;I<32;++I) {
            Character->SetActorLocation(Character->GetActorLocation()+FVector(13,0,0));
            Character->SetActorRotation(FRotator(0,I*7,0));
            Character->HoldActionAtLeast(float(I+33));
            EICharacterView::CaptureRecord(*Character,View.Hero);
            TestFalse(TEXT("movement/action progression does not encode UI"),Producer.Encode(View,false,Encoded));
            TestTrue(TEXT("unchanged producer emits no bytes"),Encoded.IsEmpty());
        }
        EICoopSessionCharacter::Snapshot(*Character,AfterSave);
        TestFalse(TEXT("real persistence still captures movement"),BeforeSave.Location.Equals(AfterSave.Location));
        TestEqual(TEXT("32 moving samples add no compression"),Producer.Encodes,uint64(1));
        TestEqual(TEXT("unchanged samples counted"),Producer.Unchanged,uint64(32));
        AddInfo(FString::Printf(TEXT("UI producer: 32 moving/action samples, 0 additional encodes, %.3f ms"),(FPlatformTime::Seconds()-CaptureStart)*1000));
        AddInfo(FString::Printf(TEXT("Prior save-based UI producer: 32 action samples, 32 encodes and changed documents, %.3f ms"),LegacyMs));
        // CL-36: life, pools, gait and mode are the unit's own view (its motion row). Combat changes nothing in the
        // character document, so the guest's view is not encoded again for it.
        const uint64 EncodesBeforeCombat=Producer.Encodes;
        const float WasHP=Character->HP,WasMana=Character->Mana;const bool WasAggressive=Character->bAggressive,WasRun=Character->bGaitRun;
        for(int32 I=0;I<8;++I) {
            Character->HP=FMath::Max(1.0f,Character->HP-3.0f);Character->Mana=FMath::Max(0.0f,Character->Mana-1.0f);
            Character->bAggressive=(I%2)==0;Character->bGaitRun=(I%2)==1;
            EICharacterView::CaptureRecord(*Character,View.Hero);
            TestFalse(TEXT("health, mana, gait and mode changes do not encode the character document"),Producer.Encode(View,false,Encoded));
        }
        Character->Kill();
        EICharacterView::CaptureRecord(*Character,View.Hero);
        TestFalse(TEXT("a death does not encode the character document"),Producer.Encode(View,false,Encoded));
        TestEqual(TEXT("combat samples add no encodes"),Producer.Encodes,EncodesBeforeCombat);
        // The fixture's later checks aim at the same living body.
        Character->Rise(1.0f);Character->HP=WasHP;Character->Mana=WasMana;Character->bAggressive=WasAggressive;Character->bGaitRun=WasRun;
        if(!TestTrue(TEXT("the fixture body stands again"),Character->IsAlive()))return false;
        ++View.Money;TestTrue(TEXT("purse change encodes"),Producer.Encode(View,false,Encoded));
        View.Hero.QuickItems.Add(TEXT("producer-fixture"));
        TestTrue(TEXT("inventory change encodes"),Producer.Encode(View,false,Encoded));
        FEICoopGuestView Received;
        TestTrue(TEXT("changed view round trips"),EICoopGuest::Unpack(Received,Encoded));
        TestTrue(TEXT("inventory content survives"),Received.Hero.QuickItems==View.Hero.QuickItems);
        const auto Frame=EICoopGuest::FrameView(91,Encoded);int64 Serial=0;TArray<uint8> Payload;
        TestEqual(TEXT("view frame adds only consumer serial"),Frame.Num(),Encoded.Num()+int32(sizeof(int64)));
        TestTrue(TEXT("view frame preserves compressed bytes"),EICoopGuest::UnframeView(Frame,Serial,Payload) && Serial==91 && Payload==Encoded);
        TestFalse(TEXT("truncated frame refused"),EICoopGuest::UnframeView(TArray<uint8>{1,2,3},Serial,Payload));
        TestTrue(TEXT("nonpositive frame identity refused"),EICoopGuest::FrameView(0,Encoded).IsEmpty());
        Producer.Reset();TestTrue(TEXT("new world forces first view"),Producer.Encode(View,false,Encoded));
        TestTrue(TEXT("explicit transaction refresh preserved"),Producer.Encode(View,true,Encoded));
        EICoopGuest::FWorldViewProducer Common;
        const auto Read=[](FEICoopGuestView& V){V.WorldHour=7;};
        int32 Main=0,Base=0;
        auto PeerOne=Common.Capture(1,10,false,&Main,Read);Common.Capture(1,10,false,&Main,Read);
        TestEqual(TEXT("two peers capture common world once"),Common.Captures,uint64(1));
        Common.Capture(1,11,false,&Main,Read);Common.Capture(2,11,false,&Main,Read);Common.Capture(2,11,true,&Main,Read);
        TestEqual(TEXT("frame epoch and transaction invalidate common capture"),Common.Captures,uint64(4));
        TestEqual(TEXT("peer owns an independent view"),PeerOne.WorldHour,7.f);
        // Players in two worlds in one frame (a guest at the held base, GitHub #314; LMP parties in other zones): each
        // gets its own world's common part (before: the first world read that frame, for both).
        const auto ReadBase=[](FEICoopGuestView& V){V.WorldHour=9;V.bVillage=true;};
        const auto OnBase=Common.Capture(2,11,false,&Base,ReadBase);
        TestTrue(TEXT("a player in another world gets that world's view"),OnBase.bVillage && OnBase.WorldHour==9.f);
        TestEqual(TEXT("and the next player in the first world its own again"),Common.Capture(2,11,false,&Main,Read).WorldHour,7.f);
        Character->HoldActionAtMost(0);
        Character->HoldActionAtLeast(FMath::Max(0.f,BeforeSave.PhaseLock));
        Character->SetActorTransform(BeforeTransform);
    }
    const int32 Before = Character->FigureRebuilds;
    const double Start = FPlatformTime::Seconds();
    constexpr int32 Updates = 32;
    for (int32 Index = 0; Index < Updates; ++Index)
    {
        // Same character/equipment; only live pools and unrelated world state change.
        PC->GuestState.WorldHour = float(Index);
        PC->GuestState.Hero.HP = FMath::Max(1.f, Record.HP - float(Index % 3));
        EIUnitView::ApplyCharacterRecord(*Character,PC->GuestState.Hero,true);
    }
    const double ElapsedMs = (FPlatformTime::Seconds() - Start) * 1000.0;
    AddInfo(FString::Printf(TEXT("Architecture baseline: %d live updates, %d rig rebuilds, %.3f ms total, %.3f ms/update"),
        Updates, Character->FigureRebuilds - Before, ElapsedMs, ElapsedMs / Updates));
    TestFalse(TEXT("native restore fixture remains alive"),Character->IsActorBeingDestroyed());
    TestEqual(TEXT("health is updated without restoring the character"), Character->HP, PC->GuestState.Hero.HP);
    TestEqual(TEXT("unrelated and pool-only state never rebuild character geometry"), Character->FigureRebuilds - Before, 0);
    const double PackStart = FPlatformTime::Seconds();
    int64 PackedBytes = 0;
    for (int32 Index = 0; Index < Updates; ++Index)
    {
        PC->GuestState.WorldHour = float(Index);
        const auto Packed = EICoopGuest::Pack(PC->GuestState);
        PackedBytes += Packed.Num();
    }
    AddInfo(FString::Printf(TEXT("Guest view serialization/compression: %.3f ms/update, %.1f bytes/update (one actual hero, empty campaign tables)"),
        (FPlatformTime::Seconds() - PackStart) * 1000.0 / Updates, double(PackedBytes) / Updates));

    const int32 BeforeTraining = Character->Trainings;
    EIUnitView::ApplyCharacterRecord(*Character,PC->GuestState.Hero,true);
    TestEqual(TEXT("an unchanged record never reapplies training"), Character->Trainings, BeforeTraining);
    const auto OldWeapons = PC->GuestState.Hero.Weapons;
    PC->GuestState.Hero.Weapons.Reset();
    PC->GuestState.Hero.WeaponInstances.Reset();PC->GuestState.Hero.WeaponCellInstances.Reset();PC->GuestState.Hero.WeaponSlots.Reset();
    EIUnitView::ApplyCharacterRecord(*Character,PC->GuestState.Hero,true);
    TestEqual(TEXT("equipment removal still materializes"), Character->Weapons.Num(), 0);
    TestEqual(TEXT("a genuine equipment change rebuilds once"), Character->FigureRebuilds - Before, OldWeapons.IsEmpty() ? 0 : 1);

    // Both actor implementations feed the same consumer contract. The hidden
    // menu character must not become a duplicate world presentation entity.
    EIUnitView::Presentation Local, Remote, Hidden;
    TestTrue(TEXT("ordinary unit has presentation"), EIUnitView::ReadPresentation(Source, Local));
    // No mirror flag any more (ONE-mirror): the hidden native restore fixture is a presented unit that is not shown.
    if (TestTrue(TEXT("hidden native unit keeps its presentation"), EIUnitView::ReadPresentation(Character, Hidden)))
        TestFalse(TEXT("a hidden native unit is not shown"), Hidden.Visible);
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    const auto Shape = EICoopViewWire::Capture(*Source, 123, 0);
    const auto Motion = EICoopViewWire::CaptureMotion(*Source, 123, Shape.Version);
    // Measure the actual engine struct encoding, not sizeof(C++) or a JSON
    // approximation. RPC/channel/packet headers are additional to these bits.
    // The row travels by its native NetSerialize (the packed row), which the
    // engine uses for it inside every RPC parameter and array.
    TestTrue(TEXT("motion rows use their native net serializer"),
        (FEICoopMotion::StaticStruct()->StructFlags & STRUCT_NetSerializeNative) != 0);
    auto WireMotion = Motion;
    FNetBitWriter Wire(nullptr, 65536);
    bool bEncoded = true;
    WireMotion.NetSerialize(Wire, nullptr, bEncoded);
    TestFalse(TEXT("motion encoding fits its writer"), Wire.IsError() || !bEncoded);
    TestEqual(TEXT("sender uses actual encoded row size"),uint64(EICoopViewWire::MotionBytes(Motion)),uint64((Wire.GetNumBits()+7)/8));
    auto Idle=Motion;Idle.HostTime+=.1;Idle.Pose+=.1;Idle.InActionClip=false;
    auto PreviousIdle=Motion;PreviousIdle.InActionClip=false;
    TestTrue(TEXT("idle phase and capture time alone do not dirty world state"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    auto Walking=Idle;
    Walking.Gait.Clip=TEXT("cwalk02");
    Walking.Gait.Pose.weight=.5f;
    TestFalse(TEXT("starting the lower layer dirties motion"),EICoopViewWire::SameMotionState(Idle,Walking));
    TestFalse(TEXT("stopping the lower layer dirties motion"),EICoopViewWire::SameMotionState(Walking,Idle));
    const auto GaitBytes=EICoopViewWire::MotionBytes(Walking)-EICoopViewWire::MotionBytes(Idle);
    TestTrue(TEXT("only active figures pay for a gait sample"),GaitBytes>32 && GaitBytes<=48);
    Walking.Gait.Pose.weight=1.1f;
    TestFalse(TEXT("invalid gait weights are rejected"),EICoopViewWire::ValidPose(Walking));
    Idle.Feet.X+=1;
    TestFalse(TEXT("movement dirties state"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    Idle=PreviousIdle;Idle.Body[2].Health-=1;
    TestFalse(TEXT("limb changes dirty state"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    // A loaded hero may already be paused. Compare an explicitly playing clip to its paused state.
    PreviousIdle.Rate=1;
    Idle=PreviousIdle;Idle.Rate=0;
    TestFalse(TEXT("pause dirties animation state"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    Idle=PreviousIdle;Idle.AttackReady=!Idle.AttackReady;
    TestFalse(TEXT("readiness change cannot be suppressed as idle"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    Idle=PreviousIdle;++Idle.DirectContacts;
    TestFalse(TEXT("confirmed contact cannot be suppressed as idle"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    Idle=PreviousIdle;Idle.InActionClip=true;PreviousIdle.InActionClip=true;Idle.Pose+=.1;
    TestFalse(TEXT("action phase changes remain sampled"),EICoopViewWire::SameMotionState(PreviousIdle,Idle));
    AddInfo(FString::Printf(TEXT("Motion struct payload: %lld bits / %.2f bytes per unit; eight rows %.2f bytes before RPC/channel headers"),
        Wire.GetNumBits(), Wire.GetNumBits() / 8.0, double(Wire.GetNumBits())));
    if (!TestTrue(TEXT("same authority state initializes the remote presentation"),
        Replica->InitializeReadView(EICoopViewWire::Decode(Shape, 7), Motion, 1))) return false;
    TestTrue(TEXT("replica has the common presentation"), EIUnitView::ReadPresentation(Replica, Remote));
    TestEqual(TEXT("both consumers see the same life state"), Remote.Alive, Local.Alive);
    // CL-523: the quest bird's hero rule is one over the presentation: a living hero takes it, shown or not, a host
    // unit and a replica alike (quest_bird.gd: u.dead only). Before, a hidden replica was refused, a hidden unit not.
    TestTrue(TEXT("the replica's hero lives"), Remote.Alive);
    TestTrue(TEXT("a living replica takes the quest bird"), AEIQuestBird::HeroTakesBird(Replica));
    TestEqual(TEXT("a hidden native unit takes the bird as it lives"), AEIQuestBird::HeroTakesBird(Character), Hidden.Alive);
    Replica->SetActorHiddenInGame(true);
    TestTrue(TEXT("a hidden living replica takes the bird too (before: refused)"), AEIQuestBird::HeroTakesBird(Replica));
    Replica->SetActorHiddenInGame(false);
    TestFalse(TEXT("no hero, no bird"), AEIQuestBird::HeroTakesBird(nullptr));
    // CL-521: the flying numbers' anchor is the presentation's OverHead on both seats; it is where each seat's copy
    // had put it (a unit's capsule centre + 0.8 of its half height, a replica's feet + 1.8 of its shown half height).
    TestTrue(TEXT("a unit's numbers start over its head"), Local.OverHead().Equals(Source->GetActorLocation()
        + FVector(0, 0, Source->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() * 0.8f), .01));
    TestTrue(TEXT("a replica's numbers start over its head"), Remote.OverHead().Equals(Replica->GetActorLocation()
        + FVector(0, 0, Replica->VisualHalfHeight() * 1.8f), .01));
    TestTrue(TEXT("one anchor for the same hero on both seats"), Remote.OverHead().Equals(Local.OverHead(), 1.0));
    const auto LocalCombat=Local.CombatState(),RemoteCombat=Remote.CombatState();
    TestTrue(TEXT("native and replica combat feedback share computed values"),LocalCombat.range==RemoteCombat.range && LocalCombat.reach==RemoteCombat.reach && LocalCombat.ranged==RemoteCombat.ranged && LocalCombat.ready==RemoteCombat.ready && LocalCombat.contacts==RemoteCombat.contacts);
    TestEqual(TEXT("both consumers see the same player membership"), Remote.PlayerUnit, Local.PlayerUnit);
    TestTrue(TEXT("both consumers see feet, independent of actor origin"), Remote.Feet.Equals(Local.Feet, .01));
    TestEqual(TEXT("sound consumers resolve the same prototype"),Remote.Prototype(),Local.Prototype());
    auto* Audio=World->GetSubsystem<UEIAudioSubsystem>();
    if(TestNotNull(TEXT("ordinary world audio service"),Audio)) {
        Audio->TickUnits();
        TestTrue(TEXT("ordinary audio enumerates visible replica figures"),Audio->UnitStates.Contains(Replica));
    }
    TestEqual(TEXT("both cameras receive the same action policy"), Remote.InActionClip(), Local.InActionClip());
    TestEqual(TEXT("both cameras receive the same idle clip"), Remote.EyeIdleClip(), Local.EyeIdleClip());
    FVector LocalEye, RemoteEye;
    if (TestTrue(TEXT("local eye rest point"), Local.Figure->RestEye(Local.EyeIdleClip(), LocalEye))
        && TestTrue(TEXT("remote eye rest point"), Remote.Figure->RestEye(Remote.EyeIdleClip(), RemoteEye)))
        TestTrue(TEXT("shared camera offset normalizes capsule and feet origins"),
            (Local.Centre() + Local.FigurePointFromCentre(LocalEye)).Equals(Remote.Centre() + Remote.FigurePointFromCentre(RemoteEye), .01));
    int32 Presented = 0;
    EIUnitView::ForEachPresentation(*World, [&](const EIUnitView::Presentation& P) {if (P.Visible) ++Presented;});
    TestEqual(TEXT("world consumers see one shown character, not the hidden fixture"), Presented, 1);
    const FVector RayStart=Remote.Feet+FVector(-200,0,40),RayEnd=Remote.Feet+FVector(200,0,40);
    float RemoteHit=1;
    TestTrue(TEXT("shared spell ray picks visible replica body"),EIDirectAim::ShownBody(World,nullptr,RayStart,RayEnd,RemoteHit)==Replica);
    EIUnitView::Presentation MeleeSource=Remote;MeleeSource.Actor=nullptr;MeleeSource.Feet-=FVector(40,0,0);MeleeSource.Radius=30;
    TestTrue(TEXT("shared melee preview picks visible replica"),EIDirectAim::ShownMelee(World,MeleeSource,FVector(1,0,0))==Replica);
    float Occluded=.01f;
    TestNull(TEXT("scenery occlusion wins before replica body"),EIDirectAim::ShownBody(World,nullptr,RayStart,RayEnd,Occluded));
    Replica->SetActorHiddenInGame(true);float HiddenHit=1;
    TestNull(TEXT("hidden replica cannot become a spell target"),EIDirectAim::ShownBody(World,nullptr,RayStart,RayEnd,HiddenHit));
    Character->SetActorHiddenInGame(false);Character->SetFogged(false);Character->bScriptHidden=false;Character->HP=100;
    Character->SetActorLocation(Remote.Feet+FVector(0,0,Character->GetSimpleCollisionHalfHeight()));
    float NativeHit=1;
    TestTrue(TEXT("same spell ray picks native body"),EIDirectAim::ShownBody(World,nullptr,RayStart,RayEnd,NativeHit)==Character);
    TestTrue(TEXT("native and replica spell rays share contact geometry"),FMath::IsNearlyEqual(NativeHit,RemoteHit,.01f));
    TestTrue(TEXT("same shared melee preview picks native body"),EIDirectAim::ShownMelee(World,MeleeSource,FVector(1,0,0))==Character);

    auto* Stationary = World->SpawnActor<AEICoopReplica>();
    auto FogRow = Motion;
    FogRow.HostTime = 10.;
    if (!TestTrue(TEXT("stationary fog fixture installs a visible baseline"),
        Stationary->InitializeReadView(EICoopViewWire::Decode(Shape, 7), FogRow, 1))) return false;
    Stationary->Tick(1.f);
    TestFalse(TEXT("stationary guest rests before its second snapshot"), Stationary->IsActorTickEnabled());
    FogRow.Fogged = true;
    FogRow.Visible = false;
    TestTrue(TEXT("a newer serial can change visibility at the same host time"),
        Stationary->ApplyViewMotion(7, 2, FogRow) == ei::coopview::Decision::Accepted);
    TestTrue(TEXT("the repeated timestamp wakes the guest for its fog fade"), Stationary->IsActorTickEnabled());
    if (Stationary->IsActorTickEnabled()) Stationary->Tick(1.f);
    TestTrue(TEXT("the stationary guest finishes hiding"), Stationary->IsHidden());

    return true;
}
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopWorldRolesTest,"CursedLands.Coop.Architecture.WorldRoles",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopWorldRolesTest::RunTest(const FString& Parameters)
{
    const auto Init=UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
    UWorld* World=UWorld::CreateWorld(EWorldType::Game,false,NAME_None,nullptr,true,ERHIFeatureLevel::Num,&Init);
    if(!TestNotNull(TEXT("isolated role world"),World))return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
    EICoopTestSeat::Set(World, NM_Standalone);
    auto* Script=World->GetSubsystem<UEIScriptSubsystem>();
    auto* Spells=World->GetSubsystem<UEISpellSubsystem>();
    auto* Audio=World->GetSubsystem<UEIAudioSubsystem>();
    auto* Pad=World->GetSubsystem<UEIGamepadSubsystem>();
    auto* Day=World->GetSubsystem<UEIDaylightSubsystem>();
    auto* PC=World->SpawnActor<AEICoopSessionPlayerController>();
    if(!TestTrue(TEXT("ordinary services and controller exist"),Script && Spells && Audio && Pad && Day && PC))return false;
    const float Before=Script->WorldHour;
    Script->Tick(1.f);
    TestTrue(TEXT("authority retains ordinary simulation clock"),Script->WorldHour>Before);
    const float HostHour=Script->WorldHour;
    EICoopTestSeat::Set(World, NM_Client);
    if(!TestEqual(TEXT("engine identifies the client world"),World->GetNetMode(),NM_Client))return false;
    // Client authority is enforced at the simulation entry points, including
    // actors created after a baseline; no controller-wide freeze is needed.
    auto* Unit=World->SpawnActor<AEIUnit>();
    auto* AI=World->SpawnActor<AEIUnitAI>();
    if(!TestTrue(TEXT("late simulation actors exist"),Unit && AI))return false;
    Unit->HoldActionAtLeast(3.f);
    Unit->Tick(.5f);static_cast<AActor*>(AI)->Tick(.5f);
    TestEqual(TEXT("client unit cannot advance its action"),Unit->ActionSeconds(),3.f);
    TestEqual(TEXT("client AI cannot advance"),AI->AiTicks,0);
    auto* Lights=World->SpawnActor<AEIHeroLights>();
    if(!TestNotNull(TEXT("unowned presentation actor"),Lights))return false;
    Lights->SetActorTickEnabled(true);
    PC->TickReplicaClient(0.f);
    TestTrue(TEXT("ordinary client tick preserves unowned presentation"),Lights->IsActorTickEnabled());
    TestTrue(TEXT("baseline adoption retains audio scheduling"),Audio->GetTickableTickType()!=ETickableTickType::Never);
    TestTrue(TEXT("baseline adoption retains input scheduling"),Pad->GetTickableTickType()!=ETickableTickType::Never);
    TestTrue(TEXT("baseline adoption retains local daylight presentation"),Day->GetTickableTickType()!=ETickableTickType::Never);
    TestTrue(TEXT("spell presentation uses ordinary scheduling"),Spells->GetTickableTickType()!=ETickableTickType::Never);
    UEIAuthoritySubsystem* Simulation[]={Script,World->GetSubsystem<UEIGridNav>(),World->GetSubsystem<UEIHostilitySubsystem>(),
        World->GetSubsystem<UEIObjectActivity>(),World->GetSubsystem<UEITrapSubsystem>(),World->GetSubsystem<UEIUnitFogSubsystem>()};
    for(auto* Service:Simulation)if(TestNotNull(TEXT("authority service"),Service))
        TestFalse(TEXT("client simulation is not scheduled"),Service->IsTickable());
    Script->Tick(60.f);
    TestEqual(TEXT("explicit client tick cannot advance simulation either"),Script->WorldHour,HostHour);
    Spells->Clock=Spells->BuffClock=0;
    Audio->bZoneStarted=true;Audio->BoredAcc=.04;
    const int32 AudioBefore=Audio->BoredTicks;
    // Querying GetTickableTickType alone is insufficient: the old controller
    // removed services from the engine's registration while that query still
    // returned Conditional. Exercise the actual engine tick registry.
    FTickableGameObject::TickObjects(World,LEVELTICK_All,false,.025f);
    TestTrue(TEXT("ordinary audio actually executes on the client"),Audio->BoredTicks>AudioBefore);
    TestEqual(TEXT("normal client spell tick advances presentation"),Spells->Clock,.025f);
    TestEqual(TEXT("normal client spell tick leaves simulation untouched"),Spells->BuffClock,0.f);
    PC->TickGuestPresentation(.025f);
    TestEqual(TEXT("controller does not tick spell presentation a second time"),Spells->Clock,.025f);
    auto* Map=World->SpawnActor<AEIMapActor>();
    if(!TestNotNull(TEXT("presentation map"),Map))return false;
    const auto ClientScene=EIWorldPresentation::Spawn(*PC,*Map,TEXT("zone1"));
    TestEqual(TEXT("complete common scene on client"),ClientScene.Actors.Num(),12);  // CL-212: AEIOrderMarks on both peers; ONE-da93c5b: AEIGroundMarks too; CL-547: AEISandStorm
    if(TestNotNull(TEXT("replica weather"),ClientScene.Rain))
        TestTrue(TEXT("client weather does not invent authority events"),ClientScene.Rain->bHeld && ClientScene.Rain->bMenu);
    if(TestNotNull(TEXT("replica tornadoes"),ClientScene.Tornadoes))
        TestTrue(TEXT("client tornadoes use accepted state"),ClientScene.Tornadoes->bReplica);
    EICoopTestSeat::Set(World, NM_Standalone);
    const auto HostScene=EIWorldPresentation::Spawn(*PC,*Map,TEXT("zone1"));
    TestEqual(TEXT("same scene census on authority"),HostScene.Actors.Num(),ClientScene.Actors.Num());
    for(int32 I=0;I<FMath::Min(HostScene.Actors.Num(),ClientScene.Actors.Num());++I) {
        auto* Host=HostScene.Actors[I].Get();auto* Client=ClientScene.Actors[I].Get();
        if(TestTrue(TEXT("both scene actors exist"),Host && Client)) {
            TestEqual(TEXT("both peers construct the same presentation classes"),Host->GetClass(),Client->GetClass());
            TestEqual(TEXT("client presentation belongs to its lifecycle owner"),Client->GetOwner(),static_cast<AActor*>(PC));
        }
    }
    if(TestNotNull(TEXT("authority tornadoes"),HostScene.Tornadoes))
        TestFalse(TEXT("authority retains weather simulation"),HostScene.Tornadoes->bReplica);
    for(auto Weak:ClientScene.Actors)if(auto* Actor=Weak.Get())Actor->Destroy();
    for(auto Weak:HostScene.Actors)if(auto* Actor=Weak.Get())Actor->Destroy();
    for(auto* Service:Simulation)if(Service)TestTrue(TEXT("authority eligibility is reversible, not permanently disabled"),Service->IsTickable());
    Script->Tick(1.f);
    TestTrue(TEXT("simulation clock resumes on authority"),Script->WorldHour>HostHour);
    return true;
}

// CL-212: a guest's selection is drawn by the host's rule. The selection's white, given the seat's selection,
// lands on a replica's figure as on a unit's, and leaves it when the unit is no longer selected or dead.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopReplicaSelectionWhiteTest, "CursedLands.Coop.Replica.SelectionWhite",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext |
     EAutomationTestFlags::ServerContext | EAutomationTestFlags::CommandletContext) |
     EAutomationTestFlags::EngineFilter)
bool FEICoopReplicaSelectionWhiteTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
    if (!TestNotNull(TEXT("native instance"), GI)) return false;
    auto Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("real native data"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("original hero model"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("real isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    // The replica comes from a real host unit's captured row, as a guest receives it (the read view).
    auto* Native = World->SpawnActor<AEIUnit>();
    auto* Replica = World->SpawnActor<AEICoopReplica>();
    auto* Marks = World->SpawnActor<AEIOrderMarks>();
    if (!TestTrue(TEXT("unit, replica and marks"), Native && Replica && Marks)) return false;
    Native->Stats = Stats;Native->HP = Stats.MaxHP;Native->Prototype = TEXT("Human Hero");Native->bPlayerUnit = true;
    Native->SetActorLocation(FVector(100, 200, 300));
    FEICoopSpawn Spawn;Spawn.View = EICoopViewWire::Capture(*Native, 52, 1);
    Spawn.View.Look.Template = Stats.Figure;Spawn.Motion = EICoopViewWire::CaptureMotion(*Native, 52, 1);
    if (!TestTrue(TEXT("replica receives real metadata and figure"), Replica->Initialize(Spawn) && Replica->Figure && Replica->ReadView())) return false;
    TestTrue(TEXT("the replica is a living presentation"), Replica->ReadView()->alive);
    TSet<const AActor*> Selected{Replica};
    Marks->PresentSelection(Selected, false);
    TestTrue(TEXT("a selected replica is drawn white"), Replica->Figure->LitBy(UEIFigureComponent::LitSelected));
    TestEqual(TEXT("one white unit"), Marks->WhiteUnits, 1);
    // CL-713: simulate the previous lighting mode on an already selected, stationary guest.
    const int32 CurrentMode = EIRenderLighting::EffectiveMode();
    const bool Path = CurrentMode == 2 || CurrentMode == 3;
    Replica->Figure->SetComponentTickEnabled(false);
    Replica->Figure->RefreshLighting(Path ? 0 : 3);
    TestEqual(TEXT("previous mode selection emission"), Replica->Figure->LitParts() > 0, Path);
    EIGraphicsSettings::RefreshWorld(World);
    TestEqual(TEXT("world refresh changes guest selection emission"), Replica->Figure->LitParts() > 0, !Path);
    TestTrue(TEXT("selection survives mode change"), Replica->Figure->LitBy(UEIFigureComponent::LitSelected));
    Marks->PresentSelection({}, false);
    TestFalse(TEXT("deselected, the white goes"), Replica->Figure->LitBy(UEIFigureComponent::LitSelected));
    TestTrue(TEXT("the host unit itself is not white"), !Native->Figure || !Native->Figure->LitBy(UEIFigureComponent::LitSelected));
    return true;
}
#endif
