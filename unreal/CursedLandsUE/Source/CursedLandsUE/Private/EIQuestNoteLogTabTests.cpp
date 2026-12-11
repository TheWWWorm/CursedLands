#if WITH_DEV_AUTOMATION_TESTS
// AUD-6fc8677 / PAR-747bc60: game.exe 636990 adds a quest note's line to the messages page's text whichever tab the text
// window shows and draws it only while that page is shown; the dial's pulse and the sound's priority are set either
// way. AUD-6fc8677's first fix dropped the line under the Collected Items tab, so it never reached the Messages page
// (PAR-747bc60). The seat's shared FieldSeatQuestNote is run here with each tab.
#include "EIGameData.h"
#include "EIHUD.h"
#include "EIPlayerController.h"
#include "EIPlayGameState.h"
#include "EIScriptSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIQuestNoteLogTabTest, "CursedLands.Campaign.Hud.QuestNoteSkipsItemsTab",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEIQuestNoteLogTabTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* Open = Context.World(); Open && Open->GetGameInstance())
			{
				GI = Open->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("game instance"), GI)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false)
		.CreatePhysicsScene(false).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIPlayGameState* GS = World->SpawnActor<AEIPlayGameState>(Spawn);
	if (!TestNotNull(TEXT("game state"), GS)) return false;
	World->SetGameState(GS);
	AEIPlayerController* Seat = World->SpawnActor<AEIPlayerController>(Spawn);
	if (!TestNotNull(TEXT("the seat"), Seat)) return false;
	// The isolated world never initializes its actors, so the HUD is given its seat by hand (as ClientSetHUD does).
	AEIHUD* Hud = World->SpawnActor<AEIHUD>(Spawn);
	if (Hud)
	{
		Seat->MyHUD = Hud;
		Hud->PlayerOwner = Seat;
	}
	ON_SCOPE_EXIT {Seat->MyHUD = nullptr;};
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(World);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(World);
	if (!TestTrue(TEXT("HUD, script and data"), Hud && Script && Data && Data->IsOpen())) return false;

	// The log's window and tab last across zones (AEIHUD::SavedLog): put them back as they were.
	const ei::hud::MessageLog Before = Hud->MessageLog();
	ON_SCOPE_EXIT
	{
		if (Hud->MessageLog().open != Before.open || Hud->MessageLog().mode != Before.mode)
		{
			if (Hud->MessageLog().open && Hud->MessageLog().mode != Before.mode) Hud->KeyLog(Before.mode);
			if (!Hud->MessageLog().open) Hud->KeyLog(Before.mode);
			if (!Before.open) Hud->KeyLog(Before.mode);
		}
	};
	auto Show = [&](int32 Mode)
	{
		if (!Hud->MessageLog().open || Hud->MessageLog().mode != Mode) Hud->KeyLog(Mode);
	};

	Show(0);
	const int32 Messages0 = GS->Messages.Num(), Notes0 = Script->JournalNotes;
	Script->QuestSoundPending = 0;
	Seat->FieldSeatQuestNote(TEXT("string combat_get_quest"), TEXT("q0g"), -1, 1, false);
	TestEqual(TEXT("under the Messages tab the line is written"), GS->Messages.Num(), Messages0 + 1);
	TestEqual(TEXT("and the dial pulses"), Script->JournalNotes, Notes0 + 1);

	Show(1);
	TestEqual(TEXT("the Collected Items tab is shown"), Hud->MessageLog().mode, 1);
	Script->QuestSoundPending = 0;
	Seat->FieldSeatQuestNote(TEXT("string combat_complete_quest"), TEXT("q0g"), -1, 3, false);
	// PAR-747bc60: kept for the Messages page (before: dropped for good). The field log draws GS->Messages only on the
	// Messages tab, so it is not shown under Collected Items.
	TestEqual(TEXT("under the Collected Items tab the line still reaches the messages' history"), GS->Messages.Num(), Messages0 + 2);
	Show(0);
	TestEqual(TEXT("back on the Messages tab"), Hud->MessageLog().mode, 0);
	TestEqual(TEXT("and nothing more was written by switching"), GS->Messages.Num(), Messages0 + 2);
	TestEqual(TEXT("the dial still pulses"), Script->JournalNotes, Notes0 + 2);
	TestEqual(TEXT("the sound's priority is still set"), Script->QuestSoundPending, 3);
	Script->QuestSoundPending = 0;
	return !HasAnyErrors();
}
#endif
