#if WITH_DEV_AUTOMATION_TESTS
#include "EIAudioSubsystem.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EISaveGame.h"
#include "Kismet/GameplayStatics.h"
#include "EICoopCommandFacade.h"
#include "EIPlayerController.h"
#include "EIFormats_audio.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_spells.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIOrderMarks.h"
#include "EIFormats_marks.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Components/BoxComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/ScopeExit.h"
#include "Navigation/PathFollowingComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include <algorithm>
#include <cstring>
#include <limits>

namespace
{
    constexpr double DeckHeight = 400.0;

    FVector At(double X, double Y, double Z = 0.0)
    {
        return {X * 100.0, -Y * 100.0, Z};
    }

    std::unique_ptr<ei::Terrain> SpellFloorTerrain(bool bPond)
    {
        ei::Bytes Header(38, 0);
        const auto Put = [&](int Offset, uint32 Value)
        {
            for (int Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (8 * Index));
        };
        Put(0, ei::Terrain::MP_MAGIC);
        Put(8, 2);
        Put(12, 2);
        Put(16, 2);
        Put(20, 256);
        Put(28, 64);
        auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
        if (!Terrain) return nullptr;
        std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
        std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
        if (bPond)
        {
            Terrain->water.assign(64 * 64, -std::numeric_limits<float>::infinity());
            for (int Y = 47; Y < 58; ++Y)
                for (int X = 20; X < 37; ++X)
                    Terrain->water[Y * 64 + X] = 2.0f;
        }
        return Terrain;
    }

    std::shared_ptr<const ei::FigModel> DeckModel(float HalfWidth)
    {
        auto Model = std::make_shared<ei::FigModel>();
        ei::FigModel::Part Part;
        Part.name = "base_deck";
        Part.hasFig = true;
        Part.fig.n = 1;
        const float Geometry[] = {0, 0, 0, -HalfWidth, -HalfWidth, 0, HalfWidth, HalfWidth, 1, HalfWidth * 2};
        Part.fig.data.resize(40 + sizeof(Geometry));
        std::memcpy(Part.fig.data.data() + 40, Geometry, sizeof(Geometry));
        Model->parts.push_back(std::move(Part));
        return Model;
    }

    struct FRaisedSpellWorld
    {
        UWorld* World = nullptr;
        UEISpellSubsystem* Spells = nullptr;
        UEIGridNav* Grid = nullptr;
        const ei::Database* Db = nullptr;

        ~FRaisedSpellWorld()
        {
            if (World)
            {
                World->EndPlay(EEndPlayReason::Quit);
                World->DestroyWorld(false);
                GEngine->DestroyWorldContext(World);
            }
        }

        bool Init(bool bPond)
        {
            UGameInstance* Game = nullptr;
            if (GEngine)
                for (const FWorldContext& Context : GEngine->GetWorldContexts())
                    if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                        Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
                    {
                        Game = Context.World()->GetGameInstance();
                        Db = Data->Game().db.get();
                        break;
                    }
            if (!Game || !Db) return false;
            const auto InitValues = UWorld::InitializationValues().AllowAudioPlayback(false)
                .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
            World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &InitValues);
            if (!World) return false;
            GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
            World->SetGameInstance(Game);
            const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
            if (!World->SetGameMode(URL)) return false;
            World->InitializeActorsForPlay(URL);
            auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
            auto* Map = World->SpawnActor<AEIMapActor>();
            auto Terrain = SpellFloorTerrain(bPond);
            if (!Mode || !Map || !Terrain) return false;
            Mode->CurrentZone = TEXT("gz1g");

            ei::Mob Mob;
            Mob.scriptText = "WorldScript(Sleep(200))";  // an idle level script for tests that start the VM
            const auto AddDeck = [&](const char* Template, float X, float Y, float Z)
            {
                ei::MobObject Deck;
                Deck.kind = "OBJECT";
                Deck.nid = uint32(Mob.objects.size() + 1);
                Deck.templ = Template;
                Deck.position = {X, Y, Z};
                Mob.objects.push_back(std::move(Deck));
            };
            if (bPond)
            {
                AddDeck("wide_deck", 28, 52, 3);
                AddDeck("wide_deck", 42, 52, 0);
            }
            else
            {
                AddDeck("deck", 28, 28, 3);
                AddDeck("deck", 31, 28, 3);
                AddDeck("deck", 30, 38, 3);
                AddDeck("deck", 37, 38, 3);
            }
            Map->InitializeQueryFixture(std::move(Terrain), Mob, {{"deck", DeckModel(0.8f)}, {"wide_deck", DeckModel(3.0f)}});
            Mode->Map = Map;
            Spells = UEISpellSubsystem::Get(World);
            Grid = UEIGridNav::Get(World);
            return Spells && Grid && Grid->Applies() && Grid->EnsureReady();
        }

        AEIUnit* Unit(const TCHAR* Name, const FVector& AtLocation)
        {
            const FTransform Transform(FRotator::ZeroRotator, AtLocation);
            auto* U = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
                ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
            if (!U) return nullptr;
            U->AutoPossessAI = EAutoPossessAI::Disabled;
            U->FinishSpawning(Transform);
            U->DisplayName = Name;
            U->Side = 0;
            U->Stats.MaxHP = 10000.0f;
            U->HP = 9000.0f;
            return U;
        }

