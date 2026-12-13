#if WITH_DEV_AUTOMATION_TESTS
// CL-568: lights blinked as the camera moved round the Riendel villa's fires under path tracing. A script light
// (CreatePointLight, standing in its flames and out of the sampled pass) that takes a shadow slot is lifted above its
// flames and joins the sampled pass; the twin that fades its old state out was created sampled and attached to the
// lifted light, so each swap moved the fire's light between passes and positions in one frame. The twin now keeps
// the light's unselected state: in its flames, in its own pass, for the whole fade in and out.
#include "EIRayShadows.h"
#include "EIScriptSubsystem.h"
#include "Components/PointLightComponent.h"
#include "Engine/PointLight.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
template <typename LightComponent>
int32 SampledFlag(const LightComponent& Light)
{
	if constexpr (requires { Light.bSupportSampledLighting; }) return Light.bSupportSampledLighting ? 1 : 0;
	else return -1;  // an engine without NvRTX's sampled pass
}
template <typename LightComponent>
void SetSampledFlag(LightComponent& Light, bool bOn)
{
	if constexpr (requires { Light.bSupportSampledLighting = true; }) Light.bSupportSampledLighting = bOn;
}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRayShadowsScriptTwinTest, "CursedLands.Render.RayShadows.ScriptLightTwinKeepsItsOldState",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIRayShadowsScriptTwinTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIRayShadows* Selector = World->SpawnActor<AEIRayShadows>();
	APointLight* FireActor = World->SpawnActor<APointLight>(FVector(1000, 0, 100), FRotator::ZeroRotator);
	APointLight* OtherActor = World->SpawnActor<APointLight>(FVector(1500, 0, 100), FRotator::ZeroRotator);
	if (!TestTrue(TEXT("selector and two lights"), Selector && FireActor && OtherActor)) return false;
	UPointLightComponent* Fire = CastChecked<UPointLightComponent>(FireActor->GetLightComponent());
	UPointLightComponent* Other = CastChecked<UPointLightComponent>(OtherActor->GetLightComponent());
	FireActor->GetRootComponent()->SetMobility(EComponentMobility::Movable);
	Fire->SetMobility(EComponentMobility::Movable);
	Fire->ComponentTags.Add(TEXT("EIScriptPointLight"));  // as CreatePointLight tags its sources
	Fire->SetAttenuationRadius(500.0f);
	SetSampledFlag(*Fire, false);  // KeepScriptLightUnshadowed
	Fire->SetCastShadows(false);  // a script source casts none of its own
	if (!TestTrue(TEXT("a script light"), UEIScriptSubsystem::IsScriptPointLight(*Fire))) return false;
	const FVector InFlames = Fire->GetComponentLocation();
	const int32 OwnPass = SampledFlag(*Fire);
	const int64 IdFire = int64(Fire->GetUniqueID()), IdOther = int64(Other->GetUniqueID());

	Selector->Budget = ei::gfx::ShadowBudget(1);
	Selector->ById.Add(IdFire, Fire);
	Selector->ById.Add(IdOther, Other);
	const ei::Vec3 Eye{0, 0, 1};
	const ei::gfx::ViewPlanes View = ei::gfx::viewPlanes(Eye, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}, 1.0f, 1.0f);
	const auto Assign = [&](bool bFireNearer)
	{
		std::vector<ei::gfx::ShadowLight> Lights(2);
		Lights[0].id = IdFire;
		Lights[0].pos = {10, 0, 1};
		Lights[1].id = IdOther;
		Lights[1].pos = bFireNearer ? ei::Vec3{15, 0, 1} : ei::Vec3{2, 0, 1};
		for (ei::gfx::ShadowLight& L : Lights) { L.range = 5; L.strength = 1; }
		Selector->Budget.assign(Lights, Eye, Eye, View);
	};
	const auto TwinOf = [&]() -> UPointLightComponent*
	{
		const auto* Saved = Selector->Chosen.Find(Fire);
		return Saved ? Saved->Twin.Get() : nullptr;
	};

	// The fire takes the slot: lifted and shadowed, its twin (its old state) fading out in its flames.
	Assign(true);
	Selector->Budget.advance(0.1f);
	Selector->ApplyShares();
	UPointLightComponent* Twin = TwinOf();
	if (!TestNotNull(TEXT("the fire's old state fades out as a twin"), Twin)) return false;
	TestTrue(TEXT("the chosen fire stands above its flames"), Fire->GetComponentLocation().Z > InFlames.Z + 1.0);
	// Before: the twin was attached to the lifted light and sampled, so the old state jumped up and into the other pass.
	TestTrue(FString::Printf(TEXT("the twin stays in the flames (twin z %.1f, flames %.1f)"), Twin->GetComponentLocation().Z, InFlames.Z),
		Twin->GetComponentLocation().Equals(InFlames, 0.5));
	TestEqual(TEXT("the twin keeps the fire's own pass"), SampledFlag(*Twin), OwnPass);
	TestEqual(TEXT("unshadowed as before the selection"), Twin->CastShadows != 0, false);

	// Another light outranks it: the fire fades back out of the slot, again through a twin in its flames.
	for (int32 Step = 0; Step < 60; ++Step) Selector->Budget.advance(0.05f);
	Selector->ApplyShares();
	TestNull(TEXT("no twin while the fire holds its whole shadow"), TwinOf());
	Assign(false);
	Selector->Budget.advance(0.1f);
	Selector->ApplyShares();
	Twin = TwinOf();
	if (TestNotNull(TEXT("the fire's state comes back in as a twin"), Twin))
	{
		TestTrue(TEXT("in its flames"), Twin->GetComponentLocation().Equals(InFlames, 0.5));
		TestEqual(TEXT("in its own pass"), SampledFlag(*Twin), OwnPass);
	}
	for (int32 Step = 0; Step < 60; ++Step) Selector->Budget.advance(0.05f);
	Selector->ApplyShares();
	TestFalse(TEXT("released"), Selector->Chosen.Contains(Fire));
	TestTrue(TEXT("the released fire is back in its flames"), Fire->GetComponentLocation().Equals(InFlames, 0.5));
	TestEqual(TEXT("and in its own pass"), SampledFlag(*Fire), OwnPass);
	// CL-711: repeat the admission with an ordinary unshadowed source.
	// Start a fresh selection. The other light still owns the hysteresis-protected slot.
	Selector->Retune(true);
	Selector->Budget = ei::gfx::ShadowBudget(1);
	Fire->ComponentTags.Remove(FName(TEXT("EIScriptPointLight")));
	SetSampledFlag(*Fire, true);
	AEIRayShadows::SetBaseShadows(*Fire, false);
	TestTrue(TEXT("unshadowed source excluded from sampled direct"), SampledFlag(*Fire) <= 0);
	Assign(true);
	Selector->Budget.advance(.1f);
	Selector->ApplyShares();
	Twin = TwinOf();
	if (!TestNotNull(TEXT("ordinary source has a fading twin"), Twin)) return false;
	TestTrue(TEXT("only the chosen share casts"), Fire->CastShadows && !Twin->CastShadows);
	TestTrue(TEXT("only the chosen share may be sampled"), SampledFlag(*Fire) != 0 && SampledFlag(*Twin) <= 0);
	AEIRayShadows::Forget(World, Fire);
	TestTrue(TEXT("release restores ordinary unshadowed pass"), !Fire->CastShadows && SampledFlag(*Fire) <= 0);
	return !HasAnyErrors();
}
#endif
