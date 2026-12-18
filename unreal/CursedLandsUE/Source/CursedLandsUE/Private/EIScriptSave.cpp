// The level script's running instances in saves (vm.gd save_state /
// _restore, CampaignState zone "vm"): ei::script::VM::SavedState to and from
// the save's UPROPERTY structs.
#include "EIScript.h"
#include "EIFormats_missionlua.h"
#include "EIMods.h"
#include "EIScriptSubsystem.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIGameData.h"
#include "EIFormats_godotimport.h"
#include "EIFormats_spells.h"
#include "EISaveGame.h"
#include "EIMapActor.h"
#include "EIParticles.h"
#include "EIUnrealConvert.h"
#include "Components/PointLightComponent.h"
#include "EIRainSnow.h"
#include "EITraps.h"
#include "Misc/CommandLine.h"

namespace
{
using ei::script::Value;
using ei::script::VM;

FEIScriptValue ToSave(const Value& V)
{
	FEIScriptValue Out;
	Out.Kind = uint8(V.kind);
	Out.Num = V.num;
	Out.Str = UTF8_TO_TCHAR(V.str.c_str());
	Out.Obj = V.obj;
	Out.Group.Reserve(int32(V.group.size()));
	for (const auto G : V.group) Out.Group.Add(int64(G));
	return Out;
}

Value FromSave(const FEIScriptValue& In)
{
	Value V;
	V.kind = Value::Kind(FMath::Clamp(int32(In.Kind), 0, int32(Value::Group)));
	V.num = In.Num;
	V.str = TCHAR_TO_UTF8(*In.Str);
	V.obj = In.Obj;
	V.group.assign(In.Group.GetData(), In.Group.GetData() + In.Group.Num());
	return V;
}

TMap<FString, FEIScriptValue> ToSave(const std::map<std::string, Value>& In)
{
	TMap<FString, FEIScriptValue> Out;
	for (const auto& [K, V] : In)
	{
		Out.Add(UTF8_TO_TCHAR(K.c_str()), ToSave(V));
	}
	return Out;
}

std::map<std::string, Value> FromSave(const TMap<FString, FEIScriptValue>& In)
{
	std::map<std::string, Value> Out;
	for (const TPair<FString, FEIScriptValue>& P : In)
	{
		Out[TCHAR_TO_UTF8(*P.Key)] = FromSave(P.Value);
	}
	return Out;
}
}  // namespace

