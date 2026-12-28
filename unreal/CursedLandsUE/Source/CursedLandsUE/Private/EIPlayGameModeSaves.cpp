// AEIPlayGameMode: saves, snapshots, party records, travel and restoring a save.
#include "EIPlayGameMode.h"
#include "EIUnitView.h"
#include "EIServer.h"
#include "EIFormats_training.h"
#include "EITextKeyed.h"
#include "EISavedSpawnIndex.h"
#include "EIPlayerController.h"
#include "EIPlayGameModeInternal.h"
#include "EICoopSessionPlayGameMode.h"
#include "EISavedEffects.h"
#include "EILmp.h"
#include "EICoopSessionSubsystem.h"
#include "EIMods.h"

void AEIPlayGameMode::SaveWarning(const FString& Line, FEISaveReply* Reply)
{
	if (Reply) Reply->Line = Line;
	else if (auto* GS = GetWorld()->GetGameState<AEIPlayGameState>()) GS->AddMessage(Line);
}

bool AEIPlayGameMode::QuickSave(FEISaveReply* Reply)
{
	// GitHub #314 stage 2 (owner, Q-86): no save while a guest is away at the base on its own; every seat is told.
	const FEIQuickFacts Facts = UEICoopSessionSubsystem::QuickFacts(this, 0);
	if (const TCHAR* Refusal = AEICampaignViewController::FieldQuickRefusal(true, Facts))
	{
		if (Facts.bSplit) UEICoopSessionSubsystem::Get(this)->NoticeAll(EIText::Keyed(Refusal));
		return false;
	}
	return SaveToSlot(UEISaveGame::QuickSlot, FString(), nullptr, Reply);
}

bool AEIPlayGameMode::SaveToSlot(const TCHAR* Slot, const FString& Name, const FEIFrozenFrame* Frame, FEISaveReply* Reply)
{
	// CampaignState.save: ERR_UNAVAILABLE once a formula mod failed.
	if (EIMods::FormulaStopped())
	{
		++SaveFailures;
		return false;
	}
	if (!AllowsCampaignPersistence() || (EIServer::Requested() && bEnding)) return false;
	const bool bAuto = FCString::Strcmp(Slot, UEISaveGame::AutoSlot) == 0;
	// Server saves share one atomic checkpoint within this profile and port.
	// Never write the operator's starting save or personal quick/auto slots.
	const FString Checkpoint = EIServer::Requested() ? EIServer::CheckpointSlot() : FString();
	if (!Checkpoint.IsEmpty()) Slot = *Checkpoint;
 if(GetWorld()->GetNetMode()==NM_Standalone && !EIRulesProfiles::Ready())return false;
	// AUD-40a5599: the host's guests still watch a film; the save is written after its release.
	if (UEIMovieSubsystem* Movies = UEIMovieSubsystem::Get(this); Movies && Movies->DefersSave(Slot, Name))
	{
		if (Reply) Reply->bDeferred = true;
		return false;
	}
	UEISaveGame* Save = MakeSaveGame(true);
	if (!Save)
	{
		return false;
	}
	IFileManager::Get().MakeDirectory(*EISaves::Directory(), true);
	const bool bOk = EISaves::WriteSave(Slot, Save);
	bOk ? ++Saves : ++SaveFailures;
	bool bInfoMissing = false;
	if (bOk)
	{
		// The Load screen's entry (the original's info.sav and shot.sav). Audit 2026-11-10 P2: a sidecar
		// that cannot be written is removed, never left from the slot's previous save.
		const UEIScriptSubsystem* Clock = UEIScriptSubsystem::Get(this);
		if (!EISaves::WriteInfo(Slot, Clock ? float(Clock->GameHours) : 0.0f, CurrentAllod(), CurrentZone, Name))
		{
			++SidecarFailures;
			bInfoMissing = true;
			EISaves::DropSidecar(Slot, TEXT("info.sav"));
		}
		// The old picture goes first: a capture that fails or comes late leaves no picture of another save.
		if (!EISaves::DropSidecar(Slot, TEXT("shot.png"))) ++SidecarFailures;  // kept, marked stale
		if (Frame && Frame->IsValid())
		{
			if (!EISaves::WriteShot(Slot, *Frame)) ++SidecarFailures;
		}
		else if (!EIServer::Requested())
		{
			EISaves::WriteShotLater(Slot, GetWorld());  // the view's next frame
		}
	}
	Autosaves += bOk && bAuto ? 1 : 0;
	if (bOk)
	{
		// The original's notify line "string notify_saving", in the middle of the screen (NotifyLine), not the
		// message log (GitHub #168). PAR-b4a66b2: the zone autosave too, which goes through the same QuickSave
		// (ei-rebuild ui_battle.cpp:400-405, ui_saveload.cpp:334-346); before, it was silent.
		// session.gd save() "saved": every peer shows it (ONE-notify).
		AEIHUD::NotifyLine(GetWorld()->GetFirstPlayerController(), TEXT("string notify_saving"), TEXT("Game saved."));
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this); Session && EICoopSessionIdentity::MenuSession())
		{
			if (!Checkpoint.IsEmpty()) Session->SetMenuStart(Checkpoint);
			FEICoopGuestEvent Saved;
			Saved.Kind = EEICoopGuestEvent::Saved;
			Session->BroadcastGuests(Saved);
		}
	}
	if (!bOk || (bInfoMissing && !bAuto))
	{
		// Faults stay in the log, where they can be read again.
		++SaveLogLines;
		SaveWarning(EIText::Keyed(!bOk ? TEXT("Could not save the game.")
			: TEXT("The game was saved, but its name and time could not be stored.")), Reply);
	}
	return bOk;
}

bool AEIPlayGameMode::ClockPausedForSave() const
{
	// Paused, unless a screen's own pause is what holds the clock.
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	for (const FEIPauseClaim* Screen : {&TravelMapPause, &ObjectivesPause, &EndOfGamePause, &EscPause})
		if (Screen->bClaimed) return false;
	const auto* Host = Cast<AEIPlayerController>(PC);
	return PC && PC->IsPaused() && !(Host && Host->ScreenHoldsPause());
}

void AEIPlayGameMode::ClockTakesPause()
{
	for (FEIPauseClaim* Screen : {&TravelMapPause, &ObjectivesPause, &EndOfGamePause, &EscPause}) Screen->Yield();
}

void AEIPlayGameMode::RestorePausedClock()
{
	if (bRestorePausedClock)
	{
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			bRestorePausedClock = false;
			// The clock dial's pause: a co-op session admits only that one (AEICoopSessionPlayGameMode::SetPause).
			TGuardValue<bool> ClockKey(bClockKey, true);
			PC->SetPause(true);
		}
	}
}

void EIWriteSavedClock(const AEIPlayGameMode& Mode, const UEICampaignSubsystem& Campaign, UEISaveGame& Save)
{
	const bool bPlayers = AEICoopSessionPlayGameMode::ClockOn(&Mode);
	Save.FieldSpeed = bPlayers ? Campaign.FieldSpeed : 0;
	Save.bClockPaused = bPlayers && Mode.ClockPausedForSave();
}

void EIRestoreSavedClock(AEIPlayGameMode& Mode, UEICampaignSubsystem& Campaign, const UEISaveGame& Save)
{
	const bool bPlayers = AEICoopSessionPlayGameMode::ClockOn(&Mode);
	Campaign.FieldSpeed = bPlayers ? ei::controls::savedFieldSpeed(Save.FieldSpeed) : 0;
	Mode.bRestorePausedClock = bPlayers && Save.bClockPaused;
}

void EIWriteSavedExit(const AEIPlayGameMode& Mode, UEISaveGame& Save)
{
	const auto* PC = Cast<AEIPlayerController>(Mode.GetWorld() ? Mode.GetWorld()->GetFirstPlayerController() : nullptr);
	Save.ExitArmed = PC ? PC->ArmedExit() : -1;
}

void EIRestoreSavedExit(AEIPlayGameMode& Mode, const UEISaveGame& Save)
{
	Mode.RestoreExitArmed = Save.ExitArmed;
}

void EIApplySavedExit(AEIPlayGameMode& Mode)
{
	if (Mode.RestoreExitArmed < 0) return;
	if (auto* PC = Cast<AEIPlayerController>(Mode.GetWorld() ? Mode.GetWorld()->GetFirstPlayerController() : nullptr))
	{
		PC->RestoreArmedExit(Mode.RestoreExitArmed);
		Mode.RestoreExitArmed = -1;
	}
}

