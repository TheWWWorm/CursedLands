// Replays one original-game checkpoint in Unreal: the counterpart of tools/tests/original_checkpoint.gd,
// driven by tools/parity/checkpoints_unreal.py, which also compares (tools/parity/checkpoints.py). The
// process sees the before variables, the fixture and the steps, never the original's result. Loading
// the variables and entering the zone use the production trip (LeaveToZone); talk, use, leave and wait
// use the player's routes; a "script" step is the recorded console expression on the zone's own VM.
// Without -EICheckpoint= this does nothing but one cached command-line check.
#include "EICheckpointRunner.h"
#include "Containers/Ticker.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EIBriefings.h"
#include "EICampaignSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EIDialogBox.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIMovieSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIScript.h"
#include "EIScriptSubsystem.h"
#include "EITestRolls.h"
#include "EITravelMap.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Engine/World.h"
#include "HAL/PlatformMisc.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

#if WITH_DEV_AUTOMATION_TESTS
namespace
{
constexpr float CheckpointTick = 0.055f;  // GameUnit.TICK: every frame one logic tick, as the Godot route's loop
constexpr double StepLimitSeconds = 240.0;
constexpr int32 UseLimitTicks = 1200;     // original_checkpoint.gd use()

struct FStepState
{
	int32 Stage = 0, LeverState = 0, Frames = 0;
	float Waited = 0.0f;
	double Began = 0.0;
};

struct FRunner
{
	FString Out, BootZone;
	TSharedPtr<FJsonObject> Cp;
	TArray<TSharedPtr<FJsonObject>> Queue;
	int32 At = 0, Checks = 0, Failures = 0;
	TArray<TSharedPtr<FJsonValue>> Labels;
	TSharedPtr<FJsonObject> Entry, EntryObservations;
	FStepState Op;
	TWeakObjectPtr<AEIPlayGameMode> Mode;
	TWeakObjectPtr<UWorld> World;
	uint64 AttachFrame = 0;
	FTSTicker::FDelegateHandle Ticker;
	bool bBooted = false, bArrived = false, bFinished = false, bAwaitWorld = false, bSetupDone = false;

