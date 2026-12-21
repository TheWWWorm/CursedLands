// AEIPlayGameMode: the opt-in play checks (-EIPlay* flags) that SmokeTick steps through the run.
#include "EIPlayGameMode.h"
#include "EIPlayGameModeInternal.h"
#include "EIFormats_shops.h"
#include "EIGameEngine.h"

// Cached process command line; timers keep their original value captures and never retain a mode pointer.
void RequestPlaySmokeScreenshot(const FString& Name, bool bShowUI, bool bAddSuffix)
{
	static const bool bNoScreenshots = FParse::Param(FCommandLine::Get(), TEXT("EIPlayNoScreenshots"));
	// Always with the interface: the unit panel's name and numbers are Slate text, and a shot without it
	// looks like a fault in the game.
	(void)bShowUI;
	if (!bNoScreenshots) FScreenshotRequest::RequestScreenshot(Name, true, bAddSuffix);
}

void AEIPlayGameMode::StanceProbe()
{
	// Every living NPC's sight check of the hero from its eyes (no view cone),
	// standing, kneeling and crawling.
	if (Party.IsEmpty())
	{
		return;
	}
	AEIUnit* H = Party[0];
	const int32 Was = H->Stance;
	TArray<FString> Detail;
	for (AEIUnit* U : Units)
	{
		const AEIUnitAI* AI = U && U->IsAlive() && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
		const float D = AI ? FVector::Dist(U->GetActorLocation(), H->GetActorLocation()) : 0.0f;
		if (!AI || D > AI->SightRadius())
		{
			continue;
		}
		++ProbeInRadius;
		Detail.Add(FString::Printf(TEXT("%.0f/%.0f"), D, AI->SightRadius()));
		FVector Eyes;
		FRotator Dir;
		U->GetActorEyesViewPoint(Eyes, Dir);
		for (int32 S = 0; S < 3; ++S)
		{
			H->Stance = S;
			FCanBeSeenFromContext Ctx;
			Ctx.ObserverLocation = Eyes;
			Ctx.IgnoreActor = U;
			FVector At;
			int32 LoS = 0, Async = 0;
			float Strength = 0.0f;
			ProbeSeen[S] += H->CanBeSeenFrom(Ctx, At, LoS, Async, Strength) == UAISense_Sight::EVisibilityResult::Visible ? 1 : 0;
		}
	}
	ProbeDetail = FString::Join(Detail, TEXT(" "));
	// Placed: the hero 0.6 x the nearest NPC's sight radius in front of its eyes
	// (vis_factor: seen standing and kneeling, not crawling), then put back.
	AEIUnit* Near = nullptr;
	for (AEIUnit* U : Units)
	{
		if (U && U->IsAlive() && !U->bPlayerUnit && Cast<AEIUnitAI>(U->GetController())
			&& (!Near || FVector::DistSquared(U->GetActorLocation(), H->GetActorLocation()) < FVector::DistSquared(Near->GetActorLocation(), H->GetActorLocation())))
		{
			Near = U;
		}
	}
	if (Near)
	{
		const FVector Back = H->GetActorLocation();
		FVector Eyes;
		FRotator Dir;
		Near->GetActorEyesViewPoint(Eyes, Dir);
		const float R = Cast<AEIUnitAI>(Near->GetController())->SightRadius();
		H->SetActorLocation(FVector(Eyes.X, Eyes.Y, Eyes.Z) + Near->GetActorForwardVector().GetSafeNormal2D() * R * 0.6f, false, nullptr, ETeleportType::TeleportPhysics);
		for (int32 S = 0; S < 3; ++S)
		{
			H->Stance = S;
			FCanBeSeenFromContext Ctx;
			Ctx.ObserverLocation = Eyes;
			Ctx.IgnoreActor = Near;
			FVector At;
			int32 LoS = 0, Async = 0;
			float Strength = 0.0f;
			ProbePlaced[S] = H->CanBeSeenFrom(Ctx, At, LoS, Async, Strength) == UAISense_Sight::EVisibilityResult::Visible ? 1 : 0;
		}
		H->SetActorLocation(Back, false, nullptr, ETeleportType::TeleportPhysics);
		ProbePlacedRadius = R;
	}
	H->Stance = Was;
}

void AEIPlayGameMode::AutosaveLoadSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayLoadAutosave"));
	if (bOn && !bAutosaveLoadSmokeDone && !LoadedSave && Elapsed >= PlaySeconds * 0.6f)
	{
		bAutosaveLoadSmokeDone = true;
		if (UEILoadingScreen* Loading = UEILoadingScreen::Get(this)) Loading->PrepareSave(TEXT("autosave"));
		OpenCampaignLevel(TEXT("game=play?EILoad=autosave"));
	}
}

void AEIPlayGameMode::StoryFields(FJsonObject& J) const
{
	J.SetBoolField(TEXT("story_autosave_before_vm"), bAutosaveBeforeVm);
	J.SetNumberField(TEXT("story_arrival_hour"), ArrivalHourSet);
	J.SetNumberField(TEXT("story_absence_steps"), AbsenceSteps);
	if (const UEIScriptSubsystem* DeployScript = UEIScriptSubsystem::Get(this)) J.SetNumberField(TEXT("story_deploy_steps"), DeployScript->DeployStepsRun);  // CL-610
	J.SetNumberField(TEXT("story_absence_ticks"), AbsenceTicksRun);
	J.SetNumberField(TEXT("story_absence_ms"), AbsenceMs);
	J.SetNumberField(TEXT("story_absence_units"), AbsenceUnits);
	J.SetNumberField(TEXT("story_absence_moved"), AbsenceMoved);
	J.SetNumberField(TEXT("story_absence_far_moved"), AbsenceFarMoved);
	J.SetNumberField(TEXT("story_absence_died"), AbsenceDied);
	J.SetNumberField(TEXT("story_absence_hp"), AbsenceHpGained);
	J.SetNumberField(TEXT("story_absence_hp_lost"), AbsenceHpLost);
	J.SetNumberField(TEXT("story_wake_clip_seconds"), WakeClipSeconds);
	J.SetNumberField(TEXT("story_end_of_games"), EndOfGames);
	J.SetNumberField(TEXT("story_end_of_game_closed"), EndOfGameClosed);
	J.SetStringField(TEXT("story_end_of_game_title"), EndOfGameTitle);
	J.SetStringField(TEXT("story_end_of_game_text"), EndOfGameText);
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("story_world_hour"), Script->WorldHour);
		J.SetNumberField(TEXT("story_game_hours"), Script->GameHours);
		J.SetBoolField(TEXT("story_time_fixed"), Script->bTimeFixed);
		J.SetNumberField(TEXT("story_turns_done"), Script->TurnsDone);
		J.SetNumberField(TEXT("story_follow_calm_restores"), Script->FollowCalmRestores);
		J.SetNumberField(TEXT("story_vm_ticks"), Script->Ticks);
		J.SetNumberField(TEXT("story_script_fired"), Script->Fired().Num());
		J.SetNumberField(TEXT("story_step_clips"), Script->StepClips);
		J.SetNumberField(TEXT("story_last_turn_seconds"), Script->LastTurnSeconds);
		J.SetNumberField(TEXT("story_last_turn_from"), Script->LastTurnFrom);
		J.SetNumberField(TEXT("story_last_turn_yaw"), Script->LastTurnYaw);
		J.SetNumberField(TEXT("story_wormface_releases"), Script->WormfaceReleases);
		J.SetBoolField(TEXT("story_wormface_recognized"), Script->WormfaceRecognized());
		J.SetNumberField(TEXT("story_shelter_conditions"), Script->ShelterWatchConditions());
		TArray<FString> Vars;
		for (const auto& V : Script->VarList())
		{
			if (V.first.rfind("story.", 0) == 0)
			{
				Vars.Add(FString::Printf(TEXT("%s=%g"), UTF8_TO_TCHAR(V.first.c_str()), V.second));
			}
		}
		J.SetStringField(TEXT("story_vars"), FString::Join(Vars, TEXT(" ")));
		// -EIPlayVillageStage=<unit>:<topic>: authored_village_talk.gd's answer for that click.
		FString Stage, StageUnit, StageTopic;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayVillageStage="), Stage) && Stage.Split(TEXT(":"), &StageUnit, &StageTopic))
		{
			for (const AEIUnit* U : Units)
			{
				if (U && U->MobName.Equals(StageUnit, ESearchCase::IgnoreCase))
				{
					J.SetBoolField(TEXT("story_village_stage"), !Party.IsEmpty() && Script->OriginalVillageStage(Party[0], U, StageTopic));
					J.SetStringField(TEXT("story_village_partner"), U->GetActorLocation().ToCompactString());
				}
			}
			J.SetStringField(TEXT("story_village_hero"), Party.IsEmpty() ? FString() : Party[0]->GetActorLocation().ToCompactString());
			J.SetStringField(TEXT("story_village_zone"), CurrentZone);
		}
	}
	if (const UEIBriefingSubsystem* Briefings = UEIBriefingSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("story_named_requests"), Briefings->NamedRequests);
		J.SetNumberField(TEXT("story_named_queued"), Briefings->NamedQueued);
		J.SetNumberField(TEXT("story_briefings_started"), Briefings->Started);
		J.SetNumberField(TEXT("story_briefings_completed"), Briefings->Completed);
		J.SetNumberField(TEXT("story_briefings_missing"), Briefings->Missing);
		J.SetStringField(TEXT("story_briefing_started"), Briefings->LastStarted);
		J.SetStringField(TEXT("story_briefing_completed"), Briefings->LastCompleted);
		J.SetStringField(TEXT("story_briefing_active"), Briefings->ActiveVar());
	}
}

// -EIPlayDial (bDialSmoke): its clicks, out of SmokeTick (C4883 on its size).
void AEIPlayGameMode::DialSmokeTick()
{
	if (!bDialSmoke || DialSmokeStep >= 3)
	{
		return;
	}
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	const float Steps[3] = {0.4f, 0.5f, 0.55f};
	if (Hud && Hud->DialSize > 0.0f && Elapsed >= PlaySeconds * Steps[DialSmokeStep])
	{
		int32 W = 0, H = 0;
		PC->GetViewportSize(W, H);
		const float R = 56.0f * Hud->DialSize / ei::hud::DialR;
		if (DialSmokeStep == 0)
		{
			// 75 degrees on the clock: the accelerated sector.
			DialSmokeClicks += Hud->ClickHud(float(W) - FMath::Cos(FMath::DegreesToRadians(75.0f)) * R, float(H) - FMath::Sin(FMath::DegreesToRadians(75.0f)) * R) ? 1 : 0;
		}
		else if (DialSmokeStep == 1)
		{
			if (!Party.IsEmpty())
			{
				PC->SelectOnly(Party[0]);
			}
			// 11 degrees on the move dial: crawl; the pointer rests there, so the
			// shot shows its tip (the title and its description).
			const float CX = FMath::Cos(FMath::DegreesToRadians(11.0f)) * R, CY = float(H) - FMath::Sin(FMath::DegreesToRadians(11.0f)) * R;
			DialSmokeClicks += Hud->ClickHud(CX, CY) ? 1 : 0;
			PC->PlaceCursor(FMath::RoundToInt(CX), FMath::RoundToInt(CY));
		}
		else
		{
			float MX = -1.0f, MY = -1.0f;
			PC->FieldPointerAt(MX, MY);
			DialSmokeTip = FString::Printf(TEXT("%s @%.0f,%.0f"), *Hud->DialTip.Replace(TEXT("\n"), TEXT(" | ")), MX, MY);
			RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-dials.png"), true, false);
		}
		++DialSmokeStep;
	}
}

