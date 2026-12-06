#if WITH_DEV_AUTOMATION_TESTS
// AUD-6d10f1e: every daylight apply rebuilt the sky dome's vertex colours and resubmitted its mesh section, also when
// only the fog range changed (the Arena overview toggle calls SetSceneFogRange). The colours depend only on the sun
// and the light's travel, so the same pair now leaves the section as it is; the material colours are still set.
#include "EISkyDome.h"
#include "ProceduralMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISkyDomeColourTest, "CursedLands.Rendering.Sky.SameSunKeepsTheDomeMesh",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEISkyDomeColourTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEISkyDome* Sky = World->SpawnActor<AEISkyDome>();
	if (!TestNotNull(TEXT("a sky dome"), Sky)) return false;
	Sky->Setup(nullptr, false, 1.0f);
	UProceduralMeshComponent* Mesh = Sky->FindComponentByClass<UProceduralMeshComponent>();
	if (!TestTrue(TEXT("its dome section"), Mesh && Mesh->GetProcMeshSection(0) && Mesh->GetProcMeshSection(0)->ProcVertexBuffer.Num() > 0)) return false;
	auto Peak = [Mesh]
	{
		uint8 Most = 0;
		for (const FProcMeshVertex& V : Mesh->GetProcMeshSection(0)->ProcVertexBuffer) Most = FMath::Max(Most, V.Color.R);
		return Most;
	};
	const ei::daylight::Rgb SkyCol{0.4f, 0.5f, 0.7f}, Ambient{0.3f, 0.3f, 0.3f};
	const ei::daylight::Rgb Sun{0.9f, 0.8f, 0.6f};
	const ei::Vec3 Travel{0.3f, -0.4f, -0.866f};
	Sky->SetColours(SkyCol, Ambient, Sun, Travel);
	TestEqual(TEXT("the first colours build the section"), Sky->ColourUpdates, 1);
	const uint8 Lit = Peak();
	TestTrue(TEXT("with the sun's specular"), Lit > 0);
	// A fog range change applies the same hour again: the same sun and light.
	for (int32 I = 0; I < 5; ++I) Sky->SetColours(SkyCol, ei::daylight::Rgb{0.2f, 0.2f, 0.2f}, Sun, Travel);
	TestEqual(TEXT("the same sun and light keep the section (before: five rebuilds)"), Sky->ColourUpdates, 1);
	TestEqual(TEXT("each is a skip"), Sky->ColourSkips, 5);
	TestEqual(TEXT("and the colours stay"), Peak(), Lit);
	// Another sun or another light builds it again.
	Sky->SetColours(SkyCol, Ambient, ei::daylight::Rgb{0.3f, 0.2f, 0.1f}, Travel);
	TestEqual(TEXT("a new sun rebuilds"), Sky->ColourUpdates, 2);
	TestTrue(TEXT("with its weaker specular"), Peak() < Lit);
	Sky->SetColours(SkyCol, Ambient, ei::daylight::Rgb{0.3f, 0.2f, 0.1f}, ei::Vec3{-0.3f, 0.4f, -0.866f});
	TestEqual(TEXT("a new light rebuilds"), Sky->ColourUpdates, 3);
	// A new Setup makes an uncoloured section: the next colours are written even for the same pair.
	Sky->Setup(nullptr, false, 1.0f);
	Sky->SetColours(SkyCol, Ambient, Sun, Travel);
	Sky->SetColours(SkyCol, Ambient, Sun, Travel);
	TestEqual(TEXT("a rebuilt dome is coloured again, once"), Sky->ColourUpdates, 4);
	TestEqual(TEXT("its colours are back"), Peak(), Lit);
	return !HasAnyErrors();
}
#endif
