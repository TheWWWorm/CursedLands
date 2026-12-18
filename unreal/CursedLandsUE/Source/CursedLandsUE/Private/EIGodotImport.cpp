// See EIGodotImport.h. handoff/records/save-import-2026-11-07.md has what comes
// across, what does not and how it was checked against real saves.
#include "EIGodotImport.h"

#include "Async/Async.h"
#include "Containers/Ticker.h"
#include "EIFormats.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIMenuGameMode.h"
#include "EIMessageBox.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIText.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "UnrealClient.h"

DEFINE_LOG_CATEGORY_STATIC(LogEIGodotImport, Log, All);

namespace EIGodotImport
{
namespace
{
using namespace ei::godotimport;

FString ImportWide(const std::string& S) { return UTF8_TO_TCHAR(S.c_str()); }
std::string ImportNarrow(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }

TArray<FString> WideList(const std::vector<std::string>& In)
{
	TArray<FString> Out;
	Out.Reserve(int32(In.size()));
	for (const std::string& S : In)
	{
		Out.Add(ImportWide(S));
	}
	return Out;
}

template <typename T>
auto ToArray(const std::vector<T>& In)
{
	// std::int64_t is long on Android, UE's int64 long long: the array holds UE's type.
	using E = std::conditional_t<std::is_same_v<T, std::int64_t>, int64, std::conditional_t<std::is_same_v<T, std::uint64_t>, uint64, T>>;
	TArray<E> Out;
	Out.Reserve(int32(In.size()));
	for (const T& V : In) Out.Add(E(V));
	return Out;
}

FVector Cm(float X, float Y, float Z = 0.0f)
{
	return FVector(X * 100.0, -Y * 100.0, Z * 100.0);
}

FEIScriptValue FromValue(const ScriptValue& V)
{
	FEIScriptValue Out;
	Out.Kind = V.kind;
	Out.Num = V.num;
	Out.Str = ImportWide(V.str);
	Out.Obj = V.obj;
	Out.Group = ToArray(V.group);
	return Out;
}

TMap<FString, FEIScriptValue> FromValues(const std::map<std::string, ScriptValue>& In)
{
	TMap<FString, FEIScriptValue> Out;
	for (const auto& [K, V] : In)
	{
		Out.Add(ImportWide(K), FromValue(V));
	}
	return Out;
}

TMap<FString, int32> FromBag(const std::vector<std::pair<std::string, int>>& In)
{
	TMap<FString, int32> Out;
	for (const auto& [K, N] : In)
	{
		Out.FindOrAdd(ImportWide(K)) += N;
	}
	return Out;
}

FEISavedUnit FromUnit(const Unit& U)
{
	FEISavedUnit S;
	S.bPresent = U.present;
	S.bImportUntouched = U.untouched;
	S.bImportGround = U.groundPoint && !U.noPosition;
	S.bImportNoPosition = U.noPosition;
	S.bImportPools = U.recomputePools;
	S.bScriptHidden = U.scriptHidden;
	S.ImportPlacement = U.placement;
	S.ImportMode = uint8(U.scriptMode);
	S.ImportPoint = FVector2D(U.scriptX, U.scriptY);
	S.ImportRadius = U.scriptRadius;
	S.ImportStay = U.scriptStay;
	S.bImportUm = U.hasUm;
	S.ImportUmFight = uint8(U.umFight);
	S.bImportUmSuspicion = U.umSuspicion;
	S.bImportUmCorpse = U.umCorpse;
	S.ImportUmFear = U.umFear;
	S.Location = Cm(U.x, U.y);
	S.Yaw = U.yaw;
	S.HP = U.hp;
	S.Mana = U.mana;
	S.bDead = U.dead;
	S.bLooted = U.looted;
	S.bRunning = U.running;
	S.Side = U.side;
	S.bControlled = U.controlled;
	S.TameStage = U.tameStage;
	S.bHasPetState = true;
	S.bPet = U.petRecord;
	S.TameSide = U.tameSide;
	S.TameOriginalSide = U.tameOriginalSide;
	S.PeaceSides = ToArray(U.peaceSides);
	S.Merc = U.merc;
	S.VillageSide = U.villageSide;
	S.Prototype = ImportWide(U.prototype);
	S.MobName = ImportWide(U.mobName);
	S.LookTemplate = ImportWide(U.lookTemplate);
	S.LookTexture = ImportWide(U.lookTexture);
	S.LookParts = WideList(U.lookParts);
	S.LookComplexion = FVector(U.lookComplexion[0], U.lookComplexion[1], U.lookComplexion[2]);
	S.bZoneUnit = U.zoneUnit;
	S.bRoster = U.roster;
	S.bPending = U.pending;
	S.bTravelWaiting = U.travelWaiting;
	S.TravelWaitingZone = ImportWide(U.travelWaitingZone);
	S.bDismissedMerc = U.dismissedMerc;
	S.bPetRecord = U.petRecord;
	S.PetParty = ImportWide(U.petParty);
	S.ImportStats = ToArray(U.importStats);
	S.DisplayName = ImportWide(U.displayName);
	S.bGear = U.gear;
	S.Gait = U.gait;
	S.PhaseZone = ImportWide(U.phaseZone);
	S.PhaseLock = U.phaseLock;
	S.PhaseCooldown = U.phaseCooldown;
	S.PhaseClip = ImportWide(U.phaseClip);
	S.PhaseKind = U.phaseKind;
	S.PhaseBlowIn = U.phaseBlowIn;
	S.PhaseBlowParty = U.phaseBlowParty;
	S.PhaseBlowSpawn = U.phaseBlowSpawn;
	const float ReachSquaredCm = U.phaseBlowReach2 * FMath::Square(100.0f);
	S.PhaseBlowReach2 = U.phaseBlowReach2 >= 0.0f && FMath::IsFinite(ReachSquaredCm) ? ReachSquaredCm : -1.0f;
	S.bPhaseBlowLands = U.phaseBlowLands;
	S.bPhaseBlowBackstab = U.phaseBlowBackstab;
	S.PhaseBlowAim = U.phaseBlowAim;
	S.PhaseCastBarParty = U.phaseCastParty;
	S.PhaseCastBarSpawn = U.phaseCastSpawn;
	S.PhaseCastBarLeft = U.phaseCastLeft;
	S.AttackParty = U.attackParty;
	S.AttackSpawn = U.attackSpawn;
	S.NoticedParty = ToArray(U.noticedParty);
	S.NoticedSpawn = ToArray(U.noticedSpawn);
	S.bCalmBusy = U.calmBusy;
	for (const Glance& G : U.calmLook)
	{
		FEISavedGlance& Out = S.CalmLook.AddDefaulted_GetRef();
		Out.Yaw = G.yaw;
		Out.Hold = G.hold;
		Out.TurnRate = G.turnRate;
		Out.bRest = G.rest;
	}
	S.CalmUntilLeft = U.calmUntilLeft;
	S.bCalmWalk = U.calmWalk;
	S.CalmWalkTo = Cm(U.calmWalkX, U.calmWalkY);
	S.bAggressive = U.aggressive;
	S.FollowParty = U.followParty;
	S.FollowSpawn = U.followSpawn;
	S.PartFractions = ToArray(U.partFractions);
	S.PartStates = ToArray(U.partStates);
	S.Loot = WideList(U.loot);
	S.bItems = U.items;
	S.QuickItems = WideList(U.quickItems);
	S.QuestItems = WideList(U.questItems);
	for (const Effect& E : U.effects)
	{
		FEISavedEffect& Out = S.Effects.AddDefaulted_GetRef();
		Out.Name = ImportWide(E.name);
		Out.Ticks = E.ticks;
		Out.DmgMul = E.dmgMul;
		Out.HpMul = E.hpMul;
		Out.ActionsAdd = E.actionsAdd;
		Out.RegenMul = E.regenMul;
		Out.Armor = E.armor;
		Out.Resist = ImportWide(E.resist);
		Out.bNoCast = E.noCast;
		Out.Sense = E.sense;
		Out.SenseAdd = E.senseAdd;
		Out.Detect = E.detect;
		Out.DetectAdd = E.detectAdd;
		Out.Code = ImportWide(E.code);
		Out.K = E.k;
	}
	S.bPocketsRolled = U.pocketsRolled;
	S.Pockets = WideList(U.pockets);
	S.Experience = U.experience;
	S.TotalExperience = U.totalExperience;
	S.ExperienceDebt = U.experienceDebt;
	S.PetXp.bPresent = U.petXp.present;
	S.PetXp.Strength = U.petXp.strength;
	S.PetXp.Dexterity = U.petXp.dexterity;
	S.PetXp.Intelligence = U.petXp.intelligence;
	S.PetXp.HealthPerk = U.petXp.healthPerk;
	S.PetXp.ManaPerk = U.petXp.manaPerk;
	S.Skills = ToArray(U.skills);
	S.TrainedPerks = WideList(U.trainedPerks);
	S.TrainingRefundCredit = U.refundCredit;  // training_refund.gd, prepared (AUD-4ae3f87)
	S.CampChoice = ImportWide(U.campChoice);  // the LiA clerk receipt, its lifetime-XP repair done (AUD-c4f7d0d)
	S.Grants = ToArray(U.grants);
	S.Build = FVector(U.build[0], U.build[1], U.build[2]);
	S.Spells = WideList(U.spells);
	S.bSpells = U.hasSpells;
	S.Armors = WideList(U.armors);
	S.Weapons = WideList(U.weapons);
	S.WeaponSlots = WideList(U.weaponSlots);
	S.ArmorWear = ToArray(U.armorWear);
	S.WeaponWear = ToArray(U.weaponWear);
	S.Hostility = ToArray(U.hostility);
	S.LogicIdx = U.logicIdx;
	S.bAlerted = U.alerted;
	S.AlarmLeft = U.alarmLeft;
	S.PoolLeft = U.poolLeft;
	const Suspicion& W = U.suspicion;
	FEISavedSuspicion& Out = S.Suspicion;
	Out.bHas = W.has;
	Out.bActive = W.active;
	Out.bBusy = W.busy;
	Out.Pos = FVector2D(W.x, W.y);
	Out.Dest = FVector2D(W.destX, W.destY);
	Out.L0 = W.l0;
	Out.Delta = W.delta;
	Out.M = W.m;
	Out.Age0 = W.age0;
	Out.AgeLast = W.ageLast;
	Out.LookYaw = ToArray(W.lookYaw);
	Out.LookTicks = ToArray(W.lookTicks);
	Out.OrderKind = W.orderKind;
	Out.GlanceYaw = W.glanceYaw;
	Out.GlanceLeft = W.glanceLeft;
	Out.bCorpse = W.corpse;
	Out.PendingCorpses = ToArray(W.pendingCorpses);
	Out.SeenCorpses = ToArray(W.seenCorpses);
	S.bSupportPost = U.supportPost;
	S.SupportPostFrom = FVector2D(U.postFromX, U.postFromY);
	S.SupportPostTo = FVector2D(U.postToX, U.postToY);
	return S;
}

// What a zone's snapshot and the save's top level share.
void FillZone(UEISaveGame& Save, const Zone& Z)
{
	Save.Map = ImportWide(Z.map);
	Save.Mob = ImportWide(Z.mob);
	Save.Zone = ImportWide(Z.id);
	Save.AddedMobs = WideList(Z.addedMobs);
	Save.Units.Reset(int32(Z.units.size()));
	for (const Unit& U : Z.units)
	{
		Save.Units.Add(FromUnit(U));
	}
	// LMP heroes' bodies (AUD-37e8e0c): RestoreLmpBodies spawns them dead, their owner's to loot.
	for (const Unit& U : Z.lmpBodies)
	{
		FEISavedUnit& B = Save.LmpBodies.Add_GetRef(FromUnit(U));
		B.LmpBodyOwner = U.lmpOwner;
		B.bDead = true;
	}
	for (const Unit& U : Z.detached)
	{
		Save.DetachedUnits.Add(FromUnit(U));
	}
	for (const Lever& L : Z.levers)
	{
		FEISavedLever& Out = Save.Levers.AddDefaulted_GetRef();
		Out.Nid = L.nid;
		Out.State = L.state;
		Out.T = L.t;
		Out.bEnabled = L.enabled;
		Out.bLegacyUse = !L.exactUse;
		Out.Science = ToArray(L.science);
		if (L.motion.kind != LeverMotion::None)
		{
			Out.MotionKind = L.motion.kind == LeverMotion::Fast ? FEISavedLever::FastMotion : FEISavedLever::OrdinaryMotion;
			Out.MotionFrom = L.motion.from;
			Out.MotionTarget = L.motion.target;
			Out.MotionTicks = L.motion.ticks;
			Out.MotionElapsed = L.motion.elapsed;
			Out.MotionPhysical = L.motion.physical;
			Out.MotionFastTotal = L.motion.fastTotal;
		}
	}
	for (const Trap& T : Z.traps)
	{
		FEISavedTrap& Out = Save.Traps.AddDefaulted_GetRef();
		Out.Nid = T.nid;
		Out.bActive = T.active;
		Out.Timer = T.timer;
		Out.Mask = T.mask;
		Out.bHasMask = T.hasMask;
	}
	Save.Tornadoes.Reset();
	for (float V : Z.tornadoes) Save.Tornadoes.Add(V);
	for (const Pool& P : Z.pools)
	{
		FEISavedPool& Out = Save.Pools.AddDefaulted_GetRef();
		Out.X = P.x; Out.Y = P.y; Out.R = P.r; Out.Life = P.life; Out.Fade = P.fade;
		Out.Alpha = P.alpha; Out.Code = P.code; Out.Turn = P.turn; Out.Angle = P.angle; Out.Age = P.age;
	}
	for (const Spell& P : Z.runningSpells)
	{
		FEISavedSpell& Out = Save.RunningSpells.AddDefaulted_GetRef();
		Out.Kind = P.kind;
		Out.Spell = ImportWide(P.spell);
		Out.Caster = P.caster;
		Out.Target = P.target;
		Out.Point = Cm(P.pointX, P.pointY);
		Out.Pos = Cm(P.posX, P.posY, P.posZ);
		Out.Dir = FVector2D(P.dirX, -P.dirY);  // Unreal axes, as the point (port audit AUD-3dd57d6)
		Out.Counter = P.counter;
		Out.Left = P.left;
		Out.bHit = P.hit;
		Out.Ticks = P.ticks;
		Out.Seconds = P.seconds;
		Out.Radius = P.radius;
		Out.Span = FVector(P.spanX, P.spanY, P.spanZ);
		Out.bWall = P.wall;
	}
	for (const Water& W : Z.water)
	{
		Save.WaterLevels.Add(W.material, FVector(W.ticks, W.offset, W.step));
	}
	Save.Diplomacy = ToArray(Z.diplomacy);
	if (Z.alarms)
	{
		for (int32 I = 0; I < 5; ++I)
		{
			Save.AlarmOn.Add(Z.alarmOn[I]);
			Save.AlarmTime.Add(Z.alarmTime[I]);
			Save.AlarmPos.Add(Cm(Z.alarmX[I], Z.alarmY[I]));
		}
	}
	Save.bScriptState = Z.scriptState;
	Save.bTimeFixed = Z.timeFixed;
	Save.bScriptLiaPatch = Z.liaPatch;
	Save.ScriptLiaPatchRevision = Z.liaRevision;
	Save.ScriptLiaPatchScript = ImportWide(Z.liaScript);
	Save.ScriptQuestSource = ImportWide(Z.questSource);
	Save.QuestRecording = ImportWide(Z.questRecording);
	Save.ScriptGlobals = FromValues(Z.globals);
	// AUD-00afbe9: the script's particle sources, lights and bolts replay at load as a native save's do (RestoreWorldFx);
	// before, none came back while the threads that clean them up resumed.
	Save.bScriptWorldFx = Z.fxState || Z.scriptState;
	Save.ScriptFxAuto = Z.fxAuto;
	for (const FxCommand& C : Z.fx)
	{
		FEISavedScriptFxCommand& Out = Save.ScriptWorldFx.AddDefaulted_GetRef();
		Out.Name = ImportWide(C.name);
		Out.Id = C.id;
		for (const ScriptValue& V : C.args) Out.Args.Add(FromValue(V));
	}
	for (const ScriptArea& A : Z.areas)
	{
		Save.ScriptAreas.Add({A.id, A.round, A.a, A.b, A.c, A.d});
	}
	for (const ScriptThread& T : Z.threads)
	{
		FEIScriptThread& Out = Save.ScriptThreads.AddDefaulted_GetRef();
		Out.Name = ImportWide(T.name);
		Out.Source = ImportWide(T.source);
		Out.bSourceKnown = T.sourcePresent;
		Out.Locals = FromValues(T.locals);
		Out.bKilled = T.killed;
		Out.bSleeping = T.sleeping;
		Out.bWaiting = T.waiting;
		Out.BlockIndex = T.blockIndex;
		Out.SleepTicks = T.sleepTicks;
		Out.WaitLeft = T.waitLeft;
		Out.PollLeft = T.pollLeft;
		Out.WaitUnit = T.waitUnit;
		for (const ScriptFrame& F : T.frames)
		{
			Out.Frames.Add({F.i, F.loop, ImportWide(F.forVar), ToArray(F.items), F.k});
		}
	}
	// Godot's save has no owner link from a trigger body to the watcher that dispatched it, so a body's KillScript
	// after the import stopped only the body and the watcher kept dispatching (port audit AUD-12c6fd9). A body
	// (EIScript.cpp dispatch: killed, with frames) belongs to its script's one live watcher; with none or several
	// left, the link stays unknown.
	const int32 First = Save.ScriptThreads.Num() - int32(Z.threads.size());
	for (int32 B = First; B < Save.ScriptThreads.Num(); ++B)
	{
		FEIScriptThread& Body = Save.ScriptThreads[B];
		if (!Body.bKilled || Body.Frames.IsEmpty() || Body.Name == TEXT("WorldScript")) continue;
		int32 Watcher = -1, Watchers = 0;
		for (int32 W = First; W < Save.ScriptThreads.Num(); ++W)
		{
			const FEIScriptThread& T = Save.ScriptThreads[W];
			if (W != B && !T.bKilled && T.Name == Body.Name) { Watcher = W; ++Watchers; }  // FEIScriptThread::Owner: an index into ScriptThreads
		}
		if (Watchers == 1) Body.Owner = Watcher;
	}
	TMap<int64, int32> StoryOrderRows;
	for (const StoryCommand& Command : Z.storyOrders)
	{
		int32* Found = StoryOrderRows.Find(Command.actor);
		if (!Found)
		{
			Found = &StoryOrderRows.Add(Command.actor, Save.ScriptOrders.AddDefaulted());
			Save.ScriptOrders[*Found].Unit = Command.actor;
		}
		FEISavedScriptOrder& Row = Save.ScriptOrders[*Found];
		FEISavedScriptStep& Step = Row.Steps.AddDefaulted_GetRef();
		if (Command.kind == StoryCommandKind::Turn)
		{
			Step.bTurn = true;
			Step.Yaw = Command.yaw;
		}
		else if (Command.kind == StoryCommandKind::Clip)
		{
			Step.Clip = ImportWide(Command.name);
		}
		else
		{
			Step.ImportedCommand = uint8(Command.kind);
			Step.Target = Command.target;
			Step.Point = Cm(Command.x, Command.y);
			Step.bRun = Command.run;
			Step.Spell = ImportWide(Command.name);
		}
		if (Command.kind != StoryCommandKind::Clip) Row.State = 1;
	}
	for (const Quest& Q : Z.quests)
	{
		FEISavedQuest& Out = Save.Quests.AddDefaulted_GetRef();
		Out.Id = ImportWide(Q.id);
		Out.Kinds = WideList(Q.kinds);
		Out.Args = WideList(Q.args);
		Out.Args2 = ToArray(Q.args2);
		for (const bool B : Q.done)
		{
			Out.Done.Add(B);
		}
		Out.bDefined = Q.defined;
		Out.bFinished = Q.finished;
		Out.Cur = Q.cur;
	}
	Save.bScriptSceneState = Z.sceneState;
	for (const SceneObject& O : Z.sceneObjects)
	{
		FEISavedScriptObject& Out = Save.ScriptSceneObjects.AddDefaulted_GetRef();
		Out.Nid = O.nid;
		Out.bRemoved = O.removed;
		Out.bImportHidden = O.hidden;
		Out.bHasPosition = O.hasPosition;
		// The script's SetCP point as Godot recorded it (replay "moved": original metres, original Y, the
		// height over the ground), the units a native save keeps and the map's object API takes.
		Out.Position = FVector(O.x, O.y, O.z);
	}
}

// A slot's three files in `Directory`.
bool SlotFree(const FString& Directory, const FString& Slot)
{
	IFileManager& Files = IFileManager::Get();
	return !Files.FileExists(*FPaths::Combine(Directory, Slot + TEXT(".sav")))
		&& !Files.FileExists(*FPaths::Combine(Directory, Slot + TEXT(".info.sav")))
		&& !Files.FileExists(*FPaths::Combine(Directory, Slot + TEXT(".shot.png")));
}

FString CampaignFolder(const FString& Campaign)
{
	const FString Base = FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"));
	return Campaign == TEXT("lost_in_astral") ? FPaths::Combine(Base, TEXT("lost_in_astral")) : Base;
}

FString MarkerPath() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"), TEXT("godot_import.txt")); }
FString ReportPath() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("SaveGames"), TEXT("godot_import_report.txt")); }

