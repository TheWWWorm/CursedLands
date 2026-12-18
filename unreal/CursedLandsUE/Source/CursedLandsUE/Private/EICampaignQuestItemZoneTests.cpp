#if WITH_DEV_AUTOMATION_TESTS
// Q-138 / ACC-53f4846: quest items between zones as the original keeps them. Leaving a zone stores the live list in
// the party's store (game.exe StorePlayerItems 0x590160); a battle zone gives back only the quest items its zone
// list names or its levers ask for (TakeZoneQuestItems 0x5901e0); a base gives back all. HaveItem, EraseQuestItem
// and the lever keys read the live list (the game state's bag).
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIFormats_training.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIRulesProfiles.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include <algorithm>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignQuestItemZoneTest, "CursedLands.Campaign.Travel.QuestItemsBetweenZones",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignQuestItemZoneTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    UEIGameDataSubsystem* Data = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Open = UEIGameDataSubsystem::Get(Context.World());
                Open && Open->IsOpen() && Open->CampaignId() == TEXT("cursed_lands") && Open->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Data = Open;
                break;
            }
    if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
    const ei::Database& Db = *Data->Game().db;
    // The shipped rows this case leans on: map00 names gz3g, the dragon amulet names gz6g only, the war gear key
    // (script id 52, 'cavegear00') names no zone.
    const auto Row = [&Db](const char* Name, std::vector<std::string>& Zones, int& ScriptId)
    {
        const ei::DbRow* R = Db.find("quest_items", Name);
        if (!R) return false;
        const auto It = R->find("zones");
        Zones = It != R->end() ? It->second.strings : std::vector<std::string>();
        ScriptId = int(ei::Database::number(*R, "script_id", -1.0f));
        return true;
    };
    std::vector<std::string> MapZones, AmuletZones, KeyZones;
    int MapId = -1, AmuletId = -1, KeyId = -1;
    if (!TestTrue(TEXT("shipped quest rows"), Row("map00", MapZones, MapId) && Row("dragonamulet", AmuletZones, AmuletId)
        && Row("cavegear00", KeyZones, KeyId))) return false;
    const auto Names = [](const std::vector<std::string>& Zones, const char* Zone)
    {
        return std::any_of(Zones.begin(), Zones.end(), [Zone](const std::string& Z) { return FCStringAnsi::Stricmp(Z.c_str(), Zone) == 0; });
    };
    if (!TestTrue(TEXT("map00 names gz3g, the amulet only gz6g, the gear key no zone"),
        Names(MapZones, "gz3g") && Names(AmuletZones, "gz6g") && !Names(AmuletZones, "gz3g") && KeyZones.empty() && KeyId > 0))
        return false;

    // A zone with one lever: the zone7 chest record, its lock asking for the gear key by id (mask 8).
    const auto ChestSource = ei::Mob::load(Data->Game().readFile("maps/zone7chest.mob"));
    const auto Chest = std::find_if(ChestSource.objects.begin(), ChestSource.objects.end(), [](const ei::MobObject& Object)
    {
        return Object.kind == "LEVER" && Object.nid == 1000252;
    });
    if (!TestTrue(TEXT("stock chest lever record"), Chest != ChestSource.objects.end())) return false;
    auto Locked = *Chest;
    Locked.rotation = {};
    Locked.position = {28, 28, 0};
    Locked.leverScience = {8, KeyId, 0};
    ei::Mob Fixture;
    Fixture.objects = {Locked};
    Fixture.scriptText = "WorldScript()";  // a level script, so HaveItem and EraseQuestItem run in the VM

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(Game);
    ON_SCOPE_EXIT
    {
        World->EndPlay(EEndPlayReason::Quit);
        World->DestroyWorld(false);
        GEngine->DestroyWorldContext(World);
    };
    const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
    if (!TestTrue(TEXT("actual campaign mode"), World->SetGameMode(URL))) return false;
    World->InitializeActorsForPlay(URL);
    auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
    auto* State = World->GetGameState<AEIPlayGameState>();
    auto* Script = UEIScriptSubsystem::Get(World);
    auto* Daylight = UEIDaylightSubsystem::Get(World);
    auto* Map = World->SpawnActor<AEIMapActor>();
    if (!TestTrue(TEXT("campaign mode, bag, script and map"), Mode && State && Script && Daylight && Map)) return false;
    Mode->Map = Map;
    Mode->CurrentZone = TEXT("gz7g");
    Mode->CurrentMap = Mode->CurrentMob = TEXT("zone7");
    Map->SceneryFactory = [Fixture] { return Fixture; };
    Map->bCollision = false;
    Map->bWind = false;
    Map->TerrainFactory = [](const ei::ResArchive& Archive, const std::string& Name)
    {
        auto Terrain = ei::arena::courtyardHeader(Archive.read(ei::Terrain::resolvePrefix(Archive, Name) + ".mp"), false);
        if (Terrain)
        {
            Terrain->texturesCount = 0;
            Terrain->textureSize = Terrain->tileSize = 1;
            std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
            std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
        }
        return Terrain;
    };
    FString Error;
    if (!Map->LoadMap(Data->CampaignRoot(), TEXT("zone7"), TEXT("zone7"), false, false, Error))
    {
        AddError(Error);
        return false;
    }
    AEILever* Lever = Map->FindLever(1000252);
    if (!TestTrue(TEXT("the locked lever is in the zone"), Lever != nullptr)) return false;
    if (!TestTrue(TEXT("native script VM starts"), Script->Start(Map, {}, {}))) return false;
    const auto Run = [&](const TCHAR* Commands)
    {
        FString Errors;
        // A restored archive without script state leaves no level script; the test's VM starts again.
        if (!Script->IsRunning() && !TestTrue(TEXT("native script VM restarts"), Script->Start(Map, {}, {}))) return false;
        if (!TestTrue(FString::Printf(TEXT("script commands accepted (%s)"), *Errors), Script->RunSnippet(Commands, &Errors))) return false;
        Script->Tick(ei::play::LogicTick);
        return true;
    };
    const auto Enter = [&](const char* Id, const char* Type)
    {
        Daylight->Zone = ei::daylight::Zone();
        Daylight->Zone.id = Id;
        Daylight->Zone.type = Type;
    };
    const TCHAR* Ordinary = TEXT("stone dagger.flint");
    // The player's store (CL-735: HeldQuestItems; the parties' entries are their snapshots).
    const auto Stored = [Mode](const TCHAR* Item) { return Mode->HeldQuestItems.Items.FindRef(Item); };

    // In gz6g the party holds the amulet, map00 and the gear key; a trip to gz3g begins.
    Enter("gz6g", "game");
    State->Bag = {{TEXT("dragonamulet"), 1}, {TEXT("map00"), 1}, {TEXT("cavegear00"), 1}, {Ordinary, 2}};
    UEISaveGame* Trip = Mode->MakeSaveGame(false);
    if (!TestNotNull(TEXT("trip snapshot"), Trip)) return false;
    Mode->SnapshotPartyQuestItems(*Trip);
    TestTrue(TEXT("departure stores every quest item, the other items travel in the bag"),
        !Trip->Bag.Contains(TEXT("dragonamulet")) && !Trip->Bag.Contains(TEXT("map00")) && !Trip->Bag.Contains(TEXT("cavegear00"))
        && Trip->Bag.FindRef(Ordinary) == 2 && Trip->bQuestStoreMoves);
    const FEIQuestBag* TripStore = Trip->PartyQuestItems.Find(FString());
    TestTrue(TEXT("the party's store holds them"), TripStore && TripStore->Items.Num() == 3);

    // Arrival in gz3g (a battle zone with the gear-key lever).
    Enter("gz3g", "game");
    Mode->QuestParty = Trip->QuestParty;
    Mode->PartyQuestItems = Trip->PartyQuestItems;
    State->Bag.Reset();
    Mode->LoadedSave = Trip;
    Mode->bArrival = true;
    Mode->RestoreSnapshot(*Trip, {});
    TestEqual(TEXT("gz3g's own map comes back"), State->Bag.FindRef(TEXT("map00")), 1);
    TestEqual(TEXT("the key a lever here asks for comes back"), State->Bag.FindRef(TEXT("cavegear00")), 1);
    TestFalse(TEXT("gz6g's amulet stays stored"), State->Bag.Contains(TEXT("dragonamulet")));
    TestEqual(TEXT("the amulet is in the party's store"), Stored(TEXT("dragonamulet")), 1);
    TestEqual(TEXT("the ordinary item arrived"), State->Bag.FindRef(Ordinary), 2);
    if (!Run(*FString::Printf(TEXT("GSSetVar(0,\"amulet\",HaveItem(0,%d)) GSSetVar(0,\"map\",HaveItem(0,\"map00\"))"), AmuletId))) return false;
    TestEqual(TEXT("HaveItem does not see a stored item"), Script->Var("amulet"), 0.0f);
    TestEqual(TEXT("HaveItem sees a live one"), Script->Var("map"), 1.0f);
    // zone19's erase of quest items 1..99 reaches only the live list.
    if (!Run(*FString::Printf(TEXT("EraseQuestItem(0,%d) EraseQuestItem(0,\"map00\")"), AmuletId))) return false;
    TestFalse(TEXT("EraseQuestItem removed the live map"), State->Bag.Contains(TEXT("map00")));
    TestEqual(TEXT("EraseQuestItem cannot reach the stored amulet"), Stored(TEXT("dragonamulet")), 1);

    // A save and load in gz3g keep the live list and the store apart.
    UEISaveGame* Save = Mode->MakeSaveGame(false);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("the archive serializes"), Save && UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("the archive decodes"), Loaded && EIRulesProfiles::Compatible(*Loaded))) return false;
    TestTrue(TEXT("the archive marks the held store"), Loaded->bQuestStoreMoves && Loaded->bQuestHeld);
    TestTrue(TEXT("the archive's held store holds the amulet only"),
        Loaded->HeldQuestItems.Items.Num() == 1 && Loaded->HeldQuestItems.Items.FindRef(TEXT("dragonamulet")) == 1);
    TestTrue(TEXT("the archive's bag holds the live key, not the amulet"), Loaded->Bag.FindRef(TEXT("cavegear00")) == 1 && !Loaded->Bag.Contains(TEXT("dragonamulet")));
    State->Bag.Reset();
    Mode->bArrival = false;
    Mode->RestoreSnapshot(*Loaded, {});
    TestTrue(TEXT("a plain load keeps the saved live list"), State->Bag.FindRef(TEXT("cavegear00")) == 1 && !State->Bag.Contains(TEXT("dragonamulet")));

    // The lever disabled: it asks for nothing, so a RedeployParty-style collection keeps the key stored.
    Lever->Rules.enabled = false;
    Mode->StorePartyQuestItems();
    TestFalse(TEXT("a disabled lever's key is stored on redeploy"), State->Bag.Contains(TEXT("cavegear00")));
    TestEqual(TEXT("the key is in the store"), Stored(TEXT("cavegear00")), 1);
    Lever->Rules.enabled = true;

    // A trip to a base gives back everything.
    UEISaveGame* Home = Mode->MakeSaveGame(false);
    Mode->SnapshotPartyQuestItems(*Home);
    Enter("bz2g", "brief");
    Mode->QuestParty = Home->QuestParty;
    Mode->PartyQuestItems = Home->PartyQuestItems;
    State->Bag.Reset();
    Mode->LoadedSave = Home;
    Mode->bArrival = true;
    Mode->RestoreSnapshot(*Home, {});
    TestTrue(TEXT("the base gives back the amulet and the key"),
        State->Bag.FindRef(TEXT("dragonamulet")) == 1 && State->Bag.FindRef(TEXT("cavegear00")) == 1);
    TestTrue(TEXT("nothing is left held"), Mode->HeldQuestItems.Items.IsEmpty());
    const FEIQuestBag* HomeStore = Mode->PartyQuestItems.Find(FString());
    TestTrue(TEXT("the party's snapshot keeps what came back"),
        HomeStore && HomeStore->Items.FindRef(TEXT("dragonamulet")) == 1 && HomeStore->Items.FindRef(TEXT("cavegear00")) == 1);
    // CL-735 (LiA cz2j): AddLoot from the deployed party carries the items it gave back live to another party.
    Mode->CreateParty(TEXT("Jigran2"));
    Mode->MovePartyLoot(FString(), TEXT("Jigran2"), false);
    const FEIQuestBag* Next = Mode->PartyQuestItems.Find(TEXT("Jigran2"));
    TestTrue(TEXT("AddLoot carries the given-back items"),
        Next && Next->Items.FindRef(TEXT("dragonamulet")) == 1 && Next->Items.FindRef(TEXT("cavegear00")) == 1);
    TestTrue(TEXT("and leaves them live"), State->Bag.FindRef(TEXT("dragonamulet")) == 1);

    // Lua edits the deployed record separately from the player's current bag.
    auto& Loot = Mode->LuaPartyLoot;
    Loot.bValid = true;
    Loot.Name = Mode->CurrentParty;
    Loot.Bag.Add(TEXT("rune.d2"), 2);
    Loot.Money = 70;
    State->Money = 90;
    State->Bag.Add(TEXT("rune.d2"), 3);
    Mode->MovePartyLoot(FString(), TEXT("Jigran2"), true, true);
    Mode->MovePartyLoot(FString(), TEXT("Jigran2"), false, true);
    const auto* StoredParty = Mode->StoredParties.FindByPredicate([](const FEISavedParty& P) { return P.Name == TEXT("Jigran2"); });
    TestTrue(TEXT("party record excludes field grants"), StoredParty && StoredParty->Money == 140
        && StoredParty->Bag.FindRef(TEXT("rune.d2")) == 4);
    TestEqual(TEXT("the collected amulets merge"), Mode->PartyQuestItems.FindChecked(TEXT("Jigran2")).Items.FindRef(TEXT("dragonamulet")), 2);
    Mode->MovePartyLoot(TEXT("Jigran2"), FString(), true, true);
    TestTrue(TEXT("replacing the deployed record leaves all live grants intact"),
        Loot.Money == 140 && Loot.Bag.FindRef(TEXT("rune.d2")) == 4
        && State->Money == 90 && State->Bag.FindRef(TEXT("rune.d2")) == 3 && State->Bag.FindRef(TEXT("dragonamulet")) == 1);
    Mode->bArrival = false;
    return !HasAnyErrors();
}
#endif
