#include "EIHostilitySubsystem.h"
#include "EIMods.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/WorldSettings.h"
#include "Components/CapsuleComponent.h"
#include "EIMapActor.h"
#include "EICoopCommandFacade.h"
#include "Engine/EngineBaseTypes.h"
#include "EIArenaHooks.h"

#include <algorithm>

#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIObjectActivity.h"
#include "Engine/World.h"


namespace
{
// Resolve the map once before the original help or witness rule compares nearby sides.
auto WorldRelations(const UObject* Context)
{
	return [Map = AEIMapActor::Find(Context)](int A, int B) { return AEIMapActor::ReadRelation(Map, A, B); };
}
}

UEIHostilitySubsystem* UEIHostilitySubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	return World ? World->GetSubsystem<UEIHostilitySubsystem>() : nullptr;
}

void UEIHostilitySubsystem::Register(AEIUnit* Unit, float HelpRadius)
{
	// Arena owns independent board registries; campaign alarms/help/noise
	// must never share these repeated side IDs across concurrent boards.
	if (EIArenaHooks::IsArena(Unit)) return;
	if (!Unit || Unit->HostilityId >= 0)
	{
		return;
	}
	Unit->HostilityId = Registry.Add(Unit);
	ei::play::HostilityUnit H;
	H.helpRadius = ei::play::helpRadius(HelpRadius);
	Units.push_back(H);
	ei::play::AlarmUnit A;
	A.party = Unit->bPlayerUnit;
	if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController()))
	{
		for (const FEIUnitLogic& L : AI->Logics)
		{
			A.cond.push_back(L.AlarmCond);
			A.raise.push_back(L.AlarmRaise);
			A.use.push_back(L.AlarmUse);
		}
	}
	AlarmUnits.push_back(A);
}

void UEIHostilitySubsystem::JoinParty(AEIUnit* Unit)
{
	if (!Unit || Unit->HostilityId < 0)
	{
		return;
	}
	Units[size_t(Unit->HostilityId)].helpRadius = ei::play::helpRadius(-1.0f);
	ei::play::AlarmUnit& A = AlarmUnits[size_t(Unit->HostilityId)];
	A.party = true;
	A.cond.clear();
	A.raise.clear();
	A.use.clear();
}

void UEIHostilitySubsystem::LeaveParty(AEIUnit* Unit, float HelpRadius)
{
	if (!Unit || Unit->HostilityId < 0)
	{
		return;
	}
	Units[size_t(Unit->HostilityId)].helpRadius = ei::play::helpRadius(HelpRadius);
	ei::play::AlarmUnit& A = AlarmUnits[size_t(Unit->HostilityId)];
	A.party = false;
	A.cond.clear();
	A.raise.clear();
	A.use.clear();
	if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController()))
	{
		for (const FEIUnitLogic& L : AI->Logics)
		{
			A.cond.push_back(L.AlarmCond);
			A.raise.push_back(L.AlarmRaise);
			A.use.push_back(L.AlarmUse);
		}
	}
}

void UEIHostilitySubsystem::Alert(AEIUnit* Unit)
{
	if (Unit && Unit->HostilityId >= 0 && !AlarmUnits[size_t(Unit->HostilityId)].alerted)
	{
		++Alerts;
		Alarms.alert(AlarmUnits, Unit->HostilityId);
	}
}

FVector UEIHostilitySubsystem::AlarmPoint(int32 Index) const
{
	if (Index < 0 || Index >= ei::play::AlarmSlots)
	{
		return FVector::ZeroVector;
	}
	const ei::Vec2 P = Alarms.alarms[size_t(Index)].pos;
	return FVector(P.x * 100.0, -P.y * 100.0, 0.0);
}

void UEIHostilitySubsystem::Switched(const std::vector<int>& Which)
{
	for (int K : Which)
	{
		AEIUnit* U = Registry.IsValidIndex(K) ? Registry[K].Get() : nullptr;
		AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
		if (!AI)
		{
			continue;
		}
		++LogicSwitches;
		const int32 Idx = AlarmUnits[size_t(K)].logicIdx;
		FVector At = AlarmPoint(Idx);
		At.Z = EILogicAt(U).Z;
		AI->SwitchLogic(Idx, At);  // SwitchLogic sets the descriptor's help radius
	}
}

