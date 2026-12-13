#if WITH_DEV_AUTOMATION_TESTS
#include "EIDataFolder.h"
#include "EIGameData.h"
#include "EIMenuGameMode.h"
#include "EIText.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDataFolderErrorsTest, "CursedLands.Menu.DataFolder.UnreadableFolderErrors",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDataFolderErrorsTest::RunTest(const FString& Parameters)
{
	if (!FSlateApplication::IsInitialized()) { AddWarning(TEXT("no Slate: the data screen is not built")); return true; }
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& C : GEngine->GetWorldContexts())
		if (UWorld* W = C.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("the base game's data is open (a folder is open now)"), Data && Data->IsOpen())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	AEIMenuGameMode* Menu = World->SpawnActor<AEIMenuGameMode>();
	if (!TestNotNull(TEXT("the menu"), Menu)) return false;

	const FString WasLanguage = EIText::Language();
	ON_SCOPE_EXIT { EIText::SetLanguage(WasLanguage); };
	const FString Empty = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Automation") / (TEXT("EmptyGameFolder-") + FGuid::NewGuid().ToString(EGuidFormats::Digits)));
	IFileManager::Get().MakeDirectory(*Empty, true);
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Empty, false, true); };
	const FString OtherGame = EIText::T(TEXT("These files belong to the other game. Select its tab to import them."));

	// AUD-fafada2: the Lost in Astral tab, an empty folder.
	EIText::SetLanguage(TEXT("de"));  // not the usual system language: a stray switch shows
	{
		const TSharedRef<SEIDataFolder> Screen = SNew(SEIDataFolder);
		Screen->ChooseCampaign(TEXT("lost_in_astral"));
		Menu->DataFolder = Screen;
		Menu->UseDataFolder(Empty);
		TestNotEqual(TEXT("an empty folder is not 'the other game' (before: it was)"), Menu->LastFolderError, OtherGame);
		TestTrue(TEXT("it is reported as unreadable game data"), Menu->LastFolderError.Contains(TEXT("res/textures.res")));
		TestEqual(TEXT("the screen shows the same line"), Screen->ErrorText(), Menu->LastFolderError);
	}
	// AUD-79a38b4: no tab chosen, so the same submission reaches the candidate check with no earlier answer.
	{
		EIText::SetLanguage(TEXT("de"));
		const TSharedRef<SEIDataFolder> Screen = SNew(SEIDataFolder);
		Menu->DataFolder = Screen;
		Menu->UseDataFolder(Empty);
		TestFalse(TEXT("the folder was refused"), Menu->LastFolderError.IsEmpty());
		TestEqual(TEXT("the refusal leaves the menu's language alone (before: the system language)"), EIText::Language(), FString(TEXT("de")));
		EIText::SetLanguage(TEXT("ru"));
		Menu->UseDataFolder(FPaths::Combine(Empty, TEXT("missing")));
		TestEqual(TEXT("a missing folder too"), EIText::Language(), FString(TEXT("ru")));
	}
	Menu->DataFolder.Reset();
	return !HasAnyErrors();
}
#endif