UEISaveGame* AEIPlayGameMode::MakeSaveGame(bool bCancelSwaps, bool bFlushGuests)
{
	UEISaveGame* Save = MakeSnapshot(bCancelSwaps, true);
	if (!Save) return nullptr;
	// The other zones as they were left.
	if (const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this))
	{
		Campaign->SaveZones(Save->Zones, CurrentZone);
		Campaign->SaveIslands(Save->IslandReturns);
		Save->SideQuests = Campaign->SideQuests;
		// CoopProgress.before_save: a co-op host's guests go into its save.
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
		{
			if (bFlushGuests) Session->FlushGuestProgress(false);  // CoopProgress.before_save: _settle(); send_all()
			Session->SaveGuestCheckpoints(*Save);
		}
		EIWriteSavedClock(*this, *Campaign, *Save);
		EIWriteSavedExit(*this, *Save);
	}
	return Save;
}
UEISaveGame* AEIPlayGameMode::MakeSnapshot(bool bCancelSwaps, bool bSaveShots, TMap<const AEIUnit*, int32>* OutPartyRows)
{
	UEISaveGame* Save = Cast<UEISaveGame>(UGameplayStatics::CreateSaveGameObject(UEISaveGame::StaticClass()));
	AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
	if (!Save || !Map)
	{
		return nullptr;
	}
	// PlayerSwap.cancel_all: open offers go back to their bags before any purse is captured.
	if (bCancelSwaps)
		if (UEICoopSessionSubsystem* Swaps = UEICoopSessionSubsystem::Get(this)) Swaps->CancelSwaps();
	Save->Map = CurrentMap;
	if (const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
	{
		Save->CampaignId = Data->CampaignId();
		Save->CampaignRoot = Data->CampaignRoot();
	}
	Save->RulesSnapshot=EIRulesProfiles::Capture();
	Save->ModConfig=EIMods::CaptureConfig();
	Save->Mob = CurrentMob;
	Save->Zone = CurrentZone;
	Save->AddedMobs = Map->AddedMobs;
	Save->AddedMobModes = Map->AddedMobModes;
	Save->QuestUnitsAfterMobs = Map->SideQuest().IsEmpty() ? 0 : Map->QuestUnitsAfterMobs;  // CL-324
	Save->QuestOverlays = Map->QuestOverlays;  // CL-730
	Save->Diplomacy.Reserve(1024);
	for (int32 A = 0; A < 32; ++A)
	{
		for (int32 B = 0; B < 32; ++B)
		{
			Save->Diplomacy.Add(Map->Relation(A, B));
		}
	}
	Save->GameSeconds = GetWorld()->GetTimeSeconds();
	// Session._capture_save_state: the camera record and the minimap's zoom.
	if (const APlayerController* CamPC = GetWorld()->GetFirstPlayerController())
	{
		if (const AEICameraPawn* Cam = Cast<AEICameraPawn>(CamPC->GetPawn()))
		{
			Save->bCamera = true;
			Cam->GetPose(Save->CameraAt, Save->CameraYaw, Save->CameraDistance, Save->CameraTilt);
			Save->bCameraFree = !Cam->IsFollowing();
			const AEIUnit* Tracked = Cast<AEIUnit>(Cam->FollowedActor());
			Save->CameraFollowId = Tracked ? Tracked->ScriptId : 0;
		}
		if (const AEIHUD* Hud = Cast<AEIHUD>(CamPC->GetHUD()))
		{
			Save->MinimapZoom = Hud->MinimapState().zoom;
		}
	}
	if (GS)
	{
		Save->Money = GS->Money;
		Save->Bag = GS->Bag;
		Save->Shops = GS->Shops;
		for (const FEIMessage& M : GS->Messages)
		{
			Save->LogLines.Add(M.Text);
			Save->LogColors.Add(M.Color);
			Save->LogSources.Add(M.Source);
		}
		Save->TrophyIds = GS->TrophyIds;
		Save->TrophyCounts = GS->TrophyCounts;
	}
	// Every .mob record: absent unless its unit is still in the world.
	if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->SaveAlarms(Save->AlarmOn, Save->AlarmTime, Save->AlarmPos);
	}
	for (const TPair<int64, TObjectPtr<AEILever>>& L : Map->AllLevers())
	{
		if (const AEILever* Lever = L.Value.Get())
		{
			FEISavedLever& S = Save->Levers.AddDefaulted_GetRef();
			Lever->Capture(S);
			S.Nid = L.Key;
		}
	}
	if (const UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
	{
		Traps->Save(Save->Traps);
	}
	if (const AEITornadoes* Tornadoes = AEITornadoes::Find(this))
	{
		Tornadoes->Save(Save->Tornadoes);
	}
	if (const AEIGroundMarks* Marks = AEIGroundMarks::Find(this))
	{
		Marks->SavePools(Save->Pools);
		SavedPools = Save->Pools.Num();
	}
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Save->ScriptVars = Script->Vars();
		Save->CompletedJournalQuests = Script->CompletedJournalQuests();
		Script->SaveThreads(*Save);
		Save->Quests = Script->Quests(Save->QuestRecording);
		Save->WorldHour = Script->WorldHour;
		Save->GameHours = Script->GameHours;
		Save->bTimeFixed = Script->bTimeFixed;
	}
	Save->Units.SetNum(Map->UnitSpawns.Num());
	// Only a full save resumes flights. Travel stores a zone with a replacement party.
	const bool bCaptureShots = bSaveShots && !bPartySwapped;
	TArray<const AEIUnit*> UnitShotRows;
	TMap<const AEIUnit*, int32> PartyShotRows, DetachedShotRows;
	if (bCaptureShots) UnitShotRows.SetNumZeroed(Save->Units.Num());
	// Absent from the world: a looted body keeps its tomb, a unit RemoveUnitFromServer took has
	// none and IsDead stays false after a load (Haburu's guide in gz13k failed q46bk here).
	const UEIScriptSubsystem* TombScript = UEIScriptSubsystem::Get(this);
	for (int32 I = 0; I < Save->Units.Num(); ++I)
	{
		Save->Units[I].bPresent = false;
		Save->Units[I].bLooted = TombScript && TombScript->HasTomb(Map->UnitSpawns[I].Nid);
		// An absent row's Location is the looted body's last place (scripts measure distances and areas from it,
		// AUD-faf0809); a present unit's SaveState below overwrites it with the actor's own.
		FVector2D Tomb;
		if (Save->Units[I].bLooted && TombScript->TombAt(Map->UnitSpawns[I].Nid, Tomb))
		{
			Save->Units[I].Location = FVector(Tomb.X * 100.0, -Tomb.Y * 100.0, 0.0);
		}
	}
	for (const AEIUnit* U : Units)
	{
		if (U && Save->Units.IsValidIndex(U->SpawnIndex))
		{
			U->SaveState(Save->Units[U->SpawnIndex]);
			if (bCaptureShots) UnitShotRows[U->SpawnIndex] = U;
		}
	}
	// Heroes, roster members, the waiting AddUnitToParty records, then the
	// mercenaries; a party made current and not deployed yet: its records.
	if (bPartySwapped)
	{
		Save->Party = SwappedRecords;
		Save->bRedeploy = true;
	}
	else
	{
		WritePartyRecords(Save->Party, bCaptureShots || OutPartyRows ? &PartyShotRows : nullptr);
		Save->bFieldFollowKept = bFieldFollowKept;
	}
	// merc_travel: the companions waiting for the next zone travel and save as records.
	Save->Party.Append(WaitingMercs);
	Save->Party.Append(DismissedMercs);
	AppendPetRecords(Save->Party, bCaptureShots ? &PartyShotRows : nullptr);
	if (OutPartyRows) *OutPartyRows = PartyShotRows;
	AppendDetached(Save->DetachedUnits, bCaptureShots ? &DetachedShotRows : nullptr);
	if (bCaptureShots)
	{
		AEIMissile::SaveRunning(GetWorld(), Save->PhysicalShots,
			[&](const AEIUnit* U) -> FEISavedMissileActorRef
			{
				if (const int32* I = DetachedShotRows.Find(U)) return {EISavedMissileActorKind::Detached, *I};
				// A map-origin pet is restored from Units. A travelling one is in Party.
				const int32 Spawn = U->SpawnIndex;
				if (UnitShotRows.IsValidIndex(Spawn) && UnitShotRows[Spawn] == U)
					return {EISavedMissileActorKind::Unit, Spawn};
				if (const int32* I = PartyShotRows.Find(U)) return {EISavedMissileActorKind::Party, *I};
				// CL-990: a menu session's guest hero has no row of these; its shots and those at it were not saved.
				const FString Key = GuestKeyOf(U);
				if (!Key.IsEmpty()) return {EISavedMissileActorKind::Guest, INDEX_NONE, Key};
				return {};
			});
	}
	// LMP: the bodies lying here, and what this departure leaves (CampaignState.store_zone "bodies").
	for (const AEIUnit* U : Units)
	{
		if (U && U->LmpBodyOwner >= 0 && !U->bLooted)
		{
			FEISavedUnit& Body = Save->LmpBodies.AddDefaulted_GetRef();
			EICoopSessionCharacter::Snapshot(*U, Body);
			Body.LmpBodyOwner = U->LmpBodyOwner;
		}
	}
	Save->LmpBodies.Append(LmpBodiesLeft);
	Save->CurrentParty = CurrentParty;
	Save->bQuestBags = true;
	Save->QuestParty = QuestParty;
	Save->PartyQuestItems = PartyQuestItems;
	// Saving a field does not collect it. The edge map and a pending
	// party handoff instead save the requested party (GameFlow::SaveGame).
	if (LuaPartyLoot.bValid && (bPartySwapped || QuestItemZoneHere().type == "edge"))
		CaptureLuaPartyLoot(Save->LuaPartyLoot);
	else
		Save->LuaPartyLoot = LuaPartyLoot;
	Save->bQuestStoreMoves = true;
	Save->bQuestHeld = true;
	Save->HeldQuestItems = HeldQuestItems;
	Save->GodMode = GodMode;
	Save->Difficulty = EICampaignDifficultyLevel();
	Save->Parties = StoredParties;
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Save->WaterLevels = Script->WaterLevels;
	}
	SaveSpells(Save);
	return Save;
}

void AEIPlayGameMode::SaveSpells(UEISaveGame* Save) const
{
	// Spells.save_lasting: the spells on their way or running.
	if (const UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this))
	{
		SpellSystem->SaveRunning(Save->RunningSpells, [this](const AEIUnit* U) { return SpellRef(U); });
		KeySpellParty(Save->RunningSpells);
		Save->RunningSpells.Append(WaitingSpells);  // a loaded spell whose guest is not back yet is still this save's
	}
}

void AEIPlayGameMode::WritePartyRecords(TArray<FEISavedUnit>& Out, TMap<const AEIUnit*, int32>* ShotRows) const
{
	// Heroes, roster members, the waiting AddUnitToParty records, then the mercenaries.
	const int32 Base = Out.Num();
	TMap<const AEIUnit*, int32> RowOf;
	bool bPendingWritten = false;
	auto WritePending = [&]()
	{
		if (!bPendingWritten)
		{
			Out.Append(PendingRecords);
			bPendingWritten = true;
		}
	};
	for (const AEIUnit* U : Party)
	{
		if (U && U->MercNumber >= 0)
		{
			WritePending();
		}
		FEISavedUnit& S = Out.AddDefaulted_GetRef();
		if (U)
		{
			if (ShotRows) ShotRows->Add(U, Out.Num() - 1);
			RowOf.Add(U, Out.Num() - 1 - Base);
			WritePartyRecord(U, S);
		}
		else
		{
			S.bPresent = false;
		}
	}
	// A party without mercenaries: the waiting records still go last.
	WritePending();
	// AUD-f22774c: a Follow names its leader by the leader's saved row, which the restore maps to the live unit.
	for (int32 Row = Base; Row < Out.Num(); ++Row)
	{
		FEISavedUnit& S = Out[Row];
		const AEIUnit* Leader = Party.IsValidIndex(S.FollowParty) ? Party[S.FollowParty].Get() : nullptr;
		const int32* LeaderRow = Leader ? RowOf.Find(Leader) : nullptr;
		if (S.bPresent && LeaderRow && !S.bPetRecord) S.FollowRow = *LeaderRow;
	}
	// AUD-bcd3e7f: in a village, the field Follow it was entered with, beside the live order.
	for (const TPair<const AEIUnit*, int32>& Row : RowOf)
	{
		const TWeakObjectPtr<AEIUnit>* Leader = bFieldFollowKept ? FieldFollow.Find(const_cast<AEIUnit*>(Row.Key)) : nullptr;
		const int32* LeaderRow = Leader && Leader->Get() ? RowOf.Find(Leader->Get()) : nullptr;
		Out[Base + Row.Value].FieldFollowRow = LeaderRow ? *LeaderRow : -1;
	}
}

void AEIPlayGameMode::WriteFieldFollow(UEISaveGame& Save, const TMap<const AEIUnit*, int32>& Rows) const
{
	for (const TPair<const AEIUnit*, int32>& Row : Rows)
	{
		if (!Save.Party.IsValidIndex(Row.Value) || Save.Party[Row.Value].bPetRecord) continue;
		FEISavedUnit& S = Save.Party[Row.Value];
		const TWeakObjectPtr<AEIUnit>* Leader = FieldFollow.Find(const_cast<AEIUnit*>(Row.Key));
		const int32* LeaderRow = Leader && Leader->Get() ? Rows.Find(Leader->Get()) : nullptr;
		S.FollowParty = LeaderRow ? Party.IndexOfByKey(Leader->Get()) : -1;
		S.FollowRow = LeaderRow ? *LeaderRow : -1;
		S.FollowSpawn = -1;
		S.FollowVillageCircle = FVector::ZeroVector;
	}
}

AEIUnit* AEIPlayGameMode::SavedFollowLeader(const FEISavedUnit& S, const TArray<int32>& SavedOf) const
{
	if (S.FollowRow >= 0)
	{
		const int32 Live = SavedOf.IndexOfByKey(S.FollowRow);
		return Party.IsValidIndex(Live) ? Party[Live].Get() : nullptr;
	}
	// An older record: the live index it was written with.
	return Party.IsValidIndex(S.FollowParty) ? Party[S.FollowParty].Get() : nullptr;
}

