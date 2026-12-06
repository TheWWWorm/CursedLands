#if WITH_DEV_AUTOMATION_TESTS
// CL-548 (the EID3D renderer's particle lamps): a fire a zone or Arena script lights (emitter 0x2003, "fire") lit
// nothing round it, while spells carry their own lights (UEISpellSubsystem::AddSpellLight) and map campfires the
// map's fire lights. It now takes a light from the pooled particle lights (ei::lights::spellProfile, gfx_firelight),
// warm and at the flame's particles; with Dynamic firelight off it takes none.
#include "EIGameData.h"
#include "EIGraphicsSettings.h"
#include "EIOptions.h"
#include "EIParticles.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIScriptFireLightTest, "CursedLands.Campaign.Particles.ScriptFireLights",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIScriptFireLightTest::RunTest(const FString& Parameters)
{
	// The emitter's atlas comes from the open game data.
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* D = UEIGameDataSubsystem::Get(Context.World()); D && D->IsOpen())
			{
				Data = D;
				break;
			}
	if (!TestNotNull(TEXT("the game's data"), Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Data->GetGameInstance());
	World->InitializeActorsForPlay(FURL());
	const int32 Firelight = EIOptions::Get("gfx_firelight");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_firelight", Firelight);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	// The view the lights are kept for (the pool drops rows beyond 65 m of the camera).
	if (!TestNotNull(TEXT("a viewer"), World->SpawnActor<APlayerController>())) return false;
	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	if (!TestNotNull(TEXT("the particle host"), Fx)) return false;
	EIOptions::Set("gfx_firelight", 1);
	if (!EIGraphicsSettings::On("gfx_firelight"))
	{
		AddWarning(TEXT("Dynamic firelight cannot be on in this profile"));
		return true;
	}
	const int32 Id = Fx->SpawnScript(0x2003, {3.0f, 2.0f, 0.5f}, 1.0f);
	if (!TestTrue(TEXT("a script's fire"), Id != 0)) return false;
	for (int32 I = 0; I < 40; ++I) Fx->Tick(0.05f);
	AddInfo(FString::Printf(TEXT("lights %d, peak %d"), Fx->SpellLights, Fx->PeakSpellLights));
	TestTrue(TEXT("the fire lights the ground round it"), Fx->SpellLights >= 1);
	// Dynamic firelight off: its lights go out.
	EIOptions::Set("gfx_firelight", 0);
	for (int32 I = 0; I < 4; ++I) Fx->Tick(0.05f);
	TestEqual(TEXT("firelight off: no light"), Fx->SpellLights, 0);
	return !HasAnyErrors();
}
#endif
