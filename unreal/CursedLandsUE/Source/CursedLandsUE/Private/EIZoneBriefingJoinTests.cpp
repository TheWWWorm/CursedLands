#if WITH_DEV_AUTOMATION_TESTS
// PAR-dffd762: the port polled the zone's briefings (b.<zone>.<id> == 1) every half second for the whole visit, so a
// second one, or one a script raised mid-visit, played half a second later. game.exe 602c90 (ei-rebuild
// BriefingScreen::UnitJoined) checks them only when the party joins the zone: on arrival, on a load and when a
// trader's camp closes. One raised later waits for the next join.
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIZoneBriefingJoinTest, "CursedLands.Campaign.Talk.ZoneBriefingWaitsForJoin",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIZoneBriefingJoinTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AEIMapActor* Map = World->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = World->GetSubsystem<UEIScriptSubsystem>();
	UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(World);
	UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(World);
	if (!TestTrue(TEXT("map, script, briefings and daylight"), Map && Script && Briefings && Daylight)) return false;
	Daylight->Zone.type = "brief";
	Daylight->Zone.id = "tz";
	ei::Bytes Header(38, 0);
	auto Put = [&Header](int At, uint32 Value)
	{
		for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
	if (!TestTrue(TEXT("the script runs"), Script->Start(Map, {}, {}))) return false;
	for (int32 I = 0; I < 12; ++I) Script->TickAuthority(0.06f);
	if (!TestTrue(TEXT("the zone's opening passes are done"), Script->PassesRun() >= 6)) return false;

	// Two briefings are raised before the party arrives. The test world has no texts, so each conversation is
	// finished here (Complete, as at its last phrase).
	Script->SetVar("b.tz.a", 1.0f);
	Script->SetVar("b.tz.b", 1.0f);
	for (int32 I = 0; I < 4; ++I) Briefings->Tick(0.6f);
	TestEqual(TEXT("the arrival plays the first briefing"), Briefings->ZoneStarted, 1);
	Briefings->Complete(TEXT("b.tz.a"));
	TestEqual(TEXT("the first one is done"), Script->Var("b.tz.a"), 2.0f);
	for (int32 I = 0; I < 10; ++I) Briefings->Tick(0.6f);
	TestEqual(TEXT("the second waits for the next join (before: it played half a second later)"), Briefings->ZoneStarted, 1);
	// A briefing raised mid-visit waits too.
	Script->SetVar("b.tz.c", 1.0f);
	for (int32 I = 0; I < 10; ++I) Briefings->Tick(0.6f);
	TestEqual(TEXT("nothing more plays while the party stays"), Briefings->ZoneStarted, 1);
	// The party joins again (a trader's camp closes): the next one plays, once.
	Briefings->PartyJoined();
	for (int32 I = 0; I < 10; ++I) Briefings->Tick(0.6f);
	TestEqual(TEXT("the next join plays the next briefing, once"), Briefings->ZoneStarted, 2);
	Briefings->Complete(TEXT("b.tz.b"));
	TestEqual(TEXT("it was the second"), Script->Var("b.tz.b"), 2.0f);
	TestEqual(TEXT("the third still waits"), Script->Var("b.tz.c"), 1.0f);
	return !HasAnyErrors();
}
#endif
