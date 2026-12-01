#if WITH_DEV_AUTOMATION_TESTS
// AUD-2446d6f: a quest overlay's objects were merged into the base map and its traps registered with the base map's
// diplomacy, so an overlay trap targeted the base's enemies of its owner. A merged trap takes its own map's matrix
// (world.gd passes the extra MOB's), as an AddMob trap does; the base map's traps keep the base's.
#include "EIFormats_arena_terrain.h"
#include "EITraps.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapSourceDiplomacyTest, "CursedLands.Campaign.Traps.OverlayKeepsItsDiplomacy",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)

bool FEITrapSourceDiplomacyTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated world"), World)) return false;
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	UEITrapSubsystem* Traps = World->GetSubsystem<UEITrapSubsystem>();
	if (!TestNotNull(TEXT("trap subsystem"), Traps)) return false;
	ei::Bytes Header(38, 0);
	auto Put = [&](int At, uint32_t Value) { for (int I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	const std::unique_ptr<ei::Terrain> Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestNotNull(TEXT("terrain"), Terrain.get())) return false;
	// The base map: owner 2 is hostile to side 1 (mask 2); the overlay's matrix: to side 5 (mask 32).
	ei::Mob Base;
	Base.diplomacy.assign(1024, 0);
	Base.diplomacy[2 * 32 + 1] = 2;
	std::vector<int32_t> Overlay(1024, 0);
	Overlay[2 * 32 + 5] = 2;
	ei::MobObject BaseTrap;
	BaseTrap.kind = "MAGIC_TRAP";
	BaseTrap.nid = 701;
	BaseTrap.player = 2;
	BaseTrap.position = {30, 30, 0};
	ei::MobObject QuestTrap = BaseTrap;
	QuestTrap.nid = 702;
	Base.objects = {BaseTrap, QuestTrap};  // the overlay's trap merged into the base map
	const std::map<uint32_t, std::vector<int32_t>> Source{{702u, Overlay}};
	Traps->AddFromMob(Base, *Terrain, &Source);
	const ei::traps::Trap* Own = Traps->Find(701);
	const ei::traps::Trap* Merged = Traps->Find(702);
	if (!TestTrue(TEXT("both traps registered"), Own && Merged)) return false;
	TestEqual(TEXT("the base map's trap keeps the base's enemies"), int64(Own->mask), int64(2));
	TestEqual(TEXT("the overlay's trap takes its own map's enemies (before: the base's, 2)"), int64(Merged->mask), int64(32));
	return !HasAnyErrors();
}
#endif
