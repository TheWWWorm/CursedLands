// Port audit AUD-f293775: the LMP subsystem kept its availability, the multiplayer database, its texts and the merged
// map for the game instance, while a game-data folder switch replaced only the game data's own caches. A second
// installation could inherit the first one's multiplayer database or texts. They now follow the data generation.
#include "EIGameData.h"
#include "EILmp.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpDataFollowsTheFolderTest, "CursedLands.Lmp.DataFollowsTheFolder",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEILmpDataFollowsTheFolderTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				GI = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("game instance with open data"), GI && Data)) return false;
	UEILmpSubsystem* Lmp = GI->GetSubsystem<UEILmpSubsystem>();
	if (!TestNotNull(TEXT("the LMP subsystem"), Lmp)) return false;
	if (!TestFalse(TEXT("not in a network game"), Lmp->bDataOn)) return false;
	const bool bReal = Lmp->Available();

	// An answer remembered for the previous folder is asked again once another folder is open.
	Lmp->bAvailableKnown = true;
	Lmp->bAvailable = !bReal;
	Lmp->AvailableGeneration = Data->DataGeneration();
	TestEqual(TEXT("the same folder keeps the remembered answer"), Lmp->Available(), !bReal);
	++Data->Generation;  // as EnsureOpen does when another folder replaces the archives
	TestEqual(TEXT("another folder is asked again"), Lmp->Available(), bReal);

	// The multiplayer database, texts and merged map read from the previous folder are dropped.
	Lmp->FollowData(*Data);
	Lmp->LmpDatabase = std::make_shared<ei::Database>();
	Lmp->MergedMapBytes = "the previous folder's map";
	FString Error;
	TestTrue(TEXT("leaving the network data is fine"), Lmp->SwapData(false, Error));
	TestNotNull(TEXT("the same folder keeps its multiplayer database"), Lmp->LmpDatabase.get());
	++Data->Generation;
	TestTrue(TEXT("leaving the network data after a switch is fine"), Lmp->SwapData(false, Error));
	TestNull(TEXT("another folder drops the old multiplayer database"), Lmp->LmpDatabase.get());
	TestTrue(TEXT("and the old merged map"), Lmp->MergedMapBytes.empty() && !Lmp->TextsLmp && !Lmp->MainDatabase);
	return !HasAnyErrors();
}

// PAR-a0d3e0b: reopening the data drops the mouth composites and texture sources, which are keyed by texture
// unique ids the engine reuses (as ClearTextureCaches does, CL-204).
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIDataReloadDropsMouthsTest, "CursedLands.Data.ReloadDropsMouths",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext) | EAutomationTestFlags::EngineFilter)

bool FEIDataReloadDropsMouthsTest::RunTest(const FString& Parameters)
{
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
			{
				Data = Open;
				break;
			}
	if (!TestNotNull(TEXT("open game data"), Data)) return false;
	// A subsystem of its own, sharing the open data's cache: its reload replaces only its own cache, so nothing the
	// running game holds into the shared data is freed (a reload of the game's own data crashed a package run).
	UEIGameDataSubsystem* Own = NewObject<UEIGameDataSubsystem>(Data->GetGameInstance());
	Own->AddToRoot();
	ON_SCOPE_EXIT {Own->ClearTextureCaches();Own->Cache.Reset();Own->RemoveFromRoot();};
	Own->Cache = Data->Cache;
	const FString Root = Data->CampaignRoot();
	Own->Mouths.Add(TEXT("4242|mask|spec|0"), nullptr);
	Own->TextureSources.Add(4242, {});
	FString Error;
	if (!TestTrue(TEXT("the same folder reopens"), Own->EnsureOpen(Root, Error, true))) return false;
	TestTrue(TEXT("into a new cache"), Own->Cache != Data->Cache && Data->IsOpen());
	TestFalse(TEXT("the old data's mouth composites are gone (before: kept)"), Own->Mouths.Contains(TEXT("4242|mask|spec|0")));
	TestFalse(TEXT("and its texture sources"), Own->TextureSources.Contains(4242));
	return !HasAnyErrors();
}

#endif