int32 AEIPlayGameMode::PartySaveRow(const AEIUnit* U) const
{
	if (!U) return INDEX_NONE;
	int32 Row = 0;
	bool bPendingWritten = false;
	for (const AEIUnit* P : Party)
	{
		if (!bPendingWritten && P && P->MercNumber >= 0)
		{
			Row += PendingRecords.Num();  // as WritePartyRecords' WritePending
			bPendingWritten = true;
		}
		if (P == U) return Row;
		++Row;
	}
	return INDEX_NONE;
}

AEIUnit* AEIPlayGameMode::PartyUnitOfRow(int32 Row, const TArray<int32>& SavedOf) const
{
	if (Row < 0) return nullptr;
	const int32 Live = SavedOf.IndexOfByKey(Row);
	return Party.IsValidIndex(Live) ? Party[Live].Get() : nullptr;
}

void AEIPlayGameMode::WritePartyRecord(const AEIUnit* U, FEISavedUnit& S) const
{
	U->SaveState(S);
	S.bRoster = U->bRosterUnit;
	S.DisplayName = U->DisplayName;
	EIUnitView::CaptureLook(*U, S);
	S.bZoneUnit = U->SpawnIndex >= 0;
	// The F order (the remake keeps the unit's orders in its save).
	const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
	if (AEIUnit* L = AI ? AI->PartyLeaderUnit() : nullptr)
	{
		S.FollowParty = L->bPlayerUnit ? Party.IndexOfByKey(L) : -1;
		S.FollowSpawn = L->bPlayerUnit ? -1 : L->SpawnIndex;
	}
}

void AEIPlayGameMode::ArrivalPartyRecord(FEISavedUnit& P)
{
	P.FollowSpawn = -1;
	// campaign_state.gd apply_body: personal enemies belong to the zone
	// that assigned those faction numbers. In Gipath, side 2 in the field
	// would become the villagers and their animals on arrival (GH-359).
	P.Hostility.Reset();
	// Lua posts, routes and target ids belong to the previous zone.
	P.ScriptNpc = {};
	P.PatrolPoint = -1;
	// StoreRecord (rebuild world/world_quests.cpp:275-302): a member that leaves a zone alive arrives whole (its
	// body slots restored, so at full health) and without spell effects, as PartyUnitRecord keeps none
	// (ACC-4e79f64), and with full mana (PAR-ea95b6a: the party's deployment sets each unit's stats through
	// CUnitServer::SetStats 0x552f40, which puts HP and mana at their maxima; the restore clamps to the recomputed
	// maximum). Every seat's record takes this one path.
	if (!P.bDead)
	{
		if (P.PartStates.Num() == 6 && P.PartFractions.Num() == 6)
		{
			std::array<ei::play::SavedPart, 6> Parts{};
			for (int32 I = 0; I < 6; ++I) Parts[I] = {P.PartFractions[I], P.PartStates[I]};
			Parts = ei::play::restoredSlots(Parts);
			for (int32 I = 0; I < 6; ++I)
			{
				P.PartFractions[I] = Parts[I].fraction;
				P.PartStates[I] = Parts[I].state;
			}
		}
		EISavedEffects::Drop(P);
		if (P.MaxMana > P.Mana) P.Mana = P.MaxMana;
	}
	for (int32 I = FMath::Min(P.NoticedParty.Num(), P.NoticedSpawn.Num()) - 1; I >= 0; --I)
	{
		if (P.NoticedSpawn[I] >= 0)
		{
			P.NoticedParty.RemoveAt(I);
			P.NoticedSpawn.RemoveAt(I);
			if (I < P.NoticedPet.Num()) P.NoticedPet.RemoveAt(I);
			if (I < P.NoticedGuest.Num()) P.NoticedGuest.RemoveAt(I);
		}
	}
}

bool AEIPlayGameMode::ReturningPartyRecord(FEISavedUnit& P, bool bCoop)
{
	if (!ei::training::partyRecordArrives(true, P.Merc >= 0, P.bPetRecord, P.bDead)) return false;
	// A member redeployed from its record keeps its mana (the store 0x590a40 -> 0x523c80; co-op: Q-44); only a zone
	// arrival fills it (PAR-ea95b6a).
	const float KeptMana = P.Mana;
	if (!bCoop)
	{
		ArrivalPartyRecord(P);
		P.Mana = KeptMana;
		return true;
	}
	// Q-44: co-op follows Godot (the original has no co-op). Session.redeploy_party -> CampaignState.apply_hero: a
	// fresh, whole body (severed limbs back) takes the recorded health as damage, the mana is kept and the effects
	// end; a fallen player hero comes back alive at full health and mana. No part arrays: RestoreState's (and
	// RestoreBody's) health path spreads the missing health over the whole body.
	const bool bFell = P.bDead;
	ArrivalPartyRecord(P);
	P.Mana = KeptMana;
	EISavedEffects::Drop(P);
	P.PartStates.Reset();
	P.PartFractions.Reset();
	if (bFell)
	{
		P.bDead = false;
		P.PoolLeft = -1.0f;
		P.HP = TNumericLimits<float>::Max();
		P.Mana = TNumericLimits<float>::Max();
	}
	return true;
}

void AEIPlayGameMode::RevisitResidentRecord(FEISavedUnit& R)
{
	// row.erase("attack"): the AI decides afresh against the arriving party; a blow it had committed goes with it.
	R.AttackParty = R.AttackSpawn = -1;
	R.AttackPet.Invalidate();
	R.AttackGuest.Reset();
	R.bPhaseAttackOrder = false;
	R.PhaseBlowIn = -1.0f;
	R.PhaseBlowParty = R.PhaseBlowSpawn = -1;
	R.PhaseBlowPet.Invalidate();
	R.PhaseBlowGuest.Reset();
	// PAR-0a3db22 (Q-170, owner 2026-12-09): game.exe's PrepareSave 0x5956e0 refills a left zone's residents' parts
	// (RefillSlots 0x525af0) and keeps their hit points; the port's health is the parts' sum, so refilled parts healed
	// them fully. Until health is kept apart from the parts (option C), a resident keeps its wounds and its health.
	// Its notices of party members by index would name the new roster's; the next perception finds them again.
	for (int32 I = FMath::Min(R.NoticedParty.Num(), R.NoticedSpawn.Num()) - 1; I >= 0; --I)
	{
		if (R.NoticedParty[I] >= 0 || (I < R.NoticedGuest.Num() && !R.NoticedGuest[I].IsEmpty()))
		{
			R.NoticedParty.RemoveAt(I);
			R.NoticedSpawn.RemoveAt(I);
			if (I < R.NoticedPet.Num()) R.NoticedPet.RemoveAt(I);
			if (I < R.NoticedGuest.Num()) R.NoticedGuest.RemoveAt(I);
		}
	}
}

void AEIPlayGameMode::LeaveToZone(const FString& Target, int32 Entrance)
{
	// vm.gd _pending_zone: the last call of the tick wins, applied after the VM's pass.
	PendingTravelTo = Target.ToLower();
	PendingTravelEntrance = Entrance;
}

bool AEIPlayGameMode::CheckDepartureParty(const UEICoopSessionSubsystem* Session, bool bLmp)
{
	if (bGameOver) return false;
	if (bLmp || !MainHeroDead() || (Session && Session->CampaignTravelHasSurvivor(*this))) return true;
	GameOver(TEXT("game_over"), TEXT("game_over_msg"), false);
	return false;
}

void AEIPlayGameMode::TravelNow()
{
	if (!AllowsCampaignTravel()) { PendingTravelTo.Empty(); return; }
	FString To = PendingTravelTo;
	const int32 Entrance = PendingTravelEntrance;
	PendingTravelTo.Empty();
	// A session's world is already changing: its party is going, not dead.
	if (GetWorld()->IsInSeamlessTravel()) return;
	// LmpTravel.request: the pseudo-zone is the quest taken; a dead hero pays and rises here.
	UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this);
	const bool bLmp = Lmp && Lmp->Active();
	if (bLmp)
	{
		To = Lmp->Route(To);
		if (To.IsEmpty())
		{
			++TravelsRefused;
			return;
		}
		switch (Lmp->HostDeparture(*this, To))
		{
		case ei::lmp::Departure::Refuse:
		{
			// LmpTravel.host_can_leave: the quest's world stays while a guest plays it ("no_way").
			++TravelsRefused;
			++Lmp->HostLeavesRefused;
			if (auto* Session = UEICoopSessionSubsystem::Get(this)) Session->NoticeBlockedExit(0);
			return;
		}
		case ei::lmp::Departure::RejoinQuest:
			// A guest's own base: its way to the quest is the host's game.
			Lmp->BeforeLeaving(*this);
			Lmp->Rejoin(*this);
			return;
		default:
			break;
		}
	}
	// Session.leave_zone: a living attached co-op protagonist can keep going.
	if (!CheckDepartureParty(UEICoopSessionSubsystem::Get(this), bLmp)) return;
	const ei::daylight::Zone Target = TravelZoneRecord(this, To);
	const ei::daylight::Travel Kind = ei::daylight::travelKind(Target, TCHAR_TO_UTF8(*To));
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	// leave_zone: the pseudo-zone "endofgame" loads nothing; screen 8, the credits.
	if (Kind == ei::daylight::Travel::Ending)
	{
		BeginEnding();
		return;
	}
	if (Kind == ei::daylight::Travel::WorldMap && Campaign)
	{
		OpenTravelMap(To);  // leave_zone: an edge opens the global map (EITravelFlow.cpp)
		return;
	}
	if (Kind != ei::daylight::Travel::Direct || !Campaign)
	{
		++TravelsRefused;
		TravelRefusedAt = Elapsed;
		TravelRefusal = Kind == ei::daylight::Travel::WorldMap ? TEXT("travel map ") + To
			: Kind == ei::daylight::Travel::Ending ? FString(TEXT("ending")) : TEXT("unknown ") + To;
		if (Kind == ei::daylight::Travel::Unknown)
		{
			if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
			{
				GS->AddMessage(EIText::T(TEXT("Unknown destination ")) + To);
			}
		}
		return;
	}
	TravelTo(To, Entrance);
}

bool AEIPlayGameMode::TravelTo(const FString& To, int32 Entrance, float Hours)
{
	const auto Refuse = [this, &To](const TCHAR* Reason)
	{
		++TravelsRefused;
		TravelRefusedAt = Elapsed;
		TravelRefusal = FString(Reason) + TEXT(" ") + To;
		if (auto* State = GetWorld()->GetGameState<AEIPlayGameState>())
		{
			State->AddMessage(EIText::T(TEXT("The journey could not start. Your party stayed here.")));
		}
		return false;
	};
	if (!AllowsCampaignTravel() || !CanOpenCampaignLevel() || !FMath::IsFinite(Hours))
	{
		return Refuse(TEXT("world unavailable"));
	}
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this);
	const bool bLmp = Lmp && Lmp->Active();
	if (!CheckDepartureParty(Session, bLmp)) return false;
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::daylight::Zone Target = TravelZoneRecord(this, To.ToLower());
	if (!Campaign || !Data || !Data->IsOpen() || !Target.found || Target.mpr.empty())
	{
		return Refuse(TEXT("unknown destination"));
	}
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	std::string SelectedMap = ei::daylight::zoneMap(Target, Script ? Script->Var("z.gz6g.frozen") : 0.0f);
#if WITH_DEV_AUTOMATION_TESTS
	if (!TravelMapOverrideForTest.IsEmpty()) SelectedMap = TCHAR_TO_UTF8(*TravelMapOverrideForTest);
