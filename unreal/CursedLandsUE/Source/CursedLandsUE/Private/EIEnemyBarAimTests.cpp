#if WITH_DEV_AUTOMATION_TESTS
// AUD-faa86bb: the direct view's aimed bar took the first pawn, static or dynamic collision along the view, with no
// check of the body it found, so a fogged, hidden or dead unit in front of a hostile named itself (or nothing) while the
// spell picker (EIDirectAim::PickSpellTarget) chose the hostile. The bar now asks the picker: AimedBarUnit.
#include "EIPlayerController.h"
#include "EIUnit.h"
#include "Components/CapsuleComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEnemyBarAimTest, "CursedLands.Campaign.EnemyBars.AimedBarFollowsSpellPicker",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) |
	EAutomationTestFlags::EngineFilter)

bool FEIEnemyBarAimTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	if (GI) World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const auto Place = [&](float X) { return World->SpawnActor<AEIUnit>(FVector(X, 0, 100), FRotator::ZeroRotator, Spawn); };
	AEIUnit* Caster = Place(0.0f);
	AEIUnit* Near = Place(300.0f);
	AEIUnit* Hostile = Place(700.0f);
	if (!TestTrue(TEXT("caster, a body in the way and a hostile"), Caster && Near && Hostile)) return false;
	const FVector Eye = Caster->GetActorLocation() + FVector(0, 0, 20), Along(1, 0, 0);
	TestTrue(TEXT("control: with nothing in the way the first body is named"), AEIPlayerController::AimedBarUnit(*Caster, Eye, Along) == Near);
	// A fogged body in front: the picker skips it, and so does the bar.
	Near->bFogged = true;
	TestTrue(TEXT("a fogged unit in front: the hostile behind it (before: the fogged one)"), AEIPlayerController::AimedBarUnit(*Caster, Eye, Along) == Hostile);
	Near->bFogged = false;
	Near->bScriptHidden = true;
	TestTrue(TEXT("a hidden unit in front: the hostile behind it"), AEIPlayerController::AimedBarUnit(*Caster, Eye, Along) == Hostile);
	Near->bScriptHidden = false;
	Near->bDead = true;
	TestTrue(TEXT("a corpse in front: the hostile behind it"), AEIPlayerController::AimedBarUnit(*Caster, Eye, Along) == Hostile);
	TestTrue(TEXT("aiming away: nobody"), AEIPlayerController::AimedBarUnit(*Caster, Eye, -Along) == nullptr);
	return !HasAnyErrors();
}
#endif
