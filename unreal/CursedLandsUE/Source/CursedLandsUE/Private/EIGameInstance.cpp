#include "EIGameInstance.h"

#include "EIGameMode.h"
#include "EIOptions.h"
#include "EIMenuGameMode.h"
#include "EICoopSessionGameMode.h"
#include "EIServerLaunch.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "EIPlayGameMode.h"
#include "Misc/AutomationTest.h"
#endif

namespace
{
bool IsMenuStartup(TSubclassOf<AGameModeBase> GameModeClass, const FString& MapName, const FString& Options, const TCHAR* Cmd)
{
	// Only the entry map shares a level between the menu, campaign and map viewer.
	// Travel URLs and maps baked by EIImport keep their selected mode.
	if (GameModeClass != AEIGameMode::StaticClass() || UWorld::RemovePIEPrefix(MapName) != TEXT("EIProto")
		|| UGameplayStatics::HasOption(Options, TEXT("game")))
	{
		return false;
	}

	FString Value;
	return !(FParse::Value(Cmd, TEXT("EIBench="), Value) || FParse::Value(Cmd, TEXT("EIMap="), Value)
		|| FParse::Value(Cmd, TEXT("EIMob="), Value) || FParse::Param(Cmd, TEXT("EIBaked")) || FParse::Param(Cmd, TEXT("EIUnits")));
}
}

void UEIGameInstance::Init()
{
	Super::Init();
	if (EIServer::Requested()) return;
	// CL-636: the window the engine creates next takes the player's stored display mode.
	EIOptions::StageLaunchDisplayMode();
	// CL-715: restore explicit limits once the real window and its monitor are known.
	// Use a single startup callback, independent of travel and window-mode overrides.
	if (!GIsEditor && GIsClient && !IsRunningCommandlet())
		UGameViewportClient::OnViewportCreated().AddStatic(&EIOptions::ApplyScreen);
}

TSubclassOf<AGameModeBase> UEIGameInstance::OverrideGameModeClass(TSubclassOf<AGameModeBase> GameModeClass,
	const FString& MapName, const FString& Options, const FString& Portal) const
{
	if (IsMenuStartup(GameModeClass, MapName, Options, FCommandLine::Get()))
	{
		if (EIServer::Requested()) return AEICoopSessionGameMode::StaticClass();
		return AEIMenuGameMode::StaticClass();
	}
	return Super::OverrideGameModeClass(GameModeClass, MapName, Options, Portal);
}

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStartupModeTest, "CursedLands.Campaign.StartupMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStartupModeTest::RunTest(const FString& Parameters)
{
	const auto Viewer = AEIGameMode::StaticClass();
	TestTrue(TEXT("launch with original data"), IsMenuStartup(Viewer, TEXT("EIProto"), TEXT(""), TEXT("-EIRoot=C:/EI")));
	TestTrue(TEXT("Play In Editor"), IsMenuStartup(Viewer, TEXT("UEDPIE_0_EIProto"), TEXT(""), TEXT("")));
	TestFalse(TEXT("campaign travel"), IsMenuStartup(AEIPlayGameMode::StaticClass(), TEXT("EIProto"), TEXT("?game=play"), TEXT("")));
	TestFalse(TEXT("explicit benchmark URL"), IsMenuStartup(Viewer, TEXT("EIProto"), TEXT("?game=benchmark"), TEXT("")));
	TestFalse(TEXT("legacy benchmark command"), IsMenuStartup(Viewer, TEXT("EIProto"), TEXT(""), TEXT("-EIBench=30")));
	TestFalse(TEXT("map inspection"), IsMenuStartup(Viewer, TEXT("EIProto"), TEXT(""), TEXT("-EIMap=zone1")));
	TestFalse(TEXT("imported map"), IsMenuStartup(Viewer, TEXT("zone1"), TEXT(""), TEXT("")));
	return true;
}
#endif