#endif
	const auto Archive = ei::ResArchive::open(Data->Game().findFile("maps/" + SelectedMap + ".mpr"));
	// The header check Terrain::load makes, without building the terrain the arrival loads anyway (load audit LDP).
	if (!Archive || !ei::Terrain::readable(*Archive, SelectedMap))
	{
		return Refuse(TEXT("unreadable terrain"));
	}
	// Build the departure without moving live inventory, reviving heroes or charging
	// clocks. These changes become live only after the world change is accepted.
	const bool bCampaignCoop = Session && Session->CampaignTravelHasSurvivor(*this);
	TMap<const AEIUnit*, int32> PartyRows;
	// -EIAbsenceHurt / -EIAbsenceBuff / -EIAbsenceWar set the zone up before its snapshot: BeginTravel stores the zone
	// left as MakeSnapshot captures it, so a setup made in the level change's callback never reached the catch-up.
	AbsenceProbeBeforeLeaving();
	UEISaveGame* Snapshot = MakeSnapshot(false, false, bCampaignCoop || bFieldFollowKept ? &PartyRows : nullptr);
	if (!Snapshot)
	{
		return Refuse(TEXT("snapshot unavailable"));
	}
	// store_follow runs for a game zone's departure only: a village gives back the records it was entered with.
	if (bFieldFollowKept && !Snapshot->bRedeploy) WriteFieldFollow(*Snapshot, PartyRows);
	if (Session) Session->AddSwapReturnsToSave(*Snapshot);
	if (bLmp) Lmp->PrepareDeparture(*this, *Snapshot);
	TArray<TWeakObjectPtr<AEIUnit>> HostRespawns;
	if (bCampaignCoop)
	{
		for (AEIUnit* Unit : Party)
		{
			if (!Unit || !Session->RisesForTrip(*Unit)) continue;  // the guests' heroes rise by the same rule (CL-36)
			if (const int32* Row = PartyRows.Find(Unit))
			{
				Session->ProjectHostRespawn(*Unit, *Snapshot, *Row);
				HostRespawns.Add(Unit);
			}
		}
	}
	SnapshotPartyQuestItems(*Snapshot);
	// CL-155: leaving a zone keeps only the heroes' stats and items; their magic effects stay with the unit
	// objects of the zone left behind (campaign_state.gd body/magic notes, the original's hero records). A
	// scene's long buff (bz1h's detect_life d2 x60, 363000 ticks) ended with that scene. Saves keep them.
	for (FEISavedUnit& Row : Snapshot->Party) EISavedEffects::Drop(Row);
	// The guests' heroes: CarryGuestHeroes.
	if (Hours != 0.0f)
	{
		Snapshot->GameHours += double(Hours);
		Snapshot->WorldHour = FMath::Fmod(Snapshot->WorldHour + Hours, 24.0f);
	}
	// Session._enter_zone's _rpc_zone_ahead: the map and mob this trip's arrival builds, for a co-op guest to build
	// meanwhile (load audit LDP). The scope ends with the synchronous dispatch.
	EICoopZoneAhead::FNames Ahead;
	Ahead.Zone = To.ToLower();
	ArrivalMapAndMob(Target, *Snapshot, Ahead.Map, Ahead.Mob);
	const EICoopZoneAhead::FAnnounce Announce(Ahead);
	if (!Campaign->BeginTravel(CurrentZone, To, Entrance, Snapshot, [this, Snapshot, Session, Lmp, Script, HostRespawns]
	{
		return OpenCampaignLevel(TEXT("game=play?EITravel=1"), [this, Snapshot, Session, Lmp, Script, HostRespawns]
		{
			if (Session)
			{
				Session->CancelSwaps();
				// The destination deploys the restored host at its own entrance.
				for (const auto& Body : HostRespawns)
					if (AEIUnit* Unit = Body.Get()) Session->RespawnHero(*this, *Unit, false);
			}
			if (Lmp && Lmp->Active()) Lmp->BeforeLeaving(*this);
			StorePartyQuestItems();
			if (Script)
			{
				Script->GameHours = Snapshot->GameHours;
				Script->WorldHour = Snapshot->WorldHour;
			}
		});
	}))
	{
		return Refuse(TEXT("handoff refused"));
	}
	if (UEILoadingScreen* Loading = UEILoadingScreen::Get(this))
	{
		Loading->Prepare(To, Target.found ? FString(UTF8_TO_TCHAR(Target.allod.c_str())) : FString(),
			Campaign->HasZone(To) ? ei::loading::Kind::SavedZone : ei::loading::Kind::NewZone);
	}
	return true;
}

void AEIPlayGameMode::BindPlayerController(AEIPlayerController* PC)
{
	TArray<AEIUnit*> Members;
	for (AEIUnit* U : Party)
	{
		Members.Add(U);
	}
	PC->SetParty(Members);
	EIAddControlledMembers(Units, *PC);
	if (AEICameraPawn* Cam = Cast<AEICameraPawn>(PC->GetPawn()))
	{
		Cam->SetMap(Map);
		// Game.attach_world (the seats' shared flow): select the first own unit, focus and follow.
		PC->FieldAttachWorld();
		// PAR-8b08698: the zone's kind, and an arrival's view (the shared seat rule; a guest gets the entrance in its
		// baseline).
		PC->FieldZoneView(CurrentZone, bArrival ? ArrivalEntrance : 0);
		// Session load: the saved camera record (CameraRig.set_pose; a following
		// camera follows the hero again) and the minimap's zoom; a zone
		// arrival looks at the hero instead.
		if (LoadedSave && !bArrival)
		{
			AEIHUD::LoadMinimapZoom(LoadedSave->MinimapZoom);
			if (LoadedSave->bCamera)
			{
				Cam->RestoreSavedPose(LoadedSave->CameraAt, LoadedSave->CameraYaw, LoadedSave->CameraDistance, LoadedSave->CameraTilt);
				// CL-177 (camera_rig.gd pose "track", the original's camera record): the unit the camera followed,
				// not always the hero; a record without one (older saves) follows the hero.
				Cam->Follow(LoadedSave->bCameraFree || Party.IsEmpty() ? nullptr : SavedCameraFollow(*LoadedSave));
				FVector At;
				float Y, D, T;
				Cam->GetPose(At, Y, D, T);
				CameraRestored = FString::Printf(TEXT("%.1f,%.1f yaw %.1f dist %.0f tilt %.1f free %d zoom %.2f"), At.X / 100.0, -At.Y / 100.0, Y, D, T,
					Cam->IsFollowing() ? 0 : 1, LoadedSave->MinimapZoom);
			}
		}
		// Smoke screenshots: -EICamDistance=<cm> starts closer or farther.
		float CamDistance = 0.0f;
		if (FParse::Value(FCommandLine::Get(), TEXT("EICamDistance="), CamDistance) && CamDistance > 0.0f)
		{
			Cam->SetDistance(CamDistance);
		}
	}
}

void EIAddControlledMembers(const TArray<TObjectPtr<AEIUnit>>& Units, AEIPlayerController& PC)
{
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(&PC);
	for (AEIUnit* U : Units)
	{
		if (!U) continue;
		if ((U->bScriptControlled || U->MercNumber >= 0) && PC.CommandsUnit(U))
		{
			PC.AddMember(U);  // restored AddUnitUnderControl units and mercenaries
		}
		else if (U->bPet && U->bPlayerUnit && U->IsAlive()
			&& !(Session && Session->PartyOwnerOf(U) > 0))
		{
			PC.AddMember(U);  // the host's living pets (a guest's are its own seat's: AssignFollower)
		}
	}
}

AEIUnit* AEIPlayGameMode::SavedCameraFollow(const UEISaveGame& Save) const
{
	if (Save.CameraFollowId != 0)
	{
		for (AEIUnit* U : Units)
			if (U && U->ScriptId == Save.CameraFollowId && U->IsAlive()) return U;
		for (AEIUnit* U : Party)
			if (U && U->ScriptId == Save.CameraFollowId && U->IsAlive()) return U;
	}
	// AUD-bde9a96: else the first living member (the shared attach's rule, FieldAttachWorld); none, a free camera.
	for (AEIUnit* U : Party)
		if (U && U->IsAlive()) return U;
	return nullptr;
}

bool AEIPlayGameMode::CanOpenCampaignLevel() const
{
	const UWorld* World = GetWorld();
	const FWorldContext* Context = World && GEngine ? GEngine->GetWorldContextFromWorld(World) : nullptr;
	return Context && World->NextURL.IsEmpty() && Context->TravelURL.IsEmpty() && !World->IsInSeamlessTravel();
}

bool AEIPlayGameMode::OpenCampaignLevel(const FString& Options, TFunction<void()> Accepted)
{
	if (!CanOpenCampaignLevel()) return false;
#if WITH_DEV_AUTOMATION_TESTS
	if (TravelDispatchForTest)
	{
		if (!TravelDispatchForTest(Options)) return false;
		if (Accepted) Accepted();
		return true;
	}
#endif
	UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, Options);
	const FWorldContext* Context = GEngine->GetWorldContextFromWorld(GetWorld());
	if (!Context || Context->TravelURL.IsEmpty()) return false;
	if (Accepted) Accepted();
	return true;
}

FString AEIPlayGameMode::CurrentAllod() const
{
	// Session._allod_id: the zone's map.txt allod.
	const ei::daylight::Zone Z = TravelZoneRecord(this, CurrentZone);
	return Z.found ? FString(UTF8_TO_TCHAR(Z.allod.c_str())).ToLower() : FString();
}

bool AEIPlayGameMode::CheckLoadSlot(const FString& Slot, FEISaveReply* Reply)
{
	// Session.load_game decodes the save before leaving the live world.
	FString Error;
	if (EISaves::Readable(Slot, &Error, true)) return true;
	++UnreadableLoads;
	SaveWarning(Error, Reply);
	return false;
}

bool AEIPlayGameMode::QuickLoad(FEISaveReply* Reply)
{
	if (!AllowsCampaignLoad()) {++LoadsRefused;return false;}
	if (!UGameplayStatics::DoesSaveGameExist(EISaves::StorageSlot(UEISaveGame::QuickSlot), 0))
	{
		SaveWarning(EIText::Keyed(TEXT("No quick save.")), Reply);
		return false;
	}
	if (!CheckLoadSlot(UEISaveGame::QuickSlot, Reply)) return false;
	// A refused trip has no MapLoaded callback to lower a cover. Prepare only after dispatch accepts it.
	return OpenCampaignLevel(FString::Printf(TEXT("game=play?EILoad=%s"), UEISaveGame::QuickSlot), [this]
	{
		++LoadRequests;
		if (UEILoadingScreen* Loading = UEILoadingScreen::Get(this)) Loading->PrepareSave(UEISaveGame::QuickSlot);
	});
}

static TMap<FGuid, AEIUnit*> IndexRestoredPets(const TArray<TObjectPtr<AEIUnit>>& Units)
{
	// A keyed pet may have a new spawn index. A duplicate key must never select either actor.
	TMap<FGuid, AEIUnit*> PetById;
	for (AEIUnit* Unit : Units)
	{
		if (!IsValid(Unit) || Unit->IsActorBeingDestroyed() || !Unit->bPet || !Unit->PetId.IsValid()) continue;
		if (AEIUnit** Existing = PetById.Find(Unit->PetId)) *Existing = nullptr;
		else PetById.Add(Unit->PetId, Unit);
	}
	return PetById;
}

