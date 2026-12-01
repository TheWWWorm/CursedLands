#if WITH_DEV_AUTOMATION_TESTS
// AUD-334cafd: a dialogue shot hid a cast member by writing its final hidden flag, and the script's and the fog's
// setters wrote that flag from their own two reasons: a script hide and show during the shot brought the masked actor
// back. The shot now has its own reason (AEIUnit::bShotHidden, unit.gd's dialogue reason) that every write composes,
// for a member who was visible and one already fogged when the shot began.
#include "EIBriefings.h"
#include "EIGameData.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIShotMaskTest, "CursedLands.Campaign.Talk.ShotMaskHoldsThroughScriptAndFog",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEIShotMaskTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	UEIBriefingSubsystem* Talk = UEIBriefingSubsystem::Get(World);
	if (!TestNotNull(TEXT("the dialogue"), Talk)) return false;
	const auto Spawn = [&]() -> AEIUnit*
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto* U = World->SpawnActor<AEIUnit>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (U) U->AutoPossessAI = EAutoPossessAI::Disabled;
		return U;
	};
	AEIUnit* Shown = Spawn();
	AEIUnit* Fogged = Spawn();
	if (!TestTrue(TEXT("two cast members"), Shown && Fogged)) return false;
	TestFalse(TEXT("the member starts visible"), Shown->IsHidden());
	// The other one is in the fog, drawn out, when the shot begins.
	Fogged->SetFogged(true, false);
	Fogged->SnapFogFade();
	TestTrue(TEXT("the fogged member is hidden"), Fogged->IsHidden());

	Talk->MaskForShot(Shown);
	Talk->MaskForShot(Fogged);
	TestTrue(TEXT("the shot hides its member"), Shown->IsHidden());
	// A script hide and show while the shot holds (before: the show brought the member back).
	Shown->SetScriptHidden(true);
	Shown->SetScriptHidden(false);
	TestTrue(TEXT("a script show leaves the shot's mask"), Shown->IsHidden());
	// The fog lets go of the other one (before: it was not in the shot's list and came back).
	Fogged->SetFogged(false, false);
	TestTrue(TEXT("the fog clearing leaves the shot's mask"), Fogged->IsHidden());
	Shown->SetFogged(true, false);
	Shown->SetFogged(false, false);
	TestTrue(TEXT("a fog pass leaves it too"), Shown->IsHidden());

	// The shot's end shows each as its other reasons say.
	Talk->ShowUnits();
	TestFalse(TEXT("after the shot the member is shown"), Shown->IsHidden());
	TestFalse(TEXT("and the one out of the fog by now"), Fogged->IsHidden());
	TestFalse(TEXT("no shot reason left"), Shown->bShotHidden || Fogged->bShotHidden);
	// A member the script hid during the shot stays hidden after it.
	Talk->MaskForShot(Shown);
	Shown->SetScriptHidden(true);
	Talk->ShowUnits();
	TestTrue(TEXT("the script's hide outlives the shot"), Shown->IsHidden());
	Shown->SetScriptHidden(false);
	TestFalse(TEXT("and its show then shows it"), Shown->IsHidden());
	return !HasAnyErrors();
}
#endif
