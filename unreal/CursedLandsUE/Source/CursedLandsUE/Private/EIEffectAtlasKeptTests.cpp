#if WITH_DEV_AUTOMATION_TESTS
// LDP-6b0cdf7: an effect's atlas texture is decoded once for the process; before, each level decoded it again.
#include "EIArtUpscale.h"
#include "EIGameData.h"
#include "EIParticles.h"
#include "Engine/Engine.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIEffectAtlasKeptTest, "CursedLands.Campaign.Particles.EffectAtlasOutlivesTheLevel",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIEffectAtlasKeptTest::RunTest(const FString& Parameters)
{
	if (EIArtUpscale::Enabled()) { AddInfo(TEXT("sharper art is on: each level decodes by design")); return true; }
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen()) { Data = D; break; }
	if (!TestNotNull(TEXT("the game's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	const auto Level = [&]() -> TArray<const UTexture2D*>
	{
		TArray<const UTexture2D*> Atlases;
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!World) return Atlases;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Data->GetGameInstance());
		World->InitializeActorsForPlay(FURL());
		World->SpawnActor<APlayerController>();
		if (AEIParticles* Fx = World->SpawnActor<AEIParticles>(); Fx && Fx->SpawnFireBlast({40.0f, 30.0f, 1.0f}, 1.0f))
			for (const UTexture2D* T : Fx->Textures) Atlases.Add(T);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
		return Atlases;  // pointers only: they are compared, never read
	};
	const TArray<const UTexture2D*> First = Level();
	if (!TestTrue(TEXT("the first level decoded an atlas"), First.Num() > 0)) return false;
	const TArray<const UTexture2D*> Second = Level();
	TestEqual(TEXT("the second level needs the same atlases"), Second.Num(), First.Num());
	TestTrue(TEXT("and they are the first level's textures (before: decoded again)"), Second == First);
	return !HasAnyErrors();
}
#endif
