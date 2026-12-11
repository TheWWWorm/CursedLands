// Session._simulate_absence: a revisited zone catches up on the party's absence
// before the party is placed. World.simulate_absence runs whole world ticks in a
// loop on the load; here the same work is UWorld::Tick at the fixed 55 ms, outside
// the engine's frame, so units, AI, grid movement, spells, traps and levers run as
// they do in play. The party is not there and the clock stands still. The zone's
// restored scripts run a step a tick, as game.exe's catch-up runs them (0x57a060 ->
// 0x58dcd0(1)), seeing no player (UEIScriptSubsystem::TickAuthority; ACC-53f4846).
#include "EIPlayGameMode.h"

#include "EIAmbientLife.h"
#include "EIAudioSubsystem.h"
#include "EIBenchmark.h"
#include "EICameraPawn.h"
#include "EIFigureComponent.h"
#include "EIFormats.h"
#include "EIGrass.h"
#include "EIGridNav.h"
#include "EIHUD.h"
#include "EIHostilitySubsystem.h"
#include "EIHeroLights.h"
#include "EILoadingScreen.h"
#include "EIMapActor.h"
#include "EIObjectActivity.h"
#include "EIOrderMarks.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EIQuestBird.h"
#include "EIQuestLights.h"
#include "EIRainSnow.h"
#include "EIRayShadows.h"
#include "EIScript.h"
#include "EIScriptSubsystem.h"
#include "EISkyDome.h"
#include "EITraps.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIWaterMist.h"
#include "EIWaterfalls.h"
#include "EngineUtils.h"
#include "Engine/World.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/Controller.h"
#include "GameFramework/HUD.h"
#include "GameFramework/WorldSettings.h"
#include "HAL/PlatformTime.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Parse.h"
#include "Navigation/PathFollowingComponent.h"
#include "RenderingThread.h"

namespace
{
// What draws or listens for the player only; everything else keeps its tick (a
// lightning bolt from a fight must still end, and so must a missile's flight).
bool PresentationOnly(const AActor* A)
{
	return A->IsA<AController>() ? !A->IsA<AEIUnitAI>()
		: A->IsA<AEIPlayGameMode>() || A->IsA<AEIPlayGameState>() || A->IsA<AEICameraPawn>() || A->IsA<AHUD>()
		|| A->IsA<AEIMapActor>() || A->IsA<AEIGrass>() || A->IsA<AEIAmbientLife>() || A->IsA<AEIRainSnow>()
		|| A->IsA<AEIWaterMist>() || A->IsA<AEIWaterfalls>() || A->IsA<AEIQuestLights>() || A->IsA<AEIQuestBird>()
		|| A->IsA<AEIHeroLights>() || A->IsA<AEIOrderMarks>() || A->IsA<AEIRayShadows>() || A->IsA<AEISkyDome>()
		|| A->IsA<AEIBenchmark>();
}

struct FUnitBefore
{
	FVector Location = FVector::ZeroVector;
	float HP = 0.0f;
	bool bNear = false;
};

// One row of -EIAbsenceProbe, as unreal/godot/absence_check.gd writes it.
FString ProbeRow(const AEIUnit& U, const FVector& Before, float HpBefore, int64 Nid)
{
	const FVector L = U.GetActorLocation();
	int32 Buffs = 0, BuffTicks = 0;
	for (const auto& B : U.Buffs)
	{
		++Buffs;
		BuffTicks = FMath::Max(BuffTicks, B.second.ticks);
	}
	const AEIUnitAI* AI = Cast<AEIUnitAI>(U.GetController());
	return FString::Printf(TEXT("{\"nid\":%lld,\"casts\":\"%s\",\"proto\":\"%s\",\"x0\":%.3f,\"y0\":%.3f,\"x\":%.3f,\"y\":%.3f,\"hp0\":%.3f,\"hp\":%.3f,\"max\":%.3f,\"dead\":%d,\"frozen\":%d,\"buffs\":%d,\"buff_ticks\":%d}"),
		Nid, AI ? *AI->AiCastLog.ReplaceCharWithEscapedChar() : TEXT(""), *U.Prototype.ReplaceCharWithEscapedChar(), Before.X / 100.0, -Before.Y / 100.0, L.X / 100.0, -L.Y / 100.0, HpBefore, U.HP, U.Stats.MaxHP,
		U.IsAlive() ? 0 : 1, U.bActivityFrozen ? 1 : 0, Buffs, BuffTicks);
}
}