void UEIScriptSubsystem::SaveThreads(UEISaveGame& Save) const
{
	Save.LastQuest = LastQuest;
	Save.bScriptWorldFx = Host.IsValid();
	Save.ScriptFxAuto = FxAuto;
	Save.ScriptFxSoundAuto = FxSoundAuto;
	WorldFxRecords(Save.ScriptWorldFx, true);
	Save.bScriptSceneState = Map.IsValid();
	Save.ScriptSceneObjects.Reset();
	if (Map.IsValid()) for (const auto& Change : Map->QuerySceneChanges())
	{
		FEISavedScriptObject& Object = Save.ScriptSceneObjects.AddDefaulted_GetRef();
		Object.Nid = Change.nid; Object.bRemoved = Change.removed; Object.bHasPosition = Change.position.has_value();
		if (Change.position) Object.Position = FVector(Change.position->x,Change.position->y,Change.position->z);
	}
	Save.bScriptState = false;
	Save.MissionWeather = -1;
	if (const AEIRainSnow* Rain = AEIRainSnow::Find(this); Rain && Rain->bMissionWeather)
	{
		Save.MissionWeather = Rain->State();
		Save.MissionWeatherFade = Rain->ChangeFade;
		Save.MissionWeatherDelay = Rain->WeatherDelay();
	}
	Save.MissionState.Reset();
	Save.bScriptLiaPatch = false;
	Save.ScriptLiaPatchRevision = 0;
	Save.ScriptLiaPatchScript.Reset();
	Save.ScriptGlobals.Reset();
	Save.ScriptAreas.Reset();
	Save.ScriptThreads.Reset();
	Save.ScriptOrders.Reset();
	if (!Machine.IsValid() || !bStarted)
	{
		return;  // not run yet: a load starts it as a new zone would
	}
	const VM::SavedState S = Machine->saveState();
	Save.bScriptState = true;
	if (Mission)
	{
		const std::string Checkpoint = Mission->checkpoint();
		Save.MissionState.Append(reinterpret_cast<const uint8*>(Checkpoint.data()), int32(Checkpoint.size()));
	}
	Save.bScriptLiaPatch = S.hasLiaPatch;
	Save.ScriptLiaPatchRevision = int32(S.liaRevision);
	Save.ScriptLiaPatchScript = UTF8_TO_TCHAR(S.liaScript.c_str());
	Save.ScriptGlobals = ToSave(S.globals);
	Save.ScriptQuestSource = UTF8_TO_TCHAR(S.questSource.c_str());
	for (const auto& [Id, Shapes] : S.areas)
	{
		for (const VM::Shape& Sh : Shapes)
		{
			Save.ScriptAreas.Add({Id, Sh.round, Sh.a, Sh.b, Sh.c, Sh.d});
		}
	}
	for (const VM::SavedInstance& I : S.instances)
	{
		FEIScriptThread& T = Save.ScriptThreads.AddDefaulted_GetRef();
		T.Name = UTF8_TO_TCHAR(I.name.c_str());
		T.Source = UTF8_TO_TCHAR(I.source.c_str());
		T.bSourceKnown = true;
		T.Locals = ToSave(I.locals);
		T.bKilled = I.killed;
		T.bSleeping = I.sleeping;
		T.bWaiting = I.waiting;
		T.BlockIndex = I.blockIndex;
		T.SleepTicks = I.sleepTicks;
		T.Owner = I.owner;
		T.WaitLeft = I.waitLeft;
		T.PollLeft = I.pollLeft;
		T.WaitUnit = I.waitUnit;
		for (const VM::SavedFrame& F : I.frames)
		{
			T.Frames.Add({int32(F.i), F.loop, UTF8_TO_TCHAR(F.forVar.c_str()), [&F]{TArray<int64> Items;Items.Reserve(int32(F.items.size()));for(const auto Item:F.items)Items.Add(int64(Item));return Items;}(), int32(F.k), uint64(F.at)});
		}
	}
	ThreadsSaved = Save.ScriptThreads.Num();
	// vm.gd story_orders: the orders SleepUntilIdle waits on.
	for (const TPair<TWeakObjectPtr<AEIUnit>, FOrder>& Pair : Orders)
	{
		const AEIUnit* U = Pair.Key.Get();
		const FOrder& O = Pair.Value;
		if (!U || !U->IsAlive() || U->ScriptId == 0 || (O.State == 0 && O.Steps.IsEmpty())) continue;
		FEISavedScriptOrder& Row = Save.ScriptOrders.AddDefaulted_GetRef();
		Row.Unit = U->ScriptId;
		Row.State = O.State;
		Row.bRun = O.bRun;
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		const bool bImportedCast = O.ActiveImported.IsSet() &&
			O.ActiveImported->ImportedCommand == uint8(ei::godotimport::StoryCommandKind::Cast);
		const bool bOwnsCast = bImportedCast && AI && AI->IsCasting() && AI->CastOrders == O.ImportedCastOrder;
		Row.bMoving = O.State == 1 && AI && AI->IsOrdered() && !O.ActiveImported.IsSet();
		if (Row.bMoving)
		{
			Row.Goal = AI->ScriptMoveGoal();
			Row.bGoalRuns = U->bRunning;
		}
		if (!bImportedCast || bOwnsCast)
		{
			if (const AEIUnit* T = O.Target.Get()) Row.Target = T->ScriptId;
		}
		const auto SaveStep = [&](const FOrder::FStep& Step)
		{
			Row.Steps.Add({Step.bTurn, Step.Yaw, Step.Left, Step.Clip,
				Step.ImportedCommand, Step.Target, Step.Point, Step.bRun, Step.Spell});
		};
		// Only the original admitted command can be replayed as a story cast.
		// The spell subsystem already represents a cast that paid.
		if (O.ActiveImported.IsSet() && ImportedStepActive(*U, O) &&
			(!bImportedCast || (bOwnsCast && AI->CastPhaseNow() < 2)))
		{
			SaveStep(*O.ActiveImported);
		}
		for (const FOrder::FStep& Step : O.Steps) SaveStep(Step);
	}
	OrdersSaved = Save.ScriptOrders.Num();
}

