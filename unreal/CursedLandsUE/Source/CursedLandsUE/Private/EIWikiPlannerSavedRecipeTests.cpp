#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/PlatformApplicationMisc.h"
#include "Framework/Application/SlateApplication.h"
#include "EIWikiPlanner.h"
#include "EIWikiCampaign.h"
#include "EIWikiLibraryJson.h"
#include "EIWikiReference.h"
#include "EISideQuests.h"
#include "EIGameData.h"
#include "EIFormats_wiki.h"
#include "EIFormats_wikibrowse.h"
#include "EIFormats_wikivariants.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SComboBox.h"
#if PLATFORM_WINDOWS
#include "Windows/AllowWindowsPlatformTypes.h"
#include <Windows.h>
#include "Windows/HideWindowsPlatformTypes.h"
#endif

// AUD-e573608: the build planner's equipment picker listed a saved recipe by its id only, and Apply read the library
// again. A library busy at that moment (another lock holder: Unavailable, no records) or a recipe deleted since the
// list was built closed the picker with nothing equipped and no word. Godot's wiki_planner.gd keeps the listed record
// (_picker_record) through _equip_selected; the choice now carries the recipe's entry. This saves a real item recipe,
// opens the picker on its slot, selects it, then deletes it (one case) or holds the library lock (the other) before
// Apply, and checks that the slot takes the recipe's item.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiPlannerSavedRecipeTest, "CursedLands.Wiki.Planner.SavedRecipeSurvivesTheLibrary",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEIWikiPlannerSavedRecipeTest::RunTest(const FString& Parameters)
{
    namespace P = ei::wiki::plan;
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance())
            {
                World = W;
                break;
            }
    if (!TestNotNull(TEXT("game world"), World)) return false;
    UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
    const auto Reference = EIWikiReference::Create(EIWikiCampaign::Source(*Data));
    if (!TestTrue(TEXT("wiki reference"), Reference.View != nullptr)) return false;
    const ei::GameData& Game = *Reference.View;
    const std::string Campaign = EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));
    const ei::wiki::Catalog Pages = ei::wiki::build(Game, EIWikiCampaign::Selected(*Data) == Data->CampaignId()
        ? EISideQuests::All(World) : EISideQuests::ReadAll(EIWikiCampaign::Source(*Data)));

    // A real item row that fits a slot.
    P::Entry Row;
    FString Slot;
    for (const auto& [Key, Page] : Pages)
    {
        if (!Page.listed || Key.rfind("item/", 0) != 0) continue;
        P::Entry Candidate;
        Candidate.key = Key;
        Candidate.variant = ei::wiki::variants::defaultItem(Game, ei::wiki::browse::uriDecode(Key.substr(5)));
        P::Plan Probe = P::blank(Campaign);
        Probe.entries.push_back(Candidate);
        if (!P::totals(Game, Pages, Probe).rows[0].valid) continue;
        const std::string Type = P::entryType(Game, Pages, Candidate);
        for (const char* S : P::Slots)
            if (P::slotType(S) == Type) { Slot = UTF8_TO_TCHAR(S); break; }
        if (!Slot.IsEmpty()) { Row = Candidate; break; }
    }
    if (!TestFalse(TEXT("an item that fits a slot"), Slot.IsEmpty())) return false;
    AddInfo(FString::Printf(TEXT("item %hs (%hs) in %s"), Row.key.c_str(), Row.variant.c_str(), *Slot));

    const auto Run = [&](const TCHAR* Case, const TFunction<void(const FString& Id)>& Between)
    {
        P::Plan Recipe = P::blank(Campaign);
        Recipe.entries.push_back(Row);
        const auto Saved = EIWikiLibrary::Save(FString(TEXT("AUD-e573608 ")) + Case, TEXT("item"), Recipe);
        if (!TestTrue(FString(Case) + TEXT(": recipe saved"), Saved.record.has_value())) return;
        const FString Id = UTF8_TO_TCHAR(Saved.record->id.c_str());
        ON_SCOPE_EXIT { EIWikiLibrary::Remove(Id); };
        P::Plan Plan = P::blank(Campaign);
        TSharedRef<SEIWikiPlanner> Planner = SNew(SEIWikiPlanner);
        ON_SCOPE_EXIT { Planner->ReleaseControls(); };
        if (!TestTrue(FString(Case) + TEXT(": the planner opens"), Planner->Setup(World, Pages, Plan))) return;
        Planner->ChooseSlot(Slot);
        const int32 At = Planner->ChoiceIndex(TEXT("WikiPlanItem"), TEXT("saved:") + Id);
        if (!TestTrue(FString(Case) + TEXT(": the picker lists the recipe"), Planner->PickerOpen() && At != INDEX_NONE && Planner->ItemBox.IsValid())) return;
        Planner->ItemBox->SetSelectedItem(Planner->ItemChoices[At]);
        Between(Id);
        Planner->AddPicked();
        // Before: the picker closed and the plan stayed empty.
        TestEqual(FString(Case) + TEXT(": the slot takes the recipe's item"), int32(Plan.entries.size()), 1);
        if (Plan.entries.size() == 1)
        {
            TestEqual(FString(Case) + TEXT(": the same item"), FString(UTF8_TO_TCHAR(Plan.entries[0].key.c_str())), FString(UTF8_TO_TCHAR(Row.key.c_str())));
            TestEqual(FString(Case) + TEXT(": in the chosen slot"), FString(UTF8_TO_TCHAR(Plan.entries[0].slot.value_or("").c_str())), Slot);
        }
        TestFalse(FString(Case) + TEXT(": the picker closes"), Planner->PickerOpen());
    };
    Run(TEXT("deleted"), [this](const FString& Id)
    {
        TestEqual(TEXT("deleted: the recipe is removed before Apply"), int32(EIWikiLibrary::Remove(Id)), int32(ei::wiki::library::Error::None));
    });
