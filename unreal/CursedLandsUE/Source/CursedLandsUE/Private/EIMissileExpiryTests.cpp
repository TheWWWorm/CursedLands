// ACC-8375b38: a homing missile (arrow, rick_magic, acid_ray) that never reaches its target. The original gives the
// missile a counter of 150 at the cast (0x67f830); each update (0x681b70) tests the arrival first, else counts down and
// ends the missile once the counter was already below zero (state 3; 0x67e690 only releases its objects). So on its
// 152nd update a missile chasing a unit that keeps running is gone, with no damage, splash, end sound or hit light.
// The port landed it on its 400th tick and dealt the damage. Gameplay (ImpactTick), the flight visual (FlightTick)
// and the sound (SoundMoverTick) all follow ei::spells::missileExpired, the one rule every seat runs.
#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMissileExpiryTest, "CursedLands.Campaign.Spells.MissileExpiresUnarrived",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIMissileExpiryTest::RunTest(const FString& Parameters)
{
	constexpr float StepCm = ei::spells::MissileStep * 100.0f;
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
	const auto Arrow = ei::spells::parse(*Db, "arrow");
	if (!TestTrue(TEXT("stock damaging arrow"), Arrow.proto && Arrow.effect > 1.0)) return false;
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
	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestTrue(TEXT("particles and spells"), Fx && Spells)) return false;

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
		Unit->Stats.Armour.Init(0.0f, 7);
		Unit->Stats.Intel = 25.0f;
		return Unit;
	};

	double LaneY = 0.0;
	// bRuns: the target steps away at the missile's own speed before every tick, so the missile never closes in.
	const auto Check = [&](const FString& Label, bool bRuns)
	{
		const FVector From(0.0, LaneY, 200.0);
		LaneY += 20000.0;
		AEIUnit* Caster = Spawn(From, true);
		AEIUnit* Target = Spawn(From + FVector(StepCm * 6.0, 0.0, 0.0), false);
		if (!TestTrue(Label + TEXT(" units"), Caster && Target)) return;
		const int32 Hits = Spells->Hits, Struck = Spells->MissileHits, Expired = Spells->MissilesExpired;
		const int32 Landed = Spells->FxFlightsLanded, FlightsGone = Spells->FxFlightsExpired, LightsHit = Spells->LightsHit;
		const int32 Ends = Spells->SoundEnds, LoopsGone = Spells->SoundMissilesExpired, Loops = Spells->SoundLoops;
		const int32 Flights = Spells->FxFlights;
		Spells->Apply(Caster, TEXT("arrow"), Target, Target->GetActorLocation());
		TestEqual(Label + TEXT(" one missile flies"), Spells->RunningCount(), 1);
		TestEqual(Label + TEXT(" its sound loop follows it"), Spells->SoundLoops, Loops + 1);
		if (Spells->FxFlights == Flights)
		{
			// No cast point in this bare world: the flight visual FlightTick moves, as CastFx makes it.
			UEISpellSubsystem::FFlight& F = Spells->Flights.AddDefaulted_GetRef();
			F.Id = Fx->SpawnScript(0x2011, EIUnreal::ToEI(From + FVector(0.0, 0.0, 100.0)), 1.0f, true);
			F.Code = TEXT("arrow");
			F.Target = Target;
			F.Pos = EIUnreal::ToEI(From + FVector(0.0, 0.0, 100.0));
			F.To = EIUnreal::ToEI(Target->GetActorLocation());
			F.Clearance = 0.0f;
			++Spells->FxFlights;
		}
		int32 GoneAt = -1, FlightGoneAt = -1, SoundGoneAt = -1, LandedAt = -1;
		for (int32 Tick = 1; Tick <= 420 && (Spells->RunningCount() > 0 || Spells->Flights.Num() > 0 || Spells->SoundMovers.Num() > 0); ++Tick)
		{
			if (bRuns) Target->SetActorLocation(Target->GetActorLocation() + FVector(StepCm, 0.0, 0.0));
			Spells->Tick(ei::play::LogicTick);
			if (GoneAt < 0 && Spells->MissilesExpired > Expired) GoneAt = Tick;
			if (LandedAt < 0 && Spells->Hits > Hits) LandedAt = Tick;
			if (FlightGoneAt < 0 && Spells->FxFlightsExpired > FlightsGone) FlightGoneAt = Tick;
			if (SoundGoneAt < 0 && Spells->SoundMissilesExpired > LoopsGone) SoundGoneAt = Tick;
		}
		AddInfo(FString::Printf(TEXT("%s: gameplay ends at %d, lands at %d, flight visual ends at %d, sound ends at %d"),
			*Label, GoneAt, LandedAt, FlightGoneAt, SoundGoneAt));
		TestEqual(Label + TEXT(" nothing left flying"), Spells->RunningCount() + Spells->Flights.Num() + Spells->SoundMovers.Num(), 0);
		if (bRuns)
		{
			TestEqual(Label + TEXT(": gone on its 152nd update, as the original's counter of 150"), GoneAt, ei::spells::MissileUpdates);
			TestEqual(Label + TEXT(": no damage"), Spells->Hits - Hits, 0);
			TestEqual(Label + TEXT(": the target is untouched"), Target->HP, 100.0f);
			TestEqual(Label + TEXT(": not counted as struck"), Spells->MissileHits - Struck, 0);
			TestEqual(Label + TEXT(": its flight visual ends with it, no hit star"), FlightGoneAt, ei::spells::MissileUpdates);
			TestEqual(Label + TEXT(": no flight landed"), Spells->FxFlightsLanded - Landed, 0);
			TestEqual(Label + TEXT(": no hit light"), Spells->LightsHit - LightsHit, 0);
			TestEqual(Label + TEXT(": its sound loop stops with it"), SoundGoneAt, ei::spells::MissileUpdates);
			TestEqual(Label + TEXT(": no end sound"), Spells->SoundEnds - Ends, 0);
		}
		else
		{
			TestTrue(Label + TEXT(": lands within a few steps"), LandedAt > 0 && LandedAt < 10);
			TestEqual(Label + TEXT(": one damage event"), Spells->Hits - Hits, 1);
			TestEqual(Label + TEXT(": struck"), Spells->MissileHits - Struck, 1);
			TestEqual(Label + TEXT(": nothing expired"), Spells->MissilesExpired - Expired, 0);
			TestEqual(Label + TEXT(": the flight visual landed"), Spells->FxFlightsLanded - Landed, 1);
			TestEqual(Label + TEXT(": no flight visual expired"), Spells->FxFlightsExpired - FlightsGone, 0);
			TestEqual(Label + TEXT(": the end sound plays"), Spells->SoundEnds - Ends, 1);
			TestEqual(Label + TEXT(": no sound loop expired"), Spells->SoundMissilesExpired - LoopsGone, 0);
		}
	};
	Check(TEXT("a target that keeps running"), true);
	Check(TEXT("a target that stands (control)"), false);
	return !HasAnyErrors();
}
#endif