        bool FloorCollision(const FVector& Top)
        {
            auto* Floor = World->SpawnActor<AActor>();
            if (!Floor) return false;
            auto* Box = NewObject<UBoxComponent>(Floor);
            Floor->SetRootComponent(Box);
            Box->SetBoxExtent(FVector(300.0, 300.0, 2.0));
            Box->SetCollisionObjectType(ECC_WorldStatic);
            Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
            Box->SetCollisionResponseToAllChannels(ECR_Block);
            Box->RegisterComponent();
            Floor->SetActorLocation(Top - FVector(0, 0, 2.0));
            return true;
        }
    };
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRaisedSpellRecipientsTest, "CursedLands.Campaign.Combat.RaisedSpellRecipients",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRaisedSpellRecipientsTest::RunTest(const FString& Parameters)
{
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("base campaign spell database and actual grid built from authored scenery"), Fixture.Init(false))) return false;
    const auto Healing = ei::spells::parse(*Fixture.Db, "healing{t2}");
    const auto Lightning = ei::spells::parse(*Fixture.Db, "lightning{t2}");
    if (!TestTrue(TEXT("stock multi-recipient healing is untraced and lightning is traced"),
        Healing.proto && Lightning.proto && Healing.targets == 3 && Lightning.targets == 3
        && !ei::Database::number(*Healing.proto, "require_trace", 0.0)
        && ei::Database::number(*Lightning.proto, "require_trace", 0.0) != 0.0)) return false;

    auto* Caster = Fixture.Unit(TEXT("caster"), At(34.25, 28.25, 200));
    auto* High = Fixture.Unit(TEXT("high"), At(28.25, 28.25, 200));
    auto* HighOther = Fixture.Unit(TEXT("high other"), At(31.25, 28.25, 200));
    auto* Ground = Fixture.Unit(TEXT("ground"), At(26.25, 28.25, 200));
    if (!TestTrue(TEXT("four actual units, with identical rendered height"), Caster && High && HighOther && Ground)) return false;
    if (!TestTrue(TEXT("BASE floor is four metres higher than the ground candidate in the built grid"),
        Fixture.Grid->StandZ(High->LogicLocation()) > Fixture.Grid->StandZ(Ground->LogicLocation()) + 399.0)) return false;

    const auto CheckOrder = [&](bool bOwnerless, AEIUnit* Explicit, const FVector& Point, const TCHAR* First, const TCHAR* Second)
    {
        auto& Targets = bOwnerless ? Fixture.Spells->CastsFromTargets : Fixture.Spells->MultiTargets;
        Targets.Reset();
        if (bOwnerless)
            Fixture.Spells->CastFrom(TEXT("healing{t2}"), Caster->LogicLocation(), Explicit, Point);
        else
            Fixture.Spells->CastUnit(Caster, TEXT("healing{t2}"), Explicit, Point);
        const FString Prefix = bOwnerless ? TEXT("ownerless cast") : TEXT("unit cast");
        if (TestEqual(Prefix + TEXT(" has three eligible recipients"), Targets.Num(), 3))
        {
            TestEqual(Prefix + (Explicit ? TEXT(" picks the explicit target first") : TEXT(" ranks from zero for a point without a target")), Targets[0], FString(First));
            TestEqual(Prefix + (Explicit ? TEXT(" ranks the next candidate from the explicit target's floor") : TEXT(" chooses the closest remaining recipient in three dimensions")), Targets[1], FString(Second));
        }
    };
    for (const bool bOwnerless : {false, true})
    {
        CheckOrder(bOwnerless, nullptr, At(29.25, 28.25, 900), TEXT("ground"), TEXT("high"));
        CheckOrder(bOwnerless, High, High->LogicLocation(), TEXT("high"), TEXT("high other"));
    }

    // AUD-3be1eba: a cast samples each pool unit's ground once (before: every unit again each of the three picks, 4 +
    // 3 + 2), and a party caster finds its members once (before: a walk over the world for every pick it did not know).
    for (const bool bOwnerless : {false, true})
    {
        const int32 Before = Fixture.Spells->RecipientGroundSamples;
        CheckOrder(bOwnerless, nullptr, At(29.25, 28.25, 900), TEXT("ground"), TEXT("high"));
        const int32 Samples = Fixture.Spells->RecipientGroundSamples - Before;
        AddInfo(FString::Printf(TEXT("%s cast: %d ground samples for three recipients"), bOwnerless ? TEXT("ownerless") : TEXT("unit"), Samples));
        TestTrue(TEXT("one ground sample per pool unit (four units)"), Samples >= 3 && Samples <= 4);
    }
    {
        TGuardValue<bool> Party(Caster->bPlayerUnit, true);
        const int32 Walks = Fixture.Spells->PartyNoticeWalks, Refused = Fixture.Spells->MultiRefused;
        Fixture.Spells->CastUnit(Caster, TEXT("healing{t2}"), nullptr, At(29.25, 28.25, 900));
        AddInfo(FString::Printf(TEXT("party caster: %d picks refused, %d party walks"), Fixture.Spells->MultiRefused - Refused,
            Fixture.Spells->PartyNoticeWalks - Walks));
        TestTrue(TEXT("a party caster refuses the unknown picks"), Fixture.Spells->MultiRefused - Refused >= 2);
        TestEqual(TEXT("its party is found once a cast"), Fixture.Spells->PartyNoticeWalks - Walks, 1);
    }

    for (AEIUnit* U : {Caster, High, HighOther, Ground}) U->bScriptHidden = true;
    auto* TraceCaster = Fixture.Unit(TEXT("trace caster"), At(37.25, 38.25, DeckHeight + 100));
    auto* Pick = Fixture.Unit(TEXT("trace recipient"), At(30.25, 38.25, DeckHeight + 100));
    if (!TestTrue(TEXT("traced spell source and target on separate raised floors"), TraceCaster && Pick && Pick->Figure)) return false;
    const FVector From(TraceCaster->LogicLocation().X, TraceCaster->LogicLocation().Y, TraceCaster->EyeZ(true));
    const double Offset = 180.0 * Pick->Figure->FigureHalfZ;
    if (!TestTrue(TEXT("production grid blocks the terrain-level endpoint but clears the authored-floor endpoint"),
        Fixture.Grid->SightRay(From, At(30.25, 38.25, Offset)) < 0.1f
        && Fixture.Grid->SightRay(From, At(30.25, 38.25, DeckHeight + Offset)) >= 0.1f)) return false;

    Fixture.Spells->MultiTargets.Reset();
    Fixture.Spells->CastUnit(TraceCaster, TEXT("lightning{t2}"), Pick, Pick->LogicLocation());
    TestTrue(TEXT("unit trace reaches the raised target"), Fixture.Spells->MultiTargets.Contains(TEXT("trace recipient")));
    Fixture.Spells->CastsFromTargets.Reset();
    Fixture.Spells->CastFrom(TEXT("lightning{t2}"), From, Pick, Pick->LogicLocation());
    TestTrue(TEXT("ownerless trace reaches the raised target using its supplied source height"), Fixture.Spells->CastsFromTargets.Contains(TEXT("trace recipient")));
    // AUD-cd5b691: a trap's authored source height is the effect source too (FX, sound, missiles); a script cast
    // without one stands on the terrain under its point.
    Fixture.Spells->CastFrom(TEXT("lightning{t2}"), From, Pick, Pick->LogicLocation(), true);
    TestEqual(TEXT("the trap's source keeps its height (before: the terrain's)"), Fixture.Spells->LastCastFromSource.Z, From.Z, 0.5);
    if (const AEIMapActor* Map = AEIMapActor::Find(Fixture.Spells))
    {
        Fixture.Spells->CastFrom(TEXT("lightning{t2}"), From, Pick, Pick->LogicLocation());
        TestEqual(TEXT("a script cast's source stands on the terrain"), Fixture.Spells->LastCastFromSource.Z,
            double(Map->HeightAtEI(float(From.X / 100.0), float(-From.Y / 100.0))) * 100.0, 0.5);
    }
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRaisedGridTeleportTest, "CursedLands.Campaign.Combat.RaisedGridTeleport",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRaisedGridTeleportTest::RunTest(const FString& Parameters)
{
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("base campaign spell database and actual pond-and-bridge grid"), Fixture.Init(true))) return false;
    const auto Teleport = ei::spells::parse(*Fixture.Db, "teleport");
    if (!TestTrue(TEXT("stock Teleport is available"), Teleport.proto && Teleport.code == "teleport")) return false;

    const FVector High = At(28.25, 52.25);
    const FVector Low = At(42.25, 52.25);
    const FVector Dry = At(50.25, 52.25);
    const FVector Pond = At(35.25, 52.25);
    if (!TestTrue(TEXT("real collision decks inside and above the original projection window"),
        Fixture.FloorCollision(At(28, 52, DeckHeight)) && Fixture.FloorCollision(At(42, 52, 100)))) return false;
    auto* Caster = Fixture.Unit(TEXT("teleporter"), At(48.25, 52.25, 150));
    auto* AI = Fixture.World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("actual caster with native AI controller"), Caster && AI)) return false;
    AI->Possess(Caster);
    if (!TestTrue(TEXT("caster was registered with its exact movement class"), Caster->GetController() == AI && Caster->bGridMotored)) return false;
    FVector Projected;
    if (!TestTrue(TEXT("grid admits the exact high bridge above the same deep water that rejects the open pond"),
        Fixture.Grid->NearestWalkable(Caster, High, 0.0f, Projected)
        && FVector::Dist2D(High, Projected) < 0.1f
        && !Fixture.Grid->NearestWalkable(Caster, Pond, 0.0f, Projected))) return false;

    const auto Cast = [&](const FVector& To)
    {
        Fixture.Spells->Apply(Caster, TEXT("teleport"), nullptr, To);
        for (int32 Tick = 0; Tick < 30; ++Tick) Fixture.Spells->Tick(ei::play::LogicTick);
    };
    const auto CheckArrive = [&](const TCHAR* Label, const FVector& To, double Ground)
    {
        const int32 Arrived = Fixture.Spells->TeleportsArrived;
        const int32 Stops = AI->ScriptStops;
        Cast(To);
        TestEqual(FString(Label) + TEXT(" admits once"), Fixture.Spells->TeleportsArrived, Arrived + 1);
        TestEqual(FString(Label) + TEXT(" clears the previous action"), AI->ScriptStops, Stops + 1);
        const FVector Feet = Caster->FeetLocation();
        TestTrue(FString(Label) + TEXT(" holds exact destination XY"), FVector::Dist2D(Feet, To) < 0.1f);
        TestTrue(FString(Label) + TEXT(" places stationary feet two centimetres above support"),
            FMath::IsNearlyEqual(Feet.Z, Ground + 2.0, 0.1));
    };
    CheckArrive(TEXT("high bridge"), High, DeckHeight);
    CheckArrive(TEXT("low bridge"), Low, 100.0);
    CheckArrive(TEXT("dry ground"), Dry, 0.0);
    const FVector Before = Caster->GetActorLocation();
    const int32 Failed = Fixture.Spells->TeleportsFailed;
    // PAR-0061ca8: a hero's failed teleport says its "can't teleport" line (ack 0x10); before, nothing was said.
    Caster->bPlayerUnit = true;
    UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(Caster);
    if (!TestNotNull(TEXT("the audio subsystem"), Audio)) return false;
    const int32 Refusals = Audio->AcksByCode.FindRef(ei::acks::CANT_TELEPORT);
    Cast(Pond);
    Caster->bPlayerUnit = false;
    TestEqual(TEXT("blocked pond records one failed cast"), Fixture.Spells->TeleportsFailed, Failed + 1);
    TestEqual(TEXT("PAR-0061ca8: the hero says it cannot teleport (before: silent)"),
        Audio->AcksByCode.FindRef(ei::acks::CANT_TELEPORT), Refusals + 1);
    TestTrue(TEXT("blocked pond preserves the caster's current position"), Caster->GetActorLocation().Equals(Before));
    return !HasAnyErrors();
}