	void Check(bool bOk, const FString& Label);
	void Boot(AEIPlayGameMode& M);
	void Setup(AEIPlayGameMode& M);
	void BuildQueue();
	bool OnTick(float Dt);
	bool Ready(AEIPlayGameMode& M) const;
	bool Pump(AEIPlayGameMode& M);
	bool Perform(AEIPlayGameMode& M, const FJsonObject& Step, float Dt);
	bool OpTalk(AEIPlayGameMode& M, const FString& Who, const FString& Topic, float Dt);
	bool OpUse(AEIPlayGameMode& M, int64 Id, float Dt);
	bool OpLeave(AEIPlayGameMode& M, int32 Exit, const FString& Destination, int32 Entrance, float Dt);
	bool OpWait(float Seconds, float Dt);
	TSharedRef<FJsonObject> Snapshot(AEIPlayGameMode& M) const;
	TSharedRef<FJsonObject> Observations(AEIPlayGameMode& M);
	bool Expression(AEIPlayGameMode& M, const FString& Text, bool bReadOnly, double* OutNumber);
	void Finish(AEIPlayGameMode& M);
};

TUniquePtr<FRunner> Runner;

TSharedPtr<FJsonObject> MakeStep(const TCHAR* Key, double Number = 1.0)
{
	TSharedPtr<FJsonObject> S = MakeShared<FJsonObject>();
	S->SetNumberField(Key, Number);
	return S;
}

// JSON numbers, or a step's number written as text ("2"): the recordings use both.
double NumberField(const FJsonObject& Row, const TCHAR* Key)
{
	double Number = 0.0;
	if (Row.TryGetNumberField(Key, Number))
	{
		return Number;
	}
	FString Text;
	return Row.TryGetStringField(Key, Text) ? FCString::Atod(*Text) : 0.0;
}

void FRunner::Check(bool bOk, const FString& Label)
{
	++Checks;
	if (!bOk)
	{
		++Failures;
		Labels.Add(MakeShared<FJsonValueString>(Label));
	}
	UE_LOG(LogTemp, Display, TEXT("EICheckpoint %s %s"), bOk ? TEXT("PASS") : TEXT("FAIL"), *Label);
}

// original_checkpoint.gd _ready up to enter_zone. The boot zone's script has not started: its
// first logic tick comes after this tick, and the trip below leaves before it matters.
void FRunner::Boot(AEIPlayGameMode& M)
{
	bBooted = true;
	BootZone = M.CurrentZone;
	World = M.GetWorld();
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	AEIPlayGameState* GS = M.GetGameState<AEIPlayGameState>();
	const TSharedPtr<FJsonObject>* FixtureField = nullptr;
	TSharedPtr<FJsonObject> Fixture = Cp->TryGetObjectField(TEXT("fixture"), FixtureField) ? *FixtureField : MakeShared<FJsonObject>();
	Check(S != nullptr && GS != nullptr, TEXT("the boot zone has a script subsystem and a game state"));
	if (!S || !GS)
	{
		return;
	}
	const TSharedPtr<FJsonObject>* Parties = nullptr;
	if (Fixture->TryGetObjectField(TEXT("parties"), Parties))
	{
		for (const auto& Party : (*Parties)->Values)
		{
			const FString PartyName(*Party.Key);
			M.CreateParty(PartyName);
			for (const TSharedPtr<FJsonValue>& Row : Party.Value->AsArray())
			{
				const TSharedPtr<FJsonObject> Unit = Row->AsObject();
				M.AddPartyRecord(PartyName + TEXT("::") + Unit->GetStringField(TEXT("name")), Unit->GetStringField(TEXT("prototype")));
			}
		}
	}
	FString Active;
	if (Fixture->TryGetStringField(TEXT("active_party"), Active))
	{
		M.SetCurrentParty(Active);
	}
	const TArray<TSharedPtr<FJsonValue>>* Single = nullptr;
	if (Fixture->TryGetArrayField(TEXT("party"), Single))
	{
		FString Name = TEXT("Checkpoint");
		Fixture->TryGetStringField(TEXT("party_name"), Name);
		M.CreateParty(Name);
		for (const TSharedPtr<FJsonValue>& Row : *Single)
		{
			const TSharedPtr<FJsonObject> Unit = Row->AsObject();
			M.AddPartyRecord(Name + TEXT("::") + Unit->GetStringField(TEXT("name")), Unit->GetStringField(TEXT("prototype")));
		}
		M.SetCurrentParty(Name);
	}
	// The recorded before-state already has this party deployed: the loaded owner first.
	M.StorePartyQuestItems();
	const TArray<TSharedPtr<FJsonValue>>* Quest = nullptr;
	if (Fixture->TryGetArrayField(TEXT("quest_items"), Quest))
	{
		for (const TSharedPtr<FJsonValue>& Item : *Quest)
		{
			Check(GS->Receive({Item->AsString()}) > 0, TEXT("fixture quest item ") + Item->AsString());
		}
	}
	double Money = 0.0;
	if (Fixture->TryGetNumberField(TEXT("money"), Money))
	{
		GS->Money = int32(Money);
	}
	// Nothing but the recording's variables: the boot zone's start wrote its own mercenary topics.
	for (const auto& V : S->VarList())
	{
		S->DelVar(V.first);
	}
	TMap<FString, float> Vars;
	for (const auto& V : Cp->GetObjectField(TEXT("vars_before"))->Values)
	{
		Vars.Add(FString(*V.Key), float(V.Value->AsNumber()));
	}
	S->RestoreVars(Vars, {});
	bAwaitWorld = true;
	M.LeaveToZone(Cp->GetStringField(TEXT("zone")), 1);
}

void FRunner::BuildQueue()
{
	const TSharedPtr<FJsonObject>* FixtureField = nullptr;
	TSharedPtr<FJsonObject> Fixture = Cp->TryGetObjectField(TEXT("fixture"), FixtureField) ? *FixtureField : MakeShared<FJsonObject>();
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Fixture->TryGetArrayField(TEXT("setup_steps"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			Queue.Add(Row->AsObject());
		}
	}
	double Settle = 2.2, After = 2.0;
	Cp->TryGetNumberField(TEXT("settle"), Settle);
	Cp->TryGetNumberField(TEXT("after_settle"), After);
	Queue.Add(MakeStep(TEXT("wait"), Settle));
	Queue.Add(MakeStep(TEXT("__entry")));
	for (const TSharedPtr<FJsonValue>& Row : Cp->GetArrayField(TEXT("steps")))
	{
		Queue.Add(Row->AsObject());
	}
	Queue.Add(MakeStep(TEXT("wait"), After));
	Queue.Add(MakeStep(TEXT("__finish")));
}

// original_checkpoint.gd: the world stands still from enter_zone until the setup has run, so a
// watcher armed by "the lever is still up" finds it down, as in the save the recording starts from.
// The game mode's tick comes before the zone script's first logic tick.
void FRunner::Setup(AEIPlayGameMode& M)
{
	bSetupDone = true;
	const TSharedPtr<FJsonObject>* FixtureField = nullptr;
	TSharedPtr<FJsonObject> Fixture = Cp->TryGetObjectField(TEXT("fixture"), FixtureField) ? *FixtureField : MakeShared<FJsonObject>();
	double Clock = 0.0;
	if (UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M); S && Fixture->TryGetNumberField(TEXT("world_time"), Clock))
	{
		S->WorldHour = float(Clock);
	}
	const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
	if (Fixture->TryGetArrayField(TEXT("setup"), Rows))
	{
		for (const TSharedPtr<FJsonValue>& Row : *Rows)
		{
			Expression(M, Row->AsString(), false, nullptr);
		}
	}
}