struct FLedger
{
	TSet<FString> Done;   // campaigns whose first pass ran
	TSet<FString> Files;  // saveLedgerKey of each file looked at
};

FLedger ReadLedger()
{
	FLedger L;
	TArray<FString> Lines;
	if (FFileHelper::LoadFileToStringArray(Lines, *MarkerPath()))
	{
		for (const FString& Line : Lines)
		{
			if (Line.StartsWith(TEXT("done ")))
			{
				L.Done.Add(Line.Mid(5));
			}
			else if (Line.StartsWith(TEXT("file ")))
			{
				L.Files.Add(Line.Mid(5));
			}
		}
	}
	return L;
}

bool WriteLedger(const FLedger& L)
{
	TArray<FString> Lines;
	Lines.Add(TEXT("EIGODOTIMPORT 1"));
	for (const FString& C : L.Done)
	{
		Lines.Add(TEXT("done ") + C);
	}
	for (const FString& F : L.Files)
	{
		Lines.Add(TEXT("file ") + F);
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(MarkerPath()), true);
	// A half-written marker must not read as a finished run.
	const FString Temporary = MarkerPath() + TEXT(".pending");
	return FFileHelper::SaveStringArrayToFile(Lines, *Temporary, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM)
		&& IFileManager::Get().Move(*MarkerPath(), *Temporary, true, true);
}

