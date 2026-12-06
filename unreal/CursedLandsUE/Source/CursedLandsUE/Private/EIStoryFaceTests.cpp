#if WITH_DEV_AUTOMATION_TESTS
// GitHub #311: a network character is an original character (its prototype is that NPC's row), and the zone's own
// NPC of that prototype stood beside it with the same face. The authority gives that NPC the race's plain face
// (EILmp::PlainStoryFaces, ei::lmp::plainStoryFace) while a player's hero has its prototype; it keeps its ids, script
// name, stats and gear. The unit's view carries the choice, so a guest's replica draws the same plain face through
// the same gear plan, and the portrait follows.
#include "EICoopReplica.h"
#include "EICoopViewWire.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIStoryFacePlainTest, "CursedLands.Coop.Lmp.StoryNpcPlainFace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIStoryFacePlainTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance()) { GI = W->GetGameInstance(); break; }
	if (!TestNotNull(TEXT("a game instance"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	if (!TestTrue(TEXT("the original data"), Data && Data->IsOpen() && Data->Game().db)) return false;
	// An original human character of each sex whose own skin is not the plain one (MpCharacter.faces' rows).
	const ei::Database& Db = *Data->Game().db;
	const auto Pick = [&](const char* Mask, int Plain)
	{
		for (const ei::DbRow& Npc : Db.table("npcs"))
		{
			const std::string Name = ei::Database::text(Npc, "name");
			const ei::DbRow* Proto = Db.find("monster_prototypes", Name);
			const ei::DbRow* Race = Proto ? Db.find("race_models", ei::Database::text(*Proto, "base_race")) : nullptr;
			if (!Race || FString(UTF8_TO_TCHAR(ei::Database::text(*Race, "mask").c_str())).ToLower() != Mask) continue;
			const FString Wide = UTF8_TO_TCHAR(Name.c_str());
			if (Wide.Equals(TEXT("Human Hero"), ESearchCase::IgnoreCase) || int(ei::Database::number(*Proto, "skin", 0)) == Plain) continue;
			if (Data->UnitStats(Wide).bFound) return Wide;
		}
		return FString();
	};
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(true);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("an isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT { GEngine->DestroyWorldContext(World); World->DestroyWorld(false); };

	for (const auto& [Mask, Plain] : {std::make_pair(TEXT("unhuma"), 7), std::make_pair(TEXT("unhufe"), 15)})
	{
		const FString Proto = Pick(TCHAR_TO_UTF8(Mask), Plain);
		if (!TestFalse(*FString::Printf(TEXT("%s: an original character to play"), Mask), Proto.IsEmpty())) continue;
		const FEIUnitStats Stats = Data->UnitStats(Proto);
		const auto Make = [&](bool bPlayer, const TCHAR* MobName)
		{
			AEIUnit* U = World->SpawnActor<AEIUnit>();
			if (!U) return U;
			U->bPlayerUnit = bPlayer;
			U->Prototype = Proto;
			U->MobName = MobName;
			U->ApplyStats(Stats);
			FEIUnitSpawn Look;
			Look.Prototype = Proto;
			Look.Template = Stats.Figure;
			Look.Complexion = Stats.Complexion;
			return U->SetupGear(Look) ? U : nullptr;
		};
		AEIUnit* Hero = Make(true, TEXT("player"));
		AEIUnit* Npc = Make(false, TEXT("storynpc"));
		if (!TestTrue(*(Proto + TEXT(": the hero and the zone's NPC")), Hero && Npc)) continue;
		const FString StoryFace = Npc->Figure->PortraitTexture;
		// Before: the NPC wore the hero's face.
		TestEqual(*(Proto + TEXT(": the same face before")), StoryFace, Hero->Figure->PortraitTexture);

		TestTrue(*(Proto + TEXT(": the authority changes the NPC")), EILmp::PlainStoryFaces(World) >= 1);
		TestEqual(*(Proto + TEXT(": its skin is the plain one")), Npc->SpawnRecord.Skin, int32(ei::gear::PlainSkin));
		const FString PlainFace = Npc->Figure->PortraitTexture;
		TestNotEqual(*(Proto + TEXT(": the NPC's face is not the hero's")), PlainFace, Hero->Figure->PortraitTexture);
		TestTrue(*(Proto + TEXT(": the plain face is the race's ") + FString::FromInt(Plain) + TEXT(": ") + PlainFace),
			PlainFace.EndsWith(FString::Printf(TEXT("%02d"), Plain)));
		TestEqual(*(Proto + TEXT(": the hero keeps its face")), Hero->Figure->PortraitTexture, StoryFace);
		TestEqual(*(Proto + TEXT(": the NPC keeps its script name")), Npc->MobName, FString(TEXT("storynpc")));
		TestEqual(*(Proto + TEXT(": and its prototype")), Npc->SpawnRecord.Prototype, Proto);
		// A rebuild (gear, effects) keeps it.
		Npc->RebuildFigure(false);
		TestEqual(*(Proto + TEXT(": a rebuild keeps the plain face")), Npc->Figure->PortraitTexture, PlainFace);
		TestEqual(*(Proto + TEXT(": a second pass changes nothing")), EILmp::PlainStoryFaces(World), 0);

		// A guest: the unit's view carries the choice and its replica draws the same face through the same plan.
		const FEICoopViewMetadata Wire = EICoopViewWire::Capture(*Npc, 7, 0);
		TestEqual(*(Proto + TEXT(": the view carries the skin")), Wire.Look.Skin, int32(ei::gear::PlainSkin));
		const ei::coopview::Metadata Read = EICoopViewWire::Decode(Wire, 1);
		TestEqual(*(Proto + TEXT(": decoded")), Read.appearance.skin, ei::gear::PlainSkin);
		AEICoopReplica* Replica = World->SpawnActor<AEICoopReplica>();
		UEIFigureComponent* Shown = Replica ? Replica->PrepareFigure(Wire.Look) : nullptr;
		if (TestNotNull(*(Proto + TEXT(": the guest's figure")), Shown))
			TestEqual(*(Proto + TEXT(": the guest sees the plain face")), Shown->PortraitTexture, PlainFace);

		// Nobody plays it any more: its own face comes back.
		Hero->Destroy();
		TestTrue(*(Proto + TEXT(": the NPC gets its face back")), EILmp::PlainStoryFaces(World) >= 1);
		TestEqual(*(Proto + TEXT(": its own face")), Npc->Figure->PortraitTexture, StoryFace);
		Npc->Destroy();
		if (Replica) Replica->Destroy();
	}
	return !HasAnyErrors();
}
#endif
