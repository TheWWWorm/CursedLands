#if WITH_DEV_AUTOMATION_TESTS
// CL-172 (owner decision 2026-11-21): a co-op guest's Load (its death notice and its Esc menu) took the host's quick
// save even when the zone autosave was newer. It now sends GuestLoadLatest, which the host runs as LoadLatest: the
// newer readable save of the two (EISaves::Latest). F9 keeps the quick slot.
#include "EIFormats_netmenu.h"
#include "EISaveGame.h"
#include "EIPlayGameMode.h"
#include "EILoadingScreen.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EISaveScreens.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIGuestLoadLatestTest, "CursedLands.Coop.Session.GuestLoadLatest",
    EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIGuestLoadLatestTest::RunTest(const FString& Parameters)
{
    TestEqual(TEXT("the newest-save command asks the Load permission"), ei::netmenu::commandPermission(ei::netmenu::GuestLoadLatest), int(ei::netmenu::PermLoad));
    TestEqual(TEXT("the quick keys keep their own bits"), ei::netmenu::commandPermission(ei::netmenu::PermLoad), int(ei::netmenu::PermLoad));
    TestEqual(TEXT("no permission bit is the command"), ei::netmenu::GuestLoadLatest & ei::netmenu::PermAll, 0);

    for (const int Command : {int(ei::netmenu::PermPause), int(ei::netmenu::PermSpeed), int(ei::netmenu::PermAll),
         int(ei::netmenu::GuestLoadLatest) | int(ei::netmenu::PermSave), 255})
    {
        TestEqual(*FString::Printf(TEXT("invalid quick request %d does not ask a permission"), Command),
            ei::netmenu::commandPermission(Command), 0);
    }

    // The player's own quick save and autosave are put back afterwards.
    struct FKept { FString Path; bool bHad = false; TArray<uint8> Bytes; FDateTime When; };
    TArray<FKept> Kept;
    for (const TCHAR* Slot : {UEISaveGame::QuickSlot, UEISaveGame::AutoSlot})
    {
        FKept K;
        K.Path = EISaves::SlotPath(Slot);
        K.bHad = FFileHelper::LoadFileToArray(K.Bytes, *K.Path, FILEREAD_Silent);
        K.When = IFileManager::Get().GetTimeStamp(*K.Path);
        Kept.Add(MoveTemp(K));
    }
    ON_SCOPE_EXIT
    {
        for (const FKept& K : Kept)
        {
            if (K.bHad)
            {
                FFileHelper::SaveArrayToFile(K.Bytes, *K.Path);
                IFileManager::Get().SetTimeStamp(*K.Path, K.When);
            }
            else IFileManager::Get().Delete(*K.Path, false, true, true);
        }
    };
    auto Write = [this](const TCHAR* Slot, bool bReadable)
    {
        UEISaveGame* Save = NewObject<UEISaveGame>();
        Save->Version = bReadable ? UEISaveGame::CurrentVersion : -1;
        Save->Map = TEXT("zone1");
        Save->CampaignId = EISaves::CampaignId();
        return TestTrue(FString::Printf(TEXT("%s written"), Slot), EISaves::WriteSave(Slot, Save));
    };
    const FDateTime Now = FDateTime::UtcNow();
    auto Stamp = [](const TCHAR* Slot, const FDateTime& When) { IFileManager::Get().SetTimeStamp(*EISaves::SlotPath(Slot), When); };
    if (!Write(UEISaveGame::QuickSlot, true) || !Write(UEISaveGame::AutoSlot, true)) return false;

    Stamp(UEISaveGame::QuickSlot, Now - FTimespan::FromMinutes(10));
    Stamp(UEISaveGame::AutoSlot, Now - FTimespan::FromMinutes(1));
    TestEqual(TEXT("a newer autosave is the one loaded"), EISaves::Latest(), FString(UEISaveGame::AutoSlot));

    Stamp(UEISaveGame::QuickSlot, Now);
    TestEqual(TEXT("a newer quick save is the one loaded"), EISaves::Latest(), FString(UEISaveGame::QuickSlot));

    if (!Write(UEISaveGame::AutoSlot, false)) return false;
    Stamp(UEISaveGame::QuickSlot, Now - FTimespan::FromMinutes(10));
    Stamp(UEISaveGame::AutoSlot, Now);
    TestEqual(TEXT("an unreadable newer autosave leaves the quick save"), EISaves::Latest(), FString(UEISaveGame::QuickSlot));
    // CL-707: the quick save is valid and newest. A pending trip must refuse both F9 and guest Load.
    AEIPlayGameMode* Mode = nullptr;
    for (const FWorldContext& Context : GEngine->GetWorldContexts())
    {
        if (UWorld* World = Context.World(); World && World->IsGameWorld())
            if ((Mode = World->GetAuthGameMode<AEIPlayGameMode>())) break;
    }
    if (!TestNotNull(TEXT("source game mode"), Mode)) return false;
    auto* Loading = UEILoadingScreen::Get(Mode);
    if (!TestNotNull(TEXT("source loading screen"), Loading)) return false;
    TestTrue(TEXT("campaign load allowed"), Mode->AllowsCampaignLoad());
    const int32 Count = Mode->LoadRequestCount();
    const bool Covered = Loading->IsUp();
    TGuardValue<FString> Pending(Mode->GetWorld()->NextURL, FString(TEXT("already-pending")));
    TestFalse(TEXT("F9 reports travel refusal"), Mode->QuickLoad());
    TestFalse(TEXT("guest latest reports travel refusal"), Mode->LoadLatest());
    TestEqual(TEXT("no accepted loads"), Mode->LoadRequestCount(), Count);
    TestEqual(TEXT("cover unchanged"), Loading->IsUp(), Covered);
    TestEqual(TEXT("pending travel preserved"), Mode->GetWorld()->NextURL, FString(TEXT("already-pending")));
    return !HasAnyErrors();
}
#endif