// Godot's data folders: -EIGodotUserDir first (tests and players with an unusual install).
TArray<FString> UserDirs()
{
	TArray<FString> Out;
	FString Given;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIGodotUserDir="), Given, false) && !Given.IsEmpty())
	{
		Out.Add(Given);
		return Out;
	}
	Environment Env;
#if PLATFORM_WINDOWS
	Env.windows = true;
#else
	Env.windows = false;
#endif
#if PLATFORM_MAC
	Env.mac = true;
#endif
	Env.appData = ImportNarrow(FPlatformMisc::GetEnvironmentVariable(TEXT("APPDATA")));
	Env.xdgDataHome = ImportNarrow(FPlatformMisc::GetEnvironmentVariable(TEXT("XDG_DATA_HOME")));
	Env.home = ImportNarrow(FPlatformMisc::GetEnvironmentVariable(TEXT("HOME")));
	Env.exeDir = ImportNarrow(FPaths::ConvertRelativePathToFull(FPlatformProcess::BaseDir()));
	for (const std::string& Dir : godotUserDirs(Env))
	{
		const FString Folder = ImportWide(Dir);
		if (IFileManager::Get().DirectoryExists(*FPaths::Combine(Folder, TEXT("saves"))))
		{
			Out.Add(Folder);
		}
	}
	return Out;
}

