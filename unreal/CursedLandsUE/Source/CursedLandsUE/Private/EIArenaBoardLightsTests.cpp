#if WITH_DEV_AUTOMATION_TESTS
// AUD-ad8baee: retiring an Arena board stopped its casters and the lights of flights, but a stationary or landed
// spell light (a Firewall's lives 103 ticks) has no board or caster and stayed lit on the retired board, also after
// it was reset. Godot frees the board's SpellFx when its tail ends. Retirement now removes the lights standing on
// the board's cell; another board's light is left alone.
#include "EIFormats_arena_terrain.h"
#include "EIGraphicsSettings.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "Components/PointLightComponent.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaBoardLightsTest, "CursedLands.Arena.RetiredBoardLightsGo",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaBoardLightsTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).RequiresHitProxies(false)
		.ShouldSimulatePhysics(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	if (!EIGraphicsSettings::On("gfx_firelight"))
	{
		AddWarning(TEXT("spell lights are off in this profile"));
		return true;
	}
	if (!TestNotNull(TEXT("the particle host"), World->SpawnActor<AEIParticles>())) return false;
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestNotNull(TEXT("spells"), Spells)) return false;

	// A stationary light on board 1 and one on board 2 (life 103 ticks, as a Firewall's).
	const auto On = [](int32 Player) {const auto O = ei::arena::boardOrigin(Player);return ei::Vec3{float(O.x) + 20.0f, float(O.y) + 30.0f, 1.0f};};
	const ei::spells::SpellLight Fire{1.0f, 0.5f, 0.1f};
	const int32 Retired = Spells->AddSpellLight(Fire, 4.0f, On(1), {}, 1, -1, 103);
	const int32 Other = Spells->AddSpellLight(Fire, 4.0f, On(2), {}, 1, -1, 103);
	if (!TestTrue(TEXT("both lights made"), Retired && Other)) return false;
	const TWeakObjectPtr<UPointLightComponent> RetiredLight = Spells->FindSpellLight(Retired)->L;

	// Board 1 retires with no unit left on it (StopArenaCasters alone had nothing to go by).
	Spells->StopArenaCasters({});
	TestEqual(TEXT("the board's light goes"), Spells->RemoveArenaBoardLights(1), 1);
	TestNull(TEXT("its record is gone (before: lit until its life ran out)"), Spells->FindSpellLight(Retired));
	TestTrue(TEXT("and its component is released"), !RetiredLight.IsValid() || RetiredLight->IsBeingDestroyed());
	TestNotNull(TEXT("the other board's light stays"), Spells->FindSpellLight(Other));
	TestEqual(TEXT("one light left"), Spells->LightsLive(), 1);
	// CL-980: an online guest replays the host's lights through these same calls.
	const auto Lit = [&] { const auto* S = Spells->FindSpellLight(Other); return S && S->L.IsValid() ? S->L->GetComponentLocation() : FVector::ZeroVector; };
	const ei::Vec3 Next{On(2).x + 3.0f, On(2).y, 2.0f};
	Spells->PlaceSpellLight(Other, Next);
	TestTrue(TEXT("a flight's light follows it"), Lit().Equals(FVector(Next.x * 100, -Next.y * 100, Next.z * 100), 0.1));
	Spells->SteerSpellLight(Other, {1.0f, 0.0f, 0.0f});
	Spells->LightTick();
	TestTrue(TEXT("and moves on by its step"), Lit().Equals(FVector((Next.x + 1) * 100, -Next.y * 100, Next.z * 100), 0.1));
	Spells->RemoveSpellLight(Other);
	TestEqual(TEXT("gone with its effect"), Spells->LightsLive(), 0);
	return !HasAnyErrors();
}
#endif
