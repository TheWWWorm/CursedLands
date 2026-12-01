// AUD-953f21f: a morphing part is drawn by its procedural mesh at the blend ApplyMorphs set, and the posed vertex
// queries (PartVertices, EachPartVertices: picking, the Arena's on-part test) read that shape. Before, they projected
// the part's rest vertices, so a Wisp or a Banshee mid-attack was picked by a shape it no longer had.
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureMorphPickTest, "CursedLands.Figure.MorphedPartVertices",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIFigureMorphPickTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("game instance with open data"), Game && Data)) return false;
	const FEIUnitStats Stats = Data->UnitStats(TEXT("willowispm1"));
	if (!TestTrue(TEXT("the Will-o'-wisp prototype"), Stats.bFound && !Stats.Figure.IsEmpty())) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	AActor* Holder = World->SpawnActor<AActor>();
	if (!TestNotNull(TEXT("a holder"), Holder)) return false;
	UEIFigureComponent* F = NewObject<UEIFigureComponent>(Holder);
	Holder->SetRootComponent(F);
	F->RegisterComponent();
	if (!TestTrue(TEXT("the wisp's figure"), F->SetupGear(Stats.Figure, TEXT("willowispm1"), TEXT("default0"), Stats.Complexion, {})))
		return false;
	if (!TestTrue(TEXT("the wisp's parts morph"), !F->MorphParts.IsEmpty())) return false;
	UEIFigureComponent::FMorphPart* M = nullptr;
	for (UEIFigureComponent::FMorphPart& P : F->MorphParts)
		if (P.Morph && P.Morph->frames.size() >= 2 && F->PartComponents.IsValidIndex(P.Index)) { M = &P; break; }
	if (!TestNotNull(TEXT("a part with two morph frames"), M)) return false;

	// Unblended: the rest shape (as SetupGear leaves a part before its first clip frame).
	M->A = M->B = -1;
	TArray<TArray<ei::Vec3>> Rest;
	F->EachPartVertices([&](const std::vector<ei::Vec3>& Points) { Rest.Add(TArray<ei::Vec3>(Points.data(), int32(Points.size()))); });
	// The blend ApplyMorphs would set mid-track: its procedural mesh draws this shape.
	M->A = 0;
	M->B = 1;
	M->T = 0.5f;
	TArray<TArray<ei::Vec3>> Posed;
	F->EachPartVertices([&](const std::vector<ei::Vec3>& Points) { Posed.Add(TArray<ei::Vec3>(Points.data(), int32(Points.size()))); });
	if (!TestEqual(TEXT("the same parts are visited"), Posed.Num(), Rest.Num())) return false;
	float Moved = 0.0f;
	for (int32 I = 0; I < Posed.Num(); ++I)
	{
		if (Posed[I].Num() != Rest[I].Num()) { Moved = FMath::Max(Moved, 1.0f); continue; }
		for (int32 V = 0; V < Posed[I].Num(); ++V)
		{
			const ei::Vec3 &A = Posed[I][V], &B = Rest[I][V];
			Moved = FMath::Max(Moved, FMath::Abs(A.x - B.x) + FMath::Abs(A.y - B.y) + FMath::Abs(A.z - B.z));
		}
	}
	TestTrue(TEXT("the posed query reads the morphed shape, not the rest one"), Moved > 1.0e-4f);
	// Unblended again: the rest shape.
	M->A = M->B = -1;
	TArray<TArray<ei::Vec3>> Back;
	F->EachPartVertices([&](const std::vector<ei::Vec3>& Points) { Back.Add(TArray<ei::Vec3>(Points.data(), int32(Points.size()))); });
	bool bSame = Back.Num() == Rest.Num();
	for (int32 I = 0; bSame && I < Back.Num(); ++I)
	{
		bSame = Back[I].Num() == Rest[I].Num();
		for (int32 V = 0; bSame && V < Back[I].Num(); ++V)
			bSame = Back[I][V].x == Rest[I][V].x && Back[I][V].y == Rest[I][V].y && Back[I][V].z == Rest[I][V].z;
	}
	TestTrue(TEXT("an unblended part reads its rest shape"), bSame);
	return !HasAnyErrors();
}

#endif