// A file found in Godot's folders.
struct FSource
{
	FString Campaign, Directory, Slot, Relative;
	bool bProfile = false;
	uint64 Size = 0;
	int64 Modified = 0;
};

// The ledger's key of a source (its full path), and the older root-less key a ledger may still hold.
FString LedgerKey(const FSource& S)
{
	const FString Full = FPaths::ConvertRelativePathToFull(FPaths::Combine(S.Directory, S.Slot + TEXT(".sav")));
	return ImportWide(sourceLedgerKey(ImportNarrow(S.Campaign), ImportNarrow(Full), S.Size, S.Modified));
}
FString LegacyLedgerKey(const FSource& S)
{
	return ImportWide(saveLedgerKey(ImportNarrow(S.Campaign), ImportNarrow(S.Relative), S.Size, S.Modified));
}

void FindIn(const FString& Directory, const FString& Campaign, const FString& RelativeBase, bool bProfile, TArray<FSource>& Out)
{
	TArray<FString> Files;
	IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.sav")), true, false);
	Files.Sort();
	for (const FString& F : Files)
	{
		if (F.EndsWith(TEXT(".info.sav")))
		{
			continue;
		}
		FSource S;
		S.Campaign = Campaign;
		S.Directory = Directory;
		S.Slot = FPaths::GetBaseFilename(F);
		S.Relative = FPaths::Combine(RelativeBase, F);
		S.bProfile = bProfile;
		const FString Path = FPaths::Combine(Directory, F);
		const int64 Bytes = IFileManager::Get().FileSize(*Path);
		S.Size = Bytes > 0 ? uint64(Bytes) : 0;
		S.Modified = IFileManager::Get().GetTimeStamp(*Path).ToUnixTimestamp();
		Out.Add(S);
	}
}

TArray<FSource> FindSources(const FString& Campaign, const TArray<FString>& Users)
{
	TArray<FSource> Out;
	for (const FString& User : Users)
	{
		const FString Rel = Campaign == TEXT("lost_in_astral") ? TEXT("saves/lost_in_astral") : TEXT("saves");
		const FString Base = FPaths::Combine(User, Rel);
		FindIn(Base, Campaign, Rel, false, Out);
		// ModStore.save_directory: a named rules profile keeps its saves in mods/<id>.
		TArray<FString> Profiles;
		IFileManager::Get().FindFiles(Profiles, *FPaths::Combine(Base, TEXT("mods"), TEXT("*")), false, true);
		Profiles.Sort();
		for (const FString& P : Profiles)
		{
			FindIn(FPaths::Combine(Base, TEXT("mods"), P), Campaign, FPaths::Combine(Rel, TEXT("mods"), P), true, Out);
		}
	}
	return Out;
}