int32 EIRestoreStoredLayout(AEIMapActor& Map, const UEISaveGame* Save)
{
	if (Save && Save->Diplomacy.Num() == 1024)
	{
		for (int32 A = 0; A < 32; ++A)
		{
			for (int32 B = 0; B < 32; ++B)
			{
				Map.SetRelation(A, B, Save->Diplomacy[A * 32 + B]);
			}
		}
	}
	int32 Restored = 0;
	for (int32 I = 0; Save && I < Save->AddedMobs.Num(); ++I)
	{
		const FString& File = Save->AddedMobs[I];
		EEIMobLoad LoadMode;
		if (!EIReadMobLoad(Save->AddedMobModes, Save->AddedMobs.Num(), I, LoadMode)) break;
		Map.PlaceQuestUnits(Restored);  // CL-324, CL-730: the overlays recorded after this many files
		ei::Mob Added;
		Restored += Map.AddMob(File, Added, LoadMode) != INDEX_NONE ? 1 : 0;
	}
	Map.PlaceQuestUnits();
	return Restored;
}

TArray<AEIUnit*> EIRetiringOnArrival(const TArray<AEIUnit*>& Npcs, const UEISaveGame& Save, const FString& Zone)
{
	TArray<AEIUnit*> Retiring;
	for (AEIUnit* U : Npcs)
	{
		if (U && EIMercLeftWithParty(*U, Save, Zone)) Retiring.Add(U);  // AUD-4f0cc02
		else if (U && Save.Units.IsValidIndex(U->SpawnIndex))
		{
			const FEISavedUnit& R = Save.Units[U->SpawnIndex];
			if (!R.bPresent || R.Merc >= 0 || (R.IsPet() && !R.bDead)) Retiring.Add(U);
		}
	}
	return Retiring;
}

bool EIMercLeftWithParty(const AEIUnit& U, const UEISaveGame& Save, const FString& Zone)
{
	// The companions this arrival deploys: the deploy loop's record rules (StartPlay).
	std::vector<int> Arriving;
	for (const FEISavedUnit& P : Save.Party)
	{
		if (P.Merc >= 1 && !P.bDismissedMerc && !P.bPetRecord && ei::training::partyRecordArrives(true, true, false, P.bDead)
			&& ei::training::mercTravelDeploys(P.bTravelWaiting, TCHAR_TO_UTF8(*P.TravelWaitingZone), TCHAR_TO_UTF8(*Zone)))
		{
			Arriving.push_back(P.Merc);
		}
	}
	return !U.bPlayerUnit && ei::training::mercLeftWithParty(TCHAR_TO_UTF8(*U.MobName), U.MercNumber >= 0, U.bPet, Arriving);
}

void AEIPlayGameMode::RestoreSnapshot(const UEISaveGame& Save, const FDeployedPetRecords& DeployedPets)
{
 bScriptIdentityRestoreFailed=!EIScriptIdentity::ValidateArchive(Save,bArrival);
 if(bScriptIdentityRestoreFailed)return;
 TArray<FEIScriptIdentityBinding> IdentityBindings;
 if(GetWorld()->GetNetMode()==NM_Standalone && !EIRulesProfiles::Compatible(Save))return;
	if (const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		Data && Data->IsOpen() && Save.CampaignId != Data->CampaignId()) return;
	const auto* Campaign = UEICampaignSubsystem::Get(this);
	const bool bVillageEntry = bArrival && UEIBriefingSubsystem::IsVillage(this) && !(Campaign && Campaign->bArrivalResume);
	// The zone's water levels before the units (wading and navigation follow).
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this); Script && !Save.WaterLevels.IsEmpty())
	{
		Script->RestoreWater(Save.WaterLevels);
	}
	if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		Net->RestoreAlarms(Save.AlarmOn, Save.AlarmTime, Save.AlarmPos);  // before the units: model 5 guards the point
	}
	if (AEIGroundMarks* Marks = AEIGroundMarks::Find(this))
	{
		SavedPools = Save.Pools.Num();
		RestoredPools = Marks->RestorePools(Save.Pools);
		for (const FEISavedPool& P : Save.Pools)
		{
			RestoredPoolText.Add(FString::Printf(TEXT("%.2f,%.2f r%.2f age%d/%d"), P.X, P.Y, P.R, P.Age, P.Life));
		}
	}
	for (const FEISavedLever& S : Save.Levers)
	{
		if (AEILever* Lever = Map->FindLever(S.Nid))
		{
			Lever->Apply(S);
			RestoredLeverScience.Add(FString::Printf(TEXT("%lld:%s"), S.Nid, *FString::JoinBy(S.Science, TEXT("/"), [](int32 V) { return FString::FromInt(V); })));
			++RestoredLevers;
		}
	}
	// CL-732 (Q-184 A): a side quest that no longer plays here left its marked levers off and disabled (a hero use
	// disables a lever, as game.exe's 0x52bb50); the campaign's own record is usable at its state. An arrival puts
	// them back; the levers replicate their rows to every guest. Only rows the quest's use left are changed.
	if (bArrival)
	{
		for (const TPair<int64, int32>& Start : Map->RetiredQuestLeverStarts())
		{
			AEILever* Lever = Map->FindLever(Start.Key);
			if (!Lever) continue;
			FEISavedLever Row;
			Lever->Capture(Row);
			if (Row.bEnabled || Row.State != Start.Value) continue;
			Lever->Restore(Row.State, Row.T, true);
			++RetiredQuestLeversReset;
		}
	}
	if (UEITrapSubsystem* Traps = UEITrapSubsystem::Get(this))
	{
		RestoredTraps = Traps->Restore(Save.Traps);
	}
	if (AEITornadoes* Tornadoes = AEITornadoes::Find(this))
	{
		RestoredTornadoes = Tornadoes->Restore(Save.Tornadoes);
	}
	if (AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		GS->Money = Save.Money;
		GS->Bag = Save.Bag;
		UEIGameDataSubsystem::CanonicalBag(this, GS->Bag);  // CampaignState bag migration: older "rune.e1" finds (AUD-e8c6166)
		// Q-138: the arriving party gets back the quest items this zone takes (RestorePlayerItems, the levers above
		// in place). A plain load keeps the live list it saved.
		if (bArrival) ArriveQuestItems();
		// Rebirth fixshops rebuilds the traders on a disk load. A trip carries the current stock.
		if (!bArrival && EIMods::Current().fourMixedShops && !EILmp::Active(this)) GS->Shops.Reset();
		else GS->Shops = Save.Shops;
		GS->RestoreLog(Save);
	}
	auto Check = [this](const AEIUnit* U, const FEISavedUnit& S)
	{
		const bool bSame = (S.bImportGround || S.bImportNoPosition ? S.bImportNoPosition || FVector::Dist2D(U->GetActorLocation(), S.Location) < 5.0f : FVector::Dist(U->GetActorLocation(), S.Location) < 5.0f)
			&& FMath::IsNearlyEqual(U->HP, S.HP, 0.01f)
			&& U->IsAlive() != S.bDead && U->Loot == S.Loot;
		const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this);
		const TArray<int32> Mask = Net ? Net->Mask(U) : TArray<int32>();
		RestoredHostile += Mask.IsEmpty() ? 0 : 1;
		const bool bSameMask = Mask == S.Hostility;
		if (!bSame || !bSameMask)
		{
			++RestoreMismatches;
			UE_LOG(LogEIPlay, Warning, TEXT("EI load mismatch: %s #%d moved %.1f cm, HP %.3f / %.3f, dead %d / %d, loot %d / %d, hostility %d / %d"),
				*U->DisplayName, U->SpawnIndex, FVector::Dist(U->GetActorLocation(), S.Location), U->HP, S.HP, !U->IsAlive(), S.bDead,
				U->Loot.Num(), S.Loot.Num(), Mask.Num(), S.Hostility.Num());
		}
	};
	// AUD-06ee311: a companion hired again here takes its final state in the party pass (HireUnit rebuilt its training
	// and health in between), so its zone record is checked once every pass is done.
	TArray<TPair<AEIUnit*, const FEISavedUnit*>> CheckLater;
	auto LeftZone = [this](AEIUnit* U)
	{
		Units.Remove(U);
		if (AController* Ctl = U->GetController())
		{
			Ctl->Destroy();
		}
		U->Destroy();
		++MercsLeftZone;
	};
	for (AEIUnit* U : TArray<TObjectPtr<AEIUnit>>(Units))
	{
		// AUD-4f0cc02: the NPC that is the arriving companion, also on a first visit (no zone record yet).
		if (U && bArrival && EIMercLeftWithParty(*U, Save, CurrentZone))
		{
			LeftZone(U);
			continue;
		}
		if (!U || !Save.Units.IsValidIndex(U->SpawnIndex))
		{
			continue;
		}
		const FEISavedUnit& S = Save.Units[U->SpawnIndex];
		if (S.bImportUntouched)
		{
			continue;  // a Godot save that does not mention it: as the map has it
		}
		if (S.bHasScriptIdentity && U->ScriptId != 0 && S.ScriptIdentity != U->ScriptId)
		{
			// CL-324: the row was saved for another record (the spawn layout shifted).
			++RestoreRowsOnOtherUnits;
			UE_LOG(LogEIPlay, Warning, TEXT("EI load: row #%d saved for id %lld lands on id %lld"), U->SpawnIndex,
				S.ScriptIdentity, U->ScriptId);
		}
		if (!S.bPresent)
		{
			// A looted body is gone from the zone (scripts still find it looted).
			U->bLooted = true;
			if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
			{
				if (S.bLooted)
				{
					const int64 Id = U->ScriptId;
					Script->OnUnitRemoved(U);
					// The body was looted where it lay, not at its spawn; an older save has no place (zero).
					if (!S.Location.IsNearlyZero())
					{
						Script->MoveTomb(Id, FVector2D(S.Location.X / 100.0, -S.Location.Y / 100.0));
					}
				}
				else
				{
					Script->ForgetRemovedUnit(U);
				}
			}
			Units.Remove(U);
			if (AController* Ctl = U->GetController())
			{
				Ctl->Destroy();
			}
			U->Destroy();
			++RestoredRemoved;
			continue;
		}
		if (bArrival && (S.Merc >= 0 || (S.IsPet() && !S.bDead)))
		{
			// The zone's own unit hired here left with the party (store_zone
			// keeps no hero; restore_zone removes its map record); so did a
			// living pet tamed here (collect_pets).
			PetsLeftZone += S.Merc >= 0 ? 0 : 1;
			LeftZone(U);
			continue;
		}
		U->RestoreState(S);
		IdentityBindings.Add({U,&S});
		if (S.Merc >= 0 && HireUnit(U, S.Merc))
		{
			U->VillageSide = S.VillageSide;
			--MercsHired;
			++RestoredMercs;
		}
		if (S.bControlled && TakeUnderControl(U))
		{
			--UnitsTakenUnderControl;
			++RestoredControlled;
		}
		++RestoredUnits;
		RestoredDead += S.bDead ? 1 : 0;
		if (U->MercNumber >= 0) CheckLater.Add({U, &S});
		else Check(U, S);
	}
	RestoreDetached(Save,[&IdentityBindings](AEIUnit* U,const FEISavedUnit& R){IdentityBindings.Add({U,&R,false});});
	RestoreLmpBodies(Save);
	// Each unit takes its own record (waiting records have no unit, so the
	// indices of the two lists differ once one is saved).
	TArray<int32> SavedOf;
	SortPartyLike(Save, &SavedOf);
	for (int32 I = 0; I < Party.Num(); ++I)
	{
		if (Party[I] && SavedOf[I] >= 0 && Save.Party[SavedOf[I]].bPresent)
		{
			const FEISavedUnit& S = Save.Party[SavedOf[I]];
			Party[I]->RestoreState(S);
			if (bArrival)
			{
				// Port audit AUD-39f73d0: belt items come into a zone full, as Godot's session.gd zone entry fills them;
				// weapons and armour keep their charge. A spent wand was still empty on the first frame here.
				Party[I]->FillBelt();
			}
			if (bVillageEntry && Party[I]->IsAlive())
			{
				// Fresh village deployment starts standing and without field orders.
				Party[I]->RestoreGait(S, bVillageEntry);
				if (auto* AI = Cast<AEIUnitAI>(Party[I]->GetController())) AI->ScriptResetTarget();
			}
			if(ei::scriptidentity::restorePartyIdentity(bArrival,Save.bRedeploy))
                IdentityBindings.Add({Party[I],&S,S.bZoneUnit&&!bArrival&&!Save.bRedeploy});
			++RestoredUnits;
			if (bArrival && DeployAt.IsValidIndex(I))
			{
				// The entrance owns the new pose. An island resume keeps the
				// stored pose or its existing fallback for unmatched members.
				FVector At = DeployAt[I];
				FRotator Rot = Party[I]->GetActorRotation();
				if (!IslandSpot(I, At, Rot)) Rot = FRotator(0.0f, DeployYaw, 0.0f);
				Party[I]->TeleportTo(At, Rot, false, true);
				continue;
			}
			Check(Party[I], S);
			RestoreMismatches += Party[I]->TotalExperience == S.TotalExperience && Party[I]->Armors == S.Armors ? 0 : 1;
		}
	}
	for (const TPair<AEIUnit*, const FEISavedUnit*>& Late : CheckLater)
	{
		if (IsValid(Late.Key)) Check(Late.Key, *Late.Value);
	}
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		if (!Script->RestoreUnitIdentities(IdentityBindings, bArrival))
		{
			bScriptIdentityRestoreFailed = true;
			return;
		}
		for (const FEIScriptIdentityBinding& Binding : IdentityBindings)
		{
			Script->RestoreNpcBehavior(Binding.Unit, *Binding.Record, bArrival || Save.bRedeploy);
		}
		// An older Godot import can have script AI but no saved body for a map unit.
		if (Save.bImportedGodot)
		{
			for (AEIUnit* Unit : Units)
			{
				if (!Unit || !Save.Units.IsValidIndex(Unit->SpawnIndex)) continue;
				const FEISavedUnit& Record = Save.Units[Unit->SpawnIndex];
				if (Record.bPresent && Record.bImportUntouched) Script->RestoreNpcBehavior(Unit, Record, bArrival || Save.bRedeploy);
			}
		}
	}
	// AUD-bcd3e7f: in a village, the field Follow: an arrival's records are it, a village save keeps it apart from
	// its live order (older saves: the live order, as before).
	FieldFollow.Reset();
	bFieldFollowKept = UEIBriefingSubsystem::IsVillage(this);
	for (int32 I = 0; bFieldFollowKept && I < Party.Num(); ++I)
	{
		if (SavedOf[I] < 0 || !Party[I]) continue;
		const FEISavedUnit& S = Save.Party[SavedOf[I]];
		AEIUnit* Leader = nullptr;
		if (!bArrival && !Save.bRedeploy && Save.bFieldFollowKept)
		{
			const int32 Live = S.FieldFollowRow >= 0 ? SavedOf.IndexOfByKey(S.FieldFollowRow) : INDEX_NONE;
			Leader = Party.IsValidIndex(Live) ? Party[Live].Get() : nullptr;
		}
		else
		{
			Leader = SavedFollowLeader(S, SavedOf);
		}
		if (Leader && Leader != Party[I]) FieldFollow.Add(Party[I], Leader);
	}
	// The F orders, once every unit is back.
	for (int32 I = 0; !bVillageEntry && I < Party.Num(); ++I)
	{
		if (SavedOf[I] < 0)
		{
			continue;
		}
		const FEISavedUnit& S = Save.Party[SavedOf[I]];
		AEIUnit* Leader = SavedFollowLeader(S, SavedOf);
		for (AEIUnit* U : S.FollowSpawn >= 0 ? Units : TArray<AEIUnit*>())
		{
			Leader = U && U->SpawnIndex == S.FollowSpawn ? U : Leader;
		}
		AEIUnitAI* AI = Party[I] && Leader ? Cast<AEIUnitAI>(Party[I]->GetController()) : nullptr;
		if (AI)
		{
			ei::controls::Circle Circle;
			// The archived boundary belongs to the order's original village.
			if (!bArrival && !Save.bRedeploy && Save.Zone == CurrentZone)
			{
				const FVector3f SavedCircle(S.FollowVillageCircle);
				if (!SavedCircle.ContainsNaN() && SavedCircle.Z > 0.0f)
				{
					Circle = {SavedCircle.X, SavedCircle.Y, SavedCircle.Z};
				}
			}
			AI->OrderFollow(Leader, Circle);
			++RestoredFollows;
		}
	}
	RestoreSavedActions(Save, SavedOf, DeployedPets, !bVillageEntry);
	if (!bArrival && !Save.bRedeploy && Save.Zone == CurrentZone && !Save.PhysicalShots.IsEmpty())
	{
		TMap<const FEISavedUnit*, AEIUnit*> ByRecord;
		const auto Bind = [&ByRecord](const FEISavedUnit* Record, AEIUnit* Unit)
		{
			AEIUnit** Existing = ByRecord.Find(Record);
			if (!Existing) ByRecord.Add(Record, Unit);
			else if (*Existing != Unit) *Existing = nullptr;
		};
		for (const FEIScriptIdentityBinding& Binding : IdentityBindings) Bind(Binding.Record, Binding.Unit);
		for (const auto& Pair : DeployedPets) Bind(Pair.Value, Pair.Key);
		AEIMissile::RestoreRunning(GetWorld(), Save.PhysicalShots,
			[&](const FEISavedMissileActorRef& Ref) -> AEIUnit*
			{
				const TArray<FEISavedUnit>* Rows = nullptr;
				switch (Ref.Kind)
				{
				case EISavedMissileActorKind::Unit: Rows = &Save.Units; break;
				case EISavedMissileActorKind::Party: Rows = &Save.Party; break;
				case EISavedMissileActorKind::Detached: Rows = &Save.DetachedUnits; break;
				default: return nullptr;
				}
				return Rows->IsValidIndex(Ref.Index) ? ByRecord.FindRef(&(*Rows)[Ref.Index]) : nullptr;
			});
		ResumeWaitingShots();
	}
	// Spells.restore_lasting, once every unit is back.
	if (UEISpellSubsystem* SpellSystem = UEISpellSubsystem::Get(this))
	{
		const auto PetById = IndexRestoredPets(Units);
		WaitingSpells.Reset();
		SpellSystem->RestoreRunning(SpellRowsForParty(Save.RunningSpells), [this](int32 Ref) { return UnitOfRef(Ref); },
			[&PetById](const FGuid& Id) { return PetById.FindRef(Id); });
		SpellSystem->ReserveScriptCasts(WaitingSpells);
	}
	// Session._replay_local: restore persistent script sources after all actor IDs exist.
	if (!FParse::Param(FCommandLine::Get(),TEXT("EINoScriptRestore")) && !FParse::Param(FCommandLine::Get(),TEXT("EINoScripts")))
		if (auto* Script=UEIScriptSubsystem::Get(this); Script && !Script->RestoreWorldFx(Save))
			UE_LOG(LogEIPlay,Warning,TEXT("EI load: persistent script FX archive rejected"));
	UE_LOG(LogEIPlay, Display, TEXT("EI load: %d units restored, %d removed, %d dead, %d mismatches"),
		RestoredUnits, RestoredRemoved, RestoredDead, RestoreMismatches);
}

