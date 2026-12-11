#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// PAR-7eafe02: game.exe's UnitStats::Recompute (0x524560) gives a keyed unit (0x4613a0: an id from 1000000000 to
// 1999999999, a hero or a named map unit) the rate base dexterity x 0.2 + 10, and any other unit 15. Its dexterity
// is its npcs row's, else its prototype's mana / 3 (BuildFromPrototype). The port gave every map unit 15, so a
// named bandit leader with dexterity 40 struck with rate 15 instead of 18.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIKeyedRateTest, "CursedLands.Campaign.Units.KeyedUnitsStrikeAtTheirDexterity",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIKeyedRateTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance())
			{
				auto* Candidate = UEIGameDataSubsystem::Get(Existing);
				if (Candidate && Candidate->IsOpen() && Candidate->CampaignId() == TEXT("cursed_lands") && Candidate->Game().db)
				{
					Game = Existing->GetGameInstance();
					Data = Candidate;
					break;
				}
			}
	if (!TestTrue(TEXT("open base campaign database"), Game && Data)) return false;
	const ei::Database& Db = *Data->Game().db;

	// A prototype with an npcs row whose dexterity gives a keyed rate other than 15.
	FString Prototype;
	float Dex = 0.0f;
	for (const ei::DbRow& Row : Db.table("npcs"))
	{
		const std::string Name = ei::Database::text(Row, "name");
		const float D = ei::Database::number(Row, "dex", 25.0f);
		if (!Name.empty() && Db.find("monster_prototypes", Name) && ei::play::rateBase(true, D) != 15.0f)
		{
			Prototype = UTF8_TO_TCHAR(Name.c_str());
			Dex = D;
			break;
		}
	}
	if (!TestFalse(TEXT("a prototype with an npcs row"), Prototype.IsEmpty())) return false;
	TestEqual(TEXT("its dexterity is the npcs row's"), Data->UnitStats(Prototype, false).Dex, Dex);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	World->InitializeActorsForPlay(FURL());
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	FEIUnitSpawn Row;
	Row.Prototype = Prototype;
	Row.Name = TEXT("named");
	const FEIUnitStats Stats = Data->UnitStats(Prototype, false);
	Row.Template = Stats.Figure;
	Row.Texture = TEXT("default0");
	Row.Complexion = Stats.Complexion;
	Row.Side = 1;
	Row.Nid = 1000000123;  // a text key: a named unit
	AEIUnit* Named = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	Row.Nid = 4242;  // an ordinary map unit
	Row.Location.X += 2000.f;
	AEIUnit* Plain = AEIPlayGameMode::SpawnUnitIn(World, Row, false);
	if (!TestTrue(TEXT("the named and the plain unit"), Named && Plain)) return false;
	TestEqual(FString::Printf(TEXT("the named %s strikes at dex %.0f x 0.2 + 10 (before: 15)"), *Prototype, Dex),
		Named->Stats.Actions, Dex * 0.2f + 10.0f);
	TestEqual(TEXT("an unnamed one at 15"), Plain->Stats.Actions, 15.0f);
	TestTrue(TEXT("the shown rate follows"), FMath::IsNearlyEqual(Named->Actions(), Dex * 0.2f + 10.0f, 0.01f));
	return !HasAnyErrors();
}
#endif
