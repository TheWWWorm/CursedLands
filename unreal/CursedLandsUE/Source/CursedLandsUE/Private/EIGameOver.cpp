// Single-player game over (game/session.gd check_party_defeat, sp_game_over,
// script_game_over; ui/game_hud.gd _show_game_over) on AEIPlayGameMode.
#include "EISaveScreens.h"
#include "EIPlayGameMode.h"
#include "EIServer.h"
#include "EILmp.h"

#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EIGameData.h"
#include "EIMapActor.h"
#include "EIWaterfalls.h"
#include "EIWaterMist.h"
#include "EngineUtils.h"
#include "EIDeathNotice.h"
#include "EIGameplaySettings.h"
#include "EIMessageBox.h"
#include "EIPlayerController.h"
#include "EIFormats_talk.h"
#include "EIMovieSubsystem.h"
#include "EIPlayGameState.h"
#include "EIUnitAI.h"
#include "EISaveGame.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EIUnrealConvert.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "EIMenuGameMode.h"
#include "Misc/FileHelper.h"
#include "UnrealClient.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EIViewportSmoke.h"
#include "EIHireSmoke.h"
#include "EIHUD.h"
#include "EIFrameGenSmoke.h"
#include "EIMarksPauseSmoke.h"
#include "EIParticles.h"
#include "EIFigureComponent.h"

bool AEIPlayGameMode::MainHeroDead() const
{
	for (const TObjectPtr<AEIUnit>& U : Party)
	{
		if (U && U->MercNumber < 0 && U->IsAlive())
		{
			return false;
		}
	}
	return true;
}

void AEIPlayGameMode::CheckLoadedPartyDefeat()
{
	// Session.check_party_defeat: the host of a solo game only (a network game has its own rules: HeroFell), never in
	// a multiplayer LMP game; at least one party unit (pets aside) and none alive. The loaded game asks it once its
	// loading cover is down (StartPlay's ticker), so the box is never opened beneath the cover (CL-252).
	if (bGameOver || EILmp::Active(this) || EICoopSessionIdentity::MenuSession() || GetWorld()->GetNetMode() != NM_Standalone)
	{
		return;
	}
	bool bFound = false;
	for (const TObjectPtr<AEIUnit>& U : Party)
	{
		if (!IsValid(U) || U->bPet) continue;
		bFound = true;
		if (U->IsAlive()) return;
	}
	if (bFound)
	{
		GameOver(TEXT("game_over"), TEXT("game_over_msg"), false);
	}
}

bool AEIPlayGameMode::ReviveHelperPresent(const AEIUnit* Fallen) const
{
	// The game-over notice waits while a companion can still help the hero up (the Lost in Astral pair: Kel tends
	// Kir). It shows once nobody is left to help; the last death ends the game as before.
	return Party.ContainsByPredicate([Fallen](const TObjectPtr<AEIUnit>& U) { return U && U->CanHelpUp(Fallen); });
}

void AEIPlayGameMode::HeroFalling(AEIUnit* Unit, float ClipSeconds)
{
	if (Unit && Party.Contains(Unit))
	{
		HeroFellAt = Elapsed;
		HeroDeathClip = ClipSeconds;
	}
}