// The folder holding a campaign's game files: the running game's, one remembered by this
// port, or one the Godot version's settings.cfg names ("[games]" key = "folder").
FString RootFor(const FString& Campaign, const FString& RunningCampaign, const FString& RunningRoot)
{
	if (Campaign == RunningCampaign)
	{
		return RunningRoot;
	}
	FString Given;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIGodotImportRoot2="), Given, false) && !Given.IsEmpty())
	{
		return Given;
	}
	const FString GodotRoot = UEIGameDataSubsystem::GodotRoot(Campaign);
	if (!GodotRoot.IsEmpty()) return GodotRoot;
	TArray<FString> Lines;
	if (FFileHelper::LoadFileToStringArray(Lines, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EICampaignRoots.cfg"))))
	{
		for (const FString& Line : Lines)
		{
			FString Key, Root;
			if (Line.Split(TEXT("="), &Key, &Root) && Key == Campaign && IFileManager::Get().DirectoryExists(*Root)) return Root;
		}
	}
	if (FFileHelper::LoadFileToStringArray(Lines, *FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("Config"), TEXT("EIWikiRoots.txt"))))
	{
		for (const FString& Line : Lines)
		{
			FString K, V;
			if (Line.Split(TEXT("="), &K, &V) && K == Campaign && IFileManager::Get().DirectoryExists(*V))
			{
				return V;
			}
		}
	}
	for (const FString& User : UserDirs())
	{
		if (FFileHelper::LoadFileToStringArray(Lines, *FPaths::Combine(User, TEXT("settings.cfg"))))
		{
			bool bGames = false;
			for (const FString& Line : Lines)
			{
				bGames = Line.StartsWith(TEXT("[")) ? Line.TrimEnd() == TEXT("[games]") : bGames;
				FString K, V;
				if (bGames && Line.Split(TEXT("="), &K, &V) && K.TrimStartAndEnd() == Campaign)
				{
					V = V.TrimStartAndEnd().TrimQuotes();
					if (IFileManager::Get().DirectoryExists(*V))
					{
						return V;
					}
				}
			}
		}
	}
	return FString();
}

// One save, decoded and mapped on the worker, written on the game thread.
struct FPrepared
{
	FSource Source;
	Result Mapped;
	bool bDamaged = false;
	DamageCause Cause = DamageCause::Undecodable;  // with bDamaged: whether the next pass tries it again
	bool bTooLarge = false;
	FString Error;
	TArray<uint8> Info, Shot;
};

constexpr int64 MaxSaveBytes = int64(512) * 1024 * 1024;

void Prepare(FPrepared& P, Context* Ctx)
{
	const FString Path = FPaths::Combine(P.Source.Directory, P.Source.Slot + TEXT(".sav"));
	if (IFileManager::Get().FileSize(*Path) > MaxSaveBytes)
	{
		P.bDamaged = true;
		P.Cause = DamageCause::TooLarge;
		P.Error = TEXT("the file is too large");
		return;
	}
	TArray<uint8> Bytes;
	if (!FFileHelper::LoadFileToArray(Bytes, *Path, FILEREAD_Silent))
	{
		P.bDamaged = true;
		P.Cause = DamageCause::Unreadable;
		P.Error = TEXT("the file could not be read");
		return;
	}
	const ei::godotvariant::Decoded D = ei::godotvariant::decodeFile(Bytes.GetData(), size_t(Bytes.Num()));
	if (!D.ok)
	{
		P.bDamaged = true;
		P.Cause = DamageCause::Undecodable;
		P.Error = ImportWide(D.error);
		return;
	}
	if (!Ctx)
	{
		P.bDamaged = true;
		P.Cause = DamageCause::NoGameFiles;
		P.Error = TEXT("no game files for this campaign");
		return;
	}
	P.Mapped = mapCampaign(D.value, *Ctx);
	if (P.Mapped.ok())
	{
		FFileHelper::LoadFileToArray(P.Info, *FPaths::Combine(P.Source.Directory, P.Source.Slot + TEXT(".info.sav")), FILEREAD_Silent);
		const FString ShotPath = FPaths::Combine(P.Source.Directory, P.Source.Slot + TEXT(".shot.png"));
		if (IFileManager::Get().FileSize(*ShotPath) <= 16 * 1024 * 1024)
		{
			FFileHelper::LoadFileToArray(P.Shot, *ShotPath, FILEREAD_Silent);
		}
	}
}

FString Translated(const char* Key) { return EIText::T(*ImportWide(Key)); }

// The save's quick or auto slot under another name keeps what the list showed.
FString ProtectedName(const FString& Slot, const FString& Campaign, const UEIGameDataSubsystem* Data)
{
	const bool bQuick = Slot == TEXT("quick") || Slot == TEXT("saveq");
	const bool bAuto = Slot == TEXT("autosave") || Slot == TEXT("savea") || Slot == TEXT("saveb");
	if (!bQuick && !bAuto)
	{
		return FString();
	}
	// The open game's line in its language, whichever campaign the save is from (both campaigns' text archives are the
	// same language edition), else the remake's translation (PAR-9a45d29: before, the other campaign's save and a
	// closed data set got the English literal, baked into its .info.sav).
	(void)Campaign;
	FString Text;
	if (Data && Data->IsOpen())
	{
		Text = const_cast<UEIGameDataSubsystem*>(Data)->TextLine(bQuick ? TEXT("string save_quick") : TEXT("string save_auto_enter"));
	}
	return Text.IsEmpty() ? EIText::T(bQuick ? TEXT("QUICK SAVE") : TEXT("Autosave (when entering)")) : Text;
}

// The slot's files on the game thread. False leaves nothing behind.
bool WriteSlot(const FPrepared& P, const UEIGameDataSubsystem* Data, FString& OutSlot, FString& OutError)
{
	const Archive& A = P.Mapped.archive;
	const FString Campaign = P.Source.Campaign;
	const FString Directory = CampaignFolder(Campaign);
	IFileManager::Get().MakeDirectory(*Directory, true);
	// The same slot name when it is free and fit; a saved game from a rules profile, or one whose
	// name is taken, gets a new one (SaveInfo.new_slot) and keeps its shown name.
	FString Slot = ImportWide(safeSlot(ImportNarrow(P.Source.Slot)));
	if (Slot.IsEmpty() || P.Source.bProfile || !SlotFree(Directory, Slot))
	{
		TArray<FString> Files;
		IFileManager::Get().FindFiles(Files, *FPaths::Combine(Directory, TEXT("*.sav")), true, false);
		std::vector<std::string> Names;
		for (const FString& F : Files)
		{
			if (!F.EndsWith(TEXT(".info.sav")))
			{
				Names.push_back(ImportNarrow(FPaths::GetBaseFilename(F)));
			}
		}
		Slot = ImportWide(ei::saves::newSlot(Names));
		while (!SlotFree(Directory, Slot))
		{
			Names.push_back(ImportNarrow(Slot));
			Slot = ImportWide(ei::saves::newSlot(Names));
		}
	}
	UEISaveGame* Save = NewObject<UEISaveGame>();
	FillSave(*Save, A, FString());
	const FString Storage = Campaign == TEXT("lost_in_astral") ? FPaths::Combine(TEXT("lost_in_astral"), Slot) : Slot;
	if (!UGameplayStatics::SaveGameToSlot(Save, Storage, 0))
	{
		OutError = TEXT("the slot could not be written");
		return false;
	}
	ei::saves::Info Info = P.Info.Num() > 0 ? ei::saves::readInfo(ei::Bytes(P.Info.GetData(), P.Info.GetData() + P.Info.Num())) : ei::saves::Info();
	if (!Info.valid)
	{
		Info.gtime = float(A.gameHours);
		Info.zone = A.current.id;
		Info.time = uint32(FMath::Max<int64>(P.Source.Modified, 0));
	}
	std::string Clean;
	Info.name = !Info.name.empty() && ei::saves::renameName(Info.name, Clean) ? Clean : std::string();
	if (Info.name.empty() && Slot != P.Source.Slot)
	{
		Info.name = ImportNarrow(ProtectedName(P.Source.Slot, Campaign, Data));
	}
	const ei::Bytes InfoBytes = ei::saves::writeInfo(Info);
	if (!FFileHelper::SaveArrayToFile(TArrayView<const uint8>(InfoBytes.data(), int32(InfoBytes.size())), *FPaths::Combine(Directory, Slot + TEXT(".info.sav"))))
	{
		OutError = TEXT("the slot's name and date could not be written");
		UGameplayStatics::DeleteGameInSlot(Storage, 0);
		return false;
	}
	// A picture only if it is one.
	static const uint8 PngMark[8] = {0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
	if (P.Shot.Num() > 8 && FMemory::Memcmp(P.Shot.GetData(), PngMark, 8) == 0)
	{
		FFileHelper::SaveArrayToFile(P.Shot, *FPaths::Combine(Directory, Slot + TEXT(".shot.png")));
	}
	OutSlot = Slot;
	return true;
}

// The run: its sources, the worker's current save and what is known so far.
struct FRun : TSharedFromThis<FRun>
{
	TArray<FSource> Sources;
	TMap<FString, FString> Roots;
	TSet<FString> Campaigns;  // those whose first pass this run completes
	FLedger Ledger;
	FReport Report;
	int32 Next = 0;
	TSharedPtr<FPrepared> Current;
	TFuture<void> Work;
	TMap<FString, TSharedPtr<ei::GameData>> Games;
	TMap<FString, TSharedPtr<Context>> Contexts;
	TFunction<void(const FReport&)> Done;
	TWeakObjectPtr<const UEIGameDataSubsystem> Data;
	FTSTicker::FDelegateHandle Tick;
};

TSharedPtr<FRun> GRun;
TOptional<FReport> GUnshown;
TWeakObjectPtr<UWorld> GDeferredMenu;
TMap<FString, FString> GAttemptedRoots;
TSharedPtr<SEIMessageBox> GNotice;

// Keep what was opened for a campaign: its .mob and database readers are the worker's alone.
Context* ContextFor(FRun& Run, const FString& Campaign)
{
	if (TSharedPtr<Context>* Hit = Run.Contexts.Find(Campaign))
	{
		return Hit->Get();
	}
	const FString* Root = Run.Roots.Find(Campaign);
	TSharedPtr<ei::GameData> Game = MakeShared<ei::GameData>();
	std::string Error;
	if (!Root || !Game->open(ImportNarrow(*Root), &Error))
	{
		Run.Contexts.Add(Campaign, nullptr);
		return nullptr;
	}
	TSharedPtr<Context> Ctx(gameDataContext(*Game, ImportNarrow(Campaign)).release());
	Run.Games.Add(Campaign, Game);
	Run.Contexts.Add(Campaign, Ctx);
	return Ctx.Get();
}

void FinishImportRun(const TSharedPtr<FRun>& Run)
{
	for (const FString& C : Run->Campaigns)
	{
		Run->Ledger.Done.Add(C);
	}
	IFileManager::Get().MakeDirectory(*FPaths::GetPath(MarkerPath()), true);
	const bool bMarked = WriteLedger(Run->Ledger);
	FString Text = FString::Printf(TEXT("Imported %d, could not import %d.\n"), Run->Report.Imported, Run->Report.Refused) + FString::Join(Run->Report.Lines, TEXT("\n")) + TEXT("\n");
	FFileHelper::SaveStringToFile(Text, *ReportPath(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
	UE_LOG(LogEIGodotImport, Display, TEXT("Godot saves: %d imported, %d refused; marker %s"), Run->Report.Imported, Run->Report.Refused, bMarked ? TEXT("written") : TEXT("NOT written"));
	const TFunction<void(const FReport&)> Done = Run->Done;
	const FReport Report = Run->Report;
	FTSTicker::GetCoreTicker().RemoveTicker(Run->Tick);
	GRun.Reset();
	if (Done)
	{
		Done(Report);
	}
	if (UWorld* Deferred = GDeferredMenu.Get())
	{
		GDeferredMenu.Reset();
		if (Deferred->GetAuthGameMode<AEIMenuGameMode>()) MenuEntered(Deferred);
	}
	// A test's run: the notice's picture, then out (save_import_compare.py, the layout shots).
	FString Shot;
	const bool bShot = FParse::Value(FCommandLine::Get(), TEXT("EIGodotImportShot="), Shot, false);
	if (bShot || FParse::Param(FCommandLine::Get(), TEXT("EIGodotImportExit")))
	{
		TSharedRef<int32> Frames = MakeShared<int32>(0);
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Frames, Shot, bShot](float)
		{
			const int32 Now = ++*Frames;
			if (bShot && Now == 120)
			{
				FScreenshotRequest::RequestScreenshot(Shot, true, false);
			}
			if (Now >= (bShot ? 180 : 2))
			{
				FPlatformMisc::RequestExit(false);
				return false;
			}
			return true;
		}));
	}
}

bool StepImportRun(const TSharedPtr<FRun>& Run)
{
	if (Run->Current.IsValid())
	{
		if (!Run->Work.IsReady())
		{
			return true;  // one more frame
		}
		const FPrepared& P = *Run->Current;
		const FString Key = LedgerKey(P.Source);
		// Only a committed outcome is recorded: an import, or a refusal these bytes would meet again.
		bool bCommitted = true;
		FString Slot, Error;
		if (P.bDamaged)
		{
			++Run->Report.Refused;
			Run->Report.Reasons.AddUnique(Translated(refusalKey(Refusal::Damaged)));
			Run->Report.Lines.Add(FString::Printf(TEXT("refused %s (%s): damaged: %s"), *P.Source.Relative, *P.Source.Campaign, *P.Error));
			bCommitted = damageFinal(P.Cause);  // a failed read or missing game files are tried again
		}
		else if (!P.Mapped.ok())
		{
			++Run->Report.Refused;
			Run->Report.Reasons.AddUnique(Translated(refusalKey(P.Mapped.refusal)));
			Run->Report.Lines.Add(FString::Printf(TEXT("refused %s (%s): %s %s"), *P.Source.Relative, *P.Source.Campaign, *ImportWide(refusalKey(P.Mapped.refusal)), *ImportWide(P.Mapped.detail)));
			bCommitted = refusalFinal(P.Mapped.refusal);
		}
		else if (WriteSlot(P, Run->Data.Get(), Slot, Error))
		{
			++Run->Report.Imported;
			Run->Report.Lines.Add(FString::Printf(TEXT("imported %s (%s) as %s"), *P.Source.Relative, *P.Source.Campaign, *Slot));
			for (const std::string& N : P.Mapped.notes)
			{
				Run->Report.Lines.Add(TEXT("  ") + ImportWide(N));
			}
		}
		else
		{
			++Run->Report.Refused;
			Run->Report.Reasons.AddUnique(EIText::T(TEXT("A save could not be written.")));
			Run->Report.Lines.Add(FString::Printf(TEXT("refused %s (%s): %s"), *P.Source.Relative, *P.Source.Campaign, *Error));
			bCommitted = false;  // a failed write is retried with the same bytes
		}
		if (bCommitted) Run->Ledger.Files.Add(Key);
		Run->Current.Reset();
		// A crash or a closed game part-way still knows what was done.
		WriteLedger(Run->Ledger);
		return true;
	}
	if (Run->Next >= Run->Sources.Num())
	{
		FinishImportRun(Run);
		return false;
	}
	FSource Source = Run->Sources[Run->Next++];
	Run->Current = MakeShared<FPrepared>();
	Run->Current->Source = MoveTemp(Source);
	TSharedPtr<FPrepared> Item = Run->Current;
	TSharedPtr<FRun> Self = Run;
	Run->Work = Async(EAsyncExecution::ThreadPool, [Item, Self]()
	{
		if (!EIGodotImport::PrepareGuarded([&Item, &Self]() { Prepare(*Item, ContextFor(*Self, Item->Source.Campaign)); }, Item->Cause, Item->Error))
			Item->bDamaged = true;
	});
	return true;
}

void Start(UWorld* World, bool bFirstPass, TFunction<void(const FReport&)> Done)
{
	if (GRun.IsValid())
	{
		return;
	}
	UEIGameDataSubsystem* Data = World ? UEIGameDataSubsystem::Get(World) : nullptr;
	TSharedPtr<FRun> Run = MakeShared<FRun>();
	Run->Ledger = ReadLedger();
	Run->Done = MoveTemp(Done);
	Run->Data = Data;
	const FString Running = Data && Data->IsOpen() ? Data->CampaignId() : FString();
	const FString RunningRoot = Data && Data->IsOpen() ? Data->CampaignRoot() : FString();
	for (const TCHAR* Campaign : {TEXT("cursed_lands"), TEXT("lost_in_astral")})
	{
		const FString C = Campaign;
		const FString Root = RootFor(C, Running, RunningRoot);
		if (bFirstPass && (Root.IsEmpty() || GAttemptedRoots.FindRef(C) == Root))
		{
			continue;
		}
		const TArray<FSource> Found = FindSources(C, UserDirs());
		TArray<FSource> Fresh;
		for (const FSource& S : Found)
		{
			if (!Run->Ledger.Files.Contains(LedgerKey(S)) && !Run->Ledger.Files.Contains(LegacyLedgerKey(S)))
			{
				Fresh.Add(S);
			}
		}
		if (!Fresh.IsEmpty() && Root.IsEmpty())
		{
			// These saves wait for the campaign's game files: it stays unmarked.
			UE_LOG(LogEIGodotImport, Display, TEXT("%d Godot saves of %s wait for its game files"), Fresh.Num(), *C);
			continue;
		}
		if (!Root.IsEmpty())
		{
			Run->Roots.Add(C, Root);
			if (bFirstPass) GAttemptedRoots.Add(C, Root);
		}
		Run->Sources.Append(Fresh);
		Run->Campaigns.Add(C);
	}
	if (bFirstPass && Run->Sources.IsEmpty())
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("EIGodotImportExit")))
		{
			UE_LOG(LogEIGodotImport, Display, TEXT("Godot saves: the marker says this was done"));
			FPlatformMisc::RequestExit(false);
		}
		return;
	}
	GRun = Run;
	Run->Tick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Run](float)
	{
		return StepImportRun(Run);
	}));
}

