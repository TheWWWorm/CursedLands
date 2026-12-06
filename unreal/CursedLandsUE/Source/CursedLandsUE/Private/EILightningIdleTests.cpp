#if WITH_DEV_AUTOMATION_TESTS
// AUD-d65f1e4: the lightning actor cleared its procedural mesh on every frame, also when no bolt was left, and a clear
// updates the component's bounds and render state even when it is already empty. The mesh is now cleared once when
// the last bolt goes; a new bolt still draws.
#include "EIGameData.h"
#include "EILightning.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "ProceduralMeshComponent.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILightningIdleTest, "CursedLands.Campaign.Weather.LightningIdleKeepsItsMesh",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILightningIdleTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance with open data"), Game)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	APlayerController* PC = World->SpawnActor<APlayerController>();
	// An isolated world starts no camera for its controller (no game mode): give it one.
	if (PC && !PC->PlayerCameraManager)
	{
		PC->PlayerCameraManager = World->SpawnActor<APlayerCameraManager>();
		if (PC->PlayerCameraManager) PC->PlayerCameraManager->InitializeFor(PC);
	}
	// The world's player list (UWorld::GetFirstPlayerController, which the drawing reads) gets it too.
	if (PC && World->GetFirstPlayerController() != PC) World->AddController(PC);
	if (!TestTrue(TEXT("a player and its camera"), PC && PC->PlayerCameraManager)) return false;
	if (!TestTrue(TEXT("it is the world's first player"), World->GetFirstPlayerController() == PC)) return false;
	FMinimalViewInfo POV;
	POV.FOV = 60.0f;
	POV.Location = FVector(-2000.0, -1000.0, 1500.0);  // looking along +X at the bolt
	PC->PlayerCameraManager->SetCameraCachePOV(POV);
	AEILightning* Bolts = AEILightning::Get(World);
	if (!TestTrue(TEXT("bolts with their tables"), Bolts && Bolts->bTables)) return false;
	UProceduralMeshComponent* Mesh = Bolts->FindComponentByClass<UProceduralMeshComponent>();
	if (!TestNotNull(TEXT("the bolt mesh"), Mesh)) return false;
	const float Frame = 1.0f / 60.0f;

	// A bolt until Remove (the weather's): drawn.
	const int32 Bolt = Bolts->Add({10.0f, 10.0f, 31.0f}, {10.0f, 10.0f, 1.0f}, -7.0, -1.0f);
	for (int32 I = 0; I < 5; ++I) Bolts->Tick(Frame);
	TestTrue(TEXT("the bolt is drawn"), Mesh->GetNumSections() > 0 && Mesh->GetProcMeshSection(0) && Mesh->GetProcMeshSection(0)->ProcIndexBuffer.Num() > 0);
	const int32 WhileDrawing = Bolts->MeshClears;

	// It goes: one clear, then nothing in the idle frames.
	Bolts->Remove(Bolt);
	Bolts->Tick(Frame);
	const int32 AtEnd = Bolts->MeshClears;
	for (int32 I = 0; I < 60; ++I) Bolts->Tick(Frame);
	AddInfo(FString::Printf(TEXT("clears while drawing 5 frames %d, at the end %d, after 60 idle frames %d"), WhileDrawing, AtEnd, Bolts->MeshClears));
	bool bEmpty = true;
	for (int32 S = 0; S < Mesh->GetNumSections(); ++S)
		if (const FProcMeshSection* Section = Mesh->GetProcMeshSection(S); Section && Section->ProcIndexBuffer.Num() > 0) bEmpty = false;
	TestTrue(TEXT("the bolt is gone from the mesh"), bEmpty);
	TestEqual(TEXT("the idle frames leave the mesh alone (before: a clear every frame)"), Bolts->MeshClears, AtEnd);

	// A new bolt draws again.
	const int32 Next = Bolts->Add({10.0f, 10.0f, 31.0f}, {10.0f, 10.0f, 1.0f}, -7.0, -1.0f);
	Bolts->Tick(Frame);
	TestTrue(TEXT("a new bolt is drawn"), Mesh->GetNumSections() > 0 && Mesh->GetProcMeshSection(0) && Mesh->GetProcMeshSection(0)->ProcIndexBuffer.Num() > 0);
	Bolts->Remove(Next);
	return !HasAnyErrors();
}
#endif
