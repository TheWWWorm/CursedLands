#if WITH_DEV_AUTOMATION_TESTS
// AUD-891073e: the Multiplayer screen kept the chosen co-op class as an index starting at 0, not saved in the profile,
// so a class chosen before a successful join was lost on the next start, and a changed class list could select an
// unrelated prototype by its old index. Godot saves the prototype (GameData.hero_class) and finds it in the open
// edition's list when the screen opens (network_panel.gd open). The frontend now does the same.
#include "EICoopFrontend.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "EIOptions.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopClassProfileTest, "CursedLands.Coop.Session.ClassKeptInProfile",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEICoopClassProfileTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEICoopFrontend* Fe = GI->GetSubsystem<UEICoopFrontend>();
	if (!TestNotNull(TEXT("co-op frontend"), Fe)) return false;
	const TArray<FString> Choices = Fe->ClassChoices();
	if (!TestTrue(TEXT("several classes to choose from"), Choices.Num() >= 3)) return false;

	// The player's own profile is put back afterwards.
	const FString Profile = FPaths::GetPath(EIOptions::Path()) / TEXT("EINetwork.cfg");
	FString Kept;
	const bool bHadProfile = FFileHelper::LoadFileToString(Kept, *Profile);
	const int32 OldHero = Fe->Hero;
	const FString OldSaved = Fe->SavedHeroClass;
	ON_SCOPE_EXIT
	{
		if (bHadProfile) FFileHelper::SaveStringToFile(Kept, *Profile, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
		else IFileManager::Get().Delete(*Profile);
		Fe->Hero = OldHero;
		Fe->SavedHeroClass = OldSaved;
	};

	// The class arrows step twice from the first class.
	Fe->Hero = 0;
	Fe->StepHeroClass(1);
	Fe->StepHeroClass(1);
	TestEqual(TEXT("the third class is chosen"), Fe->HeroClass(), Choices[2]);
	FString Written;
	FFileHelper::LoadFileToString(Written, *Profile);
	TestTrue(TEXT("the profile keeps the class prototype"), Written.Contains(TEXT("class=") + Choices[2]));

	// A fresh start: the screen's state is new, the profile is read again and the screen opens.
	Fe->Hero = 0;
	Fe->SavedHeroClass.Reset();
	Fe->LoadProfile();
	Fe->ResolveHeroClass();
	TestEqual(TEXT("the chosen class survives a restart (before: the first class)"), Fe->HeroClass(), Choices[2]);

	// A class the open edition does not list falls back to the first class, not to a prototype by old index.
	Fe->Hero = 5;
	Fe->SavedHeroClass = TEXT("Human Mercenary Not In This Edition");
	Fe->ResolveHeroClass();
	TestEqual(TEXT("an unknown class falls back to the first"), Fe->Hero, 0);
	// Stepping back from the first class wraps to the last.
	Fe->StepHeroClass(-1);
	TestEqual(TEXT("the arrows wrap"), Fe->HeroClass(), Choices.Last());
	return !HasAnyErrors();
}
#endif
