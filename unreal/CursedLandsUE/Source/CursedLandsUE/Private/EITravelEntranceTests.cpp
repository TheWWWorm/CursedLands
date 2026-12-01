#if WITH_DEV_AUTOMATION_TESTS
// AUD-926b2b6: a route offer now needs the destination's deployment record for its entrance. On the shipped campaign
// map every route the walk reaches from an edge keeps its offer, apart from the original's one dormant edge
// (Cave to Mountains, gz6g:4, whose #deploy is commented out).
#include "EIGameData.h"
#include "EIFormats.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITravelEntranceTest, "CursedLands.Campaign.Travel.OffersKeepDeployedEntrances",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEITravelEntranceTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("an open campaign with its texts"), Data && Data->Game().texts)) return false;
	const ei::GameData& Game = Data->Game();
	const ei::daylight::Campaign C = ei::daylight::parseCampaign(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage));
	auto Open = [](const std::string&) { return 0.0f; };  // every edge walked through, every zone reachable
	auto Exists = [](const std::string&) { return true; };
	int32 Offers = 0, Routes = 0;
	TArray<FString> Dropped;
	for (const ei::daylight::Zone& Edge : C.zones)
	{
		if (Edge.type != "edge") continue;
		Offers += int32(ei::daylight::routeOptions(C, Edge.id, Open, Exists).size());
		for (const ei::daylight::Zone& Z : C.zones)
		{
			if (Z.type != "game") continue;
			for (const auto& R : ei::daylight::routes(C, Edge.id, Z.id, Open))
			{
				++Routes;
				if (!ei::daylight::hasDeploy(Z, R.first)) Dropped.AddUnique(FString::Printf(TEXT("%hs:%d"), Z.id.c_str(), R.first));
			}
		}
	}
	AddInfo(FString::Printf(TEXT("%d offers from %d game routes; without a deployment record: %s"), Offers, Routes,
		Dropped.IsEmpty() ? TEXT("none") : *FString::Join(Dropped, TEXT(" "))));
	TestTrue(TEXT("the routes give offers"), Offers > 0 && Routes > 0);
	for (const FString& D : Dropped)
		TestEqual(TEXT("only the dormant Cave-to-Mountains edge lacks its record"), D, FString(TEXT("gz6g:4")));
	return !HasAnyErrors();
}
#endif
