#if WITH_DEV_AUTOMATION_TESTS
// AUD-969144b: a touch pan or pinch begun over the world went on moving the camera after the field's camera was blocked
// (the journal, a conversation, the aim wheel): the gesture's owner was chosen at the first touch and later events never
// asked again. Every pan and pinch event now asks the seat's field camera gate (FieldCameraBlocked, camera_rig.gd
// _input_blocked), on the host and a guest alike.
#include "EICoopSessionPlayerController.h"
#include "EIGameViewportClient.h"
#include "EIPlayerController.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITouchCameraGateTest, "CursedLands.Coop.Architecture.TouchCameraGate",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEITouchCameraGateTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) {GI = Existing->GetGameInstance(); break;}
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	if (GI) World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	auto* Host = World->SpawnActor<AEIPlayerController>(Params);
	auto* Guest = World->SpawnActor<AEICoopSessionPlayerController>(Params);
	if (!TestTrue(TEXT("both seats"), Host && Guest)) return false;
	for (AEICampaignViewController* Seat : {static_cast<AEICampaignViewController*>(Host), static_cast<AEICampaignViewController*>(Guest)})
	{
		const FString Who = Seat == Host ? TEXT("host") : TEXT("guest");
		Seat->bAimWheelOpen = false;
		TestEqual(Who + TEXT(": a free field camera takes the gesture"), UEIGameViewportClient::TouchCameraAllowed(Seat), !Seat->FieldCameraBlocked());
		// A block opening during the gesture (before: the pan and pinch went on reaching the camera).
		Seat->bAimWheelOpen = true;
		TestTrue(Who + TEXT(": the field camera is blocked"), Seat->FieldCameraBlocked());
		TestFalse(Who + TEXT(": a blocked field camera takes no pan or pinch"), UEIGameViewportClient::TouchCameraAllowed(Seat));
		Seat->bAimWheelOpen = false;
		TestEqual(Who + TEXT(": free again, the gesture moves it again"), UEIGameViewportClient::TouchCameraAllowed(Seat), !Seat->FieldCameraBlocked());
	}
	TestTrue(TEXT("no field seat (the menu): nothing to gate"), UEIGameViewportClient::TouchCameraAllowed(nullptr));
	return !HasAnyErrors();
}
#endif