FString UEIScriptSubsystem::OrdersText() const
{
	TArray<FString> Live;
	for (const TPair<TWeakObjectPtr<AEIUnit>, FOrder>& Pair : Orders)
	{
		const AEIUnit* U = Pair.Key.Get();
		if (!U) continue;
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		Live.Add(FString::Printf(TEXT("%lld s%d busy%d ordered%d act%d frozen%d move%d @%.1f,%.1f"), U->ScriptId, Pair.Value.State, IsScriptBusy(U) ? 1 : 0,
			AI && AI->IsOrdered() ? 1 : 0, U->InAction() ? 1 : 0, U->bActivityFrozen ? 1 : 0, AI ? int32(AI->GetMoveStatus()) : -1, U->GetActorLocation().X / 100.0, -U->GetActorLocation().Y / 100.0));
	}
	return FString::Join(Live, TEXT(" | "));
}

FString UEIScriptSubsystem::RestoredMovesText() const
{
	TArray<FString> Rows;
	for (const FRestoredMove& M : RestoredMoveLog)
		if (const AEIUnit* U = M.Unit.Get())
			Rows.Add(FString::Printf(TEXT("%lld left=%.1f busy%d"), U->ScriptId, FVector::Dist2D(U->GetActorLocation(), M.Goal) / 100.0, IsScriptBusy(U) ? 1 : 0));
	return FString::Join(Rows, TEXT(" | "));
}

bool UEIScriptSubsystem::RestoreThreads(const UEISaveGame& Save, bool bDeferOrders)
{
	bSceneRestoreFailed = false;
	if (Map.IsValid() && Save.bScriptSceneState)
	{
		std::vector<ei::navheight::ObjectChange> Changes;
		for (const FEISavedScriptObject& Object : Save.ScriptSceneObjects)
		{
			ei::navheight::ObjectChange Change; Change.nid = Object.Nid; Change.removed = Object.bRemoved;
			if (Object.bHasPosition) Change.position = Map->MovedObjectPosition(Object.Nid,{float(Object.Position.X),float(Object.Position.Y),float(Object.Position.Z)});
			Changes.push_back(Change);
		}
		if(!Map->RestoreQuerySceneChanges(Changes)){bSceneRestoreFailed=true;return false;}
		for(const auto& Change:Changes)
		{
			if (Change.removed) Objects.Remove(Change.nid);
			else if (Change.position) if (auto* Live = Objects.Find(Change.nid)) Live->Pos = FVector(Change.position->x,Change.position->y,Change.position->z);
			// A trap a script moved casts and wakes from where it stands (AUD-ec17d65).
			if (!Change.removed && Change.position) if (UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this)) Traps->MoveTrap(Change.nid, FVector(Change.position->x, Change.position->y, Change.position->z), Map->HeightAtEI(Change.position->x, Change.position->y));
		}
		for (const FEISavedScriptObject& Object : Save.ScriptSceneObjects)
		{
			if (Object.bImportHidden) if (auto* Live = Objects.Find(Object.Nid)) Live->bHidden = true;
		}
	}

	if (!Machine.IsValid() || !Save.bScriptState)
	{
		return false;
	}
	VM::SavedState S;
	S.hasLiaPatch = Save.bScriptLiaPatch;
	S.liaRevision = unsigned(FMath::Max(0, Save.ScriptLiaPatchRevision));
	S.liaScript = TCHAR_TO_UTF8(*Save.ScriptLiaPatchScript);
	S.globals = FromSave(Save.ScriptGlobals);
	S.questSource = TCHAR_TO_UTF8(*Save.ScriptQuestSource);
	for (const FEIScriptArea& A : Save.ScriptAreas)
	{
		S.areas[A.Id].push_back({A.bRound, A.A, A.B, A.C, A.D});
	}
	for (const FEIScriptThread& T : Save.ScriptThreads)
	{
		VM::SavedInstance I;
		I.name = TCHAR_TO_UTF8(*T.Name);
		I.source = TCHAR_TO_UTF8(*T.Source);
		I.sourcePresent = T.bSourceKnown || !T.Source.IsEmpty();
		I.locals = FromSave(T.Locals);
		I.killed = T.bKilled;
		I.sleeping = T.bSleeping;
		I.waiting = T.bWaiting;
		I.blockIndex = T.BlockIndex;
		I.sleepTicks = T.SleepTicks;
		I.owner = T.Owner;
		I.waitLeft = T.WaitLeft;
		I.pollLeft = T.PollLeft;
		I.waitUnit = T.WaitUnit;
		for (const FEIScriptFrame& F : T.Frames)
		{
			I.frames.push_back({size_t(FMath::Max(0, F.I)), F.bLoop, TCHAR_TO_UTF8(*F.ForVar),
				std::vector<int64_t>(F.Items.GetData(), F.Items.GetData() + F.Items.Num()), size_t(FMath::Max(0, F.K)), uint64_t(F.At)});
		}
		S.instances.push_back(std::move(I));
	}
	ThreadsDropped = Machine->restoreState(S);
	if (!Save.MissionState.IsEmpty())
	{
		if (EIMods::Current().missions.empty()) return false;
		EnsureMission();
		if (!Mission->restore(std::string(reinterpret_cast<const char*>(Save.MissionState.GetData()), Save.MissionState.Num()))) return false;
		MissionSources.Reset();
	}
	// A save that ran the side quest keeps its levers; one made without it starts them (AUD-94c3446).
	bQuestLeversPending = !SideQuestId.IsEmpty() && S.questSource != "q:" + std::string(TCHAR_TO_UTF8(*SideQuestId))
		&& Map.IsValid() && Map->QuestLeverStarts().Num() > 0;
	if (!bDeferOrders && !RestoreScriptOrders(Save)) return false;
	// story_compat.gd recover: the inspected story repairs after a load.
	RevengeAreas += Machine->recoverRevenge();
	VisibilityRefreshes += Machine->refreshSceneVisibility();
	ThreadsRestored = int32(Machine->instancesNow().size());
	bStarted = true;  // the restored instances replace the WorldScript start
	return true;
}