void AEIPlayGameMode::AbsenceProbeBeforeLeaving()
{
	float Hurt = -1.0f;
	int32 BuffTicks = 0;
	FParse::Value(FCommandLine::Get(), TEXT("EIAbsenceHurt="), Hurt);
	FParse::Value(FCommandLine::Get(), TEXT("EIAbsenceBuff="), BuffTicks);
	float War = 0.0f;
	FParse::Value(FCommandLine::Get(), TEXT("EIAbsenceWar="), War);
	if (War > 0.0f)
	{
		// The units that near the entrance hate each other's sides, so they fight.
		TArray<AEIUnit*> Fighters;
		TSet<int32> Sides;
		const FVector Entrance(DeployStart.X * 100.0, -DeployStart.Y * 100.0, 0.0);
		for (AEIUnit* U : Units)
		{
			if (U && !U->bPlayerUnit && U->IsAlive() && FVector::Dist2D(U->GetActorLocation(), Entrance) < War * 100.0f)
			{
				Fighters.Add(U);
				Sides.Add(U->Side);
			}
		}
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			for (AEIUnit* U : Fighters)
			{
				for (const int32 Side : Sides)
				{
					if (Side != U->Side)
					{
						Net->Hate(U, Side, false);
					}
				}
			}
		}
	}
	if (Hurt < 0.0f && BuffTicks <= 0)
	{
		return;
	}
	for (AEIUnit* U : Units)
	{
		if (!U || U->bPlayerUnit || !U->IsAlive())
		{
			continue;
		}
		if (Hurt >= 0.0f && !U->Body.empty)
		{
			for (ei::play::BodyPart& P : U->Body.parts)
			{
				P.cur *= Hurt;
			}
			U->HP = ei::play::bodyHp(U->Body);
		}
		if (BuffTicks > 0)
		{
			ei::spells::Buff B;
			B.ticks = BuffTicks;
			U->Buffs["absence_probe"] = B;
			U->RefreshBuffs();
		}
	}
}

bool AEIPlayGameMode::AbsenceRunning(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const AEIPlayGameMode* Mode = World ? Cast<AEIPlayGameMode>(World->GetAuthGameMode()) : nullptr;
	return Mode && Mode->bAbsenceRunning;
}

bool AEIPlayGameMode::AwayDuringAbsence(const AEIUnit& U)
{
	return U.bPlayerUnit && !U.bScriptControlled;
}

