#if WITH_DEV_AUTOMATION_TESTS
// AUD-933d55b: the planner's equipment picker reread the saved-creations file from disk on every key typed in its
// search (FillItems -> EIWikiLibrary::Read). The open picker now keeps its read while the file is unchanged; opening
// the picker, a save or the file changed outside the game reads it again. EIWikiLibrary::Read itself stays a fresh,
// locked read (a busy library reads Unavailable, CursedLands.Wiki.Planner.SavedRecipeSurvivesTheLibrary). The profile
// folder is mapped to a scratch folder, as in the native-path test, so the real library is not touched.
#include "EINativePath.h"
#include "EIOptions.h"
#include "EIWikiPlanner.h"
#include "EIWikiCampaign.h"
#include "EIWikiLibraryJson.h"
#include "EIWikiReference.h"
#include "EISideQuests.h"
#include "EIGameData.h"
#include "EIFormats_wiki.h"
#include "EIFormats_wikiplan.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SEditableTextBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiLibraryReadCacheTest, "CursedLands.Wiki.Library.UnchangedFileIsNotReread",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIWikiLibraryReadCacheTest::RunTest(const FString& Parameters)
{
	namespace P = ei::wiki::plan;
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { World = W; break; }
	if (!TestNotNull(TEXT("game world"), World)) return false;
	UEIGameDataSubsystem* Data = World->GetGameInstance()->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data open"), Data && Data->IsOpen())) return false;
	const std::string Campaign = EIWikiReference::Campaign(EIWikiCampaign::Source(*Data));
	const ei::wiki::Catalog Pages = ei::wiki::build(*EIWikiReference::Create(EIWikiCampaign::Source(*Data)).View,
		EIWikiCampaign::Selected(*Data) == Data->CampaignId() ? EISideQuests::All(World) : EISideQuests::ReadAll(EIWikiCampaign::Source(*Data)));

	const FString Profile = FPaths::GetPath(FPaths::ConvertRelativePathToFull(EIOptions::Path()));
	const FString Mapped = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/WikiReadCache/profile"));
	EINativePathTestMapping() = [Profile, Mapped](const FString& Path)
	{
		const FString Full = FPaths::ConvertRelativePathToFull(Path);
		return Full.StartsWith(Profile) ? Mapped + Full.RightChop(Profile.Len()) : Full;
	};
	ON_SCOPE_EXIT
	{
		EINativePathTestMapping() = nullptr;
		IFileManager::Get().DeleteDirectory(*FPaths::GetPath(Mapped), false, true);
	};
	IFileManager::Get().DeleteDirectory(*Mapped, false, true);
	if (!TestEqual(TEXT("the library is in the scratch profile"), EIWikiLibrary::Path(), Mapped / TEXT("wiki-creations.json"))) return false;
	TestTrue(TEXT("a saved creation"), EIWikiLibrary::Save(TEXT("Cache build"), TEXT("character"), P::blank(Campaign)).record.has_value());

	P::Plan Plan = P::blank(Campaign);
	TSharedRef<SEIWikiPlanner> Planner = SNew(SEIWikiPlanner);
	ON_SCOPE_EXIT { Planner->ReleaseControls(); };
	if (!TestTrue(TEXT("the planner opens"), Planner->Setup(World, Pages, Plan))) return false;
	int32 Reads = EIWikiLibrary::DiskReads();
	Planner->ChooseSlot(UTF8_TO_TCHAR(P::Slots[0]));
	if (!TestTrue(TEXT("the picker opens"), Planner->PickerOpen() && Planner->Query.IsValid())) return false;
	TestEqual(TEXT("opening the picker reads the library"), EIWikiLibrary::DiskReads(), Reads + 1);
	// Typing a search: twenty keys.
	Reads = EIWikiLibrary::DiskReads();
	const FString Typed = TEXT("sword of the island");
	for (int32 I = 1; I <= Typed.Len(); ++I) Planner->Query->SetText(FText::FromString(Typed.Left(I)));
	TestEqual(TEXT("typing does not reread an unchanged library (before: one read a key)"), EIWikiLibrary::DiskReads(), Reads);
	// A save while the picker is open is seen at the next key.
	TestTrue(TEXT("another creation"), EIWikiLibrary::Save(TEXT("Second build"), TEXT("character"), P::blank(Campaign)).record.has_value());
	Reads = EIWikiLibrary::DiskReads();
	Planner->Query->SetText(FText::FromString(TEXT("s")));
	TestEqual(TEXT("a changed file is read again"), EIWikiLibrary::DiskReads(), Reads + 1);
	TestEqual(TEXT("the picker holds both"), Planner->PickerLibrary.records.size(), size_t(2));
	Planner->Query->SetText(FText::FromString(TEXT("sw")));
	TestEqual(TEXT("and then keeps it"), EIWikiLibrary::DiskReads(), Reads + 1);
	// Opening the picker again reads fresh.
	Planner->ChooseSlot(UTF8_TO_TCHAR(P::Slots[0]));
	TestEqual(TEXT("a new picker reads again"), EIWikiLibrary::DiskReads(), Reads + 2);
	return !HasAnyErrors();
}
#endif
