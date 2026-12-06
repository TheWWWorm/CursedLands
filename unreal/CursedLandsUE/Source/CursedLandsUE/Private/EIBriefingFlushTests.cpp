#if WITH_DEV_AUTOMATION_TESTS
// ACC-2823a03: the original completes a briefing by loading "GSSetVar(p, key, 2) #OnBriefingComplete(p, key)" as a
// world script and, in a base zone, runs five script ticks at once (ei-rebuild world_quests.cpp QueueBriefingScript).
// The port fired the handler and left it to the normal ticks, about 275 ms later. Here a handler sets a variable: in a
// village it is set when Complete returns; in the field it waits for the next script tick, as in the original.
#include "EIBriefings.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EIScriptSubsystem.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIBriefingFlushTest, "CursedLands.Campaign.Talk.BaseZoneBriefingFlush",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEIBriefingFlushTest::RunTest(const FString& Parameters)
{
	for (const bool bVillage : {true, false})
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
		Daylight->Zone.type = bVillage ? "brief" : "game";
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
		Mob.scriptText = "DeclareScript #OnBriefingComplete ( p : float, k : string ) "
			"Script #OnBriefingComplete ( if ( IsEqualString( k, \"b.elder.brief\" ) ) then ( GSSetVar( 0, \"handled\", 1 ) ) ) "
			"WorldScript()";
		Map->InitializeQueryFixture(ei::arena::courtyardHeader(std::move(Header), false), Mob, {});
		if (!TestTrue(TEXT("the script runs"), Script->Start(Map, {}, {}))) return false;
		Script->TickAuthority(0.06f);  // started
		const FString Where = bVillage ? TEXT("village: ") : TEXT("field: ");
		Briefings->Complete(TEXT("b.elder.brief"));
		TestEqual(Where + TEXT("the briefing's variable"), Script->Var("b.elder.brief"), 2.0f);
		if (bVillage)
		{
			TestEqual(TEXT("village: the handler has run when Complete returns (before: on a later tick)"), Script->Var("handled"), 1.0f);
			TestEqual(TEXT("village: five ticks at once"), Script->FlushedTicks, 5);
		}
		else
		{
			TestEqual(TEXT("field: no ticks at once"), Script->FlushedTicks, 0);
			for (int32 I = 0; I < 10 && Script->Var("handled") == 0.0f; ++I) Script->TickAuthority(0.06f);
			TestEqual(TEXT("field: the handler runs on the next ticks"), Script->Var("handled"), 1.0f);
		}
	}
	return !HasAnyErrors();
}
#endif
