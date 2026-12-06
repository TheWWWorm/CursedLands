#if WITH_DEV_AUTOMATION_TESTS
// AUD-4453371: every live mark's decal was moved, resized and its render state rebuilt on every logic tick, also when
// nothing about it changed. Place now does that only when the mark moved, turned, grew or its ground changed; the
// opacity still follows the mark's age.
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIGroundMarks.h"
#include "EIMapActor.h"
#include "EIOptions.h"
#include "Components/DecalComponent.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDecalPlacementTest, "CursedLands.Campaign.GroundMarks.StillMarksNotReplaced",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIDecalPlacementTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const int32 OldMarks = EIOptions::Get("marks");
	ON_SCOPE_EXIT { EIOptions::Set("marks", OldMarks); };
	EIOptions::Set("marks", 1);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	if (!TestNotNull(TEXT("map actor"), Map)) return false;
	Map->bWind = false;
	FString Failure;
	if (!TestTrue(FString::Printf(TEXT("zone1 loads (%s)"), *Failure), Map->LoadMap(Data->CampaignRoot(), TEXT("zone1"), TEXT("zone1"), false, false, Failure))) return false;

	AEIGroundMarks* Marks = World->SpawnActor<AEIGroundMarks>();
	if (!TestNotNull(TEXT("marks"), Marks)) return false;
	Marks->Map = Map;
	Marks->BloodRows = ei::marks::printRows(*Data->Game().db, "blood_prints");
	Marks->BloodTexture = UTexture2D::CreateTransient(4, 4, PF_B8G8R8A8);
	const FVector2D Size = Map->SizeEI();
	bool bAdded = false;
	for (float Y = 4.0f; Y < Size.Y && !bAdded; Y += 1.0f)
		for (float X = 4.0f; X < Size.X && !bAdded; X += 1.0f)
		{
			const int32 Row = Marks->MarkGroundAt(X, Y);
			if (Row < 0 || Row >= int32(Marks->BloodRows.size()) || !Marks->BloodRows[size_t(Row)].valid()) continue;
			bAdded = Marks->AddBlood(X, Y, 0.3f, 0.6f, 1, false) && Marks->Blood.Num() > 0;
		}
	if (!TestTrue(TEXT("a blood mark on the ground"), bAdded)) return false;
	AEIGroundMarks::FMark& M = Marks->Blood.Last();
	if (!TestNotNull(TEXT("its decal"), M.Decal)) return false;

	Marks->Place(M);
	const int32 First = Marks->DecalPlacements;
	const FVector At = M.Decal->GetComponentLocation();
	for (int32 I = 0; I < 20; ++I) Marks->Place(M);
	// Before: 20 more placements, each dirtying the decal's render state.
	TestEqual(TEXT("an unchanged mark is not placed again"), Marks->DecalPlacements, First);
	TestTrue(TEXT("the decal stays where it was"), M.Decal->GetComponentLocation().Equals(At, 0.01));

	M.Mark.x += 0.5f;
	Marks->Place(M);
	TestEqual(TEXT("a moved mark is placed again"), Marks->DecalPlacements, First + 1);
	TestTrue(TEXT("its decal follows"), FMath::IsNearlyEqual(M.Decal->GetComponentLocation().X, At.X + 50.0, 0.01));
	M.Mark.a *= 1.5f;
	Marks->Place(M);
	TestEqual(TEXT("a grown mark is placed again"), Marks->DecalPlacements, First + 2);
	TestTrue(TEXT("its decal grows"), FMath::IsNearlyEqual(float(M.Decal->DecalSize.Z), FMath::Max(M.Mark.a, 0.01f) * 100.0f, 0.01f));
	M.Mark.angle += 0.3f;
	Marks->Place(M);
	TestEqual(TEXT("a turned mark is placed again"), Marks->DecalPlacements, First + 3);
	return !HasAnyErrors();
}
#endif
