#if WITH_DEV_AUTOMATION_TESTS
#include "EICampaignSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignEntryPlacementTest, "CursedLands.Campaign.Navigation.EntryPlacement",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignEntryPlacementTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    if (GEngine)
        for (const auto& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance with an open campaign"), Game)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated native campaign world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign authority installed"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* Grid = UEIGridNav::Get(World);
    auto* Script = UEIScriptSubsystem::Get(World);
    auto* State = World->GetGameState<AEIPlayGameState>();
    if (!TestTrue(TEXT("native game mode, grid, VM and game state"), Mode && Grid && Script && State)) return false;
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("authored deployment terrain"), Mode->Map.Get())) return false;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 At, uint32 Value)
    {
        for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (I * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    ei::Mob Mob;
    Mob.scriptText = "WorldScript(Sleep(200))";
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestNotNull(TEXT("decoded flat deployment terrain"), Terrain.get())) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Mode->Map->InitializeQueryFixture(std::move(Terrain), Mob, {});

    ei::nav::CellSource Ground;
    Ground.quadsX = Ground.quadsY = 32;
    Ground.vertexWidth = 33;
    Ground.maxAltitude = 51.1;
    Ground.heights.assign(33 * 33, 0.0f);
    Ground.costOf.fill(2);
    Ground.ground.assign(32 * 32, 0);
    auto Shape = std::make_shared<ei::FigModel>();
    auto& Part = Shape->parts.emplace_back();
    Part.name = "body";
    Part.hasFig = true;
    Part.fig.n = 1;
    Part.fig.data.resize(80);
    const float Bounds[] = {0, 0, 0, -1, -4, 0, 1, 4, 9, 0};
    FMemory::Memcpy(Part.fig.data.data() + 40, Bounds, sizeof(Bounds));
    ei::MobObject Wall;
    Wall.kind = "OBJECT";
    Wall.templ = "arrival_test_wall";
    Wall.nid = 73;
    Wall.position = {12, 12, 0};
    Grid->Grid = MakeUnique<ei::nav::Grid>();
    if (!TestTrue(TEXT("native Grid has an authored obstruction"), Grid->Grid->build(Ground, {{Wall, Shape}}, 1))) return false;

    const FVector HeroRaw(1225, -1225, 90);
    const FVector MercRaw(1225, -1425, 90);
    const auto Spawn = [&](const FVector& Position, int32 MercNumber, float Yaw) -> AEIUnit*
    {
        const FTransform At(FRotator(0, Yaw, 0), Position);
        auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), At, Mode->Map, nullptr,
            ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
        auto* AI = World->SpawnActor<AEIUnitAI>();
        if (!Unit || !AI) return nullptr;
        Unit->AutoPossessAI = EAutoPossessAI::Disabled;
        Unit->FinishSpawning(At);
        Unit->SetActorTickEnabled(false);
        Unit->HP = Unit->Stats.MaxHP;
        Unit->bPlayerUnit = true;
        Unit->bAggressive = false;
        Unit->MercNumber = MercNumber;
        Unit->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        AI->SetActorTickEnabled(false);
        AI->Possess(Unit);
        Mode->Party.Add(Unit);
        Mode->Units.Add(Unit);
        Grid->AddUnit(Unit);
        return Unit;
    };
    auto* Hero = Spawn(HeroRaw, -1, 25.0f);
    auto* Merc = Spawn(MercRaw, 1, -40.0f);
    if (!TestTrue(TEXT("hero and mercenary registered with the production VM"),
        Hero && Merc && Script->Start(Mode->Map, {Hero, Merc}, {Hero, Merc}))) return false;
    Grid->FinishBuild();
    State->Money = 140;
    State->Bag.Add(TEXT("stone dagger.flint"), 2);
    const auto Walkable = [&](const AEIUnit* Unit)
    {
        FVector Spot;
        return Grid->NearestWalkable(Unit, Unit->FeetLocation(), 0.0f, Spot);
    };
    if (!TestTrue(TEXT("both raw party slots really are obstructed"), !Walkable(Hero) && !Walkable(Merc))) return false;

    Mode->FinishPartyEntry();
    TestTrue(TEXT("fresh party can leave both blocked slots with no play log"), Walkable(Hero) && Walkable(Merc));
    const auto Place = [&](AEIUnit& Unit, const FVector& Location)
    {
        Unit.SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
        Grid->SyncPlacedUnit(&Unit);
    };
    Place(*Hero, HeroRaw);
    Place(*Merc, MercRaw);
    Mode->bArrival = true;
    Mode->LoadedSave = NewObject<UEISaveGame>();
    Mode->FinishPartyEntry();
    TestTrue(TEXT("a normal zone arrival corrects both blocked slots"), Walkable(Hero) && Walkable(Merc));
    TestEqual(TEXT("corrected heading for hero"), Hero->GetActorRotation().Yaw, 25.0);
    TestEqual(TEXT("corrected heading for mercenary"), Merc->GetActorRotation().Yaw, -40.0);
    for (const AEIUnit* Unit : {Hero, Merc})
    {
        FVector2D Logic;
        TestTrue(TEXT("grid stamp and logical position already match before the first frame"),
            Grid->LogicSpot(Unit, Logic) && Logic.Equals(FVector2D(Unit->GetActorLocation().X / 100.0, -Unit->GetActorLocation().Y / 100.0), 0.001) &&
            Unit->LogicLocation() == Unit->GetActorLocation());
    }
    TestTrue(TEXT("placement precedes the entry-autosave frame and first VM tick"),
        Mode->PlayFrames == 0 && ei::play::autosaveDue(1, false, true) && !Script->HasStarted());
    const auto Archive = [&](UEISaveGame* Save) -> UEISaveGame*
    {
        TArray<uint8> Bytes;
        if (!Save || !UGameplayStatics::SaveGameToMemory(Save, Bytes)) return nullptr;
        return Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    };
    auto* Entry = Archive(Mode->MakeSaveGame(false));
    if (!TestTrue(TEXT("the real entry snapshot round-trips before VM start"),
        Entry && EIRulesProfiles::Compatible(*Entry) && Entry->Party.Num() == 2)) return false;
    TestTrue(TEXT("entry autosave captures both corrected positions"),
        Entry->Party[0].Location == Hero->GetActorLocation() && Entry->Party[0].Location != HeroRaw &&
        Entry->Party[1].Location == Merc->GetActorLocation() && Entry->Party[1].Location != MercRaw);
    TestEqual(TEXT("purse survives deployment"), Entry->Money, 140);
    TestEqual(TEXT("bag survives deployment"), Entry->Bag.FindRef(TEXT("stone dagger.flint")), 2);

    Mode->bArrival = false;
    Mode->LoadedSave = Entry;
    Place(*Hero, HeroRaw);
    Place(*Merc, MercRaw);
    Mode->RestoreSnapshot(*Entry, {});
    Mode->FinishPartyEntry();
    TestEqual(TEXT("entry autosave reload places hero exactly"), Hero->GetActorLocation(), Entry->Party[0].Location);
    TestEqual(TEXT("entry autosave reload places mercenary exactly"), Merc->GetActorLocation(), Entry->Party[1].Location);
    const FVector From = Hero->GetActorLocation();
    auto* AI = CastChecked<AEIUnitAI>(Hero->GetController());
    AI->OrderMove(From + FVector(From.X < HeroRaw.X ? -300 : 300, 0, 0), false);
    TestTrue(TEXT("first move can start from the restored entry position"), AI->OrdinaryMoveRequest().IsValid());
    AI->ScriptStop();

    // The old pre-VM autosaves also carry exact coordinates, even without script state.
    Entry->bScriptState = false;
    Entry->Party[0].Location = HeroRaw;
    Entry->Party[0].Yaw = 73.0f;
    Mode->LoadedSave = Archive(Entry);
    if (!TestNotNull(TEXT("legacy exact-position save"), Mode->LoadedSave.Get())) return false;
    Mode->RestoreSnapshot(*Mode->LoadedSave, {});
    Mode->FinishPartyEntry();
    TestEqual(TEXT("explicit save can intentionally resume at an obstructed position"), Hero->GetActorLocation(), HeroRaw);
    TestEqual(TEXT("explicit save can intentionally resume at a different heading"), Hero->GetActorRotation().Yaw, 73.0);

    if (auto* Campaign = UEICampaignSubsystem::Get(Mode))
    {
        TGuardValue<bool> Resume(Campaign->bArrivalResume, true);
        TGuardValue<FEIIslandReturn> Pose(Campaign->ArrivalResume, FEIIslandReturn());
        Campaign->ArrivalResume.Poses.Add({Hero->DisplayName, FVector2D(12.25, 12.25), 73.0f});
        Mode->bArrival = true;
        Mode->FinishPartyEntry();
        TestEqual(TEXT("an island return keeps its stored position"), Hero->GetActorLocation(), HeroRaw);
    }
    return !HasAnyErrors();
}
#endif
