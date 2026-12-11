#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

// AUD-faf0809: a body looted away from its spawn keeps its last place in the script's tomb after a reload (scripts
// read GetObjectPos / area checks of a looted unit from it); before the fix a load put the tomb back at the spawn.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignLootedTombSaveTest, "CursedLands.Campaign.Script.LootedTombKeepsPosition",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignLootedTombSaveTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated campaign save world"), World)) return false;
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
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Script = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("actual mode, map and script systems"), Mode && Map && Script)) return false;
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    ei::Mob Mob;
    Mob.scriptText = "WorldScript()";
    Map->InitializeQueryFixture(std::move(Terrain), Mob, {});
    if (!TestTrue(TEXT("the level script runs"), Script->Start(Map, {}, {}))) return false;

    const FEIUnitStats Stock = Data->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock unit appearance"), Stock.bFound && !Stock.Figure.IsEmpty())) return false;
    FEIUnitSpawn Spec;
    Spec.Name = TEXT("looted NPC");
    Spec.Prototype = TEXT("Human Hero");
    Spec.Template = Stock.Figure;
    Spec.Complexion = Stock.Complexion;
    Spec.Location = FVector(2600, -2500, 0);
    Spec.Side = 1;
    Spec.Nid = 7031;
    Map->UnitSpawns = {Spec};

    AEIUnit* Body = Mode->SpawnUnit(Spec, false);
    if (!TestNotNull(TEXT("actual scripted NPC"), Body)) return false;
    Body->SpawnIndex = 0;
    Mode->Units.AddUnique(Body);
    Script->AddUnit(Body);
    const auto Eval = [&](const TCHAR* Expression)
    {
        double Number = -100.0;
        FString Error;
        const bool bOk = Script->RecordedEval(Expression, true, Number, Error);
        TestTrue(FString(TEXT("evaluates ")) + Expression + TEXT(": ") + Error, bOk);
        return Number;
    };
    TestEqual(TEXT("a lookup finds the NPC"), Eval(TEXT("GetObjectID(GetObject(7031))")), 7031.0);
    // It walked off and died somewhere else, then the party looted the body (the looting sequence in EIPlayGameState).
    const FVector Died(4100, -3700, 0);
    Body->SetActorLocation(Died, false, nullptr, ETeleportType::TeleportPhysics);
    Body->bLooted = true;
    Script->OnUnitRemoved(Body);
    Mode->RemoveUnit(Body);
    const FVector2D DiedEI(Died.X / 100.0, -Died.Y / 100.0);
    FVector2D Before;
    if (!TestTrue(TEXT("looting records the tomb where the body lay"),
        Script->TombAt(Spec.Nid, Before) && Before.Equals(DiedEI, 0.01)))
        return false;
    // AUD-60900d7: a looted body is off the server: a fresh lookup finds nothing, though its tomb keeps its place.
    TestEqual(TEXT("GetObject finds no looted body (before: its tomb)"), Eval(TEXT("GetObjectID(GetObject(7031))")), 0.0);
    TestEqual(TEXT("GetObjectByID finds none"), Eval(TEXT("GetObjectID(GetObjectByID(\"7031\"))")), 0.0);
    TestEqual(TEXT("so it does not read as dead"), Eval(TEXT("IsDead(GetObject(7031))")), 0.0);

    auto* Save = Mode->MakeSaveGame(false);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("full save is serialized"), Save && Save->Units.Num() == 1 && !Save->Units[0].bPresent
        && Save->Units[0].bLooted && UGameplayStatics::SaveGameToMemory(Save, Bytes)))
        return false;
    auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("tagged archive restores"), Loaded && Loaded->Units.Num() == 1)) return false;

    // A load spawns the zone's authored units afresh, then the snapshot removes the looted one.
    const auto Reload = [&](const UEISaveGame& From, FVector2D& Out)
    {
        // Mark the tomb the first looting left, so only the load's own record can pass.
        Script->MoveTomb(Spec.Nid, FVector2D(-7.0, -7.0));
        AEIUnit* Fresh = Mode->SpawnUnit(Spec, false);
        if (!Fresh) return false;
        Fresh->SpawnIndex = 0;
        Mode->Units.AddUnique(Fresh);
        Script->AddUnit(Fresh);
        Mode->RestoreSnapshot(From, {});
        const bool bRemoved = !Mode->Units.Contains(Fresh);
        if (!bRemoved) Mode->RemoveUnit(Fresh);
        return bRemoved && Script->TombAt(Spec.Nid, Out) && !Out.Equals(FVector2D(-7.0, -7.0))
            && !Mode->bScriptIdentityRestoreFailed;
    };
    FVector2D After;
    if (!TestTrue(TEXT("reload keeps the looted tomb"), Reload(*Loaded, After))) return false;
    TestTrue(FString::Printf(TEXT("reloaded tomb stays where the body lay (%.2f, %.2f), not at the spawn (got %.2f, %.2f)"),
        DiedEI.X, DiedEI.Y, After.X, After.Y), After.Equals(DiedEI, 0.01));

    // A save from before the fix has no place on the absent row: the tomb falls back to the spawn as before.
    auto* Legacy = DuplicateObject<UEISaveGame>(Loaded, GetTransientPackage());
    Legacy->Units[0].Location = FVector::ZeroVector;
    FVector2D Old;
    if (!TestTrue(TEXT("older save keeps its looted tomb"), Reload(*Legacy, Old))) return false;
    TestTrue(TEXT("older save's tomb is at the spawn"),
        Old.Equals(FVector2D(Spec.Location.X / 100.0, -Spec.Location.Y / 100.0), 0.5));
    return !HasAnyErrors();
}