void AEIPlayGameMode::HeroDied(AEIUnit* Unit)
{
	// check_party_defeat: only the party's own heroes (mercenaries too), never
	// while a save is being put back; every one of them dead ends the game.
	// In a co-op session every player's hero counts (Session.check_party_defeat).
	// The multiplayer game: a player's hero gets up at once at the zone's first exit, tolled, its body left where it
	// fell (PAR-81ec90a: game.exe OnLeaderDied 0x66f480; before, as Godot's Session.hero_died, it lay dead until its
	// party left the zone). No game over in a network game.
	if (EILmp::Active(this))
	{
		if (Unit && GetGameInstance())
			if (auto* Lmp = GetGameInstance()->GetSubsystem<UEILmpSubsystem>()) Lmp->LeaderDied(*this, *Unit);
		return;
	}
	UEICoopSessionSubsystem* CoopSession = UEICoopSessionSubsystem::Get(this);
	// GitHub #314 stage 2 (owner Q-97): a guest's hero fallen at the base it visits alone goes back to the party.
	if (CoopSession && CoopSession->HeldHeroFell(*this, Unit)) return;
	const TArray<AEIUnit*> Guests = CoopSession ? CoopSession->GuestHeroes() : TArray<AEIUnit*>();
	if (bGameOver || PlayFrames <= 0 || !Unit || (!Party.Contains(Unit) && !Guests.Contains(Unit)))
	{
		if (Unit && Unit->bPlayerUnit)
		{
			// CL-599: a hero's fall dropped here says why.
			UE_LOG(LogTemp, Display, TEXT("Hero fall dropped: %s (game over %d, play frames %d, party %d, guest %d)"), *Unit->GetName(),
				bGameOver, PlayFrames, Party.Contains(Unit), Guests.Contains(Unit));
		}
		return;
	}
	if (Party.Contains(Unit)) HeroDeathReportedAt = Elapsed;
	// A network game: Session.hero_died's own rules across every player's hero.
	if (CoopSession && EICoopSessionIdentity::MenuSession())
	{
		CoopSession->HeroFell(*this, Unit);
		return;
	}
	for (const AEIUnit* U : Guests)
	{
		if (U && U->IsAlive() && !Party.Contains(Unit)) return;
	}
	for (const TObjectPtr<AEIUnit>& U : Party)
	{
		if (U && U->IsAlive())
		{
			// Session.hero_died, remake option sp_death_notice: the main hero
			// (not a companion) dead while the party lives on. While a companion
			// can still help him up the notice waits, and comes when the last
			// helper falls with the hero still down.
			const bool bHeroFell = Unit->MercNumber < 0 || DeathNoticeFallen.IsValid();
			if (bHeroFell && UEIGameplaySettings::DeathNoticeNow() == 1 && MainHeroDead())
			{
				AEIUnit* Fallen = Unit->MercNumber < 0 ? Unit : DeathNoticeFallen.Get();
				if (ReviveHelperPresent(Fallen))
				{
					DeathNoticeFallen = Fallen;
					++DeathNoticesDeferred;
				}
				else
				{
					DeathNoticeFallen.Reset();
					ShowDeathNotice(Fallen);
				}
			}
			return;
		}
	}
	for (const AEIUnit* U : Guests)
	{
		if (U && U->IsAlive()) return;
	}
	GameOver(TEXT("game_over"), TEXT("game_over_msg"), false);
}

bool AEIPlayGameMode::GameOverBlocksField() const
{
	return bGameOver && !EICoopSessionIdentity::MenuSession();
}

void AEIPlayGameMode::GameOver(const FString& TitleKey, const FString& TextKey, bool bScripted)
{
	if (bGameOver)
	{
		return;
	}
	bGameOver = true;
	bGameOverScripted = bScripted;
	++GameOvers;
	PendingTravelTo.Empty();  // travel_options = []
	if (EICoopSessionIdentity::MenuSession())
	{
		// GameHUD._show_coop_game_over on every peer: not paused, the host loads.
		if (!EIServer::Requested()) ShowCoopGameOver(TitleKey, TextKey);
		if (UEICoopSessionSubsystem* Session = UEICoopSessionSubsystem::Get(this))
		{
			Session->ShowGameOverToGuests(TitleKey, TextKey);
		}
		return;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	auto Text = [Data](const FString& Key)
	{
		return Data && Data->IsOpen() ? FString(UTF8_TO_TCHAR(Data->Game().text(TCHAR_TO_UTF8(*(TEXT("string ") + Key))).c_str())).TrimStartAndEnd()
			: FString();
	};
	GameOverTitle = Text(TitleKey);
	GameOverText = Text(TextKey);
	// PAR-14f779f: the original stops every sound and the terrain ambience before the box and its gameover.wav.
	UEIAudioSubsystem::SilenceForGameOver(this);
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\gameover.wav"));
	// (box, 1, 1): the frame frozen, the single-player game paused.
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (PC)
	{
		PC->SetPause(true);
	}
	SetTickableWhenPaused(true);
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	if (!GameOverSaveload && Data && Data->IsOpen())
	{
		const ei::Image Frame = Data->Game().loadImage("saveload");
		GameOverSaveload = Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr;
	}
	if (!GameOverBox.IsValid())
	{
		GameOverBox = SNew(SEIMessageBox);
		GameOverBox->SetTexture(GameOverSaveload);
		Viewport->AddViewportWidgetContent(GameOverBox.ToSharedRef(), 40);
	}
	if (PC)
	{
		PC->SetShowMouseCursor(true);
	}
	// (box, 1, 1): the frame frozen; the HUD stays in it, grey.
	const TSharedPtr<FEIFrozenFrame> GameOverFrame = MakeShared<FEIFrozenFrame>();
	FEIFrozenFrame::Request(GameOverFrame);
	GameOverBox->SetBackdrop(GameOverFrame);
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	GameOverBox->Ask(GameOverTitle, GameOverText, false, [Self](bool bYes)
	{
		if (Self.IsValid())
		{
			Self->AnswerGameOver(bYes);
		}
	});
}

void AEIPlayGameMode::AnswerGameOver(bool bYes)
{
	GameOverAnswer = bYes ? 1 : 0;
	const bool bSmoke = !PlayLog.IsEmpty();
	// The check opens the Load screen in the remake (GameOverExit); the cross
	// the main menu (AEIMenuGameMode).
	GameOverResult = GameOverExit(bYes);
	if (bSmoke)
	{
		// The smoke run finishes its timeline instead of loading or leaving.
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->SetPause(false);
		}
	}
}