void UEIHostilitySubsystem::SetHelpRadius(AEIUnit* Unit, float HelpRadius)
{
	if (!Unit || Unit->bPlayerUnit || Unit->HostilityId < 0 || Unit->HostilityId >= int32(Units.size())) return;
	Units[size_t(Unit->HostilityId)].helpRadius = ei::play::helpRadius(HelpRadius);
}

float UEIHostilitySubsystem::HelpRadiusOf(const AEIUnit* Unit) const
{
	return Unit && Unit->HostilityId >= 0 && Unit->HostilityId < int32(Units.size()) ? Units[size_t(Unit->HostilityId)].helpRadius : -1.0f;
}

void UEIHostilitySubsystem::RaiseAlarm(int32 Index, const FVector& At, bool bForce)
{
	const bool bWas = AlarmOn(Index);
	const std::vector<int> S = Alarms.invoke(AlarmUnits, Index, {float(At.X / 100.0), float(-At.Y / 100.0)}, bForce, LogicTicks);
	AlarmsRaised += AlarmOn(Index) && (!bWas || bForce) ? 1 : 0;
	Switched(S);
}

bool UEIHostilitySubsystem::IsAlerted(const AEIUnit* Unit) const
{
	return Unit && Unit->HostilityId >= 0 && AlarmUnits[size_t(Unit->HostilityId)].alerted;
}

int32 UEIHostilitySubsystem::AlarmLeft(const AEIUnit* Unit) const
{
	return Unit && Unit->HostilityId >= 0 ? AlarmUnits[size_t(Unit->HostilityId)].left : ei::play::AlarmCountdown;
}

void UEIHostilitySubsystem::RestoreAlarmState(AEIUnit* Unit, int32 LogicIdx, bool bAlerted, int32 Left)
{
	if (!Unit || Unit->HostilityId < 0)
	{
		return;
	}
	ei::play::AlarmUnit& A = AlarmUnits[size_t(Unit->HostilityId)];
	if (AEIUnitAI* AI = Cast<AEIUnitAI>(Unit->GetController()); AI && LogicIdx != AI->LogicIdx && !Unit->bPlayerUnit)
	{
		A.logicIdx = LogicIdx;
		FVector At = AlarmPoint(LogicIdx);
		At.Z = EILogicAt(Unit).Z;
		AI->SwitchLogic(LogicIdx, At);
	}
	A.logicIdx = LogicIdx;
	A.left = Left;
	A.alerted = false;
	if (bAlerted)
	{
		Alarms.alert(AlarmUnits, Unit->HostilityId);  // the countdown goes on
	}
}

void UEIHostilitySubsystem::SaveAlarms(TArray<bool>& On, TArray<int32>& Time, TArray<FVector>& Pos) const
{
	On.Reset();
	Time.Reset();
	Pos.Reset();
	for (int32 I = 0; I < ei::play::AlarmSlots; ++I)
	{
		On.Add(Alarms.alarms[size_t(I)].on);
		Time.Add(Alarms.alarms[size_t(I)].time);
		Pos.Add(AlarmPoint(I));
	}
}

TArray<ei::play::DelayedSound> UEIHostilitySubsystem::SoundsFor(const AEIUnit* Listener) const
{
	TArray<ei::play::DelayedSound> Out;
	if (Listener && Listener->HostilityId >= 0)
		for (const ei::play::DelayedSound& S : Sounds)
			if (S.unit == Listener->HostilityId) Out.Add(S);
	return Out;
}

AEIUnit* UEIHostilitySubsystem::SoundThreat(const ei::play::DelayedSound& Sound) const
{
	return Registry.IsValidIndex(Sound.threat) ? Registry[Sound.threat].Get() : nullptr;
}

void UEIHostilitySubsystem::RestoreSound(const AEIUnit* Listener, const FVector2D& At, int32 Ticks, const AEIUnit* Threat)
{
	if (!Listener || Listener->HostilityId < 0 || Ticks < 0) return;
	ei::play::DelayedSound S;
	S.unit = Listener->HostilityId;
	S.at = {float(At.X), float(At.Y)};
	S.ticks = Ticks;
	S.threat = Threat ? Threat->HostilityId : -1;
	Sounds.push_back(S);
}