bool FRunner::Ready(AEIPlayGameMode& M) const
{
	const UWorld* W = M.GetWorld();
	return W && W->HasBegunPlay() && !W->bIsTearingDown && M.Map && !M.HasPendingTravel();
}

// settle(): a conversation that starts plays to its end, a topic list stays, a movie is skipped.
bool FRunner::Pump(AEIPlayGameMode& M)
{
	if (UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(&M); Movie && Movie->IsPlaying())
	{
		Movie->Skip();
		return true;
	}
	UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
	if (!B || !B->IsActive())
	{
		return false;
	}
	if (SEIDialogBox* Box = B->Box())
	{
		if (Box->Mode == SEIDialogBox::EMode::Playing || Box->Mode == SEIDialogBox::EMode::Last)
		{
			const FKeyEvent Key(EKeys::Enter, FModifierKeysState(), 0, false, 0, 0);
			Box->OnKeyDown(FGeometry(), Key);
		}
		else if (Box->Mode == SEIDialogBox::EMode::Staging)
		{
			B->SkipStaging();
		}
		return Box->Mode != SEIDialogBox::EMode::Topics;
	}
	return true;
}

bool FRunner::Expression(AEIPlayGameMode& M, const FString& Text, bool bReadOnly, double* OutNumber)
{
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	if (!S)
	{
		Check(false, TEXT("no script subsystem for ") + Text);
		return false;
	}
	double Number = 0.0;
	FString Error;
	const bool bOk = S->RecordedEval(Text, bReadOnly, Number, Error);
	Check(bOk, TEXT("recorded operation ") + Text + (Error.IsEmpty() ? FString() : TEXT(": ") + Error));
	if (OutNumber)
	{
		*OutNumber = Number;
	}
	return bOk;
}

TSharedRef<FJsonObject> FRunner::Snapshot(AEIPlayGameMode& M) const
{
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	if (const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M))
	{
		for (const auto& V : S->VarList())
		{
			J->SetNumberField(UTF8_TO_TCHAR(V.first.c_str()), V.second);
		}
		J->SetNumberField(TEXT("gtime"), S->GameHours);
	}
	return J;
}

TSharedRef<FJsonObject> FRunner::Observations(AEIPlayGameMode& M)
{
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	const AEIPlayGameState* GS = M.GetGameState<AEIPlayGameState>();
	J->SetNumberField(TEXT("money"), GS ? GS->Money : 0);
	const TSharedPtr<FJsonObject>* Probes = nullptr;
	if (Cp->TryGetObjectField(TEXT("probes"), Probes))
	{
		for (const auto& Probe : (*Probes)->Values)
		{
			double Number = 0.0;
			if (Expression(M, Probe.Value->AsString(), true, &Number))
			{
				J->SetNumberField(FString(*Probe.Key), Number);
			}
		}
	}
	return J;
}

