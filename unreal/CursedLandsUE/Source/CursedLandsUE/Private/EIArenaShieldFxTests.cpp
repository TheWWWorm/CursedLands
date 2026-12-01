#if WITH_DEV_AUTOMATION_TESTS
// Arena item and alliance cues (arena_item_fx.gd), drawn by the board's notice adapter.
// AUD-676741b: a Ward or Guardian notice asked for magic code prot_all, which has no emitter, and shield_end had no
// handler. ArenaShieldFx shows the shield emitter (0x2016) for the fighter, a second shield in place of the first, and
// removes it with the shield's last point, with the break burst when it broke.
// AUD-24402ce: the other cues (Fang, Spirit, Venom, Thorn, Berserker, Hunter mark, Echo, Spirit echo, Storm) were
// dropped. ArenaItemFx draws them, one burst per cue while it emits.
#include "EIArenaState.h"
#include "EIGameData.h"
#include "EILightning.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

namespace
{
// An isolated campaign world with particles and two fighters.
struct FCueWorld
{
	UWorld* World = nullptr;
	AEIParticles* Fx = nullptr;
	FEIArenaActor Fighter, Other;
	~FCueWorld()
	{
		if (!World) return;
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	}
	bool Make(FAutomationTestBase& Test)
	{
		UGameInstance* Game = nullptr;
		UEIGameDataSubsystem* Data = nullptr;
		if (GEngine)
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
				if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen())
				{
					Game = Context.World()->GetGameInstance();
					Data = Open;
					break;
				}
		if (!Test.TestTrue(TEXT("game instance with an open campaign"), Game && Data)) return false;
		const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
			.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
		World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
		if (!Test.TestNotNull(TEXT("isolated world"), World)) return false;
		GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
		World->SetGameInstance(Game);
		const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
		if (!Test.TestTrue(TEXT("authority installed"), World->SetGameMode(URL))) return false;
		World->InitializeActorsForPlay(URL);
		auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
		if (!Test.TestNotNull(TEXT("authority"), Mode)) return false;
		Mode->Map = World->SpawnActor<AEIMapActor>();
		Fx = AEIParticles::Find(World);
		if (!Fx) Fx = World->SpawnActor<AEIParticles>();
		if (!Test.TestTrue(TEXT("map and particles"), Mode->Map && Fx)) return false;
		FEIUnitSpawn Spawn;
		Spawn.Prototype = TEXT("Human Hero");
		Spawn.Template = Data->UnitStats(Spawn.Prototype).Figure;
		Spawn.Texture = TEXT("default0");
		Spawn.Location = FVector(1000.0, -1000.0, 0.0);
		Fighter.Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
		Spawn.Location = FVector(1400.0, -1000.0, 0.0);
		Other.Unit = AEIPlayGameMode::SpawnUnitIn(World, Spawn, true);
		return Test.TestTrue(TEXT("two fighters"), Fighter.Unit.IsValid() && Other.Unit.IsValid());
	}
};
ei::arena::EffectNotice Notice(const char* Effect, double Amount = 30, bool bBroken = false) {return {Effect, 1, 2, Amount, bBroken};}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaShieldFxTest, "CursedLands.Arena.ShieldFxEndsWithShield",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaShieldFxTest::RunTest(const FString& Parameters)
{
	FCueWorld W;
	if (!W.Make(*this)) return false;
	AEIParticles* Fx = W.Fx;
	const int32 Ward = ArenaShieldFx(*Fx, W.Fighter, Notice("ward"));
	const int32 OtherWard = ArenaShieldFx(*Fx, W.Other, Notice("guardian"));
	if (!TestTrue(TEXT("a shield shows (before: prot_all drew nothing)"), Ward != 0 && Fx->HasEffect(Ward) && Fx->HasEffect(OtherWard))) return false;
	const int32 Guardian = ArenaShieldFx(*Fx, W.Fighter, Notice("guardian"));
	TestTrue(TEXT("a stronger shield replaces the first emitter"), Guardian != Ward && Fx->HasEffect(Guardian) && !Fx->HasEffect(Ward));
	TestEqual(TEXT("another notice leaves it"), ArenaShieldFx(*Fx, W.Fighter, Notice("venom")), Guardian);
	const int32 BeforeEnd = Fx->LastEffectId();
	TestEqual(TEXT("shield_end removes it"), ArenaShieldFx(*Fx, W.Fighter, Notice("shield_end")), 0);
	TestFalse(TEXT("at once, not after its five seconds"), Fx->HasEffect(Guardian));
	TestTrue(TEXT("a shield that ran out plays no break"), Fx->LastEffectId() <= BeforeEnd);  // ids only grow
	TestTrue(TEXT("another fighter's shield stays"), Fx->HasEffect(OtherWard));
	ArenaShieldFx(*Fx, W.Other, Notice("shield_end", 0, true));
	TestFalse(TEXT("a broken shield goes too"), Fx->HasEffect(OtherWard));
	TestTrue(TEXT("with its break burst"), Fx->LastEffectId() > BeforeEnd && Fx->HasEffect(Fx->LastEffectId()));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIArenaItemCuesTest, "CursedLands.Arena.ItemCuesShow",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIArenaItemCuesTest::RunTest(const FString& Parameters)
{
	FCueWorld W;
	if (!W.Make(*this)) return false;
	AEIParticles* Fx = W.Fx;
	for (const char* Cue : {"venom", "thorn", "berserker", "marked", "echo", "fang"})
	{
		const int32 Id = ArenaItemFx(*Fx, W.Fighter, &W.Other, Notice(Cue));
		TestTrue(FString::Printf(TEXT("%hs shows (before: dropped)"), Cue), Id != 0 && Fx->HasEffect(Id));
	}
	TestEqual(TEXT("a cue still emitting is not stacked"), ArenaItemFx(*Fx, W.Fighter, &W.Other, Notice("venom")), 0);
	TestEqual(TEXT("Spirit's heal is the same cue as Fang's"), ArenaItemFx(*Fx, W.Fighter, &W.Other, Notice("spirit")), 0);
	TestTrue(TEXT("Spirit heals with its burst"), ArenaItemFx(*Fx, W.Other, &W.Fighter, Notice("spirit")) != 0);
	TestTrue(TEXT("another fighter's cue is its own"), ArenaItemFx(*Fx, W.Other, &W.Fighter, Notice("venom")) != 0);
	FEIArenaActor Fresh;  // no cue running yet
	Fresh.Unit = W.Other.Unit;
	TestEqual(TEXT("a heal of nothing shows nothing"), ArenaItemFx(*Fx, Fresh, nullptr, Notice("fang", 0)), 0);
	TestTrue(TEXT("a heal of something does"), ArenaItemFx(*Fx, Fresh, nullptr, Notice("fang", 12)) != 0);
	const int32 Flash = ArenaItemFx(*Fx, W.Other, nullptr, Notice("spirit_echo"));
	TestTrue(TEXT("the spirit echo's flash"), Flash != 0 && Fx->HasEffect(Flash));
	const int32 Bolt = ArenaItemFx(*Fx, W.Fighter, &W.Other, Notice("storm"));
	AEILightning* Bolts = AEILightning::Get(W.World);
	TestTrue(TEXT("the storm's bolt from its source"), Bolt != 0 && Bolts && Bolts->Has(Bolt));
	TestEqual(TEXT("no source, no bolt"), ArenaItemFx(*Fx, W.Fighter, nullptr, Notice("storm")), 0);
	TestEqual(TEXT("a shield notice is ArenaShieldFx's"), ArenaItemFx(*Fx, W.Fighter, &W.Other, Notice("ward")), 0);
	return !HasAnyErrors();
}
#endif