// Restore presentation only after the game mode restored detached actors and
// party order. AttachParticleSource carries the original script object ID.
static ei::scriptworldfx::Command ReadWorldFx(const FEISavedScriptFxCommand& Record)
{
	ei::scriptworldfx::Command Command;
	Command.name = TCHAR_TO_UTF8(*Record.Name);
	Command.id = Record.Id;
	Command.left = Record.MoveLeft;
	Command.x = Record.MoveAt.X;
	Command.y = Record.MoveAt.Y;
	Command.z = Record.MoveAt.Z;
	for (const FEIScriptValue& Arg : Record.Args) Command.args.push_back(FromSave(Arg));
	return Command;
}

bool UEIScriptSubsystem::RestoreWorldFx(const UEISaveGame& Save)
{
 if (!Save.bScriptWorldFx) return true; // old version1 archive: no implicit new WorldScript
 if (!Host.IsValid()) return false;
 std::vector<ei::scriptworldfx::Command> Commands;
 for (const FEISavedScriptFxCommand& Record : Save.ScriptWorldFx)
 {
  auto Command = ReadWorldFx(Record);
  Commands.push_back(std::move(Command));
 }
 ei::scriptworldfx::PreparedRestore Restored;
 if (!ei::scriptworldfx::prepareRestore(FxAuto,Save.ScriptFxAuto,Commands,Restored)) return false; // no mutation or arbitrary saved builtin dispatch
 // The sounds' own counter; an older save's shared one stands for it (its ids are taken from it).
 const int32 SavedSounds = Save.ScriptFxSoundAuto != 0 ? Save.ScriptFxSoundAuto : Save.ScriptFxAuto;
 if (!ei::scriptworldfx::validAuto(SavedSounds)) return false;
 ClearWorldFxRuntime();
 WorldFx=std::move(Restored.journal);
 FxAuto=Restored.next;
 FxSoundAuto=ei::scriptworldfx::restoredAuto(FxSoundAuto,SavedSounds);
 const TGuardValue<bool> ReplayGuard(bReplayingWorldFx,true);
 for (const auto& Command : WorldFx.commands())
  if (ei::scriptworldfx::localReplay(Command)) ReplayWorldFxCommand(Command);
 // RestoreThreads precedes scene creation. The weather actor exists here, after Spawn.
 if (Save.MissionWeather >= 0 && Save.MissionWeather <= 2 && FMath::IsFinite(Save.MissionWeatherFade))
  if (AEIRainSnow* Rain = AEIRainSnow::Find(this))
   Rain->SetMissionWeather(Save.MissionWeather, FMath::Clamp(Save.MissionWeatherFade, 0.f, 40.f), Save.MissionWeatherDelay);
 return true;
}