bool FRunner::OpWait(float Seconds, float Dt)
{
	Op.Waited += Dt;
	return int32(Op.Waited / CheckpointTick + 0.001f) >= int32(Seconds / CheckpointTick);
}

// talk(): the click opens the list, the pick stages the walk and the phrases run to their end.
bool FRunner::OpTalk(AEIPlayGameMode& M, const FString& Who, const FString& Topic, float Dt)
{
	UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(&M);
	UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M);
	if (!B || !S)
	{
		Check(false, TEXT("conversations are running"));
		return true;
	}
	if (Op.Stage == 0)
	{
		AEIUnit* Npc = nullptr;
		for (AEIUnit* U : S->ScriptUnits())
		{
			if (U && U->MobName.Equals(Who, ESearchCase::IgnoreCase))
			{
				Npc = U;
				break;
			}
		}
		if (!Npc)
		{
			const TArray<AEIUnit*> Global = S->GlobalUnits(Who);
			Npc = Global.IsEmpty() ? nullptr : Global[0];
		}
		if (!Npc)
		{
			// A map NPC's topic owner is a script name that its map record need not hold (vm.gd _by_name).
			for (AEIUnit* U : S->ScriptUnits())
			{
				for (const auto& T : U && U->IsAlive() ? B->Topics(U) : TArray<TPair<FString, FString>>())
				{
					if (T.Key.Equals(Topic, ESearchCase::IgnoreCase))
					{
						Npc = U;
					}
				}
			}
		}
		Check(Npc != nullptr, Who + TEXT(" is in ") + M.CurrentZone);
		if (!Npc)
		{
			return true;
		}
		// A village partner busy with its calm logic takes the click when it is free.
		if (UEIBriefingSubsystem::IsVillage(&M) && !B->CanTalkTo(Npc))
		{
			Op.Waited += Dt;
			if (Op.Waited <= 60.0f)
			{
				return false;
			}
		}
		FString Listed;
		int32 Row = -1;
		const auto Rows = B->Topics(Npc);
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			Listed += Rows[I].Key + TEXT(" ");
			if (Rows[I].Key.Equals(Topic, ESearchCase::IgnoreCase))
			{
				Row = I;
			}
		}
		Check(Row >= 0, FString::Printf(TEXT("%s offers %s (%s)"), *Who, *Topic, *Listed));
		if (Row < 0)
		{
			return true;
		}
		const bool bOpen = B->Interact(Npc) && B->Box();
		Check(bOpen, Who + TEXT(" opens the topic list"));
		if (!bOpen)
		{
			return true;
		}
		B->Box()->PickTopic(Row);
		Op.Stage = 1;
		Op.Waited = 0.0f;
		return false;
	}
	Op.Waited += FMath::Max(Dt, CheckpointTick);
	Pump(M);
	if (!B->IsActive() && Op.Waited > 2.0f * CheckpointTick)
	{
		Check(true, TEXT("the conversation with ") + Who + TEXT(" ends"));
		return true;
	}
	if (Op.Waited > 600.0f * CheckpointTick)
	{
		Check(false, TEXT("the conversation with ") + Who + TEXT(" ends"));
		return true;
	}
	return false;
}

// use(): the first hero walks there and uses it, as a click orders; 2.2 s for its watchers.
bool FRunner::OpUse(AEIPlayGameMode& M, int64 Id, float Dt)
{
	AEILever* Lever = M.Map ? M.Map->FindLever(Id) : nullptr;
	if (Op.Stage == 0)
	{
		AEIUnit* Hero = M.Party.IsEmpty() ? nullptr : M.Party[0].Get();
		AEIUnitAI* AI = Hero ? Cast<AEIUnitAI>(Hero->GetController()) : nullptr;
		Check(AI != nullptr, TEXT("party exists for lever use"));
		Check(Lever != nullptr, FString::Printf(TEXT("lever %lld is in %s"), Id, *M.CurrentZone));
		if (!AI || !Lever)
		{
			return true;
		}
		Op.LeverState = Lever->State();
		AI->OrderUseLever(Lever, false);
		Op.Stage = 1;
		return false;
	}
	if (Op.Stage == 1)
	{
		Op.Waited += Dt;
		const bool bChanged = Lever && Lever->State() != Op.LeverState;
		if (bChanged || Op.Waited > float(UseLimitTicks) * CheckpointTick)
		{
			Check(bChanged, FString::Printf(TEXT("lever %lld changes state (%d)"), Id, Op.LeverState));
			Op.Stage = 2;
			Op.Waited = 0.0f;
		}
		return false;
	}
	return OpWait(2.2f, Dt);
}