void UEIHostilitySubsystem::RestoreAlarms(const TArray<bool>& On, const TArray<int32>& Time, const TArray<FVector>& Pos)
{
	for (int32 I = 0; I < ei::play::AlarmSlots && I < On.Num() && I < Time.Num() && I < Pos.Num(); ++I)
	{
		Alarms.alarms[size_t(I)] = {On[I], Time[I], {float(Pos[I].X / 100.0), float(-Pos[I].Y / 100.0)}};
	}
	// The alarm clock goes on from the saved stamps: a fresh world counts from 0, so an alarm raised after the load
	// would read earlier than one raised before it (AUD-4224610). The stamps only order alarms, so the counter
	// starting at the latest of them keeps every later alarm later.
	for (int32 I = 0; I < ei::play::AlarmSlots; ++I)
	{
		LogicTicks = FMath::Max(LogicTicks, Alarms.alarms[size_t(I)].time);
	}
}

void UEIHostilitySubsystem::AlarmChecks()
{
	// _alarm_check: a noticed living hostile alerts a unit of condition 0 or 2, from the AI's enemy list (alive, not
	// hidden, hostile, not ignored). A combat target alone does not: a script's Attack on a neutral unit, or a hidden
	// or ignored one still in the noticed list, starts no countdown (AUD-cc06b6e).
	for (int32 I = 0; I < Registry.Num(); ++I)
	{
		AEIUnit* U = Registry[I].Get();
		ei::play::AlarmUnit& A = AlarmUnits[size_t(I)];
		A.dead = !U || !U->IsAlive();
		if (A.dead || A.party || A.alerted)
		{
			continue;
		}
		const int C = A.currentCond();
		const AEIUnitAI* AI = C == 0 || C == 2 ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
		if (AI && AI->HasEnemyChoice())
		{
			Alert(U);
		}
	}
	std::vector<ei::Vec2> Pos(size_t(Registry.Num()));
	for (int32 I = 0; I < Registry.Num(); ++I)
	{
		if (const AEIUnit* U = Registry[I].Get())
		{
			Pos[size_t(I)] = {float(EILogicAt(U).X / 100.0), float(-EILogicAt(U).Y / 100.0)};
		}
	}
	const int32 Before = AlarmsRaisedCount();
	Switched(Alarms.tick(AlarmUnits, Pos, LogicTicks));
	AlarmsRaised += AlarmsRaisedCount() - Before;
}

void UEIHostilitySubsystem::Refresh()
{
	for (int32 I = 0; I < Registry.Num(); ++I)
	{
		ei::play::HostilityUnit& H = Units[size_t(I)];
		const AEIUnit* U = Registry[I].Get();
		H.dead = !U || !U->IsAlive();
		H.partyOwner = EICoopCommand::Commander(U);
		if (U)
		{
			H.side = U->Side;
			const FVector P = EILogicAt(U);
			H.pos = {float(P.X / 100.0), float(-P.Y / 100.0)};  // EI metres
		}
	}
}

void UEIHostilitySubsystem::Changed(const TArray<TArray<int32>>& Before)
{
	// Every unit whose mask grew looks again at what it sees.
	for (int32 I = 0; I < Registry.Num(); ++I)
	{
		if (Before[I].Num() != int32(Units[size_t(I)].mask.size()))
		{
			if (AEIUnit* U = Registry[I].Get())
			{
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
				{
					AI->OnHostilityChanged();
				}
			}
		}
	}
}

TArray<TArray<int32>> UEIHostilitySubsystem::Masks() const
{
	TArray<TArray<int32>> Out;
	for (const ei::play::HostilityUnit& H : Units)
	{
		Out.Add(TArray<int32>(H.mask.data(), int32(H.mask.size())));
	}
	return Out;
}

void UEIHostilitySubsystem::Hate(AEIUnit* Unit, int32 Side, bool bAttacked)
{
	if (!Unit || Unit->HostilityId < 0 || Side < 0)
	{
		return;
	}
	Refresh();
	const TArray<TArray<int32>> Before = Masks();
	if (Net.hate(Units, Unit->HostilityId, Side, bAttacked))
	{
		Changed(Before);
	}
}