// LDP-ff5c665: a load spawns the records the save marks absent without gear or figure (SpawnMapUnits), and the restore
// removes them with the same script tomb as a built unit. A record the restore keeps after all is built late.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignUnbuiltAbsentTest, "CursedLands.Campaign.Saves.AbsentRecordsSpawnUnbuilt",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignUnbuiltAbsentTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated campaign save world"), World)) return false;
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
    auto* Map = World->SpawnActor<AEIMapActor>();
    auto* Script = UEIScriptSubsystem::Get(World);
    if (!TestTrue(TEXT("actual mode, map and script systems"), Mode && Map && Script)) return false;
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("gz1g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");
    ei::Bytes Header(38, 0);
    const auto Put = [&](int32 Offset, uint32 Value)
    {
        for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
    };
    Put(0, ei::Terrain::MP_MAGIC);
    Put(8, 2);
    Put(12, 2);
    Put(16, 2);
    Put(20, 256);
    Put(28, 64);
    auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
    if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
    std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
    std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});

    const FEIUnitStats Stock = Data->UnitStats(TEXT("Human Hero"), true);
    if (!TestTrue(TEXT("stock unit appearance"), Stock.bFound && !Stock.Figure.IsEmpty())) return false;
    const auto Record = [&](const TCHAR* Name, int64 Nid, const FVector& At)
    {
        FEIUnitSpawn Spec;
        Spec.Name = Name;
        Spec.Prototype = TEXT("Human Hero");
        Spec.Template = Stock.Figure;
        Spec.Complexion = Stock.Complexion;
        Spec.Location = At;
        Spec.Side = 1;
        Spec.Nid = Nid;
        return Spec;
    };
    Map->UnitSpawns = {Record(TEXT("looted NPC"), 7041, FVector(2600, -2500, 0)),
        Record(TEXT("living NPC"), 7042, FVector(3000, -2500, 0)), Record(TEXT("kept NPC"), 7043, FVector(3400, -2500, 0))};

    // A real save of the zone (MakeSaveGame), then its rows: the first record looted where it lay, the second alive,
    // the third absent but removed by a script.
    Mode->SpawnMapUnits(nullptr);
    if (!TestEqual(TEXT("a fresh zone builds every record"), Mode->RestoredUnbuilt, 0)) return false;
    for (AEIUnit* U : TArray<TObjectPtr<AEIUnit>>(Mode->Units)) if (U) Script->AddUnit(U);
    auto* Save = Mode->MakeSaveGame(false);
    if (!TestTrue(TEXT("a save of three records"), Save && Save->Units.Num() == 3)) return false;
    for (AEIUnit* U : TArray<TObjectPtr<AEIUnit>>(Mode->Units))
        if (U)
        {
            Script->ForgetRemovedUnit(U);
            Mode->RemoveUnit(U);
        }
    Save->Units[0].bPresent = false;
    Save->Units[0].bLooted = true;
    Save->Units[0].Location = FVector(4100, -3700, 0);
    Save->Units[2].bPresent = false;
    Save->Units[2].bLooted = false;

    Mode->SpawnMapUnits(Save);
    TArray<AEIUnit*> Spawned;
    for (AEIUnit* U : Mode->Units) if (U) Spawned.Add(U);
    if (!TestEqual(TEXT("every record has its actor (ids and spawn order kept)"), Spawned.Num(), 3)) return false;
    for (AEIUnit* U : Spawned) Script->AddUnit(U);
    TestEqual(TEXT("two absent records spawned unbuilt"), Mode->RestoredUnbuilt, 2);
    TestTrue(TEXT("the looted record has no figure"), Spawned[0]->Figure->Template().IsEmpty());
    TestFalse(TEXT("the unbuilt record does not tick"), Spawned[0]->IsActorTickEnabled());
    TestFalse(TEXT("the living record is built"), Spawned[1]->Figure->Template().IsEmpty());
    TestEqual(TEXT("the ids follow the records"), Spawned[0]->ScriptId, int64(7041));

    Mode->RestoreSnapshot(*Save, {});
    Mode->BuildUnbuiltSurvivors();
    TestFalse(TEXT("the looted record is removed"), Mode->Units.Contains(Spawned[0]));
    TestFalse(TEXT("the script-removed record is removed"), Mode->Units.Contains(Spawned[2]));
    TestTrue(TEXT("the living record stays"), Mode->Units.Contains(Spawned[1]));
    TestEqual(TEXT("both absent records counted as removed"), Mode->RestoredRemoved, 2);
    TestEqual(TEXT("no unbuilt record survived"), Mode->UnbuiltSurvivors, 0);
    FVector2D Tomb;
    TestTrue(TEXT("the looted record leaves its tomb where the body lay"),
        Script->TombAt(7041, Tomb) && Tomb.Equals(FVector2D(41.0, 37.0), 0.01));
    FVector2D None;
    TestFalse(TEXT("the script-removed record leaves no tomb"), Script->TombAt(7043, None));
    TestFalse(TEXT("no identity failure"), Mode->bScriptIdentityRestoreFailed);

    // A record the restore keeps after all (here: no save row reaches it) is built late and ticks.
    Mode->UnbuiltUnits.Reset();
    Mode->RestoredUnbuilt = 0;
    auto* Kept = Mode->SpawnUnit(Map->UnitSpawns[2], false, true);
    if (!TestNotNull(TEXT("an unbuilt record"), Kept)) return false;
    Kept->SpawnIndex = 2;
    Mode->UnbuiltUnits.Add(Kept);
    Mode->BuildUnbuiltSurvivors();
    TestEqual(TEXT("the survivor counted"), Mode->UnbuiltSurvivors, 1);
    TestFalse(TEXT("the survivor gets its figure"), Kept->Figure->Template().IsEmpty());
    TestTrue(TEXT("the survivor ticks"), Kept->IsActorTickEnabled());
    Mode->RemoveUnit(Kept);
    return !HasAnyErrors();
}
#endif