void AEIPlayGameMode::RestoreSavedActions(const UEISaveGame& Save, const TArray<int32>& SavedOf, const FDeployedPetRecords& DeployedPets,
	bool bRestorePartyActions)
{
	WaitingFights.Reset();
	const auto PetById = IndexRestoredPets(Units);
	// One index per load, not a roster walk per reference (AUD-9a236c8). A legacy save can still identify a same-map
	// pet by its authored spawn.
	const TMap<int32, AEIUnit*> BySpawn = EISavedSpawnIndex::Build(Units);
	// PAR-8ed5a32: a party reference is the member's saved row; the restore's SavedOf maps it to the live unit (a row
	// whose member was not deployed names nobody). The live index shifted wherever waiting roster records were written
	// before the mercenaries, or a saved member was absent.
	const auto Resolve = [this, &PetById, &BySpawn, &SavedOf](int32 PartyAt, int32 Spawn, const FGuid& Pet) -> AEIUnit*
	{
		if (Pet.IsValid()) return PetById.FindRef(Pet);
		if (PartyAt >= 0) return PartyUnitOfRow(PartyAt, SavedOf);
		return BySpawn.FindRef(Spawn);
	};
	const bool bResumeZoneActions = !bArrival && !Save.bRedeploy && Save.Zone == CurrentZone;
	// GitHub #261: leaving a zone removes the party's units from its world (StoreParty / RemoveObject), and each
	// object forgets them: the unit's action target and enemy (552670), the AI's motivations and references
	// (5d58d0) and its memory lists, the noticed list +0x44 among them (5cc020). The suspected point (+0x10..+0x1c)
	// and the alarm stay. A zone entered again has no noticed party unit and no attack on one.
	const auto Remembered = [this, &Resolve](int32 PartyAt, int32 Spawn, const FGuid& Pet) -> AEIUnit*
	{
		AEIUnit* Known = Resolve(PartyAt, Spawn, Pet);
		return bArrival && Known && Known->bPlayerUnit ? nullptr : Known;
	};
	const auto Resume = [this, &Resolve, &Remembered, bResumeZoneActions](AEIUnit* Unit, const FEISavedUnit& Record)
	{
		if (AEIUnitAI* AI = Unit ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr)
		{
			AEILever* Lever = bResumeZoneActions && Map && Record.PhaseZone == CurrentZone && Record.PhaseLeverNid >= 0
				? Map->FindLever(Record.PhaseLeverNid) : nullptr;
			AI->ResumeSavedAction(Record, Remembered(Record.AttackParty, Record.AttackSpawn, Record.AttackPet),
				Resolve(Record.PhaseBlowParty, Record.PhaseBlowSpawn, Record.PhaseBlowPet), Lever,
				Resolve(Record.PhaseCastBarParty, Record.PhaseCastBarSpawn, Record.PhaseCastBarPet));
			if (bResumeZoneActions) AI->ResumeSavedFearWalk(Record);
			for (int32 I = 0; I < Record.NoticedParty.Num() && I < Record.NoticedSpawn.Num(); ++I)
			{
				AI->RestoreNoticed(Remembered(Record.NoticedParty[I], Record.NoticedSpawn[I], I < Record.NoticedPet.Num() ? Record.NoticedPet[I] : FGuid()));
			}
			// PAR-fafc114: the calls for help and noises still on their way, in the zone they were made in.
			UEIHostilitySubsystem* Net = GetWorld()->GetSubsystem<UEIHostilitySubsystem>();
			const int32 Heard = FMath::Min(Record.HeardAt.Num(), Record.HeardTicks.Num());
			for (int32 I = 0; Net && bResumeZoneActions && I < Heard; ++I)
			{
				const int32 HeardParty = Record.HeardThreatParty.IsValidIndex(I) ? Record.HeardThreatParty[I] : -1;
				const int32 Spawn = Record.HeardThreatSpawn.IsValidIndex(I) ? Record.HeardThreatSpawn[I] : -1;
				const FGuid Pet = Record.HeardThreatPet.IsValidIndex(I) ? Record.HeardThreatPet[I] : FGuid();
				if (Record.HeardThreatGuest.IsValidIndex(I) && !Record.HeardThreatGuest[I].IsEmpty()) continue;  // below
				Net->RestoreSound(Unit, Record.HeardAt[I], Record.HeardTicks[I], Resolve(HeardParty, Spawn, Pet));
			}
			HoldWaitingFight(*Unit, Record, bResumeZoneActions);
		}
	};
	for (AEIUnit* Unit : Units)
	{
		if (Unit && (!Unit->bPlayerUnit || Unit->bPet) && Save.Units.IsValidIndex(Unit->SpawnIndex) && Save.Units[Unit->SpawnIndex].bPresent)
		{
			Resume(Unit, Save.Units[Unit->SpawnIndex]);
		}
	}
	for (int32 I = 0; bRestorePartyActions && I < Party.Num(); ++I)
	{
		if (SavedOf[I] >= 0) Resume(Party[I], Save.Party[SavedOf[I]]);
	}
	// Use the exact record that spawned each travelling pet, including legacy rows with no key.
	for (const auto& Pair : DeployedPets)
	{
		if (Pair.Key->bPet) Resume(Pair.Key, *Pair.Value);
	}
	ResumeWaitingFights();
}