FString AEIPlayGameMode::GameOverExit(bool bLoad)
{
	const bool bSmoke = !PlayLog.IsEmpty();
	// The check opens the Load screen (no slide; closing it without a load:
	// the main menu, EISaveMenus.cpp); the cross the main menu
	// (GameHUD._on_esc_board "exit"). A smoke run only records leaving
	// (-EIPlayEscTravel: it goes, and the menu writes <log>-menu.json; GitHub #162).
	if (bLoad)
	{
		OpenSaveLoad(false, false, true);
		return TEXT("load screen");
	}
	if (!bSmoke || FParse::Param(FCommandLine::Get(), TEXT("EIPlayEscTravel")))
	{
		if (bSmoke)
		{
			// The menu writes <log>-menu.json; this run's own log only says what played when it left.
			FFileHelper::SaveStringToFile(FString::Printf(TEXT("{\"esc_actions\":\"exit\",\"esc_travel_music_voices\":%d}"),
				AEIMenuGameMode::MusicVoices()), *PlayLog);
		}
		// A hosting player's guests keep this session's latest progress (CoopProgress.flush).
		if(auto* Session=UEICoopSessionSubsystem::Get(this);Session && Session->RequestHostLeave(GetWorld()))return TEXT("main menu");
		UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu"));
	}
	return TEXT("main menu");
}