void UEIHostilitySubsystem::Propagate(AEIUnit* Unit)
{
	if (Unit && Unit->HostilityId >= 0)
	{
		Refresh();
		const size_t Was = Net.pending.size();
		Propagated += Net.propagate(Units, Unit->HostilityId, WorldRelations(this)) ? 1 : 0;
		ClaimsMade += int32(Net.pending.size() - Was);
	}
}

int32 UEIHostilitySubsystem::SeenMurder(AEIUnit* Dead, AEIUnit* Killer)
{
	if (!Dead || !Killer || Dead->HostilityId < 0 || Killer->HostilityId < 0)
	{
		return 0;
	}
	Refresh();
	const TArray<TArray<int32>> Before = Masks();
	const std::vector<int> Seen = Net.seenMurder(Units, Dead->HostilityId, Killer->HostilityId,
		WorldRelations(this),
		[this](int O, int Watched)
		{
			const AEIUnit* Observer = Registry[O].Get();
			const AEIUnitAI* AI = Observer ? Cast<AEIUnitAI>(Observer->GetController()) : nullptr;
			return AI && AI->Sees(Registry[Watched].Get());
		});
	// The witnesses notice the killer before the grown masks are looked at.
	for (int O : Seen)
	{
		if (AEIUnit* U = Registry[O].Get())
		{
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
			{
				AI->NoticeKiller(Killer);
			}
		}
	}
	Witnesses += int32(Seen.size());
	Changed(Before);
	return int32(Seen.size());
}

bool UEIHostilitySubsystem::Hates(const AEIUnit* Unit, int32 Side) const
{
	return Unit && Unit->HostilityId >= 0 && ei::play::Hostility::hates(Units[size_t(Unit->HostilityId)], Side);
}

TArray<int32> UEIHostilitySubsystem::Mask(const AEIUnit* Unit) const
{
	if (!Unit || Unit->HostilityId < 0)
	{
		return {};
	}
	const std::vector<int>& M = Units[size_t(Unit->HostilityId)].mask;
	return TArray<int32>(M.data(), int32(M.size()));
}

void UEIHostilitySubsystem::ForgetSide(int32 SideA, int32 SideB)
{
	for (int32 I = 0; I < Registry.Num() && I < int32(Units.size()); ++I)
	{
		const AEIUnit* U = Registry[I].Get();
		if (U && U->Side == SideA)
		{
			std::vector<int>& M = Units[size_t(I)].mask;
			M.erase(std::remove(M.begin(), M.end(), SideB), M.end());
		}
	}
}

void UEIHostilitySubsystem::RestoreMask(AEIUnit* Unit, const TArray<int32>& Sides)
{
	if (Unit && Unit->HostilityId >= 0)
	{
		Units[size_t(Unit->HostilityId)].mask.assign(Sides.GetData(), Sides.GetData() + Sides.Num());
	}
}

void UEIHostilitySubsystem::AddEnemy(AEIUnit* Unit, int32 Side)
{
	if (!Unit || Unit->HostilityId < 0 || Unit->HostilityId >= int32(Units.size())) return;
	const int32 Bit = Side & 31;
	if (Hates(Unit, Bit)) return;
	Refresh();
	const TArray<TArray<int32>> Before = Masks();
	Units[size_t(Unit->HostilityId)].mask.push_back(Bit);
	Changed(Before);
}

void UEIHostilitySubsystem::NewFaction(AEIUnit* Unit)
{
	if (!Unit || Unit->HostilityId < 0 || Unit->HostilityId >= int32(Units.size())) return;
	const int Id = Unit->HostilityId;
	Units[size_t(Id)].mask.clear();
	Net.pending.erase(std::remove_if(Net.pending.begin(), Net.pending.end(),
		[Id](const ei::play::Hostility::Claim& C) { return C.unit == Id; }), Net.pending.end());
}

