#if WITH_DEV_AUTOMATION_TESTS
// AUD-784610d: a lightning or curse bolt kept the caster's cast point and the target's bone as they were at the cast,
// so its ends stayed behind a moving unit. lightning.gd update_tick resamples fx.cast_point(from) and
// fx.unit_point(to, 0) each effect tick; AEILightning::Follow does the same on every seat (EIUnitView points).
#include "EIGameData.h"
#include "EIFigureComponent.h"
#include "EILightning.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILightningFollowTest, "CursedLands.Campaign.Spells.LightningFollowsUnits",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILightningFollowTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	auto* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("campaign database"), Data && Data->IsOpen())) return false;
	const auto Stats = Data->UnitStats(TEXT("Human Hero"));
	if (!TestTrue(TEXT("a prototype for the stats"), Stats.bFound)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	const auto Spawn = [&](const FVector& At) -> AEIUnit*
	{
		auto* Unit = World->SpawnActor<AEIUnit>(At, FRotator::ZeroRotator);
		if (!Unit) return nullptr;
		Unit->SetActorTickEnabled(false);
		Unit->Prototype = TEXT("Human Hero");
		Unit->ApplyStats(Stats);
		FEIUnitSpawn Look;
		Look.Prototype = Unit->Prototype;
		Look.Template = TEXT("unmori");
		return Unit->SetupGear(Look) && Unit->Figure ? Unit : nullptr;
	};
	AEIUnit* Caster = Spawn(FVector(0.0, 0.0, 100.0));
	AEIUnit* Target = Spawn(FVector(800.0, 0.0, 100.0));
	if (!TestTrue(TEXT("caster and target with figures"), Caster && Target)) return false;
	AEILightning* Bolts = AEILightning::Get(World);
	if (!TestNotNull(TEXT("bolt actor"), Bolts)) return false;

	FVector From, To;
	if (!TestTrue(TEXT("points at the cast"), EIUnitView::CastPoint(Caster, From) && EIUnitView::BonePoint(Target, 0, To))) return false;
	const int32 Id = Bolts->Add(EIUnreal::ToEI(From), EIUnreal::ToEI(To), 5.0, 8.0f * 0.055f, false, true);
	Bolts->Follow(Id, Caster, Target);
	// A plain bolt beside it keeps its ends (weather, scripts).
	const int32 Fixed = Bolts->Add(EIUnreal::ToEI(From), EIUnreal::ToEI(To), 5.0, 8.0f * 0.055f, false, true);
	if (!TestTrue(TEXT("both bolts made"), Id > 0 && Fixed > 0)) return false;

	Caster->SetActorLocation(Caster->GetActorLocation() + FVector(0.0, 300.0, 0.0));
	Target->SetActorLocation(Target->GetActorLocation() + FVector(200.0, -400.0, 0.0));
	FVector From2, To2;
	EIUnitView::CastPoint(Caster, From2);
	EIUnitView::BonePoint(Target, 0, To2);
	TestTrue(TEXT("the units moved"), FVector::Dist(From, From2) > 250.0 && FVector::Dist(To, To2) > 400.0);
	Bolts->TickBolts();

	const ei::lightning::Lightning* L = Bolts->Find(Id);
	if (!TestNotNull(TEXT("the bolt lasts"), L)) return false;
	const auto Near = [](const ei::Vec3& V, const FVector& W) { return FVector::Dist(EIUnreal::PosD(V), W) < 1.0; };
	TestTrue(TEXT("its start follows the caster's cast point (before: left where the cast began)"), Near(L->a, From2));
	TestTrue(TEXT("its end follows the target's bone (before: left where it stood)"), Near(L->b, To2));
	const ei::lightning::Lightning* K = Bolts->Find(Fixed);
	TestTrue(TEXT("a bolt without units keeps its ends"), K && Near(K->a, From) && Near(K->b, To));

	Target->Destroy();
	Bolts->TickBolts();
	L = Bolts->Find(Id);
	TestTrue(TEXT("a gone target leaves the end where it was"), L && Near(L->b, To2));
	return !HasAnyErrors();
}
#endif