// -EIPlayMinimap (bMinimapSmoke): its steps, out of SmokeTick (C4883 on its size).
void AEIPlayGameMode::MinimapSmokeTick()
{
	if (!bMinimapSmoke || MinimapSmokeStep >= 9)
	{
		return;
	}
	AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	AEICameraPawn* Cam = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
	const float Steps[9] = {0.3f, 0.36f, 0.42f, 0.48f, 0.54f, 0.6f, 0.66f, 0.74f, 0.8f};
	if (Hud && Cam && Hud->DialSize > 0.0f && Elapsed >= PlaySeconds * Steps[MinimapSmokeStep])
	{
		int32 W = 0, H = 0;
		PC->GetViewportSize(W, H);
		ei::hud::MapLayout L;
		L.width = float(W);
		L.height = float(H);
		auto At = [&L](float X8, float Y8) { return FVector2D(L.x(X8), L.y(Y8)); };
		auto Click = [&](float X8, float Y8)
		{
			const FVector2D P = At(X8, Y8);
			MinimapSmokeClicks += Hud->ClickHud(float(P.X), float(P.Y)) ? 1 : 0;
		};
		auto State = [Hud]()
		{
			const ei::hud::Minimap& M = Hud->MinimapPanel();
			return FString::Printf(TEXT("%s/%.2f/%.2f"), M.open ? TEXT("open") : TEXT("closed"), M.slide, M.zoom);
		};
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		if (MinimapSmokeStep == 0)
		{
			MinimapSmokeStates += State();
			RequestPlaySmokeScreenshot(Base + TEXT("-minimap.png"), true, false);
		}
		else if (MinimapSmokeStep == 1)
		{
			const FVector2D P = At(790.0f, 115.0f);
			PC->PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
		}
		else if (MinimapSmokeStep == 2)
		{
			MinimapSmokeTip = Hud->MapTip.Replace(TEXT("\n"), TEXT(" | "));
			RequestPlaySmokeScreenshot(Base + TEXT("-minimaptip.png"), true, false);
			Click(790.0f, 115.0f);
			Hud->MinimapPanel().zoom = 3.0f;
		}
		else if (MinimapSmokeStep == 3)
		{
			Click(790.0f, 85.0f);
			MinimapSmokeYaw = Cam->ViewYaw();
		}
		else if (MinimapSmokeStep == 4)
		{
			MinimapSmokeStates += TEXT(",") + State();
			RequestPlaySmokeScreenshot(Base + TEXT("-minimapzoom.png"), true, false);
		}
		else if (MinimapSmokeStep == 5)
		{
			const FVector Before = Cam->GetActorLocation();
			Click(730.0f, 60.0f);
			MinimapSmokeMoved = float(FVector::Dist2D(Before, Cam->GetActorLocation()));
			bMinimapSmokeFollowing = Cam->IsFollowing();
		}
		else if (MinimapSmokeStep == 6)
		{
			Click(790.0f, 15.0f);
		}
		else if (MinimapSmokeStep == 7)
		{
			MinimapSmokeStates += TEXT(",") + State();
			RequestPlaySmokeScreenshot(Base + TEXT("-minimapclosed.png"), true, false);
		}
		else
		{
			Hud->ToggleMinimap();
			MinimapSmokeStates += TEXT(",") + State();
		}
		++MinimapSmokeStep;
	}
}

void AEIPlayGameMode::FightSmokeTick()
{
	if (bFightSmoke && !bOrdered && Elapsed >= PlaySeconds * 0.3f && !Party.IsEmpty())
	{
		// Attack the nearest living hostile, as a click on it would.
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Units)
		{
			if (U && !U->bPlayerUnit && U->IsAlive() && Map->Relation(U->Side, 0) == 2 &&
				(!Best || FVector::Dist2D(U->GetActorLocation(), Party[0]->GetActorLocation()) < FVector::Dist2D(Best->GetActorLocation(), Party[0]->GetActorLocation())))
			{
				Best = U;
			}
		}
		bOrdered = Best != nullptr;
		FightTarget = Best;
		MeleeGapSmoke(Best);
		// -EIPlayParry=<rating>: the target parries with this rating, so the hero's blows miss (AUD-d59c337).
		if (int32 Parry = 0; Best && FParse::Value(FCommandLine::Get(), TEXT("EIPlayParry="), Parry))
		{
			Best->Stats.Parry = float(Parry);
		}
		if (Best && FParse::Param(FCommandLine::Get(), TEXT("EIPlayBreak")))
		{
			// Every piece the hero wears or holds left at 0.6 durability: the next wear breaks it.
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
			AEIUnit* H = Party[0];
			for (int32 I = 0; Data && I < H->Armors.Num(); ++I)
			{
				H->ArmorWear[I] = FMath::Max(0.0f, ei::play::itemMaxDurability(*Data->Game().db, TCHAR_TO_UTF8(*H->Armors[I])) - 0.6f);
			}
			for (int32 I = 0; Data && I < H->Weapons.Num(); ++I)
			{
				H->WeaponWear[I] = FMath::Max(0.0f, ei::play::itemMaxDurability(*Data->Game().db, TCHAR_TO_UTF8(*H->Weapons[I])) - 0.6f);
			}
		}
		if (Best && FParse::Param(FCommandLine::Get(), TEXT("EIPlaySever")) && !Best->Body.empty)
		{
			// A blow far past the left arm's -5 x max severs it.
			FEIHitDamageEvent Cut;
			Cut.Damage = Best->Body.parts[2].max * 7.0f;
			Cut.HitInfo.Item = 2;
			Best->TakeDamage(Cut.Damage, Cut, nullptr, Party[0]);
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-sever.png");
			FTimerHandle Timer;
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.6f, false);
		}
		// -EIPlayDefensive: the party is Defensive (R) before the order.
		for (AEIUnit* P : Party)
		{
			P->bAggressive = P->bAggressive && !FParse::Param(FCommandLine::Get(), TEXT("EIPlayDefensive"));
		}
		// -EIPlayLeadOnly: only the hero is ordered (the others answer its call).
		const bool bLeadOnly = FParse::Param(FCommandLine::Get(), TEXT("EIPlayLeadOnly"));
		for (AEIUnit* P : Party)
		{
			if (AEIUnitAI* AI = Best && (!bLeadOnly || P == Party[0]) ? Cast<AEIUnitAI>(P->GetController()) : nullptr)
			{
				int32 Aim = -1;
				FParse::Value(FCommandLine::Get(), TEXT("EIPlayAim="), Aim);
				AI->OrderAttack(Best, Aim);
				UEIAudioSubsystem::Ack(P, ei::acks::ATTACK);  // as the click would
			}
		}
		OrderedAt = Elapsed;
	}
}

