// AEIPlayGameMode: the play log SmokeTick writes at the end of the run.
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIParticles.h"

namespace
{
// Smoke diagnostics: the sight sense's own target and query lists.
struct FEISightPeek : public UAISense_Sight
{
	static FString Describe(const UAISense_Sight& S, FPerceptionListenerID Listener, const AActor* Target)
	{
		const auto& Targets = S.*(&FEISightPeek::ObservedTargets);
		const auto& InRange = S.*(&FEISightPeek::SightQueriesInRange);
		const auto& OutRange = S.*(&FEISightPeek::SightQueriesOutOfRange);
		const auto& Pending = S.*(&FEISightPeek::SightQueriesPending);
		int32 Mine = 0, ToTarget = 0;
		for (const auto* List : {&InRange, &OutRange, &Pending})
		{
			for (const FAISightQuery& Q : *List)
			{
				Mine += Q.ObserverId == Listener ? 1 : 0;
				ToTarget += Q.ObserverId == Listener && Target && Q.TargetId == Target->GetUniqueID() ? 1 : 0;
			}
		}
		return FString::Printf(TEXT("targets %d in %d out %d pending %d hero %d to_target %d target_observed %d"), Targets.Num(), InRange.Num(), OutRange.Num(),
			Pending.Num(), Mine, ToTarget, Target && Targets.Contains(Target->GetUniqueID()) ? 1 : 0);
	}
};

// Play log: units whose feet or drawn figure stand over 1 m above the land or water under them.
void LogFloatingUnits(FJsonObject& J, const AEIMapActor* Map, const TArray<TObjectPtr<AEIUnit>>& Units)
{
	TArray<FString> Floating;
	for (const AEIUnit* U : Units)
	{
		if (!U || !Map || !U->GetCapsuleComponent()) continue;
		const FVector L = U->GetActorLocation();
		const float EX = float(L.X / 100.0), EY = float(-L.Y / 100.0);
		const double Under = FMath::Max<double>(Map->HeightAtEI(EX, EY), Map->WaterLevelAtEI(EX, EY)) * 100.0;
		const double Feet = L.Z - U->GetCapsuleComponent()->GetScaledCapsuleHalfHeight();
		const double Drawn = U->Figure ? U->Figure->Bounds.GetBox().Min.Z : Feet;
		if (Feet - Under > 100.0 || Drawn - Under > 100.0)
			Floating.Add(FString::Printf(TEXT("%s@%.1f,%.1f feet+%.2f drawn+%.2f floor+%.2f mode%d"), *U->Prototype, EX, EY, (Feet - Under) / 100.0, (Drawn - Under) / 100.0,
				Map->QuantizedHeightAtEI(EX, EY) - Under / 100.0, U->GetCharacterMovement() ? int32(U->GetCharacterMovement()->MovementMode) : -1));
	}
	J.SetNumberField(TEXT("units_floating"), Floating.Num());
	J.SetStringField(TEXT("units_floating_list"), FString::Join(Floating, TEXT(" | ")));
}
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4883) // MSVC already skips optimizations for this opt-in smoke driver.
#endif
// SmokeTick's end of the run: everything the run saw, as the play log (-EIPlayLog).
void AEIPlayGameMode::WriteSmokeReport(UNavigationSystemV1* Nav)
{
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	J->SetBoolField(TEXT("loaded_from_save"), LoadedSave != nullptr);
	J->SetNumberField(TEXT("autosaves"), Autosaves);
	StoryFields(*J);
	J->SetNumberField(TEXT("saves_written"), Saves);
	J->SetNumberField(TEXT("save_log_lines"), SaveLogLines);
	if (const APlayerController* NotifyPC = GetWorld()->GetFirstPlayerController())
	{
		if (const AEIHUD* Hud = Cast<AEIHUD>(NotifyPC->GetHUD()))
		{
			J->SetNumberField(TEXT("hud_notifies"), Hud->Notifies);
			J->SetNumberField(TEXT("hud_notify_frames"), Hud->NotifyFrames);
			J->SetStringField(TEXT("hud_notify_text"), Hud->NotifyText);
		}
	}
	J->SetBoolField(TEXT("autosave_slot_exists"), UGameplayStatics::DoesSaveGameExist(EISaves::StorageSlot(UEISaveGame::AutoSlot), 0));
	if (LoadedSave)
	{
		J->SetNumberField(TEXT("restored_units"), RestoredUnits);
		J->SetNumberField(TEXT("restored_removed"), RestoredRemoved);
		J->SetNumberField(TEXT("restored_unbuilt"), RestoredUnbuilt);
		J->SetNumberField(TEXT("unbuilt_survivors"), UnbuiltSurvivors);
		J->SetNumberField(TEXT("restored_dead"), RestoredDead);
		J->SetNumberField(TEXT("restore_mismatches"), RestoreMismatches);
		J->SetNumberField(TEXT("restore_rows_on_other_units"), RestoreRowsOnOtherUnits);
		J->SetNumberField(TEXT("restored_hostile"), RestoredHostile);
		J->SetNumberField(TEXT("save_money"), LoadedSave->Money);
		J->SetNumberField(TEXT("restored_follows"), RestoredFollows);
		// restore_watcher: the saved suspected points and the walks resumed.
		int32 SavedSusp = 0, RestoredSusp = 0, Resumed = 0;
		for (const FEISavedUnit& S : LoadedSave->Units)
		{
			SavedSusp += S.bPresent && S.Suspicion.bHas ? 1 : 0;
		}
		for (const AEIUnit* U : Units)
		{
			if (const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
			{
				RestoredSusp += AI->bSuspicionRestored ? 1 : 0;
				Resumed += AI->SuspicionTrace.Contains(TEXT(":resume")) ? 1 : 0;
			}
		}
		J->SetNumberField(TEXT("saved_suspicions"), SavedSusp);
		J->SetNumberField(TEXT("restored_suspicions"), RestoredSusp);
		J->SetNumberField(TEXT("resumed_suspicions"), Resumed);
		J->SetNumberField(TEXT("save_bag_kinds"), LoadedSave->Bag.Num());
		J->SetNumberField(TEXT("save_game_seconds"), LoadedSave->GameSeconds);
		if (!LoadedSave->Party.IsEmpty())
		{
			const FEISavedUnit& H = LoadedSave->Party[0];
			J->SetNumberField(TEXT("save_hero_hp"), H.HP);
			J->SetNumberField(TEXT("save_hero_total_experience"), H.TotalExperience);
			int32 Severed = 0;
			for (int32 S : H.PartStates)
			{
				Severed += S == 1 ? 1 : 0;
			}
			J->SetNumberField(TEXT("save_hero_severed"), Severed);
		}
		SaveEffectFields(*J);
	}
	J->SetNumberField(TEXT("load_ms"), LoadMs);
	// From the departure (the previous level's PreLoadMap) to StartPlay, and the garbage collection in it.
	J->SetNumberField(TEXT("load_travel_to_start_ms"), TravelClock().ToStartMs);
	J->SetNumberField(TEXT("load_travel_gc_ms"), TravelClock().ArrivalGcMs);
	J->SetNumberField(TEXT("load_map_ms"), LoadMapMs);
	J->SetNumberField(TEXT("load_units_ms"), LoadUnitsMs);
	J->SetNumberField(TEXT("load_unit_actor_ms"), LoadUnitActorMs);
	J->SetNumberField(TEXT("load_unit_stats_ms"), LoadUnitStatsMs);
	J->SetNumberField(TEXT("load_unit_gear_ms"), LoadUnitGearMs);
	J->SetNumberField(TEXT("load_unit_rest_ms"), LoadUnitRestMs);
	// -EICheckRenderFill: every mesh filled straight into its buffers compared with the description build.
	J->SetNumberField(TEXT("mesh_fill_checked"), EIUnreal::FillChecks().Checked);
	J->SetNumberField(TEXT("mesh_fill_mismatches"), EIUnreal::FillChecks().Mismatches);
	for (const TPair<FString, double>& FigureTime : LoadFigureMs)
	{
		J->SetNumberField(FigureTime.Key, FigureTime.Value);
	}
	J->SetNumberField(TEXT("load_party_ms"), LoadPartyMs);
	J->SetNumberField(TEXT("load_presentation_ms"), LoadPresentationMs);
	J->SetNumberField(TEXT("load_nav_join_ms"), LoadNavJoinMs);
	J->SetStringField(TEXT("render_mode"), RenderMode);
	if (RenderMode == TEXT("pathtracing"))
	{
		J->SetNumberField(TEXT("pt_spp"), PathSpp);
		J->SetNumberField(TEXT("pt_bounces"), PathBounces);
		J->SetNumberField(TEXT("pt_denoise"), PathDenoise);
		J->SetBoolField(TEXT("pt_show_flag"), GEngine && GEngine->GameViewport && GEngine->GameViewport->EngineShowFlags.PathTracing);
	}
	if (const AEIRayShadows* Ray = AEIRayShadows::Find(this))
	{
		J->SetNumberField(TEXT("rt_shadow_lights"), Ray->Traced());
		J->SetNumberField(TEXT("rt_shadow_candidates"), Ray->Candidates);
		J->SetNumberField(TEXT("rt_shadow_changes"), Ray->Changes);
		J->SetNumberField(TEXT("rt_shadow_selections"), Ray->Selections);
		J->SetBoolField(TEXT("rt_sun"), Ray->bSun);
	}
	if (const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.HardwareRayTracing.LightingMode")))
	{
		J->SetNumberField(TEXT("rt_hit_lighting"), V->GetInt());
	}
	if (const IConsoleVariable* V = IConsoleManager::Get().FindConsoleVariable(TEXT("r.Lumen.TranslucencyReflections.FrontLayer.Enable")))
	{
		J->SetNumberField(TEXT("rt_front_layer"), V->GetInt());
	}
	J->SetNumberField(TEXT("units"), Units.Num());
	J->SetNumberField(TEXT("party"), Party.Num());
	J->SetStringField(TEXT("party_roster"), PartyRosterText());
	J->SetNumberField(TEXT("figure_failures"), SpawnFailures);
	{
		// Redress looks: units with armour layers or a held weapon type, and
		// the distinct layer lists (skin first) on the map.
		int32 Armoured = 0, Armed = 0;
		TSet<FString> Looks;
		for (const AEIUnit* U : Units)
		{
			Armoured += U->Figure->Layers().Num() > 1;
			Armed += !U->Figure->WeaponType().IsEmpty();
			Looks.Add(U->Figure->Template() + TEXT(":") + FString::Join(U->Figure->Layers(), TEXT("+")));
		}
		J->SetNumberField(TEXT("units_with_armour_layers"), Armoured);
		J->SetNumberField(TEXT("units_with_weapon_type"), Armed);
		TMap<int32, int32> Classes;
		for (const AEIUnit* U : Units)
		{
			Classes.FindOrAdd(U->Figure->MoveClass())++;
		}
		Classes.KeySort(TLess<int32>());
		TArray<FString> ClassText;
		for (const TPair<int32, int32>& C : Classes)
		{
			ClassText.Add(FString::Printf(TEXT("%d:%d"), C.Key, C.Value));
		}
		J->SetStringField(TEXT("unit_move_classes"), FString::Join(ClassText, TEXT(" ")));
		J->SetStringField(TEXT("unit_looks"), FString::Join(Looks.Array(), TEXT(", ")));
		LogFloatingUnits(*J, Map, Units);
	}
	J->SetStringField(TEXT("language"), EIText::Language());
	J->SetNumberField(TEXT("missing_translations"), EIText::MissingTranslations());
	{
		TSet<FString> Names;
		int32 Unnamed = 0;
		for (AEIUnit* U : Units)
		{
			if (U && !U->DisplayName.IsEmpty()) Names.Add(U->DisplayName);
			else ++Unnamed;
		}
		J->SetStringField(TEXT("unit_names"), FString::Join(Names.Array(), TEXT(", ")));
		J->SetNumberField(TEXT("units_without_name"), Unnamed);
	}
	for (const TPair<FString, double>& Stat : Map->Stats)
	{
		J->SetNumberField(TEXT("map_") + Stat.Key, Stat.Value);
	}
	J->SetStringField(TEXT("map_ground_nav_areas"), Map->GroundNavAreas);
	SightRayFields(*J);
	AddMobFields(*J);
	TravelFields(*J);
	GrantFields(*J);
	ControlFields(*J);
	if (const UEILoadingScreen* Loading = UEILoadingScreen::Get(this)) Loading->Fields(*J);
	PortExtrasFields(*J);
	UEIUnitMovement::AppendStats(GetWorld(), *J);
	UEIFigureComponent::AppendPoseStats(GetWorld(), *J);
	GameOverFields(*J);
	EscFields(*J);
	PartyFields(*J);
	PanelFields(*J);
	J->SetStringField(TEXT("map_ground_under_water"), Map->GroundUnderWater);
	// Looted bodies are gone: their counters were kept when they were removed.
	int32 Walking = 0, Alert = 0, Glancing = 0, Hostile = 0, Dead = 0, Strikes = RemovedStrikes, Hits = RemovedHits;
	float WornStopped = RemovedWornAbsorbed;
	int32 Patrollers = 0, PatrolWalk = 0, PatrolArrivals = 0;
	float PatrolWalked = 0.0f, PatrolMissed = 0.0f;
	int32 PatrolFailed = 0, NavWaits = 0;
	TMap<FString, int32> FailReasons;
	int32 FrameTimed = RemovedFrameTimed, Shots = RemovedShots;
	int32 Suspected = 0, SuspEntered = 0, SuspEnded = 0, SuspMoves = 0, SuspGlances = 0, SuspSearches = 0, CorpsesSeen = 0, Threats = 0, SuspNow = 0;
	float SuspNearest = -1.0f;
	int32 FearsEntered = 0, FearWalks = 0, FearKites = 0;
	TArray<FString> Fearful;
	for (AEIUnit* U : Units)
	{
		if (!U || U->bPlayerUnit)
		{
			continue;
		}
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController()))
		{
			const FString State = AI->StateName();
			Suspected += AI->Suspected;
			FearsEntered += AI->FearsEntered;
			FearWalks += AI->FearWalks;
			FearKites += AI->FearKites;
			if (AI->FearsEntered > 0)
			{
				Fearful.Add(FString::Printf(TEXT("%s(fear %d)"), *U->DisplayName, AI->FearFlag()));
			}
			SuspEntered += AI->SuspicionsEntered;
			SuspEnded += AI->SuspicionsEnded;
			SuspMoves += AI->SuspicionMoves;
			SuspGlances += AI->SuspicionGlances;
			SuspSearches += AI->SuspicionSearches;
			CorpsesSeen += AI->CorpsesSeen;
			Threats += AI->ThreatsNoticed;
			SuspNow += State == TEXT("suspicion");
			if (AI->SuspicionNearest >= 0.0f)
			{
				SuspNearest = SuspNearest < 0.0f ? AI->SuspicionNearest : FMath::Min(SuspNearest, AI->SuspicionNearest);
			}
			Walking += State == TEXT("guard walk");
			Alert += State == TEXT("fight");
			Glancing += State == TEXT("look round");
			Strikes += AI->Strikes;
			Hits += AI->Hits;
			WornStopped += AI->WornAbsorbed;
			FrameTimed += AI->ImpactsFromFrame;
			Shots += AI->Shots;
			Patrollers += AI->HasPatrolRoute();
			PatrolWalk += State == TEXT("patrol walk");
			PatrolArrivals += AI->PatrolArrivals;
			PatrolWalked += AI->PatrolWalked;
			PatrolMissed += AI->PatrolMissed;
			PatrolFailed += AI->PatrolFailed;
			NavWaits += AI->NavNotReady;
			for (const TPair<FString, int32>& R : AI->PatrolFailReasons)
			{
				FailReasons.FindOrAdd(R.Key) += R.Value;
			}
		}
		Dead += !U->IsAlive();
		Hostile += Map && Map->Relation(U->Side, 0) == 2;
	}
	J->SetNumberField(TEXT("npc_guard_walk"), Walking);
	J->SetNumberField(TEXT("npc_suspected"), Suspected);
	{
		int32 Multi = 0, Raisers = 0, Users = 0;
		TMap<int32, int32> Conds;
		for (const FEIUnitSpawn& S : Map ? Map->UnitSpawns : TArray<FEIUnitSpawn>())
		{
			Multi += S.Logics.Num() > 1 ? 1 : 0;
			for (int32 I = 0; I < S.Logics.Num(); ++I)
			{
				Raisers += S.Logics[I].AlarmRaise != 0 ? 1 : 0;
				Users += I > 0 && S.Logics[I].AlarmUse != 0 ? 1 : 0;
				Conds.FindOrAdd(S.Logics[I].AlarmCond)++;
			}
		}
		TArray<FString> C;
		for (const TPair<int32, int32>& K : Conds)
		{
			C.Add(FString::Printf(TEXT("%d:%d"), K.Key, K.Value));
		}
		J->SetNumberField(TEXT("units_with_alarm_descriptors"), Multi);
		J->SetNumberField(TEXT("descriptors_raising_alarms"), Raisers);
		J->SetNumberField(TEXT("descriptors_used_by_alarms"), Users);
		J->SetStringField(TEXT("descriptor_alarm_conditions"), FString::Join(C, TEXT(" ")));
		TArray<FString> UsersDetail;
		for (const AEIUnit* U : Units)
		{
			const AEIUnitAI* AI = U && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			for (int32 I = 1; AI && I < AI->Logics.Num(); ++I)
			{
				if (AI->Logics[I].AlarmUse != 0)
				{
					const UEIHostilitySubsystem* N = UEIHostilitySubsystem::Get(this);
					const float ToPoint = N && N->AlarmOn(I) ? float(FVector::Dist2D(U->GetActorLocation(), N->AlarmPoint(I))) : -1.0f;
					UsersDetail.Add(FString::Printf(TEXT("%s alarm %d model %d (now %d, %s, switches %d, %.0f cm from the alarm)"), *U->DisplayName, I, AI->Logics[I].LogicModel,
						AI->LogicIdx, *AI->StateName(), AI->LogicSwitches, ToPoint));
				}
			}
		}
		J->SetStringField(TEXT("alarm_users"), FString::Join(UsersDetail, TEXT(", ")));
		J->SetStringField(TEXT("alarm_switched_start_cm"), AlarmStartDistances);
		{
			// Levers: "name state/states t (moving) switches".
			TArray<FString> LeverText;
			int32 Moved = 0, SwitchSounds = 0, LeverSounds = 0;
			for (const TPair<int64, TObjectPtr<AEILever>>& L : Map->AllLevers())
			{
				if (const AEILever* Lever = L.Value.Get())
				{
					Moved += Lever->Switches > 0 ? 1 : 0;
					SwitchSounds += Lever->SwitchSounds;
					LeverSounds += Lever->SwitchSound.IsEmpty() ? 0 : 1;
					if (Lever->Switches > 0 || LeverText.Num() < 12)
					{
						const FVector P = Lever->GetActorLocation() / 100.0f;
						const std::vector<int32_t>& K = Lever->Rules.science;
						LeverText.Add(FString::Printf(TEXT("%s/%s %d/%d t %.2f%s x%d at %.0f,%.0f lock %d/%d/%d%s"), *Lever->ObjectName, *Lever->Template, Lever->State(), Lever->Rules.states,
							Lever->FigureT(), Lever->IsMoving() ? TEXT(" moving") : TEXT(""), Lever->Switches, P.X, -P.Y, K.size() > 0 ? K[0] : 0, K.size() > 1 ? K[1] : 0,
							K.size() > 2 ? K[2] : 0, Lever->Rules.enabled ? TEXT("") : TEXT(" used")) + (Lever->SwitchSound.IsEmpty() ? FString() : TEXT(" sound ") + Lever->SwitchSound));
					}
				}
			}
			J->SetNumberField(TEXT("levers"), Map->AllLevers().Num());
			J->SetNumberField(TEXT("levers_switched"), Moved);
			J->SetNumberField(TEXT("lever_switch_sounds"), SwitchSounds);
			J->SetNumberField(TEXT("levers_with_sound"), LeverSounds);
			J->SetNumberField(TEXT("restored_levers"), RestoredLevers);
			J->SetNumberField(TEXT("saved_pools"), SavedPools);
			J->SetNumberField(TEXT("restored_pools"), RestoredPools);
			J->SetStringField(TEXT("restored_pool_records"), FString::Join(RestoredPoolText, TEXT("; ")));
			J->SetStringField(TEXT("restored_lever_science"), FString::Join(RestoredLeverScience, TEXT(", ")));
			J->SetStringField(TEXT("lever_states"), FString::Join(LeverText, TEXT(", ")));
			if (const AEIUnitAI* AI = !Party.IsEmpty() && Party[0] ? Cast<AEIUnitAI>(Party[0]->GetController()) : nullptr)
			{
				LeverTrace += FString::Printf(TEXT("; end: hero uses %d, failed %d, state %s, Use value %.1f, walks given up %d (%.0f cm, reach %.0f), approach points %d"), AI->LeverUses,
					AI->LeverUsesFailed, *AI->StateName(), Party[0]->Stats.StealValue, AI->LeverWalksGaveUp, AI->LeverGaveUpCm, AI->LeverReachCm, AI->UseApproachPoints);
			}
			J->SetStringField(TEXT("lever_smoke"), LeverTrace);
		}
		ScriptReportFields(J);
		if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			J->SetNumberField(TEXT("ai_alerts"), Net->Alerts);
			J->SetNumberField(TEXT("ai_alarms_raised"), Net->AlarmsRaised);
			J->SetNumberField(TEXT("ai_logic_switches"), Net->LogicSwitches);
			TArray<FString> On;
			for (int32 I = 0; I < 5; ++I)
			{
				if (Net->AlarmOn(I))
				{
					On.Add(FString::FromInt(I));
				}
			}
			J->SetStringField(TEXT("ai_alarms_on"), FString::Join(On, TEXT(" ")));
		}
	}
	{
		TArray<FString> Kiters;
		int32 Ranged = 0;
		for (AEIUnit* U : Units)
		{
			const AEIUnitAI* AI = U && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			Ranged += AI && U->Stats.bRanged ? 1 : 0;
			if (AI && U->Stats.bRanged)
			{
				Kiters.Add(FString::Printf(TEXT("%s(kiter %d, spells %d, class %d, fear %d)"), *U->DisplayName, AI->IsKiter(), U->Stats.bHasSpells, U->MoveClass(), AI->FearFlag()));
			}
		}
		J->SetNumberField(TEXT("npc_ranged"), Ranged);
		J->SetStringField(TEXT("npc_ranged_detail"), FString::Join(Kiters, TEXT(", ")));
	}
	{
		TArray<FString> Kinds;
		for (const TPair<FString, int32>& K : MotivationKinds)
		{
			Kinds.Add(FString::Printf(TEXT("%s:%d"), *K.Key, K.Value));
		}
		Kinds.Sort();
		J->SetStringField(TEXT("unit_logic_model_aggression"), FString::Join(Kinds, TEXT(" ")));
	}
	J->SetNumberField(TEXT("npc_suspicions_entered"), SuspEntered);
	J->SetNumberField(TEXT("npc_fears_entered"), FearsEntered);
	J->SetNumberField(TEXT("npc_fear_walks"), FearWalks);
	J->SetNumberField(TEXT("npc_fear_kites"), FearKites);
	J->SetStringField(TEXT("npc_fearful"), FString::Join(Fearful, TEXT(", ")));
	J->SetNumberField(TEXT("npc_suspicions_ended"), SuspEnded);
	J->SetNumberField(TEXT("npc_suspicious_now"), SuspNow);
	J->SetNumberField(TEXT("npc_suspicion_moves"), SuspMoves);
	J->SetNumberField(TEXT("npc_suspicion_glances"), SuspGlances);
	J->SetNumberField(TEXT("npc_suspicion_searches"), SuspSearches);
	J->SetNumberField(TEXT("npc_suspicion_nearest_cm"), SuspNearest);
	J->SetNumberField(TEXT("npc_corpses_seen"), CorpsesSeen);
	J->SetNumberField(TEXT("npc_threats_noticed"), Threats);
	if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
	{
		J->SetNumberField(TEXT("ai_help_calls"), Net->HelpCalls);
		J->SetNumberField(TEXT("ai_noises"), Net->NoisesMade);
		J->SetNumberField(TEXT("ai_noise_hearers"), Net->NoiseHearers);
		J->SetNumberField(TEXT("ai_sounds_due"), Net->SoundsDue);
	}
	J->SetNumberField(TEXT("npc_patrol_routes"), Patrollers);
	J->SetNumberField(TEXT("npc_patrol_walk"), PatrolWalk);
	J->SetNumberField(TEXT("npc_patrol_points_reached"), PatrolArrivals);
	J->SetNumberField(TEXT("npc_patrol_walked_m"), PatrolWalked / 100.0f);
	J->SetNumberField(TEXT("npc_patrol_walks_failed"), PatrolFailed);
	J->SetNumberField(TEXT("npc_patrol_waits_for_navmesh"), NavWaits);
	{
		TArray<FString> Reasons;
		for (const TPair<FString, int32>& R : FailReasons)
		{
			Reasons.Add(FString::Printf(TEXT("%s x%d"), *R.Key, R.Value));
		}
		J->SetStringField(TEXT("npc_patrol_fail_reasons"), FString::Join(Reasons, TEXT("; ")));
	}
	J->SetNumberField(TEXT("npc_patrol_mean_miss_m"), PatrolArrivals ? PatrolMissed / 100.0f / PatrolArrivals : 0.0f);
	J->SetNumberField(TEXT("npc_look_round"), Glancing);
	J->SetNumberField(TEXT("npc_fighting"), Alert);
	J->SetNumberField(TEXT("npc_dead"), Dead);
	J->SetNumberField(TEXT("npc_strikes"), Strikes);
	J->SetNumberField(TEXT("npc_shots"), Shots);
	{
		int32 WithBody = 0, Severed = 0, Disabled = 0, Wounded = 0, WoundFigures = 0;
		for (const AEIUnit* U : Units)
		{
			if (!U || U->Body.empty)
			{
				continue;
			}
			++WithBody;
			WoundFigures += U->Figure && U->Figure->WoundedParts() > 0;
			Severed += U->PartsSevered;
			for (const ei::play::BodyPart& P : U->Body.parts)
			{
				Disabled += P.state == 2;
				Wounded += P.state == 3 && P.cur < P.max;
			}
		}
		J->SetNumberField(TEXT("units_with_body_parts"), WithBody);
		J->SetNumberField(TEXT("parts_severed"), Severed);
		J->SetNumberField(TEXT("severed_limbs_thrown"), AEISeveredLimb::Thrown);
		J->SetNumberField(TEXT("parts_disabled"), Disabled);
		J->SetNumberField(TEXT("parts_wounded"), Wounded);
		// UnitWounds: figures showing a wound layer, and the layers composed.
		J->SetNumberField(TEXT("figures_showing_wounds"), WoundFigures);
		if (const UEIGameDataSubsystem* GD = UEIGameDataSubsystem::Get(this))
		{
			J->SetNumberField(TEXT("wound_layers_composed"), GD->WoundTextures);
		}
	}
	J->SetNumberField(TEXT("missiles_launched"), AEIMissile::Launched);
	J->SetNumberField(TEXT("missiles_arrived"), AEIMissile::Arrived);
	{
		int32 Ranged = 0;
		for (const AEIUnit* U : Units)
		{
			Ranged += U && U->Stats.bRanged;
		}
		J->SetNumberField(TEXT("units_ranged"), Ranged);
	}
	J->SetNumberField(TEXT("npc_hits"), Hits);
	J->SetNumberField(TEXT("npc_damage_stopped_by_worn_armour"), WornStopped);
	J->SetNumberField(TEXT("npc_strikes_timed_by_hit_frame"), FrameTimed);
	if (!Party.IsEmpty())
	{
		J->SetNumberField(TEXT("hero_hp"), Party[0]->HP);
		{
			const AEIUnit* Hero = Party[0];
			J->SetNumberField(TEXT("hero_stance"), Hero->Stance);
			J->SetNumberField(TEXT("hero_steal_value"), Hero->Stats.StealValue);
			J->SetNumberField(TEXT("hero_mana"), Hero->Mana);
			J->SetStringField(TEXT("hero_perks"), FString::Join(Hero->Stats.Perks, TEXT(",")));
			J->SetNumberField(TEXT("hero_health_perk"), Hero->Stats.HealthPerk);
			J->SetNumberField(TEXT("hero_to_hit"), Hero->Stats.ToHit);
			J->SetNumberField(TEXT("hero_parry"), Hero->Stats.Parry);
			J->SetNumberField(TEXT("hero_actions"), Hero->Stats.Actions);
			J->SetNumberField(TEXT("hero_backstab_perk"), Hero->Stats.BackstabPerk);
			J->SetNumberField(TEXT("hero_load"), Hero->Stats.Load);
			J->SetNumberField(TEXT("hero_max_load"), Hero->Stats.MaxLoad);
			J->SetBoolField(TEXT("hero_can_run"), Hero->CanRun());
			J->SetNumberField(TEXT("hero_top_speed_cm_s"), HeroTopSpeed);
			if (!SmokeFear.IsEmpty())
			{
				J->SetStringField(TEXT("fear_kind"), SmokeFear);
				J->SetStringField(TEXT("fear_states"), FearStates);
				J->SetNumberField(TEXT("fear_start_distance_cm"), FearStartDistance);
				J->SetNumberField(TEXT("fear_max_distance_cm"), FearMaxDistance);
				J->SetNumberField(TEXT("fear_hero_stopped_after_s"), FearHeroStoppedAt);
				if (const AEIUnit* T = FearTarget.Get())
				{
					J->SetStringField(TEXT("fear_target"), T->DisplayName);
					J->SetBoolField(TEXT("fear_target_alive"), T->IsAlive());
					J->SetNumberField(TEXT("fear_target_distance_cm"), FVector::Dist2D(T->GetActorLocation(), Hero->GetActorLocation()));
					if (const AEIUnitAI* AI = Cast<AEIUnitAI>(T->GetController()))
					{
						J->SetNumberField(TEXT("fear_target_flag"), AI->FearFlag());
						J->SetNumberField(TEXT("fear_target_entered"), AI->FearsEntered);
						J->SetNumberField(TEXT("fear_target_ended"), AI->FearsEnded);
						J->SetNumberField(TEXT("fear_target_walks"), AI->FearWalks);
						J->SetNumberField(TEXT("fear_target_kites"), AI->FearKites);
						J->SetNumberField(TEXT("fear_target_glances"), AI->FearGlances);
						J->SetNumberField(TEXT("fear_target_shots"), AI->Shots);
						J->SetNumberField(TEXT("fear_target_strikes"), AI->Strikes);
						J->SetStringField(TEXT("fear_target_state"), AI->StateName());
					}
				}
			}
			if (bCorpseSmoke)
			{
				J->SetStringField(TEXT("corpse_victim"), CorpseVictim);
				if (const AEIUnit* W = CorpseWatcher.Get())
				{
					J->SetStringField(TEXT("corpse_watcher"), W->DisplayName);
					if (const AEIUnitAI* AI = Cast<AEIUnitAI>(W->GetController()))
					{
						J->SetNumberField(TEXT("corpse_watcher_seen"), AI->CorpsesSeen);
						J->SetNumberField(TEXT("corpse_watcher_suspicions"), AI->SuspicionsEntered);
						J->SetNumberField(TEXT("corpse_watcher_nearest_cm"), AI->SuspicionNearest);
						J->SetStringField(TEXT("corpse_watcher_trace"), AI->SuspicionTrace);
						J->SetStringField(TEXT("corpse_watcher_state"), AI->StateName());
						CorpseQueueFields(*J);
					}
				}
			}
			if (TargetTraceId != 0)
			{
				J->SetStringField(TEXT("target_trace"), TargetTrace);
			}
			if (bNoiseSmoke)
			{
				J->SetNumberField(TEXT("noise_loudness"), NoiseLoud);
				J->SetNumberField(TEXT("noise_distance_m"), NoiseDistance);
				J->SetStringField(TEXT("noise_states"), NoiseStates);
				J->SetNumberField(TEXT("noise_suspected_after_s"), NoiseSuspectedAt);
				J->SetNumberField(TEXT("noise_suspicion_entered_after_s"), NoiseEnteredAt);
				J->SetNumberField(TEXT("noise_suspicion_ended_after_s"), NoiseEndedAt);
				if (const AEIUnit* T = NoiseTarget.Get())
				{
					J->SetStringField(TEXT("noise_target"), T->DisplayName);
					J->SetNumberField(TEXT("noise_target_hearing"), T->HearingRange());
					if (const AEIUnitAI* AI = Cast<AEIUnitAI>(T->GetController()))
					{
						J->SetNumberField(TEXT("noise_target_moves"), AI->SuspicionMoves);
						J->SetNumberField(TEXT("noise_target_glances"), AI->SuspicionGlances);
						J->SetNumberField(TEXT("noise_target_searches"), AI->SuspicionSearches);
						J->SetNumberField(TEXT("noise_target_nearest_cm"), AI->SuspicionNearest);
						J->SetStringField(TEXT("noise_target_state"), AI->StateName());
						J->SetStringField(TEXT("noise_target_trace"), AI->SuspicionTrace);
					}
				}
			}
			J->SetStringField(TEXT("backstab_victim"), BackstabVictim);
			J->SetNumberField(TEXT("backstab_victim_hp_before"), BackstabVictimHpBefore);
			if (const AEIUnit* V = BackstabTarget.Get())
			{
				J->SetNumberField(TEXT("backstab_victim_hp"), V->HP);
				J->SetBoolField(TEXT("backstab_victim_alive"), V->IsAlive());
			}
			// Hostility: who hates the party now, and how far from the theft's or backstab's victim.
			if (const AEIUnit* V = StealTarget.IsValid() ? StealTarget.Get() : BackstabTarget.Get())
			{
				TArray<TSharedPtr<FJsonValue>> Haters;
				int32 FriendsNear = 0, HostilityFights = 0, KillersNoticed = 0;
				for (const TObjectPtr<AEIUnit>& O : Units)
				{
					const AEIUnitAI* OAI = O && O != V && !O->bPlayerUnit ? Cast<AEIUnitAI>(O->GetController()) : nullptr;
					if (!OAI)
					{
						continue;
					}
					const float D = FVector::Dist2D(O->GetActorLocation(), V->GetActorLocation());
					FriendsNear += O->IsAlive() && D < 700.0f && V->RelationToSide(O->Side) == 0 ? 1 : 0;
					HostilityFights += OAI->HostilityFights;
					KillersNoticed += OAI->KillersNoticed;
					if (OAI->HatesSide(0))
					{
						TSharedPtr<FJsonObject> H = MakeShared<FJsonObject>();
						H->SetStringField(TEXT("name"), O->DisplayName);
						H->SetNumberField(TEXT("side"), O->Side);
						H->SetNumberField(TEXT("distance_to_victim_cm"), D);
						H->SetStringField(TEXT("state"), OAI->StateName());
						Haters.Add(MakeShared<FJsonValueObject>(H));
					}
				}
				J->SetArrayField(TEXT("party_haters"), Haters);
				J->SetNumberField(TEXT("victim_friends_within_7m"), FriendsNear);
				J->SetNumberField(TEXT("hostility_fights"), HostilityFights);
				J->SetNumberField(TEXT("killers_noticed"), KillersNoticed);
				if (const UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
				{
					J->SetNumberField(TEXT("hostility_spread"), Net->Spread);
					J->SetNumberField(TEXT("hostility_claims"), Net->ClaimsMade);
					J->SetNumberField(TEXT("hostility_pending"), Net->PendingClaims());
					J->SetNumberField(TEXT("hostility_witnesses"), Net->Witnesses);
					J->SetNumberField(TEXT("hostility_propagated"), Net->Propagated);
				}
			}
			if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
			{
				J->SetNumberField(TEXT("hero_backstabs"), AI->Backstabs);
				J->SetNumberField(TEXT("hero_aimed_blows"), AI->AimedBlows);
				J->SetNumberField(TEXT("hero_aimed_part_hits"), AI->AimedPartHits);
				J->SetNumberField(TEXT("hero_aim_dropped"), AI->AimDropped);
				J->SetNumberField(TEXT("hero_aim_gone_blows"), AI->AimGoneBlows);
				J->SetNumberField(TEXT("hero_backstab_damage"), AI->BackstabDamage);
			}
			J->SetNumberField(TEXT("hero_max_mana"), Hero->Stats.MaxMana);
			J->SetNumberField(TEXT("hero_health_regen"), Hero->Stats.HealthRegen);
			J->SetNumberField(TEXT("hero_mana_regen"), Hero->Stats.ManaRegen);
			J->SetNumberField(TEXT("hero_regen_steps"), Hero->RegenSteps);
			J->SetNumberField(TEXT("hero_regen_health"), Hero->RegenHealth);
			J->SetNumberField(TEXT("hero_regen_stamina"), Hero->RegenStamina);
			J->SetNumberField(TEXT("hero_stamina_spent"), Hero->StaminaSpent);
			J->SetNumberField(TEXT("hero_out_of_stamina"), Hero->OutOfStamina);
			if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
			{
				J->SetNumberField(TEXT("hero_steal_orders"), AI->StealOrders);
				J->SetNumberField(TEXT("hero_steals_done"), AI->StealsDone);
				J->SetNumberField(TEXT("hero_steal_gave_up"), AI->StealsGaveUp);
				J->SetNumberField(TEXT("hero_last_move_result"), AI->LastMoveResult);
			}
			if (AEIUnit* V = StealTarget.Get())
			{
				J->SetStringField(TEXT("steal_target"), V->DisplayName);
				J->SetNumberField(TEXT("steal_target_value"), V->Stats.StealValue);
				J->SetBoolField(TEXT("steal_target_alive"), V->IsAlive());
				J->SetNumberField(TEXT("steal_target_distance_cm"), FVector::Dist2D(V->GetActorLocation(), Hero->GetActorLocation()));
				J->SetBoolField(TEXT("steal_target_looted"), V->bLooted);
				J->SetNumberField(TEXT("steal_target_pockets_left"), V->HasPockets() ? V->Pockets().Num() : -1);
				if (const AEIUnitAI* VAI = Cast<AEIUnitAI>(V->GetController()))
				{
					J->SetBoolField(TEXT("steal_target_hates_party"), VAI->HatesSide(0));
					J->SetStringField(TEXT("steal_target_state"), VAI->StateName());
				}
			}
			J->SetNumberField(TEXT("hero_gait"), Hero->Gait());
			J->SetNumberField(TEXT("hero_move_class"), Hero->MoveClass());
			J->SetNumberField(TEXT("hero_walk_speed"), Hero->WalkSpeed);
			J->SetNumberField(TEXT("hero_turn_rate"), Hero->TurnRate);
			J->SetNumberField(TEXT("hero_rotation_rate"), Hero->GetCharacterMovement()->RotationRate.Yaw);
			J->SetNumberField(TEXT("hero_vis_factor"), Hero->VisFactor());
			J->SetNumberField(TEXT("hero_step_sound"), Hero->StepSound());
			if (UEIGameDataSubsystem* GD = UEIGameDataSubsystem::Get(this); GD && GD->IsOpen())
			{
				J->SetNumberField(TEXT("tiledesc_ground_types"), double(GD->Game().tiledesc.size()));
				FString Steps;
				for (const auto& [Id, Keys] : GD->Game().tiledesc)
				{
					const std::string Name = Keys.count("Name") && !Keys.at("Name").strings.empty() ? Keys.at("Name").strings[0] : std::string();
					Steps += FString::Printf(TEXT("%s:%s:%.2f "), UTF8_TO_TCHAR(Id.c_str()), UTF8_TO_TCHAR(Name.c_str()),
						Id.empty() || !FChar::IsDigit(Id[0]) ? 1.0f : ei::play::stepSound(GD->Game().tiledesc, std::stoi(Id)));
				}
				J->SetStringField(TEXT("tiledesc_step_sounds"), Steps);
				FString Costs;
				for (const auto& [Id, Keys] : GD->Game().tiledesc)
				{
					if (!Id.empty() && FChar::IsDigit(Id[0]))
					{
						const int32 Cost = ei::play::groundCostMul(GD->Game().tiledesc, std::stoi(Id));
						Costs += FString::Printf(TEXT("%s:%d:%.2f "), UTF8_TO_TCHAR(Id.c_str()), Cost, ei::play::stepWeight(Cost, 1024));
					}
				}
				J->SetStringField(TEXT("tiledesc_cost_muls"), Costs);
			}
			// The ground weighting in the hero's paths: a path 12 m east and
			// its cost (the distance x each area's cost; road 1, grass 2).
			if (EINavQuery::UsesGrid(this))
			{
				const FVector From = Hero->GetActorLocation();
				EINavQuery::FPath Path;
				if (EINavQuery::FindPath(this, Hero, From, From + FVector(1200.0, 0.0, 0.0), EINavQuery::FPathOptions(), Path))
				{
					J->SetNumberField(TEXT("nav_probe_length"), Path.LengthM * 100.0);
					J->SetNumberField(TEXT("nav_probe_cost"), double(Path.TurnCost));
				}
			}
			else if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
			{
				const FVector From = Hero->GetActorLocation();
				const UNavigationPath* Path = UNavigationSystemV1::FindPathToLocationSynchronously(GetWorld(), From, From + FVector(1200.0, 0.0, 0.0), const_cast<AEIUnit*>(Hero), AI->GetDefaultNavigationFilterClass());
				if (Path && Path->IsValid())
				{
					J->SetNumberField(TEXT("nav_probe_length"), Path->GetPathLength());
					J->SetNumberField(TEXT("nav_probe_cost"), Path->GetPathCost());
				}
			}
			J->SetNumberField(TEXT("hero_stance_changes"), Hero->StanceChanges);
			J->SetNumberField(TEXT("hero_stance_refusals"), Hero->StanceRefusals);
			J->SetNumberField(TEXT("hero_stance_crosses"), Hero->StanceCrosses);
			J->SetStringField(TEXT("hero_last_cross"), Hero->LastCross);
			J->SetNumberField(TEXT("hero_standing_crosses"), Hero->StandingCrosses);
			J->SetStringField(TEXT("hero_last_standing_cross"), Hero->LastStandingCross);
			J->SetBoolField(TEXT("hero_relaxed"), Hero->IsRelaxed());
			J->SetStringField(TEXT("hero_idle_clip"), Hero->StandingIdleClip());
			J->SetNumberField(TEXT("hero_limp"), Hero->LimpModifier());
			J->SetStringField(TEXT("hero_walk_clip"), Hero->StandingWalkClip());
			// AUD-36eb748: the hero's gait from rest began with its start clip, then this cycle.
			J->SetNumberField(TEXT("hero_move_starts"), Hero->MoveStartsShown);
			J->SetStringField(TEXT("hero_move_start"), Hero->LastMoveStart);
			J->SetStringField(TEXT("hero_move_start_cycle"), Hero->LastMoveStartCycle);
			{
				int32 Relaxed = 0, Crosses = 0, Living = 0;
				for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
				{
					if (It->IsAlive())
					{
						++Living;
						Relaxed += It->IsRelaxed() ? 1 : 0;
					}
					Crosses += It->StandingCrosses;
				}
				J->SetNumberField(TEXT("units_relaxed"), Relaxed);
				J->SetNumberField(TEXT("units_living"), Living);
				J->SetNumberField(TEXT("units_standing_crosses"), Crosses);
				int32 RestGlances = 0, DifficultyRolls = 0, FollowWalks = 0, PartyCallJoins = 0, SwarmEngages = 0, SwarmWaits = 0, PartyFollowWalks = 0, PartyFollowEngages = 0;
				for (TActorIterator<AEIUnitAI> It(GetWorld()); It; ++It)
				{
					RestGlances += It->RestGlances;
					DifficultyRolls += It->DifficultyRolls;
					FollowWalks += It->FollowWalks;
					PartyCallJoins += It->PartyCallJoins;
					SwarmEngages += It->SwarmEngages;
					SwarmWaits += It->SwarmWaits;
					PartyFollowWalks += It->PartyFollowWalks;
					PartyFollowEngages += It->PartyFollowEngages;
					if (It->FollowDistance() >= 0.0f)
					{
						J->SetNumberField(TEXT("follow_distance_m"), It->FollowDistance());
					}
				}
				J->SetNumberField(TEXT("ai_follow_walks"), FollowWalks);
				J->SetNumberField(TEXT("ai_party_call_joins"), PartyCallJoins);
				J->SetNumberField(TEXT("ai_swarm_engages"), SwarmEngages);
				J->SetNumberField(TEXT("ai_swarm_waits"), SwarmWaits);
				if (UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this))
				{
					J->SetNumberField(TEXT("acks_requested"), Audio->AcksRequested);
					J->SetNumberField(TEXT("reacts_requested"), Audio->ReactsRequested);
					J->SetNumberField(TEXT("reacts_unheard"), Audio->ReactsUnheard);
					J->SetNumberField(TEXT("acks_played"), Audio->AcksPlayed);
					J->SetNumberField(TEXT("acks_silent"), Audio->AcksSilent);
					J->SetNumberField(TEXT("acks_dropped"), Audio->AcksDropped);
					J->SetNumberField(TEXT("acks_queued"), Audio->AcksQueued);
					J->SetNumberField(TEXT("acks_repeated"), Audio->AcksRepeated);
					J->SetNumberField(TEXT("sfx_decoded"), Audio->SfxDecoded);
					J->SetNumberField(TEXT("sfx_missing"), Audio->SfxMissing);
					J->SetStringField(TEXT("sfx_missing_last"), Audio->LastMissing);
					J->SetNumberField(TEXT("sfx_seconds_decoded"), Audio->SfxSecondsDecoded);
					J->SetStringField(TEXT("ack_last"), Audio->LastAck);
					FString Codes;
					for (const TPair<int32, int32>& C : Audio->AcksByCode)
					{
						Codes += FString::Printf(TEXT("0x%x:%d "), C.Key, C.Value);
					}
					J->SetStringField(TEXT("acks_by_code"), Codes);
					J->SetNumberField(TEXT("ui_sounds"), Audio->UiSounds);
					J->SetStringField(TEXT("ui_sound_last"), Audio->LastUi);
					J->SetNumberField(TEXT("object_sounds"), Audio->ObjectSounds);
					J->SetNumberField(TEXT("script_fx_sounds"), Audio->ScriptFxSounds);
					J->SetNumberField(TEXT("script_fx_sources"), Audio->ScriptFxSources);
					J->SetNumberField(TEXT("script_fx_sources_deleted"), Audio->ScriptFxSourcesDeleted);
					J->SetStringField(TEXT("script_fx_last"), Audio->LastScriptFx);
					J->SetNumberField(TEXT("acks_replaced"), Audio->AcksReplaced);
					int32 GaitAcks = 0, PostureRefused = 0, RunRefused = 0, TooHigh = 0, NoPath = 0, MoveRetries = 0, Replans = 0, GoalsMoved = 0;
					for (AEIUnit* P : Party)
					{
						GaitAcks += P->GaitAcks;
						PostureRefused += P->PostureAcksRefused;
						RunRefused += P->RunRefusedAcks;
						if (const AEIUnitAI* PAI = Cast<AEIUnitAI>(P->GetController()))
						{
							TooHigh += PAI->TooHighRefusals;
							NoPath += PAI->NoPathRefusals;
							MoveRetries += PAI->GroupMoveRetries;
							Replans += PAI->MoveReplans;
							GoalsMoved += PAI->MoveGoalsMoved;
						}
					}
					J->SetNumberField(TEXT("party_gait_acks"), GaitAcks);
					J->SetNumberField(TEXT("party_posture_refused_acks"), PostureRefused);
					J->SetNumberField(TEXT("party_run_refused_acks"), RunRefused);
					J->SetNumberField(TEXT("party_too_high"), TooHigh);
					J->SetNumberField(TEXT("party_no_path"), NoPath);
					J->SetNumberField(TEXT("party_settled"), PartySettled);
					J->SetNumberField(TEXT("party_settled_cm"), PartySettledCm);
					J->SetNumberField(TEXT("party_group_move_retries"), MoveRetries);
					J->SetNumberField(TEXT("party_move_replans"), Replans);
					J->SetNumberField(TEXT("party_move_goals_moved"), GoalsMoved);
					if (const AEIPlayerController* SPC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
					{
						J->SetNumberField(TEXT("select_acks"), SPC->SelectAcks);
						J->SetNumberField(TEXT("big_attack_acks"), SPC->BigAttackAcks);
					}
					J->SetNumberField(TEXT("unit_steps"), Audio->UnitSteps);
					J->SetNumberField(TEXT("unit_crawl_steps"), Audio->UnitCrawlSteps);
					J->SetNumberField(TEXT("unit_steps_off_terrain"), Audio->UnitStepsOffTerrain);
					J->SetNumberField(TEXT("unit_voices"), Audio->UnitVoices);
					J->SetNumberField(TEXT("unit_far_skips"), Audio->UnitFar);
					J->SetNumberField(TEXT("unit_sound_missing"), Audio->UnitMissing);
					J->SetNumberField(TEXT("unit_attack_busy"), Audio->UnitAttackBusy);
					J->SetNumberField(TEXT("unit_idle_busy"), Audio->UnitIdleBusy);
					J->SetNumberField(TEXT("unit_misses"), Audio->UnitMisses);
					J->SetNumberField(TEXT("unit_village_attacks_silent"), Audio->VillageAttacksSilent);
					J->SetNumberField(TEXT("dialogue_voices_skipped"), Audio->DialogueVoicesSkipped);
					J->SetNumberField(TEXT("unit_sounds_stopped"), Audio->UnitSoundsStopped);
					J->SetNumberField(TEXT("units_heard_max"), Audio->UnitsHeard);
					J->SetStringField(TEXT("unit_sound_last"), Audio->LastUnitSound);
					J->SetBoolField(TEXT("audio_listener_set"), Audio->bListenerSet);
					FString Acts;
					for (const TPair<int32, int32>& A : Audio->UnitVoicesByAct)
					{
						Acts += FString::Printf(TEXT("%d:%d "), A.Key, A.Value);
					}
					J->SetStringField(TEXT("unit_voices_by_act"), Acts);
					J->SetStringField(TEXT("ambient_set"), Audio->AmbientSet);
					J->SetNumberField(TEXT("ambient_ticks"), Audio->AmbientTicks);
					J->SetNumberField(TEXT("ambient_loops_started"), Audio->AmbientLoopsStarted);
					J->SetNumberField(TEXT("ambient_loops_stopped"), Audio->AmbientLoopsStopped);
					J->SetNumberField(TEXT("ambient_one_shots"), Audio->AmbientOneShots);
					J->SetStringField(TEXT("ambient_top"), Audio->AmbientTop);
					FString Types;
					for (const TPair<int32, int32>& A : Audio->AmbientTypeTicks)
					{
						Types += FString::Printf(TEXT("%d:%d "), A.Key, A.Value);
					}
					J->SetStringField(TEXT("ambient_type_ticks"), Types);
					J->SetNumberField(TEXT("mob_sound_loops"), Audio->MobLoops);
					J->SetNumberField(TEXT("mob_random_sources"), Audio->MobRandomSources);
					J->SetNumberField(TEXT("mob_random_plays"), Audio->MobRandomPlays);
					J->SetNumberField(TEXT("torch_sound_loops"), Audio->TorchLoops);
					J->SetNumberField(TEXT("torch_sound_stops"), Audio->TorchStops);
					J->SetNumberField(TEXT("torch_first_id"), Audio->FirstTorchId());
					J->SetNumberField(TEXT("torch_sound_restarts"), Audio->TorchRestarts);
					J->SetNumberField(TEXT("scenario_said"), Audio->ScenarioSaid);
					J->SetNumberField(TEXT("scenario_missing"), Audio->ScenarioMissing);
					J->SetNumberField(TEXT("scenario_blocks"), Audio->ScenarioBlocks);
					J->SetNumberField(TEXT("item_sounds"), Audio->ItemSounds);
					J->SetNumberField(TEXT("impacts"), Audio->Impacts);
					J->SetNumberField(TEXT("impacts_silent"), Audio->ImpactsSilent);
					Audio->CountVoices();
					J->SetNumberField(TEXT("voices_playing"), Audio->VoicesPlaying);
					J->SetNumberField(TEXT("voices_looping"), Audio->VoicesLooping);
					J->SetNumberField(TEXT("voices_peak"), Audio->VoicesPeak);
					J->SetNumberField(TEXT("voices_max"), Audio->VoicesMax);
					J->SetNumberField(TEXT("zone_loops_held"), Audio->ZoneLoopsHeld);
					J->SetNumberField(TEXT("zone_loops_released"), Audio->ZoneLoopsReleased);
					J->SetNumberField(TEXT("zone_loops_stopped"), Audio->HeldLoopsStopped());
					J->SetNumberField(TEXT("spell_loops_started"), Audio->SpellLoopsStarted);
					J->SetNumberField(TEXT("one_shots_far"), Audio->OneShotsFar);
					if (const AEIParticles* FX = AEIParticles::Find(this))
					{
						float FireWind = 0.0f;
						ei::Vec3 FireAt{};
						J->SetNumberField(TEXT("fire_effects"), FX->FireEffects(&FireWind, &FireAt));  // CL-123
						J->SetStringField(TEXT("fire_first_at"), FString::Printf(TEXT("%.1f,%.1f,%.1f"), FireAt.x, FireAt.y, FireAt.z));
						J->SetNumberField(TEXT("fire_wind"), FireWind);
						J->SetNumberField(TEXT("fire_gain"), FX->LastFireGain);
					}
					J->SetStringField(TEXT("impact_last"), Audio->LastImpact);
					J->SetNumberField(TEXT("bored_said"), Audio->BoredSaid);
					J->SetNumberField(TEXT("bored_played"), Audio->BoredPlayed);
					J->SetNumberField(TEXT("bored_over_speech"), Audio->BoredOverSpeech);
					J->SetNumberField(TEXT("bored_gated"), Audio->BoredGated);
					J->SetStringField(TEXT("bored_last_clip"), Audio->BoredLastClip);
					J->SetNumberField(TEXT("bored_last_clip_code"), double(Audio->BoredLastClipCode));
					J->SetNumberField(TEXT("bored_last_context"), double(Audio->BoredLastContext));
					J->SetNumberField(TEXT("bored_last_mask"), Audio->BoredLastMask);
					J->SetStringField(TEXT("bored_last_wav"), Audio->BoredLastWav);
					J->SetNumberField(TEXT("bored_ticks"), Audio->BoredTicks);
					J->SetNumberField(TEXT("bored_max_counter"), Audio->BoredMaxCounter);
				}
				if (const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this))
				{
					const ei::music::System& R = Music->Rules();
					J->SetStringField(TEXT("music_track"), UTF8_TO_TCHAR(R.current().c_str()));
					J->SetStringField(TEXT("music_allod"), UTF8_TO_TCHAR(R.allod.c_str()));
					J->SetNumberField(TEXT("music_mode"), int32(R.mode));
					J->SetBoolField(TEXT("music_hold"), R.hold);
					J->SetBoolField(TEXT("music_combat"), R.combat);
					J->SetNumberField(TEXT("music_switches"), R.switches);
					J->SetNumberField(TEXT("music_fade"), R.fade());
					J->SetNumberField(TEXT("music_tracks_started"), Music->TracksStarted);
					J->SetStringField(TEXT("music_started_tracks"), Music->StartedTracks);
					J->SetNumberField(TEXT("music_tracks_missing"), Music->TracksMissing);
					J->SetNumberField(TEXT("music_tracks_failed"), Music->TracksFailed);
					J->SetNumberField(TEXT("music_decodes"), Music->Decodes);
					J->SetNumberField(TEXT("music_decoded_seconds"), Music->DecodedSeconds);
					J->SetNumberField(TEXT("music_combat_ticks"), Music->CombatTicks);
					J->SetNumberField(TEXT("music_world_ticks"), Music->WorldTicks);
					J->SetNumberField(TEXT("music_ends"), Music->Ends);
					J->SetNumberField(TEXT("music_seeks"), Music->Seeks);
					J->SetBoolField(TEXT("music_virtual"), Music->bVirtual);
					J->SetNumberField(TEXT("music_conversation_fades_out"), Music->FadeOuts);
					J->SetNumberField(TEXT("music_conversation_fades_in"), Music->FadeIns);
				}
				{
					int32 DefenceAcks = 0, Defensive = 0;
					for (AEIUnit* P : Party)
					{
						DefenceAcks += P ? P->DefenceAcks : 0;
						Defensive += P && !P->bAggressive ? 1 : 0;
					}
					J->SetNumberField(TEXT("party_defence_acks"), DefenceAcks);
					J->SetNumberField(TEXT("party_defensive"), Defensive);
					int32 Following = 0;
					for (AEIUnit* P : Party)
					{
						const AEIUnitAI* PAI = P ? Cast<AEIUnitAI>(P->GetController()) : nullptr;
						Following += PAI && PAI->PartyLeaderUnit() ? 1 : 0;
					}
					J->SetNumberField(TEXT("party_following"), Following);
				}
				J->SetNumberField(TEXT("ai_party_follow_walks"), PartyFollowWalks);
				J->SetNumberField(TEXT("ai_party_follow_engages"), PartyFollowEngages);
				if (Party.Num() > 1 && Party[0] && Party[1])
				{
					J->SetNumberField(TEXT("party_follower_distance_m"), FVector::Dist(Party[0]->GetActorLocation(), Party[1]->GetActorLocation()) / 100.0);
				}
				J->SetNumberField(TEXT("difficulty_level"), EIDifficultyLevel());
				J->SetNumberField(TEXT("difficulty_scaled_rolls"), DifficultyRolls);
				J->SetNumberField(TEXT("ai_rest_glances"), RestGlances);
				if (UEIGameDataSubsystem* RegData = UEIGameDataSubsystem::Get(this))
				{
					// config/ai.reg as read (sections; the [Logic] look-round values).
					const ei::GameData& G = RegData->Game();
					J->SetNumberField(TEXT("ai_reg_sections"), double(G.ai.size()));
					J->SetNumberField(TEXT("ai_reg_guard_stay"), G.aiValue("Logic", "GuardStayTime", -1.0f));
					J->SetNumberField(TEXT("ai_reg_sentry_stay"), G.aiValue("Logic", "SentryStayTime", -1.0f));
					J->SetNumberField(TEXT("ai_reg_guard_radius"), G.aiValue("Logic", "GuardRadius", -1.0f));
				}
				J->SetNumberField(TEXT("units_rest_entries"), AEIUnit::RestEntries);
				J->SetStringField(TEXT("units_rest_clip"), AEIUnit::LastRestClip);
				J->SetStringField(TEXT("units_rest_cross"), AEIUnit::LastRestCross);
			}
			J->SetStringField(TEXT("hero_stance_clip"), StanceClipSeen);
			J->SetNumberField(TEXT("hero_stance_speed_seen"), StanceSpeedSeen);
			if (const AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
			{
				J->SetNumberField(TEXT("hero_stood_to_strike"), AI->StoodToStrike);
			}
			int32 Sighted = 0;
			float First = -1.0f;
			for (const AEIUnit* U : Units)
			{
				if (const AEIUnitAI* AI = U ? Cast<AEIUnitAI>(U->GetController()) : nullptr)
				{
					Sighted += AI->PartySighted > 0 ? 1 : 0;
					if (AI->FirstPartySightDistance >= 0.0f)
					{
						First = First < 0.0f ? AI->FirstPartySightDistance : FMath::Min(First, AI->FirstPartySightDistance);
					}
				}
			}
			J->SetNumberField(TEXT("npcs_sighted_party"), Sighted);
			J->SetNumberField(TEXT("probe_npcs_in_sight_radius"), ProbeInRadius);
			J->SetStringField(TEXT("probe_distance_over_radius_cm"), ProbeDetail);
			J->SetNumberField(TEXT("probe_seen_standing"), ProbeSeen[0]);
			J->SetNumberField(TEXT("probe_seen_kneeling"), ProbeSeen[1]);
			J->SetNumberField(TEXT("probe_seen_crawling"), ProbeSeen[2]);
			J->SetNumberField(TEXT("probe_placed_sight_radius_cm"), ProbePlacedRadius);
			J->SetStringField(TEXT("probe_placed_seen_stand_kneel_crawl"), FString::Printf(TEXT("%d %d %d"), ProbePlaced[0], ProbePlaced[1], ProbePlaced[2]));
			J->SetNumberField(TEXT("sightings_hidden_by_stance"), AEIUnit::HiddenByStance);
			J->SetNumberField(TEXT("sight_checks"), AEIUnit::SightChecks);
			J->SetNumberField(TEXT("npc_first_party_sight_cm"), First);
		}
		J->SetNumberField(TEXT("hero_max_hp"), Party[0]->Stats.MaxHP);
		J->SetNumberField(TEXT("hero_max_mana"), Party[0]->Stats.MaxMana);
		{
			TArray<FString> PartText;
			for (const ei::play::BodyPart& P : Party[0]->Body.parts)
			{
				PartText.Add(FString::Printf(TEXT("%d:%.1f/%.1f"), P.state, P.cur, P.max));
			}
			J->SetStringField(TEXT("hero_parts"), FString::Join(PartText, TEXT(" ")));
			J->SetNumberField(TEXT("hero_leg_factor"), Party[0]->LegFactor());
			TArray<FString> Gear;
			for (int32 I = 0; I < Party[0]->Armors.Num(); ++I)
			{
				Gear.Add(FString::Printf(TEXT("%s:%.2f"), *Party[0]->Armors[I], Party[0]->ArmorWear[I]));
			}
			for (int32 I = 0; I < Party[0]->Weapons.Num(); ++I)
			{
				Gear.Add(FString::Printf(TEXT("%s:%.2f"), *Party[0]->Weapons[I], Party[0]->WeaponWear[I]));
			}
			J->SetStringField(TEXT("hero_gear_wear"), FString::Join(Gear, TEXT(", ")));
			J->SetNumberField(TEXT("hero_wear_taken"), Party[0]->WearTaken);
			J->SetNumberField(TEXT("hero_items_broken"), Party[0]->ItemsBroken);
			J->SetNumberField(TEXT("hero_items_critical"), Party[0]->ItemsCritical);
			J->SetStringField(TEXT("hero_weapon"), Party[0]->Stats.Weapon);
			J->SetNumberField(TEXT("hero_arm_factor"), Party[0]->ArmFactor());
		}
		J->SetNumberField(TEXT("hero_experience_start"), Party[0]->Stats.TotalExperience);
		J->SetNumberField(TEXT("hero_experience_total"), Party[0]->TotalExperience);
		J->SetNumberField(TEXT("hero_experience_unspent"), Party[0]->Experience);
		J->SetNumberField(TEXT("hero_experience_gains"), Party[0]->ExperienceGains);
		J->SetNumberField(TEXT("hero_flying_numbers"), Party[0]->FlyingNumbersAdded);
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(Party[0]->GetController()))
		{
			J->SetNumberField(TEXT("hero_loot_orders"), AI->LootOrders);
			J->SetNumberField(TEXT("hero_loots_taken"), AI->LootsTaken);
		}
	}
	if (const AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>())
	{
		J->SetNumberField(TEXT("corpses_looted"), GS->CorpsesLooted);
		J->SetNumberField(TEXT("items_looted"), GS->ItemsLooted);
		J->SetNumberField(TEXT("party_money"), GS->Money);
		TArray<FString> Bag;
		for (const TPair<FString, int32>& B : GS->Bag)
		{
			Bag.Add(FString::Printf(TEXT("%s x%d"), *B.Key, B.Value));
		}
		J->SetStringField(TEXT("party_bag"), FString::Join(Bag, TEXT(", ")));
		TArray<FString> Lines;
		for (const FEIMessage& M : GS->Messages)
		{
			Lines.Add(M.Text);
		}
		J->SetStringField(TEXT("messages"), FString::Join(Lines, TEXT(" | ")));
		J->SetStringField(TEXT("purse_text"), GS->MoneyText());
		J->SetNumberField(TEXT("party_bag_kinds"), GS->Bag.Num());
		J->SetNumberField(TEXT("thefts_tried"), GS->TheftsTried);
		J->SetNumberField(TEXT("thefts_worked"), GS->TheftsWorked);
		J->SetNumberField(TEXT("thefts_failed"), GS->TheftsFailed);
		J->SetNumberField(TEXT("thefts_empty"), GS->TheftsEmpty);
		J->SetNumberField(TEXT("items_stolen"), GS->ItemsStolen);
		J->SetNumberField(TEXT("money_stolen"), GS->MoneyStolen);
	}
	if (!Party.IsEmpty())
	{
		J->SetBoolField(TEXT("hero_stats_found"), Party[0]->Stats.bFound);
		J->SetStringField(TEXT("hero_layers"), FString::Join(Party[0]->Figure->Layers(), TEXT(", ")));
		J->SetStringField(TEXT("hero_portrait"), Party[0]->Figure->PortraitFigure);
		J->SetStringField(TEXT("hero_weapon_type"), Party[0]->Figure->WeaponType());
		int32 WornLayers = 0;
		for (const FEIWornLayers& W : Party[0]->Stats.Worn)
		{
			WornLayers += W.Layers.Num() / 7;
		}
		J->SetNumberField(TEXT("hero_worn_layers"), WornLayers);  // over the 4 part groups
		if (AEIUnitAI* AI = Cast<AEIUnitAI>(Party[0]->GetController()))
		{
			J->SetNumberField(TEXT("hero_strikes"), AI->Strikes);
			J->SetNumberField(TEXT("hero_hits"), AI->Hits);
			J->SetNumberField(TEXT("hero_misses_at_sound_frame"), Party[0]->MissesAtSoundFrame);  // AUD-d59c337
			J->SetNumberField(TEXT("hero_strikes_timed_by_hit_frame"), AI->ImpactsFromFrame);
			J->SetStringField(TEXT("hero_state"), AI->StateName());
		}
	}
	if (AEIUnit* T = FightTarget.Get())
	{
		J->SetStringField(TEXT("fight_target"), T->DisplayName + TEXT(" / ") + T->Figure->Template());
		J->SetNumberField(TEXT("fight_target_hp"), T->HP);
		J->SetNumberField(TEXT("fight_target_max_hp"), T->Stats.MaxHP);
		if (!Party.IsEmpty())
		{
			J->SetNumberField(TEXT("hero_target_distance_m"), FVector::Dist2D(T->GetActorLocation(), Party[0]->GetActorLocation()) / 100.0);
			J->SetNumberField(TEXT("hero_target_dz_m"), (T->GetActorLocation().Z - Party[0]->GetActorLocation().Z) / 100.0);
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(Party[0]->GetController()))
			{
				J->SetBoolField(TEXT("hero_sees_target"), AI->Sees(T));
				{
					TArray<AActor*> Seen;
					AI->GetPerceptionComponent()->GetCurrentlyPerceivedActors(UAISense_Sight::StaticClass(), Seen);
					J->SetNumberField(TEXT("hero_perceived"), Seen.Num());
					for (TObjectIterator<UAISense_Sight> SIt; SIt; ++SIt)
					{
						if (!SIt->HasAnyFlags(RF_ClassDefaultObject) && SIt->GetWorld() == GetWorld())
						{
							J->SetStringField(TEXT("sight_sense"), FEISightPeek::Describe(**SIt, AI->GetPerceptionComponent()->GetListenerId(), T));
						}
					}
					J->SetBoolField(TEXT("hero_perceives_target"), Seen.Contains(T));
					J->SetBoolField(TEXT("hero_target_hostile"), AI->IsHostile(T));
					J->SetBoolField(TEXT("hero_swarming"), AI->IsSwarming());
				}
				J->SetBoolField(TEXT("hero_noticed_hostile"), AI->HasNoticedHostile());
				J->SetNumberField(TEXT("hero_sight_radius_m"), AI->SightRadius() / 100.0f);
				{
					FVector Eyes;
					FRotator Dir;
					Party[0]->GetActorEyesViewPoint(Eyes, Dir);
					FCollisionQueryParams Params(SCENE_QUERY_STAT(EISmokeSight), true, Party[0]);
					Params.AddIgnoredActor(T);
					FHitResult Hit;
					const bool bBlocked = GetWorld()->LineTraceSingleByChannel(Hit, Eyes, T->GetActorLocation(), ECC_Visibility, Params);
					J->SetStringField(TEXT("hero_sight_block"), bBlocked ? GetNameSafe(Hit.GetActor()) + TEXT(":") + GetNameSafe(Hit.GetComponent()) : TEXT(""));
					const FVector To = (T->GetActorLocation() - Eyes).GetSafeNormal2D();
					J->SetNumberField(TEXT("hero_target_angle_deg"), FMath::RadiansToDegrees(FMath::Acos(FVector::DotProduct(To, Party[0]->GetActorForwardVector().GetSafeNormal2D()))));
				}
				J->SetNumberField(TEXT("hero_last_move_result"), AI->LastMoveResult);
				J->SetNumberField(TEXT("hero_move_status"), int32(AI->GetMoveStatus()));
			}
			J->SetNumberField(TEXT("hero_speed"), Party[0]->GetVelocity().Size2D());
		}
	}
	J->SetNumberField(TEXT("npc_hostile_to_party"), Hostile);
	const ARecastNavMesh* Recast = Nav ? Cast<ARecastNavMesh>(Nav->GetDefaultNavDataInstance()) : nullptr;
	J->SetBoolField(TEXT("navmesh"), Recast != nullptr);
	J->SetNumberField(TEXT("navmesh_tiles"), Recast ? Recast->GetNavMeshTilesCount() : 0);  // the tile pool's size
	J->SetNumberField(TEXT("navmesh_active_tiles"), Recast ? Recast->GetNumActiveTiles() : 0);
	J->SetNumberField(TEXT("navmesh_build_remaining_tasks"), Nav ? Nav->GetNumRemainingBuildTasks() : -1);
	J->SetNumberField(TEXT("navmesh_ready_s"), NavReadySeconds);
	if (Nav && !Party.IsEmpty())
	{
		// NPCs standing off the navmesh, by distance from the hero (100 m rings).
		int32 Off[4] = {0, 0, 0, 0}, All[4] = {0, 0, 0, 0};
		for (const AEIUnit* U : Units)
		{
			if (!U || U->bPlayerUnit)
			{
				continue;
			}
			const int32 Ring = FMath::Min(3, int32(FVector::Dist2D(U->GetActorLocation(), Party[0]->GetActorLocation()) / 10000.0));
			FVector Spot;
			++All[Ring];
			Off[Ring] += !EINavQuery::Project(this, U, U->GetActorLocation(), 2.0f, Spot, FVector(200.0f, 200.0f, 400.0f));
		}
		J->SetStringField(TEXT("npc_off_navmesh_by_100m_ring"), FString::Printf(TEXT("%d/%d %d/%d %d/%d %d/%d"),
			Off[0], All[0], Off[1], All[1], Off[2], All[2], Off[3], All[3]));
	}
	J->SetNumberField(TEXT("navmesh_running_tasks"), Nav ? Nav->GetNumRunningBuildTasks() : -1);
	if (Recast)
	{
		J->SetNumberField(TEXT("navmesh_tile_size_cm"), Recast->TileSizeUU);
		J->SetNumberField(TEXT("navmesh_cell_size_cm"), Recast->GetCellSize(ENavigationDataResolution::Default));
	}
	J->SetStringField(TEXT("deploy_start"), FString::Printf(TEXT("%.1f,%.1f"), DeployStart.X, DeployStart.Y));
	J->SetBoolField(TEXT("ordered"), bOrdered);
	if (bOrdered && !bFightSmoke && !Party.IsEmpty())
	{
		const FVector Now = Party[0]->GetActorLocation();
		J->SetNumberField(TEXT("order_distance_m"), FVector::Dist2D(PartyStart, OrderGoal) / 100.0);
		J->SetNumberField(TEXT("hero_moved_m"), FVector::Dist2D(PartyStart, Now) / 100.0);
		J->SetNumberField(TEXT("hero_left_to_goal_m"), FVector::Dist2D(Now, OrderGoal) / 100.0);
		J->SetNumberField(TEXT("order_age_s"), Elapsed - OrderedAt);
		const float Ground = Map->HeightAtEI(Now.X / 100.0f, -Now.Y / 100.0f) * 100.0f;
		J->SetNumberField(TEXT("hero_feet_above_terrain_cm"), Now.Z - Party[0]->GetCapsuleComponent()->GetScaledCapsuleHalfHeight() - Ground);
	}
	FString Out;
	TSharedRef<TJsonWriter<>> W = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(J, W);
	FFileHelper::SaveStringToFile(Out, *PlayLog);
	UE_LOG(LogEIPlay, Display, TEXT("EI play log: %s"), *Out);
	RequestPlaySmokeScreenshot(FPaths::ChangeExtension(PlayLog, TEXT("png")), false, false);
	PlayLog.Reset();
	FTimerHandle Quit;
	GetWorldTimerManager().SetTimer(Quit, [] { FPlatformMisc::RequestExit(false); }, 1.0f, false);
}

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
