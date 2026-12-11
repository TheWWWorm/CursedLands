#if WITH_DEV_AUTOMATION_TESTS
// CL-549 (the EID3D renderer's burning land, first part): fire left only a scorch mark that faded; the grass stood
// on through it. A fire blast (0x2002) and a cast fire wall (0x2010) now leave a burn (ei::burn) on the zone's grass,
// from the same AEIParticles::Add both co-op seats run for the fire; a lightning blast (0x2030) burns nothing.
#include "EIGameData.h"
#include "EIGrass.h"
#include "EIOptions.h"
#include "EIParticles.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFireBurnTest, "CursedLands.Campaign.Particles.FireBurnsGrass",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFireBurnTest::RunTest(const FString& Parameters)
{
	// The emitters' atlases come from the open game data.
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
	const int32 Option = EIOptions::Get("gfx_fire_burns");
	ON_SCOPE_EXIT
	{
		EIOptions::Set("gfx_fire_burns", Option);
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	EIOptions::Set("gfx_fire_burns", 1);
	World->SpawnActor<APlayerController>();
	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	AEIGrass* Grass = World->SpawnActor<AEIGrass>();
	if (!TestTrue(TEXT("the particle host and the grass"), Fx && Grass)) return false;
	TestEqual(TEXT("the grass is whole"), int32(Grass->BurnList().size()), 0);

	// A fire blast: a burn round the impact, the size of its scorch.
	if (!TestTrue(TEXT("a fire blast"), Fx->SpawnFireBlast({40.0f, 30.0f, 1.0f}, 1.0f))) return false;
	// PAR-fd9274d: the fireball's blast (0x681b70 -> 0x67f220 with k118 = 1.0) scorches the ground at strength
	// min(k118 x 0.6, 1) = 0.6 with the type's own half size. The port spawned it with k118 0: no scorch.
	if (TestTrue(TEXT("the blast is the last effect"), Fx->Effects.Num() > 0))
	{
		const ei::fx::Emitter& Blast = Fx->Effects.Last().Emitter;
		TestEqual(TEXT("the blast's strength is 1 (before: 0)"), Blast.k118, 1.0f);
		TestEqual(TEXT("so its scorch is drawn at 0.6"), FMath::Min(Blast.k118 * 0.6f, 1.0f), 0.6f);
		ei::fx::Emitter Own;  // the type's k11c, scaled to the blast's size as SpawnSpell scales it
		const bool bOwn = ei::fx::create(Own, 0x2002, 1u);
		if (bOwn && Own.k128 != 0.0f && Own.k128 != 1.0f) ei::fx::scale(Own, 1.0f / Own.k128);
		TestTrue(FString::Printf(TEXT("the scorch's half size is the type's k11c (%.3f, type %.3f)"), Blast.k11c, Own.k11c),
			bOwn && Blast.k11c > 0.0f && FMath::IsNearlyEqual(Blast.k11c, Own.k11c, 1e-3f));
	}
	if (!TestEqual(TEXT("the blast burns the grass"), int32(Grass->BurnList().size()), 1)) return false;
	const ei::burn::Burn B = Grass->BurnList()[0];
	TestTrue(TEXT("round the impact"), FMath::IsNearlyEqual(B.x, 40.0f, 0.5f) && FMath::IsNearlyEqual(B.y, 30.0f, 0.5f));
	TestTrue(TEXT("a round burn within its limits"), B.a == B.b && B.a >= ei::burn::MinHalf && B.a <= ei::burn::MaxHalf);
	TestTrue(TEXT("the tuft at the impact is burnt"), ei::burn::burnt(Grass->BurnList(), {B.x, B.y}));
	TestFalse(TEXT("one 10 m away is not"), ei::burn::burnt(Grass->BurnList(), {B.x + 10.0f, B.y}));

	// A lightning blast scorches but burns nothing.
	Fx->SpawnSpell(0x2030, {10.0f, 10.0f, 1.0f}, 1.0f, 0.0f, 60);
	TestEqual(TEXT("lightning burns no grass"), int32(Grass->BurnList().size()), 1);

	// A fire wall burns along its length.
	if (Fx->SpawnWall({60.0f, 60.0f, 1.0f}, 1.0f, 0.0f, {4.0f, 0.0f, 0.0f}, 60))
	{
		TestEqual(TEXT("the wall burns the grass"), int32(Grass->BurnList().size()), 2);
		if (Grass->BurnList().size() == 2)
		{
			const ei::burn::Burn W = Grass->BurnList()[1];
			TestTrue(TEXT("a long burn"), W.a > W.b);
			TestTrue(TEXT("along the wall"), ei::burn::burnt(Grass->BurnList(), {W.x + 3.0f * FMath::Cos(W.angle), W.y + 3.0f * FMath::Sin(W.angle)}));
		}
	}
	else AddError(TEXT("a fire wall"));
	return !HasAnyErrors();
}
#endif