#if PLATFORM_WINDOWS
    // Another holder of the library's lock (an open library in a second game, a sync tool): reads are Unavailable.
    HANDLE Held = INVALID_HANDLE_VALUE;
    ON_SCOPE_EXIT { if (Held != INVALID_HANDLE_VALUE) CloseHandle(Held); };
    Run(TEXT("busy"), [this, &Held](const FString&)
    {
        Held = CreateFileW(*(EIWikiLibrary::Path() + TEXT(".lock")), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        OVERLAPPED Overlap{};
        TestTrue(TEXT("busy: the lock is held"), Held != INVALID_HANDLE_VALUE && LockFileEx(Held, LOCKFILE_EXCLUSIVE_LOCK | LOCKFILE_FAIL_IMMEDIATELY, 0, 1, 0, &Overlap) != 0);
        TestTrue(TEXT("busy: the library reads Unavailable"), EIWikiLibrary::Read().error == ei::wiki::library::Error::Unavailable);
    });
    if (Held != INVALID_HANDLE_VALUE) { CloseHandle(Held); Held = INVALID_HANDLE_VALUE; }
#endif
    return true;
}
// AUD-6bd9588: a plan past the link budget has no link: Copy link copies nothing, counts no export and says so.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiPlannerCopyLinkTest, "CursedLands.Wiki.Planner.OversizedBuildHasNoLink",
    (EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
    EAutomationTestFlags::EngineFilter)
bool FEIWikiPlannerCopyLinkTest::RunTest(const FString& Parameters)
{
    namespace P = ei::wiki::plan;
    UWorld* World = nullptr;
    if (GEngine)
        for (const FWorldContext& Context : GEngine->GetWorldContexts())
            if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
    if (!TestNotNull(TEXT("game world"), World)) return false;
    if (!TestTrue(TEXT("Slate"), FSlateApplication::IsInitialized())) return false;
    UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
    if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
    const auto Reference = EIWikiReference::Create(EIWikiCampaign::Source(*Data));
    if (!TestTrue(TEXT("wiki reference"), Reference.View != nullptr)) return false;
    const ei::GameData& Game = *Reference.View;
    const std::string Campaign = EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));
    const ei::wiki::Catalog Pages = ei::wiki::build(Game, EIWikiCampaign::Selected(*Data) == Data->CampaignId()
        ? EISideQuests::All(World) : EISideQuests::ReadAll(EIWikiCampaign::Source(*Data)));
    FString ClipboardWas;
    FPlatformApplicationMisc::ClipboardPaste(ClipboardWas);
    ON_SCOPE_EXIT { FPlatformApplicationMisc::ClipboardCopy(*ClipboardWas); };

    const auto LongEntry = [](int32 I)
    {
        P::Entry Row;
        Row.key = "item/" + std::string(400, char('a' + I % 26));
        Row.variant = std::string(400, char('A' + I % 26));
        Row.count = 1;
        return Row;
    };
    P::Plan Plan = P::blank(Campaign);
    Plan.entries.push_back(LongEntry(0));
    TSharedRef<SEIWikiPlanner> Planner = SNew(SEIWikiPlanner);
    ON_SCOPE_EXIT { Planner->ReleaseControls(); };
    if (!TestTrue(TEXT("the planner opens"), Planner->Setup(World, Pages, Plan))) return false;

    // Control: one long entry is inside the budget; its link carries the build.
    FPlatformApplicationMisc::ClipboardCopy(TEXT("AUD-6bd9588 sentinel"));
    Planner->CopyLink();
    FString Pasted;
    FPlatformApplicationMisc::ClipboardPaste(Pasted);
    const int32 Hash = Pasted.Find(TEXT("#build="));
    TestEqual(TEXT("control: one export"), Planner->Exports, 1);
    TestTrue(TEXT("control: the copied link carries a build"), Hash != INDEX_NONE && Pasted.Len() > Hash + 7);
    const FString Copied = Planner->Status;
    TestFalse(TEXT("control: it says something"), Copied.IsEmpty());

    // Thirty-two of them pass the entry limit but not the payload budget.
    for (int32 I = 1; I < int32(P::Limit); ++I) Plan.entries.push_back(LongEntry(I));
    if (!TestTrue(TEXT("the plan is past the link budget"), P::encode(Plan).empty())) return false;
    FPlatformApplicationMisc::ClipboardCopy(TEXT("AUD-6bd9588 sentinel"));
    Planner->CopyLink();
    FString After;
    FPlatformApplicationMisc::ClipboardPaste(After);
    TestEqual(TEXT("no second export (before: counted)"), Planner->Exports, 1);
    TestEqual(TEXT("nothing was copied (before: '...#build=' with nothing after it)"), After, FString(TEXT("AUD-6bd9588 sentinel")));
    TestFalse(TEXT("the status is not the success line"), Planner->Status.IsEmpty() || Planner->Status == Copied);
    return !HasAnyErrors();
}

#endif