// Exact NPC camera attachment for labelled natural-motion captures. All unit behavior stays live.
void AEIPlayGameMode::TickNpcCameraSmoke(float NpcElapsed)
{
    if (!bNpcFollowRequested || !SmokeNpcFollowError.IsEmpty() || NpcElapsed < 1.0f) return;
    const auto PC = GetWorld() ? Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()) : nullptr;
    const auto Cam = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
    auto Reject = [&](const TCHAR* Why) { SmokeNpcFollowError = Why; if(Cam) Cam->Follow(nullptr); UE_LOG(LogEIPlay, Error, TEXT("EI NPC camera follow rejected: %s (requested NID %s)"), Why, *SmokeNpcFollowText); };
    if (!bNpcFollowAttached)
    {
        // Original MOB NIDs are positive uint32, not arbitrary names, actor indices or party IDs.
        bool Digits = !SmokeNpcFollowText.IsEmpty();for(TCHAR C:SmokeNpcFollowText) Digits &= C>=TEXT('0') && C<=TEXT('9');
        const uint64 Id = Digits && SmokeNpcFollowText.Len()<=10 ? FCString::Strtoui64(*SmokeNpcFollowText,nullptr,10) : 0;
        if (!Digits || Id==0 || Id>MAX_uint32) { Reject(TEXT("positive exact original MOB NID required")); return; }
        SmokeNpcFollowId = int64(Id);AEIUnit* Target=nullptr;int32 Matches=0;
        for (AEIUnit* U:Units) if(IsValid(U) && U->ScriptId==SmokeNpcFollowId) {Target=U;++Matches;}
        if (Matches!=1) { Reject(Matches==0?TEXT("NID missing from actual imported live units"):TEXT("NID is duplicated in actual imported live units")); return; }
        if (Target->bPlayerUnit || Target->SpawnIndex<0) { Reject(TEXT("target must be an original imported nonparty NPC")); return; }
        if (!Target->IsAlive()) { Reject(TEXT("target is dead")); return; }
        if (!Target->Figure || Target->Figure->Template().IsEmpty()) { Reject(TEXT("target figure is unbuilt")); return; }
        // Passive component inspection; do not call Parts(), synchronize a hidden pose, or change masks.
        TArray<USceneComponent*> NpcMeshChildren;Target->Figure->GetChildrenComponents(true,NpcMeshChildren);int32 BuiltMeshes=0;
        for (const auto Child:NpcMeshChildren) if(const auto Mesh=Cast<UStaticMeshComponent>(Child);Mesh && Mesh->IsRegistered() && Mesh->GetStaticMesh() && Mesh->GetStaticMesh()->GetRenderData() && !Mesh->GetStaticMesh()->GetRenderData()->LODResources.IsEmpty() && Mesh->GetStaticMesh()->GetRenderData()->LODResources[0].GetNumVertices()>0) ++BuiltMeshes;
        if (BuiltMeshes==0 || !Cam) { Reject(TEXT("target rendered meshes or production camera unavailable")); return; }
        SmokeNpcFollowTarget=Target;Cam->Focus(Target->GetActorLocation());Cam->Follow(Target);bNpcFollowAttached=true;
        UE_LOG(LogEIPlay, Display, TEXT("EI NPC camera attached: NID=%lld spawn=%d prototype=%s template=%s"), SmokeNpcFollowId,Target->SpawnIndex,*Target->Prototype,*Target->Figure->Template());
    }
    const auto Target=SmokeNpcFollowTarget.Get();
    if (!Target || !Target->IsAlive()) { Reject(TEXT("followed NPC expired or died; no replacement selected")); return; }
    if (!Cam || Cam->FollowedActor()!=Target) { Reject(TEXT("production camera detached from exact NPC; no forced reattachment")); return; }
    const double Now=FPlatformTime::Seconds();if(Now<NextNpcFollowSample) return;NextNpcFollowSample=Now+.1;
    if(SmokeNpcFollowSamples.Num()>=1200) { ++NpcFollowDroppedSamples;return; }
    FNpcCameraSample Row;Row.Wall=Now;const FDateTime Utc=FDateTime::UtcNow();Row.UtcUnix=double(Utc.ToUnixTimestamp())+double(Utc.GetMillisecond())/1000.0;Row.World=GetWorld()->GetTimeSeconds();Row.Position=Target->GetActorLocation();Row.Velocity=Target->GetVelocity();Row.bAlive=Target->IsAlive();Row.bHidden=Target->IsHidden();Row.bFigureVisible=Target->Figure && Target->Figure->IsVisible();Row.bFollowed=Cam->FollowedActor()==Target;
    if(Target->Figure) {Row.Clip=Target->Figure->CurrentClip();Row.ClipTime=Target->Figure->ClipTime();}SmokeNpcFollowSamples.Add(MoveTemp(Row));
}
void AEIPlayGameMode::WriteNpcCameraSmoke(FJsonObject& Out) const
{
    if(!bNpcFollowRequested) return;
    auto J=MakeShared<FJsonObject>();J->SetNumberField(TEXT("requested_nid"),double(SmokeNpcFollowId));J->SetStringField(TEXT("requested_text"),SmokeNpcFollowText);J->SetStringField(TEXT("error"),SmokeNpcFollowError);J->SetBoolField(TEXT("attached"),bNpcFollowAttached);J->SetNumberField(TEXT("dropped_samples"),NpcFollowDroppedSamples);
    const auto Target=SmokeNpcFollowTarget.Get();J->SetBoolField(TEXT("target_present"),Target!=nullptr);
    if(Target) {J->SetNumberField(TEXT("actual_nid"),double(Target->ScriptId));J->SetNumberField(TEXT("spawn_index"),Target->SpawnIndex);J->SetStringField(TEXT("prototype"),Target->Prototype);J->SetStringField(TEXT("mob_name"),Target->MobName);J->SetStringField(TEXT("template"),Target->Figure?Target->Figure->Template():FString());}
    TArray<TSharedPtr<FJsonValue>> Rows;for(const auto& Sample:SmokeNpcFollowSamples) {auto R=MakeShared<FJsonObject>();R->SetNumberField(TEXT("wall_seconds"),Sample.Wall);R->SetNumberField(TEXT("utc_unix_s"),Sample.UtcUnix);R->SetNumberField(TEXT("world_seconds"),Sample.World);auto V=[&](const TCHAR* Key,const FVector& P){TArray<TSharedPtr<FJsonValue>> A;for(double N:{double(P.X),double(P.Y),double(P.Z)})A.Add(MakeShared<FJsonValueNumber>(N));R->SetArrayField(Key,A);};V(TEXT("position_ue_cm"),Sample.Position);V(TEXT("velocity_ue_cm_s"),Sample.Velocity);R->SetStringField(TEXT("clip"),Sample.Clip);R->SetNumberField(TEXT("clip_time"),Sample.ClipTime);R->SetBoolField(TEXT("alive"),Sample.bAlive);R->SetBoolField(TEXT("actor_hidden"),Sample.bHidden);R->SetBoolField(TEXT("figure_root_visible"),Sample.bFigureVisible);R->SetBoolField(TEXT("followed_exact_target"),Sample.bFollowed);Rows.Add(MakeShared<FJsonValueObject>(R));}J->SetArrayField(TEXT("samples"),Rows);Out.SetObjectField(TEXT("npc_camera_follow"),J);
}