// PAR-db92669 (Q-180): a move order's members head 1 m from the click in the direction each stands from their centre
// (game.exe FormationOffsets 0x66fd30), when a path from the click reaches that point within 2 m; the party keeps its
// arrangement. Before: the first selected on the click, the next on Godot's ring slot 1.6 m east, whatever their places.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFormationOffsetsTest, "CursedLands.Campaign.Navigation.FormationOffsets",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFormationOffsetsTest::RunTest(const FString& Parameters)
{
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign grid fixture"), Fixture.Init(false))) return false;
    // West stands west, east stands east, and the selection lists the east one first.
    auto* East = Fixture.Unit(TEXT("east"), At(32.25, 30.25, 150));
    auto* West = Fixture.Unit(TEXT("west"), At(28.25, 30.25, 150));
    TArray<AEIUnitAI*> AIs;
    for (AEIUnit* U : {East, West})
    {
        auto* AI = Fixture.World->SpawnActor<AEIUnitAI>();
        if (!TestTrue(TEXT("unit and AI"), U && AI)) return false;
        AI->Possess(U);
        U->bPlayerUnit = true;
        AIs.Add(AI);
    }
    const TArray<TWeakObjectPtr<AEIUnit>> Selection{East, West};
    const TSharedPtr<FEIGroupMove> Group = EICoopCommand::GroundGroup(Selection);
    if (!TestTrue(TEXT("one group of both"), Group.IsValid() && Group->Members.Num() == 2)) return false;
    TestTrue(TEXT("the group's centre is between them"), FVector::Dist2D(Group->Centre, At(30.25, 30.25)) < 1.0);
    const FVector Click = At(30.25, 40.25);
    const FVector EastTo = AEIPlayerController::IssueGroundOrder(*East, Click, 0, {}, false, {}, Group);
    const FVector WestTo = AEIPlayerController::IssueGroundOrder(*West, Click, 1, {}, false, {}, Group);
    TestTrue(TEXT("PAR-db92669: the east one heads 1 m east of the click (before: onto the click)"),
        FVector::Dist2D(EastTo, Click + FVector(100, 0, 0)) < 1.0);
    TestTrue(TEXT("PAR-db92669: the west one heads 1 m west of it (before: 1.6 m east, crossing over)"),
        FVector::Dist2D(WestTo, Click - FVector(100, 0, 0)) < 1.0);
    for (AEIUnitAI* AI : AIs) AI->ScriptStop();
    // The swarm (Ctrl / aimed ground click) by the same rule: its movers' group, the same points (before: the ring).
    const TSharedPtr<FEIGroupMove> Swarm = EICoopCommand::GroundGroup(Selection, true);
    if (!TestTrue(TEXT("the swarm's movers are one group"), Swarm.IsValid() && Swarm->Members.Num() == 2)) return false;
    const FVector EastSwarm = AEIPlayerController::IssueGroundOrder(*East, Click, 0, {}, false, 0, Swarm);
    const FVector WestSwarm = AEIPlayerController::IssueGroundOrder(*West, Click, 1, {}, false, 0, Swarm);
    TestTrue(TEXT("PAR-db92669: the swarm's east one heads 1 m east"), FVector::Dist2D(EastSwarm, EastTo) < 1.0);
    TestTrue(TEXT("PAR-db92669: the swarm's west one heads 1 m west (before: the ring slot)"), FVector::Dist2D(WestSwarm, WestTo) < 1.0);
    // A lone mover goes to the click itself.
    const FVector LoneTo = AEIPlayerController::IssueGroundOrder(*West, Click, 0, {}, false, {}, nullptr);
    TestTrue(TEXT("a lone mover heads to the click"), FVector::Dist2D(LoneTo, Click) < 1.0);
    for (AEIUnitAI* AI : AIs) AI->ScriptStop();
    return !HasAnyErrors();
}

