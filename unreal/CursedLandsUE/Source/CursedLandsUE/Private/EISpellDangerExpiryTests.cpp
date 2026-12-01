#if WITH_DEV_AUTOMATION_TESTS
#include "EISpells.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-c3e3332: a lasting wall's or fog's danger rows were never dropped when no nav grid view kept a mark
// expiry, and the arena's rows only went with their caster, so every later AI query scanned the zone's whole history
// and HasDangers kept the AI on the danger path. ai.gd discards expired rows before testing cells.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISpellDangerExpiryTest, "CursedLands.Campaign.Spells.DangerRowsExpire",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISpellDangerExpiryTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	AEIUnit* Caster = World->SpawnActor<AEIUnit>();
	if (!TestTrue(TEXT("spells and caster"), Spells && Caster)) return false;

	World->TimeSeconds = 0.0;
	Spells->AddDanger({10.0f, 10.0f}, 2.0f, 1.0f, {0.0f, 0.0f, 0.0f}, false);
	UEISpellSubsystem::FArenaDanger& A = Spells->ArenaDangers.AddDefaulted_GetRef();
	A.Caster = Caster;
	A.Value = {{20.0f, 20.0f}, 2.0f, {0.0f, 0.0f, 0.0f}, false, 1.0};

	World->TimeSeconds = 0.5;
	Spells->SyncDangerMarks();
	TestTrue(TEXT("live rows stay"), Spells->Dangers.size() == 1 && Spells->ArenaDangers.Num() == 1 && Spells->HasDangers());
	TestTrue(TEXT("a live wall is a danger"), Spells->DangerAtEI({10.0f, 10.0f}));

	World->TimeSeconds = 1.5;
	Spells->SyncDangerMarks();
	TestEqual(TEXT("the expired campaign row is gone without a grid view"), int32(Spells->Dangers.size()), 0);
	TestEqual(TEXT("the expired arena row is gone with its caster alive"), Spells->ArenaDangers.Num(), 0);
	TestFalse(TEXT("no danger path once all have run out"), Spells->HasDangers());
	TestFalse(TEXT("no danger at the old wall"), Spells->DangerAtEI({10.0f, 10.0f}));

	// A row whose caster is gone goes too.
	UEISpellSubsystem::FArenaDanger& Orphan = Spells->ArenaDangers.AddDefaulted_GetRef();
	Orphan.Value = {{20.0f, 20.0f}, 2.0f, {0.0f, 0.0f, 0.0f}, false, 9.0};
	Spells->SyncDangerMarks();
	TestEqual(TEXT("a casterless arena row is dropped"), Spells->ArenaDangers.Num(), 0);
	return !HasAnyErrors();
}
#endif
