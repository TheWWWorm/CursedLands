// Online autochess on the arena's world (game/arena_online_game.gd for the host,
// game/arena_online_view.gd, arena_online_match.gd, ui/arena_online_screen.gd for
// a guest): the host simulates every board; a guest's board actors only show the
// frames it receives, and everything it does is an intent.
#include "EIArenaGameMode.h"
#include "EICoopFrontend.h"
#include "Engine/GameInstance.h"
#include "EIArenaOnline.h"
#include "EIArenaSave.h"
#include "EIArenaScreen.h"
#include "EIArenaState.h"
#include "EIArenaText.h"
#include "EIFigureComponent.h"
#include "EIMissile.h"
#include "EISaveGame.h"
#include "EICoopProjectileVisuals.h"
#include "GameFramework/WorldSettings.h"
#include "EIParticles.h"
#include "EISpells.h"
#include "EIAudioSubsystem.h"
#include "EILightning.h"
#include "EIGroundMarks.h"
#include "Components/AudioComponent.h"
#include "EngineUtils.h"
#include "EIFormats_arena_camera.h"
#include "EIFormats_arena_ui.h"
#include "EIFormats_arena_actions.h"
#include "EIHitFeedback.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"

using ei::arena::Value;
namespace
{
FString OnlineWide(const std::string& S) {return UTF8_TO_TCHAR(S.c_str());}
std::string OnlineNarrow(const FString& S) {return TCHAR_TO_UTF8(*S);}
FString OnlineText(const Value& V)
{
	FString Out;
	EIArenaSave::Encode(V, Out);
	return Out;
}
int64 OnlineRowKey(const FEIArenaActor& A)
{
	if (A.OnlineKey) return A.OnlineKey;
	return A.Placement.Core.team == 0 ? A.Placement.Core.uid : A.Placement.EnemySlot;
}
// A fighter's magic effects as a save holds them (AEIUnit::SaveEffects), for a guest's TakeEffects. The counters
// stay on the host, which ends them; a row without one means it is over.
Value OnlineEffects(const AEIUnit& U)
{
	TArray<FEISavedEffect> Effects;
	U.SaveEffects(Effects);
	Value::Array Out;
	for (const FEISavedEffect& E : Effects)
		Out.push_back(Value::Array{OnlineNarrow(E.Name), double(E.HpMul), double(E.Value), double(E.Strength), E.bStun, E.bEnding, double(E.DmgMul)});
	return Out;
}
TArray<FEISavedEffect> OnlineEffects(const Value& Rows)
{
	TArray<FEISavedEffect> Out;
	if (!Rows.isArray()) return Out;
	for (const Value& Row : Rows.array())
	{
		if (!Row.isArray() || Row.array().size() != 7 || !Row.array()[0].isString()) continue;
		const Value::Array& N = Row.array();
		if (!N[1].isNumber() || !(N[1].number() > 0 && N[1].number() < 100)) continue;
		FEISavedEffect& E = Out.AddDefaulted_GetRef();
		E.Name = OnlineWide(N[0].text());
		E.Ticks = 1 << 24;  // the host's count ends it, not this seat's
		E.HpMul = float(N[1].number());
		E.Value = float(N[2].number());
		E.Strength = float(N[3].number());
		E.bStun = N[4].boolean();
		E.bEnding = N[5].boolean();
		E.DmgMul = float(N[6].number());
	}
	return Out;
}
const FEIArenaActor* OnlineActor(const FEIArenaBoard& B, int64 Team, int64 Key)
{
	for (const auto& A : B.Actors)
		if (A->Placement.Core.team == Team && OnlineRowKey(*A) == Key && (Key >= ei::arena::online::SpawnKeyBase) == (A->OnlineKey != 0)) return A.get();
	return nullptr;
}
}