namespace
{
bool NamesGuest(const FEISavedUnit& R)
{
	const auto Named = [](const FString& Key) { return !Key.IsEmpty(); };
	return Named(R.AttackGuest) || Named(R.PhaseBlowGuest) || Named(R.PhaseCastBarGuest)
		|| R.NoticedGuest.ContainsByPredicate(Named) || R.HeardThreatGuest.ContainsByPredicate(Named);
}
}

void AEIPlayGameMode::HoldWaitingFight(AEIUnit& Unit, const FEISavedUnit& Record, bool bZoneActions)
{
	// GitHub #261: a zone entered again has forgotten the players' heroes, a guest's as the host's.
	if (bArrival || !NamesGuest(Record)) return;
	FWaitingFight& Held = WaitingFights.AddDefaulted_GetRef();
	Held.Unit = &Unit;
	Held.Record = Record;
	if (Record.PhaseZone != CurrentZone)
	{
		Held.Record.PhaseBlowGuest.Reset();
		Held.Record.PhaseCastBarGuest.Reset();
	}
	if (!bZoneActions) Held.Record.HeardThreatGuest.Reset();
}

void AEIPlayGameMode::ResumeWaitingFights()
{
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	UEIHostilitySubsystem* Net = GetWorld()->GetSubsystem<UEIHostilitySubsystem>();
	for (int32 I = WaitingFights.Num() - 1; I >= 0; --I)
	{
		AEIUnit* Unit = WaitingFights[I].Unit.Get();
		AEIUnitAI* AI = Unit && Unit->IsAlive() ? Cast<AEIUnitAI>(Unit->GetController()) : nullptr;
		if (!AI)
		{
			WaitingFights.RemoveAt(I);
			continue;
		}
		FEISavedUnit& R = WaitingFights[I].Record;
		bool bOnWay = false;
		// The hero in place of its key, once its body stands here. A key a new hero of that name replaced is nobody's.
		const auto Take = [&](FString& Key) -> AEIUnit*
		{
			bOnWay = false;
			AEIUnit* Hero = Key.IsEmpty() ? nullptr : GuestHeroOfKey(Key, bOnWay);
			if (Hero || (Session && Session->SpellKeyReplaced(Key))) Key.Reset();
			return Hero;
		};
		for (FString& Key : R.NoticedGuest) AI->RestoreNoticed(Take(Key));
		// One that found another enemy while the hero was on its way keeps to it.
		if (AEIUnit* Hero = Take(R.AttackGuest); Hero && !AI->CurrentTarget()) AI->ResumeSavedAttack(R, Hero);
		if (AEIUnit* Hero = Take(R.PhaseBlowGuest)) AI->ResumeSavedBlow(R, Hero, nullptr);
		if (AEIUnit* Hero = Take(R.PhaseCastBarGuest)) AI->ResumeSavedBlow(R, nullptr, Hero);
		for (int32 J = 0; J < R.HeardThreatGuest.Num(); ++J)
		{
			FString& Key = R.HeardThreatGuest[J];
			if (Key.IsEmpty()) continue;
			AEIUnit* Hero = Take(Key);
			if (!Hero && bOnWay) continue;
			Key.Reset();  // a call against a player who is not here is heard all the same, as a call against nobody
			if (Net && R.HeardAt.IsValidIndex(J) && R.HeardTicks.IsValidIndex(J)) Net->RestoreSound(Unit, R.HeardAt[J], R.HeardTicks[J], Hero);
		}
		if (!NamesGuest(R)) WaitingFights.RemoveAt(I);
	}
}

void AEIPlayGameMode::KeepWaitingFight(const AEIUnit& Unit, FEISavedUnit& Out) const
{
	const FWaitingFight* Held = WaitingFights.FindByPredicate([&Unit](const FWaitingFight& W) { return W.Unit.Get() == &Unit; });
	if (!Held) return;
	const FEISavedUnit& R = Held->Record;
	if (!R.AttackGuest.IsEmpty() && Out.AttackGuest.IsEmpty() && Out.AttackParty < 0 && Out.AttackSpawn < 0 && !Out.AttackPet.IsValid())
	{
		Out.AttackGuest = R.AttackGuest;
		Out.bPhaseAttackOrder = R.bPhaseAttackOrder;
		Out.PhaseAttackAim = R.PhaseAttackAim;
		Out.bPhaseAttackRun = R.bPhaseAttackRun;
	}
	if (!R.PhaseBlowGuest.IsEmpty() && Out.PhaseBlowIn < 0.0f)
	{
		Out.PhaseBlowGuest = R.PhaseBlowGuest;
		Out.PhaseBlowIn = R.PhaseBlowIn;
		Out.PhaseBlowReach2 = R.PhaseBlowReach2;
		Out.bPhaseBlowLands = R.bPhaseBlowLands;
		Out.bPhaseBlowBackstab = R.bPhaseBlowBackstab;
		Out.PhaseBlowAim = R.PhaseBlowAim;
		Out.PhaseBlowRawDamage = R.PhaseBlowRawDamage;
		Out.PhaseBlowDamageTypes = R.PhaseBlowDamageTypes;
		Out.PhaseBlowBackstabFactor = R.PhaseBlowBackstabFactor;
		Out.bPhaseBlowRanged = R.bPhaseBlowRanged;
		Out.bPhaseBlowAllLocations = R.bPhaseBlowAllLocations;
	}
	if (!R.PhaseCastBarGuest.IsEmpty() && Out.PhaseCastBarLeft <= 0.0f)
	{
		Out.PhaseCastBarGuest = R.PhaseCastBarGuest;
		Out.PhaseCastBarLeft = R.PhaseCastBarLeft;
	}
	for (const FString& Key : R.NoticedGuest)
	{
		if (Key.IsEmpty()) continue;
		Out.NoticedParty.Add(-1);
		Out.NoticedSpawn.Add(-1);
		Out.NoticedPet.AddDefaulted();
		Out.NoticedGuest.Add(Key);
	}
	for (int32 J = 0; J < R.HeardThreatGuest.Num(); ++J)
	{
		if (R.HeardThreatGuest[J].IsEmpty() || !R.HeardAt.IsValidIndex(J) || !R.HeardTicks.IsValidIndex(J)) continue;
		Out.HeardAt.Add(R.HeardAt[J]);
		Out.HeardTicks.Add(R.HeardTicks[J]);
		Out.HeardThreatParty.Add(-1);
		Out.HeardThreatSpawn.Add(-1);
		Out.HeardThreatPet.AddDefaulted();
		Out.HeardThreatGuest.Add(R.HeardThreatGuest[J]);
	}
}

void AEIPlayGameMode::SortPartyLike(const UEISaveGame& Save, TArray<int32>* OutSaved)
{
	TArray<TObjectPtr<AEIUnit>> Left = Party, Sorted;
	TArray<int32> Saved;
	for (int32 SI = 0; SI < Save.Party.Num(); ++SI)
	{
		const FEISavedUnit& S = Save.Party[SI];
		const int32 K = Left.IndexOfByPredicate([&S](const AEIUnit* U)
		{
			return U && (S.Merc >= 0 ? U->MercNumber == S.Merc
				: S.bRoster ? U->bRosterUnit && U->MobName.Equals(S.MobName, ESearchCase::IgnoreCase)
				: !S.bPetRecord && U->MercNumber < 0 && !U->bRosterUnit);
		});
		if (K != INDEX_NONE)
		{
			Sorted.Add(Left[K]);
			Saved.Add(SI);
			Left.RemoveAt(K);
		}
	}
	Sorted.Append(Left);
	Saved.SetNum(Sorted.Num());  // the units without a record: -1
	for (int32 I = Saved.Num() - Left.Num(); I < Saved.Num(); ++I)
	{
		Saved[I] = -1;
	}
	Party = Sorted;
	if (OutSaved)
	{
		*OutSaved = MoveTemp(Saved);
	}
}

int32 AEIPlayGameMode::SpellRef(const AEIUnit* U) const
{
	if (!U)
	{
		return -1;
	}
	const int32 P = Party.IndexOfByKey(U);
	if (P != INDEX_NONE) return -2 - P;
	if (U->SpawnIndex >= 0) return U->SpawnIndex;
	// CL-988: a menu session's guest hero is in neither list; it was saved as nobody.
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	const int64 Player = Session ? Session->SpellOwnerOf(*this, U) : -1;
	return Player > 0 && Player < 1000000 ? GuestSpellRef - int32(Player) : -1;
}

FString AEIPlayGameMode::SpellPartyKey(const AEIUnit* U)
{
	if (!U || U->bPet) return FString();  // pets go by their PetId
	if (U->MercNumber >= 0) return FString::Printf(TEXT("merc:%d"), U->MercNumber);
	const FString Name = (U->MobName.IsEmpty() ? U->DisplayName : U->MobName).TrimStartAndEnd().ToLower();
	return Name.IsEmpty() ? FString() : TEXT("hero:") + Name;
}

void AEIPlayGameMode::KeySpellParty(TArray<FEISavedSpell>& Rows) const
{
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	const auto KeyOf = [&](int32& Ref) -> FString
	{
		if (Ref > GuestSpellRef) return Ref <= -2 ? SpellPartyKey(UnitOfRef(Ref)) : FString();
		// The owner number is a seat of this session: the save keeps the key alone, and an older build reads nobody.
		const FString Key = Session ? Session->SpellKeyOf(GuestSpellRef - Ref) : FString();
		Ref = -1;
		return Key;
	};
	for (FEISavedSpell& S : Rows)
	{
		S.CasterParty = KeyOf(S.Caster);
		S.TargetParty = KeyOf(S.Target);
	}
}