// PAR-ea82e4a: a scripted follower (logic model 6) whose leader stands 6 m above it and half a metre aside sets off (3D
// beyond FollowMaxDist), but the grid's MoveTo has it already at the goal on the ground and finishes nothing. It stood
// in Walking for good; it is idle again and keeps looking.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFollowLeaderOverheadTest, "CursedLands.Campaign.AI.FollowLeaderOverhead",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFollowLeaderOverheadTest::RunTest(const FString& Parameters)
{
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign grid fixture"), Fixture.Init(false))) return false;
    auto* Follower = Fixture.Unit(TEXT("follower"), At(28.25, 28.25, 150));
    auto* Leader = Fixture.Unit(TEXT("leader"), At(28.75, 28.25, 750));
    auto* AI = Fixture.World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("units and AI"), Follower && Leader && AI)) return false;
    AI->Possess(Follower);
    if (!TestTrue(TEXT("the follower walks on the grid"), Follower->GetController() == AI && Follower->bGridMotored)) return false;
    Follower->Side = Leader->Side = 1;
    AI->ScriptCalm(6, Follower->GetActorLocation(), 0.0f, 0.0f, Leader);
    AI->StartCalm();
    TestEqual(TEXT("the leader 3D beyond FollowMaxDist is followed"), AI->FollowWalks, 1);
    TestTrue(TEXT("PAR-ea82e4a: reached on the ground, the follower is not left walking (before: Walking for good)"),
        AI->State != AEIUnitAI::EState::Walking);
    TestTrue(TEXT("it is idle and looks again soon"), AI->State == AEIUnitAI::EState::Idle && AI->RetryIn > 0.0f);
    // The leader walks off: the next look (the idle retry's StartCalm) takes it up again.
    Leader->SetActorLocation(At(40.25, 28.25, 150));
    AI->StartCalm();
    TestEqual(TEXT("it follows the leader when it leaves"), AI->FollowWalks, 2);
    return !HasAnyErrors();
}