bool AEIArenaGameMode::OnlineSession() const {return Arena && Arena->Online.IsValid();}
bool AEIArenaGameMode::OnlineGuest() const {return OnlineSession() && Arena->Online->IsGuest();}
void AEIArenaGameMode::OnlineStart()
{
	auto* Online = UEIArenaOnline::Get(this);
	if (!Arena || !Online || !Online->Active() || UGameplayStatics::ParseOption(OptionsString, TEXT("EIArenaOnline")).IsEmpty()) return;
	Arena->Online = Online;
	Arena->bOnlineRun = true;
	Arena->Commander = Online->Commander;
	Arena->AstralRoot = Online->AstralRoot;
	const auto* Me = Online->Members().Find(Online->Seat());
	const FString Commander = Me ? OnlineWide(Me->commander) : Online->Commander;
	int64 Seed = FMath::RandRange(1, 99999999);
	FParse::Value(FCommandLine::Get(), TEXT("EIArenaOnlineSeed="), Seed);
	if (!BeginRun(FMath::Clamp<int64>(Seed, 1, 99999999), 0, Commander, Online->AstralRoot, false))
	{
		Arena->Online = nullptr;
		Online->Close();
		return;
	}
	// CL-579 (tests): -EIArenaOnlineStall=host:N or guest:N holds that seat's game thread for N seconds here, as a
	// long load of the match does, so the pair can show the other seat waits for it.
	if (FString Stall, StallRole, Seconds; FParse::Value(FCommandLine::Get(), TEXT("EIArenaOnlineStall="), Stall) && Stall.Split(TEXT(":"), &StallRole, &Seconds)
		&& (StallRole == TEXT("host")) == Online->IsHost())
	{
		UE_LOG(LogTemp, Display, TEXT("EIArenaOnlineStall: %s holds %s s"), *StallRole, *Seconds);
		FPlatformProcess::Sleep(FCString::Atof(*Seconds));
	}
	if (Online->IsHost())
	{
		std::vector<ei::arena::online::Member> Humans;
		for (const auto& Pair : Online->Members()) Humans.push_back(Pair.Value);
		OnlineSeatRoom(Humans);
	}
	Online->Attach(this);
	RefreshScreen();
}
void AEIArenaGameMode::OnlineSeatRoom(const std::vector<ei::arena::online::Member>& Humans)
{
	auto* League = static_cast<ei::arena::Tournament*>(Run());
	if (!Arena || !League) return;
	Arena->Room = MakeUnique<ei::arena::online::Game>(*League);
	const std::string First = Humans.empty() ? std::string("hero") : Humans[0].commander;
	std::vector<std::string> Companions = ei::arena::opponentCommanders(First, Arena->Mode == 2);
	Arena->Room->seat(Humans, Companions);
	// arena_online_screen.gd:61: every seat, the host too, fights at the room's battle_speed; the offline preference
	// read at StartPlay does not carry into the room (PAR-dbdb73e: before, a host left on 2x simulated at 2x).
	Arena->Speed = float(Arena->Room->battleSpeed);
	ApplyBattleSpeed();
	Arena->OnlineDirty = true;
}
void AEIArenaGameMode::OnlineEnded()
{
	if (auto* Online = UEIArenaOnline::Get(this))
	{
		Online->Detach(this);
		if (Arena && Arena->Online.IsValid()) Online->Close();
	}
	if (Arena) {OnlineClearMissiles(-1);for (auto& Pair : Arena->Boards) if (Pair.second) OnlineDropReplays(*Pair.second);Arena->Room.Reset();Arena->Online = nullptr;}
}
void AEIArenaGameMode::HoldFighter(AEIUnit& U)
{
	U.SetActorTickEnabled(false);
	U.GetCharacterMovement()->StopMovementImmediately();
	U.GetCharacterMovement()->DisableMovement();
	if (auto* AI = Cast<AEIUnitAI>(U.GetController()))
	{
		AI->ScriptStop();
		AI->SetActorTickEnabled(false);
	}
}
void AEIArenaGameMode::OnlineClearMissiles(int32 Local)
{
	if (!Arena) return;
	for (auto It = Arena->OnlineMissiles.CreateIterator(); It; ++It)
	{
		if (Local >= 0 && It.Key() != Local) continue;
		EICoopProjectileVisuals::Clear(It.Value());
		Arena->OnlineMissileSeen.Remove(It.Key());
		It.RemoveCurrent();
	}
}
void AEIArenaGameMode::OnlineClosed(const FString& Reason)
{
	if (!Arena) return;
	Arena->Online = nullptr;
	Arena->Room.Reset();
	OnlineClearMissiles(-1);
	Arena->OnlineClosedText = Reason.IsEmpty() ? EIArenaText::T(TEXT("Connection lost")) : Reason;
	Arena->Message = Reason;
	Arena->bMenu = true;  // Leave: the screen's own menu holds the way out.
	RefreshScreen();
}
void AEIArenaGameMode::OnlineNotice(const FString& Error)
{
	if (!Arena) return;
	Arena->OnlineTrainPending = false;
	Arena->Message = EIArenaText::T(*Error);
	RefreshScreen();
}
void AEIArenaGameMode::OnlineSeatGone(int32 Seat)
{
	if (!Arena || !Arena->Room) return;
	Arena->Room->disconnect(Seat);
	Arena->OnlineDirty = true;
}
void AEIArenaGameMode::OnlineCommand(int32 Seat, const FString& Action, const Value::Array& Args)
{
	if (!Arena || !Arena->Room) return;
	auto* League = static_cast<ei::arena::Tournament*>(Run());
	bool bStart = false;
	const std::string Error = Arena->Room->command(Seat, OnlineNarrow(Action), Args, &bStart,
		[this, Seat](int Uid, ei::arena::Point P) {return std::string(TCHAR_TO_UTF8(*PlacementError(Seat, Uid, P)));});
	const auto Online = Arena->Online;
	if (!Error.empty())
	{
		if (Seat == 0) OnlineNotice(OnlineWide(Error));
		else if (Online.IsValid()) Online->Deliver(Seat, OnlineText(Value::Object{{"t", "error"}, {"error", Error}}));
		return;
	}
	if (Online.IsValid()) ++Online->CommandsApplied;
	if (Action == TEXT("speed"))
	{
		Arena->Speed = float(Arena->Room->battleSpeed);
		ApplyBattleSpeed();
	}
	else if (League->stage == "prepare" && Action != TEXT("ready")) BuildBoard(Seat, false);
	if (bStart) StartRound(true);
	Arena->OnlineDirty = true;
	if (Seat == 0) {Arena->Message.Reset();RefreshScreen();}
}
void AEIArenaGameMode::OnlinePeerCommand(int32 Seat, const Value& Row)
{
	// ArenaOnlineSession._from_client: a command for another round or offer is stale.
	if (!Arena || !Arena->Room || !Run()) return;
	const auto Online = Arena->Online;
	const auto Say = [&](const char* Error) {if (Online.IsValid()) Online->Deliver(Seat, OnlineText(Value::Object{{"t", "error"}, {"error", Error}}));};
	if (Row.get("round").integer() != Run()->wave) {Say("The round changed. Try the action again.");return;}
	const std::string Action = Row.get("action").text();
	const Value::Array& Args = Row.get("args").array();
	if ((Action == "buy" || Action == "lock") && Args.size() == 1 && Args[0].integer() >= 0 && Args[0].integer() < 6)
	{
		const ei::arena::Run& Company = static_cast<ei::arena::Tournament*>(Run())->company(Seat);
		const size_t I = size_t(Args[0].integer());
		const Value& Offer = Row.get("offer");
		if (I >= Company.shop.size() || !Offer.isArray() || Offer.array().size() != 2 || Offer.array()[0].integer() != Company.shop[I].family || Offer.array()[1].integer() != Company.shop[I].rank)
		{
			Say("The shop changed. Choose an offer again.");
			return;
		}
	}
	OnlineCommand(Seat, OnlineWide(Action), Args);
}
bool AEIArenaGameMode::OnlineEveryoneReady() const
{
	return Arena && Arena->Room && Arena->Room->everyoneReady();
}
void AEIArenaGameMode::OnlineRoundStarting()
{
	if (Arena && Arena->Room)
	{
		Arena->Room->settleCompanies();
		Run()->preparationLeft = 0;
		Arena->OnlineDirty = true;
	}
}
void AEIArenaGameMode::OnlineRoundSettled()
{
	if (Arena && Arena->Room)
	{
		Arena->Room->prepared();
		Arena->OnlineDirty = true;
	}
}
void AEIArenaGameMode::OnlineHostTick(float Real)
{
	// ArenaOnlineSession._process: state on a change or twice a second, ten board frames a second.
	if (!Arena || !Arena->Room || !Arena->Online.IsValid()) return;
	auto* Online = Arena->Online.Get();
	Arena->Room->resultLeft = Arena->ResultLeft;
	Arena->OnlineStateLeft -= Real;
	Arena->OnlineSendLeft -= Real;
	// The frames first: the last blow of a board reaches a guest before the state with its result, also when that
	// result settles the round (CL-981: no frame was sent once the stage had left "fight").
	bool bEnded = false;
	for (auto& Pair : Arena->Boards)
		if (Pair.second && Pair.second->bFinished && !Pair.second->bOnlineEndSent) bEnded = Pair.second->bOnlineEndSent = true;
	if (bEnded || (Run()->stage == "fight" && Arena->OnlineSendLeft <= 0)) OnlineSendBoards();
	if (Arena->OnlineDirty || Arena->OnlineStateLeft <= 0)
	{
		Arena->OnlineDirty = false;
		Arena->OnlineStateLeft = 0.5f;
		for (int32 Seat : Online->PeerSeats())
		{
			Value Row = Arena->Room->room(Seat);
			Row["project"] = Arena->Room->project(Seat);
			Online->DeliverSnapshot(Seat, "state", std::move(Row));
		}
	}
	if (Run()->stage != "fight")
	{
		ApplyBattleSpeed();  // the round has settled: 1x here as on every guest (arena_online_screen.gd:61, CL-986)
		Arena->OnlineEvents.clear();
		Arena->OnlineFxBoard.Reset();
		Arena->OnlineFxFollow.Reset();
		Arena->OnlineFxPlaced.Reset();
		Arena->OnlineLoopTrack.Reset();
		Arena->OnlineBoltBoard.Reset();
		Arena->OnlineLightBoard.Reset();
		Arena->OnlineLightPlaced.Reset();
	}
}
void AEIArenaGameMode::OnlineSendBoards()
{
	auto* Online = Arena->Online.Get();
	Arena->OnlineSendLeft = 0.1f;
	OnlinePollCaptured();
	// Each board's presentation since the last frames goes to the seats watching it, once.
	std::map<int32, std::vector<ei::arena::online::FightEvent>> Events;
	Events.swap(Arena->OnlineEvents);
	for (auto It = Arena->OnlineMissileIds.CreateIterator(); It; ++It) if (!It.Key().IsValid()) It.RemoveCurrent();
	for (int32 Seat : Online->PeerSeats())
	{
		const int32 View = Online->ViewOf(Seat);
		for (const auto& Pair : Arena->Boards)
		{
			if ((View >= 0 && Pair.first != View) || !Pair.second) continue;
			const FEIArenaBoard& B = *Pair.second;
			Value::Array Rows;
			for (const auto& A : B.Actors)
			{
				const AEIUnit* U = A->Unit.Get();
				if (!U) continue;
				const int64 Key = OnlineRowKey(*A);
				Value::Array Parts, States;
				for (const auto& Part : U->Body.parts)
				{
					Parts.push_back(double(Part.cur));
					States.push_back(int(Part.state));
				}
				const ei::arena::Point P = ei::arena::boardLocal(B.Player, {U->FeetLocation().X / 100, -U->FeetLocation().Y / 100});
				Value::Array R{A->Placement.Core.team, Key, P.x, P.y, double(U->FeetLocation().Z),
					double(U->GetActorRotation().Yaw), double(U->HP), double(U->Mana), !U->IsAlive(),
					U->Figure ? OnlineNarrow(U->Figure->CurrentClip()) : std::string(), U->Figure ? double(U->Figure->ClipTime()) : 0.0, U->Figure ? double(U->Figure->ClipRate()) : 1.0, Parts, States};
				// A fighter spawned in the fight carries its placement, so a guest builds it too.
				R.push_back(OnlineEffects(*U));
				if (A->OnlineKey) R.push_back(ei::arena::online::encodeSpawn(A->Placement.Core, A->bOnlineEcho, A->bOnlineEcho ? A->View.stats.maxHp : 0.0));
				Rows.push_back(std::move(R));
			}
			// The board's weapon missiles in flight: a guest saw no arrows (AUD-0b0bdbe).
			std::vector<ei::arena::online::MissilePose> Flying;
			for (TActorIterator<AEIMissile> It(GetWorld()); It; ++It)
			{
				AEIMissile* Missile = *It;
				if (Missile->IsActorBeingDestroyed() || Missile->IsReplicaVisual()) continue;
				const FVector At = Missile->GetActorLocation();
				const ei::arena::Point L = ei::arena::boardLocal(B.Player, {At.X / 100, -At.Y / 100});
				if (L.x < 0 || L.x >= 64 || L.y < 0 || L.y >= 64) continue;  // boards are 64 m cells (boardOrigin)
				int64& Id = Arena->OnlineMissileIds.FindOrAdd(Missile, 0);
				if (!Id) Id = Arena->OnlineMissileNext++;
				const FRotator Rot = Missile->GetActorRotation();
				Flying.push_back({Id, Missile->IsDirectShot(), L.x, L.y, At.Z, Rot.Pitch, Rot.Yaw, Rot.Roll});
			}
			// The board's damage ledger: a guest's sidebar had none (AUD-8c6c399).
			Value::Array Damage;
			if (const auto* D = Arena->DamageByPlayer.Find(B.Player)) for (const auto& P : *D) Damage.push_back(Value::Array{P.Key, P.Value});
			const auto Shown = Events.find(B.Player);
			Value Effects = Shown != Events.end() ? ei::arena::online::encodeFightEvents(Shown->second) : Value();
			if (Shown != Events.end())
			{
				Arena->OnlineEventsSent += int32(Shown->second.size());
				for (const auto& E : Shown->second) ++Arena->OnlineSentKinds.FindOrAdd(OnlineWide(E.kind + (E.kind == "snd" ? std::to_string(int(E.n[0])) : std::string())));
			}
			Online->DeliverSnapshot(Seat, "board:" + std::to_string(B.Player), Value::Object{{"t", "board"}, {"seat", B.Player}, {"round", Run()->wave}, {"time", B.Time}, {"clock", FPlatformTime::Seconds()}, {"rows", Rows},
				{"damage", Damage},
				{"missiles", ei::arena::online::encodeMissiles(std::move(Flying))}, {"events", std::move(Effects)}});
			++Online->BoardsSent;
		}
	}
}
bool AEIArenaGameMode::OnlineRecording() const
{
	return Arena && Arena->Room && Arena->Online.IsValid() && Arena->Online->IsHost() && !Arena->Online->PeerSeats().IsEmpty() && Run() && Run()->stage == "fight";
}
bool AEIArenaGameMode::OnlineLocal(int32 Type, const AEIUnit* Holder, float X, float Y, bool bRooted)
{
	// A guest's own copy of what the host's fight shows is off while its room fights: the host's arrives instead.
	// Wisps, order marks and the deployment guide are each side's own; TickUnits' clip sounds never come here.
	if (!Arena || Arena->bOnlineReplaying || !OnlineGuestCombat() || OnlineOwnFx(Type, bRooted)) return true;
	if (Holder ? BoardFor(Holder) == nullptr : OnlineBoardAt(X, Y) == nullptr) return true;
	++Arena->OnlineLocalSuppressed;
	return false;
}
bool AEIArenaGameMode::OnlineOwnFx(int32 Type, bool bRooted)
{
	return bRooted || Type == 0x204d || (Type >= 0x2039 && Type <= 0x203b);
}
FEIArenaBoard* AEIArenaGameMode::OnlineBoardAt(double X, double Y) const
{
	// EI metres; boards are 64 m cells (ei::arena::boardOrigin).
	if (!Arena) return nullptr;
	for (const auto& Pair : Arena->Boards)
	{
		if (!Pair.second) continue;
		const ei::arena::Point L = ei::arena::boardLocal(Pair.first, {X, Y});
		if (L.x >= 0 && L.x < 64 && L.y >= 0 && L.y < 64) return Pair.second.get();
	}
	return nullptr;
}
void AEIArenaGameMode::OnlineQueueEvent(int32 Player, ei::arena::online::FightEvent&& E)
{
	auto& Queue = Arena->OnlineEvents[Player];
	if (Queue.size() >= size_t(ei::arena::online::MaxFightEvents)) {++Arena->OnlineCaptureDropped;return;}
	++Arena->OnlineCaptured;
	++Arena->OnlineCapturedKinds.FindOrAdd(OnlineWide(E.kind + (E.kind == "snd" ? std::to_string(int(E.n[0])) : std::string())));
	Queue.push_back(std::move(E));
}
bool AEIArenaGameMode::OnlineFighterKey(const FEIArenaBoard& B, const AEIUnit* Unit, int32& Team, int64_t& Key) const
{
	for (const auto& A : B.Actors)
		if (A->Unit.Get() == Unit) {Team = A->Placement.Core.team;Key = OnlineRowKey(*A);return true;}
	return false;
}
void AEIArenaGameMode::OnlineRecordHit(const AEIUnit* Unit, int32 Number, uint8 Flags, int32 BloodPart, float BloodLoss, const FString& Impact)
{
	// The hit's flying number; its blood, sparks and impact sound are captured where they are made.
	(void)BloodPart; (void)BloodLoss; (void)Impact;
	FEIArenaBoard* B = OnlineRecording() ? BoardFor(Unit) : nullptr;
	ei::arena::online::FightEvent E;
	if (!B || !OnlineFighterKey(*B, Unit, E.team, E.key)) return;
	E.kind = "num";
	E.n = {double(Number), double(Flags & 15)};
	OnlineQueueEvent(B->Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordFx(int32 Id, const FEIFxRecipe& R, AEIUnit* Carrier, USceneComponent* Follow)
{
	if (!OnlineRecording() || OnlineOwnFx(R.Type, R.bRooted)) return;
	AEIUnit* FollowUnit = Follow ? Cast<AEIUnit>(Follow->GetOwner()) : nullptr;
	const AEIUnit* Holder = Carrier ? Carrier : FollowUnit;
	FEIArenaBoard* B = Holder ? BoardFor(Holder) : OnlineBoardAt(R.At.x, R.At.y);
	if (!B) return;
	ei::arena::online::FightEvent E;
	// 1 on a fighter's bone, 2 following a fighter, 3 a point the host moves (a missile's trail), 0 a point.
	int32 Mode = Carrier ? 1 : Follow ? 3 : 0;
	if (FollowUnit && Follow == FollowUnit->GetRootComponent()) Mode = 2;
	if ((Mode == 1 || Mode == 2) && !OnlineFighterKey(*B, Holder, E.team, E.key))
	{
		++Arena->OnlineCaptureDropped;  // a carrier that is not one of the board's fighters
		return;
	}
	const bool bPoint = Mode == 0 || Mode == 3;
	const ei::arena::Point At = ei::arena::boardLocal(B->Player, {R.At.x, R.At.y});
	const ei::arena::Point Wp = ei::arena::boardLocal(B->Player, {R.Wp.x, R.Wp.y});
	// A point effect's ofs is its place (Spawn); a followed one's is the follow's, so it starts where it is.
	const ei::Vec3 OfsEI = Mode == 3 ? R.At : R.Ofs;
	const ei::arena::Point Ofs = bPoint ? ei::arena::boardLocal(B->Player, {OfsEI.x, OfsEI.y}) : ei::arena::Point{OfsEI.x, OfsEI.y};
	E.kind = "fx";
	E.id = Id;
	E.n = {double(Mode), double(R.Type), R.Size, At.x, At.y, R.At.z, Ofs.x, Ofs.y, OfsEI.z, Wp.x, Wp.y, R.Wp.z,
		R.K118, R.K11C, R.V130.x, R.V130.y, R.V130.z, double(R.Bone), double(R.Life), R.bPersistent ? 1.0 : 0.0, R.bRooted ? 1.0 : 0.0,
		double((R.bSpell ? 1 : 0) | (R.bFitOwner ? 2 : 0) | (R.bClearShakes ? 4 : 0)), double(R.Prewarm)};
	Arena->OnlineFxBoard.Add(Id, B->Player);
	if (Mode == 3) Arena->OnlineFxFollow.Add(Id, Follow);
	OnlineQueueEvent(B->Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordFxChange(int32 Id, int32 Op, const ei::Vec3& V, float Size, int32 Ticks, AEIUnit* Unit)
{
	if (!Arena) return;
	const int32* Board = Arena->OnlineFxBoard.Find(Id);
	if (!Board || !OnlineRecording()) return;
	const int32 Player = *Board;
	if (Op == 6) {Arena->OnlineFxPlaced.Add(Id, FVector(V.x, V.y, V.z));return;}  // the frame sends the latest place
	ei::arena::online::FightEvent E;
	E.kind = "fxo";
	E.id = Id;
	const ei::arena::Point L = Op == 5 ? ei::arena::boardLocal(Player, {V.x, V.y}) : ei::arena::Point{0, 0};
	E.n = {double(Op), L.x, L.y, Op == 5 ? V.z : 0.0, Size, double(Ticks)};
	if (Op == 7)
	{
		const auto It = Arena->Boards.find(Player);
		if (It == Arena->Boards.end() || !It->second || !OnlineFighterKey(*It->second, Unit, E.team, E.key)) {++Arena->OnlineCaptureDropped;return;}
	}
	if (Op == 1 || Op == 3) {Arena->OnlineFxFollow.Remove(Id);Arena->OnlineFxPlaced.Remove(Id);}
	if (Op == 3) Arena->OnlineFxBoard.Remove(Id);
	OnlineQueueEvent(Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordSound(int32 Kind, const FString& Path, const FVector& At, float MinM, float MaxM, UAudioComponent* Loop)
{
	if (!OnlineRecording() || Path.IsEmpty() || Path.Len() > 160) return;
	FEIArenaBoard* B = OnlineBoardAt(At.X / 100, -At.Y / 100);
	if (!B) return;
	const ei::arena::Point L = ei::arena::boardLocal(B->Player, {At.X / 100, -At.Y / 100});
	ei::arena::online::FightEvent E;
	E.text = OnlineNarrow(Path);
	if (Kind == 3)
	{
		if (!Loop) return;
		E.kind = "loop";
		E.id = Arena->OnlineLoopNext++;
		E.n = {L.x, L.y, At.Z / 100};
		if (MinM != 10.f || MaxM != 50.f) E.n.insert(E.n.end(), {MinM, MaxM});
		Arena->OnlineLoopTrack.Add(Loop, {E.id, B->Player, At});
	}
	else
	{
		E.kind = "snd";
		E.n = {double(Kind), L.x, L.y, At.Z / 100, MinM, MaxM};
	}
	OnlineQueueEvent(B->Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordBolt(int32 Id, const ei::Vec3& A, const ei::Vec3& B2, double Param, float Secs, bool bDemon)
{
	if (!OnlineRecording()) return;
	FEIArenaBoard* B = OnlineBoardAt(A.x, A.y);
	if (!B) return;
	const ei::arena::Point La = ei::arena::boardLocal(B->Player, {A.x, A.y}), Lb = ei::arena::boardLocal(B->Player, {B2.x, B2.y});
	ei::arena::online::FightEvent E;
	E.kind = "bolt";
	E.id = Id;
	E.n = {La.x, La.y, A.z, Lb.x, Lb.y, B2.z, Param, Secs, bDemon ? 1.0 : 0.0};
	Arena->OnlineBoltBoard.Add(Id, B->Player);
	OnlineQueueEvent(B->Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordBoltRemoved(int32 Id)
{
	if (!Arena) return;
	int32 Player = 0;
	if (!Arena->OnlineBoltBoard.RemoveAndCopyValue(Id, Player) || !OnlineRecording()) return;
	ei::arena::online::FightEvent E;
	E.kind = "bolto";
	E.id = Id;
	E.n = {1};
	OnlineQueueEvent(Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordLight(int32 Id, const ei::spells::SpellLight& C, float Radius, const ei::Vec3& At, const ei::Vec3& Step, int32 MoveFrom, int32 Steps, int32 Life)
{
	FEIArenaBoard* B = OnlineRecording() ? OnlineBoardAt(At.x, At.y) : nullptr;
	if (!B) return;
	const ei::arena::Point L = ei::arena::boardLocal(B->Player, {At.x, At.y});
	ei::arena::online::FightEvent E;
	E.kind = "light";
	E.id = Id;
	E.n = {C.r, C.g, C.b, Radius, L.x, L.y, At.z, Step.x, Step.y, Step.z, double(FMath::Min(MoveFrom, 1000000)), double(Steps), double(Life)};
	Arena->OnlineLightBoard.Add(Id, B->Player);
	OnlineQueueEvent(B->Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordLightChange(int32 Id, int32 Op, const ei::Vec3& V)
{
	const int32* Board = Arena ? Arena->OnlineLightBoard.Find(Id) : nullptr;
	if (!Board) return;
	const int32 Player = *Board;
	if (Op == 2) {Arena->OnlineLightPlaced.Add(Id, FVector(V.x, V.y, V.z));return;}  // the frame sends the latest place
	Arena->OnlineLightPlaced.Remove(Id);
	if (Op == 1) Arena->OnlineLightBoard.Remove(Id);
	if (!OnlineRecording()) return;
	ei::arena::online::FightEvent E;
	E.kind = "lighto";
	E.id = Id;
	E.n = {double(Op), V.x, V.y, V.z};
	OnlineQueueEvent(Player, std::move(E));
}
void AEIArenaGameMode::OnlineRecordMark(const AEIUnit* Unit, int32 Kind, int32 Part, float Loss)
{
	FEIArenaBoard* B = OnlineRecording() ? BoardFor(Unit) : nullptr;
	ei::arena::online::FightEvent E;
	if (!B || !OnlineFighterKey(*B, Unit, E.team, E.key)) return;
	E.kind = "mark";
	E.n = {double(Kind), double(Part), double(Loss)};
	OnlineQueueEvent(B->Player, std::move(E));
}
void AEIArenaGameMode::OnlinePollCaptured()
{
	// What moves without a call: places since the last frames, effects following a non-fighter (a missile's trail),
	// and spell loops the spell code moves and stops.
	AEIParticles* Fx = AEIParticles::Find(this);
	for (const auto& Moved : Arena->OnlineLightPlaced)
		if (const int32* Player = Arena->OnlineLightBoard.Find(Moved.Key))
		{
			const ei::arena::Point L = ei::arena::boardLocal(*Player, {Moved.Value.X, Moved.Value.Y});
			ei::arena::online::FightEvent E;
			E.kind = "lighto";
			E.id = Moved.Key;
			E.n = {2, L.x, L.y, Moved.Value.Z};
			OnlineQueueEvent(*Player, std::move(E));
		}
	Arena->OnlineLightPlaced.Reset();
	const auto Place = [&](int32 Id, int32 Player, const FVector& EI)
	{
		const ei::arena::Point L = ei::arena::boardLocal(Player, {EI.X, EI.Y});
		ei::arena::online::FightEvent E;
		E.kind = "fxo";
		E.id = Id;
		E.n = {6, L.x, L.y, EI.Z, 0, 0};
		OnlineQueueEvent(Player, std::move(E));
	};
	for (const auto& P : Arena->OnlineFxPlaced)
		if (const int32* Board = Arena->OnlineFxBoard.Find(P.Key)) Place(P.Key, *Board, P.Value);
	Arena->OnlineFxPlaced.Reset();
	for (auto It = Arena->OnlineFxFollow.CreateIterator(); It; ++It)
	{
		const USceneComponent* C = It.Value().Get();
		const int32* Board = Arena->OnlineFxBoard.Find(It.Key());
		if (!C || !Board || !Fx || !Fx->HasEffect(It.Key())) {It.RemoveCurrent();continue;}
		const FVector W = C->GetComponentLocation();
		Place(It.Key(), *Board, FVector(W.X / 100, -W.Y / 100, W.Z / 100));
	}
	for (auto It = Arena->OnlineLoopTrack.CreateIterator(); It; ++It)
	{
		const UAudioComponent* C = It.Key().Get();
		auto& T = It.Value();
		ei::arena::online::FightEvent E;
		E.kind = "loopo";
		E.id = T.Id;
		if (!C || !C->IsPlaying())
		{
			E.n = {1, 0, 0, 0};
			OnlineQueueEvent(T.Board, std::move(E));
			It.RemoveCurrent();
			continue;
		}
		const FVector W = C->GetComponentLocation();
		if (FVector::Dist(W, T.Last) < 5) continue;
		T.Last = W;
		const ei::arena::Point L = ei::arena::boardLocal(T.Board, {W.X / 100, -W.Y / 100});
		E.n = {2, L.x, L.y, W.Z / 100};
		OnlineQueueEvent(T.Board, std::move(E));
	}
}
void AEIArenaGameMode::OnlineFightEvents(int32 Local, const Value& Events)
{
	// ArenaPveMatch.apply_effects: the host's presentation, made again through the calls the host made.
	const auto It = Arena->Boards.find(Local);
	if (It == Arena->Boards.end() || !It->second) return;
	FEIArenaBoard& B = *It->second;
	TGuardValue<bool> Replaying(Arena->bOnlineReplaying, true);
	AEIParticles* Fx = AEIParticles::Find(this);
	UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this);
	const auto World = [&](double X, double Y, double Z)
	{
		const auto W = ei::arena::boardWorld(B.Player, {X, Y});
		return ei::Vec3{float(W.x), float(W.y), float(Z)};
	};
	const auto Unreal = [](const ei::Vec3& V) {return FVector(V.x * 100.0, -V.y * 100.0, V.z * 100.0);};
	for (const auto& E : ei::arena::online::decodeFightEvents(Events))
	{
		const FEIArenaActor* A = E.team >= 0 ? OnlineActor(B, E.team, E.key) : nullptr;
		AEIUnit* U = A ? A->Unit.Get() : nullptr;
		bool bShown = false;
		const auto& n = E.n;
		if (E.kind == "num")
		{
			// CL-473: the hit's presentation every seat runs (EIHitFeedback::Present) on the guest's fighter; its spark and
			// blood are the host's own fx and mark events, so none are made here.
			FEIHitShown Hit;
			Hit.Number = int32(n[0]);
			Hit.Flags = uint8(int32(n[1]));
			if (U) {EIHitFeedback::Present(*U, Hit, U->FlyingNumbers, nullptr, nullptr);bShown = true;}
		}
		else if (E.kind == "fx")
		{
			const int32 Mode = int32(n[0]);
			FEIFxRecipe R;
			R.Type = int32(n[1]);
			R.Size = float(n[2]);
			R.At = World(n[3], n[4], n[5]);
			R.Ofs = Mode == 0 || Mode == 3 ? World(n[6], n[7], n[8]) : ei::Vec3{float(n[6]), float(n[7]), float(n[8])};
			R.Wp = World(n[9], n[10], n[11]);
			R.K118 = float(n[12]);
			R.K11C = float(n[13]);
			R.V130 = {float(n[14]), float(n[15]), float(n[16])};
			R.Bone = int32(n[17]);
			R.Life = int32(n[18]);
			R.bPersistent = n[19] != 0;
			R.bRooted = n[20] != 0;
			R.bSpell = (int32(n[21]) & 1) != 0;
			R.bFitOwner = (int32(n[21]) & 2) != 0;
			R.bClearShakes = (int32(n[21]) & 4) != 0;
			R.Prewarm = FMath::Clamp(int32(n[22]), 0, 200);
			if (Fx && (Mode == 0 || Mode == 3 || U))
				if (const int32 Id = Fx->SpawnRecipe(R, Mode == 1 ? U : nullptr, Mode == 2 ? U->GetRootComponent() : nullptr))
				{
					B.OnlineFx.Add(E.id, Id);
					bShown = true;
				}
		}
		else if (E.kind == "fxo")
		{
			const int32* Id = B.OnlineFx.Find(E.id);
			if (Fx && Id)
			{
				bShown = true;
				switch (int32(n[0]))
				{
				case 1: Fx->Release(*Id);B.OnlineFx.Remove(E.id);break;
				case 2: Fx->StopEffect(*Id);break;
				case 3: Fx->RemoveEffect(*Id);B.OnlineFx.Remove(E.id);break;
				case 4: Fx->ResizeEffect(*Id, float(n[4]));break;
				case 5: Fx->MoveEffect(*Id, World(n[1], n[2], n[3]), int32(n[5]));break;
				case 6: Fx->PlaceEffect(*Id, World(n[1], n[2], n[3]));break;
				case 7: bShown = U && Fx->AttachEffect(*Id, U);break;
				default: bShown = false;
				}
			}
		}
		else if (E.kind == "snd")
		{
			if (Audio) {Audio->OnlineReplaySound(int32(n[0]), OnlineWide(E.text), Unreal(World(n[1], n[2], n[3])), float(n[4]), float(n[5]));bShown = true;}
		}
		else if (E.kind == "loop")
		{
			const float MinM = n.size() == 5 ? float(n[3]) : 10.f;
			const float MaxM = n.size() == 5 ? float(n[4]) : 50.f;
			if (UAudioComponent* Loop = UEIAudioSubsystem::SpellLoop(this, OnlineWide(E.text), Unreal(World(n[0], n[1], n[2])), MinM, MaxM))
			{
				B.OnlineLoops.Add(E.id, Loop);
				bShown = true;
			}
		}
		else if (E.kind == "loopo")
		{
			if (UAudioComponent* Loop = B.OnlineLoops.FindRef(E.id).Get())
			{
				bShown = true;
				if (n[0] == 1) {Loop->Stop();B.OnlineLoops.Remove(E.id);}
				else Loop->SetWorldLocation(Unreal(World(n[1], n[2], n[3])));
			}
		}
		else if (E.kind == "bolt")
		{
			if (AEILightning* Bolts = AEILightning::Get(GetWorld()))
				if (const int32 Id = Bolts->Add(World(n[0], n[1], n[2]), World(n[3], n[4], n[5]), n[6], float(n[7]), n[8] != 0))
				{
					B.OnlineBolts.Add(E.id, Id);
					bShown = true;
				}
		}
		else if (E.kind == "bolto")
		{
			int32 Id = 0;
			if (B.OnlineBolts.RemoveAndCopyValue(E.id, Id))
				if (AEILightning* Bolts = AEILightning::Get(GetWorld())) {Bolts->Remove(Id);bShown = true;}
		}
		else if (E.kind == "light")
		{
			if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this))
			{
				const int32 Id = Spells->AddSpellLight({float(n[0]), float(n[1]), float(n[2]), float(n[3])}, float(n[3]), World(n[4], n[5], n[6]),
					{float(n[7]), float(n[8]), float(n[9])}, int32(n[10]), int32(n[11]), int32(n[12]));
				if (Id) B.OnlineLights.Add(E.id, Id);
				bShown = true;  // none with this seat's own lights option off
			}
		}
		else if (E.kind == "lighto")
		{
			UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this);
			if (const int32 Id = B.OnlineLights.FindRef(E.id); Spells && Id)
			{
				if (n[0] == 1) {Spells->RemoveSpellLight(Id);B.OnlineLights.Remove(E.id);}
				else if (n[0] == 2) Spells->PlaceSpellLight(Id, World(n[1], n[2], n[3]));
				else if (n[0] == 3) Spells->SteerSpellLight(Id, {float(n[1]), float(n[2]), float(n[3])});
			}
			bShown = true;
		}
		else if (E.kind == "mark")
		{
			if (U)
				if (AEIGroundMarks* Marks = AEIGroundMarks::Find(U))
				{
					if (n[0] == 2) Marks->Pool(U);
					else Marks->Hit(U, int32(n[1]), float(n[2]));
					bShown = true;
				}
		}
		bShown ? ++Arena->OnlineEventsShown : ++Arena->OnlineReplayFailed;
		if (bShown) ++Arena->OnlineShownKinds.FindOrAdd(OnlineWide(E.kind + (E.kind == "snd" ? std::to_string(int(n[0])) : std::string())));
	}
}
void AEIArenaGameMode::OnlineDropReplays(FEIArenaBoard& B)
{
	// A board no longer shown (a board switch, the fight's end, a new battle): its host effects end here too.
	if (B.OnlineFx.IsEmpty() && B.OnlineLoops.IsEmpty() && B.OnlineBolts.IsEmpty() && B.OnlineLights.IsEmpty()) return;
	TGuardValue<bool> Replaying(Arena->bOnlineReplaying, true);
	if (AEIParticles* Fx = AEIParticles::Find(this)) for (const auto& P : B.OnlineFx) Fx->Release(P.Value);
	for (const auto& P : B.OnlineLoops) if (UAudioComponent* Loop = P.Value.Get()) Loop->Stop();
	if (AEILightning* Bolts = AEILightning::Get(GetWorld())) for (const auto& P : B.OnlineBolts) Bolts->Remove(P.Value);
	if (UEISpellSubsystem* Spells = UEISpellSubsystem::Get(this)) for (const auto& P : B.OnlineLights) Spells->RemoveSpellLight(P.Value);
	B.OnlineLights.Reset();
	B.OnlineFx.Reset();
	B.OnlineLoops.Reset();
	B.OnlineBolts.Reset();
}
AEIUnit* AEIArenaGameMode::OnlineSpawnReplica(FEIArenaBoard& B, int64 Key, const Value& Record, int32 Team)
{
	// ArenaPveMatch.apply_board's full records: a fighter the host spawned in the fight.
	ei::arena::Placement P;
	bool bEcho = false;
	double EchoHealth = 0;
	if (Key < ei::arena::online::SpawnKeyBase || !ei::arena::online::decodeSpawn(Record, Team, P, bEcho, &EchoHealth)) return nullptr;
	AEIUnit* U = SpawnFighter(B, {P, -1}, bEcho);
	if (!U) return nullptr;
	for (auto& A : B.Actors)
		if (A->Unit.Get() == U) {A->OnlineKey = Key;A->bOnlineEcho = bEcho;}
	// CombatEffects::spawnEcho's look from the same rule as the host's (echoLook), not the raw prototype (ONE-echo).
	if (bEcho && Arena->Rules && Arena->Content)
	{
		ei::arena::BudgetStats Stats = ArenaReadStats(U);
		ei::arena::TunedPrototype Proto;
		if (const auto* Row = Arena->Content->find("monster_prototypes", P.id)) Proto.row = *Row;
		ei::arena::echoLook(*Arena->Rules, EchoHealth, Stats, Proto);
		ArenaShowEcho(U, Stats, Proto);
	}
	++Arena->OnlineReplicasSpawned;
	if (bEcho) ++Arena->OnlineEchoReplicas;
	return U;
}
void AEIArenaGameMode::OnlineFrame(const Value& Row)
{
	if (!Arena || !OnlineGuest() || !Run()) return;
	const std::string Kind = Row.get("t").text();
	if (Kind == "state")
	{
		auto* League = static_cast<ei::arena::Tournament*>(Run());
		const std::string OldStage = ei::arena::online::combatStage(League->stage, OnlineNarrow(Arena->OnlineGlobalStage));
		const int OldWave = League->wave;
		// ArenaOnlineScreen._refresh: purchases are asynchronous, so the confirmed army shows the upgrades.
		const TMap<int32, int32> OldRanks = CompanyRanks();
		const int OldLevel = League->capacity(), OldTraining = League->training;
		const bool bHadRoster = !Arena->OnlineKey.IsEmpty();
		const Value& Project = Row.get("project");
		if (!League->restore(Project)) {UE_LOG(LogTemp, Warning, TEXT("Online autochess: a state did not restore"));return;}
		// Restore checks rewards against the company seed. Both peers draw the
		// same match and neutral rounds using the authoritative room seed.
		const int64 Seed = Row.get("seed").integer(League->runSeed);
		if (Seed >= 1 && Seed <= 99999999) League->runSeed = Seed;
		League->stage = Project.get("stage").text();  // restore turns a saved fight back into preparation
		League->showRound(Project);  // the finished boards and the health they left, as the host's own (CL-982)
		League->preparationLeft = Row.get("left").number();
		League->preparingBattle = Row.get("staging").boolean();
		Arena->OnlineReady = Row.get("own_ready").boolean();
		Arena->OnlineCanUndo = Row.get("undo").boolean();
		Arena->ResultLeft = float(Row.get("result_left").number());
		Arena->OnlineGlobalStage = OnlineWide(Row.get("global_stage").text());
		// An eliminated seat keeps watching the room's rounds (AUD-afd10ae).
		const std::string Stage = ei::arena::online::combatStage(League->stage, Row.get("global_stage").text());
		// Each board the host has decided ends here as it does there (CL-981); a board that did not count has no end.
		const auto EndBoards = [&]
		{
			for (const auto& [Player, Result] : League->boardResults)
				if (const auto Found = Arena->Boards.find(Player); Found != Arena->Boards.end() && Found->second
					&& Found->second->OnlineBoardDone.IsSet() && !Found->second->OnlineBoardDone.GetValue())
				{
					Found->second->OnlineBoardDone = true;
					// The last poses received stand; a clip still on its way would end the idle EndBoard starts.
					for (auto& A : Found->second->Actors)
						if (AEIUnit* U = A->Unit.Get())
							if (FEIReplicaPlayback Last; Arena->OnlinePlayback.RemoveAndCopyValue(U, Last) && !Last.Empty())
								U->SetActorLocationAndRotation(Last.LastPoseFeet, FRotator(0, Last.LastPoseYaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
					if (!Result.voided) EndBoard(*Found->second, Result.winner);
				}
		};
		if (OldWave == League->wave) EndBoards();
		if (OldStage == "fight" && (Stage != "fight" || OldWave != League->wave))
			for (auto& Pair : Arena->Boards)
				if (Pair.second) Pair.second->OnlineBoardDone.Reset();
		const int32 Speed = int32(Row.get("speed").integer());
		const bool bSpeedChanged = Arena->Speed != float(Speed);
		Arena->Speed = float(Speed);
		Arena->OnlineSeats.Reset();
		for (const Value& S : Row.get("seats").array()) Arena->OnlineSeats.Add(int32(S.integer()));
		Arena->OnlineNames.Reset();
		for (const Value& N : Row.get("names").array()) Arena->OnlineNames.Add(OnlineWide(N.text()));
		Arena->OnlineSaleQuotes.Reset();
		if (Row.get("sale_quotes").isArray()) for (const Value& Q : Row.get("sale_quotes").array())
			if (Q.isArray() && Q.array().size() == 2) Arena->OnlineSaleQuotes.Add(int32(Q.array()[0].integer()), int32(Q.array()[1].integer()));
		FString Key = FString::Printf(TEXT("%d/%hs/"), League->wave, League->stage.c_str());
		for (int P = 0; P < ei::arena::PlayerCount; ++P)
		{
			Key += FString::Printf(TEXT("%d:%d;"), P, League->health(P));
			for (const auto& E : League->company(P).army) Key += FString::Printf(TEXT("%d,%d,%d,%.1f,%.1f;"), E.uid, E.rank, E.deployed ? 1 : 0, E.point.x, E.point.y);
		}
		const FString Shop = OnlineText(Project.get("shop").isArray() ? Value::Object{{"s", Project.get("shop")}, {"g", League->gold}, {"t", League->training}, {"r", Arena->OnlineReady}, {"i", Project.get("items")}, {"o", Project.get("item_offers")}} : Value::Object{});
		const bool bRoster = Key != Arena->OnlineKey;
		const bool bUi = bRoster || Shop != Arena->OnlineUiKey;
		Arena->OnlineKey = Key;
		Arena->OnlineUiKey = Shop;
		const bool bTrained = League->capacity() != OldLevel || League->training != OldTraining;
		PresentCompanyChange(bRoster && bHadRoster ? OldRanks : TMap<int32, int32>(), OldLevel, OldTraining, Arena->OnlineTrainPending);
		if (bTrained) Arena->OnlineTrainPending = false;
		if (Stage == "fight" && (OldStage != "fight" || OldWave != League->wave))
		{
			// ArenaOnlineScreen: the frozen armies, shown only; the frames move them.
			for (int P : League->alivePlayers()) OnlineBuildFighters(P);
			RoundFightBegins();
			EndBoards();  // a board that could not be set up
		}
		// The fought boards stand through the result, as the host's, which builds again for the next preparation (CL-981).
		else if (bRoster && Stage == "prepare")
		{
			for (int P : League->alivePlayers()) BuildBoard(P, false);
			Watch(Arena->Watched, Arena->bOverview, false);
		}
		// The host's 1x/2x reaches the guest's clocks at once, also mid-fight (ONE-059611d).
		if (bSpeedChanged || Stage != "fight") ApplyBattleSpeed();
		PresentDefeat();  // an elimination delivered by the host's state (arena_pve_screen.gd:2623-2624)
		if (bUi) RefreshScreen();
		return;
	}
	if (Kind == "board")
	{
		auto* League = static_cast<ei::arena::Tournament*>(Run());
		if (Row.get("round").integer() != League->wave || !OnlineGuestCombat() || Arena->OnlineSeats.IsEmpty()) return;
		const int32 Local = Arena->OnlineSeats.IndexOfByKey(int32(Row.get("seat").integer()));
		const auto It = Arena->Boards.find(Local);
		if (It == Arena->Boards.end() || !It->second) return;
		FEIArenaBoard& B = *It->second;
		B.OnlineSeen = FPlatformTime::Seconds();
		B.Time = Row.get("time").number();
		if (!B.OnlineBoardDone.IsSet()) return;
		std::vector<ei::arena::online::MissilePose> Flying;
		if ((Arena->bOverview || Local == Arena->Watched) && ei::arena::online::decodeMissiles(Row.get("missiles"), Flying))
		{
			auto& Shown = Arena->OnlineMissiles.FindOrAdd(Local);
			TArray<EICoopProjectileVisuals::FPose> Poses;
			for (const auto& P : Flying)
			{
				const auto W = ei::arena::boardWorld(B.Player, {P.x, P.y});
				Poses.Add({P.id, P.direct, FVector(W.x * 100, -W.y * 100, P.z), FRotator(P.pitch, P.yaw, P.roll)});
			}
			EICoopProjectileVisuals::Show(*GetWorld(), Poses, Shown);
			Arena->OnlineMissileSeen.Add(Local, FPlatformTime::Seconds());
		}
		if (Row.get("damage").isArray())
		{
			auto& Ledger = Arena->DamageByPlayer.FindOrAdd(Local);
			Ledger.Reset();
			for (const Value& D : Row.get("damage").array())
				if (D.isArray() && D.array().size() == 2 && D.array()[1].isNumber() && D.array()[1].number() >= 0 && D.array()[1].number() < 1e9)
					Ledger.Add(int32(D.array()[0].integer()), D.array()[1].number());
		}
		++Arena->OnlineBoardsApplied;
		for (const Value& Rows : Row.get("rows").array())
		{
			const Value::Array& R = Rows.array();
			if (R.size() < 15) continue;
			const FEIArenaActor* A = OnlineActor(B, R[0].integer(), R[1].integer());
			AEIUnit* U = A ? A->Unit.Get() : nullptr;
			const bool bSpawned = !U && R.size() >= 16;
			if (bSpawned) U = OnlineSpawnReplica(B, R[1].integer(), R[15], int32(R[0].integer()));
			if (!U) continue;
			const auto World = ei::arena::boardWorld(B.Player, {R[2].number(), R[3].number()});
			const FVector Feet(World.x * 100, -World.y * 100, R[4].number());
			// The co-op replica's playback (CL-984); the fighter's pivot is its capsule's centre.
			FEICoopMotion Motion;
			Motion.Feet = FVector(Feet.X, Feet.Y, Feet.Z + U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight());
			Motion.Yaw = float(R[5].number());
			Motion.HostTime = Row.get("clock").number();
			Motion.Clip = OnlineWide(R[9].text());
			Motion.Pose = float(R[10].number());
			Motion.Rate = float(R[11].number());
			const bool bFalls = R[8].boolean() && U->IsAlive();
			FEIReplicaPlayback& Playback = Arena->OnlinePlayback.FindOrAdd(U);
			const double Now = FPlatformTime::Seconds();
			const bool bFirst = Playback.Empty();
			const bool bStale = Playback.LastSnapshotTime >= 0 && Now - Playback.LastSnapshotTime > .5;  // a board watched again
			Playback.Arrived(Now);
			const bool bPlace = bFirst || bStale || bFalls
				|| FEIReplicaPlayback::Jumps(U->GetActorLocation(), Motion.Feet, GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation());
			if (bPlace)
			{
				U->SetActorLocationAndRotation(Motion.Feet, FRotator(0, Motion.Yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
				Playback.Restart(Motion, true);
			}
			else Playback.Push(Motion, true);
			// Its magic first: the maximum, the build and the stun hold follow from it as on the host (CL-983).
			if (U->IsAlive()) U->TakeEffects(OnlineEffects(R[14]));
			U->HP = float(R[6].number());
			U->Mana = float(R[7].number());
			const Value::Array& Parts = R[12].array();
			const Value::Array& States = R[13].array();
			TArray<float> Health;
			TArray<int32> PartStates;
			for (const Value& Part : Parts) Health.Add(float(Part.number()));
			for (const Value& State : States) PartStates.Add(int32(State.integer()));
			// CL-970: the host decided the wound, the death and its fall; AEIUnit shows them as it does the host's own.
			Arena->OnlineSeveredShown += FMath::CountBits(uint32(U->TakeDecidedBody(Health, PartStates)));
			if (R[8].boolean())
			{
				U->DieInClip(Motion.Clip);
				// A corpse of a board just opened lies in the host's phase, it does not fall again; a death seen blends in.
				if (!bFalls || !(bFirst || bStale)) continue;
			}
			if (bPlace && U->Figure && !Motion.Clip.IsEmpty()) U->Figure->Resume(Motion.Clip, Motion.Rate, Motion.Pose);
		}
		if (Arena->bOverview || Local == Arena->Watched) OnlineFightEvents(Local, Row.get("events"));
	}
}
void AEIArenaGameMode::OnlineBuildFighters(int32 Local)
{
	BuildBoard(Local, true);
	const auto It = Arena->Boards.find(Local);
	if (It == Arena->Boards.end() || !It->second) return;
	FEIArenaBoard& B = *It->second;
	OnlineDropReplays(B);  // a new battle generation
	B.bFighting = false;
	B.OnlineBoardDone = false;
	OnlineClearMissiles(Local);  // a new battle generation
	B.Effects.reset();
	for (auto& A : B.Actors)
		if (AEIUnit* U = A->Unit.Get()) HoldFighter(*U);
}
void AEIArenaGameMode::OnlineGuestTick(float Real)
{
	auto* League = static_cast<ei::arena::Tournament*>(Run());
	if (!League) return;
	if (League->stage == "prepare") AdvancePreparation(Real);
	// The host's countdowns between its snapshots (Run::elapseStage, CL-347: this had been the guest's own copy); the
	// host's snapshot ends the stage, so a guest acts on no expiry.
	League->elapseStage(Real, Arena->ResultLeft);
	for (auto& Pair : Arena->Boards)  // the screen door of an invisible fighter, as AEIUnit::Tick does for the host's
		if (Pair.second)
			for (auto& A : Pair.second->Actors)
				if (AEIUnit* U = A->Unit.Get(); U && U->Figure && !U->IsActorTickEnabled()) U->ShowStealth(Real);
	// Between the host's ten frames a second.
	const double Dilation = GetWorld()->GetWorldSettings()->GetEffectiveTimeDilation();
	for (auto It = Arena->OnlinePlayback.CreateIterator(); It; ++It)
	{
		AEIUnit* U = It.Key().Get();
		if (!U) {It.RemoveCurrent();continue;}
		double Frame = 0;
		const auto Pose = It.Value().Advance(Real, 1., Frame);
		U->SetActorLocationAndRotation(FVector(Pose.x, Pose.y, Pose.z), FRotator(0, Pose.yaw, 0), false, nullptr, ETeleportType::TeleportPhysics);
		FEIReplicaPlayback::FTimedClip Clip;
		float Ahead = 0;
		if (It.Value().Reach(Clip, Ahead) && U->IsAlive() && U->Figure && !Clip.Clip.IsEmpty()) It.Value().Show(*U->Figure, Clip, Ahead, Dilation);
	}
	if (!OnlineGuestCombat())
	{
		Arena->OnlinePlayback.Reset();
		OnlineClearMissiles(-1);
		for (auto& Pair : Arena->Boards) if (Pair.second && Pair.second->FxFinishRemaining <= 0) OnlineDropReplays(*Pair.second);
	}
	else
	{
		for (auto& Pair : Arena->Boards)
			if (Pair.second && Pair.second->FxFinishRemaining <= 0 && FPlatformTime::Seconds() - Pair.second->OnlineSeen > .5) OnlineDropReplays(*Pair.second);
		// A board the host stopped sending (a board switch): no queued arrow lands in the next view.
		const double Now = FPlatformTime::Seconds();
		TArray<int32> Stale;
		for (const auto& Seen : Arena->OnlineMissileSeen) if (Now - Seen.Value > .35) Stale.Add(Seen.Key);
		for (int32 Local : Stale) OnlineClearMissiles(Local);
	}
}
void AEIArenaGameMode::ApplyBattleSpeed()
{
	// arena_online_screen.gd _process (Engine.time_scale = battle_speed while the room fights) and the offline key:
	// one rule for the host, every guest and a solo run (ONE-059611d).
	const bool bFight = OnlineGuest() ? OnlineGuestCombat() : Run() && Run()->stage == "fight";
	UGameplayStatics::SetGlobalTimeDilation(this, bFight && Arena ? Arena->Speed : 1);
}
int32 AEIArenaGameMode::SaleValue(const ei::arena::Entry& E) const
{
	if (OnlineGuest() && Arena)
		if (const int32* Quote = Arena->OnlineSaleQuotes.Find(E.uid)) return *Quote;
	return Run() ? Run()->saleValue(E) : 0;
}
TMap<int32, int32> AEIArenaGameMode::CompanyRanks() const
{
	TMap<int32, int32> Ranks;
	if (const auto* Own = Run()) for (const auto& E : Own->army) Ranks.Add(E.uid, E.rank);
	return Ranks;
}
void AEIArenaGameMode::PresentCompanyChange(const TMap<int32, int32>& OldRanks, int32 OldLevel, int32 OldTraining, bool bTrainAsked)
{
	// One presentation for the host's applied action and a guest's arrived state (ONE-rank).
	const auto* Own = Run();
	if (!Own) return;
	if (!OldRanks.IsEmpty() && Arena && Arena->Screen.IsValid()) Arena->Screen->PresentRanks(OldRanks);
	if (bTrainAsked && (Own->capacity() != OldLevel || Own->training != OldTraining))
		UEIAudioSubsystem::Ui(this, Own->capacity() > OldLevel ? TEXT("buttons\\subcomplete.wav") : TEXT("buttons\\camp\\buy.wav"));
}
static bool ArenaRunDefeated(const AEIArenaGameMode& Mode, const FEIArenaState& Arena)
{
	const ei::arena::Run* R = Mode.Run();
	if (!R) return false;
	const auto* League = Arena.Mode ? static_cast<const ei::arena::Tournament*>(R) : nullptr;
	return ei::arena::ui::runDefeated(R->stage, R->lives, League && !League->placements.empty() ? League->placements[0] : 0);
}
void AEIArenaGameMode::PresentBoardEnd(int32 Board, int32 Winner)
{
	// Only the battle this seat shows (ArenaPveScreen's battle.finished).
	if (!Arena || Board != Arena->Watched) return;
	BoardEnds.Add(FString::Printf(TEXT("%d:%d"), Run() ? Run()->wave : 0, Winner));
	Arena->SettleLeft = 1.6;  // arena_pve_match.gd _resolved: settle_remaining = 1.6 for a rendered battle (PAR-529d868)
	const ei::arena::Run* R = Run();
	if (const char* Cue = ei::arena::ui::roundCue(Arena->Cues, Winner, ArenaRunDefeated(*this, *Arena), Arena->bLanding, R ? R->wave : 0))
		UEIAudioSubsystem::Ui(this, UTF8_TO_TCHAR(Cue));
}
void AEIArenaGameMode::PresentDefeat()
{
	if (!Arena) return;
	const ei::arena::Run* R = Run();
	if (const char* Cue = ei::arena::ui::defeatCue(Arena->Cues, ArenaRunDefeated(*this, *Arena), Arena->bLanding, R ? R->wave : 0))
		UEIAudioSubsystem::Ui(this, UTF8_TO_TCHAR(Cue));
}
void AEIArenaGameMode::RoundFightBegins()
{
	if (!Arena) return;
	++Arena->RoundStarts;
	// The fighting armies, kept with this round's damage until the next fight (AUD-e66d1a7).
	// CL-923: a rejected start must leave both the old army and its totals visible.
	Arena->DamageByPlayer.Reset();
	Arena->DamageArmyByPlayer.Reset();
	if (auto* Fight = Run())
	{
		if (Arena->Mode)
		{
			auto* Teams = static_cast<ei::arena::Tournament*>(Fight);
			for (const int P : Teams->alivePlayers()) Arena->DamageArmyByPlayer.Add(P, Teams->company(P).army);
		}
		else Arena->DamageArmyByPlayer.Add(0, Fight->army);
	}
	Arena->Selected = 0;
	Arena->PickedItem = 0;
	ApplyBattleSpeed();
	Watch(Arena->Watched, Arena->bOverview, false);
	// arena_tournament_battles.gd _first_watchable: a seat that is out follows a living board, the host as a guest
	// (ONE-f8143ec).
	if (Arena->Mode && !Arena->bOverview && Run())
	{
		auto* League = static_cast<ei::arena::Tournament*>(Run());
		if (League->health(Arena->Watched) <= 0)
			for (int P : League->alivePlayers()) {Watch(P, false, true);break;}
	}
}
bool AEIArenaGameMode::CanUndo() const
{
	const ei::arena::Run* R = Run();
	return R && ei::arena::online::undoOffered(OnlineGuest(), Arena && Arena->OnlineCanUndo, R->canUndo());
}
bool AEIArenaGameMode::OnlineGuestCombat() const
{
	return OnlineGuest() && Run() && Arena && ei::arena::online::combatStage(Run()->stage, OnlineNarrow(Arena->OnlineGlobalStage)) == "fight";
}
void AEIArenaGameMode::OnlineWatch(int32 Player, bool bOverview)
{
	if (!OnlineGuest() || Arena->OnlineSeats.IsEmpty()) return;
	const int32 Server = bOverview ? -1 : Arena->OnlineSeats.IsValidIndex(Player) ? Arena->OnlineSeats[Player] : -1;
	Arena->Online->SendView(Server);
}
int32 AEIArenaGameMode::OnlineServerSeat(int32 Local) const
{
	return Arena && Arena->OnlineSeats.IsValidIndex(Local) ? Arena->OnlineSeats[Local] : Local;
}
FString AEIArenaGameMode::LocalPlayerName() const
{
	const UGameInstance* GI = GetGameInstance();
	const auto* Frontend = GI ? GI->GetSubsystem<UEICoopFrontend>() : nullptr;
	const FString Name = Frontend ? Frontend->PlayerName.TrimStartAndEnd() : FString();
	return Name.IsEmpty() ? FString(TEXT("Player")) : Name;
}
FString AEIArenaGameMode::OnlineName(int32 Local) const
{
	if (!OnlineSession()) return FString();
	if (OnlineGuest()) return Arena->OnlineNames.IsValidIndex(Local) ? Arena->OnlineNames[Local] : FString();
	const auto* M = Arena->Online->Members().Find(Local);
	return M ? OnlineWide(M->name) : FString();
}
bool AEIArenaGameMode::OnlineOwnReady() const
{
	if (!OnlineSession()) return false;
	return OnlineGuest() ? Arena->OnlineReady : Arena->Room && Arena->Room->isReady(0);
}
bool AEIArenaGameMode::OnlineAction(const FString& Key, int32 Id)
{
	// ArenaOnlineView: everything that changes a company is an intent; selection stays here.
	if (!OnlineSession() || !Run()) return false;
	auto* Online = Arena->Online.Get();
	auto* League = static_cast<ei::arena::Tournament*>(Run());
	const auto Send = [&](const TCHAR* Action, Value::Array Args = {}) {Online->Command(Action, std::move(Args));};
	if (Key == TEXT("mainmenu"))
	{
		Online->Close();
		Arena->Online = nullptr;
		return false;  // the ordinary way to the menu
	}
	if (Key == TEXT("menu")) {Arena->bMenu = !Arena->bMenu;RefreshScreen();return true;}
	if (Key == TEXT("pause") || Key == TEXT("save") || Key == TEXT("new") || Key == TEXT("advance") || Key == TEXT("reward")) return true;  // online clocks keep running
	if (Key == TEXT("speed"))
	{
		if (Online->IsHost()) Send(TEXT("speed"), {Arena->Speed < 2 ? 2 : 1});
		return true;
	}
	ei::arena::Run& Own = League->company(0);
	if (Key == TEXT("start")) {Send(TEXT("ready"));RefreshScreen();return true;}
	// ArenaOnlineView (arena_online_view.gd): the company's calls are intents to the host, whose state brings the
	// change; the seat refuses only what it cannot send. The screen's flow is every seat's CompanyAction (CL-490).
	struct FIntents final : ei::arena::CompanyOps
	{
		AEIArenaGameMode& Mode;
		UEIArenaOnline& Online;
		ei::arena::Run& Own;
		FIntents(AEIArenaGameMode& InMode, UEIArenaOnline& InOnline, ei::arena::Run& InOwn) : Mode(InMode), Online(InOnline), Own(InOwn) {}
		std::string Send(const TCHAR* Action, Value::Array Args = {}) {Online.Command(Action, std::move(Args));return {};}
		std::string equipItem(int Item, int Unit) override {return Send(TEXT("equip_item"), {Item, Unit});}
		std::string bench(int Uid, int Slot) override {return Send(TEXT("bench"), {Uid, Slot});}
		std::string swapFromBench(int Uid, int Deployed) override {return Send(TEXT("swap"), {Uid, Deployed});}
		std::string buy(int Index) override {return Send(TEXT("buy"), {Index});}
		std::string refresh() override {return Send(TEXT("refresh"));}
		void lockOffer(int Index) override {Send(TEXT("lock"), {Index});}
		std::string train() override {Mode.Arena->OnlineTrainPending = Online.IsGuest();return Send(TEXT("train"));}
		void arrange() override {Send(TEXT("arrange"));}
		std::string evolve(int Uid) override {return Send(TEXT("evolve"), {Uid});}
		std::string sell(int Uid) override
		{
			// ArenaOnlineView.sell: the creature's quoted sale value goes with it.
			const ei::arena::Entry* E = Own.unit(Uid);
			if (!E) return "Choose a creature from your army.";
			return Send(TEXT("sell"), {Uid, Mode.SaleValue(*E)});
		}
		void undo() override {Send(TEXT("undo"));}
		std::string chooseItem(int Index) override {return Send(TEXT("choose_item"), {Index});}
	} Ops(*this, *Online, Own);
	bool bChanged = false;
	if (!CompanyAction(Key, Id, Own, Ops, bChanged)) return false;
	RefreshScreen();
	return true;
}
void AEIArenaGameMode::OnlineFields(FJsonObject& J) const {(void)J;}