void ShowNotice(UWorld* World, const FReport& Report)
{
	const FString Text = NoticeText(Report);
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (Text.IsEmpty())
	{
		return;
	}
	if (!Viewport)
	{
		GUnshown = Report;
		return;
	}
	TSharedPtr<SEIMessageBox> Box = SNew(SEIMessageBox);
	Box->SetTexture(EIInterfaceTexture(World, "saveload"));
	Viewport->AddViewportWidgetContent(Box.ToSharedRef(), 1100);
	GNotice = Box;
	TWeakObjectPtr<UGameViewportClient> WeakViewport = Viewport;
	Box->Ask(EIText::T(TEXT("Saves from the Godot version")), Text, true, [WeakViewport](bool)
	{
		if (GNotice.IsValid())
		{
			if (UGameViewportClient* V = WeakViewport.Get())
			{
				V->RemoveViewportWidgetContent(GNotice.ToSharedRef());
			}
			GNotice.Reset();
		}
	});
}
}  // namespace

bool PrepareGuarded(TFunctionRef<void()> Work, DamageCause& Cause, FString& Error)
{
	try
	{
		Work();
		return true;
	}
	catch (const std::exception& E)
	{
		Error = ImportWide(E.what());
	}
	catch (...)
	{
		Error = TEXT("the file could not be read");
	}
	Cause = DamageCause::Unreadable;
	return false;
}

