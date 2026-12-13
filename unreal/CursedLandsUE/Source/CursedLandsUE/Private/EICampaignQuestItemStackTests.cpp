#if WITH_DEV_AUTOMATION_TESTS
#include "EIBriefings.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICampaignQuestItemStackTest, "CursedLands.Campaign.Script.QuestItemStack",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEICampaignQuestItemStackTest::RunTest(const FString& Parameters)
{
    UGameInstance* Game = nullptr;
    const ei::Database* Db = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
                Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
            {
                Game = Context.World()->GetGameInstance();
                Db = Data->Game().db.get();
                break;
            }
    if (!TestTrue(TEXT("open native base campaign database"), Game && Db)) return false;
    const auto Reward = ei::talk::reward(Db->find("briefings", "s12"));
    if (!TestTrue(TEXT("authored s12 briefing trades one Sack of Gold for 400 money"),
        Reward.found && Reward.money == 400 && Reward.takeItems.size() == 1 &&
        ei::play::parseStack(Reward.takeItems[0]).id == "sackofgold" &&
        ei::play::itemKind(*Db, "sackofgold") == "quest")) return false;

    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated quest inventory world"), World)) return false;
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
    auto* State = World->GetGameState<AEIPlayGameState>();
    auto* Script = UEIScriptSubsystem::Get(World);
    auto* Briefing = UEIBriefingSubsystem::Get(World);
    if (!TestTrue(TEXT("real script, briefing and bag paths"), Mode && State && Script && Briefing)) return false;
    // CL-513: one quest-item test for every seat and path (UEIGameDataSubsystem::IsQuestItem); the game mode's asks it.
    TestTrue(TEXT("the shared test knows the quest item"), UEIGameDataSubsystem::IsQuestItem(World, TEXT("sackofgold")));
    TestFalse(TEXT("an unknown id is no quest item"), UEIGameDataSubsystem::IsQuestItem(World, TEXT("no_such_item_cl513")));
    TestTrue(TEXT("the game mode's test is the shared one"), Mode->IsQuestItem(TEXT("sackofgold")) && !Mode->IsQuestItem(TEXT("no_such_item_cl513")));
    TestFalse(TEXT("no database, no quest item"), UEIGameDataSubsystem::IsQuestItem(static_cast<const ei::Database*>(nullptr), std::string("sackofgold")));
    Mode->Map = World->SpawnActor<AEIMapActor>();
    if (!TestNotNull(TEXT("synthetic script map"), Mode->Map.Get())) return false;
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
    Mob.scriptText = "WorldScript()";
    Mode->Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
    if (!TestTrue(TEXT("native script VM starts"), Script->Start(Mode->Map, {}, {}))) return false;

    const auto Run = [&](const TCHAR* Commands)
    {
        if (!TestTrue(TEXT("native quest commands accepted"), Script->RunSnippet(Commands))) return false;
        Script->Tick(ei::play::LogicTick);
        return true;
    };
    const TCHAR* Sack = TEXT("sackofgold");
    const TCHAR* Other = TEXT("stone dagger.flint");
    State->Bag.Add(Other, 3);
    State->Money = 20;
    if (!Run(TEXT("GiveQuestItem(0,\"SackofGold\") GiveQuestItem(0,\"SackofGold\")"))) return false;
    if (!TestEqual(TEXT("the two real script grants create two copies"), State->Bag.FindRef(Sack), 2)) return false;
    if (!Run(TEXT("EraseQuestItem(0,17) GSSetVar(0,\"after_erase\",HaveItem(0,\"SackofGold\"))"))) return false;
    TestEqual(TEXT("one script erase consumes exactly one copy"), State->Bag.FindRef(Sack), 1);
    TestEqual(TEXT("original HaveItem predicate still finds the second copy"), Script->Var("after_erase"), 1.0f);
    TestEqual(TEXT("only one successful erase was counted"), Script->QuestItemsErased, 1);

    auto* Save = Mode->MakeSaveGame(false);
    TArray<uint8> Bytes;
    if (!TestTrue(TEXT("real campaign inventory serializes"), Save && UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
    auto* Loaded = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
    if (!TestTrue(TEXT("real archive decodes under the active rules"), Loaded && EIRulesProfiles::Compatible(*Loaded))) return false;
    TestEqual(TEXT("archive contains the remaining duplicate"), Loaded->Bag.FindRef(Sack), 1);
    State->Bag.Reset();
    State->Money = 0;
    Mode->RestoreSnapshot(*Loaded, {});
    if (!Run(TEXT("GSSetVar(0,\"after_load\",HaveItem(0,17))"))) return false;
    TestEqual(TEXT("restored inventory still satisfies the numeric quest predicate"), Script->Var("after_load"), 1.0f);
    TestEqual(TEXT("normal restore preserves the unrelated stack"), State->Bag.FindRef(Other), 3);
    TestEqual(TEXT("normal restore preserves the purse"), State->Money, 20);

    // Set up a fresh two-copy hand-in independently, so this assertion also
    // reaches the old briefing path when the preceding script-erase case fails.
    State->Bag.Remove(Sack);
    if (!Run(TEXT("GiveQuestItem(0,\"SackofGold\") GiveQuestItem(0,\"SackofGold\")"))) return false;
    if (!TestEqual(TEXT("the briefing starts with two identical copies"), State->Bag.FindRef(Sack), 2)) return false;
    Briefing->GiveRewards(TEXT("s12"));
    TestEqual(TEXT("the authored hand-in leaves one copy"), State->Bag.FindRef(Sack), 1);
    TestEqual(TEXT("the authored reward pays the purse"), State->Money, 420);
    TestEqual(TEXT("the hand-in preserves the unrelated stack"), State->Bag.FindRef(Other), 3);
    if (!Run(TEXT("GSSetVar(0,\"after_handin\",HaveItem(0,17)) EraseQuestItem(0,\"SackofGold\") "
        "EraseQuestItem(0,\"SackofGold\") GSSetVar(0,\"after_last\",HaveItem(0,17))"))) return false;
    TestEqual(TEXT("the authored hand-in keeps the next quest condition true"), Script->Var("after_handin"), 1.0f);
    TestFalse(TEXT("erasing the final copy removes its stack key"), State->Bag.Contains(Sack));
    TestEqual(TEXT("missing erase neither underflows nor increments the counter"), Script->QuestItemsErased, 2);
    TestEqual(TEXT("the final predicate is false"), Script->Var("after_last"), 0.0f);
    {
        // AUD-aede1e6: grants to a player not in the game change nothing (before: player 0's bag and purse).
        const int32 MoneyBefore = State->Money, OtherBefore = State->Bag.FindRef(Other);
        if (!Run(TEXT("GiveQuestItem(3,\"SackofGold\") GiveItem(3,\"stone dagger.flint\") GiveMoney(3,500)"))) return false;
        TestFalse(TEXT("an absent player's quest item lands nowhere"), State->Bag.Contains(Sack));
        TestEqual(TEXT("an absent player's item lands nowhere"), State->Bag.FindRef(Other), OtherBefore);
        TestEqual(TEXT("an absent player's money lands nowhere"), State->Money, MoneyBefore);
        if (!Run(TEXT("GiveMoney(0,5)"))) return false;
        TestEqual(TEXT("player 0 still gets its grant"), State->Money, MoneyBefore + 5);
    }
    {
        // AUD-213f1a7 (Briefings._rewards): in campaign co-op a briefing's quest items are the campaign's one list, not
        // the private bag a guest's purse stands in. The guest 1 speaks: its purse stands in the game state.
        auto* Session = Game->GetSubsystem<UEICoopSessionSubsystem>();
        if (!TestTrue(TEXT("no live session"), Session && !Session->Authority)) return false;
        Session->Authority = MakeShared<FEICoopSessionAuthority>();
        ON_SCOPE_EXIT { Session->Authority.Reset(); };
        auto& A = *Session->Authority;
        A.World = World;
        A.ActivePurse = -1;
        A.Guests.FindOrAdd(1).bOwnPurse = true;
        State->Bag.Reset();
        State->Bag.Add(Sack, 2);  // the campaign's two copies
        Session->SwapPurse(1);
        TestTrue(TEXT("the guest's purse stands in, without the sack"), !State->Bag.Contains(Sack) && A.CampaignBag.FindRef(Sack) == 2);
        Briefing->GiveRewards(TEXT("s12"), 1);
        TestEqual(TEXT("the hand-in takes the campaign's copy (before: it looked in the guest's empty bag)"), A.CampaignBag.FindRef(Sack), 1);
        Session->SwapPurse(-1);
        TestEqual(TEXT("the host's bag is back with one sack"), State->Bag.FindRef(Sack), 1);

        // The grant half, from a base briefing found at run time (the board counts eight quest-item grants in the
        // base database): the item lands in the campaign's list, not in the guest's bag.
        FString GrantId, GrantItem;
        for (const ei::DbRow& Row : Db->table("briefings"))
        {
            const ei::talk::Reward R = ei::talk::reward(&Row);
            for (const std::string& Spec : R.giveItems)
                if (ei::play::itemKind(*Db, ei::play::parseStack(Spec).id) == "quest")
                {
                    GrantId = UTF8_TO_TCHAR(ei::Database::text(Row, "name").c_str());
                    GrantItem = UTF8_TO_TCHAR(ei::play::parseStack(Spec).id.c_str());
                    break;
                }
            if (!GrantId.IsEmpty()) break;
        }
        if (TestFalse(TEXT("a base briefing that grants a quest item"), GrantId.IsEmpty()))
        {
            State->Bag.Reset();
            A.CampaignBag.Reset();
            Session->SwapPurse(1);
            Briefing->GiveRewards(GrantId, 1);
            TestTrue(TEXT("the granted quest item is in the campaign's list (before: the guest's bag)"), A.CampaignBag.Contains(GrantItem));
            TestFalse(TEXT("and not in the guest's purse"), State->Bag.Contains(GrantItem));
            Session->SwapPurse(-1);
        }
    }
    return !HasAnyErrors();
}
#endif
