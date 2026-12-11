#if WITH_DEV_AUTOMATION_TESTS
// CL-555: after a co-op defeat, the host's F6 (and aim wheel) stayed dead until a load while its clicks, camera and
// Esc worked. The field gate they share (EIControlGuide::CampaignFieldOpen) refused on IsGameOver(), but a co-op
// defeat leaves the field free (GameOverBlocksField: its notice is no modal box) and a scripted one stays set until a
// load; the guest seat's gate has no defeat check at all. The gate now closes on GameOverBlocksField(), as the rest of
// the field does: single player still closes it.
#include "EIControlGuide.h"
#include "EICoopSessionIdentity.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDefeatFieldGateTest, "CursedLands.Coop.Defeat.FieldGateFollowsTheBox",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDefeatFieldGateTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	auto* Game = NewObject<UGameInstance>(GEngine);
	FWorldContext& Context = GEngine->CreateNewWorldContext(EWorldType::Game);
	Context.OwningGameInstance = Game;
	Context.SetCurrentWorld(World);
	World->SetGameInstance(Game);
	const bool WasMenuSession = EICoopSessionIdentity::MenuSession();
	ON_SCOPE_EXIT
	{
		EICoopSessionIdentity::SetMenuSession(WasMenuSession);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	if (!TestNotNull(TEXT("campaign mode"), Mode)) return false;
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIPlayerController* PC = World->SpawnActor<AEIPlayerController>(Spawn);
	APawn* Eye = World->SpawnActor<APawn>(Spawn);
	if (!TestTrue(TEXT("a seat and its camera"), PC && Eye)) return false;
	PC->Possess(Eye);
	if (!PC->PlayerCameraManager) PC->SpawnPlayerCameraManager();
	PC->SetViewTarget(Eye);
	if (!TestTrue(TEXT("the seat looks through its camera"), PC->GetPawn() == Eye && PC->GetViewTarget() == Eye)) return false;

	EICoopSessionIdentity::SetMenuSession(true);
	if (!TestTrue(TEXT("co-op: the field is open before the defeat"), EIControlGuide::CampaignFieldOpen(*PC))) return false;
	Mode->GameOver(TEXT("game_over"), TEXT("game_over_msg"), true);  // scripted: kept until a load
	TestTrue(TEXT("co-op: a defeat"), Mode->IsGameOver());
	TestFalse(TEXT("co-op: the notice leaves the field free"), Mode->GameOverBlocksField());
	// Before: false, so F6 and the aim wheel stayed dead until a load.
	TestTrue(TEXT("co-op: F6's field gate stays open through the defeat"), EIControlGuide::CampaignFieldOpen(*PC));

	EICoopSessionIdentity::SetMenuSession(false);
	TestTrue(TEXT("single player: the game-over box closes the field"), Mode->GameOverBlocksField());
	TestFalse(TEXT("single player: and F6's field gate with it"), EIControlGuide::CampaignFieldOpen(*PC));
	return !HasAnyErrors();
}
#endif