void FillSave(UEISaveGame& Save, const Archive& A, const FString& Root)
{
	Save.bImportedGodot = true;
	Save.CampaignId = ImportWide(A.campaignId);
	Save.CampaignRoot = Root;
	Save.RulesSnapshot = ImportWide(A.rulesSnapshot);
	FillZone(Save, A.current);
	for (const Zone& Z : A.zones)
	{
		UEISaveGame* Snapshot = NewObject<UEISaveGame>();
		Snapshot->bImportedGodot = true;
		Snapshot->CampaignId = Save.CampaignId;
		Snapshot->CampaignRoot = Root;
		Snapshot->RulesSnapshot = Save.RulesSnapshot;
		FillZone(*Snapshot, Z);
		Snapshot->GameHours = Z.left;
		FEISavedZone& Out = Save.Zones.AddDefaulted_GetRef();
		Out.Id = ImportWide(Z.id);
		UGameplayStatics::SaveGameToMemory(Snapshot, Out.Bytes);
	}
	for (const IslandReturn& R : A.islandReturns)
	{
		FEIIslandReturn& Out = Save.IslandReturns.AddDefaulted_GetRef();
		Out.Allod = ImportWide(R.allod);
		Out.Zone = ImportWide(R.zone);
		Out.Entrance = R.entrance;
		for (const IslandPose& P : R.poses)
		{
			FEIIslandPose& Pose = Out.Poses.AddDefaulted_GetRef();
			Pose.Unit = ImportWide(P.unit);
			Pose.Pos = FVector2D(P.x, P.y);
			Pose.Facing = P.facing;
		}
	}
	for (const auto& [K, V] : A.sideQuests)
	{
		Save.SideQuests.Add(ImportWide(K), ImportWide(V));
	}
	for (const auto& [K, V] : A.vars)
	{
		Save.ScriptVars.Add(ImportWide(K), V);
	}
	Save.FieldSpeed = A.fieldSpeed;
	Save.bClockPaused = A.clockPaused;
	Save.Money = A.money;
	Save.Bag = FromBag(A.bag);
	for (const Shop& S : A.shops)
	{
		FEIShopRecord& Out = Save.Shops.Add(S.id);
		Out.Goods = WideList(S.goods);
		Out.Counts = ToArray(S.counts);
		Out.Sold = WideList(S.sold);
		Out.bRestock = S.restock;
		Out.bGipatInfusions = S.gipat;
	}
	for (const Unit& U : A.party)
	{
		Save.Party.Add(FromUnit(U));
	}
	Save.CurrentParty = ImportWide(A.currentParty);
	for (const Party& P : A.parties)
	{
		FEISavedParty& Out = Save.Parties.AddDefaulted_GetRef();
		Out.Name = ImportWide(P.name);
		Out.Money = P.money;
		Out.Bag = FromBag(P.bag);
		for (const Unit& U : P.members)
		{
			Out.Members.Add(FromUnit(U));
		}
	}
	Save.bQuestBags = true;
	Save.QuestParty = ImportWide(A.questParty);
	for (const auto& [Name, Bag] : A.partyQuestItems)
	{
		Save.PartyQuestItems.Add(ImportWide(Name)).Items = FromBag(Bag);
	}
	Save.bCamera = A.camera;
	if (A.camera)
	{
		// EISpace: (x, height, -y); CameraRig's yaw is measured from its back vector.
		Save.CameraAt = FVector(A.cameraAt[0] * 100.0, A.cameraAt[2] * 100.0, A.cameraAt[1] * 100.0);
		Save.CameraYaw = -90.0f - FMath::RadiansToDegrees(A.cameraYawRad);
		Save.CameraDistance = A.cameraDistanceM * 100.0f;
		Save.CameraTilt = FMath::RadiansToDegrees(A.cameraOriginalStyle ? -A.cameraPitchRad : A.cameraTiltRad);
		Save.bCameraFree = A.cameraFree;
	}
	Save.MinimapZoom = A.minimapZoom;
	Save.GodMode = A.godMode;
	Save.Difficulty = A.difficulty;
	Save.WorldHour = A.worldHour;
	Save.GameHours = A.gameHours;
}