std::vector<ei::play::Listener> UEIHostilitySubsystem::Listeners() const
{
	std::vector<ei::play::Listener> Out(size_t(Registry.Num()));
	for (int32 I = 0; I < Registry.Num(); ++I)
	{
		ei::play::Listener& L = Out[size_t(I)];
		const AEIUnit* U = Registry[I].Get();
		L.dead = !U || !U->IsAlive();
		if (!U)
		{
			continue;
		}
		const FVector P = EILogicAt(U);
		L.side = U->Side;
		L.party = U->bPlayerUnit;
		// AUD-8514dd0: the original compares the stored positions, which stand on the floor; the logical location
		// is the capsule's centre, so a short source and a tall listener on one floor were heard apart.
		const UCapsuleComponent* Body = U->GetCapsuleComponent();
		const double Feet = P.Z - (Body ? Body->GetScaledCapsuleHalfHeight() : 0.0);
		L.pos = {float(P.X / 100.0), float(-P.Y / 100.0), float(Feet / 100.0)};
		const bool bRunning = U->bRunning && U->GetVelocity().Size2D() > 10.0f;
		L.hearing = ei::play::hearFactor(bRunning, U->Stance) * U->HearingRange();
		const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
		L.suspicion = AI ? AI->SuspicionLevel() : -1e30f;
	}
	return Out;
}

void UEIHostilitySubsystem::CallForHelp(AEIUnit* Caller, AEIUnit* Threat)
{
	if (!Caller || Caller->HostilityId < 0 || !Threat)
	{
		return;
	}
	++HelpCalls;
	const FVector P = EILogicAt(Threat);
	ei::play::callForHelp(Sounds, Listeners(), Caller->HostilityId, {float(P.X / 100.0), float(-P.Y / 100.0)},
		Threat->HostilityId, Units[size_t(Caller->HostilityId)].helpRadius, WorldRelations(this));
}

void UEIHostilitySubsystem::CallForHelpHere(AEIUnit* Caller)
{
	if (!Caller || Caller->HostilityId < 0)
	{
		return;
	}
	++HelpCalls;
	const FVector P = EILogicAt(Caller);
	ei::play::callForHelp(Sounds, Listeners(), Caller->HostilityId, {float(P.X / 100.0), float(-P.Y / 100.0)},
		-1, Units[size_t(Caller->HostilityId)].helpRadius, WorldRelations(this));
}

void UEIHostilitySubsystem::Noise(AEIUnit* Source, float Loud)
{
	TOptional<std::vector<ei::play::Listener>> CurrentListeners;
	QueueNoise(Source, Loud, CurrentListeners);
}

void UEIHostilitySubsystem::NoiseAt(AEIUnit* Source, const FVector& At, float Loud, int32 Ticks)
{
	if (!Source || Source->HostilityId < 0 || Loud <= 0.0f)
	{
		return;
	}
	++NoisesMade;
	const std::vector<ei::play::Listener> Now = Listeners();
	++NoiseListenerSnapshots;
	NoiseHearers += ei::play::noiseEventAt(Sounds, Now, Source->HostilityId, {float(At.X / 100.0), float(-At.Y / 100.0), float(At.Z / 100.0)},
		Loud, [this](int O, int Src)
	{
		++NoiseDiplomacyChecks;
		const AEIUnit* Listener = Registry[O].Get();
		const AEIUnitAI* AI = Listener ? Cast<AEIUnitAI>(Listener->GetController()) : nullptr;
		return AI && AI->IsHostile(Registry[Src].Get());
	}, Ticks);
}

void UEIHostilitySubsystem::QueueNoise(AEIUnit* Source, float Loud, TOptional<std::vector<ei::play::Listener>>& ListenersForPass)
{
	if (!Source || Source->HostilityId < 0 || Loud <= 0.0f)
	{
		return;
	}
	++NoisesMade;
	if (!ListenersForPass.IsSet())
	{
		ListenersForPass.Emplace(Listeners());
		++NoiseListenerSnapshots;
	}
	NoiseHearers += ei::play::noiseEvent(Sounds, ListenersForPass.GetValue(), Source->HostilityId, Loud, [this](int O, int Src)
	{
		++NoiseDiplomacyChecks;
		const AEIUnit* Listener = Registry[O].Get();
		const AEIUnitAI* AI = Listener ? Cast<AEIUnitAI>(Listener->GetController()) : nullptr;
		return AI && AI->IsHostile(Registry[Src].Get());
	});
}