// GH-263: an AI unit walking on the grid whose move is replaced (a chase or wander replan) keeps moving through the
// replacement. Before: the aborted request zeroed its velocity until the next grid step, the unit showed its idle
// clip for a frame and restarted the walk at frame 0, so the step it had just played (sound, print, shake) came again.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDirectIdleOnDeckTest, "CursedLands.Campaign.Navigation.DirectIdleStaysOnDeck",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDirectIdleOnDeckTest::RunTest(const FString& Parameters)
{
    // CL-144: a first-person (direct) hero standing on a bridge deck stays on it. The idle direct unit's capsule ran
    // its own gravity and floor sweep, so where the deck gave it nothing to stand on it fell to the ground below.
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign grid fixture with authored decks"), Fixture.Init(false))) return false;
    auto* Hero = Fixture.Unit(TEXT("hero"), At(28.25, 28.25, 200));
    auto* AI = Fixture.World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("hero with native AI controller"), Hero && AI)) return false;
    Hero->bPlayerUnit = true;
    AI->Possess(Hero);
    if (!TestTrue(TEXT("hero is grid motored"), Hero->bGridMotored)) return false;
    const double Deck = Fixture.Grid->StandZ(Hero->LogicLocation());
    if (!TestTrue(FString::Printf(TEXT("the deck stands over the ground (%.0f cm)"), Deck), Deck > 250.0)) return false;
    auto* Move = Hero->GetCharacterMovement();
    const double Half = Hero->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
    Hero->SetActorLocation(FVector(At(28.25, 28.25).X, At(28.25, 28.25).Y, Deck + Half));
    Move->SetMovementMode(MOVE_Walking);
    AI->SetDirectControlled(true);
    ON_SCOPE_EXIT { AI->SetDirectControlled(false); };
    // Idle in first person for two seconds: the grid's logic ticks, and the capsule's own movement tick whenever the
    // engine would run it.
    for (int32 Tick = 0; Tick < 40; ++Tick)
    {
        Fixture.Grid->LogicTick(Fixture.World->GetTimeSeconds());
        if (Move->IsComponentTickEnabled()) Move->TickComponent(0.05f, LEVELTICK_All, &Move->PrimaryComponentTick);
    }
    const double Feet = Hero->GetActorLocation().Z - Half;
    TestEqual(TEXT("the idle direct hero is still standing on the deck"), Feet, Deck, 5.0);
    TestTrue(TEXT("the idle direct hero kept its spot"), FVector::Dist2D(Hero->GetActorLocation(), At(28.25, 28.25)) < 5.0);
    TestFalse(TEXT("the engine capsule does not settle an idle direct unit"), Move->IsComponentTickEnabled());
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILoadedDeadPartyDefeatTest, "CursedLands.Campaign.Party.LoadedDeadPartyDefeat",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILoadedDeadPartyDefeatTest::RunTest(const FString& Parameters)
{
    // AUD-63fd396: a solo save restores its fallen heroes as corpses, so the live death callback never runs. Once the
    // load is complete an entirely dead party gets the defeat prompt; one living mercenary keeps the game going.
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign play-mode fixture"), Fixture.Init(false))) return false;
    auto* Mode = Fixture.World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("play game mode"), Mode)) return false;
    TGuardValue<bool> GameOver(Mode->bGameOver, false);
    TGuardValue<int32> GameOvers(Mode->GameOvers, 0);
    TGuardValue<TArray<TObjectPtr<AEIUnit>>> Party(Mode->Party, {});
    auto* Hero = Fixture.Unit(TEXT("hero"), At(20, 20, 200));
    auto* Merc = Fixture.Unit(TEXT("merc"), At(22, 20, 200));
    if (!TestTrue(TEXT("hero and mercenary"), Hero && Merc)) return false;
    Hero->bPlayerUnit = Merc->bPlayerUnit = true;
    Merc->MercNumber = 1;
    Mode->CheckLoadedPartyDefeat();
    TestEqual(TEXT("an empty party is no defeat"), Mode->GameOvers, 0);
    Hero->Kill();  // as a save restores it: dead before it joins the party
    Mode->Party = {Hero, Merc};
    Mode->CheckLoadedPartyDefeat();
    TestFalse(TEXT("a living mercenary keeps a loaded game going"), Mode->bGameOver);
    TestEqual(TEXT("no defeat prompt with a survivor"), Mode->GameOvers, 0);
    Mode->Party.Reset();
    Merc->Kill();
    Mode->Party = {Hero, Merc};
    Mode->CheckLoadedPartyDefeat();
    TestTrue(TEXT("an entirely dead loaded party is defeated"), Mode->bGameOver);
    TestEqual(TEXT("the defeat prompt opens once"), Mode->GameOvers, 1);
    Mode->CheckLoadedPartyDefeat();
    TestEqual(TEXT("and only once"), Mode->GameOvers, 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellPartyIdentityTest, "CursedLands.Campaign.Party.SpellPartyIdentity",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellPartyIdentityTest::RunTest(const FString& Parameters)
{
    // AUD-aba1ed7: a running spell saved with party actors keeps them on a revisit with the mercenaries in another
    // order, and is cancelled when its actor left the party; it never lands on whoever now holds the old slot.
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign play-mode fixture"), Fixture.Init(false))) return false;
    auto* Mode = Fixture.World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestNotNull(TEXT("play game mode"), Mode)) return false;
    TGuardValue<TArray<TObjectPtr<AEIUnit>>> Party(Mode->Party, {});
    auto* Hero = Fixture.Unit(TEXT("hero"), At(20, 20, 200));
    auto* MercA = Fixture.Unit(TEXT("merc a"), At(22, 20, 200));
    auto* MercB = Fixture.Unit(TEXT("merc b"), At(24, 20, 200));
    if (!TestTrue(TEXT("hero and two mercenaries"), Hero && MercA && MercB)) return false;
    Hero->MobName = TEXT("Zak");
    MercA->MercNumber = 3;
    MercB->MercNumber = 7;
    Mode->Party = {Hero, MercA, MercB};
    TArray<FEISavedSpell> Rows;
    FEISavedSpell& Heal = Rows.AddDefaulted_GetRef();  // merc a heals the hero
    Heal.Spell = TEXT("heal");
    Heal.Caster = Mode->SpellRef(MercA);
    Heal.Target = Mode->SpellRef(Hero);
    FEISavedSpell& Teleport = Rows.AddDefaulted_GetRef();  // merc b's own spell
    Teleport.Spell = TEXT("teleport");
    Teleport.Caster = Mode->SpellRef(MercB);
    FEISavedSpell& Old = Rows.AddDefaulted_GetRef();  // an older save: the slot alone
    Old.Spell = TEXT("old");
    Old.Caster = -3;
    Mode->KeySpellParty(Rows);
    Rows[2].CasterParty.Reset();
    TestEqual(TEXT("a mercenary is saved by its number"), Rows[0].CasterParty, FString(TEXT("merc:3")));
    TestEqual(TEXT("a hero by its name"), Rows[0].TargetParty, FString(TEXT("hero:zak")));

    Mode->Party = {Hero, MercB, MercA};  // the same mercenaries back in another order
    TArray<FEISavedSpell> Back = Mode->SpellRowsForParty(Rows);
    if (!TestEqual(TEXT("every row stays"), Back.Num(), 3)) return false;
    TestTrue(TEXT("the heal's caster is still merc a"), Mode->UnitOfRef(Back[0].Caster) == MercA);
    TestTrue(TEXT("the heal's target is still the hero"), Mode->UnitOfRef(Back[0].Target) == Hero);
    TestTrue(TEXT("the teleport is still merc b's"), Mode->UnitOfRef(Back[1].Caster) == MercB);
    TestEqual(TEXT("a row without keys keeps its slot"), Back[2].Caster, -3);

    Mode->Party = {Hero, MercB};  // merc a left before the return
    Back = Mode->SpellRowsForParty(Rows);
    TestFalse(TEXT("merc a's heal is cancelled, not moved to merc b"),
        Back.ContainsByPredicate([](const FEISavedSpell& S) { return S.Spell == TEXT("heal"); }));
    const FEISavedSpell* Kept = Back.FindByPredicate([](const FEISavedSpell& S) { return S.Spell == TEXT("teleport"); });
    TestTrue(TEXT("merc b's teleport stays with merc b"), Kept && Mode->UnitOfRef(Kept->Caster) == MercB);

    MercA->MercNumber = 7;  // two units share a key: nobody, never a guess
    Mode->Party = {Hero, MercA, MercB};
    Back = Mode->SpellRowsForParty(Rows);
    TestFalse(TEXT("an ambiguous key cancels the row"),
        Back.ContainsByPredicate([](const FEISavedSpell& S) { return S.Spell == TEXT("teleport"); }));
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHireKeepsScriptWalkTest, "CursedLands.Campaign.Party.HireKeepsScriptWalk",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHireKeepsScriptWalkTest::RunTest(const FString& Parameters)
{
    // AUD-a7751d5: a companion hired (or dismissed) while a story order moves it keeps that order; a hire with no
    // script order still ends the unit's own pursuit.
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign play-mode fixture"), Fixture.Init(false))) return false;
    auto* Mode = Fixture.World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Script = UEIScriptSubsystem::Get(Fixture.World);
    if (!TestTrue(TEXT("play game mode and script VM"), Mode && Mode->Map && Script)) return false;
    TGuardValue<TArray<TObjectPtr<AEIUnit>>> Party(Mode->Party, {});
    const auto Npc = [&](const TCHAR* Name, double X, int64 Id, int32 Spawn, bool bHero) -> AEIUnit*
    {
        AEIUnit* U = Fixture.Unit(Name, At(X, 20, 200));
        auto* AI = Fixture.World->SpawnActor<AEIUnitAI>();
        if (!U || !AI) return nullptr;
        U->bPlayerUnit = bHero;
        U->ScriptId = Id;
        U->SpawnIndex = Spawn;
        AI->Possess(U);
        AI->Configure(bHero ? 0 : 1, 500.0f, U->GetActorLocation());
        AI->SetMotivations(bHero ? 0 : 1, 0, bHero);
        return U;
    };
    AEIUnit* Leader = Npc(TEXT("leader"), 20, 106, -1, true);
    AEIUnit* Walker = Npc(TEXT("walker"), 32, 102, 0, false);
    AEIUnit* Idle = Npc(TEXT("idle"), 36, 103, 1, false);
    if (!TestTrue(TEXT("leader, walker and an idle companion"), Leader && Walker && Idle)) return false;
    Mode->Party = {Leader};
    if (!TestTrue(TEXT("script VM starts on the fixture map"), Script->Start(Mode->Map, {Walker, Idle}, {Leader}))) return false;
    auto* WalkerAI = Cast<AEIUnitAI>(Walker->GetController());
    auto* IdleAI = Cast<AEIUnitAI>(Idle->GetController());
    FString SnippetErrors;
    if (!TestTrue(TEXT("the story order is posted: ") + SnippetErrors, Script->RunSnippet(TEXT("Follow(GetObject(102),GetObject(106))"), &SnippetErrors))) { AddError(SnippetErrors); return false; }
    Script->Tick(ei::play::LogicTick);
    if (!TestTrue(TEXT("the walker is carrying out its story order"), Script->IsScriptBusy(Walker))) return false;
    const int32 Stops = WalkerAI->ScriptStops;
    if (!TestTrue(TEXT("the walker is hired"), Mode->HireUnit(Walker, 5))) return false;
    TestEqual(TEXT("hiring does not stop the walk under way"), WalkerAI->ScriptStops, Stops);
    TestTrue(TEXT("the story order still owns the walker"), Script->IsScriptBusy(Walker));
    const int32 IdleStops = IdleAI->ScriptStops;
    TestFalse(TEXT("the idle companion has no story order"), Script->IsScriptBusy(Idle));
    if (!TestTrue(TEXT("the idle companion is hired"), Mode->HireUnit(Idle, 6))) return false;
    TestEqual(TEXT("a hire without a story order still stops the unit's own pursuit"), IdleAI->ScriptStops, IdleStops + 1);
    return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGridReplanKeepsStrideTest, "CursedLands.Campaign.Navigation.ReplanKeepsStride",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGridReplanKeepsStrideTest::RunTest(const FString& Parameters)
{
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign grid fixture"), Fixture.Init(true))) return false;
    auto* Walker = Fixture.Unit(TEXT("walker"), At(50.25, 40.25, 150));
    auto* AI = Fixture.World->SpawnActor<AEIUnitAI>();
    if (!TestTrue(TEXT("walker with native AI controller"), Walker && AI)) return false;
    Walker->bPlayerUnit = false;
    AI->Possess(Walker);
    if (!TestTrue(TEXT("walker is grid motored"), Walker->bGridMotored)) return false;
    AI->MoveToLocation(At(58.25, 40.25), 10.0f, false);
    for (int32 Tick = 0; Tick < 8 && Walker->GetVelocity().Size2D() <= 10.0; ++Tick) Fixture.Grid->LogicTick(Fixture.World->GetTimeSeconds());
    if (!TestTrue(TEXT("the walk is under way"), Walker->GetVelocity().Size2D() > 10.0 && AI->GetMoveStatus() == EPathFollowingStatus::Moving)) return false;
    // A slight correction, as a chase replan makes.
    AI->MoveToLocation(At(58.25, 41.0), 10.0f, false);
    TestEqual(TEXT("the replacement is moving"), int32(AI->GetMoveStatus()), int32(EPathFollowingStatus::Moving));
    TestTrue(TEXT("the replaced walk keeps its velocity until the next grid step"), Walker->GetVelocity().Size2D() > 10.0);
    // A plain stop still stops the unit at once.
    AI->StopMovement();
    TestTrue(TEXT("a stop still clears the velocity"), Walker->GetVelocity().IsNearlyZero());
    return !HasAnyErrors();
}

// AUD-c78e0fa: the order notice asks the strike's ray from where the unit stands (unit.gd _ghost_in_range), not distance
// alone: a target in reach behind a raised floor (the grid's wall) is not "already in range", so the marks show the
// walk round, or the cross, as the strike itself would need (AttackSightClear refuses it there).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIOrderNoticeRayTest, "CursedLands.Campaign.Combat.OrderNoticeRay",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIOrderNoticeRayTest::RunTest(const FString& Parameters)
{
    FRaisedSpellWorld Fixture;
    if (!TestTrue(TEXT("campaign data and a grid built from authored decks"), Fixture.Init(false))) return false;
    auto* Marks = Fixture.World->SpawnActor<AEIOrderMarks>();
    auto* Attacker = Fixture.Unit(TEXT("attacker"), At(26.25, 38.25, 200));
    if (!TestTrue(TEXT("marks and attacker"), Marks && Attacker)) return false;
    const auto Notice = [&](const FVector& TargetAt, FEIOrderNotice& Out)
    {
        Out = FEIOrderNotice();
        return Marks->BuildOrder(Attacker, TargetAt, ei::marks::Attack, 1000.0f, Out);
    };
    const auto EyeOf = [](const AEIUnit* U) { return FVector(U->LogicLocation().X, U->LogicLocation().Y, U->EyeZ(true)); };

    // Control: in reach with nothing between them, the attack starts where the attacker stands.
    auto* Open = Fixture.Unit(TEXT("open"), At(26.25, 33.25, 200));
    if (!TestNotNull(TEXT("open target"), Open)) return false;
    Fixture.Grid->AddUnit(Attacker);  // as a campaign unit joins the grid
    Fixture.Grid->AddUnit(Open);
    TestTrue(TEXT("the open target is seen"), Fixture.Grid->SightRay(EyeOf(Attacker), EyeOf(Open)) >= 0.1f);
    FEIOrderNotice N;
    if (!TestTrue(TEXT("notice for the open target"), Notice(Open->GetActorLocation(), N))) return false;
    TestEqual(TEXT("open target in reach: no dots"), N.DotsMode, int32(ei::marks::NoDots));
    TestFalse(TEXT("open target in reach: the ring"), N.bCross);
    TestEqual(TEXT("no ray refused"), Marks->RayBlockedNotices, 0);
    Open->Destroy();

    // Behind the deck at x = 30: 8 m away, in the 10 m reach, but the grid's ray from the attacker's eye is blocked.
    auto* Hidden = Fixture.Unit(TEXT("hidden"), At(34.25, 38.25, 200));
    if (!TestNotNull(TEXT("hidden target"), Hidden)) return false;
    Fixture.Grid->AddUnit(Hidden);
    if (!TestTrue(TEXT("the deck blocks the attacker's sight of it"), Fixture.Grid->SightRay(EyeOf(Attacker), EyeOf(Hidden)) < 0.1f)) return false;
    TestTrue(TEXT("the grid finds the target at its place"), Fixture.Grid->UnitAt(Hidden->GetActorLocation()) == Hidden);
    TestTrue(TEXT("the grid applies to the marks"), Fixture.Grid->AppliesTo(Marks));
    if (!TestTrue(TEXT("notice for the hidden target"), Notice(Hidden->GetActorLocation(), N))) return false;
    TestTrue(TEXT("a blocked target in reach is not already in range: dots to walk, or the cross"),
        N.DotsMode != int32(ei::marks::NoDots) || N.bCross);
    TestEqual(TEXT("the ray refused the reach once"), Marks->RayBlockedNotices, 1);
    return !HasAnyErrors();
}

// ACC-a16fabe: CanActFrom's line of sight: an attack beyond sqrt(10) m needs the grid's sight ray from eye to eye (>= 0.1).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRangedSightOverTerrainTest, "CursedLands.Campaign.Combat.AttackNeedsSightOverTerrain",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIRangedSightOverTerrainTest::RunTest(const FString& Parameters)
{
	FRaisedSpellWorld Fixture;
	if (!TestTrue(TEXT("campaign data and a grid built from authored decks"), Fixture.Init(false))) return false;
	auto* Archer = Fixture.Unit(TEXT("archer"), At(26.25, 38.25, 200));
	auto* Open = Fixture.Unit(TEXT("open"), At(26.25, 33.25, 200));      // 5 m, nothing between (FEIOrderNoticeRayTest's control)
	auto* Hidden = Fixture.Unit(TEXT("hidden"), At(34.25, 38.25, 200));  // 8 m, behind the deck at x = 30
	AEIUnitAI* AI = Fixture.World->SpawnActor<AEIUnitAI>();
	if (!TestTrue(TEXT("archer, targets and a brain"), Archer && Open && Hidden && AI)) return false;
	AI->Possess(Archer);
	Archer->bPlayerUnit = true;          // the 1.05 x sight-range rule is NPC-only (FEIAttackSightRangeTest); only the ray is asked here
	for (AEIUnit* U : {Archer, Open, Hidden}) Fixture.Grid->AddUnit(U);
	const auto EyeOf = [](const AEIUnit* U) { return FVector(U->LogicLocation().X, U->LogicLocation().Y, U->EyeZ(true)); };
	if (!TestTrue(TEXT("the deck blocks the archer's sight of it"), Fixture.Grid->SightRay(EyeOf(Archer), EyeOf(Hidden)) < 0.1f)) return false;
	TestTrue(TEXT("a target in the open can be shot"), AI->AttackSightClear(Open));
	TestFalse(TEXT("a target behind the raised floor cannot (before: shot anyway)"), AI->AttackSightClear(Hidden));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopGuestSpellsSurviveLoadTest, "CursedLands.Coop.Session.GuestSpellsSurviveLoad",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICoopGuestSpellsSurviveLoadTest::RunTest(const FString& Parameters)
{
    // CL-988: the host's hero and a guest's each have a cast due on themselves and a missile on its way to them. A
    // load gives both back, the guest's with its body; before, the guest's were saved as nobody's and dropped.
    FRaisedSpellWorld Before, After;
    if (!TestTrue(TEXT("the saved and the loaded world"), Before.Init(false) && After.Init(false))) return false;
    auto* Session = UEICoopSessionSubsystem::Get(Before.World);
    auto* Was = Before.World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Now = After.World->GetAuthGameMode<AEIPlayGameMode>();
    if (!TestTrue(TEXT("no live session"), Session && !Session->Authority && Was && Now)) return false;
    Session->Authority = MakeShared<FEICoopSessionAuthority>();
    ON_SCOPE_EXIT { Session->Authority.Reset(); };
    auto& A = *Session->Authority;
    A.Guests.Add(1).Name = TEXT("Zoe");
    auto Peer = MakeUnique<FEICoopSessionAuthority::FPeer>();
    Peer->Owner = ei::cooprost::Owner{1};
    Peer->Admitted = true;
    A.Peers.Add(MoveTemp(Peer));
    const auto Enter = [&](AEIPlayGameMode* Mode) { A.Gameplay = MakeShared<FEICoopSessionGameplayState>(); A.Gameplay->Mode = Mode; };
    const auto Deploy = [&](AEIUnit* Hero) { A.Gameplay->Entities.Add(2, Hero); A.Gameplay->EntityForUnit.Add(Hero, 2); A.Gameplay->OwnerEntity.Add(1, 2); };
    const auto Hero = [](FRaisedSpellWorld& W, const TCHAR* Name, double X)
    {
        AEIUnit* U = W.Unit(Name, At(X, 20, 200));
        if (U) { U->bPlayerUnit = true; U->MobName = Name; }
        return U;
    };
    const auto Begin = [&](AEIUnit* U)
    {
        Before.Spells->CastAfter(U, TEXT("healing"), U, U->GetActorLocation(), 5.0f, true);
        auto& M = Before.Spells->Missiles.AddDefaulted_GetRef();
        M.Target = U;
        M.Spell = TEXT("arrow");
        M.Pos = U->GetActorLocation() - FVector(1000.0, 0.0, 0.0);
    };
    const auto Load = [](FRaisedSpellWorld& W, AEIPlayGameMode* Mode, const UEISaveGame& Save)  // RestoreSnapshot's call
    {
        W.Spells->RestoreRunning(Mode->SpellRowsForParty(Save.RunningSpells), [Mode](int32 Ref) { return Mode->UnitOfRef(Ref); },
            [](const FGuid&) -> AEIUnit* { return nullptr; });
    };
    const auto Holds = [&](const AEIUnit* U)
    {
        return After.Spells->Pending.ContainsByPredicate([U](const auto& P) { return P.Caster.Get() == U && P.Target.Get() == U; })
            && After.Spells->Missiles.ContainsByPredicate([U](const auto& M) { return M.Target.Get() == U; });
    };

    Enter(Was);
    AEIUnit* Host = Hero(Before, TEXT("Zak"), 20), *Guest = Hero(Before, TEXT("Zoe"), 24);
    if (!TestTrue(TEXT("both heroes"), Host && Guest)) return false;
    TGuardValue<TArray<TObjectPtr<AEIUnit>>> WasParty(Was->Party, {Host});
    Deploy(Guest);
    Begin(Host);
    Begin(Guest);
    auto* Save = NewObject<UEISaveGame>();
    Was->SaveSpells(Save);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("written"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("read"), Loaded && Loaded->RunningSpells.Num() == 4)) return false;
    for (const TCHAR* Key : {TEXT("hero:zak"), TEXT("guest:zoe")})
        TestTrue(FString::Printf(TEXT("%s is named by its cast and by the missile at it (before: the guest was nobody)"), Key),
            Loaded->RunningSpells.ContainsByPredicate([Key](const FEISavedSpell& S) { return S.Kind == 3 && S.CasterParty == Key && S.TargetParty == Key; })
            && Loaded->RunningSpells.ContainsByPredicate([Key](const FEISavedSpell& S) { return S.Kind == 2 && S.TargetParty == Key; }));
    TestFalse(TEXT("the guest's seat number is not saved"),
        Loaded->RunningSpells.ContainsByPredicate([](const FEISavedSpell& S) { return S.Caster <= AEIPlayGameMode::GuestSpellRef || S.Target <= AEIPlayGameMode::GuestSpellRef; }));

    Enter(Now);
    AEIUnit* HostNow = Hero(After, TEXT("Zak"), 20);
    if (!TestNotNull(TEXT("the host's loaded hero"), HostNow)) return false;
    TGuardValue<TArray<TObjectPtr<AEIUnit>>> NowParty(Now->Party, {HostNow});
    Load(After, Now, *Loaded);
    TestTrue(TEXT("the host's spells run on"), Holds(HostNow) && After.Spells->Pending.Num() == 1 && After.Spells->Missiles.Num() == 1);
    TestEqual(TEXT("the guest's wait for its hero"), Now->WaitingSpells.Num(), 2);
    auto* Again = NewObject<UEISaveGame>();
    Now->SaveSpells(Again);
    TestEqual(TEXT("a save before it is back keeps them"), Again->RunningSpells.Num(), 4);

    AEIUnit* GuestNow = Hero(After, TEXT("Zoe"), 24);
    if (!TestNotNull(TEXT("the guest's loaded hero"), GuestNow)) return false;
    Deploy(GuestNow);
    Now->ResumeWaitingSpells();
    TestTrue(TEXT("the guest's hero has its spells as the host's has (before: none)"), Holds(GuestNow) && Now->WaitingSpells.IsEmpty());
    TestTrue(TEXT("the host's are untouched"), Holds(HostNow));
    Now->ResumeWaitingSpells();
    Again = NewObject<UEISaveGame>();
    Now->SaveSpells(Again);
    TestTrue(TEXT("each once, also in the next save"), After.Spells->Pending.Num() == 2 && After.Spells->Missiles.Num() == 2 && Again->RunningSpells.Num() == 4);

    // The player is not here: its wall burns on ownerless, its cast waits.
    Enter(Now);
    A.Peers.Reset();
    FEISavedSpell Wall, Due;
    Wall.Kind = 0;
    Due.Kind = 3;
    Wall.CasterParty = Due.CasterParty = TEXT("guest:zoe");
    const TArray<FEISavedSpell> Run = Now->SpellRowsForParty({Wall, Due});
    TestTrue(TEXT("the wall runs without its caster"), Run.Num() == 1 && Run[0].Kind == 0 && Run[0].Caster == -1);
    TestTrue(TEXT("the cast waits"), Now->WaitingSpells.Num() == 1 && Now->WaitingSpells[0].Kind == 3);
    FEISavedSpell Old;  // a save from before the keys
    Old.Kind = 3;
    TestEqual(TEXT("an older save's nameless row never waits"), Now->SpellRowsForParty({Old}).Num(), 1);
    TestEqual(TEXT("nor joins the held ones"), Now->WaitingSpells.Num(), 1);

    // A game started from the save: the player is here, and nobody has taken up the saved hero yet (before: the wall
    // went on ownerless the moment the zone loaded, and its caster never got it back).
    const auto Join = [&](int64 Owner)
    {
        auto P = MakeUnique<FEICoopSessionAuthority::FPeer>();
        P->Owner = ei::cooprost::Owner{Owner};
        P->Admitted = true;
        P->StoryEpoch = A.Epoch;
        A.Peers.Add(MoveTemp(P));
    };
    const auto Restore = [&]()
    {
        Enter(Now);
        Now->WaitingSpells.Reset();
        return Now->SpellRowsForParty({Wall, Due}).Num();
    };
    A.Guests.Reset();
    A.SavedGuests.Add(TEXT("zoe")).Key = TEXT("zoe");
    Join(1);
    TestEqual(TEXT("an untaken hero's spells wait while its player may still choose it"), Restore(), 0);
    A.World = After.World;
    Wall.Spell = TEXT("firewall");
    Wall.Left = 100;
    Wall.Point = At(30, 30, 200);
    Restore();
    A.SavedGuests.Reset();
    A.HeroHolders.Add(TEXT("zoe"), 1);
    A.Guests.Add(1).Name = TEXT("Zoe");
    Deploy(GuestNow);
    const int32 Walls = After.Spells->Lastings.Num();
    Now->ResumeWaitingSpells();
    TestTrue(TEXT("and come back with their caster"), Now->WaitingSpells.IsEmpty() && After.Spells->Lastings.Num() == Walls + 1
        && After.Spells->Lastings.Last().Caster.Get() == GuestNow);
    TestTrue(TEXT("a guest already playing is shown the wall, once its baseline is up"),
        A.Peers[0]->ResumedSpells.Num() == 1 && A.Peers[0]->ResumedSpells[0].Names.Contains(TEXT("firewall"))
        && A.Peers[0]->ResumedSpells[0].Entities.Contains(2));

    // The player leaves before its hero stands here.
    Restore();
    TestEqual(TEXT("both wait for a player on its way"), Now->WaitingSpells.Num(), 2);
    A.Peers.Reset();
    Session->ResumeWaitingSpells();
    TestTrue(TEXT("the wall goes on without it, the cast waits"), Now->WaitingSpells.Num() == 1 && Now->WaitingSpells[0].Kind == 3);

    // In a story role, or with its party in another zone, the player does not bring this hero here.
    Join(1);
    A.Guests[1].RoleParty = TEXT("role");
    TestEqual(TEXT("a role's own hero is parked"), Restore(), 1);
    A.Guests[1].RoleParty.Reset();
    Enter(Now);
    Now->WaitingSpells.Reset();
    A.Gameplay->HeldZone = TEXT("zone2");
    TestEqual(TEXT("its party is elsewhere"), Now->SpellRowsForParty({Wall, Due}).Num(), 1);

    // Another hero of that name is played instead: what only the saved one's body could cast is not the new one's.
    A.HeroHolders.Reset();
    A.SavedGuests.Add(TEXT("zoe")).Key = TEXT("zoe");
    Restore();
    Deploy(GuestNow);
    const int32 Casts = After.Spells->Pending.Num();
    Now->ResumeWaitingSpells();
    TestTrue(TEXT("the replaced hero's cast is gone"), Now->WaitingSpells.IsEmpty() && After.Spells->Pending.Num() == Casts);
    TestTrue(TEXT("its wall burns without a caster"), !After.Spells->Lastings.Last().Caster.IsValid());

    // CL-993: the new hero's own wall, in a zone it left and comes back to.
    Session->TakeSpellName(1);
    Enter(Now);
    Now->WaitingSpells.Reset();
    TestEqual(TEXT("the new hero's spells wait for it (before: they were nobody's)"), Now->SpellRowsForParty({Wall}).Num(), 0);
    Deploy(GuestNow);
    Now->ResumeWaitingSpells();
    TestTrue(TEXT("and are its own again"), After.Spells->Lastings.Last().Caster.Get() == GuestNow);
    A.HeroHolders.Add(TEXT("zoe"), 2);
    TestEqual(TEXT("also while another player holds the saved hero of its name"), Session->SpellKeyOwner(TEXT("guest:zoe")), int64(1));
    A.HeroHolders.Reset();

    // CL-992: a script's cast by the guest's hero on the host's. The host's hero stands here first.
    A.SavedGuests.Reset();
    FEISavedSpell Cast, Effect;
    Cast.Kind = 8;
    Effect.Kind = 10;
    Cast.LuaCast = Effect.LuaCast = 7;
    Cast.CasterParty = Effect.CasterParty = TEXT("guest:zoe");
    Effect.Target = -2;
    Effect.TargetParty = TEXT("hero:zak");
    Enter(Now);
    Now->WaitingSpells.Reset();
    TestEqual(TEXT("the cast waits for its caster (before: it ran on as nobody's)"), Now->SpellRowsForParty({Cast, Effect}).Num(), 0);
    TestEqual(TEXT("with its effect"), Now->WaitingSpells.Num(), 2);
    Deploy(GuestNow);
    const TArray<FEISavedSpell> Both = Now->SpellRowsForParty(TArray<FEISavedSpell>(MoveTemp(Now->WaitingSpells)));
    TestTrue(TEXT("and runs with it"), Both.Num() == 2 && Now->UnitOfRef(Both[0].Caster) == GuestNow && Now->UnitOfRef(Both[1].Target) == HostNow);
    Enter(Now);
    Now->WaitingSpells.Reset();
    auto Left = MoveTemp(A.Peers);
    A.Peers.Reset();
    TestEqual(TEXT("without that player it runs on at once"), Now->SpellRowsForParty({Cast, Effect}).Num(), 2);
    A.Peers = MoveTemp(Left);
    return !HasAnyErrors();
}
#endif
