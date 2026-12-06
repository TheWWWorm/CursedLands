#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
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
    Map->InitializeQueryFixture(std::move(Terrain), {}, {});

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
#endif
