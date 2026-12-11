// PAR-6af75ff (owner, Q-165): game.exe's unit cast (0x58e850) does nothing for the possession, link and charm prototypes
// (0x15, 0x1b, 0x24), whoever casts them, and Godot's Spells.cast_unit refuses the same three. The port had cast Charm
// (a taming that wrote "Can't charm" when too weak). A unit's cast of any of the three now applies nothing: no
// spell, no charm, no tame stage; an ordinary spell through the same CastUnit still applies.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIRefusedSpellPrototypesTest, "CursedLands.Campaign.Spells.RefusedPrototypesCastNothing",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIRefusedSpellPrototypesTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	const ei::Database* Db = nullptr;
	if (GEngine)
		for (const auto& Context : GEngine->GetWorldContexts())
			if (auto* Data = UEIGameDataSubsystem::Get(Context.World());
				Data && Data->IsOpen() && Data->CampaignId() == TEXT("cursed_lands") && Data->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Db = Data->Game().db.get();
				break;
			}
	if (!TestTrue(TEXT("base campaign data"), Game && Db)) return false;
	if (!TestTrue(TEXT("stock charm"), ei::spells::parse(*Db, "charm").proto != 0)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	World->SpawnActor<AEIParticles>();
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestNotNull(TEXT("spells"), Spells)) return false;

	const auto Spawn = [World](const FVector& At, bool bParty) -> AEIUnit*
	{
		const FTransform Transform(At);
		auto* Unit = World->SpawnActorDeferred<AEIUnit>(AEIUnit::StaticClass(), Transform, nullptr, nullptr,
			ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
		if (!Unit) return nullptr;
		Unit->AutoPossessAI = EAutoPossessAI::Disabled;
		Unit->bPlayerUnit = bParty;
		Unit->Side = bParty ? 0 : 1;
		Unit->FinishSpawning(Transform);
		Unit->Body.empty = true;
		Unit->HP = Unit->Stats.MaxHP = 100.0f;
		Unit->Stats.Intel = 200.0f;
		return Unit;
	};
	AEIUnit* Caster = Spawn(FVector(0.0, 0.0, 200.0), true);
	AEIUnit* Target = Spawn(FVector(300.0, 0.0, 200.0), false);
	if (!TestTrue(TEXT("units"), Caster && Target)) return false;

	for (const TCHAR* Code : {TEXT("charm"), TEXT("possession"), TEXT("link")})
	{
		if (!ei::spells::parse(*Db, TCHAR_TO_UTF8(Code)).proto) continue;  // not in this edition's spell table
		const int32 Applied = Spells->Applied, Charms = Spells->Charms, Failed = Spells->CharmsFailed;
		Spells->CastUnit(Caster, Code, Target, Target->GetActorLocation());
		TestEqual(FString(Code) + TEXT(": nothing is applied"), Spells->Applied, Applied);
		TestEqual(FString(Code) + TEXT(": no charm"), Spells->Charms, Charms);
		TestEqual(FString(Code) + TEXT(": no failed charm (no \"Can't charm\")"), Spells->CharmsFailed, Failed);
		TestEqual(FString(Code) + TEXT(": the target is not tamed"), Target->TameStage, 0);
		TestEqual(FString(Code) + TEXT(": the target keeps its side"), Target->Side, 1);
	}
	// The same path still casts an ordinary spell.
	Caster->HP = 50.0f;
	const int32 Applied = Spells->Applied;
	Spells->CastUnit(Caster, TEXT("healing"), Caster, Caster->GetActorLocation());
	TestEqual(TEXT("healing through CastUnit applies"), Spells->Applied, Applied + 1);
	return !HasAnyErrors();
}
#endif