void UEIHostilitySubsystem::CorpseScan()
{
	// AUD-ebfbfc0: the living non-player units with an AI, once a scan in registry order (the same discovery order),
	// instead of the whole registry again for every body: a cleared battlefield keeps its bodies until they are
	// collected. A scan kills nobody, so the list holds for the whole scan.
	TArray<TPair<AEIUnit*, AEIUnitAI*>, TInlineAllocator<64>> Watchers;
	for (const TWeakObjectPtr<AEIUnit>& Row : Registry)
	{
		AEIUnit* U = Row.Get();
		if (AEIUnitAI* AI = U && U->IsAlive() && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
		{
			Watchers.Add({U, AI});
		}
	}
	if (Watchers.IsEmpty()) return;
	for (int32 D = 0; D < Registry.Num(); ++D)
	{
		AEIUnit* Corpse = Registry[D].Get();
		if (!AEIUnitAI::InvestigableCorpse(nullptr, Corpse))
		{
			continue;
		}
		for (const TPair<AEIUnit*, AEIUnitAI*>& Watcher : Watchers)
		{
			AEIUnit* U = Watcher.Key;
			AEIUnitAI* AI = Watcher.Value;
			++CorpsePairChecks;
			if (!AI->WatchesCorpses() || U->RelationToSide(Corpse->Side) != 0 || AI->SeenCorpses.Contains(Corpse)
				|| FVector::Dist(EILogicAt(U), EILogicAt(Corpse)) > AI->SightRadius())
			{
				continue;
			}
			if (AI->Sees(Corpse))
			{
				AI->SeenCorpses.Add(Corpse);
				++AI->CorpsesSeen;
				AI->QueueCorpse(Corpse);
			}
		}
	}
}

void UEIHostilitySubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	SimTickHandle = FWorldDelegates::OnWorldTickStart.AddUObject(this, &UEIHostilitySubsystem::SimTickStart);
}

void UEIHostilitySubsystem::Deinitialize()
{
	FWorldDelegates::OnWorldTickStart.Remove(SimTickHandle);
	Super::Deinitialize();
}

// game.exe changes the period (55/27 ms) without changing the elapsed milliseconds.
// Feed the correction through the whole world: AI, scripts and units keep their own accumulators.
void UEIHostilitySubsystem::SetFieldSpeed(const UObject* Context, int32 Speed)
{
	const float Old = UGameplayStatics::GetGlobalTimeDilation(Context);
	float Multiplier = Speed == 1 ? 55.0f / 27.0f : 1.0f;
	if (EIMods::HasFormula("game_speed_multiplier")
		&& !EIMods::Formula(Context, "game_speed_multiplier", Multiplier, {{"speed_mode", double(Speed)}})) return;
	UGameplayStatics::SetGlobalTimeDilation(Context, Multiplier);
	const float Rate = UGameplayStatics::GetGlobalTimeDilation(Context);
	if (Old > 0.f && Rate > 0.f && Old != Rate)
	{
		if (auto* Clock = Get(Context))
			Clock->FieldCarry = (Clock->SimAccum + Clock->FieldCarry) * Rate / Old - Clock->SimAccum;
	}
}

float UEIHostilitySubsystem::FieldFrameSeconds(float Seconds, float Rate)
{
	if (FieldCarry == 0.0) return Seconds;
	// Slowing down can put the old partial tick ahead by more than this frame.
	// Wait out that credit across short frames, without ever ticking backwards.
	const double WorldSeconds = Seconds * double(Rate) + FieldCarry;
	FieldCarry = FMath::Min(WorldSeconds, 0.0);
	if (WorldSeconds <= 0.0) return 0.f;
	// Switching exactly on a tick boundary must survive float conversion and the split.
	const double Phase = SimAccum + WorldSeconds;
	const double Boundary = FMath::RoundToDouble(Phase / ei::play::LogicTick) * ei::play::LogicTick;
	return float((WorldSeconds + (Boundary > 0.0 && FMath::Abs(Phase - Boundary) < 1.e-7 ? 1.e-7 : 0.0)) / Rate);
}

// world.gd _tick_body: time += dt before anything of the tick runs.
void UEIHostilitySubsystem::SimTickStart(UWorld* InWorld, ELevelTick TickType, float DeltaSeconds)
{
	if (InWorld != GetWorld() || TickType == LEVELTICK_TimeOnly || TickType == LEVELTICK_PauseTick || InWorld->IsPaused())
	{
		return;
	}
	// CL-601: the world's seconds. UWorld::Tick broadcasts the tick start before it applies the time dilation, so the
	// clock ran at real time at 2x (and in an Autochess fast-forward) while the world ran faster.
	const AWorldSettings* Settings = InWorld->GetWorldSettings();
	const float Dilation = Settings ? Settings->GetEffectiveTimeDilation() : 1.0f;
	for (SimAccum += DeltaSeconds * Dilation; SimAccum >= ei::play::LogicTick; SimAccum -= ei::play::LogicTick)
	{
		SimClock += 0.055;
	}
}

