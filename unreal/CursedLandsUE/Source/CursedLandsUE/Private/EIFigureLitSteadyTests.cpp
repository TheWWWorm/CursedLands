#if WITH_DEV_AUTOMATION_TESTS
// AUD-e085969: a quest carrier's light asks for its figure's white cue every frame (AEIQuestLights::Tick), and SetLit
// wrote both parameters into every material slot of every drawn part each time, while nothing had changed. SetLit
// now remembers what it wrote (emission, traced light, the drawn parts and their materials) and writes again only for
// a rebuilt part, a replaced material, a lighting mode with another response, or the cue going off.
#include "EIFigureComponent.h"
#include "EIUnit.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/WorldSettings.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFigureLitSteadyTest, "CursedLands.Rendering.Figure.SteadyHighlightWritesOnce",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIFigureLitSteadyTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->EndPlay(EEndPlayReason::Quit); World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	World->InitializeActorsForPlay(FURL());
	AEIUnit* A = World->SpawnActor<AEIUnit>();
	if (!TestTrue(TEXT("a unit figure"), A && A->Figure)) return false;
	UStaticMesh* Cube = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	UMaterialInterface* Base = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/EI/M_EIFigure.M_EIFigure"));
	if (!TestTrue(TEXT("cube and figure material"), Cube && Base)) return false;
	auto Shared = [&]
	{
		UMaterialInstanceDynamic* M = UMaterialInstanceDynamic::Create(Base, World->GetWorldSettings());
		M->SetScalarParameterValue(TEXT("Lit"), 0.0f);
		return M;
	};
	auto Part = [&](UMaterialInterface* Material)
	{
		UStaticMeshComponent* P = NewObject<UStaticMeshComponent>(A);
		P->SetStaticMesh(Cube);
		P->SetMaterial(0, Material);
		P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		P->SetupAttachment(A->Figure);
		P->RegisterComponent();
		A->Figure->PartComponents.Add(P);
		return P;
	};
	auto Lit = [](UMeshComponent* P)
	{
		float V = -1.0f;
		P->GetMaterial(0)->GetScalarParameterValue(FHashedMaterialParameterInfo(TEXT("Lit")), V);
		return V;
	};
	UEIFigureComponent* F = A->Figure;
	UStaticMeshComponent* Body = Part(Shared());
	UStaticMeshComponent* Arm = Part(Shared());
	F->RefreshLighting(0);
	const int32 Applies0 = F->LitApplies;
	F->SetLit(true, UEIFigureComponent::LitQuest);
	TestEqual(TEXT("the first request writes the cue"), F->LitApplies, Applies0 + 1);
	TestEqual(TEXT("and lights the body"), Lit(Body), 1.0f);
	// A stationary carrier: 60 frames of the same request.
	const int32 Skips0 = F->LitSkips;
	for (int32 Frame = 0; Frame < 60; ++Frame) F->SetLit(true, UEIFigureComponent::LitQuest);
	TestEqual(TEXT("a steady carrier writes nothing more (before: 60 writes)"), F->LitApplies, Applies0 + 1);
	TestEqual(TEXT("each frame is a skip"), F->LitSkips, Skips0 + 60);
	TestEqual(TEXT("the body stays lit"), Lit(Arm), 1.0f);
	// Another reason on the same cue changes nothing drawn.
	F->SetLit(true, UEIFigureComponent::LitSelected);
	TestEqual(TEXT("an overlapping reason writes nothing"), F->LitApplies, Applies0 + 1);
	// A rebuilt part and a replaced material are written.
	UStaticMeshComponent* Rebuilt = Part(Shared());
	F->SetLit(true, UEIFigureComponent::LitQuest);
	TestEqual(TEXT("a new part is written"), F->LitApplies, Applies0 + 2);
	TestEqual(TEXT("and lit"), Lit(Rebuilt), 1.0f);
	Arm->SetMaterial(0, Shared());
	F->SetLit(true, UEIFigureComponent::LitQuest);
	TestEqual(TEXT("a replaced material is written"), F->LitApplies, Applies0 + 3);
	TestEqual(TEXT("and lit on its own copy"), Lit(Arm), 1.0f);
	TestTrue(TEXT("the copy is the figure's"), Arm->GetMaterial(0)->GetOuter() == A);
	// Path tracing keeps no emission: the mode change writes, its steady frames do not.
	F->RefreshLighting(3);
	TestEqual(TEXT("path tracing turns the emission off"), Lit(Body), 0.0f);
	const int32 AppliesPT = F->LitApplies;
	for (int32 Frame = 0; Frame < 10; ++Frame) F->SetLit(true, UEIFigureComponent::LitQuest);
	TestEqual(TEXT("steady under path tracing too"), F->LitApplies, AppliesPT);
	F->RefreshLighting(0);
	TestEqual(TEXT("back to the raster emission"), Lit(Body), 1.0f);
	// Off, then on again.
	F->SetLit(false, UEIFigureComponent::LitQuest);
	F->SetLit(false, UEIFigureComponent::LitSelected);
	TestFalse(TEXT("every reason off"), F->IsLit());
	TestEqual(TEXT("off clears the body"), Lit(Body), 0.0f);
	TestEqual(TEXT("and the rebuilt part"), Lit(Rebuilt), 0.0f);
	F->SetLit(true, UEIFigureComponent::LitQuest);
	TestEqual(TEXT("on again lights it"), Lit(Body), 1.0f);
	return !HasAnyErrors();
}
#endif