TArray<FEISavedSpell> AEIPlayGameMode::SpellRowsForParty(const TArray<FEISavedSpell>& Rows)
{
	// The party unit with this key, unless two share it (then nobody: never a guess).
	const auto Find = [this](const FString& Key) -> const AEIUnit*
	{
		const AEIUnit* Found = nullptr;
		for (const TObjectPtr<AEIUnit>& U : Party)
		{
			if (U && SpellPartyKey(U) == Key)
			{
				if (Found) return nullptr;
				Found = U;
			}
		}
		return Found;
	};
	const ei::Database* Db = UEIGameDataSubsystem::Db(this);
	struct FRow
	{
		FEISavedSpell S;
		bool bNoCaster = false, bNoTarget = false;  // a guest's hero not standing here
		bool bComing = false;                       // whose player is here: its body is on its way
		bool Waits() const { return bNoCaster || bNoTarget; }
	};
	TArray<FEISavedSpell> Out;
	Out.Reserve(Rows.Num());
	for (int32 I = 0; I < Rows.Num();)
	{
		// A Lua cast (kind 8) and the rows it owns are one spell.
		int32 End = I + 1;
		while (Rows[I].Kind == 8 && End < Rows.Num() && Rows[End].Kind > 8 && Rows[End].Kind <= 17 && Rows[End].LuaCast == Rows[I].LuaCast) ++End;
		TArray<FRow> Spell;
		for (; I < End; ++I)
		{
			FRow Row;
			Row.S = Rows[I];
			bool bHere = true;
			const auto Repoint = [&](int32& Ref, const FString& Key, bool& bMissing)
			{
				if (Key.StartsWith(UEICoopSessionSubsystem::SpellKeyPrefix))
				{
					bool bOnWay = false;
					const AEIUnit* Hero = GuestHeroOfKey(Key, bOnWay);
					Ref = SpellRef(Hero);
					bMissing = !Hero;
					Row.bComing |= bOnWay;
					return;
				}
				if (Ref > -2 || Key.IsEmpty()) return;
				const AEIUnit* U = Find(Key);
				if (U) Ref = SpellRef(U);
				else bHere = false;  // the actor who cast it, or was its target, left the party
			};
			Repoint(Row.S.Caster, Row.S.CasterParty, Row.bNoCaster);
			Repoint(Row.S.Target, Row.S.TargetParty, Row.bNoTarget);
			if (bHere) Spell.Add(MoveTemp(Row));
		}
		if (Spell.IsEmpty()) continue;
		const FRow& Head = Spell[0];
		if (Head.S.Kind != 8)
		{
			for (FRow& Row : Spell)
			{
				// A guest that is here gets its spells with its body. An absent one's fire, wall or missile burns on
				// without it (spells.gd restore_lasting, a caster that does not resolve); what only its body can cast
				// or receive waits with that body (CheckpointBodies).
				const int32 Kind = Row.S.Kind;
				const bool bOnBody = Kind == 3 || Kind == 7 || (Kind == 2 && Row.bNoTarget)
					|| (Kind == 5 && !(Db && ei::spells::parse(*Db, TCHAR_TO_UTF8(*Row.S.Spell)).code == "fireworks"));
				(Row.Waits() && (Row.bComing || bOnBody) ? WaitingSpells : Out).Add(MoveTemp(Row.S));
			}
			continue;
		}
		// An effect on a unit standing here runs on now: its share of that unit's maxima is the cast's to take back.
		const bool bOthers = Spell.ContainsByPredicate([](const FRow& R) { return R.S.Kind == 10 && !R.bNoTarget; });
		// A caster on its way brings the cast with it, whoever stands here already (CL-992: it ran on as nobody's).
		if (Head.Waits() && (Head.bComing || !bOthers))
		{
			for (FRow& Row : Spell) WaitingSpells.Add(MoveTemp(Row.S));
			continue;
		}
		// The cast runs on; the guest hero's own effects wait under an ended copy of it.
		FEISavedSpell Ended = Head.S;
		Ended.bHit = true;
		Ended.Counter = 0;
		bool bKept = false;
		for (FRow& Row : Spell)
		{
			const bool bWait = Row.S.Kind == 10 && Row.bNoTarget;
			if (bWait && !bKept) WaitingSpells.Add(Ended);
			bKept |= bWait;
			(bWait ? WaitingSpells : Out).Add(MoveTemp(Row.S));
		}
	}
	return Out;
}

AEIUnit* AEIPlayGameMode::UnitOfRef(int32 Ref) const
{
	if (Ref <= GuestSpellRef)
	{
		const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
		return Session ? Session->SpellHeroOf(*this, GuestSpellRef - Ref) : nullptr;
	}
	if (Ref <= -2)
	{
		return Party.IsValidIndex(-2 - Ref) ? Party[-2 - Ref].Get() : nullptr;
	}
	for (AEIUnit* U : Units)
	{
		if (U && Ref >= 0 && U->SpawnIndex == Ref)
		{
			return U;
		}
	}
	return nullptr;
}

FString AEIPlayGameMode::GuestKeyOf(const AEIUnit* U) const
{
	const UEICoopSessionSubsystem* Session = U ? UEICoopSessionSubsystem::Get(this) : nullptr;
	return Session ? Session->SpellKeyOf(Session->SpellOwnerOf(*this, U)) : FString();
}

AEIUnit* AEIPlayGameMode::GuestHeroOfKey(const FString& Key, bool& bOnWay) const
{
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	AEIUnit* Hero = Session ? Session->SpellHeroOf(*this, Session->SpellKeyOwner(Key)) : nullptr;
	bOnWay = !Hero && Session && Session->SpellHeroComes(*this, Key);
	return Hero;
}

void AEIPlayGameMode::ResumeWaitingShots()
{
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	AEIMissile::ResumeWaiting(GetWorld(), [this](const FString& Key, bool& bOnWay) { return GuestHeroOfKey(Key, bOnWay); },
		[Session](const FString& Key) { return Session && Session->SpellKeyReplaced(Key); });
}

void AEIPlayGameMode::ResumeWaitingSpells()
{
	ResumeWaitingFights();
	ResumeWaitingShots();  // before the spells, as a load restores them
	UEISpellSubsystem* SpellSystem = WaitingSpells.IsEmpty() ? nullptr : UEISpellSubsystem::Get(this);
	if (!SpellSystem) return;
	const TArray<FEISavedSpell> Held = MoveTemp(WaitingSpells);
	WaitingSpells.Reset();  // SpellRowsForParty keeps back what still waits for another guest
	const auto PetById = IndexRestoredPets(Units);
	TArray<FEISavedSpell> Run = SpellRowsForParty(Held);
	SpellSystem->RestoreRunning(Run, [this](int32 Ref) { return UnitOfRef(Ref); },
		[&PetById](const FGuid& Id) { return PetById.FindRef(Id); }, true);
	UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	if (!Session) return;
	// What only a replaced hero's body could cast or receive is not the new hero's of that name.
	WaitingSpells.RemoveAll([Session](const FEISavedSpell& S) { return Session->SpellKeyReplaced(S.CasterParty) || Session->SpellKeyReplaced(S.TargetParty); });
	TArray<const AEIUnit*> Seen;
	for (FEISavedSpell& S : Run)
		for (int32* Ref : {&S.Caster, &S.Target})
		{
			const AEIUnit* Unit = UnitOfRef(*Ref);
			*Ref = Unit ? Seen.AddUnique(Unit) : INDEX_NONE;
		}
	Session->ShowResumedSpells(GetWorld(), Run, Seen);
}

bool AEIPlayGameMode::ScriptEffectWaits(int64 Player) const
{
	const UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this);
	return Session && Player > 0 && WaitingSpells.ContainsByPredicate([&](const FEISavedSpell& S)
		{ return S.Kind == 10 && S.Counter == 0 && Session->SpellKeyOwner(S.TargetParty) == Player; });
}

void AEIPlayGameMode::FinishPartyEntry()
{
	EIMods::CompanionExperience(this, "entry");
	// Revisit simulation runs with the party absent before the VM's first step.
	if (bArrival)
	{
		RunAbsence();
		// game.exe restarts a revisited zone's script after the catch-up instead of resuming it (EnterZone 0x57a060;
		// GH-330, CL-736): one-shot entry checks decide again from the campaign's progress elsewhere (owner, Q-183:
		// the decompile reading stands). An explicit load keeps resuming; -EIZoneResume keeps the old resume for
		// comparison runs. gz1g goes on from its saved script: only the remake's start_zones travel revisits it,
		// and its WorldScript would close the gz1g -> gz2g -> gz3g edges again (session.gd _start_zone_revisit).
		if (bRevisit && !CurrentZone.Equals(TEXT("gz1g"), ESearchCase::IgnoreCase) && !FParse::Param(FCommandLine::Get(), TEXT("EIZoneResume")))
		{
			if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
			{
				Script->RestartZoneScripts();
				UE_LOG(LogEIPlay, Display, TEXT("EI revisit %s: zone scripts restarted"), *CurrentZone);
			}
		}
	}
	// The Grid is ready and absence has restored its unit stamps. Place the
	// entrance party before the VM, co-op world publication and first autosave.
	if (EINavQuery::UsesGrid(this))
	{
		SettleParty(nullptr);
	}
}

void AEIPlayGameMode::SettleParty(UNavigationSystemV1* Nav)
{
	// _deploy_parties moves each entrance slot to nearby walkable ground.
	// Explicit saves and island returns use saved coordinates.
	const UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if ((LoadedSave && !bArrival) ||
		(bArrival && Campaign && Campaign->bArrivalResume && !Campaign->ArrivalResume.Poses.IsEmpty()))
	{
		return;
	}
	UEIGridNav* Grid = EINavQuery::UsesGrid(this) ? UEIGridNav::Get(this) : nullptr;
	// Grid already settled at entry. The delayed diagnostic is for Recast tiles.
	if (Grid ? Nav || !Grid->IsBuilt() : !Nav || !Nav->GetDefaultNavDataInstance())
	{
		return;
	}
	// The deployed pets took entrance slots too (_deploy_parties: nearest_walkable for each; Port audit AUD-0682dd4:
	// an arriving pet kept a slot that only sampled the terrain height).
	TArray<AEIUnit*> Settle(Party);
	for (AEIUnit* U : Units)
	{
		if (U && U->bPet && !Settle.Contains(U)) Settle.Add(U);
	}
	for (AEIUnit* U : Settle)
	{
		if (!U || !U->IsAlive() || U->SpawnIndex >= 0)
		{
			continue;
		}
		const AAIController* AI = Cast<AAIController>(U->GetController());
		if (!Grid && !AI)
		{
			continue;
		}
		FVector Spot;
		const FVector Feet = U->GetNavAgentLocation();
		if (EINavQuery::Project(this, U, Feet, 0.0f, Spot, FVector(50.0f, 50.0f, 250.0f), AI))
		{
			continue;
		}
		const float R = ei::play::DeploySettleRadius * 100.0f;
		if (EINavQuery::Project(this, U, Feet, ei::play::DeploySettleRadius, Spot, FVector(R, R, 400.0f), AI))
		{
			const float Half = U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
			if (!U->TeleportTo(Spot + FVector(0.0f, 0.0f, Half + 2.0f), U->GetActorRotation(), false, true))
			{
				continue;
			}
			const FVector At = U->GetActorLocation();
			U->SetLogicSpot(At);
			U->NoteLogicDrawn(At);
			if (Grid) Grid->SyncPlacedUnit(U);
			++PartySettled;
			PartySettledCm = FMath::Max(PartySettledCm, float(FVector::Dist2D(Feet, Spot)));
		}
	}
}
