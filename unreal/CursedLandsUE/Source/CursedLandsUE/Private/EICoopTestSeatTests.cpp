#if WITH_DEV_AUTOMATION_TESTS
#include "EICoopTestSeat.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "UObject/UObjectGlobals.h"

// CL-661: the co-op tests' seat in every build. A guest's world reads NM_Client, a host's NM_Standalone, and the driver
// a guest's world leaves behind is collected cleanly: the first version, a demo driver with a stub server connection,
// asserted in NetConnection.cpp when the collector stopped it (pkg-amd-49d479cca ghissues-8).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEICoopTestSeatTest, "CursedLands.Coop.Architecture.TestSeatInEveryBuild",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)
bool FEICoopTestSeatTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	for (int32 Round = 0; Round < 2; ++Round)
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!TestNotNull(TEXT("an isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		TestEqual(TEXT("a world starts as the host's"), World->GetNetMode(), NM_Standalone);
		EICoopTestSeat::Set(World, NM_Client);
		TestEqual(TEXT("a guest's world is a client's"), World->GetNetMode(), NM_Client);
		EICoopTestSeat::Set(World, NM_Client);
		TestEqual(TEXT("and stays one"), World->GetNetMode(), NM_Client);
		// Round 0 goes back to the host before the world ends; round 1 ends it as the guest's.
		if (Round == 0)
		{
			EICoopTestSeat::Set(World, NM_Standalone);
			TestEqual(TEXT("the host's again"), World->GetNetMode(), NM_Standalone);
		}
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
		// The dropped stub drivers are collected now (before: a fatal assertion here or in a later test).
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
	}
	return true;
}
#endif
