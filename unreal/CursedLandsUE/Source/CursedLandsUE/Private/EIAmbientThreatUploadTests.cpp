#if WITH_DEV_AUTOMATION_TESTS
// AUD-989c4fa: the ambient threat rows (the nearest 16 shown units the wildlife keeps away from) were written into a
// fresh texture payload and uploaded on every active tick, also while nothing moved. Now an unchanged set of rows is
// not uploaded again; a unit that moves, starts fighting or leaves sends the new rows.
#include "EIAmbientLife.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIAmbientThreatUploadTest, "CursedLands.Campaign.Ambient.StillThreatsAreNotUploadedAgain",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIAmbientThreatUploadTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen() && D->CampaignId() == TEXT("cursed_lands"))
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the base campaign's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	const auto Stats = Data->UnitStats(Row.Prototype);
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	Row.Texture = TEXT("default0");
	AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestTrue(TEXT("a stock hero with its figure"), Unit && Unit->Figure)) return false;
	auto* Life = World->SpawnActor<AEIAmbientLife>();
	if (!TestNotNull(TEXT("the ambient layer"), Life)) return false;
	// The particle layer's threat texture and material, as InitializeParticles makes them.
	Life->Material = UMaterialInstanceDynamic::Create(UMaterial::GetDefaultMaterial(MD_Surface), Life);
	Life->ThreatTexture = UTexture2D::CreateTransient(ei::ambient::MaxThreats, 1, PF_A32B32G32R32F);
	if (!TestTrue(TEXT("its texture and material"), Life->Material && Life->ThreatTexture)) return false;
	Life->ThreatTexture->UpdateResource();

	const FVector Feet = Unit->FeetLocation();
	const ei::Vec2 Centre{float(Feet.X / 100.0), float(-Feet.Y / 100.0)};
	const auto Update = [&] { Life->UpdateThreatsIn(Centre, nullptr, 1.0, 1.0); };
	Update();
	if (!TestEqual(TEXT("the hero is a threat"), Life->Threats, 1)) return false;
	TestEqual(TEXT("its row is uploaded"), Life->ThreatUploads, 1);
	for (int32 I = 0; I < 30; ++I) Update();
	AddInfo(FString::Printf(TEXT("after 30 still ticks: %d uploads"), Life->ThreatUploads));
	TestEqual(TEXT("a still scene uploads nothing more (before: every tick)"), Life->ThreatUploads, 1);
	// The hero steps aside: its new row goes up, once.
	Unit->SetActorLocation(Unit->GetActorLocation() + FVector(50.0, 0.0, 0.0));
	Update();
	Update();
	TestEqual(TEXT("a move uploads the new row once"), Life->ThreatUploads, 2);
	// The hero leaves the 55 m: the empty rows go up.
	Unit->SetActorLocation(Unit->GetActorLocation() + FVector(10000.0, 0.0, 0.0));
	Update();
	TestEqual(TEXT("no threats now"), Life->Threats, 0);
	TestEqual(TEXT("the emptied rows are uploaded"), Life->ThreatUploads, 3);
	return !HasAnyErrors();
}
#endif
