#if WITH_DEV_AUTOMATION_TESTS
// AUD-1f75a79: a clip-flags record (action 2) shook the camera at its hit frame on every map. ground_marks.gd
// _step_frames skips that shake in a brief zone, as the original does in its village mode. The same record and the
// same detonation shake a combat zone once and a village not at all.
#include "EIDaylightSubsystem.h"
#include "EIGroundMarks.h"
#include "EIUnitView.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Templates/UnrealTemplate.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIVillageClipShakeTest, "CursedLands.Campaign.GroundMarks.VillageClipShake",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIVillageClipShakeTest::RunTest(const FString& Parameters)
{
	UWorld* World = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->IsGameWorld() && W->GetFirstPlayerController()) { World = W; break; }
	if (!TestNotNull(TEXT("a game world with a player (the play map)"), World)) return false;
	UEIDaylightSubsystem* Day = World->GetSubsystem<UEIDaylightSubsystem>();
	if (!TestNotNull(TEXT("the zone's daylight"), Day)) return false;
	APlayerController* PC = World->GetFirstPlayerController();
	if (!TestNotNull(TEXT("a camera"), PC->PlayerCameraManager.Get())) return false;
	AEIGroundMarks* Marks = nullptr;
	for (TActorIterator<AEIGroundMarks> It(World); It; ++It) { Marks = *It; break; }
	bool bSpawned = false;
	if (!Marks) { Marks = World->SpawnActor<AEIGroundMarks>(); bSpawned = true; }
	if (!TestNotNull(TEXT("the ground marks"), Marks)) return false;
	ON_SCOPE_EXIT { if (bSpawned) Marks->Destroy(); };

	// A heavy unit at the camera's focus, so the shake is in range.
	EIUnitView::Presentation Unit;
	Unit.Feet = PC->GetPawn() ? PC->GetPawn()->GetActorLocation() : PC->PlayerCameraManager->GetCameraLocation();
	Unit.Ground.detonation = 0.5f;
	const auto Shakes = [&](const char* Type)
	{
		TGuardValue<std::string> Zone(Day->Zone.type, Type);
		const int32 Before = Marks->StepShakes;
		Marks->ClipFlagsShake(Unit, 4, 3.0f, 5.0f);   // the hit frame passed
		Marks->ClipFlagsShake(Unit, 4, 5.0f, 6.0f);   // and not again after it
		return Marks->StepShakes - Before;
	};
	TestEqual(TEXT("a combat zone shakes once at the hit frame"), Shakes("game"), 1);
	// Before: the village shook as well.
	TestEqual(TEXT("a village does not shake"), Shakes("brief"), 0);
	return !HasAnyErrors();
}
#endif
