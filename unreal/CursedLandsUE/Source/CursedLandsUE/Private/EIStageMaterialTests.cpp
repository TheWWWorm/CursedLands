#if WITH_DEV_AUTOMATION_TESTS
#include "EIStageMaterial.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Styling/SlateBrush.h"
#include "UObject/UObjectGlobals.h"

// CL-309: an open screen's stage material must not keep its world alive. Seamless travel with the Esc menu up (a
// co-op host's, which does not pause) died in the old world's leak check on a refcounted MID_M_EIPortrait held by
// a screen's TStrongObjectPtr. FEIStageMaterial holds the same material, then lets go when its world is cleaned up.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStageMaterialWorldTest, "CursedLands.UI.StageMaterialLeavesWithItsWorld",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStageMaterialWorldTest::RunTest(const FString& Parameters)
{
	UMaterial* Base = UMaterial::GetDefaultMaterial(MD_Surface);
	if (!TestNotNull(TEXT("a base material"), Base)) return false;
	const auto MakeWorld = []()
	{
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
			.CreateNavigation(false).CreateAISystem(false).ShouldSimulatePhysics(false);
		return UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	};
	UWorld* Leaving = MakeWorld();
	UWorld* Staying = MakeWorld();
	if (!TestTrue(TEXT("two isolated worlds"), Leaving && Staying)) return false;
	ON_SCOPE_EXIT { if (Staying) Staying->DestroyWorld(false); };
	// AEIPortraits makes its materials with itself as the outer, an actor of the world it plays in.
	AActor* Stage = Leaving->SpawnActor<AActor>();
	AActor* Other = Staying->SpawnActor<AActor>();
	if (!TestTrue(TEXT("a stage actor in each world"), Stage && Other)) return false;
	UMaterialInstanceDynamic* Board = UMaterialInstanceDynamic::Create(Base, Stage);
	UMaterialInstanceDynamic* Kept = UMaterialInstanceDynamic::Create(Base, Other);

	// A screen's board with its brush, an item cell in a moving array without one, and a hold on the other world.
	FSlateBrush BoardBrush;
	FEIStageMaterial BoardHold(nullptr, &BoardBrush);
	BoardHold.Reset(Board);
	BoardBrush.SetResourceObject(Board);
	TArray<FEIStageMaterial> Cells;
	Cells.Emplace(Board);
	for (int32 I = 0; I < 8; ++I) Cells.Emplace(nullptr);  // the array grows: the first hold moves
	FSlateBrush KeptBrush;
	FEIStageMaterial KeptHold(Kept, &KeptBrush);
	KeptBrush.SetResourceObject(Kept);
	TestTrue(TEXT("the holds keep their materials while the world plays"), BoardHold.Get() == Board && Cells[0].Get() == Board);

	const TWeakObjectPtr<UWorld> LeavingWeak(Leaving);
	const TWeakObjectPtr<UMaterialInstanceDynamic> BoardWeak(Board);
	Leaving->DestroyWorld(false);  // CleanupWorld: FWorldDelegates::OnWorldCleanup, as travel's old world
	Leaving = nullptr;
	Stage = nullptr;
	Board = nullptr;
	TestFalse(TEXT("the board's hold ends with its world"), BoardHold.IsValid());
	TestNull(TEXT("its brush no longer shows the material"), BoardBrush.GetResourceObject());
	TestFalse(TEXT("a moved item cell's hold ends too"), Cells[0].IsValid());
	TestTrue(TEXT("a material of another world stays held and shown"), KeptHold.Get() == Kept && KeptBrush.GetResourceObject() == Kept);

	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	// The old code's TStrongObjectPtr kept the material, its actor, level and world past this collection.
	TestFalse(TEXT("the material is collected"), BoardWeak.IsValid());
	TestFalse(TEXT("the old world is collected: nothing of the screen holds it"), LeavingWeak.IsValid());
	TestTrue(TEXT("the other world's material survives"), KeptHold.IsValid());

	// CL-413: a screen's close (Reset()) and a new board (Reset(M)) let the bound brush go of the old material, so a
	// later paint never draws a collected one. Before, the brush kept the pointer once nothing held the material.
	UMaterialInstanceDynamic* First = UMaterialInstanceDynamic::Create(Base, Other);
	UMaterialInstanceDynamic* Second = UMaterialInstanceDynamic::Create(Base, Other);
	FSlateBrush ScreenBrush;
	FEIStageMaterial ScreenHold(nullptr, &ScreenBrush);
	ScreenHold.Reset(First);
	ScreenBrush.SetResourceObject(First);
	ScreenHold.Reset(First);
	TestTrue(TEXT("the same board again keeps the brush"), ScreenBrush.GetResourceObject() == First);
	ScreenHold.Reset(Second);
	TestNull(TEXT("a new board: the brush lets the old one go until the screen shows the new"), ScreenBrush.GetResourceObject());
	ScreenBrush.SetResourceObject(Second);
	const TWeakObjectPtr<UMaterialInstanceDynamic> SecondWeak(Second);
	ScreenHold.Reset();
	TestNull(TEXT("a closed screen's brush shows nothing"), ScreenBrush.GetResourceObject());
	FSlateBrush OtherBrush;
	FEIStageMaterial OtherHold(First, &OtherBrush);
	OtherBrush.SetResourceObject(Second);
	OtherHold.Reset();
	TestTrue(TEXT("a brush showing another material is left alone"), OtherBrush.GetResourceObject() == Second);
	OtherBrush.SetResourceObject(nullptr);
	First = Second = nullptr;
	CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	TestFalse(TEXT("the closed screen's board is collected"), SecondWeak.IsValid());
	TestNull(TEXT("and no brush still points at it"), ScreenBrush.GetResourceObject());
	return true;
}
#endif