FString NoticeText(const FReport& Report)
{
	if (Report.Imported == 0 && Report.Refused == 0)
	{
		return FString();
	}
	FString Text = EIText::T(TEXT("Imported saves: %d.")).Replace(TEXT("%d"), *FString::FromInt(Report.Imported));
	if (Report.Refused > 0)
	{
		Text += TEXT(" ") + EIText::T(TEXT("Could not be imported: %d.")).Replace(TEXT("%d"), *FString::FromInt(Report.Refused));
		for (int32 I = 0; I < FMath::Min(2, Report.Reasons.Num()); ++I)
		{
			Text += TEXT(" ") + Report.Reasons[I];
		}
	}
	return Text;
}

bool Busy()
{
	return GRun.IsValid();
}

bool GodotSavesFound(const TArray<FString>& Users)
{
	// The saves the run would look at (FindSources), the rules profiles' mods/<id> folders included (PAR-c15fd71:
	// before, only saves/ and saves/lost_in_astral/, so a player whose Godot saves were all in a profile never got
	// the button to look again).
	for (const TCHAR* Campaign : {TEXT("cursed_lands"), TEXT("lost_in_astral")})  // the run's campaigns
		if (!FindSources(Campaign, Users).IsEmpty())
			return true;
	return false;
}

bool GodotSavesFound()
{
	return GodotSavesFound(UserDirs());
}

void MenuEntered(UWorld* World)
{
	if (FParse::Param(FCommandLine::Get(), TEXT("EINoGodotImport")) || (FApp::IsUnattended() && !FParse::Param(FCommandLine::Get(), TEXT("EIGodotImport"))))
	{
		return;
	}
	if (GUnshown.IsSet())
	{
		const FReport Report = GUnshown.GetValue();
		GUnshown.Reset();
		ShowNotice(World, Report);
	}
	if (GRun.IsValid())
	{
		GDeferredMenu = World;
		return;
	}
	TWeakObjectPtr<UWorld> Weak = World;
	Start(World, true, [Weak](const FReport& Report)
	{
		UWorld* W = Weak.Get();
		if (W && W->GetGameViewport())
		{
			ShowNotice(W, Report);
			// The Load screen may have been opened while this ran: its list shows the new slots at once.
			if (AEIMenuGameMode* Menu = W->GetAuthGameMode<AEIMenuGameMode>())
			{
				Menu->GodotImportFinished(Report.Imported);
			}
		}
		else if (!NoticeText(Report).IsEmpty())
		{
			GUnshown = Report;
		}
	});
}

void RunAgain(UWorld* World, TFunction<void(const FReport&)> Done)
{
	Start(World, false, MoveTemp(Done));
}

FString ProtectedSlotName(const FString& Slot, const FString& Campaign, const UEIGameDataSubsystem* Data)
{
	return ProtectedName(Slot, Campaign, Data);
}
}  // namespace EIGodotImport