void UEIHostilitySubsystem::TickAuthority(float DeltaTime)
{
	if (EIArenaHooks::IsArena(this)) return;
	Clock += DeltaTime;
	if (Clock < ei::play::LogicTick || Registry.IsEmpty())
	{
		Clock = FMath::Min(Clock, ei::play::LogicTick);
		return;
	}
	Refresh();
	const TArray<TArray<int32>> Before = Masks();
	// A long frame runs several logic ticks (at most CatchUpTicks, as after a hitch).
	for (int32 Steps = 0; Clock >= ei::play::LogicTick && Steps < ei::play::CatchUpTicks; ++Steps)
	{
		Clock -= ei::play::LogicTick;
		++LogicTicks;
		AlarmChecks();
		// ACC-2457ef6: every awake unit refreshes its nearby list each 8-11 ticks, which marks it for the claim trade
		// whether or not a relation changed (rebuild ai/unit_ai_senses.cpp:59-66, combat_actions.cpp:218-243).
		const UEIObjectActivity* Activity = UEIObjectActivity::Get(this);
		if (NearbyCountdown.Num() < int32(Units.size())) NearbyCountdown.SetNumZeroed(int32(Units.size()));
		for (int32 I = 0; I < Registry.Num(); ++I)
		{
			AEIUnit* U = Registry[I].Get();
			if (!U || !U->IsAlive() || U->bAbsent || U->HostilityId < 0 || U->HostilityId >= NearbyCountdown.Num()
				|| (Activity && Activity->IsFrozen(U)) || --NearbyCountdown[U->HostilityId] > 0)
			{
				continue;
			}
			NearbyCountdown[U->HostilityId] = 8 + (EIArenaHooks::RandomRange(U, 0, 3));
			if (std::find(Net.marked.begin(), Net.marked.end(), U->HostilityId) == Net.marked.end())
			{
				Net.marked.push_back(U->HostilityId);
				++Reshares;
			}
		}
		const size_t Was = Net.pending.size();
		Net.tick(Units, WorldRelations(this));
		ClaimsMade += int32(Net.pending.size() > Was ? Net.pending.size() - Was : 0);
		// The step noise: the movement noise x the hearing detectability, each unit at its own speed class's
		// interval (ei::play::stepNoiseMask; ACC-2457ef6).
		// Every emitter queues against the same listeners. Suspicion updates when sounds are delivered below.
		TOptional<std::vector<ei::play::Listener>> StepListeners;
		for (int32 I = 0; I < Registry.Num(); ++I)
		{
			if (AEIUnit* U = Registry[I].Get(); U && U->IsAlive() && !U->bAbsent
				&& (LogicTicks & ei::play::stepNoiseMask(U->InAction(), float(U->GridMoveBase(false)))) == 0)
			{
				QueueNoise(U, U->Noise() * U->HearingDetect(), StepListeners);
				++StepNoises;
			}
		}
		if (LogicTicks % ei::play::StepNoiseTicks == 0)
		{
			CorpseScan();
		}
		for (const ei::play::DelayedSound& E : ei::play::soundTick(Sounds))
		{
			AEIUnit* U = Registry.IsValidIndex(E.unit) ? Registry[E.unit].Get() : nullptr;
			AEIUnitAI* AI = U && U->IsAlive() ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (!AI)
			{
				continue;
			}
			++SoundsDue;
			AI->Suspect(FVector(E.at.x * 100.0, -E.at.y * 100.0, EILogicAt(U).Z), ei::play::HelpSuspicion, -3.0f);
			if (AEIUnit* Threat = Registry.IsValidIndex(E.threat) ? Registry[E.threat].Get() : nullptr)
			{
				AI->NoticeThreat(Threat);
			}
		}
	}
	Clock = FMath::Min(Clock, ei::play::LogicTick);
	for (int32 I = 0; I < Registry.Num(); ++I)
	{
		Spread += FMath::Max(0, int32(Units[size_t(I)].mask.size()) - Before[I].Num());
	}
	Changed(Before);
}
