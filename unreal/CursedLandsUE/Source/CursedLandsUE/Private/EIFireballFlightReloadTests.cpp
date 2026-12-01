#if WITH_DEV_AUTOMATION_TESTS
#include "EIGameData.h"
#include "EIOptions.h"
#include "EIParticles.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

// Port audit AUD-c3395c1: a fireball's area saved its countdown and impact point but not its flame, so a load put the
// flame at the impact point at once and left it there for the rest of the flight, without its moving light. The
// save now keeps where the flame is and its clearance, and the replay flies it on from there at the level step
// (session.gd keeps the launch and age and particle_system.gd replays the flight by its age).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIFireballFlightReloadTest, "CursedLands.Campaign.Spells.FireballFlightReload",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIFireballFlightReloadTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Existing = Context.World(); Existing && Existing->GetGameInstance()) { GI = Existing->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("loaded native game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("original data is open"), Data && Data->IsOpen() && Data->Game().db)) return false;
	const ei::spells::Spell Fireball = ei::spells::parse(*Data->Game().db, "fireball");
	if (!TestTrue(TEXT("stock Fireball"), Fireball.proto != nullptr)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { World->DestroyWorld(false); GEngine->DestroyWorldContext(World); };
	AEIParticles* Fx = World->SpawnActor<AEIParticles>();
	UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World);
	if (!TestTrue(TEXT("particles and spells"), Fx && Spells)) return false;

	// A live fireball over 12 m of level ground (no map: the ground is at 0), launched from 1.5 m up.
	const float Range = Fireball.speed > 0.0 ? float(Fireball.speed) : 5.0f;
	const ei::Vec3 Start{0.0f, 0.0f, 1.5f}, To{12.0f, 0.0f, 1.0f};
	const int32 N = ei::spells::fireballTicks(12.0f, Range);
	if (!TestTrue(TEXT("a flight long enough to save midway"), N >= 4)) return false;
	UEISpellSubsystem::FFlight& Live = Spells->Flights.AddDefaulted_GetRef();
	Live.Id = Fx->SpawnScript(0x2000, Start, 0.3f, true);
	Live.bFireball = true;
	Live.Code = TEXT("fireball");
	Live.Pos = Start;
	Live.To = To;
	Live.Speed = ei::spells::fireballSpeed(12.0f, 0.0f, Range);
	Live.Clearance = ei::spells::launchClearance(Start.z, 0.0f);
	Live.Impact = N;
	const int32 LiveId = Live.Id;
	UEISpellSubsystem::FArea& Area = Spells->Areas.AddDefaulted_GetRef();
	Area.Spell = TEXT("fireball");
	Area.Point = FVector(1200.0, 0.0, 0.0);
	Area.Ticks = N;

	const int32 Half = N / 2;
	for (int32 I = 0; I < Half; ++I)
	{
		Spells->FlightTick();
		--Spells->Areas[0].Ticks;  // ImpactTick's countdown, without its strike
	}
	const auto FindFlight = [Spells](int32 Id) { return Spells->Flights.FindByPredicate([Id](const UEISpellSubsystem::FFlight& F) { return F.Id == Id; }); };
	const UEISpellSubsystem::FFlight* Midway = FindFlight(LiveId);
	if (!TestNotNull(TEXT("the live flame is still flying"), Midway)) return false;
	TestTrue(TEXT("and has left the launch point"), Midway->Pos.x > 1.0f && Midway->Pos.x < 11.0f);

	TArray<FEISavedSpell> Out;
	Spells->SaveRunning(Out, [](const AEIUnit*) { return int32(INDEX_NONE); });
	const FEISavedSpell* Saved = Out.FindByPredicate([](const FEISavedSpell& S) { return S.Kind == 1; });
	if (!TestNotNull(TEXT("an area row"), Saved)) return false;
	TestTrue(TEXT("the row keeps where the flame is"),
		Saved->Pos.Equals(FVector(Midway->Pos.x * 100.0f, -Midway->Pos.y * 100.0f, Midway->Pos.z * 100.0f), 0.1));
	TestEqual(TEXT("and its clearance"), Saved->FlightClearance, Midway->Clearance);

	// The replay flies on from there and lands with the uninterrupted flame, on the same tick.
	const int32 Before = Spells->Flights.Num();
	Spells->ReplayRunningFx(*Saved, nullptr, nullptr);
	if (!TestEqual(TEXT("one replayed flame"), Spells->Flights.Num(), Before + 1)) return false;
	const int32 ReplayId = Spells->Flights.Last().Id;
	if (!TestTrue(TEXT("the replayed flame has its own effect"), ReplayId != 0 && ReplayId != LiveId)) return false;
	TestTrue(TEXT("its first frame is where the save left it"), FindFlight(ReplayId)->Pos.x > 1.0f && FindFlight(ReplayId)->Pos.x < 11.0f);
	for (int32 Tick = Half; Tick < N + 1; ++Tick)
	{
		const UEISpellSubsystem::FFlight* A = FindFlight(LiveId);
		const UEISpellSubsystem::FFlight* B = FindFlight(ReplayId);
		if (!TestEqual(FString::Printf(TEXT("both flames fly or both have landed at tick %d"), Tick), A != nullptr, B != nullptr)) break;
		if (!A) break;
		TestTrue(FString::Printf(TEXT("the same place at tick %d"), Tick),
			FMath::Abs(A->Pos.x - B->Pos.x) < 1e-3f && FMath::Abs(A->Pos.y - B->Pos.y) < 1e-3f && FMath::Abs(A->Pos.z - B->Pos.z) < 1e-3f);
		Spells->FlightTick();
	}
	TestTrue(TEXT("both have landed"), !FindFlight(LiveId) && !FindFlight(ReplayId));

	// An older save has no flame place: the flame waits at the point, as before.
	FEISavedSpell Older = *Saved;
	Older.Pos = FVector::ZeroVector;
	Older.FlightClearance = -1.0f;
	Spells->ReplayRunningFx(Older, nullptr, nullptr);
	TestTrue(TEXT("an older save's flame is at the point"), Spells->Flights.Num() > 0 && FMath::Abs(Spells->Flights.Last().Pos.x - 12.0f) < 1e-3f);

	// AUD-4d464c9: a replayed missile spell gets the moving light its live flight carries.
	const int32 OldFirelight = EIOptions::Get("gfx_firelight");
	ON_SCOPE_EXIT { EIOptions::Set("gfx_firelight", OldFirelight); };
	EIOptions::Set("gfx_firelight", 1);
	bool bMissileChecked = false;
	for (const char* Name : {"arrow", "magic arrow", "magic_arrow", "rick_magic", "acid_ray", "acid ray"})
	{
		const ei::spells::Spell Missile = ei::spells::parse(*Data->Game().db, Name);
		if (!Missile.proto || ei::spells::delivery(Missile.code) != ei::spells::Delivery::Missile || !ei::spells::spellLight(Missile).on()) continue;
		FEISavedSpell Row;
		Row.Kind = 2;
		Row.Spell = UTF8_TO_TCHAR(Name);
		Row.Pos = FVector(0.0, 0.0, 150.0);
		Row.Point = FVector(800.0, 0.0, 0.0);
		Row.Ticks = 3;
		const int32 Lit = Spells->LightsFlight;
		Spells->ReplayRunningFx(Row, nullptr, nullptr);
		if (!TestTrue(FString::Printf(TEXT("%hs is replayed"), Name), Spells->Flights.Num() > 0 && !Spells->Flights.Last().bFireball)) break;
		TestTrue(FString::Printf(TEXT("the replayed %hs flies with its light (before: dark)"), Name),
			Spells->Flights.Last().LightKey != 0 && Spells->LightsFlight == Lit + 1);
		bMissileChecked = true;
		break;
	}
	TestTrue(TEXT("a stock missile spell with a light was replayed"), bMissileChecked);
	return !HasAnyErrors();
}
#endif
