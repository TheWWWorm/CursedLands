#if WITH_DEV_AUTOMATION_TESTS
// AUD-6208a87: the sun is two lights, a shadowed share and an unshadowed fill (UEIDaylightSubsystem::Apply). The
// share stored its linear raster or path-traced colour as linear; the fill stored the same colour as display values,
// which the engine decodes as sRGB, so a 0.5 channel came back as 0.216 and the fill's tint and energy left the sun's.
#include "EIDaylightSubsystem.h"
#include "EIGameData.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISunFillColourTest, "CursedLands.Rendering.Daylight.SunFillKeepsTheSunsColour",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISunFillColourTest::RunTest(const FString& Parameters)
{
	if (!TestNotNull(TEXT("engine"), GEngine)) return false;
	UGameInstance* GI = nullptr;
	for (const FWorldContext& Context : GEngine->GetWorldContexts())
		if (UWorld* W = Context.World(); W && W->GetGameInstance())
		{
			GI = W->GetGameInstance();
			break;
		}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!TestTrue(TEXT("the original's data is open (-EIRoot)"), Data && Data->IsOpen())) return false;
	ADirectionalLight* SunActor = World->SpawnActor<ADirectionalLight>();
	UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("daylight and a sun"), Day && SunActor)) return false;

	// An explicit scene is lit by the raster light (linear colours); a dusk sun with distinct channels.
	FEIDaylightScene Scene;
	Scene.Sun = {0.9f, 0.5f, 0.2f};
	Scene.Ambient = {0.3f, 0.25f, 0.35f};
	TestTrue(TEXT("the scene starts"), Day->StartScene(TEXT("zone1"), Scene));
	const UDirectionalLightComponent* Share = Cast<UDirectionalLightComponent>(SunActor->GetLightComponent());
	const UDirectionalLightComponent* Fill = nullptr;
	SunActor->ForEachComponent<UDirectionalLightComponent>(false, [&](UDirectionalLightComponent* C)
	{
		if (C->GetFName() == TEXT("EISunFill")) Fill = C;
	});
	if (!TestTrue(TEXT("the sun's shadowed share and its unshadowed fill"), Share && Fill)) return false;
	const FLinearColor Sun = Share->GetLightColor(), Filled = Fill->GetLightColor();
	AddInfo(FString::Printf(TEXT("share %s fill %s"), *Sun.ToString(), *Filled.ToString()));
	TestTrue(TEXT("the sun has a colour here"), Sun.R > 0.05f && Sun.R > Sun.B * 1.5f);
	for (int32 C = 0; C < 3; ++C)
	{
		// One byte of quantisation either way; before, a mid channel came back at about 0.4 of the sun's.
		TestTrue(*FString::Printf(TEXT("channel %d: the fill reads back the sun's colour (before: decoded as display values)"), C),
			FMath::Abs(Filled.Component(C) - Sun.Component(C)) <= 0.02f * FMath::Max(Sun.Component(C), 0.05f));
	}
	return !HasAnyErrors();
}
#endif
