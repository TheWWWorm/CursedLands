#if WITH_DEV_AUTOMATION_TESTS
#include "EIFormats_arena_terrain.h"
#include "EIMapActor.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EITraps.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
std::unique_ptr<ei::Terrain> TrapMoveTerrain()
{
	ei::Bytes Header(38, 0);
	const auto Put = [&Header](int At, uint32 Value) { for (int32 I = 0; I < 4; ++I) Header[At + I] = uint8(Value >> (8 * I)); };
	Put(0, ei::Terrain::MP_MAGIC); Put(8, 2); Put(12, 2); Put(16, 2); Put(20, 256); Put(28, 64);
	return ei::arena::courtyardHeader(std::move(Header), false);
}
ei::Mob TrapMoveMob()
{
	ei::Mob Mob;
	Mob.scriptText = "WorldScript()";
	ei::MobObject& Trap = Mob.objects.emplace_back();
	Trap.kind = "MAGIC_TRAP";
	Trap.nid = 77;
	Trap.position = {20.0f, 20.0f, 0.0f};
	return Mob;
}
}  // namespace

// Port audit AUD-ec17d65: SetCP moved a trap's script object and map record, but the trap subsystem kept the
// position it registered, so the trap woke and cast from its old place. The original reads the trap object's current
// position (0x52a4b0). The move is kept across a save and load as well.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEITrapMoveTest, "CursedLands.Campaign.Traps.MovedTrapWakesWhereItStands",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEITrapMoveTest::RunTest(const FString& Parameters)
{
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true)
		.CreateNavigation(false).CreateAISystem(false);
	UWorld* A = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	UWorld* B = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestTrue(TEXT("worlds"), A && B)) return false;
	ON_SCOPE_EXIT { A->DestroyWorld(false); B->DestroyWorld(false); };
	AEIMapActor* Map = A->SpawnActor<AEIMapActor>();
	AEIMapActor* Reloaded = B->SpawnActor<AEIMapActor>();
	UEIScriptSubsystem* Script = A->GetSubsystem<UEIScriptSubsystem>();
	UEIScriptSubsystem* Reader = B->GetSubsystem<UEIScriptSubsystem>();
	UEITrapSubsystem* Traps = UEITrapSubsystem::Get(A);
	UEITrapSubsystem* ReaderTraps = UEITrapSubsystem::Get(B);
	if (!TestTrue(TEXT("maps, scripts and traps"), Map && Reloaded && Script && Reader && Traps && ReaderTraps)) return false;

	Map->InitializeQueryFixture(TrapMoveTerrain(), TrapMoveMob(), {});
	Traps->AddFromMob(TrapMoveMob(), *TrapMoveTerrain());
	if (!TestTrue(TEXT("script started"), Script->Start(Map, {}, {}))) return false;
	// 16 m sectors: a wake of 5 m reaches only the sector it is in.
	const FVector Old(2000.0, -2000.0, 0.0), New(10000.0, -10000.0, 0.0);
	Traps->WakeAt(New, 5.0f);
	TestEqual(TEXT("before the move the trap is far from the new spot"), Traps->AwakeCount(), 0);

	TestTrue(TEXT("SetCP runs"), Script->RunSnippet(TEXT("SetCP(GetObject(77),100,100,0)")));
	Script->Tick(0.055f);
	Traps->WakeAt(Old, 5.0f);
	TestEqual(TEXT("the old spot no longer wakes the moved trap"), Traps->AwakeCount(), 0);
	Traps->WakeAt(New, 5.0f);
	TestEqual(TEXT("the new spot wakes it"), Traps->AwakeCount(), 1);

	UEISaveGame* Save = NewObject<UEISaveGame>();
	Script->SaveThreads(*Save);
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("save serialized"), UGameplayStatics::SaveGameToMemory(Save, Bytes))) return false;
	UEISaveGame* Saved = Cast<UEISaveGame>(UGameplayStatics::LoadGameFromMemory(Bytes));
	if (!TestNotNull(TEXT("save reloaded"), Saved)) return false;
	Reloaded->InitializeQueryFixture(TrapMoveTerrain(), TrapMoveMob(), {});
	ReaderTraps->AddFromMob(TrapMoveMob(), *TrapMoveTerrain());
	Reader->Start(Reloaded, {}, {});
	Reader->RestoreThreads(*Saved);
	ReaderTraps->WakeAt(Old, 5.0f);
	TestEqual(TEXT("after a load the old spot does not wake it"), ReaderTraps->AwakeCount(), 0);
	ReaderTraps->WakeAt(New, 5.0f);
	TestEqual(TEXT("after a load the new spot wakes it"), ReaderTraps->AwakeCount(), 1);
	return !HasAnyErrors();
}
#endif
