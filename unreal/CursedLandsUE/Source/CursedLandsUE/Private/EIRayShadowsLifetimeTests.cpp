#if WITH_DEV_AUTOMATION_TESTS
// AUD-02c19d4: a shadow resident whose light component was destroyed (not hidden) dropped its record but left its id
// in the budget, so a queued replacement waited for the dead light's fade or the next scan. Godot releases the id
// as soon as its weak light reference dies; a destroyed light is now released like a hidden one.
#include "EIRayShadows.h"
#include "Components/PointLightComponent.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRayShadowsDestroyedLightTest, "CursedLands.Render.RayShadows.DestroyedLightFreesItsSlot",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIRayShadowsDestroyedLightTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIRayShadows* Selector = World->SpawnActor<AEIRayShadows>();
	APointLight* First = World->SpawnActor<APointLight>(FVector(1000, 0, 0), FRotator::ZeroRotator);
	APointLight* Second = World->SpawnActor<APointLight>(FVector(1500, 0, 0), FRotator::ZeroRotator);
	if (!TestTrue(TEXT("selector and two lights"), Selector && First && Second)) return false;
	UPointLightComponent* A = CastChecked<UPointLightComponent>(First->GetLightComponent());
	UPointLightComponent* B = CastChecked<UPointLightComponent>(Second->GetLightComponent());
	const int64 IdA = int64(A->GetUniqueID()), IdB = int64(B->GetUniqueID());

	// One slot: the nearer light holds it, the other waits.
	Selector->Budget = ei::gfx::ShadowBudget(1);
	Selector->ById.Add(IdA, A);
	Selector->ById.Add(IdB, B);
	const ei::Vec3 Eye{0, 0, 0};
	const ei::gfx::ViewPlanes View = ei::gfx::viewPlanes(Eye, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1.0f, 1.0f);
	const auto Assign = [&](bool bFirst)
	{
		std::vector<ei::gfx::ShadowLight> Lights(2);
		Lights[0].id = IdA;
		Lights[0].pos = {10, 0, 0};
		Lights[0].range = 8;
		Lights[0].strength = 1;
		Lights[1].id = IdB;
		Lights[1].pos = {15, 0, 0};
		Lights[1].range = 8;
		Lights[1].strength = 1;
		if (!bFirst) Lights[1].pos = {2, 0, 0};  // the second light comes much nearer and outranks the first
		Selector->Budget.assign(Lights, Eye, Eye, View);
	};
	Assign(true);
	for (int32 Step = 0; Step < 60; ++Step) Selector->Budget.advance(0.05f);  // past the resident's hold
	Selector->ApplyShares();
	if (!TestTrue(TEXT("the nearer light holds the slot"), Selector->Budget.share(IdA) >= 1.0f && Selector->Budget.share(IdB) < 0.0f
		&& Selector->Traced() == 1)) return false;
	// The next scan prefers the second light: it waits while the first fades out of the slot.
	Assign(false);
	Selector->Budget.advance(0.05f);
	if (!TestTrue(FString::Printf(TEXT("the second light waits for the slot (first %.3f, second %.3f, residents %d)"), Selector->Budget.share(IdA), Selector->Budget.share(IdB), int32(Selector->Budget.residents().size())), Selector->Budget.share(IdB) < 0.0f && Selector->Budget.share(IdA) > 0.0f)) return false;

	A->DestroyComponent();  // gone, not hidden
	Selector->ApplyShares();
	TestEqual(TEXT("the destroyed light's record goes"), Selector->Traced(), 0);
	TestTrue(TEXT("and its id leaves the budget at once (before: it held the slot until its fade)"), Selector->Budget.share(IdA) < 0.0f);
	Selector->Budget.advance(0.05f);
	TestTrue(TEXT("the queued light takes the slot on the next advance"), Selector->Budget.share(IdB) >= 0.0f);
	return !HasAnyErrors();
}
#endif
