// -EIPlayTalk: the conversation smoke test (UEIBriefingSubsystem::SmokeTick).
#include "EIBriefings.h"
#include "EIAudioSubsystem.h"
#include "EICameraPawn.h"

#include "Camera/CameraActor.h"
#include "EICampaignSubsystem.h"
#include "Dom/JsonObject.h"
#include "EIDialogBox.h"
#include "EIFormats.h"
#include "EIFigureComponent.h"
#include "EIFormats_talk.h"
#include "EIGameData.h"
#include "EIGridNav.h"
#include "EIHUD.h"
#include "EIMusicSubsystem.h"
#include "EIPortraits.h"
#include "EIQuestLights.h"
#include "EIScriptSubsystem.h"
#include "EIText.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "UnrealClient.h"

namespace
{
FKeyEvent Key(const FKey& K) { return FKeyEvent(K, FModifierKeysState(), 0, false, 0, 0); }
}  // namespace

void UEIBriefingSubsystem::SmokeTick()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || Smoke.Step >= 9)
	{
		return;
	}
	if (!Smoke.bOn)
	{
		Smoke.bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalk")) && FParse::Value(FCommandLine::Get(), TEXT("EIPlayLog="), Smoke.Log);
		if (!Smoke.bOn)
		{
			Smoke.Step = 9;  // not asked for
			return;
		}
		FParse::Value(FCommandLine::Get(), TEXT("EIPlaySeconds="), Smoke.Seconds);
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayTalkShow="), Smoke.ShowId);
		Smoke.Json = MakeShared<FJsonObject>();
	}
	// GitHub #284: the partner's white on every frame from the pick to the end, at each change of mode or white.
	if (Smoke.Step >= 3 && Smoke.Step <= 7 && TopicUnit.IsValid() && FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")))
	{
		static const TCHAR* ModeNames[] = {TEXT("hidden"), TEXT("topics"), TEXT("staging"), TEXT("playing"), TEXT("last")};
		const int32 Mode = Panel.IsValid() ? int32(Panel->Mode) : 0;
		const FString Now = FString::Printf(TEXT("%s%s:%d"), ModeNames[FMath::Clamp(Mode, 0, 4)], Active.IsEmpty() ? TEXT("") : TEXT("+active"),
			TopicUnit->Figure && TopicUnit->Figure->LitBy(UEIFigureComponent::LitTalk) ? 1 : 0);
		if (Now != Smoke.LitLast)
		{
			Smoke.LitTrack += (Smoke.LitTrack.IsEmpty() ? TEXT("") : TEXT(",")) + Now;
			Smoke.LitLast = Now;
		}
	}
	// -EIPlayTalkCutVoice (AUD-7f21755): the first voiced phrase whose line plays has it stopped (a line that ends
	// early); the phrase is over with its playback, not after the line's predicted length (the timer left then).
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkCutVoice")) && Panel.IsValid() && !Smoke.bCutDone)
	{
		const double Now = FPlatformTime::Seconds();
		if (Smoke.CutPhrase < 0 && Panel->Mode == SEIDialogBox::EMode::Playing && Panel->bVoiced && UEIAudioSubsystem::SpeechHeld(this))
		{
			// Wait until the line really plays (not only decoding; under master 0 too: a culled one stops within a few
			// ticks), then cut it.
			if (++Smoke.VoicedSeen >= 30)
			{
				Smoke.CutPhrase = Panel->Phrase;
				Smoke.CutLeft = Panel->Timer;
				Smoke.CutAt = Now;
				UEIAudioSubsystem::StopSpeech(this);
				Smoke.Json->SetBoolField(TEXT("talk_cut_follows_playback"), UEIAudioSubsystem::FollowsSpeech(this));
			}
		}
		else if (Smoke.CutPhrase >= 0 && (Panel->Phrase != Smoke.CutPhrase || Panel->Mode != SEIDialogBox::EMode::Playing))
		{
			Smoke.Json->SetNumberField(TEXT("talk_cut_phrase"), Smoke.CutPhrase);
			Smoke.Json->SetNumberField(TEXT("talk_cut_left_s"), Smoke.CutLeft);
			Smoke.Json->SetNumberField(TEXT("talk_cut_advance_s"), Now - Smoke.CutAt);
			Smoke.bCutDone = true;
		}
	}
	const float Steps[9] = {0.4f, 0.45f, 0.5f, 0.56f, 0.62f, 0.68f, 0.74f, 0.8f, 0.86f};
	UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (World->GetTimeSeconds() < Smoke.Seconds * Steps[Smoke.Step] || !Script || !Script->IsRunning() || !Data || !Data->IsOpen())
	{
		return;
	}
	const FString Base = FPaths::GetBaseFilename(Smoke.Log, false);
	auto Shot = [&Base](const TCHAR* Suffix) { FScreenshotRequest::RequestScreenshot(Base + Suffix, true, false); };  // with the box's widget
	FJsonObject& J = *Smoke.Json;
	APlayerController* PC = World->GetFirstPlayerController();
	AEIHUD* Hud = PC ? Cast<AEIHUD>(PC->GetHUD()) : nullptr;
	auto Lines = [this]() { return Panel.IsValid() ? FString::Join(Panel->LineTexts(), TEXT(" | ")) : FString(); };
	// DialogPanel._pose_actors: "posed N speaking <proto> | proto:clip:dialogue:speaking:mouth:shown:toggles ... | mouths M".
	auto Poses = [this, &J](const TCHAR* Field)
	{
		TArray<FString> Out;
		TSet<AEIUnit*> Seen;
		for (const auto& N : Names)
		{
			AEIUnit* U = ::Cast<AEIUnit>(N.Value.Get());
			if (!U || !U->Figure || Seen.Contains(U)) continue;
			Seen.Add(U);
			Out.Add(FString::Printf(TEXT("%s:%s:%d:%d:%d:%d:%d"), *U->Prototype, *U->Figure->CurrentClip(), U->InDialogue() ? 1 : 0,
				U->Figure->IsSpeaking() ? 1 : 0, U->Figure->HasMouth() ? 1 : 0, U->Figure->MouthShown(), U->Figure->MouthToggles));
		}
		const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
		J.SetStringField(Field, FString::Printf(TEXT("posed %d speaking %s | %s | mouths %d"), PosedActors(), *SpeakingActor(),
			*FString::Join(Out, TEXT(" ")), Data ? Data->MouthTextures : -1));
	};
	auto Down = [this](const FKey& K) { return Panel.IsValid() && Panel->OnKeyDown(FGeometry(), Key(K)).IsEventHandled(); };
	// The conversation's sound rules: audio silences, chatter dropped, unit
	// voices skipped; the music's mode, fades, fader and tracks so far.
	auto Mute = [this, &J](const TCHAR* Field)
	{
		const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this);
		const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this);
		J.SetStringField(Field, FString::Printf(TEXT("dialogue %d starts %d blocked %d skipped %d | music mode %d out %d in %d fade %.2f tracks %s"),
			Audio && Audio->bDialogue ? 1 : 0, Audio ? Audio->DialogueStarts : -1, Audio ? Audio->ChatterBlocked : -1,
			Audio ? Audio->DialogueVoicesSkipped : -1, Music ? int32(Music->Rules().mode) : -1, Music ? Music->FadeOuts : -1,
			Music ? Music->FadeIns : -1, Music ? Music->Rules().fade() : -1.0f, Music ? *Music->StartedTracks : TEXT("")));
	};
	// The phrase voices so far: lines played, the last key and length (speech.res).
	auto Speech = [this, &J](const TCHAR* Field)
	{
		const UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this);
		J.SetStringField(Field, Audio ? FString::Printf(TEXT("%d %d %s %.2f %.1fms voiced %d"), Audio->SpeechPlayed, Audio->SpeechMissing,
			*Audio->LastSpeech, Audio->LastSpeechSeconds, Audio->SpeechDecodeMs, Panel.IsValid() ? Panel->Voiced : -1) : FString());
	};
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkPig")))
	{
		// GitHub #213: the original Gipat village has four pigs with the same map name.
		if (Smoke.Step == 0)
		{
			if (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden)
			{
				Panel->Skip();
				Panel->Finish();
			}
			Script->SetVar("b.pig.p0", 1.0f);
			AEIUnit* Pig = Script->FindScriptUnit(1000002436);
			AEICameraPawn* Camera = PC ? Cast<AEICameraPawn>(PC->GetPawn()) : nullptr;
			if (Pig && Camera)
			{
				Camera->SetLookLimit({});
				Camera->PanBy(Pig->GetActorLocation() - Camera->GetActorLocation());
				Camera->SetYaw(90.0f);
				Camera->SetView(1500.0f, 75.0f);
			}
			++Smoke.Step;
			return;
		}
		if (Smoke.Step == 1)
		{
			Shot(TEXT("-pigs.png"));
			++Smoke.Step;
			return;
		}
		J.SetBoolField(TEXT("village"), IsVillage(this));
		J.SetNumberField(TEXT("topic_state"), Script->Var("b.pig.p0"));
		const AEIUnit* Named = ActorUnit(TEXT("Pig"));
		J.SetNumberField(TEXT("named_actor"), Named ? double(Named->ScriptId) : 0.0);
		TArray<AEIUnit*> PigUnits;
		TArray<TSharedPtr<FJsonValue>> Pigs;
		for (AEIUnit* Unit : Script->ScriptUnits())
		{
			if (!Unit->MobName.Equals(TEXT("Pig"), ESearchCase::IgnoreCase)) continue;
			auto Row = MakeShared<FJsonObject>();
			Row->SetNumberField(TEXT("id"), double(Unit->ScriptId));
			Row->SetBoolField(TEXT("offers_kick"), Topics(Unit).ContainsByPredicate([](const TPair<FString, FString>& Topic)
			{
				return Topic.Key == TEXT("b.pig.p0");
			}));
			Row->SetBoolField(TEXT("lit"), Unit->Figure && Unit->Figure->LitBy(UEIFigureComponent::LitTalk));
			PigUnits.Add(Unit);
			Pigs.Add(MakeShared<FJsonValueObject>(Row));
		}
		for (int32 I = 0; I < PigUnits.Num(); ++I)
		{
			const bool bOpened = Interact(PigUnits[I]);
			Pigs[I]->AsObject()->SetBoolField(TEXT("opens_topics"), bOpened);
			if (bOpened && Panel.IsValid()) Panel->PickTopic(Panel->TopicRows.Num() - 1);
		}
		J.SetArrayField(TEXT("pigs"), Pigs);
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-pig-briefing.json")), FFileHelper::EEncodingOptions::ForceUnicode);
		Smoke.Step = 9;
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkWalkFace")))
	{
		// GitHub #259: Gort's conversation with the walk left to end on its own (no Space). A second after the
		// phrases start the hero faces Gort and Gort the hero (-EITalkWalkKeepsMoving: the walk as before the fix).
		AEIUnit* Hero = Script->Hero();
		AEIUnit* Gort = ActorUnit(TEXT("Sheriff"));
		if (Smoke.Step == 0)
		{
			if (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden)
			{
				Panel->Skip();
				Panel->Finish();
			}
			if (Hero && Gort)
			{
				J.SetNumberField(TEXT("walkface_start_m"), FVector::Dist2D(Hero->GetActorLocation(), Gort->GetActorLocation()) / 100.0);
				Play(TEXT("v0"), TEXT("b.sheriff.v0"), Gort);
			}
			J.SetBoolField(TEXT("walkface_staging"), IsStaging());
			J.SetNumberField(TEXT("walkface_skips_before"), StagingSkips);
			++Smoke.Step;
			return;
		}
		if (IsStaging()) return;
		double DoneAt = 0.0;
		if (!J.TryGetNumberField(TEXT("walkface_done_at"), DoneAt))
		{
			J.SetNumberField(TEXT("walkface_done_at"), World->GetTimeSeconds());
			J.SetNumberField(TEXT("walkface_staging_seconds"), LastStagingSeconds);
			return;
		}
		if (World->GetTimeSeconds() < DoneAt + 1.0) return;
		const auto Error = [](const AEIUnit* From, const AEIUnit* To)
		{
			const FVector D = To->GetActorLocation() - From->GetActorLocation();
			return FMath::Abs(FMath::FindDeltaAngleDegrees(From->GetActorRotation().Yaw, FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X))));
		};
		if (Hero && Gort)
		{
			J.SetNumberField(TEXT("walkface_hero_error_deg"), Error(Hero, Gort));
			J.SetNumberField(TEXT("walkface_partner_error_deg"), Error(Gort, Hero));
			J.SetNumberField(TEXT("walkface_end_m"), FVector::Dist2D(Hero->GetActorLocation(), Gort->GetActorLocation()) / 100.0);
			J.SetNumberField(TEXT("walkface_hero_speed"), Hero->GetVelocity().Size2D());
		}
		J.SetNumberField(TEXT("walkface_skips"), StagingSkips);
		J.SetBoolField(TEXT("walkface_phrases"), Panel.IsValid() && Panel->PhraseCount() > 0);
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-walkface.json")), FFileHelper::EEncodingOptions::ForceUnicode);
		Smoke.Step = 9;
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkBlockedMark")))
	{
		if (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden)
		{
			Panel->Skip();
			Panel->Finish();
		}
		AEIUnit* Hero = Script->Hero();
		AEIUnit* Gort = ActorUnit(TEXT("Sheriff"));
		if (Hero && Gort)
		{
			Play(TEXT("v0"), TEXT("b.sheriff.v0"), Gort);
			J.SetBoolField(TEXT("gort_staging"), IsStaging());
			if (FWalk* Move = Movers.FindByPredicate([Hero](const FWalk& M) { return M.Unit.Get() == Hero; }))
			{
				const FVector Partner = Gort->GetActorLocation();
				TOptional<FVector> BlockedMark;
				for (int32 X = -8; X <= 8 && !BlockedMark; ++X)
				{
					for (int32 Y = -8; Y <= 8 && !BlockedMark; ++Y)
					{
						const FVector Point = Partner + FVector(X * 50.0, Y * 50.0, 0.0);
						const FVector Mark = GroundAt(float(Point.X / 100.0), float(-Point.Y / 100.0));
						FVector Walkable;
						if (FVector::Dist2D(Hero->GetActorLocation(), Mark) > 100.0 &&
							!EINavQuery::Project(this, Hero, Mark, 0.0f, Walkable, FVector(25.0, 25.0, 250.0)))
						{
							BlockedMark = Mark;
						}
					}
				}
				J.SetBoolField(TEXT("gort_blocked_mark_found"), BlockedMark.IsSet());
				if (BlockedMark)
				{
					// Keep the original actors and conversation, but give its
					// skip a known blocked mark in Gort's actual village.
					Move->To = *BlockedMark;
					// -EIPlayTalkSkipEscape: the skip by Esc instead of Space (GitHub #134).
					const bool bEscape = FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkSkipEscape"));
					J.SetStringField(TEXT("gort_skip_key"), bEscape ? TEXT("Escape") : TEXT("SpaceBar"));
					J.SetBoolField(TEXT("gort_space_handled"), Down(bEscape ? EKeys::Escape : EKeys::SpaceBar));
					J.SetBoolField(TEXT("gort_started_phrases"), Panel.IsValid() && Panel->PhraseCount() > 0 && !IsStaging());
					const FVector At = Hero->GetActorLocation();
					J.SetNumberField(TEXT("gort_blocked_mark_distance_cm"), FVector::Dist2D(At, *BlockedMark));
					FVector Walkable;
					J.SetBoolField(TEXT("gort_can_stand"), EINavQuery::Project(this, Hero, At, 0.0f, Walkable, FVector(25.0, 25.0, 250.0)));
				}
			}
		}
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-gort-staging.json")), FFileHelper::EEncodingOptions::ForceUnicode);
		Smoke.Step = 9;
		return;
	}
	if (!Smoke.ShowId.IsEmpty())
	{
		ShowSmokeStep();
		return;
	}
	switch (Smoke.Step)
	{
	case 0:
	{
		// A zone briefing that started by itself is recorded and closed first.
		J.SetNumberField(TEXT("talk_zone_started"), ZoneStarted);
		J.SetStringField(TEXT("talk_zone_var"), LastStarted);
		if (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden)
		{
			Panel->Skip();
			Panel->Finish();
		}
		// The first briefings.db conversation with rewards, three phrases or
		// more and a #show actor of this zone (not the hero), offered by that unit.
		const ei::Database* Db = Data->Game().db.get();
		AEIUnit* Partner = nullptr;
		for (const ei::DbRow& Row : Db ? Db->table("briefings") : std::vector<ei::DbRow>())
		{
			const std::string Id = ei::Database::text(Row, "name");
			const ei::talk::Reward R = ei::talk::reward(&Row);
			const std::string Text = Id.empty() ? std::string() : Data->Game().text("briefing " + Id);
			if (Text.empty() || (R.experience <= 0.0f && R.money <= 0))
			{
				continue;
			}
			const ei::talk::Briefing B = ei::talk::parse(Text);
			for (const std::string& Actor : B.actors)
			{
				AEIUnit* U = Actor == "hero" ? nullptr : ActorUnit(EIUnreal::Wide(Actor));
				if (U && U != Script->Hero() && !U->MobName.IsEmpty() && B.phrases.size() >= 3)
				{
					Partner = U;
					break;
				}
			}
			if (Partner)
			{
				Smoke.Id = EIUnreal::Wide(Id);
				break;
			}
		}
		J.SetStringField(TEXT("talk_brief"), Smoke.Id);
		J.SetBoolField(TEXT("talk_village"), IsVillage(this));
		// -EIPlayTalkFieldSpeed: the field's fast clock is the remembered choice before the conversation (issue 130).
		if (UEICampaignSubsystem* Kept = UEICampaignSubsystem::Get(this); Kept && FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkFieldSpeed")))
		{
			Kept->FieldSpeed = 1;
		}
		if (!Partner)
		{
			// What the zone offers instead: its units' map names and the briefings' actors.
			TArray<FString> Units, Shown;
			for (AEIUnit* U : Script->ScriptUnits())
			{
				Units.AddUnique(U->MobName);
			}
			int32 Texts = 0;
			for (const ei::DbRow& Row : Db ? Db->table("briefings") : std::vector<ei::DbRow>())
			{
				const std::string Text = Data->Game().text("briefing " + ei::Database::text(Row, "name"));
				Texts += Text.empty() ? 0 : 1;
				for (const std::string& Actor : ei::talk::parse(Text).actors)
				{
					Shown.AddUnique(EIUnreal::Wide(Actor));
				}
			}
			J.SetNumberField(TEXT("talk_rows"), Db ? double(Db->table("briefings").size()) : -1.0);
			J.SetNumberField(TEXT("talk_texts"), Texts);
			J.SetStringField(TEXT("talk_zone_units"), FString::Join(Units, TEXT(",")));
			J.SetStringField(TEXT("talk_actors"), FString::Join(Shown, TEXT(",")).Left(2000));
			break;
		}
		// The player walks up before clicking: the hero 6 m in front of the partner.
		if (AEIUnit* Hero = Script->Hero())
		{
			const FVector P = Partner->GetActorLocation();
			const float Yaw = FMath::DegreesToRadians(float(Partner->GetActorRotation().Yaw));
			const FVector G = GroundAt(float((P.X + FMath::Cos(Yaw) * 600.0) / 100.0), float(-(P.Y + FMath::Sin(Yaw) * 600.0) / 100.0));
			J.SetNumberField(TEXT("talk_hero_start_z"), Hero->GetActorLocation().Z / 100.0);
			Place(Hero, G, 0.0f);
		}
		Smoke.Unit = Partner->MobName;
		Smoke.Var = FString::Printf(TEXT("b.%s.%s"), *Partner->MobName, *Smoke.Id);
		Script->SetVar(TCHAR_TO_UTF8(*Smoke.Var), 1.0f);
		// -EIPlayTalkLitLast (GitHub #284): the partner's other topics are taken back, so the pick is its last.
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLitLast")))
		{
			TArray<FString> Others;
			for (const TPair<FString, FString>& Row : Topics(Partner))
			{
				if (Row.Key != Smoke.Var)
				{
					Script->SetVar(TCHAR_TO_UTF8(*Row.Key), 0.0f);
					Others.Add(Row.Key);
				}
			}
			J.SetStringField(TEXT("talk_lit_others_taken"), FString::Join(Others, TEXT(",")));
			J.SetNumberField(TEXT("talk_lit_partner_topics_left"), Topics(Partner).Num());
		}
		TopicUnit = Partner;
		J.SetStringField(TEXT("talk_unit"), Smoke.Unit + TEXT(" ") + Partner->DisplayName);
		Mute(TEXT("talk_sound_before"));
		// -EIPlayTalkLit (GitHub #182): the topic stays offered until the next step, so the village's white shows.
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")))
		{
			if (AEIUnit* Hero = Script->Hero(); Hero && Hero->Figure)
			{
				J.SetBoolField(TEXT("talk_lit_hero_before"), Hero->Figure->LitBy(UEIFigureComponent::LitTalk));
			}
			break;
		}
		J.SetBoolField(TEXT("talk_topics_opened"), Interact(Partner));
		J.SetNumberField(TEXT("talk_open_sounds"), Panel.IsValid() ? Panel->OpenSounds : -1);
		J.SetStringField(TEXT("talk_topics"), Panel.IsValid() ? FString::Join(Panel->TopicRows, TEXT(" | ")) : FString());
		J.SetBoolField(TEXT("talk_hud_hidden"), Hud && !Hud->bShowHUD);
		J.SetStringField(TEXT("talk_goodbye_fallback"), EIText::T(TEXT("Goodbye")));
		if (Panel.IsValid())
		{
			Panel->Hover = TopicVars.IndexOfByKey(Smoke.Var);
		}
		break;
	}
	case 1:
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")) && TopicUnit.IsValid())
		{
			// GitHub #182: the partner with the offered topic is white before any click; then the topic list opens.
			const AEIQuestLights* Lights = AEIQuestLights::Find(this);
			J.SetStringField(TEXT("talk_lit_offered"), Lights ? FString::Join(Lights->TalkLitNames(), TEXT(",")) : TEXT("-"));
			J.SetBoolField(TEXT("talk_lit_partner"), TopicUnit->Figure && TopicUnit->Figure->LitBy(UEIFigureComponent::LitTalk));
			J.SetNumberField(TEXT("talk_lit_partner_parts"), TopicUnit->Figure ? TopicUnit->Figure->LitParts() : -1);
			Shot(TEXT("-talklit.png"));
			J.SetBoolField(TEXT("talk_topics_opened"), Interact(TopicUnit.Get()));
			break;
		}
		Shot(TEXT("-talktopics.png"));  // a frame before the pick hides the list
		break;
	case 2:
	{
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")) && TopicUnit.IsValid())
		{
			// The topic list keeps the pending-speaker highlight.
			J.SetBoolField(TEXT("talk_lit_partner_topics"), TopicUnit->Figure && TopicUnit->Figure->LitBy(UEIFigureComponent::LitTalk));
		}
		const int32 Row = TopicVars.IndexOfByKey(Smoke.Var);
		J.SetNumberField(TEXT("talk_topic_row"), Row);
		if (Panel.IsValid() && Row >= 0)
		{
			Panel->PickTopic(Row);
		}
		J.SetStringField(TEXT("talk_started"), LastStarted);
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")))
		{
			// GitHub #229: the next scan, with the topic chosen and the hero walking up, keeps everyone's white.
			if (AEIQuestLights* Lights = AEIQuestLights::Find(this))
			{
				Lights->ScanTalk();
				J.SetStringField(TEXT("talk_lit_walk"), FString::Join(Lights->TalkLitNames(), TEXT(",")));
			}
		}
		// The hero walks to the partner; Space places everyone at once.
		J.SetBoolField(TEXT("talk_staging"), IsStaging());
		J.SetBoolField(TEXT("talk_staging_space"), Down(EKeys::SpaceBar));
		J.SetBoolField(TEXT("talk_staging_after"), IsStaging());
		J.SetNumberField(TEXT("talk_staging_skips"), StagingSkips);
		if (AEIUnit* Hero = Script->Hero(); Hero && TopicUnit.IsValid())
		{
			J.SetNumberField(TEXT("talk_stage_distance"), FVector::Dist2D(Hero->GetActorLocation(), TopicUnit->GetActorLocation()) / 100.0);
		}
		break;
	}
	case 3:
		if (FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")) && TopicUnit.IsValid())
		{
			J.SetBoolField(TEXT("talk_lit_partner_talking"), TopicUnit->Figure && TopicUnit->Figure->LitBy(UEIFigureComponent::LitTalk));
			const AEIQuestLights* Lights = AEIQuestLights::Find(this);
			J.SetStringField(TEXT("talk_lit_phrases"), Lights ? FString::Join(Lights->TalkLitNames(), TEXT(",")) : TEXT("-"));
			J.SetNumberField(TEXT("talk_lit_frozen_scans"), Lights ? Lights->TalkFrozenScans : -1);
		}
		if (Panel.IsValid())
		{
			J.SetNumberField(TEXT("talk_phrases"), Panel->PhraseCount());
			J.SetStringField(TEXT("talk_lines"), Lines());
			J.SetNumberField(TEXT("talk_font_px"), Panel->LaidPx);
			J.SetNumberField(TEXT("talk_line_px"), Panel->LineHeight);
			J.SetNumberField(TEXT("talk_timer"), Panel->Timer);
			J.SetBoolField(TEXT("talk_voiced"), Panel->bVoiced);
		}
		Speech(TEXT("talk_speech"));
		J.SetNumberField(TEXT("talk_shots"), Shots);
		J.SetStringField(TEXT("talk_eye"), LastEye.ToString());
		J.SetStringField(TEXT("talk_target"), LastTarget.ToString());
		J.SetBoolField(TEXT("talk_view_shot"), PC && ShotCamera && PC->GetViewTarget() == ShotCamera);
		J.SetBoolField(TEXT("talk_hud_hidden2"), Hud && !Hud->bShowHUD);
		J.SetBoolField(TEXT("talk_cast_paused"), IsCast(TopicUnit.Get()) && IsCast(Script->Hero()));
		Poses(TEXT("talk_poses"));
		Shot(TEXT("-talk.png"));
		break;
	case 4:
		// Space: the next phrase.
		J.SetBoolField(TEXT("talk_space"), Down(EKeys::SpaceBar));
		J.SetNumberField(TEXT("talk_phrase_after_space"), Panel.IsValid() ? Panel->Phrase : -1);
		J.SetNumberField(TEXT("talk_hidden_actors"), ActorsHidden);
		Speech(TEXT("talk_speech2"));
		Mute(TEXT("talk_sound_talking"));
		Poses(TEXT("talk_poses2"));
		Shot(TEXT("-talk2.png"));
		break;
	case 5:
		// Clicked through to the last phrase: the reward lines follow it.
		while (Panel.IsValid() && Panel->Mode == SEIDialogBox::EMode::Playing)
		{
			Panel->Next();
		}
		J.SetStringField(TEXT("talk_reward_lines"), FString::Join(RewardLines(Smoke.Id), TEXT(" | ")));
		J.SetStringField(TEXT("talk_last_lines"), Lines());
		J.SetNumberField(TEXT("talk_scroll_max"), Panel.IsValid() ? Panel->Bar.maxPos : -1.0f);
		J.SetNumberField(TEXT("talk_scroll_pos"), Panel.IsValid() ? Panel->Bar.pos : -1.0f);
		J.SetNumberField(TEXT("talk_shots_last"), Shots);
		J.SetNumberField(TEXT("talk_shot_tries"), ShotTries);
		J.SetStringField(TEXT("talk_shot_log"), FString::Join(ShotLog, TEXT(" | ")));
		Speech(TEXT("talk_speech_last"));
		Poses(TEXT("talk_poses_last"));
		Shot(TEXT("-talklast.png"));
		break;
	case 6:
	{
		// Esc on the last phrase closes it: the variable to 2, the rewards, the event.
		J.SetBoolField(TEXT("talk_escape"), Down(EKeys::Escape));
		J.SetNumberField(TEXT("talk_var_after"), Script->Var(TCHAR_TO_UTF8(*Smoke.Var)));
		J.SetNumberField(TEXT("talk_completed"), Completed);
		J.SetStringField(TEXT("talk_last_completed"), LastCompleted);
		J.SetNumberField(TEXT("talk_experience"), LastExperience);
		J.SetNumberField(TEXT("talk_money"), LastMoney);
		const int32* Handled = Script->Fired().Find(TEXT("#OnBriefingComplete"));
		J.SetNumberField(TEXT("talk_event_bodies"), Handled ? *Handled : 0);
		J.SetBoolField(TEXT("talk_view_restored"), PC && PC->GetViewTarget() != ShotCamera);
		J.SetBoolField(TEXT("talk_hud_shown"), Hud && Hud->bShowHUD);
		J.SetBoolField(TEXT("talk_active_after"), IsActive());
		J.SetBoolField(TEXT("talk_cast_after"), IsCast(TopicUnit.Get()));
		J.SetStringField(TEXT("talk_lit_track"), Smoke.LitTrack);
		// The next scan after the end (FinishDialogue clears the speakers, the idle rescan keeps whoever has a topic).
		if (AEIQuestLights* Lights = FParse::Param(FCommandLine::Get(), TEXT("EIPlayTalkLit")) ? AEIQuestLights::Find(this) : nullptr)
		{
			Lights->ScanTalk();
		}
		J.SetBoolField(TEXT("talk_lit_partner_after"), TopicUnit.IsValid() && TopicUnit->Figure && TopicUnit->Figure->LitBy(UEIFigureComponent::LitTalk));
		Poses(TEXT("talk_poses_after"));
		// The same conversation again under another variable, to skip.
		Play(Smoke.Id, FString::Printf(TEXT("b.smoketalk.%s"), *Smoke.Id), TopicUnit.Get());
		break;
	}
	case 7:
		// The replay walked (the hero already at its mark); Enter skips to the
		// last phrase without the reward lines; Space closes it.
		Mute(TEXT("talk_sound_replay"));  // the close faded the music back in
		J.SetNumberField(TEXT("talk_staged"), Staged);
		J.SetNumberField(TEXT("talk_staging_seconds"), LastStagingSeconds);
		J.SetBoolField(TEXT("talk_staging_now"), IsStaging());
		J.SetBoolField(TEXT("talk_enter"), Down(EKeys::Enter));
		J.SetNumberField(TEXT("talk_skip_phrase"), Panel.IsValid() ? Panel->Phrase : -1);
		Poses(TEXT("talk_poses_skip"));
		J.SetNumberField(TEXT("talk_skip_lines"), Panel.IsValid() ? Panel->LineTexts().Num() : -1);
		J.SetStringField(TEXT("talk_skip_tail"), Panel.IsValid() && Panel->LineTexts().Num() > 0 ? Panel->LineTexts().Last() : FString());
		Speech(TEXT("talk_speech_skip"));
		Shot(TEXT("-talkskip.png"));
		break;
	case 8:
	{
		J.SetBoolField(TEXT("talk_space_close"), Down(EKeys::SpaceBar));
		J.SetNumberField(TEXT("talk_completed_final"), Completed);
		J.SetNumberField(TEXT("talk_skip_var"), Script->Var(TCHAR_TO_UTF8(*FString::Printf(TEXT("b.smoketalk.%s"), *Smoke.Id))));
		J.SetNumberField(TEXT("talk_missing"), Missing);
		J.SetNumberField(TEXT("talk_return_walks"), ReturnWalks);
		J.SetNumberField(TEXT("talk_return_turns"), ReturnTurns);
		J.SetNumberField(TEXT("talk_return_placed"), ReturnPlaced);
		J.SetNumberField(TEXT("talk_returns_pending"), Restores.Num());
		J.SetNumberField(TEXT("talk_clicks"), Panel.IsValid() ? Panel->Clicks : 0);
		J.SetNumberField(TEXT("talk_skips"), Panel.IsValid() ? Panel->Skips : 0);
		J.SetNumberField(TEXT("talk_advanced"), Panel.IsValid() ? Panel->Advanced : 0);
		J.SetStringField(TEXT("talk_language"), EIText::Language());
		if (const UEICampaignSubsystem* Kept = UEICampaignSubsystem::Get(this)) J.SetNumberField(TEXT("talk_field_speed"), Kept->FieldSpeed);
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-talk.json")), FFileHelper::EEncodingOptions::ForceUnicode);
		break;
	}
	default:
		break;
	}
	++Smoke.Step;
}

// -EIPlayTalkShow=<briefing>: plays it at once as a zone briefing, clicks to
// the first phrase that shows quest items, takes -talkshow.png once the
// figures are captured, closes it and checks the shows are gone.
void UEIBriefingSubsystem::ShowSmokeStep()
{
	FJsonObject& J = *Smoke.Json;
	const FString Base = FPaths::GetBaseFilename(Smoke.Log, false);
	const AEIPortraits* Stage = AEIPortraits::Find(GetWorld());
	auto ShowList = [this]()
	{
		TArray<FString> Out;
		for (const ei::talk::ItemShow& S : Panel.IsValid() ? Panel->Shows : std::vector<ei::talk::ItemShow>())
		{
			Out.Add(FString::Printf(TEXT("%s:%d"), *EIUnreal::Wide(S.item), S.slot));
		}
		return FString::Join(Out, TEXT(","));
	};
	switch (Smoke.Step)
	{
	case 0:
		if (Panel.IsValid() && Panel->Mode != SEIDialogBox::EMode::Hidden)
		{
			Panel->Skip();
			Panel->Finish();
		}
		if (Smoke.ShowId == TEXT("third"))
		{
			// The first briefing whose #show names two units of this zone besides the hero: the second walks
			// to the triangle's corner and back (GitHub #183).
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
			UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this);
			const ei::Database* Db = Data && Data->IsOpen() ? Data->Game().db.get() : nullptr;
			for (const ei::DbRow& Row : Db ? Db->table("briefings") : std::vector<ei::DbRow>())
			{
				const std::string Id = ei::Database::text(Row, "name");
				const std::string Text = Id.empty() ? std::string() : Data->Game().text("briefing " + Id);
				if (Text.empty()) continue;
				TSet<AEIUnit*> Present;
				for (const std::string& Actor : ei::talk::parse(Text).actors)
				{
					AEIUnit* U = Actor == "hero" ? nullptr : ActorUnit(EIUnreal::Wide(Actor));
					if (U && Script && U != Script->Hero() && U->IsAlive()) Present.Add(U);
				}
				if (Present.Num() >= 2)
				{
					Smoke.ShowId = EIUnreal::Wide(Id);
					break;
				}
			}
			J.SetStringField(TEXT("return_brief"), Smoke.ShowId == TEXT("third") ? FString() : Smoke.ShowId);
			if (Smoke.ShowId != TEXT("third"))
			{
				Play(Smoke.ShowId, FString::Printf(TEXT("b.smokeshow.%s"), *Smoke.ShowId), nullptr, false);
				if (AEIUnit* C = Actors[2].Get())
				{
					Smoke.ReturnUnit = C;
					Smoke.ReturnYaw = float(C->GetActorRotation().Yaw);
					Smoke.ReturnSpot = C->GetActorLocation();
					J.SetStringField(TEXT("return_unit"), C->MobName);
					J.SetNumberField(TEXT("return_yaw_before"), Smoke.ReturnYaw);
				}
				J.SetNumberField(TEXT("return_planned"), Returns.Num());
			}
			Smoke.ShowId = TEXT("third");
			break;
		}
		Play(Smoke.ShowId, FString::Printf(TEXT("b.smokeshow.%s"), *Smoke.ShowId), nullptr, true);
		J.SetStringField(TEXT("show_brief"), Smoke.ShowId);
		J.SetBoolField(TEXT("show_active"), IsActive());
		break;
	case 1:
		if (Smoke.ShowId == TEXT("third"))
		{
			// Staged: the third actor stands at its corner, facing the middle.
			if (const AEIUnit* C = Smoke.ReturnUnit.Get())
			{
				J.SetNumberField(TEXT("return_staged_m"), FVector::Dist2D(C->GetActorLocation(), Smoke.ReturnSpot) / 100.0);
			}
			if (bStaging) SkipStaging();
			if (Panel.IsValid())
			{
				Panel->Skip();
				Panel->Finish();
			}
			J.SetBoolField(TEXT("return_closed"), !IsActive());
			break;
		}
		while (Panel.IsValid() && Panel->Shows.empty() && Panel->Mode == SEIDialogBox::EMode::Playing)
		{
			Panel->Next();
		}
		J.SetNumberField(TEXT("show_phrase"), Panel.IsValid() ? Panel->Phrase : -1);
		J.SetStringField(TEXT("show_items"), ShowList());
		break;
	case 2:
		if (Smoke.ShowId == TEXT("third"))
		{
			// Wait for the walk back (at most 2400 frames past this step), then read where it looks.
			const AEIUnit* Walker = Smoke.ReturnUnit.Get();
			const AEIUnitAI* WalkerAI = Walker ? Cast<AEIUnitAI>(Walker->GetController()) : nullptr;
			const bool bWalking = WalkerAI && !WalkerAI->IsIdle();
			if ((!Restores.IsEmpty() || bWalking) && ++Smoke.ReturnWaits < 2400) return;
			J.SetNumberField(TEXT("return_wait_frames"), Smoke.ReturnWaits);
			const AEIUnit* C = Smoke.ReturnUnit.Get();
			J.SetNumberField(TEXT("return_walks"), ReturnWalks);
			J.SetNumberField(TEXT("return_turns"), ReturnTurns);
			J.SetNumberField(TEXT("return_placed"), ReturnPlaced);
			J.SetNumberField(TEXT("return_pending"), Restores.Num());
			if (C)
			{
				J.SetNumberField(TEXT("return_yaw_after"), C->GetActorRotation().Yaw);
				J.SetNumberField(TEXT("return_yaw_error"), FMath::Abs(FMath::FindDeltaAngleDegrees(float(C->GetActorRotation().Yaw), Smoke.ReturnYaw)));
				J.SetNumberField(TEXT("return_spot_error_m"), FVector::Dist2D(C->GetActorLocation(), Smoke.ReturnSpot) / 100.0);
			}
			FString Out;
			const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
			FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
			FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-talk.json")), FFileHelper::EEncodingOptions::ForceUnicode);
			Smoke.Step = 9;
			return;
		}
		J.SetStringField(TEXT("show_items_now"), ShowList());
		J.SetNumberField(TEXT("show_figures"), Panel.IsValid() ? Panel->ShowFigures : -1);
		J.SetNumberField(TEXT("show_stage_items"), Stage ? Stage->NumItems() : -1);
		J.SetNumberField(TEXT("show_items_missing"), Stage ? Stage->ItemsMissing : -1);
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-talkshow.png"), true, false);
		break;
	case 3:
		if (Panel.IsValid())
		{
			Panel->Skip();
			Panel->Finish();
		}
		break;
	case 4:
	{
		J.SetStringField(TEXT("show_items_after"), ShowList());
		J.SetNumberField(TEXT("show_stage_items_after"), Stage ? Stage->NumItems() : -1);
		J.SetNumberField(TEXT("show_completed"), Completed);
		FString Out;
		const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
		FJsonSerializer::Serialize(Smoke.Json.ToSharedRef(), Writer);
		FFileHelper::SaveStringToFile(Out, *(Base + TEXT("-talk.json")), FFileHelper::EEncodingOptions::ForceUnicode);
		Smoke.Step = 9;
		return;
	}
	default:
		break;
	}
	++Smoke.Step;
}
