#if WITH_DEV_AUTOMATION_TESTS
// GitHub #319 part 2: a casting unit was seen x1.5 for every spell. game.exe (0x5536b0) raises a caster's visibility
// only while it casts a spell whose prototype is not school 1 (type_id 1, the senses), the same test 54ee10 uses to
// skip the cast's noise. A senses cast now leaves the caster's visibility as it was, also after a load mid-cast.
#include "EIFormats.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIPlayGameMode.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEISenseCastVisibilityTest, "CursedLands.Campaign.AI.SenseCastNotSeen",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEISenseCastVisibilityTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("the original data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign mode"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);

	const ei::Database& Db = *Data->Game().db;
	const auto TypeOf = [&](const char* Code)
	{
		const auto S = ei::spells::parse(Db, Code);
		return S.proto ? int(ei::Database::number(*S.proto, "type_id", 0)) : -1;
	};
	const char* Sense = nullptr;
	for (const char* Code : {"eagle_sight", "invisibility", "vision", "clairvoyence", "detect_life", "fear", "blindness"})
		if (TypeOf(Code) == 1) { Sense = Code; break; }
	if (!TestTrue(TEXT("a senses spell and a fireball"), Sense && TypeOf("fireball") >= 0 && TypeOf("fireball") != 1)) return false;
	AddInfo(FString::Printf(TEXT("senses spell: %hs"), Sense));

	const FEIUnitStats Stats = Data->UnitStats(TEXT("Human Hero"), true);
	FEIUnitSpawn Row;
	Row.Prototype = TEXT("Human Hero");
	Row.Name = TEXT("caster");
	Row.Template = Stats.Figure;
	Row.Complexion = Stats.Complexion;
	AEIUnit* Caster = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	Row.Location.X += 3000.0f;
	AEIUnit* Loaded = AEIPlayGameMode::SpawnUnitIn(World, Row, true);
	if (!TestTrue(TEXT("two heroes with figures"), Caster && Loaded && Caster->Figure && Loaded->Figure)) return false;
	const float Standing = Caster->VisFactor();
	TestTrue(TEXT("seen x1 standing"), FMath::IsNearlyEqual(Standing, 1.0f));

	// The cast order plays the clip with castNoticed of its spell (AEIUnitAI::CastTick).
	int32 Frames = -1, Hit = -1;
	const float FireLen = Caster->PlayCast(Frames, Hit, ei::spells::castNoticed(ei::spells::parse(Db, "fireball")));
	if (!TestTrue(TEXT("a cast clip"), FireLen > 0.0f && Caster->ShownCasting())) return false;
	TestTrue(FString::Printf(TEXT("a fireball's caster is seen x1.5 (%.2f)"), Caster->VisFactor()),
		FMath::IsNearlyEqual(Caster->VisFactor(), 1.5f));

	Caster->PlayCast(Frames, Hit, ei::spells::castNoticed(ei::spells::parse(Db, Sense)));
	TestTrue(TEXT("casting again"), Caster->ShownCasting());
	// Before: x1.5 for every school.
	TestTrue(FString::Printf(TEXT("a senses caster is seen as before (%.2f)"), Caster->VisFactor()),
		FMath::IsNearlyEqual(Caster->VisFactor(), 1.0f));

	// A load mid-cast keeps it so.
	FEISavedUnit Record;
	Caster->SaveState(Record);
	Loaded->RestoreState(Record);
	// The unit's AI restores its action phase (AEIUnitAI, as the cast-hold reload tests do).
	Loaded->RestoreActionPhase(Record.PhaseLock, Record.PhaseClip, Record.PhaseKind, Record.PhaseCrossFrom, Record.PhaseClipTime,
		Record.PhaseClipRate);
	TestTrue(TEXT("the load is still casting"), Loaded->ShownCasting());
	TestTrue(FString::Printf(TEXT("and not seen x1.5 (%.2f)"), Loaded->VisFactor()), FMath::IsNearlyEqual(Loaded->VisFactor(), 1.0f));
	return !HasAnyErrors();
}
#endif