void UEIScriptSubsystem::WorldFxRecords(TArray<FEISavedScriptFxCommand>& Out, bool bSettleMotion) const
{
	Out.Reset();
	const AEIParticles* Particles = AEIParticles::Find(this);
	for (const ei::scriptworldfx::Source& Source : WorldFx.sources())
	{
		std::vector<ei::scriptworldfx::Command> Commands = Source.commands;
		ei::Vec3 At{};
		int32 Left = 0;
		// Only the latest move after attachment acts on the carrier offset.
		auto Motion = std::find_if(Commands.rbegin(), Commands.rend(), [](const auto& C) {
			return C.name == "MoveParticleSource" || C.name == "MovePointLight" ||
				C.name == "AttachParticleSource" || C.name == "AttachParticles";
		});
		bool bSampled = false;
		if (Motion != Commands.rend() && Motion->args.size() >= 5)
		{
			if (Motion->name == "MoveParticleSource" && Particles)
			{
				if (const int32* Fx = ParticleSources.Find(Source.id))
					bSampled = Particles->EffectMotion(*Fx, At, Left, true);
			}
			else if (Motion->name == "MovePointLight")
			{
				if (const auto* Light = Lights.FindRef(Source.id).Get())
				{
					At = EIUnreal::ToEI(Light->GetComponentLocation());
					if (const auto* Move = LightMoves.Find(Source.id)) Left = Move->Left;
					bSampled = true;
				}
			}
		}
		if (bSampled && bSettleMotion && ei::scriptworldfx::settleMotion(Commands, At.x, At.y, At.z, Left))
		{
			++MotionsSettled;
			bSampled = false;
		}
		for (const auto& Command : Commands)
		{
			FEISavedScriptFxCommand& Record = Out.AddDefaulted_GetRef();
			Record.Name = UTF8_TO_TCHAR(Command.name.c_str()); Record.Id = Command.id;
			if (bSampled && &Command == &*Motion)
			{
				Record.MoveLeft = Left;
				Record.MoveAt = FVector3f(At.x, At.y, At.z);
			}
			for (const auto& Arg : Command.args) Record.Args.Add(ToSave(Arg));
		}
	}
}

bool UEIScriptSubsystem::ApplyReplicaWorldFx(const TArray<FEISavedScriptFxCommand>& Records, AEIMapActor* InMap)
{
	if (!InMap || Machine.IsValid()) return false;
	if (Map.Get() != InMap)
	{
		ClearWorldFxRuntime();
		WorldFx.clear();
		Map = InMap;
	}
	EnsureReplicaHost();
	ei::scriptworldfx::Journal Wanted;
	for (const FEISavedScriptFxCommand& Record : Records)
	{
		auto Command = ReadWorldFx(Record);
		if (!Wanted.track(std::move(Command))) return false;  // a malformed journal changes nothing
	}
	const std::vector<ei::scriptworldfx::Command> Steps = ei::scriptworldfx::replicaSteps(WorldFx, Wanted);
	bReplicaWorldFx = true;
	if (Steps.empty()) return true;
	const TGuardValue<bool> ReplayGuard(bReplayingWorldFx, true);
	for (const auto& Command : Steps) ReplayWorldFxCommand(Command);  // the sound sources too: a guest has none of its own
	ReplicaFxSteps += int32(Steps.size());
	WorldFx = std::move(Wanted);
	return true;
}