// leave(): a teleport only skips the walk; the exit click, the box, the map and the transfer are ordinary.
bool FRunner::OpLeave(AEIPlayGameMode& M, int32 Exit, const FString& Destination, int32 Entrance, float Dt)
{
	AEIPlayerController* PC = Cast<AEIPlayerController>(M.GetWorld()->GetFirstPlayerController());
	const UEIDaylightSubsystem* Day = UEIDaylightSubsystem::Get(&M);
	const int32 Number = Exit - 1;  // map.txt numbers its exits from 1
	if (Op.Stage == 0)
	{
		const bool bHas = PC && Day && Day->Zone.exits.size() > size_t(FMath::Max(Number, 0)) && Number >= 0;
		const float* R = !bHas ? nullptr : Day->Zone.exits[size_t(Number)].hasRemove ? Day->Zone.exits[size_t(Number)].removeRect : nullptr;
		Check(R != nullptr, TEXT("recorded exit exists"));
		if (!R)
		{
			return true;
		}
		const float X = (R[0] + R[2]) * 0.5f, Y = (R[1] + R[3]) * 0.5f;
		const FVector Goal(X * 100.0f, -Y * 100.0f, M.Map->HeightAtEI(X, Y) * 100.0f);
		const bool bOpen = PC->OpenExitAt(Goal) == Number;
		Check(bOpen, TEXT("recorded return exit is usable"));
		if (!bOpen)
		{
			return true;
		}
		for (AEIUnit* U : M.Party)
		{
			if (U)
			{
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
				{
					AI->ScriptStop();
				}
				U->SetActorLocation(Goal + FVector(0, 0, U->GetSimpleCollisionHalfHeight() + 2.0f), false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
		PC->SelectAllParty();
		PC->SmokeOrderMove(Goal, true);
		Op.Stage = 1;
		return false;
	}
	Op.Waited += FMath::Max(Dt, CheckpointTick);
	const FString Wanted = Destination.ToLower();
	if (Op.Stage == 1)
	{
		if (PC && PC->IsLeaveBoxUp())
		{
			PC->AnswerLeaveBox(true);
			Op.Stage = 2;
			Op.Waited = 0.0f;
			return false;
		}
		if (M.TravelMap && M.TravelMap->IsOpen())
		{
			Op.Stage = 2;
			Op.Waited = 0.0f;
			return false;
		}
		if (M.CurrentZone.ToLower() == Wanted && Ready(M))
		{
			Op.Stage = 3;
			return false;
		}
		if (Op.Waited > 60.0f)
		{
			Check(false, TEXT("ordinary exit offers confirmation"));
			return true;
		}
		return false;
	}
	if (Op.Stage == 2)
	{
		if (Entrance < 0)
		{
			Op.Stage = 3;
			Op.Waited = 0.0f;
			return false;
		}
		if (!M.TravelMap || !M.TravelMap->IsOpen())
		{
			if (Op.Waited > 60.0f)
			{
				Check(false, TEXT("recorded exit opens its ordinary travel map"));
				return true;
			}
			return false;
		}
		for (const AEITravelMap::FOption& O : M.TravelMap->Options)
		{
			if (O.Zone.Equals(Destination, ESearchCase::IgnoreCase) && O.Entrance == Entrance)
			{
				const AEITravelMap::FOption Picked = O;
				M.TravelMap->OnPicked(Picked);
				Check(true, TEXT("recorded map route offers the requested arrival"));
				Op.Stage = 3;
				Op.Waited = 0.0f;
				return false;
			}
		}
		Check(false, TEXT("recorded map route offers the requested arrival"));
		return true;
	}
	if (M.CurrentZone.ToLower() == Wanted && Ready(M))
	{
		Check(true, TEXT("confirmed exit reaches ") + Destination);
		if (Entrance >= 0)
		{
			Check(M.ArrivalEntranceNumber() == Entrance, TEXT("map travel preserves its selected arrival"));
		}
		return true;
	}
	if (Op.Waited > 120.0f)
	{
		Check(false, TEXT("confirmed exit reaches ") + Destination);
		return true;
	}
	return false;
}

bool FRunner::Perform(AEIPlayGameMode& M, const FJsonObject& Step, float Dt)
{
	if (Step.HasField(TEXT("__entry")))
	{
		Entry = Snapshot(M);
		EntryObservations = Observations(M);
		Check(M.SaveToSlot(TEXT("checkpoint-before")), TEXT("retain rerunnable before save"));
		return true;
	}
	if (Step.HasField(TEXT("__finish")))
	{
		Finish(M);
		return true;
	}
	if (Step.HasField(TEXT("talk")))
	{
		return OpTalk(M, Step.GetStringField(TEXT("talk")), Step.GetStringField(TEXT("topic")), Dt);
	}
	if (Step.HasField(TEXT("use")))
	{
		return OpUse(M, int64(NumberField(Step, TEXT("use"))), Dt);
	}
	if (Step.HasField(TEXT("script")))
	{
		Expression(M, Step.GetStringField(TEXT("script")), false, nullptr);
		return true;
	}
	if (Step.HasField(TEXT("wait")))
	{
		return OpWait(float(NumberField(Step, TEXT("wait"))), Dt);
	}
	if (Step.HasField(TEXT("leave")))
	{
		return OpLeave(M, int32(NumberField(Step, TEXT("leave"))), Step.GetStringField(TEXT("destination")),
			Step.HasField(TEXT("entrance")) ? int32(NumberField(Step, TEXT("entrance"))) : -1, Dt);
	}
	if (Step.HasField(TEXT("reload")))
	{
		if (Op.Stage == 0)
		{
			Check(M.SaveToSlot(TEXT("checkpoint-reload")), TEXT("checkpoint saves before replay continuation"));
			Op.Stage = 1;
			bAwaitWorld = true;
			M.LoadSlot(TEXT("checkpoint-reload"));
			return false;
		}
		return true;
	}
	Check(false, TEXT("unknown step"));
	return true;
}

void FRunner::Finish(AEIPlayGameMode& M)
{
	bFinished = true;
	TSharedRef<FJsonObject> Observed = Observations(M);
	Check(M.SaveToSlot(TEXT("checkpoint-after")), TEXT("retain rerunnable after save"));
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	J->SetObjectField(TEXT("entry"), Entry.IsValid() ? Entry : MakeShared<FJsonObject>());
	J->SetObjectField(TEXT("after"), Snapshot(M));
	J->SetStringField(TEXT("zone"), M.CurrentZone);
	J->SetObjectField(TEXT("observations_entry"), EntryObservations.IsValid() ? EntryObservations : MakeShared<FJsonObject>());
	J->SetObjectField(TEXT("observations_after"), Observed);
	J->SetNumberField(TEXT("checks"), Checks);
	J->SetNumberField(TEXT("failures"), Failures);
	J->SetArrayField(TEXT("failure_labels"), Labels);
	J->SetStringField(TEXT("boot_zone"), BootZone);
	if (const UEIScriptSubsystem* S = UEIScriptSubsystem::Get(&M))
	{
		TArray<TSharedPtr<FJsonValue>> Unknown;
		for (const auto& U : S->UnknownCalls())
		{
			Unknown.Add(MakeShared<FJsonValueString>(FString::Printf(TEXT("%s x%d"), *U.Key, U.Value)));
		}
		J->SetArrayField(TEXT("unknown_calls"), Unknown);
	}
	FString Text;
	FJsonSerializer::Serialize(J, TJsonWriterFactory<>::Create(&Text));
	FFileHelper::SaveStringToFile(Text, *Out, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	FPlatformMisc::RequestExitWithStatus(false, Failures == 0 ? 0 : 1);
}

bool FRunner::OnTick(float)
{
	if (bFinished)
	{
		return false;
	}
	AEIPlayGameMode* M = Mode.Get();
	if (!M || !M->GetWorld() || M->GetWorld()->bIsTearingDown)
	{
		return true;
	}
	UWorld* W = M->GetWorld();
	if (bBooted && World.Get() != W)
	{
		World = W;
		AttachFrame = GFrameCounter;
		bAwaitWorld = false;
		// The boot zone stays out of the campaign's memory; a later trip there is a first visit.
		if (bBooted && !bArrived)
		{
			bArrived = true;
			if (UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(M); Campaign && !BootZone.IsEmpty())
			{
				Campaign->ForgetZone(BootZone);
			}
			BuildQueue();
			At = 0;
			Op = FStepState();
			Op.Began = FPlatformTime::Seconds();
		}
	}
	if (!bBooted || bAwaitWorld || !bArrived || GFrameCounter <= AttachFrame + 1)
	{
		return true;
	}
	if (FPlatformTime::Seconds() - Op.Began > StepLimitSeconds)
	{
		Check(false, FString::Printf(TEXT("step %d timed out"), At));
		++At;
		Op = FStepState();
		Op.Began = FPlatformTime::Seconds();
	}
	if (!Queue.IsValidIndex(At))
	{
		Finish(*M);
		return false;
	}
	const FJsonObject& Step = *Queue[At];
	const bool bLeaving = Step.HasField(TEXT("leave"));
	if (!bLeaving && !Ready(*M))
	{
		return true;
	}
	if (Step.HasField(TEXT("talk")))
	{
		// A conversation already under way ends first: talk() opens its list on a free partner.
		if (Op.Stage == 0)
		{
			const UEIBriefingSubsystem* B = UEIBriefingSubsystem::Get(M);
			if (B && B->IsActive() && Pump(*M))
			{
				return true;
			}
		}
	}
	else if (Pump(*M) && !bLeaving)
	{
		// A paused conversation counts no game time; the world's clock runs on under it if it does not pause.
		if (W->IsPaused())
		{
			return true;
		}
	}
	// A world paused by anything but a conversation (the ending's screen, a game over) ends no wait:
	// the Godot route's loop steps its world past them, and its variables stand as they are.
	const float GameDt = W->IsPaused() ? CheckpointTick : W->GetDeltaSeconds();
	if (Perform(*M, Step, GameDt))
	{
		if (!bFinished)
		{
			UE_LOG(LogTemp, Display, TEXT("EICheckpoint step %d of %d done"), At + 1, Queue.Num());
			++At;
			Op = FStepState();
			Op.Began = FPlatformTime::Seconds();
		}
	}
	return !bFinished;
}
}
#endif

void EICheckpointRunner::Tick(AEIPlayGameMode& M, float DeltaSeconds)
{
#if WITH_DEV_AUTOMATION_TESTS
	static const bool bRequested = []() { FString Request; return FParse::Value(FCommandLine::Get(), TEXT("EICheckpoint="), Request); }();
	if (!bRequested)
	{
		return;
	}
	if (!Runner)
	{
		Runner = MakeUnique<FRunner>();
		FString Request, Text;
		FParse::Value(FCommandLine::Get(), TEXT("EICheckpoint="), Request);
		FParse::Value(FCommandLine::Get(), TEXT("EICheckpointOut="), Runner->Out);
		if (!FFileHelper::LoadFileToString(Text, *Request) || !FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Text), Runner->Cp) || !Runner->Cp.IsValid())
		{
			UE_LOG(LogTemp, Error, TEXT("EICheckpoint: request %s unreadable"), *Request);
			FPlatformMisc::RequestExitWithStatus(false, 2);
			return;
		}
		if (!FParse::Param(FCommandLine::Get(), TEXT("EICheckpointRealTime")))
		{
			// One 55 ms frame per logic tick, as the Godot route's loop; no waiting on the clock.
			EITestRolls::UseFixedStep(CheckpointTick);
		}
		Runner->Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([](float Dt) { return Runner && Runner->OnTick(Dt); }));
	}
	Runner->Mode = &M;
	if (!Runner->bBooted)
	{
		Runner->Boot(M);
	}
	else if (!Runner->bSetupDone && Runner->World.Get() != M.GetWorld())
	{
		Runner->Setup(M);
	}
#endif
}
