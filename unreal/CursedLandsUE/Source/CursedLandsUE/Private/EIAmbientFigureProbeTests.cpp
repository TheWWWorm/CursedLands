#if WITH_DEV_AUTOMATION_TESTS
// AUD-99a7031: the first resident of an ambient species built its figure twice: AEIAmbientLife::Available set up and
// decorated a probe figure to learn that the species builds, destroyed it, and SyncCritters built the same figure
// again for the resident. Now the probe is kept hidden and the species' first resident takes it over. The real
// wildlife step (ei::ambient::Life, as AEIAmbientLife::Tick runs it) over zone1's land.
#include "EIAmbientLife.h"
#include "EIDaylightSubsystem.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientFigureProbeTest, "CursedLands.Campaign.Ambient.FirstResidentTakesTheProbe",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAmbientFigureProbeTest::RunTest(const FString& Parameters)
{
	FString Root;
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World()); Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands"))
			{
				Root = Data->CampaignRoot();
				GI = Context.World()->GetGameInstance();
				break;
			}
	if (!TestTrue(TEXT("the base campaign's data"), !Root.IsEmpty() && GI)) return false;
	const int32 OldWildlife = EIOptions::Get("gfx_ambient_wildlife");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_ambient_wildlife", OldWildlife); };
	EIOptions::Set("gfx_ambient_wildlife", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT
	{
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	auto* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	Map->SceneryFactory = [] { return ei::Mob(); };
	FString Failure;
	if (!Map->LoadMap(Root, TEXT("zone1"), TEXT("zone1"), false, false, Failure))
	{
		AddError(Failure);
		return false;
	}
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("the zone's daylight record"), Day && Day->Start(TEXT("zone1")))) return false;
	auto* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestNotNull(TEXT("the ambient layer"), Life)) return false;
	Life->Setup(Map, TEXT("zone1"));
	if (!TestTrue(TEXT("wildlife on in the zone's region"), Life->bWildlife)) return false;

	// The wildlife step as Tick runs it, by day, at centres across the land, until two species or more are about.
	ei::ambient::Life::World W;
	W.habitat = [Life](ei::Vec2 P) { return Life->HabitatAt(P, true); };
	W.open = [Life](ei::Vec2 P) { return Life->HabitatAt(P, false); };
	W.ground = [Life](ei::Vec2 P) { return Life->GroundAt(P); };
	W.clearAt = [Map](ei::Vec2 P, float H) { return Map->AmbientScenery.clearAt(P, H); };
	W.available = [Life](const std::string& Kind) { return Life->Available(Kind); };
	const FVector2D Size = Map->SizeEI();
	double Seconds = 0.0;
	for (int32 Spot = 0; Spot < 25 && Life->SpeciesSeen.Num() < 2; ++Spot)
	{
		const ei::Vec2 Centre{float(Size.X * (0.1 + 0.2 * (Spot % 5))), float(Size.Y * (0.1 + 0.2 * (Spot / 5)))};
		for (int32 Step = 0; Step < 120; ++Step)
		{
			Seconds += 0.25;
			Life->Life.step(W, Centre, Seconds, 0.0f, Life->Seed, Life->ContextName, Life->LifeThreats);
			Life->SyncCritters();
		}
	}
	int32 Residents = 0, Probes = 0;
	for (const auto& [Kind, N] : Life->SpeciesSeen) Residents += N;
	for (const auto& [Kind, bOk] : Life->Probed) Probes += 1;
	FString Kinds;
	for (const auto& [Kind, N] : Life->SpeciesSeen) Kinds += FString::Printf(TEXT("%s %d "), *Kind, N);
	AddInfo(FString::Printf(TEXT("residents %d (%s), species probed %d, figures built %d, probes taken over %d, spares left %d"), Residents,
		*Kinds, Probes, Life->FigureBuilds, Life->ProbesAdopted, Life->Spares.Num()));
	if (!TestTrue(TEXT("animals appear"), Residents > 0)) return false;
	TestEqual(TEXT("each species' first resident takes its probe over"), Life->ProbesAdopted, Life->SpeciesSeen.Num());
	TestEqual(TEXT("one figure per resident and per probe, never both for the first"), Life->FigureBuilds, Residents + Probes - Life->ProbesAdopted);
	// The taken-over figures are shown, sized and placed with their residents.
	int32 Shown = 0, Hidden = 0;
	for (const auto& [Id, C] : Life->Shown)
	{
		TArray<USceneComponent*> Parts;
		C.Figure->GetChildrenComponents(true, Parts);
		for (USceneComponent* P : Parts)
		{
			(P->IsVisible() && !P->bHiddenInGame ? Shown : Hidden) += 1;
		}
		TestFalse(TEXT("a resident's figure is not hidden in game"), C.Figure->bHiddenInGame);
		TestTrue(TEXT("its figure hangs from its holder"), C.Figure->GetAttachParent() == C.Holder);
		TestTrue(TEXT("decorated to its body length"), C.Figure->GetRelativeScale3D().X > 0.0);
	}
	TestTrue(TEXT("the animals' parts are drawn"), Shown > 0);
	return !HasAnyErrors();
}
#endif
