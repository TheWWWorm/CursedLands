#if WITH_DEV_AUTOMATION_TESTS
// Port audits AUD-a690306 and AUD-4f0cc02 (session.gd merc_changed): a companion's NPC that a script has taken under
// control is hired in place (before: skipped, and a second actor spawned from the map record), and nothing is hired
// while a recruited record already holds the companion (before: a village NPC of the same name joined as a copy).
#include "EICharacterView.h"
#include "EISaveGame.h"
#include "EIFormats_arena_terrain.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIMapActor.h"
#include "EIPlayGameMode.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIHireControlledTest, "CursedLands.Campaign.Party.HireControlledMerc",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIHireControlledTest::RunTest(const FString& Parameters)
{
	UGameInstance* Game = nullptr;
	UEIGameDataSubsystem* Data = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (auto* Open = UEIGameDataSubsystem::Get(Context.World()); Open && Open->IsOpen() && Open->Game().db)
			{
				Game = Context.World()->GetGameInstance();
				Data = Open;
				break;
			}
	if (!TestTrue(TEXT("game instance with open campaign data"), Game && Data)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	auto* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("isolated campaign world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(Game);
	ON_SCOPE_EXIT
	{
		World->EndPlay(EEndPlayReason::Quit);
		World->DestroyWorld(false);
		GEngine->DestroyWorldContext(World);
	};
	const FURL URL(nullptr, TEXT("/Engine/Maps/Entry?game=/Script/CursedLandsUE.EIPlayGameMode"), TRAVEL_Absolute);
	if (!TestTrue(TEXT("campaign authority installed"), World->SetGameMode(URL))) return false;
	World->InitializeActorsForPlay(URL);
	auto* Mode = World->GetAuthGameMode<AEIPlayGameMode>();
	auto* Map = World->SpawnActor<AEIMapActor>();
	auto* Grid = UEIGridNav::Get(World);
	if (!TestTrue(TEXT("mode, map and Grid"), Mode && Map && Grid)) return false;
	Mode->Map = Map;
	Mode->CurrentZone = TEXT("gz1g");
	Mode->CurrentMap = Mode->CurrentMob = TEXT("zone1");

	ei::Bytes Header(38, 0);
	const auto Put = [&](int32 Offset, uint32 Value)
	{
		for (int32 Index = 0; Index < 4; ++Index) Header[Offset + Index] = uint8(Value >> (Index * 8));
	};
	Put(0, ei::Terrain::MP_MAGIC);
	Put(8, 2);
	Put(12, 2);
	Put(16, 2);
	Put(20, 256);
	Put(28, 64);
	auto Terrain = ei::arena::courtyardHeader(std::move(Header), false);
	if (!TestTrue(TEXT("flat terrain"), Terrain != nullptr)) return false;
	std::fill(Terrain->heights.begin(), Terrain->heights.end(), 0.0f);
	std::fill(Terrain->heightSamples.begin(), Terrain->heightSamples.end(), 0);
	Map->InitializeQueryFixture(std::move(Terrain), {}, {});
	if (!TestTrue(TEXT("campaign Grid built"), Grid->EnsureReady())) return false;

	const FEIUnitStats Look = Data->UnitStats(TEXT("Human Hero"), true);
	if (!TestTrue(TEXT("stock unit appearance"), Look.bFound && !Look.Figure.IsEmpty())) return false;
	const auto Spec = [&](const TCHAR* Name, FVector At, int32 Side)
	{
		FEIUnitSpawn S;
		S.Name = Name;
		S.Prototype = TEXT("Human Hero");
		S.Template = Look.Figure;
		S.Complexion = Look.Complexion;
		S.Location = At;
		S.Side = Side;
		return S;
	};
	AEIUnit* Hero = Mode->SpawnUnit(Spec(TEXT("Zak"), FVector(2000, -2500, 0), 0), true);
	AEIUnit* Npc = Mode->SpawnUnit(Spec(TEXT("merc1"), FVector(2300, -2500, 0), 3), false);
	if (!TestTrue(TEXT("hero and the companion's NPC"), Hero && Npc)) return false;
	Mode->Party.Add(Hero);
	Mode->Units.AddUnique(Npc);
	Npc->MobName = TEXT("merc1");
	const auto Copies = [&]
	{
		int32 N = 0;
		for (AEIUnit* U : Mode->Units)
			if (IsValid(U) && U->MobName.Equals(TEXT("merc1"), ESearchCase::IgnoreCase)) ++N;
		return N;
	};
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	if (!TestTrue(TEXT("a script takes the NPC under control"), Script && Mode->TakeUnderControl(Npc) && Npc->bScriptControlled)) return false;
	const int32 ControlledBefore = Script->NumControlled();

	TestTrue(TEXT("the hire succeeds"), Mode->HireMerc(1, 0));
	TestEqual(TEXT("the controlled NPC itself is hired"), Npc->MercNumber, 1);
	TestTrue(TEXT("and joins the party, no longer under script control"), Mode->Party.Contains(Npc) && !Npc->bScriptControlled && Npc->bPlayerUnit);
	TestEqual(TEXT("the script's controlled list lets it go"), Script->NumControlled(), ControlledBefore - 1);
	TestEqual(TEXT("no second actor was spawned"), Copies(), 1);
	// GitHub #279: the hired mercenary's camp shows no natural armour at once (the original's 0.0), though on this
	// map it keeps the prototype's until the next deployment. Both views go through one rule: the host's of its own
	// unit and any seat's of the party record.
	TestTrue(TEXT("the village unit kept its natural armour on the map"), Npc->Stats.Armour.Num() == 7 && Npc->Stats.Armour[0] > 0.0f);
	FEISavedUnit Record;
	EICharacterView::CaptureRecord(*Npc, Record);
	const FEICharacterView Views[2] = {EICharacterView::FromNative(Npc), EICharacterView::FromRecord(World, Record, 1, 1)};
	for (int32 V = 0; V < 2; ++V)
	{
		TestEqual(FString::Printf(TEXT("view %d has seven natural armour types"), V), Views[V].Stats.Armour.Num(), 7);
		for (int32 T = 0; T < Views[V].Stats.Armour.Num(); ++T)
		{
			TestEqual(FString::Printf(TEXT("view %d: the camp's natural armour of type %d after the hire"), V, T), Views[V].Stats.Armour[T], 0.0f);
		}
	}

	// A fresh village NPC of the same name while the companion is already held: no copy joins.
	AEIUnit* Fresh = Mode->SpawnUnit(Spec(TEXT("merc1"), FVector(2600, -2500, 0), 3), false);
	if (!TestNotNull(TEXT("a fresh NPC of the same name"), Fresh)) return false;
	Mode->Units.AddUnique(Fresh);
	Fresh->MobName = TEXT("merc1");
	TestFalse(TEXT("a held companion is not hired again"), Mode->HireMerc(1, 0));
	TestTrue(TEXT("the fresh NPC stays an NPC"), Fresh->MercNumber < 0 && !Mode->Party.Contains(Fresh));
	// AUD-80bea77: a companion dismissed elsewhere comes back through a fresh NPC of this village with the record he
	// was dismissed with (before: the record was discarded and the NPC kept what it carried).
	AEIUnit* Rehire = Mode->SpawnUnit(Spec(TEXT("merc2"), FVector(2900, -2500, 0), 3), false);
	if (!TestNotNull(TEXT("a fresh village NPC for merc2"), Rehire)) return false;
	Mode->Units.AddUnique(Rehire);
	Rehire->MobName = TEXT("merc2");
	FEISavedUnit Kept;
	Hero->SaveState(Kept);  // a real trained character's record
	Kept.Merc = 2;
	Kept.bDismissedMerc = true;
	Kept.TotalExperience = Rehire->TotalExperience + 4321.0f;
	Mode->DismissedMercs.Add(Kept);
	TestTrue(TEXT("the rehire succeeds"), Mode->HireMerc(2, 0));
	TestEqual(TEXT("through the fresh NPC itself"), Rehire->MercNumber, 2);
	TestEqual(TEXT("with the experience he was dismissed with (before: the NPC's own)"), Rehire->TotalExperience, Kept.TotalExperience);
	TestFalse(TEXT("his dismissed record is spent"), Mode->DismissedMercs.ContainsByPredicate([](const FEISavedUnit& P) { return P.Merc == 2; }));
	return true;
}
#endif