bool UEIScriptSubsystem::RestoreScriptOrders(const UEISaveGame& Save)
{
	if (!Machine.IsValid() || !Save.bScriptState) return true;
	// Check representability before resuming any dependent wait. Dead or
	// absent actors and targets are intentionally skipped, just as in Godot.
	for (const FEISavedScriptOrder& Row : Save.ScriptOrders)
	{
		const AEIUnit* Unit = ById.FindRef(Row.Unit).Get();
		if (!Unit || !Unit->IsAlive()) continue;
		for (const FEISavedScriptStep& Step : Row.Steps)
		{
			if (!Step.ImportedCommand) continue;
			const AEIUnit* Target = Step.Target ? ById.FindRef(Step.Target).Get() : nullptr;
			if (Step.Target && (!Target || !Target->IsAlive())) continue;
			using ei::godotimport::StoryCommandKind;
			const auto Kind = StoryCommandKind(Step.ImportedCommand);
			bool bValid = Cast<AEIUnitAI>(Unit->GetController()) != nullptr;
			switch (Kind)
			{
			case StoryCommandKind::Move: bValid &= !Step.Point.ContainsNaN(); break;
			case StoryCommandKind::Attack:
			case StoryCommandKind::Follow: bValid &= Target && Target != Unit; break;
			case StoryCommandKind::Cast:
			{
				const ei::Database* Database = UEIGameDataSubsystem::Db(this);
				bValid &= !Step.Point.ContainsNaN() && Database &&
					ei::spells::parse(*Database, TCHAR_TO_UTF8(*Step.Spell)).proto;
				break;
			}
			default: bValid = false; break;
			}
			if (!bValid)
			{
				UE_LOG(LogTemp, Warning, TEXT("EI cannot restore imported story command %d for script unit %lld"),
					int32(Step.ImportedCommand), Row.Unit);
				bSceneRestoreFailed = true;
				return false;
			}
		}
	}
	// vm.gd restore: story_orders are commanded again (a dead or missing unit drops its row).
	// -EINoStoryOrders: the counterfactual without them (the audited failure).
	static const bool bNoOrders = FParse::Param(FCommandLine::Get(), TEXT("EINoStoryOrders"));
	for (const FEISavedScriptOrder& Row : Save.ScriptOrders)
	{
		AEIUnit* U = ById.FindRef(Row.Unit).Get();
		if (!U || !U->IsAlive()) continue;
		if (bNoOrders)
		{
			if (Row.bMoving) RestoredMoveLog.Add({U, Row.Goal, Row.bGoalRuns});
			continue;
		}
		FOrder& O = Orders.FindOrAdd(U);
		O.State = Row.State;
		O.bRun = Row.bRun;
		O.Target = Row.Target != 0 ? ById.FindRef(Row.Target) : TWeakObjectPtr<AEIUnit>();
		O.Steps.Reset();
		O.ActiveImported.Reset();
		for (const FEISavedScriptStep& Step : Row.Steps)
		{
			O.Steps.Add({Step.bTurn, Step.Yaw, Step.Left, Step.Clip,
				Step.ImportedCommand, Step.Target, Step.Point, Step.bRun, Step.Spell});
		}
		if (Row.bMoving) RestoredMoves.Add({U, Row.Goal, Row.bGoalRuns});
		if (Row.bMoving) RestoredMoveLog.Add({U, Row.Goal, Row.bGoalRuns});
		// PAR-2d9d1fc: a story Follow (State 6 with its leader) is commanded again, as the original's AIBrain::Save keeps
		// the Follow action and its target and Godot's vm.gd restore re-commands a saved "follow". The unit's saved calm is
		// the one from before the Follow (SaveNpcBehavior), which BeginStoryFollow keeps to give back when it ends.
		if (Row.State == 6 && !Row.bMoving && O.Steps.IsEmpty())
			if (AEIUnit* Leader = O.Target.Get(); Leader && Leader != U && Leader->IsAlive())
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController())) BeginStoryFollow(*U, *AI, *Leader, O);
		++OrdersRestored;
	}
	return true;
}

// GH-330: a zone entry restarts the zone's script, as game.exe's EnterZone does (ScriptResetZone).
void UEIScriptSubsystem::RestartZoneScripts()
{
	if (!Machine.IsValid()) return;
	Machine->resetZone();
	if (Mission && !Mission->reset()) EIMods::StopFormulas(this, TEXT("Mission Lua reset failed"));
	ClearWorldFxRuntime();
	WorldFx.clear();
	bStarted = true;
	++ZoneRestarts;
}
