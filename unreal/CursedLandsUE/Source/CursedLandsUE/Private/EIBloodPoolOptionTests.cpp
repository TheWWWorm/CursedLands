#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-a7b5c32: with Show blood off at a death no pool was made at all, so a save had none to keep and
// turning blood on after a reload showed nothing. corpse_pools.gd makes the recipe regardless and ground_marks.gd
// applies the option to the shown mark. The pool is now made, saved and hidden while the option is off.
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Components/DecalComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBloodPoolOptionOffTest, "CursedLands.Campaign.GroundMarks.PoolKeptWhileBloodOff",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIBloodPoolOptionOffTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	const int32 OldMarks = EIOptions::Get("marks");
	ON_SCOPE_EXIT { EIOptions::Set("marks", OldMarks); };

	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	AEIGroundMarks* Marks = World->SpawnActor<AEIGroundMarks>();
	if (!TestTrue(TEXT("map and marks"), Map && Marks)) return false;
	Marks->BloodRows = ei::marks::printRows(*Data->Game().db, "blood_prints");
	int32 Row = -1;
	for (int32 I = 0; I < int32(Marks->BloodRows.size()) && Row < 0; ++I) if (Marks->BloodRows[size_t(I)].valid()) Row = I;
	if (!TestTrue(TEXT("a blood print row"), Row >= 0)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t V) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8_t(V >> (I * 8)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(16, 2); Put(20, 256); Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("terrain"), Terrain.get())) return false;
	Terrain->ground.assign(4096, uint8_t(Row));
	Terrain->liquidGround.assign(4096, 255);
	Terrain->water.assign(4096, -INFINITY);
	Map->InitializeQueryFixture(std::move(Terrain), ei::Mob{}, {});
	Marks->Map = Map;
	Marks->BloodTexture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);

	AEIUnit* Body = World->SpawnActor<AEIUnit>(FVector(2000.0, -2000.0, 100.0), FRotator::ZeroRotator);
	if (!TestNotNull(TEXT("a body"), Body)) return false;
	Body->Stats.BloodType = 1;
	EIOptions::Set("marks", 0);  // Show blood off at the death
	Marks->Pool(Body);
	TArray<FEISavedPool> Saved;
	Marks->SavePools(Saved);
	if (!TestEqual(TEXT("the pool is made and saved while blood is off (before: none)"), Saved.Num(), 1)) return false;
	const AEIGroundMarks::FMark* Made = Marks->Blood.FindByPredicate([](const AEIGroundMarks::FMark& M) { return M.bPool; });
	TestTrue(TEXT("and its mark is hidden"), Made && Made->Decal && !Made->Decal->IsVisible());
	EIOptions::Set("marks", 1);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("turning blood on shows it"), Made && Made->Decal && Made->Decal->IsVisible());
	// The reload: the saved recipe comes back, shown with blood on and hidden with it off.
	AEIGroundMarks* Loaded = World->SpawnActor<AEIGroundMarks>();
	Loaded->Map = Map;
	Loaded->BloodTexture = Marks->BloodTexture;
	TestEqual(TEXT("the saved pool reloads"), Loaded->RestorePools(Saved), 1);

	// AUD-0f2e908: turning an option off hides the marks already shown, the splashes and the prints too
	// (ground_marks.gd _apply_options); before, only the pools followed Show blood.
	const int32 OldPrints = EIOptions::Get("footprints");
	ON_SCOPE_EXIT { EIOptions::Set("footprints", OldPrints); };
	EIOptions::Set("footprints", 1);
	const int32 Before = Marks->Blood.Num();
	if (!TestTrue(TEXT("a splash is drawn"), Marks->AddBlood(20.0f, 20.0f, 0.3f, 0.6f, 1, true) && Marks->Blood.Num() > Before)) return false;
	const AEIGroundMarks::FMark& Splash = Marks->Blood.Last();
	if (!TestTrue(TEXT("a shown splash"), !Splash.bPool && Splash.Decal && Splash.Decal->IsVisible())) return false;
	AEIGroundMarks::FMark Print;
	Print.Decal = NewObject<UDecalComponent>(Marks);
	Print.Decal->RegisterComponent();
	Marks->Foot.Add(Print);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("a shown print"), Print.Decal->IsVisible());
	EIOptions::Set("marks", 0);
	EIOptions::Set("footprints", 0);
	Marks->RefreshMarkVisibility();
	TestFalse(TEXT("Show blood off hides the splash (before: it stayed)"), Marks->Blood.Last().Decal->IsVisible());
	const AEIGroundMarks::FMark* Pool = Marks->Blood.FindByPredicate([](const AEIGroundMarks::FMark& M) { return M.bPool; });
	TestTrue(TEXT("and the pool"), Pool && Pool->Decal && !Pool->Decal->IsVisible());
	TestFalse(TEXT("footprints off hides the print (before: it stayed)"), Print.Decal->IsVisible());
	EIOptions::Set("footprints", 1);
	Marks->RefreshMarkVisibility();
	TestTrue(TEXT("footprints on shows it again"), Print.Decal->IsVisible());
	TestFalse(TEXT("the blood stays hidden"), Marks->Blood.Last().Decal->IsVisible());
	return !HasAnyErrors();
}
#endif
