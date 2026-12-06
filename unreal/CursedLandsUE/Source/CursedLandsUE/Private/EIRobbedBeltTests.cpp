#if WITH_DEV_AUTOMATION_TESTS
// Port audits AUD-c071c0d and AUD-53514b3. A theft's full take moved the pocket copy rolled from the target's belt
// but left the belt itself, so a robbed NPC hired later still carried the thief's potion; the original's collector
// clears the quick slots. And a body was lootable only when it was no player unit, so a tamed creature or a unit a
// script controlled left nothing; Session.lootable spares heroes' bodies only.
#include "EIGameData.h"
#include "EIPlayGameState.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRobbedBeltTest, "CursedLands.Campaign.Loot.RobbedBeltAndControlledBodies",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRobbedBeltTest::RunTest(const FString& Parameters)
{
    UGameInstance* GI = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (auto* W = Context.World(); W && W->GetGameInstance())
            {
                GI = W->GetGameInstance();
                break;
            }
    if (!TestNotNull(TEXT("game instance"), GI)) return false;
    auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
    const auto Stats = Data->UnitStats(TEXT("Human Hero"));
    if (!TestTrue(TEXT("protagonist prototype"), Stats.bFound)) return false;
    const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
        .CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
    UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
    if (!TestNotNull(TEXT("isolated world"), World)) return false;
    GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
    World->SetGameInstance(GI);
    ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
    auto* State = World->SpawnActor<AEIPlayGameState>();
    if (!TestNotNull(TEXT("game state"), State)) return false;
    World->SetGameState(State);
    const auto Make = [&](bool bPlayer)
    {
        AEIUnit* U = World->SpawnActor<AEIUnit>();
        if (!U) return U;
        U->Prototype = TEXT("Human Hero");
        U->ApplyStats(Stats);
        U->bPlayerUnit = bPlayer;
        U->Side = bPlayer ? 0 : 3;
        return U;
    };
    const FString Potion = TEXT("tiny potion 1");

    // The full take: the belt the pocket copy was rolled from is empty too.
    AEIUnit* Thief = Make(true);
    AEIUnit* Npc = Make(false);
    if (!TestTrue(TEXT("thief and NPC"), Thief && Npc)) return false;
    Thief->Stats.StealValue = 100.0f;
    Npc->Stats.StealValue = 0.0f;
    Npc->QuickItems = {Potion};
    State->TakeTheft(Thief, Npc);
    TestEqual(TEXT("the theft succeeded"), State->TheftsFailed, 0);
    // ACC-3503977: game.exe 0x531400 takes the one belt item; only a later theft takes the rest (WorldServer::Loot).
    TestEqual(TEXT("one theft takes one item, the belt potion"), State->ItemsStolen, 1);
    TestFalse(TEXT("which does not loot the NPC yet"), Npc->bLooted);
    TestEqual(TEXT("its belt no longer holds the stolen potion"), Npc->QuickItems.Num(), 0);
    TestFalse(TEXT("nor do its pockets"), Npc->Pockets().Contains(Potion));
    State->TakeTheft(Thief, Npc);
    TestTrue(TEXT("the next theft takes the rest and loots it"), Npc->bLooted);
    TestFalse(TEXT("its pockets still lack the potion"), Npc->Pockets().Contains(Potion));
    // AUD-574251d: the robbed unit's later body is still a body its friends investigate (before: bLooted hid it).
    AEIUnit* Guard = Make(false);
    if (!TestNotNull(TEXT("guard"), Guard)) return false;
    TestFalse(TEXT("a living robbed unit is no corpse"), AEIUnitAI::InvestigableCorpse(Guard, Npc));
    Npc->Kill();
    TestTrue(TEXT("its body draws the corpse scan"), AEIUnitAI::InvestigableCorpse(nullptr, Npc));
    TestTrue(TEXT("and a friend's investigation"), AEIUnitAI::InvestigableCorpse(Guard, Npc));
    Npc->bScriptHidden = true;
    TestFalse(TEXT("a body the script hides is not"), AEIUnitAI::InvestigableCorpse(Guard, Npc));
    Npc->bScriptHidden = false;
    TestFalse(TEXT("nor one of another side's"), AEIUnitAI::InvestigableCorpse(Thief, Npc));

    // Bodies: a tamed creature and a script-controlled unit leave their loot; a hero's body does not.
    const auto Body = [&](const TCHAR* Label, bool bPet, bool bScripted, bool bHero)
    {
        AEIUnit* U = Make(bPet || bScripted || bHero);
        if (!U) return;
        U->bPet = bPet;
        U->bScriptControlled = bScripted;
        U->QuestItems = {TEXT("Letter2Orcs00")};
        U->Kill();
        const bool bLoot = U->Loot.Contains(TEXT("Letter2Orcs00"));
        TestEqual(FString(Label) + TEXT(": lootable"), U->IsLootable(), !bHero);
        TestEqual(FString(Label) + TEXT(": its carried quest item is in the corpse's loot"), bLoot, !bHero);
    };
    Body(TEXT("a wild creature"), false, false, false);
    Body(TEXT("a tamed creature"), true, false, false);
    Body(TEXT("a unit under a script's control"), false, true, false);
    Body(TEXT("a fallen hero"), false, false, true);

    // AUD-06e4492: another LMP player's body refuses the collection, and says so; an ordinary body is collected.
    AEIUnit* Foreign = Make(false);
    AEIUnit* Plain = Make(false);
    if (!TestTrue(TEXT("two bodies"), Foreign && Plain)) return false;
    Foreign->Kill();
    Plain->Kill();
    Foreign->LmpBodyOwner = 5;
    TestFalse(TEXT("a foreign LMP body is not collected"), State->TakeLoot(Thief, Foreign));
    TestFalse(TEXT("and is left unlooted"), Foreign->bLooted);
    TestTrue(TEXT("an ordinary body is collected"), State->TakeLoot(Thief, Plain));
    return !HasAnyErrors();
}
#endif
