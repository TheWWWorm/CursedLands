#if WITH_DEV_AUTOMATION_TESTS
// AUD-03e7d1f: a save without its own picture shows its zone's minimap, kept in a process-wide cache keyed by the
// picture's name alone. The base game and Lost in Astral name different pictures alike ("zone1map" for gz1g and gz15g),
// and switching campaigns reloads the menu in the same process, so one campaign's picture stood in for the other's.
// The cache now keys by the campaign and its game folder too.
#include "EIGameData.h"
#include "EISaveScreens.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISaveZonePictureTest, "CursedLands.Development.Saves.ZonePicturePerCampaign",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)
bool FEISaveZonePictureTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine) for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* Open = Context.World(); Open && Open->GetGameInstance()) {GI = Open->GetGameInstance();break;}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("game data"), Data && Data->IsOpen())) return false;
	const FString Was = EISaves::CampaignId();
	ON_SCOPE_EXIT { EISaves::SelectCampaign(Was); };

	if (!TestTrue(TEXT("the base campaign"), EISaves::SelectCampaign(TEXT("cursed_lands")))) return false;
	UTexture2D* Base = EISaves::ZonePicture(GI, TEXT("gz1g"));
	if (!TestNotNull(TEXT("gz1g's minimap"), Base)) return false;
	TestTrue(TEXT("the same campaign keeps its picture"), EISaves::ZonePicture(GI, TEXT("gz1g")) == Base);

	// The other campaign asks for its own (before: the base game's cached picture of the same name).
	if (!TestTrue(TEXT("Lost in Astral"), EISaves::SelectCampaign(TEXT("lost_in_astral")))) return false;
	UTexture2D* Astral = EISaves::ZonePicture(GI, TEXT("gz1g"));
	TestTrue(TEXT("its own picture, not the base game's cached one"), Astral && Astral != Base);

	// Back: the base game's own picture again.
	EISaves::SelectCampaign(TEXT("cursed_lands"));
	TestTrue(TEXT("the base game's picture again"), EISaves::ZonePicture(GI, TEXT("gz1g")) == Base);
	return !HasAnyErrors();
}
#endif