void AEIPlayGameMode::GameOverTick(float DeltaSeconds)
{
	if (!bGameOver || !GameOverBox.IsValid() || !GameOverBox->IsUp())
	{
		return;
	}
	GameOverUpFor += FApp::GetDeltaTime();
	if (PlayLog.IsEmpty())
	{
		return;
	}
	// A smoke run without -EIPlayGameOver (a hero died on the way) waits too:
	// its timeline must still end and write the log.
	const bool bWait = SmokeGameOver.IsEmpty() || SmokeGameOver.Equals(TEXT("wait"), ESearchCase::IgnoreCase);
	// -EIPlayGameOverHover=check|cross: the pointer rests on that button from
	// the first laid-out frame, so the later shot shows its tip.
	static FString Hover;
	static const bool bHover = FParse::Value(FCommandLine::Get(), TEXT("EIPlayGameOverHover="), Hover);
	if (bHover && GameOverBox->FrameK > 0.0f && GameOverBox->Pointer.X < 0.0f)
	{
		GameOverBox->HoverButton(Hover.Equals(TEXT("check"), ESearchCase::IgnoreCase));
		// The real cursor too, so a window over the desktop's pointer keeps the rest.
		if (AEIPlayerController* PC = Cast<AEIPlayerController>(GetWorld()->GetFirstPlayerController()))
		{
			int32 W = 0, H = 0;
			PC->GetViewportSize(W, H);
			const ei::talk::Frame F = ei::talk::fitFrame(float(W), float(H));
			PC->PlaceCursor(FMath::RoundToInt(F.x(GameOverBox->Pointer.X)), FMath::RoundToInt(F.y(GameOverBox->Pointer.Y)));
		}
	}
	const float ShotAt = bHover ? 1.2f : 0.4f;
	if (!bGameOverShot && GameOverUpFor >= ShotAt && !SmokeGameOver.IsEmpty())
	{
		bGameOverShot = true;
		FScreenshotRequest::RequestScreenshot(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-gameover.png"), true, false);
	}
	if (GameOverUpFor >= ShotAt + 0.2f && !bWait)
	{
		GameOverBox->Answer(SmokeGameOver.Equals(TEXT("check"), ESearchCase::IgnoreCase));
	}
	else if (bWait && GetWorld()->IsPaused())
	{
		// The paused world: the timeline still runs so the log is written;
		// then the world resumes so the exit timer can fire (the box stays up).
		SmokeTick(DeltaSeconds);
		if (PlayLog.IsEmpty())
		{
			if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
			{
				PC->SetPause(false);
			}
		}
	}
}

void AEIPlayGameMode::GameOverFields(FJsonObject& J) const
{
	if (const UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
		J.SetBoolField(TEXT("shader_complexity_view"), Viewport->EngineShowFlags.ShaderComplexity);
	int32 Praying = 0;
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		if (It->IsAlive() && It->Figure && It->Figure->CurrentClip() == TEXT("cspecial28")) ++Praying;
	J.SetNumberField(TEXT("script_praying_units"), Praying);
	// GitHub #165: the village units with a held work pose (Ingos' Eda1 / Eda2 and gate guards): their clip, the frames
	// the idle pose was kept back and the frames they stood in the idle clip after a script clip.
	for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
	{
		static const TSet<FString> Watched = {TEXT("Eda1"), TEXT("Eda2"), TEXT("AGuard1"), TEXT("AGuard2")};
		if (!Watched.Contains(It->MobName)) continue;
		const FString P = TEXT("story_") + It->MobName.ToLower();
		J.SetStringField(P + TEXT("_clip"), It->Figure ? It->Figure->CurrentClip() : FString());
		J.SetNumberField(P + TEXT("_holds"), It->StoryPoseHolds);
		J.SetNumberField(P + TEXT("_idle_frames"), It->StoryIdleFrames);
		J.SetBoolField(P + TEXT("_story_seen"), It->bStoryClipSeen);
	}
	// GitHub #230: every unit no player controls that played a script clip, and those that then stood in the idle clip
	// ("name:clip:idle frames:now shown clip:AI idle:speed").
	{
		// An idle clip under an AI order is the original's too (0x54b390 posts idle for order kinds 1, 2 and 7): only the
		// units whose AI has none are counted as unordered.
		int32 Seen = 0, Unordered = 0;
		TArray<FString> Idle;
		for (TActorIterator<AEIUnit> It(GetWorld()); It; ++It)
		{
			if (It->bPlayerUnit || !It->bStoryClipSeen) continue;
			++Seen;
			if (It->StoryIdleFrames > 0)
			{
				const AEIUnitAI* AI = Cast<AEIUnitAI>(It->GetController());
				Unordered += !AI || AI->IsIdle() ? 1 : 0;
				Idle.Add(FString::Printf(TEXT("%s:%s:%d:%s:%d:%.0f"), *It->MobName, *It->LastScriptClip, It->StoryIdleFrames,
					It->Figure ? *It->Figure->CurrentClip() : TEXT("-"), AI ? int32(AI->IsIdle()) : -1, It->GetVelocity().Size2D()));
			}
		}
		J.SetNumberField(TEXT("story_units_seen"), Seen);
		J.SetNumberField(TEXT("story_units_idle"), Idle.Num());
		J.SetNumberField(TEXT("story_units_idle_unordered"), Unordered);
		J.SetStringField(TEXT("story_idle_list"), FString::Join(Idle, TEXT(" ")));
	}
	J.SetBoolField(TEXT("game_over"), bGameOver);
	J.SetBoolField(TEXT("game_over_scripted"), bGameOverScripted);
	J.SetNumberField(TEXT("game_overs"), GameOvers);
	J.SetStringField(TEXT("game_over_title"), GameOverTitle);
	J.SetStringField(TEXT("game_over_text"), GameOverText);
	J.SetNumberField(TEXT("game_over_answer"), GameOverAnswer);
	J.SetStringField(TEXT("game_over_result"), GameOverResult);
	J.SetBoolField(TEXT("game_over_box_up"), GameOverBox.IsValid() && GameOverBox->IsUp());
	J.SetBoolField(TEXT("main_hero_dead"), MainHeroDead());
	EIViewportSmoke::Fields(J, GetWorld());
	EIHireSmoke::Fields(J);
	EIMarksPauseSmoke::Fields(J);
	EIFrameGenSmoke::Fields(J);
	// The exits' stars: one for every exit of the zone that leads somewhere (issue 180).
	int32 ExitStars = 0;
	for (TActorIterator<AEIParticles> It(GetWorld()); It; ++It) ExitStars += It->NumZoneExits();
	J.SetNumberField(TEXT("zone_exit_stars"), ExitStars);
	// The minimap's units drawn red (issue 179); minimap_units counts them all.
	if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (const AEIHUD* Hud = Cast<AEIHUD>(PC->GetHUD())) J.SetNumberField(TEXT("minimap_hostile"), Hud->MapHostile);
	}
	DeathNoticeFields(J);
	EndingFields(J);
	J.SetStringField(TEXT("camera_posed"), CameraPosed);
	J.SetStringField(TEXT("camera_restored"), CameraRestored);
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this))
	{
		Movie->Fields(J);
	}
	if (GameOverBox.IsValid())
	{
		const ei::hud::MessageBoxLayout& L = GameOverBox->Layout;
		J.SetNumberField(TEXT("game_over_box_answers"), GameOverBox->Answers);
		J.SetStringField(TEXT("game_over_tip"), GameOverBox->ShownTip());
		J.SetNumberField(TEXT("game_over_title_lines"), GameOverBox->TitleLines.Num());
		J.SetNumberField(TEXT("game_over_text_lines"), GameOverBox->MessageLines.Num());
		J.SetStringField(TEXT("game_over_box"), FString::Printf(TEXT("%.0f-%.0f k%.3f"), L.top, L.bottom, GameOverBox->FrameK));
	}
	if (const UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		J.SetNumberField(TEXT("script_target_resets"), Script->TargetResets);
		J.SetNumberField(TEXT("script_casts"), Script->ScriptCasts);
		J.SetNumberField(TEXT("script_casts_refused"), Script->ScriptCastsRefused);
		J.SetNumberField(TEXT("script_future_queries"), Script->FutureQueries);
		J.SetNumberField(TEXT("script_presentation_ignored"), Script->PresentationIgnored);
		TArray<FString> Levels;
		for (const TPair<int32, FVector>& P : Script->WaterLevels)
		{
			Levels.Add(FString::Printf(TEXT("%d:%.3f/%d"), P.Key, P.Value.Y, int32(P.Value.X)));
		}
		J.SetStringField(TEXT("water_levels"), FString::Join(Levels, TEXT(",")));
		J.SetNumberField(TEXT("water_level_calls"), Script->WaterLevelCalls);
	}
	if (Map)
	{
		J.SetNumberField(TEXT("water_offset_calls"), Map->WaterOffsetCalls);
		J.SetNumberField(TEXT("water_nav_rebuilds"), Map->WaterNavRebuilds);
		J.SetNumberField(TEXT("water_parts_moved"), Map->WaterPartsMoved);
		for (TActorIterator<AEIWaterfalls> It(GetWorld()); It; ++It)
		{
			J.SetStringField(TEXT("waterfalls"), FString::Printf(TEXT("falls %d sprites %d refreshes %d"), It->Falls, It->Sprites, It->Refreshes));
		}
		for (TActorIterator<AEIWaterMist> It(GetWorld()); It; ++It)
		{
			J.SetStringField(TEXT("water_mist"), FString::Printf(TEXT("refreshes %d volumes %d cells %d sources %d"), It->Refreshes, It->Volumes(), It->CellsBuilt, It->SourceCells));
		}
		if (!SmokeWaterProbe.IsEmpty())
		{
			FString X, Y;
			SmokeWaterProbe.Split(TEXT(","), &X, &Y);
			const float PX = FCString::Atof(*X), PY = FCString::Atof(*Y);
			J.SetNumberField(TEXT("water_probe_level"), Map->WaterLevelAtEI(PX, PY));
			J.SetNumberField(TEXT("water_probe_cell"), Map->WaterCellAt(FVector(PX * 100.0f, -PY * 100.0f, 0.0f)));
			// The flow and the caustics after SetWaterLevel: the running current
			// vertices, the vertex's current and the bed on the ground there.
			const FVector2D Flow = Map->FlowAt(PX, PY);
			const FVector2D Bed = Map->CausticBedAt(PX, PY, Map->HeightAtEI(PX, PY));
			J.SetStringField(TEXT("water_fx_probe"), FString::Printf(TEXT("current %d builds %d (%.1f ms) flow %.4f,%.4f bed %.4f depth %.3f uploads %d"),
				Map->RunningVertices, Map->FlowBuilds, Map->FlowBuildMs, Flow.X, Flow.Y, Bed.X, Bed.Y, Map->CausticBedUploads));
		}
	}
}
