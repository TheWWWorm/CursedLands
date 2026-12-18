// AEIPlayGameMode::StartPlay: the zone's world, party and saved state at its start.
#include "EIPlayGameMode.h"
#include "EIConsoleSubsystem.h"
#include "EIPlayGameModeInternal.h"
#include "EIFormats_savedlayout.h"
#include "EISideQuests.h"

FEITravelClock& TravelClock()
{
	static FEITravelClock Clock;
	return Clock;
}
namespace
{
void HookTravelClock()
{
	static bool bHooked = false;
	if (bHooked) return;
	bHooked = true;
	FCoreUObjectDelegates::PreLoadMap.AddLambda([](const FString&)
	{
		FEITravelClock& Clock = TravelClock();
		Clock.Departed = FPlatformTime::Seconds();
		Clock.GcMs = 0.0;
	});
	FCoreUObjectDelegates::GetPreGarbageCollectDelegate().AddLambda([] { TravelClock().GcStarted = FPlatformTime::Seconds(); });
	FCoreUObjectDelegates::GetPostGarbageCollect().AddLambda([]
	{
		FEITravelClock& Clock = TravelClock();
		if (Clock.GcStarted > 0.0) Clock.GcMs += (FPlatformTime::Seconds() - Clock.GcStarted) * 1000.0;
		Clock.GcStarted = 0.0;
	});
}
}

