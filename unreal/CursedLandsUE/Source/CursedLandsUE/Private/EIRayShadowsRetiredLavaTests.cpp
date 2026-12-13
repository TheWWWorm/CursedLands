#if WITH_DEV_AUTOMATION_TESTS
// AUD-ba7f906: a lava light that left its bank kept competing for the shadow slots: the map's retiring (fading) lava
// lights and its unchosen slots were scored like fires, and a slot moved to another bank kept its shadow tenure.
// local_lighting.gd forgets the shadow of a reassigned or inactive slot (_forget_shadow) and admits only active lava
// (d.active). A retired light now leaves its slot at once and frees it for another light.
#include "EIRayShadows.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Components/PointLightComponent.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRayShadowsRetiredLavaTest, "CursedLands.Render.RayShadows.RetiredLavaLeavesItsSlot",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIRayShadowsRetiredLavaTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIRayShadows* Selector = World->SpawnActor<AEIRayShadows>();
	APointLight* LavaActor = World->SpawnActor<APointLight>(FVector(1000, 0, 0), FRotator::ZeroRotator);
	APointLight* FireActor = World->SpawnActor<APointLight>(FVector(1500, 0, 0), FRotator::ZeroRotator);
	if (!TestTrue(TEXT("selector and two lights"), Selector && LavaActor && FireActor)) return false;
	UPointLightComponent* Lava = CastChecked<UPointLightComponent>(LavaActor->GetLightComponent());
	UPointLightComponent* Fire = CastChecked<UPointLightComponent>(FireActor->GetLightComponent());
	const int64 LavaId = int64(Lava->GetUniqueID()), FireId = int64(Fire->GetUniqueID());
	Selector->ById.Add(LavaId, Lava);
	Selector->ById.Add(FireId, Fire);
	const ei::Vec3 Eye{0, 0, 0};
	const ei::gfx::ViewPlanes View = ei::gfx::viewPlanes(Eye, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1.0f, 1.0f);
	const auto Hold = [&](int32 Steps = 20)
	{
		// One slot: the nearer (lava) light holds it, the fire waits behind it.
		Selector->Budget = ei::gfx::ShadowBudget(1);
		std::vector<ei::gfx::ShadowLight> Lights(2);
		Lights[0].id = LavaId;
		Lights[0].pos = {10, 0, 0};
		Lights[0].range = 8;
		Lights[0].strength = 1;
		Lights[1].id = FireId;
		Lights[1].pos = {15, 0, 0};
		Lights[1].range = 8;
		Lights[1].strength = 1;
		Selector->Budget.assign(Lights, Eye, Eye, View);
		for (int32 Step = 0; Step < Steps; ++Step) Selector->Budget.advance(0.05f);
		Selector->ApplyShares();
		return Selector->Budget.share(LavaId) >= (Steps == 20 ? 1.0f : 0.001f) && Selector->Traced() == 1;
	};

	if (!TestTrue(TEXT("the lava light holds the slot"), Hold())) return false;
	TestFalse(TEXT("a live lava light is not retired"), AEIRayShadows::IsRetired(Lava));
	// The slot leaves its bank: it burns down unchosen.
	AEIRayShadows::SetRetired(Lava, true);
	TestTrue(TEXT("now it is retired"), AEIRayShadows::IsRetired(Lava));
	Selector->ApplyShares();
	TestEqual(TEXT("its shadow record goes at once"), Selector->Traced(), 0);
	TestTrue(TEXT("and its id leaves the budget (before: it kept the slot while it faded)"), Selector->Budget.share(LavaId) < 0.0f);
	AEIRayShadows::SetRetired(Lava, false);
	TestFalse(TEXT("chosen again, it is live"), AEIRayShadows::IsRetired(Lava));

	// A slot reassigned to another bank forgets its shadow (_forget_shadow) while it stays lit.
	if (!TestTrue(TEXT("the lava light holds the slot again"), Hold())) return false;
	AEIRayShadows::Forget(World, Lava);
	TestEqual(TEXT("a forgotten light's record goes"), Selector->Traced(), 0);
	TestTrue(TEXT("and its id leaves the budget"), Selector->Budget.share(LavaId) < 0.0f);
	// CL-710: reuse the winning light as a torch, both fading in and fully admitted.
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("torch map"), Map)) return false;
	const int32 Old = EIOptions::Get("gfx_firelight");
	ON_SCOPE_EXIT { EIOptions::Preview({{"gfx_firelight", Old}}); };
	Lava->SetMobility(EComponentMobility::Movable);
	auto& Torch = Map->Torches.AddDefaulted_GetRef();
	Torch.Light = Lava;
	Torch.Range = 8;
	Torch.Intensity = 10;
	Torch.OriginalPosition = Lava->GetComponentLocation();
	EIOptions::Preview({{"gfx_firelight", 1}});
	Map->UpdateLights(0.0f);
	for (int32 Steps : {4,20})
	{
		for (int32 Enhanced : {0,1})
		{
			if (!TestTrue(TEXT("torch occupies the slot"), Hold(Steps))) return false;
			EIOptions::Preview({{"gfx_firelight", Enhanced}});
			Map->UpdateLights(0.0f);
			TestEqual(TEXT("no stale torch snapshot"), Selector->Traced(), 0);
			AEIRayShadows::Forget(World, Lava);
			TestEqual(TEXT("cast flag after release"), !!Lava->CastShadows, Enhanced != 0);
			TestEqual(TEXT("radius after release"), Lava->SourceRadius > 0, Enhanced != 0);
		}
	}
	return !HasAnyErrors();
}
#endif
