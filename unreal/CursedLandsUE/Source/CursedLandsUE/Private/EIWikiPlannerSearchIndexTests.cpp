#if WITH_DEV_AUTOMATION_TESTS
// AUD-933d55b: each key typed in the planner's item picker scored every catalogue item with a one-row search index
// built for that call (ei::wiki::search::score: decode, normalize, split into words, then rank) and sorted the
// matches. Now the picker's titles and base names are prepared once, with the catalogue, and each key ranks them all
// (Index::ranks). The picker must list the same items as the one-row rule did; the profile folder is mapped to a
// scratch folder, as in the library tests, so the real saved creations are not touched.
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
#include "EIFormats_wikisearch.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Widgets/Input/SEditableTextBox.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIWikiPlannerSearchIndexTest, "CursedLands.Wiki.Planner.PickerSearchRanksThePreparedCatalogue",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIWikiPlannerSearchIndexTest::RunTest(const FString& Parameters)
{
	namespace P = ei::wiki::plan;
	namespace S = ei::wiki::search;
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
	const FString Mapped = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation/WikiPlannerSearch/profile"));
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

	P::Plan Plan = P::blank(Campaign);
	TSharedRef<SEIWikiPlanner> Planner = SNew(SEIWikiPlanner);
	ON_SCOPE_EXIT { Planner->ReleaseControls(); };
	if (!TestTrue(TEXT("the planner opens"), Planner->Setup(World, Pages, Plan))) return false;
	int32 Keys = 0, Compared = 0, Listed = 0;
	double Ms = 0.0;
	unsigned long long Scored = 0;
	// Every slot's picker, a search typed key by key: words, a typo, Cyrillic, nothing.
	for (const char* Slot : {P::Slots[0], P::Slots[2], P::Slots[5]})
	{
		Planner->ChooseSlot(UTF8_TO_TCHAR(Slot));
		if (!TestTrue(TEXT("the picker opens"), Planner->PickerOpen() && Planner->Query.IsValid())) return false;
		if (!TestTrue(TEXT("the catalogue's items"), Planner->CatalogChoices.Num() > 100)) return false;
		for (const FString& Typed : {FString(TEXT("sword of stone")), FString(TEXT("swrod")), FString(TEXT("helm")),
			FString(TEXT("\x0448\x043B\x0435\x043C")), FString()})
		{
			for (int32 I = Typed.IsEmpty() ? 0 : 1; I <= Typed.Len(); ++I)
			{
				const FString Filter = Typed.Left(I);
				const unsigned long long Before = S::scoreCalls();
				const double Start = FPlatformTime::Seconds();
				Planner->Query->SetText(FText::FromString(Filter.IsEmpty() ? TEXT(" ") : Filter));
				Planner->Query->SetText(FText::FromString(Filter));
				Ms += FPlatformTime::Seconds() - Start;
				Scored += S::scoreCalls() - Before;
				Keys += 2;
				// The one-row rule, as the picker applied it before: score >= 0, the slot's type, natural title order.
				TArray<FString> Expected, Shown;
				TArray<TPair<FString, FString>> Kept;
				for (const auto& Value : Planner->CatalogChoices)
				{
					if (S::score(TCHAR_TO_UTF8(*Filter), TCHAR_TO_UTF8(*Value->Title), TCHAR_TO_UTF8(*Value->SearchAlias)) < 0) continue;
					if (Planner->PickerSlot != TEXT("auto") && Planner->PickerSlot != TEXT("inventory")
						&& TCHAR_TO_UTF8(*Value->Type) != P::slotType(TCHAR_TO_UTF8(*Planner->PickerSlot))) continue;
					Kept.Add({Value->Id, Value->Title});
				}
				Kept.StableSort([](const TPair<FString, FString>& A, const TPair<FString, FString>& B)
					{ return S::naturalCompare(TCHAR_TO_UTF8(*A.Value), TCHAR_TO_UTF8(*B.Value)) < 0; });
				for (const auto& K : Kept) Expected.Add(K.Key);
				for (const auto& Value : Planner->ItemChoices)
					if (!Value->Id.StartsWith(TEXT("row:")) && !Value->Id.StartsWith(TEXT("saved:"))) Shown.Add(Value->Id);
				Compared += Expected == Shown ? 1 : 0;
				Listed += Shown.Num();
				if (Expected != Shown)
					AddError(FString::Printf(TEXT("slot %s, search '%s': %d listed, the one-row rule lists %d"), UTF8_TO_TCHAR(Slot), *Filter, Shown.Num(), Expected.Num()));
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d catalogue items, %d keys: %.2f ms a key, %llu one-row scores while typing, %d searches equal, %d items listed"),
		Planner->CatalogChoices.Num(), Keys, Keys ? Ms * 1000.0 / Keys : 0.0, Scored, Compared, Listed));
	TestTrue(TEXT("the searches list items"), Listed > 0);
	// The build's own rows and saved creations are still scored one by one (a few); the catalogue rows are not.
	TestTrue(TEXT("typing scores no catalogue row one by one (before: every row on every key)"),
		Scored < static_cast<unsigned long long>(Planner->CatalogChoices.Num()));
	return !HasAnyErrors();
}
#endif
