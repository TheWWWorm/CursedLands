#if WITH_DEV_AUTOMATION_TESTS
// PAR-2103cfa: game.exe's fireball, once it has struck and played its end sound, makes a noise of loudness 5 at its
// landing point when a unit cast it (decompile 681b70 -> 0x5c98c0; Fireball.lua NOISE 5, NOISE_DELAY 4): the
// caster's enemies within hearing of the blast come to look there. The port's landing struck the area and nothing
// more, so a fireball among unaware enemies alerted only those it burned.
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIPlayGameMode.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFireballBlastNoiseTest, "CursedLands.Campaign.Spells.FireballBlastNoise",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFireballBlastNoiseTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
				if (auto* Candidate = UEIGameDataSubsystem::Get(Existing);
					Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
				{
					Game = Existing->GetGameInstance();
					Data = Candidate;
					break;
				}
	if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
	if (!TestTrue(TEXT("stock Fireball"), ei::spells::parse(*Data->Game().db, "fireball").proto != nullptr)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(World);
	if (!TestTrue(TEXT("spell and hostility systems"), Spells && Net)) return false;

	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	Row.Name = TEXT("caster");
	const FEIUnitStats Stats = Data->UnitStats(Row.Prototype, true);
	Row.Template = Stats.Figure;
	Row.Texture = TEXT("default0");
	Row.Complexion = Stats.Complexion;
	Row.Side = 0;
	AEIUnit* Hero = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestNotNull(TEXT("the caster"), Hero)) return false;

	// A fireball of the hero's lands 40 m away (no unit there to burn): the blast is the hero's noise at that point.
	const auto Land = [&](AEIUnit* Caster)
	{
		UEISpellSubsystem::FArea& Area = Spells->Areas.AddDefaulted_GetRef();
		Area.Caster = Caster;
		Area.Spell = TEXT("fireball");
		Area.Point = FVector(4000.0, 0.0, 0.0);
		Area.Ticks = 1;
		Area.ImpactOrder = Spells->NextImpactOrder++;
		Spells->Tick(ei::play::LogicTick);
	};
	const int32 Landed = Spells->AreasLanded, Blasts = Spells->BlastNoises, Made = Net->NoisesMade;
	Land(Hero);
	if (!TestEqual(TEXT("the fireball landed"), Spells->AreasLanded, Landed + 1)) return false;
	// Before: no noise at all.
	TestEqual(TEXT("its blast makes a noise"), Spells->BlastNoises, Blasts + 1);
	TestEqual(TEXT("which the hostility net takes"), Net->NoisesMade, Made + 1);
	// A fireball with no casting unit (a trap's, a script's) makes none, as in the original.
	Land(nullptr);
	TestEqual(TEXT("an unowned fireball is silent"), Spells->BlastNoises, Blasts + 1);
	TestEqual(TEXT("and the net hears nothing more"), Net->NoisesMade, Made + 1);
	return !HasAnyErrors();
}
#endif
