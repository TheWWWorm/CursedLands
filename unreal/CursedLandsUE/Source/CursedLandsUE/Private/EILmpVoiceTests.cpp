#if WITH_DEV_AUTOMATION_TESTS
// Port audit AUD-5a0db2b: the LMP character editor stores a voice apart from the face, and the JSON keeps it, but the
// deployed record carried only the prototype, so acknowledgements and animation voices spoke with the face's own
// voice. The voice now goes with the record (FEISavedUnit / FEIUnitSpawn::Voice) through ApplyCharacterRecord and
// every SaveState, and the host's view carries it to a guest's replica (Appearance::voice); both voice families on
// both seats read one rule (ei::unitview::voicePrototype).
#include "EICoopSessionPlayerController.h"
#include "EICoopViewWire.h"
#include "EIGameData.h"
#include "EILmp.h"
#include "EISaveGame.h"
#include "EIUnit.h"
#include "EIUnitView.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpVoiceDeployedTest, "CursedLands.Coop.Lmp.ChosenVoiceDeployed",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpVoiceDeployedTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && UEIGameDataSubsystem::Get(W) && UEIGameDataSubsystem::Get(W)->IsOpen())
			{
				GI = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance with open data"), GI)) return false;
	UEIGameDataSubsystem* Data = GI->GetSubsystem<UEIGameDataSubsystem>();
	UEILmpSubsystem* Lmp = GI->GetSubsystem<UEILmpSubsystem>();
	if (!TestTrue(TEXT("the LMP subsystem and data"), Lmp && Data && Data->IsOpen())) return false;

	// A male face and a male voice whose folder differs from the face's own.
	const TArray<FString> Faces = Lmp->Faces(false), Voices = Lmp->Voices(false);
	if (!TestTrue(TEXT("faces and voices to choose from"), Faces.Num() > 0 && Voices.Num() > 1)) return false;
	ei::lmp::Character C;
	if (!TestTrue(TEXT("a new character"), Lmp->NewCharacter(Faces[0], C))) return false;
	const FString OwnDir = Data->UnitStats(Faces[0]).VoiceDir;
	FString Voice;
	for (const FString& V : Voices)
		if (Data->UnitStats(V).bFound && Data->UnitStats(V).VoiceDir != OwnDir) {Voice = V;break;}
	if (!TestFalse(TEXT("a voice another than the face's"), Voice.IsEmpty())) return false;
	C.voice = TCHAR_TO_UTF8(*Voice);

	FEISavedUnit Record;
	FString Error;
	if (!TestTrue(TEXT("the deployed record"), Lmp->MakeRecord(C, Record, Error))) return false;
	TestEqual(TEXT("the record keeps the chosen voice"), Record.Voice, Voice);
	TestEqual(TEXT("and the face's prototype"), Record.Prototype, Faces[0]);

	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("an isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	FActorSpawnParameters Spawn;
	Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	AEIUnit* Unit = World->SpawnActor<AEIUnit>(FVector(0, 0, 100), FRotator::ZeroRotator, Spawn);
	if (!TestNotNull(TEXT("the deployed hero"), Unit)) return false;
	Unit->Prototype = Record.Prototype;
	Unit->bPlayerUnit = true;
	Unit->ApplyStats(Data->UnitStats(Record.Prototype));
	if (Unit->Skills.Num() < ei::play::SkillCount) Unit->Skills.SetNumZeroed(ei::play::SkillCount);  // as a spawned hero's
	TestEqual(TEXT("an undeployed hero speaks with its own voice"), Unit->VoicePrototype(), Record.Prototype);
	EIUnitView::ApplyCharacterRecord(*Unit, Record, false);
	TestEqual(TEXT("the deployed hero speaks with the chosen voice"), Unit->VoicePrototype(), Voice);
	EIUnitView::Presentation Shown;
	if (TestTrue(TEXT("its presentation"), EIUnitView::ReadPresentation(Unit, Shown)))
		TestEqual(TEXT("its animation voices use the chosen voice"), Shown.VoicePrototype(), Voice);

	// A save, travel or rejoin keeps it (SaveState), and a record without a voice keeps the unit's.
	FEISavedUnit Saved;
	Unit->SaveState(Saved);
	TestEqual(TEXT("its save keeps the voice"), Saved.Voice, Voice);
	FEISavedUnit Plain = Record;
	Plain.Voice.Reset();
	EIUnitView::ApplyCharacterRecord(*Unit, Plain, true);
	TestEqual(TEXT("a record without a voice keeps it"), Unit->VoicePrototype(), Voice);

	// The guest's replica of the host's hero: the view carries the voice, and the guest's acknowledgement reads it.
	const FEICoopViewMetadata Sent = EICoopViewWire::Capture(*Unit, 91, 1);
	TestEqual(TEXT("the host's view carries the voice"), Sent.Look.Voice, Voice);
	const ei::coopview::Metadata Decoded = EICoopViewWire::Decode(Sent, 1);
	TestEqual(TEXT("the guest's decoded view speaks with it"), FString(UTF8_TO_TCHAR(ei::unitview::voicePrototype(Decoded.appearance).c_str())), Voice);
	TestTrue(TEXT("the decoded view is valid"), ei::coopview::valid(Decoded));
	return !HasAnyErrors();
}

// PAR-dcc24e4: the host takes a guest's character file through accept(), which now bounds the experience debt like the
// experience (CoopProgress.sanitize_hero): no negative debt, at most 1e9.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEILmpGuestDebtTest, "CursedLands.Coop.Lmp.GuestExperienceDebtIsBounded",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FEILmpGuestDebtTest::RunTest(const FString& Parameters)
{
	UGameInstance* GI = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UWorld* W = Context.World(); W && W->GetGameInstance() && UEIGameDataSubsystem::Get(W) && UEIGameDataSubsystem::Get(W)->IsOpen())
			{
				GI = W->GetGameInstance();
				break;
			}
	if (!TestNotNull(TEXT("a game instance with open data"), GI)) return false;
	UEILmpSubsystem* Lmp = GI->GetSubsystem<UEILmpSubsystem>();
	if (!TestNotNull(TEXT("the LMP subsystem"), Lmp)) return false;
	const TArray<FString> Faces = Lmp->Faces(false);
	if (!TestTrue(TEXT("a face to play"), Faces.Num() > 0)) return false;
	const auto Init = UWorld::InitializationValues().AllowAudioPlayback(false).CreatePhysicsScene(true).CreateNavigation(false).CreateAISystem(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Init);
	if (!TestNotNull(TEXT("an isolated world"), World)) return false;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	World->SetGameInstance(GI);
	ON_SCOPE_EXIT {World->DestroyWorld(false);GEngine->DestroyWorldContext(World);};
	AEICoopSessionPlayerController* Guest = World->SpawnActor<AEICoopSessionPlayerController>();
	if (!TestNotNull(TEXT("the guest's controller"), Guest)) return false;
	constexpr int64 Owner = 7;
	ON_SCOPE_EXIT
	{
		Lmp->Waiting.Remove(Guest);
		Lmp->GuestCharacters.Remove(Owner);
		Lmp->Purses.Remove(Owner);
	};
	struct FCase { float Sent, Taken; };
	for (const FCase Case : {FCase{-1.0e6f, 0.0f}, FCase{250.0f, 250.0f}, FCase{5.0e9f, 1.0e9f}})
	{
		ei::lmp::Character C;
		if (!TestTrue(TEXT("a new character"), Lmp->NewCharacter(Faces[0], C))) return false;
		C.debt = Case.Sent;
		Lmp->ReceiveCharacter(Guest, UEILmpSubsystem::ToJson(C));
		FEISavedUnit Record;
		if (!TestTrue(FString::Printf(TEXT("the host takes a file with debt %g"), Case.Sent), Lmp->TakeGuestRecord(Guest, Owner, Record))) return false;
		TestEqual(FString::Printf(TEXT("debt %g is taken as %g (before: as sent)"), Case.Sent, Case.Taken), Record.ExperienceDebt, Case.Taken);
	}
	return !HasAnyErrors();
}

#endif