void AEIPlayGameMode::RunAbsence()
{
	UWorld* World = GetWorld();
	UEIObjectActivity* Activity = UEIObjectActivity::Get(this);
	if (AbsenceSteps <= 0 || !World || !Activity)
	{
		return;
	}
	// A game zone arms its active set first; the loop's wakes keep the units round the entrance awake. A village keeps
	// none (Arm: game zones only), so every unit takes the catch-up's ticks. game.exe's EnterZone (0x57a060) runs the
	// catch-up for every revisited zone (PAR-d33e0f5); Godot's _simulate_absence stopped where the active set did not
	// apply.
	Activity->ArmForAbsence();
	const double Started = FPlatformTime::Seconds();
	const FVector Entrance(DeployStart.X * 100.0, -DeployStart.Y * 100.0, 0.0);
	UEIGridNav* GridNav = UEIGridNav::Get(this);
	UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this);
	UEILoadingScreen* Loading = UEILoadingScreen::Get(this);

	TMap<TWeakObjectPtr<AEIUnit>, FUnitBefore> Before;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		if (!It->bPlayerUnit)
		{
			const FVector L = It->GetActorLocation();
			Before.Add(*It, {L, It->HP, ei::script::absenceReaches(float(L.X / 100.0), float(-L.Y / 100.0), float(DeployStart.X), float(DeployStart.Y))});
		}
	}

	// The party is placed after the catch-up (_deploy_parties): nobody sees it, walks
	// round it or wakes anything around it.
	struct FPartyTicks
	{
		TWeakObjectPtr<AEIUnit> Unit;
		bool bHidden = false, bUnit = false, bFigure = false, bMove = false, bAI = false, bPath = false;
	};
	TArray<FPartyTicks> Away;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		if (!AwayDuringAbsence(**It))
		{
			continue;
		}
		AEIUnit* U = *It;
		FPartyTicks& P = Away.Emplace_GetRef();
		P.Unit = U;
		P.bHidden = U->bScriptHidden;
		P.bUnit = U->IsActorTickEnabled();
		U->SetActorTickEnabled(false);
		U->SetScriptHidden(true);
		U->bAbsent = true;
		if (U->Figure)
		{
			P.bFigure = U->Figure->IsComponentTickEnabled();
			U->Figure->SetComponentTickEnabled(false);
		}
		if (UCharacterMovementComponent* Move = U->GetCharacterMovement())
		{
			P.bMove = Move->IsComponentTickEnabled();
			Move->SetComponentTickEnabled(false);
		}
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			P.bAI = AI->IsActorTickEnabled();
			AI->SetActorTickEnabled(false);
			if (UPathFollowingComponent* Path = AI->GetPathFollowingComponent())
			{
				P.bPath = Path->IsComponentTickEnabled();
				Path->SetComponentTickEnabled(false);
			}
		}
		if (GridNav)
		{
			GridNav->SetAbsent(U, true);
		}
	}
	TArray<TWeakObjectPtr<AActor>> Quiet;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		if (It->IsActorTickEnabled() && PresentationOnly(*It))
		{
			It->SetActorTickEnabled(false);
			Quiet.Add(*It);
		}
	}
	AWorldSettings* Settings = World->GetWorldSettings();
	const float Dilation = Settings ? Settings->TimeDilation : 1.0f;
	if (Settings)
	{
		Settings->TimeDilation = 1.0f;  // the speed the player chose runs no extra steps
	}
	const bool bAudio = World->bAllowAudioPlayback;
	World->bAllowAudioPlayback = false;
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	const int32 PassesBefore = Script ? Script->PassesRun() : 0;
	// -EIAbsenceProbe: what the scripts see of the party, during the catch-up and once it is back.
	FString Probe;
	const bool bProbe = FParse::Value(FCommandLine::Get(), TEXT("EIAbsenceProbe="), Probe);
	const auto Ask = [Script](const TCHAR* Expression)
	{
		FString Text;
		int32 Kind = 0;
		if (!Script || !Script->ConsoleEval(Expression, true, Text, Kind)) return FString(TEXT("-"));
		return Text;
	};
	FString AwayMercs, AwayClock, AwayGuestClock;
	bAbsenceRunning = true;
	UEIFigureComponent::bPosesDeferred = true;
	double FlushSeconds = 0.0;

	for (int32 Step = 0; Step < AbsenceSteps; ++Step)
	{
		Activity->WakeAt(Entrance, ei::script::AbsenceWakeMetres);
		if (Traps)
		{
			Traps->WakeAt(Entrance, ei::script::AbsenceWakeMetres);
		}
		// Each tick function runs once per frame counter (FTickFunction::QueueTickFunction).
		++GFrameCounter;
		World->Tick(LEVELTICK_All, ei::play::LogicTick);
		++AbsenceTicksRun;
		if (bProbe && Step == 0)
		{
			AwayMercs = Ask(TEXT("GetMercsNumber(0)"));
			AwayClock = Ask(TEXT("GSGetVar(0, \"gtime\")"));
			AwayGuestClock = Ask(TEXT("GSGetVar(1, \"gtime\")"));  // a co-op guest's seat
		}
		if ((Step & 31) == 31)
		{
			const double FlushAt = FPlatformTime::Seconds();
			FlushRenderingCommands();  // no frame between steps drains the scene updates
			FlushSeconds += FPlatformTime::Seconds() - FlushAt;
		}
		if (Loading && (Step & 127) == 127)
		{
			Loading->Step(9);  // the retained picture: the window stays alive on a long catch-up
		}
	}

	bAbsenceRunning = false;
	UEIFigureComponent::bPosesDeferred = false;
	World->bAllowAudioPlayback = bAudio;
	if (Settings)
	{
		Settings->TimeDilation = Dilation;
	}
	for (const TWeakObjectPtr<AActor>& A : Quiet)
	{
		if (AActor* Actor = A.Get())
		{
			Actor->SetActorTickEnabled(true);
		}
	}
	for (const FPartyTicks& P : Away)
	{
		AEIUnit* U = P.Unit.Get();
		if (!U)
		{
			continue;
		}
		U->bAbsent = false;
		U->SetScriptHidden(P.bHidden);
		U->SetActorTickEnabled(P.bUnit);
		if (U->Figure)
		{
			U->Figure->SetComponentTickEnabled(P.bFigure);
		}
		if (UCharacterMovementComponent* Move = U->GetCharacterMovement())
		{
			Move->SetComponentTickEnabled(P.bMove);
		}
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			AI->SetActorTickEnabled(P.bAI);
			if (UPathFollowingComponent* Path = AI->GetPathFollowingComponent())
			{
				Path->SetComponentTickEnabled(P.bPath);
			}
		}
		if (GridNav)
		{
			GridNav->SetAbsent(U, false);
		}
	}
	AbsenceMs = (FPlatformTime::Seconds() - Started) * 1000.0;
	const int32 AbsenceScriptPasses = Script ? Script->PassesRun() - PassesBefore : 0;

	// What it did, for the smoke's fields and the comparison with the remake.
	TArray<FString> Rows;
	for (TActorIterator<AEIUnit> It(World); It; ++It)
	{
		const FUnitBefore* B = Before.Find(*It);
		if (!B)
		{
			continue;
		}
		const AEIUnit& U = **It;
		const bool bMoved = FVector::Dist2D(U.GetActorLocation(), B->Location) > 1.0;
		AbsenceUnits += !U.bActivityFrozen ? 1 : 0;
		AbsenceMoved += bMoved ? 1 : 0;
		AbsenceFarMoved += bMoved && !B->bNear && U.bActivityFrozen ? 1 : 0;
		AbsenceHpGained += FMath::Max(U.HP - B->HP, 0.0f);
		AbsenceHpLost += FMath::Max(B->HP - U.HP, 0.0f);
		AbsenceDied += U.IsAlive() || B->HP <= 0.0f ? 0 : 1;
		const FEIUnitSpawn* Spawn = Map && Map->UnitSpawns.IsValidIndex(U.SpawnIndex) ? &Map->UnitSpawns[U.SpawnIndex] : nullptr;
		Rows.Add(ProbeRow(U, B->Location, B->HP, Spawn ? Spawn->Nid : -1));
	}
	UE_LOG(LogTemp, Display, TEXT("EI absence: %d steps in %.0f ms (%.0f ms draining the render thread), %d awake, %d moved, %d far moved, %d died, %.1f HP gained, %.1f lost, %d script passes"),
		AbsenceTicksRun, AbsenceMs, FlushSeconds * 1000.0, AbsenceUnits, AbsenceMoved, AbsenceFarMoved, AbsenceDied, AbsenceHpGained, AbsenceHpLost, AbsenceScriptPasses);
	if (bProbe)
	{
		const FString Scripts = FString::Printf(TEXT("\"script_passes\":%d,\"away_mercs\":\"%s\",\"away_gtime\":\"%s\",\"back_mercs\":\"%s\",\"back_gtime\":\"%s\",\"away_guest_gtime\":\"%s\",\"back_guest_gtime\":\"%s\""),
			AbsenceScriptPasses, *AwayMercs.ReplaceCharWithEscapedChar(), *AwayClock.ReplaceCharWithEscapedChar(),
			*Ask(TEXT("GetMercsNumber(0)")).ReplaceCharWithEscapedChar(), *Ask(TEXT("GSGetVar(0, \"gtime\")")).ReplaceCharWithEscapedChar(),
			*AwayGuestClock.ReplaceCharWithEscapedChar(), *Ask(TEXT("GSGetVar(1, \"gtime\")")).ReplaceCharWithEscapedChar());
		FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"engine\":\"ue\",\"zone\":\"%s\",\"steps\":%d,\"ms\":%.1f,\"at\":[%.3f,%.3f],%s,\"units\":[\n%s\n]}\n"),
			*CurrentZone, AbsenceTicksRun, AbsenceMs, DeployStart.X, DeployStart.Y, *Scripts, *FString::Join(Rows, TEXT(",\n"))), *Probe);
	}
}