void AEIPlayGameMode::StartPlay()
{
	HookTravelClock();
	{
		FEITravelClock& Clock = TravelClock();
		Clock.ToStartMs = Clock.Departed > 0.0 ? (FPlatformTime::Seconds() - Clock.Departed) * 1000.0 : -1.0;
		Clock.ArrivalGcMs = Clock.Departed > 0.0 ? Clock.GcMs : 0.0;
		Clock.Departed = 0.0;
	}
	EIGameplayCheck::BeforeStartPlay();
	// CL-171: nothing outside the party is listed until the fog's first pass over the placed party.
	if (UEIUnitFogSubsystem* Fog = UEIUnitFogSubsystem::Get(this)) Fog->AwaitFirstPass();
	const TCHAR* Cmd = FCommandLine::Get();
	FString Root, MapName = TEXT("zone1"), MobName;
	if (!FParse::Value(Cmd, TEXT("EIRoot="), Root))
	{
		Root = UEIGameDataSubsystem::DefaultRoot();
	}
	const bool bMapOverride = FParse::Value(Cmd, TEXT("EIMap="), MapName);
	const bool bMobOverride = FParse::Value(Cmd, TEXT("EIMob="), MobName);
	if (!bMobOverride)
	{
		MobName = MapName;
	}
	FParse::Value(Cmd, TEXT("EIPlayLog="), PlayLog);
	FParse::Value(Cmd, TEXT("EIPlaySeconds="), PlaySeconds);
	bFightSmoke = FParse::Param(Cmd, TEXT("EIPlayFight"));
	bSaveSmoke = FParse::Param(Cmd, TEXT("EIPlaySave"));
	FParse::Value(Cmd, TEXT("EIPlayGait="), SmokeGait);
	bGaitFlipSmoke = FParse::Param(Cmd, TEXT("EIPlayGaitFlip"));
	FParse::Value(Cmd, TEXT("EIPlayWound="), SmokeWound);
	FParse::Value(Cmd, TEXT("EIPlayLimp="), SmokeLimp);
	bBackstabSmoke = FParse::Param(Cmd, TEXT("EIPlayBackstab"));
	bNoiseSmoke = FParse::Param(Cmd, TEXT("EIPlayNoise"));
	FParse::Value(Cmd, TEXT("EIPlayTargetTrace="), TargetTraceId);
	bCorpseSmoke = FParse::Param(Cmd, TEXT("EIPlayCorpse"));
	FParse::Value(Cmd, TEXT("EIPlayAlarm="), SmokeAlarm);
	FString LeverMode;
	bLeverSmoke = FParse::Param(Cmd, TEXT("EIPlayLever")) || FParse::Value(Cmd, TEXT("EIPlayLever="), LeverMode);
	bLeverUse = LeverMode.Equals(TEXT("use"), ESearchCase::IgnoreCase);
	FParse::Value(Cmd, TEXT("EIPlayScript="), SmokeScript);
	bWalkTimestamps = FParse::Param(Cmd, TEXT("EIPlayWalkTimestamps"));
	FParse::Value(Cmd, TEXT("EIPlayGameOver="), SmokeGameOver);
	FParse::Value(Cmd, TEXT("EIPlayBriefingDone="), SmokeBriefingDone, false);  // a comma-separated list
	FParse::Value(Cmd, TEXT("EIPlayWaterProbe="), SmokeWaterProbe, false);
	FParse::Value(Cmd, TEXT("EIPlayMovie="), SmokeMovie);
	bJournalSmoke = FParse::Param(Cmd, TEXT("EIPlayJournal"));
	// -EIPlayJournalScroll=<lines>: scrolls the open journal at 75 % (a -journal-scroll.png follows).
	bJournalSmoke |= FParse::Value(Cmd, TEXT("EIPlayJournalScroll="), SmokeJournalScroll);
	// -EIPlayDial: clicks the clock's accelerated sector at 40 % and the move
	// dial's crawl sector at 50 % (the hero selected), a -dials.png at 55 %.
	bDialSmoke = FParse::Param(Cmd, TEXT("EIPlayDial"));
	// From 60 % it presses Space, KP_MINUS, Space, KP_MINUS, KP_PLUS, TAB, TAB
	// through the player's input, so the mode also ticks while paused.
	SetTickableWhenPaused(bDialSmoke);
	// -EIPlayFaces: clicks the last face at 40 % (select), double clicks the
	// first at 50 % (the camera follows), a -faces.png at 55 %.
	bFacesSmoke = FParse::Param(Cmd, TEXT("EIPlayFaces"));
	bWeaponsSmoke = FParse::Param(Cmd, TEXT("EIPlayWeapons"));
	bBeltSmoke = FParse::Param(Cmd, TEXT("EIPlayBelt"));
	bLogSmoke = FParse::Param(Cmd, TEXT("EIPlayMessageLog"));
	bTrophySmoke = FParse::Param(Cmd, TEXT("EIPlayTrophies"));
	bTurnEaseSmoke = FParse::Param(Cmd, TEXT("EIPlayTurnEase"));
	bMinimapSmoke = FParse::Param(Cmd, TEXT("EIPlayMinimap"));
	FString SpellType;
	if (FParse::Value(Cmd, TEXT("EIPlaySpell="), SpellType))
	{
		SmokeSpell = FCString::Strtoi(*SpellType, nullptr, SpellType.StartsWith(TEXT("0x")) ? 16 : 10);
	}
	// -EIPlayBolt: a spell lightning bolt (param 1, its end glow) from the hero's cast point.
	bSmokeBolt = FParse::Param(Cmd, TEXT("EIPlayBolt"));
	bSmokeWall = FParse::Param(Cmd, TEXT("EIPlayFireWall"));
	bSmokeWisp = FParse::Param(Cmd, TEXT("EIPlayWisp"));
	if (bSmokeBolt && SmokeSpell <= 0)
	{
		SmokeSpell = -1;
	}
	bNpcFollowRequested = FParse::Value(Cmd, TEXT("EIPlayFollowUnitId="), SmokeNpcFollowText);
	FParse::Value(Cmd, TEXT("EIPlayCameraDistance="), SmokeCameraDistance);
	FParse::Value(Cmd, TEXT("EIPlayCameraTilt="), SmokeCameraTilt);
	{
		FString MoveTo;
		FString X, Y;
		if (FParse::Value(Cmd, TEXT("EIPlayMoveTo="), MoveTo, false) && MoveTo.Split(TEXT(","), &X, &Y))
		{
			bSmokeMoveTo = true;
			SmokeMoveTo = FVector2D(FCString::Atof(*X), FCString::Atof(*Y));
		}
	}
	FParse::Value(Cmd, TEXT("EIPlayLookUp="), SmokeLookUp);
	FParse::Value(Cmd, TEXT("EIPlayFocusFx="), SmokeFocusFx);
	bSmokeFocusWater = FParse::Param(Cmd, TEXT("EIPlayFocusWater"));
	bFocusFeet = FParse::Param(Cmd, TEXT("EIPlayFocusFeet"));
	FParse::Value(Cmd, TEXT("EIPlayFaceYaw="), FaceYaw);
	bBloodSmoke = FParse::Param(Cmd, TEXT("EIPlayBlood"));
	bOrdered |= bBloodSmoke;  // the hero stays where the marks fall
	bOrdered |= FParse::Param(Cmd, TEXT("EIPlayStill"));  // -EIPlayStill: no move order (like-for-like screenshots)
	FParse::Value(Cmd, TEXT("EIPlayFear="), SmokeFear);
	FParse::Value(Cmd, TEXT("EIPlaySteal="), SmokeSteals);
	FParse::Value(Cmd, TEXT("EIPlayStealValue="), SmokeStealValue);
	// ?EILoad=<slot>: a load reopened the level; the save names the zone.
	bAutosave = EIOptions::Get("autosave") != 0 && !FParse::Param(FCommandLine::Get(), TEXT("EINoAutosave"));  // option autosave
	const FString LoadSlot = UGameplayStatics::ParseOption(OptionsString, TEXT("EILoad"));
	bool bCreditedOpening = false;
	// Detect the selected data before choosing a save namespace or restoring
	// any same-named zone; native saves previously belonged to base only.
	UEIGameDataSubsystem* ProfileData = UEIGameDataSubsystem::Get(this);
	FString ProfileError;
	if (ProfileData) ProfileData->EnsureOpen(Root, ProfileError);
 if(ProfileData&&ProfileData->IsOpen())EIRulesProfiles::Bind(this,ProfileData->CampaignId());
 if(GetWorld()->GetNetMode()!=NM_Standalone)EIRulesProfiles::EndRun();
	// combat.gd: a network game (a listen server, or a session from the Multiplayer screen) plays at Normal; the
	// campaign keeps its own setting for its saves (Port audit AUD-62cb36b).
	EISetNetworkDifficulty(GetWorld()->GetNetMode() != NM_Standalone || EICoopSessionIdentity::MenuSession());
	// ?EIDifficulty=<0|1>: the main menu's Game setup for a new campaign.
	if (const FString Difficulty = UGameplayStatics::ParseOption(OptionsString, TEXT("EIDifficulty")); !Difficulty.IsEmpty())
	{
		EISetDifficultyLevel(FCString::Atoi(*Difficulty));
	}
	if (auto* Lmp = UEILmpSubsystem::Get(this); Lmp && LoadSlot.IsEmpty())
	{
		LoadedSave = Lmp->TakePrivateBaseSnapshot();
		if (LoadedSave)
		{
			MapName = LoadedSave->Map;
			MobName = LoadedSave->Mob;
		}
	}
	if (!LoadSlot.IsEmpty())
	{
		// The save the menu's Readable check decoded, when the file is unchanged (load audit LDP).
		LoadedSave = EISaves::TakeDecoded(LoadSlot);
		if (auto* Console = UEIConsoleSubsystem::Get(this)) Console->FinishTextureReload(LoadSlot);
		if (LoadedSave && ProfileData && ProfileData->IsOpen() && LoadedSave->CampaignId != ProfileData->CampaignId())
		{
			UE_LOG(LogEIPlay, Warning, TEXT("EI save campaign mismatch: %s != %s"), *LoadedSave->CampaignId, *ProfileData->CampaignId());
			LoadedSave = nullptr;
			Super::StartPlay();
			UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EISaveCampaignMismatch=1"));
			return;
		}
		if (LoadedSave && UEISaveGame::Readable(LoadedSave->Version) && !LoadedSave->Map.IsEmpty())
		{
            if(!EIScriptIdentity::ValidateArchive(*LoadedSave)) {
                LoadedSave=nullptr;Super::StartPlay();
                UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=menu?EIScriptIdentityMismatch=1"));return;
            }
            // A discarded/unsupported native archive must never replace active rules.
            if(GetWorld()->GetNetMode()==NM_Standalone && !EIRulesProfiles::RestoreReadableSave(*LoadedSave,ProfileError)) {
                LoadedSave=nullptr;Super::StartPlay();
                UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=menu?EIRulesProfileMismatch=1"));return;
            }
			// A co-op export can open on a zone the host already left. Compose
			// its credited scene before map, added MOB and script restoration.
			if (!EICoopGuest::RestoreOpeningZone(*LoadedSave, &bCreditedOpening))
			{
				UE_LOG(LogEIPlay, Warning, TEXT("EI save %s has an incompatible credited opening zone"), *LoadSlot);
				LoadedSave = nullptr;
				if (auto* Cover = UEILoadingScreen::Get(this)) Cover->AbortForRecovery(GetWorld());
				Super::StartPlay();
				UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EISaveUnreadable=1"));
				return;
			}
			MapName = LoadedSave->Map;
			MobName = LoadedSave->Mob;
		}
		else
		{
			// Never fall through to a new campaign (and its autosave over the old one).
			UE_LOG(LogEIPlay, Warning, TEXT("EI save %s could not be read"), *LoadSlot);
			LoadedSave = nullptr;
			Super::StartPlay();
			UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EISaveUnreadable=1"));
			return;
		}
	}
    if(GetWorld()->GetNetMode()==NM_Standalone && !EIRulesProfiles::Running()) {
        auto Draft=EIRulesProfiles::PreferenceRules();
        const FString Chosen=UGameplayStatics::ParseOption(OptionsString,TEXT("EIDifficulty"));if(!Chosen.IsEmpty())Draft["difficulty"]=FCString::Atoi(*Chosen);
        if(!EIRulesProfiles::BeginRun(Draft,ProfileError)){Super::StartPlay();UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=menu?EIRulesProfileMismatch=1"));return;}
    }
	if (UEICampaignSubsystem* State = UEICampaignSubsystem::Get(this); State && ProfileData && ProfileData->IsOpen())
		State->SelectCampaign(ProfileData->CampaignId());
	// ?EITravel: LeaveToZone reopened the level; the campaign holds the trip.
	// The target's map (zone 6's frozen variant by the carried variable), the
	// zone as it was left when it was visited before, the trip's party,
	// purse, variables and clock over it.
	UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(this);
	if (LoadedSave && Campaign)
	{
		Campaign->RestoreZones(LoadedSave->Zones);
		Campaign->RestoreIslands(LoadedSave->IslandReturns);
		Campaign->SideQuests = LoadedSave->SideQuests;
		// Smoke runs: -EISideQuestsOnLoad=<id>:<state>[,...] changes the loaded campaign's quests, as one taken since
		// the zone was stored (CL-324).
		FString OnLoad;
		if (FParse::Value(FCommandLine::Get(), TEXT("EISideQuestsOnLoad="), OnLoad, false))
		{
			TArray<FString> Pairs;
			OnLoad.ParseIntoArray(Pairs, TEXT(","), true);
			for (const FString& Pair : Pairs)
				if (FString Id, State; Pair.Split(TEXT(":"), &Id, &State)) Campaign->SideQuests.Add(Id.ToLower(), State.ToLower());
		}
		// CoopProgress.before_load: the save's guests back to its moment (a host's load only).
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this)) Session->RestoreGuestCheckpoints(*LoadedSave);
		CurrentZone = LoadedSave->Zone;
		// Session.restore_play_clock: the speed and pause the save was made at (a co-op game's with the shared clock on).
		EIRestoreSavedClock(*this, *Campaign, *LoadedSave);
		EIRestoreSavedExit(*this, *LoadedSave);
	}
	else if (Campaign && UGameplayStatics::ParseOption(OptionsString, TEXT("EITravel")).IsEmpty())
	{
		// A new campaign (no save, no trip): no side quest taken. Smoke runs
		// may seed states: -EISideQuests=<id>:<state>[,...].
		Campaign->SideQuests.Reset();
		FString Seed;
		if (FParse::Value(FCommandLine::Get(), TEXT("EISideQuests="), Seed, false))
		{
			TArray<FString> Pairs;
			Seed.ParseIntoArray(Pairs, TEXT(","), true);
			for (const FString& P : Pairs)
			{
				FString Id, State;
				if (P.Split(TEXT(":"), &Id, &State))
				{
					Campaign->SideQuests.Add(Id.ToLower(), State.ToLower());
				}
			}
		}
	}
	UEISaveGame* Trip = nullptr;
	FString TripTo;
	if (!UGameplayStatics::ParseOption(OptionsString, TEXT("EITravel")).IsEmpty() && Campaign
		&& Campaign->TakeTravel(ArrivedFrom, TripTo, ArrivalEntrance, Trip))
	{
		FString OpenError;
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
		{
			Data->EnsureOpen(Root, OpenError);
		}
		const ei::daylight::Zone Target = TravelZoneRecord(this, TripTo);
		ArrivalMapAndMob(Target, *Trip, MapName, MobName);
		bRevisit = Campaign->HasZone(TripTo);
		UEISaveGame* Arrive = bRevisit ? Campaign->StoredZone(TripTo) : nullptr;
		// Session._simulate_absence: the hours since the party left this zone. game.exe's EnterZone (0x57a060) runs the
		// catch-up for every revisited zone, villages included: only the entrance is tested before it, the zone kind
		// after (PAR-d33e0f5; Godot ran it for game zones only).
		if (float ProbeHours = 0.0f; Arrive && FParse::Value(FCommandLine::Get(), TEXT("EIAbsenceHours="), ProbeHours))
		{
			Trip->GameHours += ProbeHours;  // CampaignState.advance_hours, for the comparison with the remake
		}
		AbsenceSteps = Arrive && ei::daylight::hasDeploy(Target, ArrivalEntrance) ? ei::script::absenceSteps(Trip->GameHours, Arrive->GameHours) : 0;
		Arrive = Arrive ? Arrive : NewObject<UEISaveGame>(this);
		Arrive->CampaignId = Trip->CampaignId;
		Arrive->RulesSnapshot = Trip->RulesSnapshot;
		Arrive->CampaignRoot = Trip->CampaignRoot;
		Arrive->Map = MapName;
		Arrive->Mob = MobName;
		Arrive->Zone = TripTo;
		Arrive->Money = Trip->Money;
		Arrive->Bag = Trip->Bag;
		// Both lists run from entering a zone to leaving it (GitHub #194): a revisit's stored state does not bring
		// its old ones back.
		Arrive->LogLines.Reset();
		Arrive->LogColors.Reset();
		Arrive->TrophyIds.Reset();
		Arrive->TrophyCounts.Reset();
		Arrive->Shops = Trip->Shops;
		Arrive->ScriptVars = Trip->ScriptVars;
		Arrive->CompletedJournalQuests = Trip->CompletedJournalQuests;
		Arrive->LastQuest = Trip->LastQuest;
		// The recorded QStart/QObj* objectives are the zone's own script state (vm.gd qobjs, saved in z.vm): a
		// revisit keeps the ones it was left with, a new zone has none. Carrying the departing zone's list let the
		// destination test them against its own world, where a QObjKillGroup's group is empty (GitHub #205).
		// Session._enter_zone: the hour comes from the elapsed clock, even on a
		// revisit; a zone's FixWorldTime stays behind.
		Arrive->WorldHour = ei::script::arrivalHour(Trip->GameHours, Trip->WorldHour);
		ArrivalHourSet = Arrive->WorldHour;
		Arrive->GameHours = Trip->GameHours;
		Arrive->Party = Trip->Party;
		Arrive->CurrentParty = Trip->CurrentParty;
		Arrive->Parties = Trip->Parties;
		Arrive->bQuestBags = Trip->bQuestBags;
		Arrive->QuestParty = Trip->QuestParty;
		Arrive->PartyQuestItems = Trip->PartyQuestItems;
		Arrive->bQuestStoreMoves = Trip->bQuestStoreMoves;
		Arrive->bQuestHeld = Trip->bQuestHeld;
		Arrive->HeldQuestItems = Trip->HeldQuestItems;
		Arrive->bRedeploy = false;  // an arrival deploys the party's records anyway
		for (FEISavedUnit& P : Arrive->Party)
		{
			ArrivalPartyRecord(P);
		}
		for (FEISavedUnit& Resident : Arrive->Units)
		{
			if (bRevisit) RevisitResidentRecord(Resident);
		}
		LoadedSave = Arrive;
		CurrentZone = TripTo;
		bArrival = true;
	}
	// Save/travel records and explicit development map overrides keep their
	// existing priority. Ordinary new games resolve logical gz1g from data.
	if (!LoadedSave && !bArrival && !bMapOverride && ProfileData && ProfileData->IsOpen())
	{
		auto Start = ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(ProfileData->Game().text("map.txt")));
		// Session.new_lmp_game: the host's chosen base, its entrance 1.
		if (const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this); Lmp && Lmp->Active())
		{
			const ei::daylight::Zone LmpZone = TravelZoneRecord(this, UTF8_TO_TCHAR(Lmp->Cycle.base.c_str()));
			Start.zone = LmpZone.id;
			Start.map = ei::daylight::zoneMap(LmpZone, 0.0f);
			Start.mob = LmpZone.mob;
		}
		if (!Start.valid())
		{
			UE_LOG(LogEIPlay, Error, TEXT("EI campaign start could not be resolved from selected story data"));
			if (!PlayLog.IsEmpty()) FPlatformMisc::RequestExitWithStatus(false, 3);
			Super::StartPlay();
			return;
		}
		MapName = UTF8_TO_TCHAR(Start.map.c_str());
		if (!bMobOverride) MobName = UTF8_TO_TCHAR(Start.mob.c_str());
		CurrentZone = UTF8_TO_TCHAR(Start.zone.c_str());
	}
	// A development -EIMap without -EIMob: its zone's objects when the map has no .mob of its own
	// (basegipat alone loaded no village, fence or trees; Godot's bench enters bz1g with basecam).
	if (!LoadedSave && !bArrival && bMapOverride && !bMobOverride && ProfileData && ProfileData->IsOpen() && ProfileData->Game().texts)
	{
		const ei::GameData& Game = ProfileData->Game();
		MobName = UTF8_TO_TCHAR(ei::daylight::mobOfMap(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage), TCHAR_TO_UTF8(*MapName.ToLower()),
			[&Game](const std::string& Name) { return !Game.readFile("maps/" + Name + ".mob").empty(); }).c_str());
	}
    if(LoadedSave&&!EIScriptIdentity::ValidateArchive(*LoadedSave,bArrival)) {
        Super::StartPlay();UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=menu?EIScriptIdentityMismatch=1"));return;
    }
	CurrentMap = MapName;
	CurrentMob = MobName;
	UEILoadingScreen* Loading = UEILoadingScreen::Get(this);
	if (Loading)
	{
		// LoadingScreen.begin: this load's picture, up before the zone is built.
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
		{
			FString OpenError;
			Data->EnsureOpen(Root, OpenError);
		}
		const ei::daylight::Zone LoadZone = TravelZoneRecord(this, CurrentZone);
		Loading->Begin(CurrentZone, LoadZone.found ? FString(UTF8_TO_TCHAR(LoadZone.allod.c_str())) : FString(),
			(LoadedSave && !bArrival) || bRevisit ? ei::loading::Kind::SavedZone : ei::loading::Kind::NewZone);
	}
	RenderMode = EIWorldPresentation::SpawnCampaignEnvironment(*GetWorld());

	const double T0 = FPlatformTime::Seconds();
	FString Error;
	if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
	{
		Data->EnsureOpen(Root, Error);
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	// CL-322: the saved rows were numbered with the overlay the zone merged then; merge it again.
	EISideQuests::SetRestoredLayout(this, LoadedSave);
	Map = EIWorldPresentation::SpawnCampaignMap(*GetWorld(), EINavQuery::BuildsRecast(this));
	if (Map && !ConfigureSceneryContinuity(Root,MapName,MobName)) { Super::StartPlay(); return; }
	if (!Map) Error = TEXT("campaign map spawn failed");
	if (!Map || !Map->LoadMap(Root, MapName, MobName, false, false, Error) || !EIWorldPresentation::CampaignMapReady(*Map, Error))
	{
		UE_LOG(LogEIPlay, Error, TEXT("EI map load failed: %s"), *Error);
		bStartupRejected = true;
		if (Loading) Loading->AbortForRecovery(GetWorld());
		if (Map) Map->Destroy();
		Map = nullptr;
		OnCampaignStartupRejected(Error);
		Super::StartPlay();
		if (!PlayLog.IsEmpty())
		{
			FPlatformMisc::RequestExitWithStatus(false, 3);
		}
		else
		{
			UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EIMapLoadFailed=1"));
		}
		return;
	}
	// Smoke runs (-EIPlayLog): finish the shader jobs the map queued (the
	// terrain material is large), so the timed screenshots show final materials.
	if (!PlayLog.IsEmpty() && GShaderCompilingManager)
	{
		const double Wait = FPlatformTime::Seconds();
		GShaderCompilingManager->FinishAllCompilation();
		ShaderWaitMs = (FPlatformTime::Seconds() - Wait) * 1000.0;
	}
	// The save's diplomacy and AddMob files first: their units are records after the zone's.
	RestoredAddedMobs = EIRestoreStoredLayout(*Map, LoadedSave);
	// The saved rows must still describe this map's records. A credited co-op opening checks the whole layout; an
	// explicit load refuses a saved AddMob file that is missing now (AUD-907ca12: the later files' actors took its
	// rows, ids and health). An arrival's stored zone keeps the older behaviour.
	if (LoadedSave && (bCreditedOpening || !bArrival))
	{
		std::vector<ei::savedlayout::Row> Rows;
		for (const FEISavedUnit& Row : LoadedSave->Units) Rows.push_back({Row.bPresent, Row.bHasScriptIdentity, Row.ScriptIdentity});
		std::vector<int64_t> Nids;
		for (const FEIUnitSpawn& Spawn : Map->UnitSpawns) Nids.push_back(Spawn.Nid);
		const bool bMatches = bCreditedOpening
			? ei::savedlayout::matches(Rows, size_t(LoadedSave->AddedMobs.Num()), size_t(RestoredAddedMobs), Nids)
				&& LoadedSave->Units.Num() == Map->UnitSpawns.Num()
			: ei::savedlayout::addedMobsRestored(size_t(LoadedSave->AddedMobs.Num()), size_t(RestoredAddedMobs));
		if (!bMatches)
		{
			UE_LOG(LogEIPlay, Warning, TEXT("EI save %s does not match the map's MOB layout (%d of %d added files)"), *LoadSlot,
				RestoredAddedMobs, LoadedSave->AddedMobs.Num());
			if (Loading) Loading->AbortForRecovery(GetWorld());
			Super::StartPlay();
			UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EISaveUnreadable=1"));
			return;
		}
	}
	if (UEIGridNav* GridNav = UEIGridNav::Get(this))
	{
		GridNav->BeginBuild();  // on a worker while the units spawn; StartPlay's end joins it
	}
	LoadMapMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	GUnitSpawnTimes = {};
	EIFigureSetupTimes() = {};
	const double UnitsStart = FPlatformTime::Seconds();
	SpawnMapUnits(LoadedSave);
	// PAR-b7f5d71: the zone loader's campfires burn whoever stands in them (the authority's world: a guest shows the fire
	// and receives the damage through the host's state).
	if (const ei::Mob* Mob = Map->MobData())
		if (auto* Spells = GetWorld()->GetSubsystem<UEISpellSubsystem>()) Spells->LightMapCampfires(*Map, *Mob);
	if (Loading) Loading->Step(5);

	// The hero: "Human Hero" uses its race's figure (unhuma) with the
	// prototype's complexion, redress skin, hair, wears and weapon.
	// Session._deploy_parties for a new game: entrance 1's #deploy centre
	// (zone1: 54, 138), else the map's centre; -EIStart=x,y overrides it.
	FVector2D StartEI(54.0f, 138.0f);
	DeployYaw = 0.0f;
	float DeployLineRad = -1.5707964f;  // Redeploy without an exit: atan2(0 - centre) - pi / 2 is set below
	bool bDeployLine = false;
	if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen() && Data->Game().texts)
	{
		const ei::GameData& Game = Data->Game();
		const ei::daylight::Zone Zone = bArrival ? TravelZoneRecord(this, CurrentZone)
			: ei::daylight::zoneOfMap(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage), TCHAR_TO_UTF8(*MapName));
		const FVector2D Size = Map->SizeEI();
		if (Zone.found && Size.X > 0.0)
		{
			// An arrival stands at the trip's entrance (Session._deploy_parties).
			const ei::Vec2 C = ei::daylight::deployCentre(Zone, bArrival ? ArrivalEntrance : 1, float(Size.X), float(Size.Y));
			StartEI = FVector2D(C.x, C.y);
			DeployYaw = -ei::daylight::deployFacingDegrees(Zone, bArrival ? ArrivalEntrance : 1, C, float(Size.X), float(Size.Y));
			DeployLineRad = ei::daylight::deployLineRadians(Zone, bArrival ? ArrivalEntrance : 1, C, float(Size.X), float(Size.Y));
			bDeployLine = true;
		}
		if (CurrentZone.IsEmpty())
		{
			CurrentZone = UTF8_TO_TCHAR(Zone.id.c_str());
		}
	}
	DeployStart = StartEI;
	FString StartText;
	if (!bArrival && FParse::Value(Cmd, TEXT("EIStart="), StartText, false))
	{
		FString X, Y;
		if (StartText.Split(TEXT(","), &X, &Y))
		{
			StartEI = FVector2D(FCString::Atof(*X), FCString::Atof(*Y));
		}
	}
	LoadUnitsMs = (FPlatformTime::Seconds() - UnitsStart) * 1000.0;
	LoadUnitActorMs = GUnitSpawnTimes.ActorMs;
	LoadUnitStatsMs = GUnitSpawnTimes.StatsMs;
	LoadUnitGearMs = GUnitSpawnTimes.GearMs;
	LoadUnitRestMs = GUnitSpawnTimes.RestMs;
	{
		const FEIFigureSetupTimes& F = EIFigureSetupTimes();
		LoadFigureMs = {{TEXT("load_figure_plan_ms"), F.PlanMs}, {TEXT("load_figure_rig_ms"), F.RigMs},
			{TEXT("load_figure_material_ms"), F.MaterialMs}, {TEXT("load_figure_part_mesh_ms"), F.PartMeshMs},
			{TEXT("load_figure_part_component_ms"), F.PartComponentMs}, {TEXT("load_figure_morph_ms"), F.MorphMs},
			{TEXT("load_figure_pose_ms"), F.PoseMs}, {TEXT("load_figure_wound_ms"), F.WoundMs},
			{TEXT("load_figure_head_ms"), F.HeadMs}, {TEXT("load_figure_parts"), double(F.Parts)},
			{TEXT("load_figure_clip_ms"), F.ClipMs}, {TEXT("load_figure_radius_ms"), F.RadiusMs},
			{TEXT("load_figure_part_register_ms"), F.PartRegisterMs}, {TEXT("load_figure_clip_load_ms"), F.ClipLoadMs},
			{TEXT("load_figure_clip_loads"), double(F.ClipLoads)}};
	}
	const double PartyLoadStart = FPlatformTime::Seconds();
	FEIUnitSpawn Hero;
	Hero.Template = TEXT("unhuma");
	Hero.Prototype = TEXT("Human Hero");
	Hero.Name = TEXT("Zak");
	Hero.Complexion = FVector(0.5f, 0.5f, 0.5f);
	if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this))
	{
		const FEIUnitStats HeroStats = Data->UnitStats(Hero.Prototype, true);
		if (HeroStats.bFound)
		{
			Hero.Template = HeroStats.Figure.IsEmpty() ? Hero.Template : HeroStats.Figure;
			Hero.Complexion = HeroStats.Complexion;
		}
	}
	int32 PartySize = 1;
	FParse::Value(Cmd, TEXT("EIParty="), PartySize);
	// The saved or travelling party, by reference: OwnLook below keeps
	// pointers into it (a conditional with a temporary TArray would copy it).
	static const TArray<FEISavedUnit> NoParty;
	const TArray<FEISavedUnit>& SavedParty = LoadedSave ? LoadedSave->Party : NoParty;
	// Named parties: the current one's name and the others, as saved or carried.
	CurrentParty = LoadedSave ? LoadedSave->CurrentParty : FString();
	StoredParties = LoadedSave ? LoadedSave->Parties : TArray<FEISavedParty>();
	// The quest bags (an older save: the bag's quest items are the current party's).
	QuestParty = LoadedSave && LoadedSave->bQuestBags ? LoadedSave->QuestParty : CurrentParty;
	PartyQuestItems = LoadedSave && LoadedSave->bQuestBags ? LoadedSave->PartyQuestItems : TMap<FString, FEIQuestBag>();
	// CL-735: the named parties' entries are snapshots and HeldQuestItems the player's store. A save from Q-138's
	// moves (bQuestStoreMoves without bQuestHeld) kept that store as QuestParty's entry: it is the held store, and
	// the snapshot is it with the bag's quest items. An older save (or a Godot import) has the snapshots and
	// nothing held: the bag is what the party has.
	HeldQuestItems = FEIQuestBag();
	if (LoadedSave && LoadedSave->bQuestHeld)
	{
		HeldQuestItems = LoadedSave->HeldQuestItems;
	}
	else if (LoadedSave && LoadedSave->bQuestStoreMoves)
	{
		FEIQuestBag Snapshot;
		if (const FEIQuestBag* Store = PartyQuestItems.Find(QuestParty))
		{
			HeldQuestItems = *Store;
			Snapshot = *Store;
		}
		for (const TPair<FString, int32>& P : LoadedSave->Bag)
		{
			if (IsQuestItem(P.Key)) Snapshot.Items.FindOrAdd(P.Key) += P.Value;
		}
		PartyQuestItems.Add(QuestParty, Snapshot);
	}
	// An arrival, or a save made after SetCurrentParty, deploys the party from
	// its records (waiting ones too); another load restores the units saved.
	const bool bDeployRecords = bArrival || (LoadedSave && LoadedSave->bRedeploy);
	int32 TripHeroes = 0;
	for (const FEISavedUnit& P : bDeployRecords ? SavedParty : NoParty)
	{
		TripHeroes += P.Merc < 0 && !P.bRoster && !P.bPetRecord ? 1 : 0;  // a pet's record is no hero
	}
	// A party of records alone (Zak in disguise, the polymorphed Zak) has no Zak.
	const bool bRecordsOnly = bDeployRecords && TripHeroes == 0 && SavedParty.ContainsByPredicate([](const FEISavedUnit& P) { return P.bRoster; });
	PartySize = FMath::Clamp(bDeployRecords ? TripHeroes : PartySize, bRecordsOnly ? 0 : 1, 3);
	if (LoadedSave && !bDeployRecords)
	{
		std::vector<ei::scriptidentity::PartyRow> Rows;
		for (const FEISavedUnit& P : SavedParty)
		{
			Rows.push_back({P.Merc < 0 && !P.bRoster && !P.bPetRecord, P.bZoneUnit});
		}
		PartySize = ei::scriptidentity::loadKeepsDefaultHero(Rows) ? PartySize : 0;
	}
	// CreateUnits / PlaceInLine (ACC-53f4846): a line 1.2 m apart from the deploy centre, behind the deploy
	// rotation; the heroes on slots 0, 1, ..., then the roster records, the mercenaries and the pets on the next
	// ones. Without a zone record (fixtures) the old 3-wide grid stays.
	// -EIStartOnFloor (smokes): the heroes start on the highest floor at their spot, a bridge deck over the ground (CL-144).
	const bool bStartOnFloor = FParse::Param(Cmd, TEXT("EIStartOnFloor"));
	for (int32 Slot = 0; Slot < PartySize; ++Slot)
	{
		const ei::Vec2 Q = bDeployLine ? ei::play::deployLine({float(StartEI.X), float(StartEI.Y)}, Slot, DeployLineRad)
			: ei::play::deploySlot({float(StartEI.X), float(StartEI.Y)}, Slot);
		const FVector2D P(Q.x, Q.y);
		Hero.Location = FVector(P.X * 100.0f, -P.Y * 100.0f, (bStartOnFloor ? Map->StandableHeightAtEI(P.X, P.Y) : Map->HeightAtEI(P.X, P.Y)) * 100.0f);
		// EI heading changes sign in UE. AEIUnit already owns the figure's -90 basis.
		Hero.Yaw = DeployYaw;
		Hero.Name = Slot == 0 ? TEXT("Zak") : FString::Printf(TEXT("Zak %d"), Slot + 1);
		Hero.Prototype = TEXT("Human Hero");
		if (const UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this)) Lmp->ShapeHero(Hero, bDeployRecords && SavedParty.IsValidIndex(Slot) ? &SavedParty[Slot] : nullptr);
		Hero.bUsePrototypeFace = !EILmp::Active(this);
		if (AEIUnit* U = SpawnUnit(Hero, true))
		{
			if (Slot == 0) EIUnitView::SetCampaignHeroName(*U, this);
			if (UEILmpSubsystem* Lmp = UEILmpSubsystem::Get(this)) Lmp->HeroSpawned(*this, *U, bArrival);
			Party.Add(U);
			DeployAt.Add(U->GetActorLocation());
		}
	}
	// Hired mercenaries the trip or the save carries (session._deploy_parties
	// _spawn_merc): their own look, map name "merc<N>" and its id (unless a
	// unit here has it), after the heroes; a save's merc that is a unit of
	// this zone comes back with the zone's units instead.
	// AddUnitToParty records first (the remake's hero roster), then the
	// mercenaries; a loaded game's waiting records keep waiting.
	int32 MercSlot = PartySize;  // the slots after the heroes'
	DeployedPetParty = PetPartyKey();  // the world's "pet_party"
	TArray<const FEISavedUnit*> OwnLook;
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		for (const FEISavedUnit& P : SavedParty)
		{
			if (Pass == 1 && P.bDismissedMerc)
			{
				DismissedMercs.Add(P);  // kept for a rehire, not deployed
			}
			else if (Pass == 0 && P.bRoster && P.bPending && !bDeployRecords)
			{
				PendingRecords.Add(P);
			}
			else if (Pass == 0 ? P.bRoster : (P.Merc >= 0 || P.bPetRecord))
			{
				OwnLook.Add(&P);
			}
		}
	}
	FDeployedPetRecords DeployedPets;
	for (const FEISavedUnit* PP : OwnLook)
	{
		const FEISavedUnit& P = *PP;
		if (!ei::training::petPartyActive(P.bPetRecord, TCHAR_TO_UTF8(*P.PetParty), TCHAR_TO_UTF8(*DeployedPetParty)))
		{
			// pet_party_active: another party's animal waits (also a record
			// written while it was still a unit of the zone it was tamed in).
			WaitingPets.Add(P);
			continue;
		}
		if (P.Prototype.IsEmpty() || (!bArrival && P.bZoneUnit))
		{
			continue;
		}
		// A mercenary who fell stays behind: the next zone gets neither the body nor the hire (Godot's travel with
		// revival on or off; the destination scripts read the death flag). A same-zone reload still revives it.
		// Port audit AUD-bcb4ed9: the dead record deployed as a 0 HP party member.
		if (!ei::training::partyRecordArrives(bArrival, P.Merc >= 0, P.bPetRecord, P.bDead))
		{
			++FallenMercsLeft;
			continue;
		}
		// merc_travel: a record waits in the zone of its farewell (a save there
		// keeps the teleport's empty-party gate), deploys anywhere else.
		if (!ei::training::mercTravelDeploys(P.bTravelWaiting, TCHAR_TO_UTF8(*P.TravelWaitingZone), TCHAR_TO_UTF8(*CurrentZone)))
		{
			WaitingMercs.Add(P);
			continue;
		}
		const ei::Vec2 Q = bDeployLine ? ei::play::deployLine({float(StartEI.X), float(StartEI.Y)}, MercSlot++, DeployLineRad)
			: ei::play::deploySlot({float(StartEI.X), float(StartEI.Y)}, MercSlot++);
		if (P.bPetRecord)
		{
			if (AEIUnit* Pet = DeployPet(P, FVector(Q.x * 100.0f, -Q.y * 100.0f, Map->HeightAtEI(Q.x, Q.y) * 100.0f)))
			{
				DeployedPets.Emplace(Pet, &P);
				FVector PetAt;
				FRotator PetRot;
				if (bArrival && IslandPetSpot(Pet, PetAt, PetRot)) Pet->TeleportTo(PetAt, PetRot, false, true);
			}
			continue;
		}
		FEIUnitSpawn M;
		M.Template = P.LookTemplate;
		M.Texture = P.LookTexture;
		M.Prototype = P.Prototype;
		M.Name = P.MobName;
		M.Parts = P.LookParts;
		M.Complexion = P.LookComplexion;
		// Zak's roster records keep the authored face through training, as RedeployParty does (CL-50).
		M.bUsePrototypeFace = P.Merc < 0 && !P.bPetRecord && !EILmp::Active(this);
		M.bHasArmors = !P.bPending || P.bGear;
		M.Armors = P.Armors;
		M.bHasWeapons = !P.bPending || P.bGear;
		M.Weapons = P.Weapons;
		if (P.bPending && (!P.bPresent || M.Template.IsEmpty()))
		{
			// A new AddUnitToParty record has no saved look. An imported parked
			// member is pending too, but already has its trained complexion.
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
			const FEIUnitStats St = Data ? Data->UnitStats(P.Prototype, true) : FEIUnitStats();
			M.Template = St.Figure;
			M.Complexion = St.Complexion;
		}
		M.Location = FVector(Q.x * 100.0f, -Q.y * 100.0f, Map->HeightAtEI(Q.x, Q.y) * 100.0f);
		if (AEIUnit* U = SpawnUnit(M, true); U && P.bRoster)
		{
			// party_records: a new id; scripts find it by its name.
			U->bRosterUnit = true;
			if (U->DisplayName.IsEmpty() || U->DisplayName == TEXT("Zak"))
                U->SetNameSource(P.MobName, {ei::unitview::NameKind::PrototypeTitle, TCHAR_TO_UTF8(*P.MobName)});
			if (P.bPending)
			{
				ApplyRecord(U, P);
			}
			else if (!P.DisplayName.IsEmpty())
			{
				EIUnitView::RestoreName(*U, P);
			}
			Party.Add(U);
			DeployAt.Add(U->GetActorLocation());
			++RosterDeployed;
		}
		else if (U)
		{
			U->MercNumber = P.Merc;
			U->VillageSide = P.VillageSide;
			const int64 Id = ei::script::nameId(TCHAR_TO_UTF8(*P.MobName));
			// The zone's own copy that left with the party is dropped on restore: its id is free.
			const UEISaveGame* From = LoadedSave;
			U->ScriptId = Units.ContainsByPredicate([Id, U, From, this](const AEIUnit* X)
			{
				const bool bLeaves = bArrival && X && ((From->Units.IsValidIndex(X->SpawnIndex) && From->Units[X->SpawnIndex].Merc >= 0)
					|| EIMercLeftWithParty(*X, *From, CurrentZone));  // AUD-4f0cc02
				return X && X != U && X->ScriptId == Id && !bLeaves;
			}) ? 0 : Id;
			Party.Add(U);
			DeployAt.Add(U->GetActorLocation());
			++MercsDeployed;
		}
	}
	if (Loading) Loading->Step(6);
	// The level script, unless -EINoScripts.
	if (!FParse::Param(Cmd, TEXT("EINoScripts")))
	{
		if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
		{
			TArray<AEIUnit*> Npcs, Members;
			for (AEIUnit* U : Units)
			{
				if (U && !U->bPlayerUnit)
				{
					Npcs.Add(U);
				}
			}
			for (AEIUnit* U : Party)
			{
				Members.Add(U);
			}
            // Exact destination records already scheduled for removal on arrival.
            TArray<AEIUnit*> Retiring;
            if(bArrival&&LoadedSave)Retiring=EIRetiringOnArrival(Npcs,*LoadedSave,CurrentZone);
            if(!Script->Start(Map, Npcs, Members, Retiring)) {
                Super::StartPlay();UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=menu?EIScriptIdentityMismatch=1"));return;
            }
			if (LoadedSave)
			{
				if (!RestoreSavedCampaignScript(*Script, LoadSlot))
				{
					Super::StartPlay();
					return;
				}
				Script->RestoreQuests(LoadedSave->Quests, LoadedSave->QuestRecording);
				Script->WorldHour = LoadedSave->WorldHour;
				// Older saves: the day's hour on day 1.
				Script->GameHours = ei::script::hasGameHours(LoadedSave->GameHours) ? LoadedSave->GameHours : double(LoadedSave->WorldHour);
				GodMode = LoadedSave->GodMode;  // CampaignState.god_modes: loads and trips
				if (LoadedSave->Difficulty >= 0)
				{
					EISetDifficultyLevel(LoadedSave->Difficulty);  // the campaign's rules
				}
				Script->bTimeFixed = LoadedSave->bTimeFixed;
			}
			// vm.gd: a deployed party recalculates the mercenaries' topics; an
			// explicit load keeps the saved ones (a waiting hire flag survives).
			if (!LoadedSave || bArrival)
			{
				RecalcMercBriefings();
			}
			// Session._movie_on_enter: entering bz3g with the campaign variable
			// "movie" at 1 (zone9's script) plays dcity; the variable goes.
			if (CurrentZone.Equals(TEXT("bz3g"), ESearchCase::IgnoreCase) && Script->Var("movie") == 1.0f)
			{
				Script->DelVar("movie");
				if (UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this))
				{
					Movie->Play(TEXT("dcity"));
				}
			}
		}
	}
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		float Hour = -1.0f;
		if (FParse::Value(Cmd, TEXT("EIHour="), Hour) && Hour >= 0.0f)
		{
			Script->WorldHour = FMath::Fmod(Hour, 24.0f);
			if (!LoadedSave)
			{
				Script->GameHours = Script->WorldHour;  // a new campaign starts on day 1
			}
			// The comparison route lets the clock run from there, as the
			// remake's ei_bench_route.gd (--bench-hour sets world_time only).
			float Route = 0.0f;
			Script->bTimeFixed = !FParse::Value(Cmd, TEXT("EIBench="), Route);
		}
	}
    if (Loading) Loading->Step(7);
    // The same local scene is installed by the authority and the replica peer.
    // Start the daylight before scene setup so zone/weather/cover data is ready.
    if (UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this))
    {
        Daylight->ZoneId = CurrentZone;
        Daylight->Start(MapName);
        for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It) It->RefreshVillageIdle();
    }
    LoadPartyMs = (FPlatformTime::Seconds() - PartyLoadStart) * 1000.0;
    // Load audit #16: the units and the script are in place, so the static routes are prepared on a worker while the
    // presentation spawns (it never reads the grid); the first query after it, or the join below, waits for them.
    if (UEIGridNav* GridNav = UEIGridNav::Get(this))
    {
        if (!FParse::Param(Cmd, TEXT("EINavPrepareInline"))) GridNav->BeginPrepare();
    }
    const double PresentationStart = FPlatformTime::Seconds();
    Particles = EIWorldPresentation::Spawn(*this, *Map, MapName).Particles;
    LoadPresentationMs = (FPlatformTime::Seconds() - PresentationStart) * 1000.0;
	// GroundMarks and OrderMarks (the selection's white and triangle, the orders' marks) comes with EIWorldPresentation::Spawn.
	if (LoadedSave)
	{
		if (Loading) Loading->Step(8);
		if (bArrival) IslandArrived();
		RestoreSnapshot(*LoadedSave, DeployedPets);
		BuildUnbuiltSurvivors();
        if(bScriptIdentityRestoreFailed) {
            Super::StartPlay();UGameplayStatics::OpenLevel(this,FName(*GetWorld()->GetOutermost()->GetName()),true,TEXT("game=menu?EIScriptIdentityMismatch=1"));return;
        }
		if (!FParse::Param(Cmd, TEXT("EINoScripts")) && !FParse::Param(Cmd, TEXT("EINoScriptRestore")))
		{
			if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
			{
				Script->RestoreScriptOrders(*LoadedSave);
				if (!CheckSavedCampaignScriptRestore(*Script, LoadSlot))
				{
					Super::StartPlay();
					return;
				}
			}
		}
		// The loaded smoke only checks the restore: no new orders, the log in 5 s
		// (a trip's arrival: -EIPlayArrivalSeconds=<s> when a smoke acts there).
		bOrdered = true;
		PlaySeconds = 5.0f;
		// -EIPlayLoadedSeconds=<s>: a smoke that measures the loaded world for longer (CL-557's clock pace).
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayLoadedSeconds="), PlaySeconds);
		if (bArrival)
		{
			FParse::Value(FCommandLine::Get(), TEXT("EIPlayArrivalSeconds="), PlaySeconds);
		}
	}
	// Keep the pre-collection record across a field save. Old saves have
	// no earlier record, so start with the inventory available at load.
	if (LoadedSave && !bArrival && LoadedSave->LuaPartyLoot.bValid)
		LuaPartyLoot = LoadedSave->LuaPartyLoot;
	else
		CaptureLuaPartyLoot(LuaPartyLoot);
	// Session._start_pose: the deployment script's clip, on an arrival by entrance.
	if ((!LoadedSave || bArrival) && !(Campaign && Campaign->bArrivalResume) && !Party.IsEmpty() && Party[0]
		&& ei::script::wakesUp(TCHAR_TO_UTF8(*MapName), float(DeployStart.X), float(DeployStart.Y)))
	{
		WakeClipSeconds = Party[0]->PlayScriptClip(TEXT("uspecial25"));
	}
	CampaignAIProbeStartup();
	SceneryContinuityStartup();
	CatacombMotionStartup();
	const double NavJoinStart = FPlatformTime::Seconds();
	if (UEIGridNav* GridNav = UEIGridNav::Get(this))
	{
		GridNav->FinishBuild();
	}
	LoadNavJoinMs = (FPlatformTime::Seconds() - NavJoinStart) * 1000.0;
	LoadMs = (FPlatformTime::Seconds() - T0) * 1000.0;
	UE_LOG(LogEIPlay, Display, TEXT("EI play: %s, %d units, party %d, %d figure failures, %.0f ms"),
		*MapName, Units.Num(), Party.Num(), SpawnFailures, LoadMs);

	if (Loading) Loading->Step(9);
	Super::StartPlay();
	FinishPartyEntry();
	SceneryContinuityBeginPlay();
	EIGameplayCheck::AfterStartPlay(*this);
	CatacombMotionBeginPlay();
	EIPTVisualSmoke::Start(GetWorld());
	if (Loading) Loading->Step(10);
	bStartViewPending = !LoadedSave || bArrival;
	const auto Tracing = EIWorldPresentation::ActivateCampaignRenderer(*GetWorld(), RenderMode);
	PathSpp = Tracing.Samples;
	PathBounces = Tracing.Bounces;
	PathDenoise = Tracing.Denoise;
	// -EIRTDebug=<mode>: the engine's ray tracing debug view (Instances,
	// Triangles, ...) of the scene the path tracer and Lumen trace against.
	FString RTDebug;
	if (FParse::Value(Cmd, TEXT("EIRTDebug="), RTDebug) && GEngine && GEngine->GameViewport)
	{
		if (IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.DebugVisualizationMode")))
		{
			V->Set(*RTDebug.Replace(TEXT("_"), TEXT(" ")), ECVF_SetByCode);
		}
		GEngine->GameViewport->EngineShowFlags.SetRayTracingDebug(true);
	}

	if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		BindPlayerController(PC);
	}
	// -EIBench=<s> [-EIBenchOut= -EIShot=]: the comparison route
	// (AEIBenchmark, README "Route") over the full play scene, every graphics
	// feature on; the camera rig follows the route's ground target, so grass,
	// cover, mist and the near lights stream with the view.
	float BenchSeconds = 0.0f;
	if (FParse::Value(Cmd, TEXT("EIBench="), BenchSeconds) && BenchSeconds > 0.0f && Map)
	{
		FString BenchOut, BenchShot;
		FParse::Value(Cmd, TEXT("EIBenchOut="), BenchOut);
		FParse::Value(Cmd, TEXT("EIShot="), BenchShot);
		FActorSpawnParameters BenchParams;
		BenchParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEIBenchmark* Bench = GetWorld()->SpawnActor<AEIBenchmark>(FVector::ZeroVector, FRotator::ZeroRotator, BenchParams);
		Bench->bPlayScene = true;
		// ei_bench_route.gd sets world_time = 12 before entering the zone.
		float BenchHour = -1.0f;
		UEIScriptSubsystem* BenchScript = UEIScriptSubsystem::Get(this);
		if (BenchScript && !(FParse::Value(Cmd, TEXT("EIHour="), BenchHour) && BenchHour >= 0.0f))
		{
			BenchScript->WorldHour = 12.0f;
		}
		// Repeatable runs: the weather stays clear (the zone's rain chance
		// otherwise overcasts some), unless -EIWeather= picks one.
		FString BenchWeather;
		if (!FParse::Value(Cmd, TEXT("EIWeather="), BenchWeather))
		{
			for (TActorIterator<AEIRainSnow> It(GetWorld()); It; ++It)
			{
				It->Force(0);
			}
		}
		Bench->RenderMode = AEIRayShadows::Find(this) ? FString(TEXT("lumen_rt")) : RenderMode;
		Bench->PathSamples = PathSpp;
		Bench->PathBounces = PathBounces;
		Bench->bPathDenoise = PathDenoise != 0;
		if (AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr))
		{
			Cam->Follow(nullptr);
			TWeakObjectPtr<AEICameraPawn> Rig(Cam);
			Bench->OnTarget = [Rig](const FVector& Ground)
			{
				if (AEICameraPawn* R = Rig.Get())
				{
					R->Focus(Ground);
				}
			};
		}
		// The remake's harness hides its HUD too.
		if (APlayerController* BenchPC = GetWorld()->GetFirstPlayerController(); BenchPC && BenchPC->MyHUD)
		{
			BenchPC->MyHUD->bShowHUD = false;
		}
		Bench->Configure(Map, MapName, BenchSeconds, BenchOut, BenchShot);
	}
	if (!Party.IsEmpty())
	{
		PartyStart = Party[0]->GetActorLocation();
		float SmokeLoad = -1.0f;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayLoad="), SmokeLoad) && SmokeLoad >= 0.0f)
		{
			Party[0]->Stats.Load = SmokeLoad;  // smoke: carrying this much
		}
		if (SmokeWound >= 0.0f && SmokeWound < 1.0f)
		{
			// Smoke: a whole-body wound and spent stamina, for the regeneration.
			AEIUnit* H = Party[0];
			if (!H->Body.empty)
			{
				ei::play::bodyDamage(H->Body, H->Stats.MaxHP * (1.0f - SmokeWound));
				H->HP = ei::play::bodyHp(H->Body);
			}
			H->Mana = H->Stats.MaxMana * SmokeWound;
		}
	}

	if (LoadedSave && !bArrival && GetNetMode() == NM_Standalone && !EICoopSessionIdentity::MenuSession()
		&& !EILmp::Active(this))
	{
		// Session.check_party_defeat.call_deferred() after a load (AUD-63fd396). The clock in the save can pause the
		// world before either cover goes: resolve it on the core ticker once the restored field can show it.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Self = TWeakObjectPtr<AEIPlayGameMode>(this)](float)
		{
			AEIPlayGameMode* Mode = Self.Get();
			UWorld* World = Mode ? Mode->GetWorld() : nullptr;
			if (!World || World->bIsTearingDown || World->GetAuthGameMode() != Mode || Mode->IsGameOver()
				|| !World->GetGameViewport() || !FSlateApplication::IsInitialized()) return false;
			const auto* Cover = UEILoadingScreen::Get(Mode);
			if ((Cover && Cover->IsUp()) || EIShaderWarmup::Active() || !World->GetFirstPlayerController()) return true;
			Mode->CheckLoadedPartyDefeat();
			return false;
		}));
	}
}