bool AEIPlayGameMode::TickSaveSmoke()
{
	static const bool bQuickSaveKey = FParse::Param(FCommandLine::Get(), TEXT("EIPlayQuickSaveKey"));
	if ((bSaveSmoke || bQuickSaveKey) && !LoadedSave && !bSmokeSaved && SaveSmokeDue())
	{
		bSmokeSaved = true;
		if (bQuickSaveKey && FSlateApplication::IsInitialized())
		{
			const FKeyEvent Event(EKeys::F5, FModifierKeysState(), 0, false, 0, 0);
			FSlateApplication::Get().ProcessKeyDownEvent(Event);
			GetWorldTimerManager().SetTimerForNextTick([Event] { FSlateApplication::Get().ProcessKeyUpEvent(Event); });
		}
		else QuickSave();
	}
	if (bSaveSmoke && !LoadedSave && bSmokeSaved && !bSmokeLoaded && Elapsed >= PlaySeconds * 0.8f)
	{
		bSmokeLoaded = true;
		QuickLoad();
		return true;
	}
	return false;
}

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable: 4883) // MSVC already skips optimizations for this opt-in smoke driver.
#endif
void AEIPlayGameMode::SmokeTick(float DeltaSeconds)
{
	if (SmokeLimp >= 0.0f && !Party.IsEmpty() && Party[0] && !Party[0]->Body.empty)
	{
		// Smoke: the legs stay wounded against the regeneration.
		for (ei::play::BodyPart& P : Party[0]->Body.parts)
		{
			if (P.type == 3 && P.state > 1)
			{
				P.cur = FMath::Max(P.max * FMath::Clamp(SmokeLimp, 0.0f, 1.0f), 0.0f);
			}
		}
	}
	// The first frames queue the materials' shader jobs (the terrain material
	// is large): finish them before the timeline starts, and do not count the
	// frame that waited.
	if (SmokeFrames++ < 10 && GShaderCompilingManager && GShaderCompilingManager->IsCompiling())
	{
		const double Wait = FPlatformTime::Seconds();
		GShaderCompilingManager->FinishAllCompilation();
		ShaderWaitMs += (FPlatformTime::Seconds() - Wait) * 1000.0;
		bSkipSmokeDelta = true;
		return;
	}
	if (bSkipSmokeDelta)
	{
		bSkipSmokeDelta = false;
		DeltaSeconds = FMath::Min(DeltaSeconds, 1.0f / 30.0f);
	}
	Elapsed += DeltaSeconds;
	// A split world ticks several times between draws. Sample the whole frame and its GPU timings once.
	static TWeakObjectPtr<AEIPlayGameMode> SampledMode;
	static uint32 SampledFrame = 0;
	if (Elapsed > 3.0f && (SampledMode.Get() != this || SampledFrame != GFrameNumber))
	{
		SampledMode = this;
		SampledFrame = GFrameNumber;
		FrameMsAll.Add(UEIGameEngine::ShownFrameSeconds() * 1000.0f);
		// What the player sees: the frames after the compile screen left (EIShaderWarmup).
		if (!EIShaderWarmup::Active())
		{
			const float VisibleMs = FrameMsAll.Last();
			VisibleFrameMsMax = FMath::Max(VisibleFrameMsMax, VisibleMs);
			EIShaderWarmup::NoteFrame(Elapsed, VisibleMs);
			VisibleHitches50 += VisibleMs > 50.0f ? 1 : 0;
			VisibleHitches100 += VisibleMs > 100.0f ? 1 : 0;
		}
		GameMsAll.Add(float(FPlatformTime::ToMilliseconds(GGameThreadTime)));
		RenderMsAll.Add(float(FPlatformTime::ToMilliseconds(GRenderThreadTime)));
		GpuMsAll.Add(float(FPlatformTime::ToMilliseconds(RHIGetGPUFrameCycles(0))));
		const int32 Jobs = GShaderCompilingManager ? GShaderCompilingManager->GetNumRemainingJobs() : 0;
		ShaderJobsMax = FMath::Max(ShaderJobsMax, Jobs);
		ShaderJobFrames += Jobs > 0 ? 1 : 0;
	}
	// -EIProfileGpuAt=<seconds> (diagnostic): one ProfileGPU pass tree into the log.
	float ProfileAt = -1.0f;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIProfileGpuAt="), ProfileAt) && !bGpuProfiled && Elapsed > ProfileAt)
	{
		bGpuProfiled = true;
		GEngine->Exec(GetWorld(), TEXT("ProfileGPU"));
	}
	if (!Party.IsEmpty())
	{
		HeroTopSpeed = FMath::Max(HeroTopSpeed, float(Party[0]->GetVelocity().Size2D()));
	}
	UNavigationSystemV1* Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
	if (Nav && NavReadySeconds < 0.0f && Elapsed > 1.0f && EINavQuery::Ready(this))
	{
		NavReadySeconds = Elapsed;
		SettleParty(Nav);
	}
	if (SmokeGait >= 0 && !bGaitSet && NavReadySeconds >= 0.0f)
	{
		bGaitSet = true;
		StanceProbe();
		// Select the hero as F1 would (on_off.wav, "selected"), then set the gait.
		if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			PC->SelectMember(0);
		}
		for (AEIUnit* U : Party)
		{
			U->SetGait(SmokeGait);
		}
	}
	if (bGaitFlipSmoke && NavReadySeconds >= 0.0f && !Party.IsEmpty() && Party[0] && Elapsed >= FMath::Max(NextGaitFlip, NavReadySeconds + 2.0f))
	{
		NextGaitFlip = Elapsed + 1.5f;
		Party[0]->SetGait(GaitFlips++ % 2 == 0 ? 2 : 3);
	}
	// Not again in the world a smoke save loads into: the snippet belongs to the run before it.
	if (!SmokeScript.IsEmpty() && !bSnippetRun && !LoadedSave && Elapsed >= PlaySeconds * 0.3f)
	{
		bSnippetRun = true;
		FString Text, Errors;
		UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
		if (!FFileHelper::LoadFileToString(Text, *SmokeScript))
		{
			SnippetResult = TEXT("unreadable: ") + SmokeScript;
		}
		else
		{
			if (bWalkTimestamps && Script)
			{
				WalkTimestampScript = Script;
				WalkTimestampObserver = Script->ObserveVariableAssignments(FEIOnVariableAssigned::FDelegate::CreateUObject(this, &AEIPlayGameMode::RecordWalkVariable));
				WalkDispatchBegin = CaptureWalkTimestamp();
			}
			SnippetResult = Script && Script->RunSnippet(Text, &Errors) ? TEXT("ran") : TEXT("failed: ") + Errors;
			if (bWalkTimestamps && Script) WalkDispatchEnd = CaptureWalkTimestamp();
		}
	}
	if (SmokeCameraDistance > 0.0f)
	{
		// After the camera's first tick: the original style's start (30 m, 45 degrees) would put back a view placed
		// before it. That order differed between the editor and a package, so a package shot the GitHub #293 shrine
		// at 30 m whatever -EIPlayCameraDistance asked.
		AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr);
		if (Cam && Cam->StyleStarted())
		{
			Cam->SetDistance(SmokeCameraDistance);
			Cam->Drag(FVector2D(0.0, FMath::DegreesToRadians(SmokeCameraTilt) / 0.004f));
			// -EIPlayCameraYaw=<deg>: the view's heading (screenshots past a cliff).
			float CameraYaw = 0.0f;
			if (FParse::Value(FCommandLine::Get(), TEXT("EIPlayCameraYaw="), CameraYaw))
			{
				Cam->SetYaw(CameraYaw);
			}
			if (Particles && SmokeFocusFx >= 0 && SmokeFocusFx < Particles->NumEffects())
			{
				Cam->Follow(nullptr);
				const FVector At = Particles->EffectLocation(SmokeFocusFx);
				Cam->Focus(FVector(At.X, At.Y, Map->HeightAtEI(At.X / 100.0f, -At.Y / 100.0f) * 100.0f));
			}
			FVector Water;
			if (bSmokeFocusWater && !Party.IsEmpty() && Map->NearestWaveWater(Party[0]->GetActorLocation(), Water))
			{
				Cam->Follow(nullptr);
				Cam->Focus(Water);
				SmokeFocus = FString::Printf(TEXT("%.1f %.1f %.1f"), Water.X / 100.0f, -Water.Y / 100.0f, Water.Z / 100.0f);
				// -EIPlayWade: the hero stands on the bed there (gfx_water_interaction).
				if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayWade")))
				{
					const float Ground = Map->HeightAtEI(Water.X / 100.0f, -Water.Y / 100.0f) * 100.0f;
					Party[0]->SetActorLocation(FVector(Water.X, Water.Y, Ground + Party[0]->GetCapsuleComponent()->GetScaledCapsuleHalfHeight()), false, nullptr, ETeleportType::TeleportPhysics);
				}
			}
			// -EIPlayFocusFalls: the first waterfall's drop, seen from downstream.
			if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayFocusFalls")))
			{
				for (TActorIterator<AEIWaterfalls> It(GetWorld()); It; ++It)
				{
					if (It->FirstWidth > 0.0f)
					{
						const FVector2D D = It->FirstDirection;
						const FVector2D Mid = It->FirstLip + D * 1.0;
						Cam->Follow(nullptr);
						Cam->Focus(FVector(Mid.X * 100.0, -Mid.Y * 100.0, Map->HeightAtEI(float(Mid.X), float(Mid.Y)) * 100.0f));
						Cam->SetYaw(FMath::RadiansToDegrees(FMath::Atan2(float(D.Y), float(-D.X))));
						SmokeFocus = FString::Printf(TEXT("%.1f %.1f"), Mid.X, Mid.Y);
					}
				}
			}
			FocusAtSmoke(Cam);
			if (SmokeLookUp != 0.0f && Cam->Camera)
			{
				Cam->Camera->SetRelativeRotation(FRotator(SmokeLookUp, 0.0f, 0.0f));
			}
			SmokeCameraDistance = -1.0f;
		}
	}
	// CL-989: exercise the player controller and spring arm at full zoom.
	if (FParse::Param(FCommandLine::Get(), TEXT("EIGrassKeys")) && Elapsed >= 12.f)
	{
		static TWeakObjectPtr<AEIPlayGameMode> OwnerMode;
		static int32 Step = 0, Shot = 0;
		static float Next = 0;
		static uint32 LastFrame = 0;
		APlayerController* Controller = GetWorld()->GetFirstPlayerController();
		auto* Rig = Controller ? Cast<AEICameraPawn>(Controller->GetPawn()) : nullptr;
		if (Rig && LastFrame != GFrameNumber)
		{
			LastFrame = GFrameNumber;
			if (OwnerMode.Get() != this)
			{
				OwnerMode = this;
				Rig->Follow(nullptr);
				Rig->Focus(FVector(14500, -8000, Map->HeightAtEI(145, 80) * 100.0));
				Rig->SetYaw(0);
				Rig->SetDistance(7200);
				Next = Elapsed + 4.f;
				Step = Shot = 0;
			}
			const double X = Rig->GetActorLocation().X / 100;
			if (Step == 0 && Elapsed >= Next)
			{
				Controller->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1));
				Step = 1;
			}
			else if (Step == 1 && X > 234)
			{
				Controller->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0));
				Controller->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::S, IE_Pressed, 1));
				Step = 2;
			}
			else if (Step == 2 && X < 146)
			{
				Controller->InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::S, IE_Released, 0));
				Step = 3;
			}
			if (Step && Step < 3 && Elapsed >= Next && Shot < 72)
			{
				UE_LOG(LogTemp, Display, TEXT("GrassKeys %d %d %.3f %s %s"), Shot, Step, X,
					*Rig->Camera->GetComponentLocation().ToString(), *Rig->Camera->GetComponentRotation().ToString());
				RequestPlaySmokeScreenshot(FPaths::GetPath(PlayLog) / FString::Printf(TEXT("keys%d.png"), Shot++), false, false);
				Next = Elapsed + 0.045f;
			}
		}
	}

	TickNpcCameraSmoke(Elapsed);
	// -EIPlayFocusWildlife: the camera follows the first ambient animal once one is shown.
	if (!bWildlifeFocused && Elapsed >= 1.0f && FParse::Param(FCommandLine::Get(), TEXT("EIPlayFocusWildlife")))
	{
		AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr);
		for (TActorIterator<AEIAmbientLife> It(GetWorld()); It && Cam; ++It)
		{
			FVector At;
			if (It->FirstCritter(At))
			{
				Cam->Follow(nullptr);
				Cam->Focus(At);
				SmokeFocus = FString::Printf(TEXT("%.1f %.1f"), At.X / 100.0, -At.Y / 100.0);
				bWildlifeFocused = true;
			}
		}
	}
	// -EIPlayFocusFace: the camera faces the first unit wearing its portrait head (gfx_detailed_heads).
	if (Elapsed >= 1.0f && FParse::Param(FCommandLine::Get(), TEXT("EIPlayFocusFace")))
	{
		AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr);
		// The hero first, else the first such unit.
		AEIUnit* Face = !Party.IsEmpty() && Party[0] && Party[0]->Figure && Party[0]->Figure->HasDetailedHead() ? Party[0].Get() : nullptr;
		for (TActorIterator<AEIUnit> It(GetWorld()); It && !Face; ++It)
		{
			Face = It->Figure && It->Figure->HasDetailedHead() ? *It : nullptr;
		}
		if (Cam && Face)
		{
			Cam->Follow(nullptr);
			Cam->Focus(Face->GetActorLocation());
			Cam->SetYaw(float(Face->GetActorRotation().Yaw) + FaceYaw);
			SmokeFocus = Face->Figure->Template();
		}
	}
	if (bBloodSmoke && !Party.IsEmpty() && Elapsed >= NextBlood && Elapsed >= PlaySeconds * 0.3f)
	{
		NextBlood = Elapsed + 0.5f;
		Party[0]->SprayBlood(1, 0.6f);
	}
	if (!bBloodShot && !PlayLog.IsEmpty())
	{
		// The first hit's blood: a -blood.png while the drops fly.
		for (const AEIUnit* U : Units)
		{
			if (U && U->BloodSprays > 0)
			{
				bBloodShot = true;
				FTimerHandle Timer;
				const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-blood.png");
				GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.12f, false);
				break;
			}
		}
	}
	if (bFocusFeet && !bFeetFocused && Elapsed >= PlaySeconds * 0.85f)
	{
		bFeetFocused = true;
		const AEIGroundMarks* Marks = AEIGroundMarks::Find(this);
		AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr);
		if (Marks && Cam && Marks->Footprints > 0)
		{
			const FVector At = Marks->LastFootprint;
			Cam->Follow(nullptr);
			Cam->Focus(FVector(At.X * 100.0, -At.Y * 100.0, Map->HeightAtEI(float(At.X), float(At.Y)) * 100.0));
			SmokeFocus = FString::Printf(TEXT("%.2f %.2f %.2f"), At.X, At.Y, At.Z);
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-prints.png");
			FTimerHandle Timer;
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, PlaySeconds * 0.05f, false);
		}
	}
	// -EIPlayShotAt=<s>: one shot of the view at that time (look comparisons, e.g. the water's edge).
	if (float ShotAt = -1.0f; !bViewShot && !PlayLog.IsEmpty() && FParse::Value(FCommandLine::Get(), TEXT("EIPlayShotAt="), ShotAt) && Elapsed >= ShotAt)
	{
		bViewShot = true;
		RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-view.png"), true, false);
	}
	if (!bFeetShot && !PlayLog.IsEmpty())
	{
		if (const AEIGroundMarks* Marks = AEIGroundMarks::Find(this); Marks && Marks->Footprints >= 12)
		{
			bFeetShot = true;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-feet.png");
			RequestPlaySmokeScreenshot(Shot, false, false);
		}
	}
	if (SmokeSpell != 0 && !Party.IsEmpty() && Particles && Elapsed >= PlaySeconds * 0.4f && Elapsed >= NextSmokeSpell)
	{
		NextSmokeSpell = Elapsed + 1.5f;
		FVector From;
		AEILightning* Bolts = bSmokeBolt ? AEILightning::Get(GetWorld()) : nullptr;
		if (Bolts && Party[0]->BonePoint(0, From))
		{
			const FVector To = From + Party[0]->GetActorForwardVector() * 600.0 - FVector(0.0, 0.0, 80.0);
			auto EI = [](const FVector& V) { return ei::Vec3{float(V.X / 100.0), float(-V.Y / 100.0), float(V.Z / 100.0)}; };
			Bolts->Add(EI(From), EI(To), 1.0, 1.0f, false);
			if (SmokeSpell < 0 && SmokeSpellSpawns++ == 0)
			{
				FTimerHandle Timer;
				const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-spell.png");
				GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.3f, false);
			}
		}
		// The school castings start at the cast point (0x202a the head + 1 m);
		// the rest at the body. Each cast lasts 40 ticks (2.2 s).
		const int32 Bone = SmokeSpell == 0x202a ? 2 : SmokeSpell >= 0x2027 && SmokeSpell <= 0x2029 ? 0 : 7;
		if (SmokeSpell > 0 && Particles->SpawnOn(SmokeSpell, Party[0], Bone, {0.0f, 0.0f, 0.0f}, 1.0f, 1.0f, 1.0f, 40)
			&& SmokeSpellSpawns++ == 0)
		{
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-spell.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.8f, false);
		}
	}
	if (bSmokeWisp && !Party.IsEmpty() && Particles && Particles->AddWisp(Party[0]))
	{
		++SmokeSpellSpawns;
	}
	if (bSmokeWall && !bSmokeWallCast && !Party.IsEmpty() && Particles && Map && Elapsed >= PlaySeconds * 0.4f)
	{
		// particle_system.gd "firewall": the wall across the cast direction,
		// half = (-dir.y, dir.x) x radius, on the ground at the target.
		bSmokeWallCast = true;
		const FVector Fwd = Party[0]->GetActorForwardVector().GetSafeNormal2D();
		const FVector At = Party[0]->GetActorLocation() + Fwd * 400.0;
		const ei::Vec3 AtEI{float(At.X / 100.0), float(-At.Y / 100.0), 0.0f};
		const ei::Vec3 Dir{float(Fwd.X), float(-Fwd.Y), 0.0f};
		const ei::Vec3 Half{-Dir.y * 3.0f, Dir.x * 3.0f, 0.0f};
		if (Particles->SpawnWall({AtEI.x, AtEI.y, Map->HeightAtEI(AtEI.x, AtEI.y)}, 1.0f, 1.0f, Half, 200))
		{
			++SmokeSpellSpawns;
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-spell.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 1.5f, false);
		}
	}
	if (bJournalSmoke && !bJournalOpened && Elapsed >= PlaySeconds * 0.6f)
	{
		bJournalOpened = true;
		if (AEIHUD* Hud = GetWorld()->GetFirstPlayerController() ? Cast<AEIHUD>(GetWorld()->GetFirstPlayerController()->GetHUD()) : nullptr)
		{
			Hud->SetJournal(true);
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-journal.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 1.0f, false);
		}
	}
	DialSmokeTick();
	SpellSmokeTick();
	if (bWeaponsSmoke && WeaponsSmokeStep < 5)
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		const float Steps[5] = {0.3f, 0.45f, 0.5f, 0.58f, 0.64f};
		// The hand change waits while a script blocks the hero (as the
		// remake refuses select_weapon for a blocked unit), up to 0.56.
		// The smoke's hero: the first living party member no script blocks
		// (zone1's intro blocks the protagonist), else the first.
		AEIUnit* Hero = nullptr;
		for (const TWeakObjectPtr<AEIUnit>& U : PC ? PC->PartyUnits() : NoUnits)
		{
			if (U.IsValid() && U->IsAlive() && (!Hero || (Hero->bScriptBlocked && !U->bScriptBlocked)))
			{
				Hero = U.Get();
			}
		}
		const bool bHeroBlocked = Hero && Hero->bScriptBlocked;
		const bool bWait = WeaponsSmokeStep == 2 && bHeroBlocked && Elapsed < PlaySeconds * 0.56f;
		WeaponsSmokeBlockedFrames += bWait ? 1 : 0;
		if (!bWait && Hud && Data && Data->IsOpen() && Hud->DialSize > 0.0f && Elapsed >= PlaySeconds * Steps[WeaponsSmokeStep])
		{
			int32 W = 0, H = 0;
			PC->GetViewportSize(W, H);
			auto CellCentre = [Hud, H](int32 I)
			{
				const ei::hud::Rect C = ei::hud::weaponCell(I, Hud->DialSize, float(H));
				return FVector2D(C.x + C.w * 0.5f, C.y + C.h * 0.5f);
			};
			if (WeaponsSmokeStep == 0 && Hero)
			{
				// The first weapons of the database whose inventory figure exists,
				// one per type the hero does not hold yet.
				PC->SelectOnly(Hero);
				TSet<int32> Types;
				for (const FString& Held : Hero->Weapons)
				{
					if (const ei::DbRow* R = Data->Game().db->find("weapons", ei::gear::itemId(TCHAR_TO_UTF8(*Held)).first))
					{
						Types.Add(int32(ei::Database::number(*R, "type_id", -1)));
					}
				}
				const ei::ResArchive* Redress = Data->Game().redress.get();
				for (const ei::DbRow& R : Data->Game().db->table("weapons"))
				{
					// A crafted (deconstructable) weapon is carried in a material:
					// the first of its material type with an authored layer.
					std::string Name = ei::Database::text(R, "name");
					if (ei::Database::number(R, "deconstructable", 0) != 0)
					{
						std::string Made;
						for (const ei::DbRow& M : Data->Game().db->table("materials"))
						{
							const std::string Layer = ei::gear::equipmentLayer(*Data->Game().db, nullptr, true, R, &M, "unhuma");
							if (Made.empty() && ei::lower(ei::Database::text(M, "type")) == ei::lower(ei::Database::text(R, "material_type"))
								&& Redress && Redress->has("unhuma" + Layer + ".mmp"))
							{
								Made = Name + "." + ei::lower(ei::Database::text(M, "name"));
							}
						}
						if (Made.empty())
						{
							continue;
						}
						Name = Made;
					}
					const int32 Type = int32(ei::Database::number(R, "type_id", -1));
					const ei::hud::ItemLook Look = ei::hud::weaponLook(*Data->Game().db, Data->Game().redress.get(), Name);
					if (Hero->Weapons.Num() >= ei::hud::WeaponSlotCount || Types.Contains(Type) || Look.model.empty() || !Data->Model(UTF8_TO_TCHAR(Look.model.c_str())))
					{
						continue;
					}
					if (Hero->EquipWeapon(UTF8_TO_TCHAR(Name.c_str())))
					{
						Types.Add(Type);
						++WeaponsGiven;
					}
				}
			}
			else if (WeaponsSmokeStep == 1)
			{
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-weapons.png"), false, false);
			}
			else if (WeaponsSmokeStep == 2)
			{
				const FVector2D P = CellCentre(2);
				WeaponsSmokeClicks += Hud->ClickHud(float(P.X), float(P.Y)) ? 1 : 0;
				WeaponsSmokeClickBlocked = bHeroBlocked;
			}
			else if (WeaponsSmokeStep == 3)
			{
				const FVector2D P = CellCentre(1);
				PC->PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
			}
			else
			{
				WeaponsSmokeTip = Hud->WeaponTip;
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-weapontip.png"), false, false);
			}
			++WeaponsSmokeStep;
		}
	}
	if (bTurnEaseSmoke && !Party.IsEmpty() && Party[0] && Party[0]->Figure)
	{
		AEIUnit* Hero = Party[0];
		if (TurnEaseAt < 0.0f && Elapsed >= PlaySeconds * 0.4f)
		{
			TurnEaseAt = Elapsed;
			Hero->SetActorRotation(FRotator(0.0f, Hero->GetActorRotation().Yaw + 90.0f, 0.0f));
		}
		else if (TurnEaseAt >= 0.0f && Elapsed - TurnEaseAt <= 1.2f)
		{
			// The figure's own yaw: the component's, less the -90 authored basis.
			const float Drawn = float(Hero->Figure->GetComponentRotation().Yaw) + 90.0f;
			TSharedPtr<FJsonObject> S = MakeShared<FJsonObject>();
			S->SetNumberField(TEXT("t"), Elapsed - TurnEaseAt);
			S->SetNumberField(TEXT("left"), FMath::Abs(FMath::FindDeltaAngleDegrees(float(Hero->GetActorRotation().Yaw), Drawn)));
			TurnEaseSamples.Add(MakeShared<FJsonValueObject>(S));
		}
	}
	if (bTrophySmoke && TrophySmokeStep < 4)
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
		const float Steps[4] = {0.3f, 0.4f, 0.5f, 0.6f};
		if (Hud && Data && Data->IsOpen() && GS && Hud->DialSize > 0.0f && Elapsed >= PlaySeconds * Steps[TrophySmokeStep])
		{
			if (!TrophySmokeReport) TrophySmokeReport = MakeShared<FJsonObject>();
			auto Lines = [Hud]()
			{
				TArray<TSharedPtr<FJsonValue>> Out;
				for (const FString& L : Hud->CollectedItemLines()) Out.Add(MakeShared<FJsonValueString>(L));
				return Out;
			};
			// The first two weapons of the database: one put in the bag, one picked up.
			FString Kept, Taken;
			for (const ei::DbRow& R : Data->Game().db->table("weapons"))
			{
				const FString Id = UTF8_TO_TCHAR(ei::Database::text(R, "name").c_str());
				if (Id.IsEmpty()) continue;
				if (Kept.IsEmpty()) Kept = Id;
				else if (Taken.IsEmpty() && Id != Kept) Taken = Id;
			}
			switch (TrophySmokeStep)
			{
			case 0:
				TrophySmokeReport->SetArrayField(TEXT("start"), Lines());
				TrophySmokeReport->SetNumberField(TEXT("start_messages"), GS->Messages.Num());
				TrophySmokeReport->SetNumberField(TEXT("start_money"), GS->Money);
				GS->Bag.FindOrAdd(Kept) += 1;  // in the bag, not taken in this zone
				break;
			case 1:
				TrophySmokeReport->SetArrayField(TEXT("bag_only"), Lines());
				TrophySmokeReport->SetStringField(TEXT("taken"), Data->ItemLogText(Taken, 2));
				GS->Receive({Taken, Taken, TEXT("money[50]")});
				break;
			case 2:
				TrophySmokeReport->SetArrayField(TEXT("picked"), Lines());
				TrophySmokeReport->SetNumberField(TEXT("picked_messages"), GS->Messages.Num());
				TrophySmokeReport->SetNumberField(TEXT("picked_money"), GS->Money);
				TrophySmokeReport->SetBoolField(TEXT("saved"), SaveToSlot(TEXT("trophies")));
				break;
			default:
				break;
			}
			++TrophySmokeStep;
		}
	}
	if (bLogSmoke && LogSmokeStep < 9)
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
		const float Steps[9] = {0.25f, 0.35f, 0.4f, 0.47f, 0.52f, 0.58f, 0.62f, 0.72f, 0.76f};
		if (Hud && Data && Data->IsOpen() && GS && Hud->DialSize > 0.0f && Elapsed >= PlaySeconds * Steps[LogSmokeStep])
		{
			int32 W = 0, H = 0;
			PC->GetViewportSize(W, H);
			const float K = float(H) / 600.0f;
			auto At = [W, K](float X8, float Y8) { return FVector2D(float(W) * 0.5f + (X8 - 400.0f) * K, Y8 * K); };
			auto State = [Hud]()
			{
				const ei::hud::MessageLog& L = Hud->MessageLog();
				return FString::Printf(TEXT("%s/%d/%.2f"), L.open ? TEXT("open") : TEXT("closed"), L.mode, L.slide);
			};
			if (LogSmokeStep == 0)
			{
				const ei::Database& Db = *Data->Game().db;
				TArray<FString> Specs;
				TArray<FString> Names;
				for (const TCHAR* Table : {TEXT("quick_items"), TEXT("weapons")})
				{
					int32 Taken = 0;
					for (const ei::DbRow& R : Db.table(TCHAR_TO_UTF8(Table)))
					{
						const FString Id = UTF8_TO_TCHAR(ei::Database::text(R, "name").c_str());
						// Single items (a "[n]" on a spell container names its spell).
						if (!Id.IsEmpty() && !Id.Contains(TEXT("spell")) && Taken < 8)
						{
							Specs.Add(Id);
							LogSmokeItems.Add(Id);
							Names.Add(Data->ItemLogText(Id));
							++Taken;
						}
					}
				}
				Specs.Add(TEXT("money[137]"));
				for (const FString& Spec : Specs)
				{
					LogSmokeReceived += GS->Receive({Spec});
				}
				// A line longer than the window (wrapped).
				GS->AddMessage(FString::Join(Names, TEXT(", ")), FLinearColor(FColor(0xff, 0xb3, 0x31)));
				Hud->RebuildListing();
			}
			else if (LogSmokeStep == 1)
			{
				LogSmokeStates += State();
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-log.png"), true, false);  // with the log's text widget
			}
			else if (LogSmokeStep == 2)
			{
				Hud->KeyLog(1);
			}
			else if (LogSmokeStep == 3)
			{
				LogSmokeStates += TEXT(",") + State();
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-logitems.png"), true, false);  // with the log's text widget
			}
			else if (LogSmokeStep == 4)
			{
				const FVector2D P = At(200.0f, 10.0f);
				PC->PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
			}
			else if (LogSmokeStep == 5)
			{
				LogSmokeTip = Hud->LogTip.Replace(TEXT("\n"), TEXT(" | "));
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-logtip.png"), true, false);  // with the log's text widget
			}
			else if (LogSmokeStep == 6)
			{
				const FVector2D P = At(400.0f, 10.0f);
				LogSmokeClicks += Hud->ClickHud(float(P.X), float(P.Y)) ? 1 : 0;
			}
			else if (LogSmokeStep == 7)
			{
				LogSmokeStates += TEXT(",") + State();
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-logclosed.png"), true, false);  // with the log's text widget
			}
			else
			{
				Hud->KeyLog(0);
				LogSmokeStates += TEXT(",") + State();
			}
			++LogSmokeStep;
		}
	}
	MinimapSmokeTick();
	if (bBeltSmoke && BeltSmokeStep < 8)
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		AEIPlayGameState* GS = GetWorld()->GetGameState<AEIPlayGameState>();
		const float Steps[8] = {0.3f, 0.45f, 0.5f, 0.56f, 0.64f, 0.7f, 0.76f, 0.82f};
		if (Hud && Data && Data->IsOpen() && GS && Hud->DialSize > 0.0f && Elapsed >= PlaySeconds * Steps[BeltSmokeStep])
		{
			int32 W = 0, H = 0;
			PC->GetViewportSize(W, H);
			auto CellCentre = [Hud, W, H](int32 I)
			{
				const ei::hud::Rect C = ei::hud::beltCell(I, Hud->DialSize, float(W), float(H));
				return FVector2D(C.x + C.w * 0.5f, C.y + C.h * 0.5f);
			};
			if (BeltSmokeStep == 0)
			{
				AEIUnit* Hero = nullptr;
				for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
				{
					if (U.IsValid() && U->IsAlive() && (!Hero || (Hero->bScriptBlocked && !U->bScriptBlocked)))
					{
						Hero = U.Get();
					}
				}
				const ei::Database& Db = *Data->Game().db;
				auto Shows = [&Data, &Db](const std::string& Id)
				{
					const ei::hud::ItemLook L = ei::hud::itemLook(Db, Data->Game().redress.get(), Data->Game().textures.get(), Id);
					return !L.model.empty() && Data->Model(UTF8_TO_TCHAR(L.model.c_str())) && Data->Game().loadImage(L.texture).valid();
				};
				if (Hero)
				{
					PC->SelectOnly(Hero);
					for (const ei::DbRow& R : Db.table("quick_items"))
					{
						const std::string Id = ei::Database::text(R, "name");
						if (Hero->QuickItems.Num() < 4 && Shows(Id))
						{
							Hero->QuickItems.Add(UTF8_TO_TCHAR(Id.c_str()));
							++BeltQuickGiven;
						}
					}
				}
				for (const ei::DbRow& R : Db.table("quest_items"))
				{
					const std::string Id = ei::Database::text(R, "name");
					if (BeltQuestGiven < 3 && Shows(Id))
					{
						GS->Bag.FindOrAdd(UTF8_TO_TCHAR(Id.c_str())) += 1;
						++BeltQuestGiven;
					}
				}
			}
			else if (BeltSmokeStep == 1)
			{
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-belt.png"), false, false);
			}
			else if (BeltSmokeStep == 2)
			{
				// The first wand or potion (quick kind 5 / 8) is picked; with none, cell 1 is clicked as before.
				for (int32 I = 0; I < FMath::Min(Hud->BeltItems.Num(), 4) && BeltSmokePickCell < 0; ++I)
				{
					const int32 Kind = Hud->BeltItems[I].IsEmpty() ? 0 : ei::shops::quickKind(*Data->Game().db, TCHAR_TO_UTF8(*Hud->BeltItems[I]));
					if (Kind == 5 || Kind == 8) BeltSmokePickCell = I;
				}
				const FVector2D P = CellCentre(BeltSmokePickCell >= 0 ? BeltSmokePickCell : 1);
				BeltSmokeClicks += Hud->ClickHud(float(P.X), float(P.Y)) ? 1 : 0;
			}
			else if (BeltSmokeStep == 3)
			{
				BeltSmokePicked = Hud->BeltPicked;
				const FVector2D P = CellCentre(0);
				PC->PlaceCursor(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
			}
			else if (BeltSmokeStep == 4)
			{
				BeltSmokeTip = Hud->BeltTip;
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-belttip.png"), false, false);
			}
			else if (BeltSmokeStep == 5)
			{
				if (BeltSmokePickCell >= 0)
				{
					const FVector2D P = CellCentre(BeltSmokePickCell);
					BeltSmokeClicks += Hud->ClickHud(float(P.X), float(P.Y)) ? 1 : 0;  // the same cell again cancels
				}
			}
			else if (BeltSmokeStep == 6)
			{
				BeltSmokeUnpicked = Hud->BeltPicked;
				const FVector2D P = CellCentre(4);  // the first quest item: its information opens
				BeltSmokeClicks += Hud->ClickHud(float(P.X), float(P.Y)) ? 1 : 0;
			}
			else if (BeltSmokeStep == 7)
			{
				BeltSmokeInspected = Hud->BeltInspected;
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-beltinspect.png"), false, false);
			}
			++BeltSmokeStep;
		}
	}
	if (bFacesSmoke && FacesSmokeStep < 5)
	{
		AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController());
		AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
		const float Steps[5] = {0.4f, 0.5f, 0.55f, 0.6f, 0.62f};
		if (Hud && Hud->FacesDrawn > 0 && Elapsed >= PlaySeconds * Steps[FacesSmokeStep])
		{
			int32 W = 0, H = 0;
			PC->GetViewportSize(W, H);
			ei::hud::Layout L;
			L.width = float(W);
			L.height = float(H);
			if (FacesSmokeStep < 2)
			{
				const ei::hud::Rect C = Hud->FaceCellAt(FacesSmokeStep == 0 ? Hud->FacesDrawn - 1 : 0);
				const float X = L.x(C.x + C.w * 0.5f), Y = L.y(C.y + C.h * 0.5f);
				for (int32 N = 0; N < (FacesSmokeStep == 0 ? 1 : 2); ++N)
				{
					FacesSmokeClicks += Hud->ClickHud(X, Y) ? 1 : 0;
				}
			}
			else if (FacesSmokeStep == 2)
			{
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-faces.png"), false, false);
			}
			else if (FacesSmokeStep == 3)
			{
				// Expressions: the first member is hit (pain, the red flash) and
				// ordered (a nod), the second gets the kill acknowledgement (a
				// smile), the third is out of stamina (tired) and refuses (a shake).
				TArray<AEIUnit*> Members;
				for (const TWeakObjectPtr<AEIUnit>& U : PC->PartyUnits())
				{
					if (U.IsValid() && U->IsAlive())
					{
						Members.Add(U.Get());
					}
				}
				if (Members.Num() > 0)
				{
					Members[0]->HP = FMath::Max(1.0f, Members[0]->HP - 5.0f);
					UEIAudioSubsystem::Ack(Members[0], ei::acks::MOVE);
				}
				if (Members.Num() > 1)
				{
					UEIAudioSubsystem::Ack(Members[1], ei::acks::NPC_KILL);
				}
				if (Members.Num() > 2)
				{
					Members[2]->Mana = Members[2]->Stats.MaxMana * 0.1f;
					UEIAudioSubsystem::Ack(Members[2], ei::acks::NO_PATH);
				}
			}
			else
			{
				if (const AEIPortraits* Faces = AEIPortraits::Find(GetWorld()))
				{
					FacesSmokeExpressions = Faces->ShownExpressions();
				}
				RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-expr.png"), false, false);
			}
			++FacesSmokeStep;
		}
	}
	if (bJournalOpened && SmokeJournalScroll != 0 && !bJournalScrolled && Elapsed >= PlaySeconds * 0.75f)
	{
		bJournalScrolled = true;
		if (AEIHUD* Hud = GetWorld()->GetFirstPlayerController() ? Cast<AEIHUD>(GetWorld()->GetFirstPlayerController()->GetHUD()) : nullptr)
		{
			Hud->ScrollJournal(SmokeJournalScroll);
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-journal-scroll.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 1.0f, false);
		}
	}
	if (bBackstabSmoke && !bBackstabbed && !Party.IsEmpty() && NavReadySeconds >= 0.0f && Elapsed >= PlaySeconds * 0.3f)
	{
		bBackstabbed = true;
		AEIUnit* Hero = Party[0];
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Units)
		{
			const AEIUnitAI* AI = U && U->IsAlive() && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (AI && !AI->IsAlert() && (!Best || FVector::DistSquared(U->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Hero->GetActorLocation())))
			{
				Best = U;
			}
		}
		if (Best)
		{
			const FVector Behind = Best->GetActorLocation() - Best->GetActorForwardVector().GetSafeNormal2D() * 100.0f;
			Hero->SetActorLocationAndRotation(FVector(Behind.X, Behind.Y, Hero->GetActorLocation().Z), Best->GetActorForwardVector().Rotation(), false, nullptr, ETeleportType::TeleportPhysics);
			BackstabTarget = Best;
			BackstabVictim = Best->DisplayName;
			BackstabVictimHpBefore = Best->HP;
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(Hero->GetController()))
			{
				int32 Aim = -1;
				FParse::Value(FCommandLine::Get(), TEXT("EIPlayAim="), Aim);
				AI->OrderAttack(Best, Aim);
			}
			bOrdered = true;
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-backstab.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.8f, false);
		}
	}
	// Noise: behind the nearest calm hostile unit that suspects and hears, a
	// blow's noise (2 x the hero's hearing detectability); the hero then
	// leaves, so the unit only hears it: a suspicion of 900 after 26 ticks.
	if (bNoiseSmoke && !bNoiseMade && !Party.IsEmpty() && NavReadySeconds >= 0.0f && Elapsed >= PlaySeconds * 0.3f)
	{
		bNoiseMade = true;
		AEIUnit* Hero = Party[0];
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Units)
		{
			const AEIUnitAI* AI = U && U->IsAlive() && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			if (AI && !AI->IsAlert() && AI->HasSuspicionMotive() && AI->IsHostile(Hero) && U->Stats.Hearing > 0.0f
				&& (!Best || FVector::DistSquared(U->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Hero->GetActorLocation())))
			{
				Best = U;
			}
		}
		if (Best)
		{
			NoiseLoud = Hero->Stats.HearingDetect * 2.0f;
			NoiseDistance = FMath::Min(4.0f, 0.8f * Best->Stats.Hearing * NoiseLoud);
			NoiseHeroFrom = Hero->GetActorLocation();
			const FVector Behind = Best->GetActorLocation() - Best->GetActorForwardVector().GetSafeNormal2D() * NoiseDistance * 100.0f;
			Hero->SetActorLocation(FVector(Behind.X, Behind.Y, Best->GetActorLocation().Z + 10.0f), false, nullptr, ETeleportType::TeleportPhysics);
			if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
			{
				Net->Noise(Hero, NoiseLoud);
			}
			NoiseTarget = Best;
			NoiseAt = Elapsed;
		}
	}
	if (bNoiseSmoke && NoiseAt >= 0.0f && !bNoiseHeroBack && !Party.IsEmpty())
	{
		bNoiseHeroBack = true;
		Party[0]->SetActorLocation(NoiseHeroFrom, false, nullptr, ETeleportType::TeleportPhysics);
	}
	if (const AEIUnit* T = bNoiseSmoke ? NoiseTarget.Get() : nullptr)
	{
		const AEIUnitAI* AI = Cast<AEIUnitAI>(T->GetController());
		const FString S = AI ? AI->StateName() : TEXT("none");
		if (!NoiseStates.EndsWith(S))
		{
			NoiseStates += FString::Printf(TEXT("%s%.1f:%s"), NoiseStates.IsEmpty() ? TEXT("") : TEXT(" "), Elapsed - NoiseAt, *S);
		}
		if (AI && NoiseSuspectedAt < 0.0f && AI->Suspected > 0)
		{
			NoiseSuspectedAt = Elapsed - NoiseAt;
		}
		if (S == TEXT("suspicion") && NoiseEnteredAt < 0.0f)
		{
			NoiseEnteredAt = Elapsed - NoiseAt;
		}
		if (AI && NoiseEndedAt < 0.0f && AI->SuspicionsEnded > 0)
		{
			NoiseEndedAt = Elapsed - NoiseAt;
		}
		if (!bNoiseShot && NoiseEnteredAt >= 0.0f && Elapsed - NoiseAt > NoiseEnteredAt + 2.0f)
		{
			bNoiseShot = true;
			RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-noise.png"), false, false);
		}
	}
	if (TargetTraceId != 0)
	{
		if (!TargetTraceUnit.IsValid())
		{
			for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
			{
				if (It->ScriptId == TargetTraceId)
				{
					TargetTraceUnit = *It;
					TargetTrace += FString::Printf(TEXT("%s%.2f:spawn/%d"), TargetTrace.IsEmpty() ? TEXT("") : TEXT(" "), Elapsed, It->Side);
					break;
				}
			}
		}
		if (const AEIUnit* U = TargetTraceUnit.Get())
		{
			const AEIUnitAI* AI = Cast<AEIUnitAI>(U->GetController());
			const AEIUnit* T = AI ? AI->ActTarget() : nullptr;
			const FString S = !U->IsAlive() ? FString(TEXT("dead")) : T
				? FString::Printf(TEXT("%s/%d"), *(T->MobName.IsEmpty() ? T->DisplayName : T->MobName), T->Side) : FString(TEXT("-"));
			if (S != TargetTraceLast)
			{
				TargetTraceLast = S;
				TargetTrace += FString::Printf(TEXT(" %.2f:%s"), Elapsed, *S);
			}
		}
	}
	if (!SmokeFear.IsEmpty() && !bFearPlaced && !Party.IsEmpty() && NavReadySeconds >= 0.0f && Elapsed >= PlaySeconds * 0.3f)
	{
		bFearPlaced = true;
		AEIUnit* Hero = Party[0];
		const bool bKite = SmokeFear.Equals(TEXT("kite"), ESearchCase::IgnoreCase);
		AEIUnit* Best = nullptr;
		for (AEIUnit* U : Units)
		{
			const AEIUnitAI* AI = U && U->IsAlive() && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
			// Flee: a unit without a fighting motivation, attacked by the hero; kite: a hostile ranged kiter.
			const bool bFits = AI && AI->FearFlag() >= 0 && !AI->IsAlert() && (bKite ? AI->IsKiter() && AI->CanFight() && AI->IsHostile(Hero) : !AI->CanFight());
			if (bFits && (!Best || FVector::DistSquared(U->GetActorLocation(), Hero->GetActorLocation()) < FVector::DistSquared(Best->GetActorLocation(), Hero->GetActorLocation())))
			{
				Best = U;
			}
		}
		if (Best)
		{
			const FVector Front = Best->GetActorLocation() + Best->GetActorForwardVector().GetSafeNormal2D() * 300.0f;
			Hero->SetActorLocation(FVector(Front.X, Front.Y, Best->GetActorLocation().Z + 10.0f), false, nullptr, ETeleportType::TeleportPhysics);
			FearTarget = Best;
			FearAt = Elapsed;
			if (!bKite)
			{
				if (AEIUnitAI* HeroAI = Cast<AEIUnitAI>(Hero->GetController()))
				{
					HeroAI->OrderAttack(Best);
				}
			}
			FearStartDistance = 300.0f;
			FTimerHandle Timer;
			const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-fear.png");
			GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 2.5f, false);
		}
	}
	if (const AEIUnit* T = FearTarget.Get(); T && !Party.IsEmpty())
	{
		const AEIUnitAI* AI = Cast<AEIUnitAI>(T->GetController());
		const FString S = AI ? AI->StateName() : TEXT("none");
		if (!FearStates.EndsWith(S))
		{
			FearStates += FString::Printf(TEXT("%s%.1f:%s"), FearStates.IsEmpty() ? TEXT("") : TEXT(" "), Elapsed - FearAt, *S);
		}
		if (T->IsAlive())
		{
			FearMaxDistance = FMath::Max(FearMaxDistance, float(FVector::Dist2D(T->GetActorLocation(), Party[0]->GetActorLocation())));
		}
		// Flee: after the first blow the hero stands still, so the flight plays out.
		if (!bFearHeroStopped && !SmokeFear.Equals(TEXT("kite"), ESearchCase::IgnoreCase) && T->HP < T->Stats.MaxHP)
		{
			bFearHeroStopped = true;
			FearHeroStoppedAt = Elapsed - FearAt;
			if (AEIUnitAI* HeroAI = Cast<AEIUnitAI>(Party[0]->GetController()))
			{
				HeroAI->OrderMove(Party[0]->GetActorLocation(), false);
			}
		}
	}
	if (SmokeAlarm >= 0 && !bAlarmRaised && !LoadedSave && !Party.IsEmpty() && NavReadySeconds >= 0.0f && Elapsed >= PlaySeconds * 0.3f)
	{
		bAlarmRaised = true;
		if (UEIHostilitySubsystem* Net = UEIHostilitySubsystem::Get(this))
		{
			Net->RaiseAlarm(SmokeAlarm, Party[0]->GetActorLocation(), true);
			for (const AEIUnit* U : Units)
			{
				const AEIUnitAI* AI = U && !U->bPlayerUnit ? Cast<AEIUnitAI>(U->GetController()) : nullptr;
				if (AI && AI->LogicIdx == SmokeAlarm && SmokeAlarm > 0)
				{
					AlarmStartDistances += FString::Printf(TEXT("%s%s %.0f"), AlarmStartDistances.IsEmpty() ? TEXT("") : TEXT(", "), *U->DisplayName,
						FVector::Dist2D(U->GetActorLocation(), Net->AlarmPoint(SmokeAlarm)));
				}
			}
		}
	}
	if (bLeverSmoke && !Party.IsEmpty() && Map)
	{
		AEICameraPawn* Cam = Cast<AEICameraPawn>(GetWorld()->GetFirstPlayerController() ? GetWorld()->GetFirstPlayerController()->GetPawn() : nullptr);
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		if (!SmokeLever.IsValid() && LeverShots == 0 && Elapsed >= PlaySeconds * 0.25f)
		{
			float Best = 0.0f;
			for (const TPair<int64, TObjectPtr<AEILever>>& L : Map->AllLevers())
			{
				const bool bCandidate = L.Value && (!bLeverUse || L.Value->IsUsable());
				const float D = bCandidate ? float(FVector::Dist2D(L.Value->GetActorLocation(), Party[0]->GetActorLocation())) : -1.0f;
				if (D >= 0.0f && (!SmokeLever.IsValid() || D < Best))
				{
					SmokeLever = L.Value.Get();
					Best = D;
				}
			}
			if (SmokeLever.IsValid() && Cam)
			{
				Cam->Follow(nullptr);
				Cam->Focus(SmokeLever->GetActorLocation());
				Cam->SetDistance(900.0f);
				LeverTrace = FString::Printf(TEXT("%s %.0f cm from the hero, t %.2f"), *SmokeLever->ObjectName, Best, SmokeLever->FigureT());
				FTimerHandle Timer;
				const FString Shot = Base + TEXT("-lever-before.png");
				GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.8f, false);
				++LeverShots;
			}
		}
		if (AEILever* L = SmokeLever.Get())
		{
			if (bLeverUse && !bLeverOrdered && Elapsed >= PlaySeconds * 0.3f)
			{
				bLeverOrdered = true;
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(Party[0]->GetController()))
				{
					AI->OrderUseLever(L, true);
					LeverTrace += TEXT("; the hero ordered to use it");
				}
			}
			if (LeverAt < 0.0f && !bLeverUse && Elapsed >= PlaySeconds * 0.3f)
			{
				LeverTicks = L->SetState(-1);
			}
			if (LeverAt < 0.0f && L->Switches > 0)
			{
				LeverAt = Elapsed;
				LeverTicks = L->LastSwitchTicks();
				const AEIUnitAI* AI = Cast<AEIUnitAI>(Party[0]->GetController());
				LeverTrace += FString::Printf(TEXT("; switched to %d over %.0f ticks at %.1f s, hero %.0f cm from it, uses %d, failed %d, enabled %d"), L->State(), LeverTicks, Elapsed,
					FVector::Dist2D(Party[0]->GetActorLocation(), L->GetActorLocation()), AI ? AI->LeverUses : 0, AI ? AI->LeverUsesFailed : 0, L->Rules.enabled ? 1 : 0);
			}
			const float Since = LeverAt >= 0.0f ? (Elapsed - LeverAt) / ei::play::LogicTick : -1.0f;
			if (LeverShots == 1 && Since >= (LeverTicks + 1.0f) * 0.5f)
			{
				LeverTrace += FString::Printf(TEXT("; midway t %.2f%s"), L->FigureT(), L->IsMoving() ? TEXT(" moving") : TEXT(""));
				RequestPlaySmokeScreenshot(Base + TEXT("-lever-mid.png"), false, false);
				++LeverShots;
			}
			if (LeverShots == 2 && Since >= LeverTicks + 1.0f + 10.0f)
			{
				LeverTrace += FString::Printf(TEXT("; after t %.2f%s"), L->FigureT(), L->IsMoving() ? TEXT(" moving") : TEXT(""));
				RequestPlaySmokeScreenshot(Base + TEXT("-lever.png"), false, false);
				++LeverShots;
			}
		}
	}
	if (bCorpseSmoke && !bCorpseMade && !LoadedSave && NavReadySeconds >= 0.0f && Elapsed >= PlaySeconds * 0.3f)
	{
		bCorpseMade = true;
		for (AEIUnit* V : Units)
		{
			AEIUnit* Watcher = nullptr;
			for (AEIUnit* O : Units)
			{
				const AEIUnitAI* OAI = V && V->IsAlive() && !V->bPlayerUnit && O && O != V && O->IsAlive() && !O->bPlayerUnit ? Cast<AEIUnitAI>(O->GetController()) : nullptr;
				if (OAI && OAI->WatchesCorpses() && OAI->HasSuspicionMotive() && O->RelationToSide(V->Side) == 0 && OAI->Sees(V))
				{
					Watcher = O;
					break;
				}
			}
			if (Watcher)
			{
				CorpseWatcher = Watcher;
				CorpseFirst = V;
				CorpseVictim = V->DisplayName;
				CorpseAt = Elapsed;
				V->TakeDamage(1e6f, FDamageEvent(), nullptr, nullptr);
				break;
			}
		}
	}
	CorpseQueueSmoke();
	TrapSmoke();
	RevengeSmoke();
	// Theft: the nearest living unit not of the party, n orders one after another.
	if (SmokeSteals > 0 && !Party.IsEmpty() && Elapsed >= PlaySeconds * 0.3f)
	{
		AEIUnit* Hero = Party[0];
		AEIUnitAI* HeroAI = Cast<AEIUnitAI>(Hero->GetController());
		if (!StealTarget.IsValid() && StealOrdersGiven == 0)
		{
			if (SmokeStealValue >= 0.0f)
			{
				Hero->Stats.StealValue = SmokeStealValue;
			}
			float Best = 0.0f;
			for (AEIUnit* U : Units)
			{
				const float D = U && U->IsAlive() && !U->bPlayerUnit ? FVector::DistSquared(U->GetActorLocation(), Hero->GetActorLocation()) : -1.0f;
				if (D >= 0.0f && (!StealTarget.IsValid() || D < Best))
				{
					StealTarget = U;
					Best = D;
				}
			}
		}
		if (HeroAI && StealTarget.IsValid() && StealOrdersGiven < SmokeSteals && HeroAI->StealsDone == StealOrdersGiven && HeroAI->StateName() != TEXT("loot"))
		{
			HeroAI->OrderSteal(StealTarget.Get(), false);
			++StealOrdersGiven;
			bOrdered = true;
		}
		if (HeroAI && !bStealShot && HeroAI->StealsDone > 0)
		{
			bStealShot = true;
			RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-steal.png"), false, false);
		}
	}
	// The hero moving in a stance: its clip and speed, and a "-stance" screenshot.
	if (!bStanceShot && bOrdered && !Party.IsEmpty() && Party[0]->Stance != 0 && Party[0]->GetVelocity().Size2D() > 10.0f && Elapsed > OrderedAt + 1.0f)
	{
		bStanceShot = true;
		StanceClipSeen = Party[0]->Figure->CurrentClip();
		StanceSpeedSeen = Party[0]->GetVelocity().Size2D();
		RequestPlaySmokeScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-stance.png"), false, false);
	}
	// The first missile: a "-shot" screenshot while it flies.
	if (!bShotShot && AEIMissile::Launched > 0)
	{
		bShotShot = true;
		const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-shot.png");
		FTimerHandle Timer;
		GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.1f, false);
	}
	// The first experience gain: a "-xp" screenshot while its number floats.
	if (!bXpShot && !Party.IsEmpty() && Party[0]->ExperienceGains > 0)
	{
		bXpShot = true;
		const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-xp.png");
		FTimerHandle Timer;
		GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 1.4f, false);
	}
	FightSmokeTick();
	// After the fight: the hero loots the bodies within 30 m one by one, as clicks would.
	AEIUnitAI* HeroAI = !Party.IsEmpty() ? Cast<AEIUnitAI>(Party[0]->GetController()) : nullptr;
	if (bFightSmoke && bOrdered && HeroAI && HeroAI->StateName() == TEXT("idle") && Elapsed > OrderedAt + 1.0f)
	{
		AEIUnit* Body = nullptr;
		for (AEIUnit* U : Units)
		{
			if (U && U->IsLootable() && FVector::Dist2D(U->GetActorLocation(), Party[0]->GetActorLocation()) < 3000.0f &&
				(!Body || FVector::Dist2D(U->GetActorLocation(), Party[0]->GetActorLocation()) < FVector::Dist2D(Body->GetActorLocation(), Party[0]->GetActorLocation())))
			{
				Body = U;
			}
		}
		if (Body)
		{
			HeroAI->OrderLoot(Body, false);
		}
	}
	if (!bLootShot && HeroAI && HeroAI->LootsTaken > 0)
	{
		bLootShot = true;
		const FString Shot = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-loot.png");
		FTimerHandle Timer;
		GetWorldTimerManager().SetTimer(Timer, [Shot] { RequestPlaySmokeScreenshot(Shot, false, false); }, 0.5f, false);
	}
	if (!bFightSmoke && !bOrdered && Elapsed >= PlaySeconds * 0.4f && !Party.IsEmpty() && Nav)
	{
		// Order the party 8-14 m away, running, as a player double click would.
		FVector Goal;
		const FVector From = Party[0]->GetActorLocation();
		// -EIPlaySwarm=<0|1|2>: to the nearest hostile, as a swarm (1, a Ctrl
		// ground click; 2 running) or a plain move (0).
		int32 SmokeSwarm = -1;
		FParse::Value(FCommandLine::Get(), TEXT("EIPlaySwarm="), SmokeSwarm);
		AEIUnit* Nearest = nullptr;
		for (AEIUnit* U : SmokeSwarm >= 0 ? Units : TArray<AEIUnit*>())
		{
			if (U && !U->bPlayerUnit && U->IsAlive() && Map->Relation(U->Side, 0) == 2 &&
				(!Nearest || FVector::Dist2D(U->GetActorLocation(), From) < FVector::Dist2D(Nearest->GetActorLocation(), From)))
			{
				Nearest = U;
			}
		}
		if (Nearest)
		{
			bOrdered = EINavQuery::Project(this, nullptr, Nearest->GetActorLocation(), 3.0f, Goal, FVector(300.0, 300.0, 1000.0));
		}
		// -EIPlayFollow: the others follow the hero (the F order), which alone moves.
		const bool bFollowSmoke = FParse::Param(FCommandLine::Get(), TEXT("EIPlayFollow"));
		for (int32 I = 1; bOrdered && bFollowSmoke && !LoadedSave && I < Party.Num(); ++I)
		{
			if (AEIUnitAI* AI = Cast<AEIUnitAI>(Party[I]->GetController()))
			{
				AI->OrderFollow(Party[0]);
				// -EIPlayFollowerCrawl: a follower that cannot keep up (the swarm's wait).
				if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayFollowerCrawl")))
				{
					Party[I]->SetStance(ei::play::StanceCrawl, false);
				}
			}
		}
		if (bOrdered && SmokeSwarm >= 0)
		{
			FightTarget = Nearest;  // its fight_target_* fields
			OrderGoal = Goal;
			OrderedAt = Elapsed;
			PartyStart = From;
			for (int32 I = 0; I < (bFollowSmoke ? 1 : Party.Num()); ++I)
			{
				const FVector2D O = AEIPlayerController::GroupOffset(I);
				AEIUnitAI* AI = Cast<AEIUnitAI>(Party[I]->GetController());
				if (AI && SmokeSwarm >= 1)
				{
					// 2: a double click (running).
					AI->OrderSwarm(OrderGoal + FVector(O.X, -O.Y, 0.0f), OrderGoal, SmokeSwarm == 2);
				}
				else if (AI)
				{
					AI->OrderMove(OrderGoal + FVector(O.X, -O.Y, 0.0f), false);
				}
			}
		}
		else if (bSmokeMoveTo)
		{
			// nearest_walkable's default on the grid: it knows the whole map from the start.
			const FVector MoveTo = FVector(SmokeMoveTo.X * 100.0, -SmokeMoveTo.Y * 100.0, From.Z);
			bOrdered = EINavQuery::Project(this, nullptr, MoveTo, 6.0f, Goal, FVector(100.0, 100.0, 1000.0));
			// A click on closed ground is still an order: find_path relocates its goal.
			if (!bOrdered && EINavQuery::UsesGrid(this))
			{
				UE_LOG(LogEIPlay, Warning, TEXT("EI play: no walkable cell within 6 m of %s"), *SmokeMoveTo.ToString());
				Goal = MoveTo;
				bOrdered = true;
			}
		}
		for (int32 Try = 0; Try < 50 && !bOrdered; ++Try)
		{
			if (EINavQuery::RandomPoint(this, Party[0], From, 14.0f, Goal) && FVector::Dist2D(Goal, From) > 800.0f)
			{
				bOrdered = true;
				break;
			}
		}
		if (bOrdered && SmokeSwarm < 0)
		{
			for (int32 I = 1; bFollowSmoke && !LoadedSave && I < Party.Num(); ++I)
			{
				if (AEIUnitAI* AI = Cast<AEIUnitAI>(Party[I]->GetController()))
				{
					AI->OrderFollow(Party[0]);
				}
			}
			OrderGoal = Goal;
			OrderedAt = Elapsed;
			PartyStart = From;
			for (int32 I = 0; I < (bFollowSmoke ? 1 : Party.Num()); ++I)
			{
				const FVector2D O = AEIPlayerController::GroupOffset(I);
				// A double-click (run) order, unless -EIPlayGait keeps a walk or a stance.
				Party[I]->MoveTo(OrderGoal + FVector(O.X, -O.Y, 0.0f), SmokeGait < 0 || SmokeGait == 3);
				UEIAudioSubsystem::Ack(Party[I], ei::acks::MOVE);
			}
		}
		else if (!bOrdered)
		{
			OrderedAt = -1.0f;
		}
	}
	if (TickSaveSmoke()) return;
	if (Elapsed < PlaySeconds)
	{
		return;
	}
	WriteSmokeReport(Nav);
}

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
