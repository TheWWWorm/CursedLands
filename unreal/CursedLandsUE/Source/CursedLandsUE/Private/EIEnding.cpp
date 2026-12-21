// The end of the campaign (session.gd leave_zone "endofgame" -> GameHUD.
// _show_ending -> ui/credits_panel.gd CreditsPanel "Crdt"): zone20 leaves for
// the pseudo-zone "endofgame" once the Curse is dead. config/movie.ini's
// [Crdtfin] movies play, then res/outro.res's credits scroll over Crdt.bik
// looping silent with music.reg's Credits track, until they have passed or a
// click or key closes them; [Crdtfout] plays, and the main menu opens
// (AEIMenuGameMode).
#include "EICredits.h"
#include "EICoopBroadcast.h"
#include "EIAudioRetain.h"
#include "EIPcmWave.h"
#include "EIOptions.h"

#include "Components/AudioComponent.h"
#include "Dom/JsonObject.h"
#include "EIFormats_hud.h"
#include "EIGameData.h"
#include "EIMods.h"
#include "EIRenderLighting.h"
#include "EIText.h"
#include "EIMovieSubsystem.h"
#include "EIMusicSubsystem.h"
#include "EIPlayGameMode.h"
#include "EIServer.h"
#include "EICoopSessionSubsystem.h"
#include "Engine/Texture2D.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/Paths.h"
#include "Sound/SoundWaveProcedural.h"


bool AEIPlayGameMode::HoldPause(APlayerController* PC)
{
	if (!PC)
	{
		return false;
	}
	TGuardValue<bool> Hold(bSessionHold, true);
	PC->SetPause(true);
	return GetWorld()->IsPaused();
}

bool AEIPlayGameMode::PresentationHoldsWorld() const
{
	const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	const auto* Session=UEICoopSessionSubsystem::Get(this);
    return (Session && Session->HostLeavePending()) || bEnding || (Movie && (Movie->IsPlaying() || Movie->IsHeld() || Movie->IsWaitingForPeers()));
}

void AEIPlayGameMode::BeginEnding()
{
	if (bEnding)
	{
		return;
	}
	bEnding = true;
	EndingStage = TEXT("fin");
	PendingTravelTo.Empty();
	// ending_active: no more orders; the world waits under the screens. A co-op session's pause policy
	// refuses an ordinary request, so the ending takes the session hold (AUD-d1dde5e).
	HoldPause(GetWorld()->GetFirstPlayerController());
	SetTickableWhenPaused(true);
	if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this))
	{
		Music->MoviePause(true);
	}
	const TArray<FString> Fin = EICreditsMovies(this, "Crdtfin");
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	if (UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this))
	{
		Movie->PlayList(Fin, [Self]
		{
			if (AEIPlayGameMode* Mode = Self.Get())
			{
				Mode->StartCredits();
			}
		});
	}
	else
	{
		StartCredits();
	}
}

void AEIPlayGameMode::StartCredits()
{
	EndingStage = TEXT("credits");
	EICoopBroadcast::Ending(this);  // GameHUD._show_ending on every guest
	// Each guest runs its own credits and outro. The headless process
	// stays paused until the last viewer leaves, without opening a menu.
	if (EIServer::Requested()) return;
	// The seats' one credits sequence (CL-371); without a window or the archives it closes at once (the outro, the end).
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	FEICreditsShown Shown;
	if (!EIStartCredits(*this, Credits, CreditsMusic, [Self](bool bByUser)
		{
			if (AEIPlayGameMode* Mode = Self.Get())
			{
				Mode->CloseCredits(bByUser);
			}
		}, &Shown))
	{
		return;
	}
	bCreditsMovie = Shown.bLoop;
	CreditsTrack = Shown.Track;
	CreditsMusicSeconds = Shown.MusicSeconds;
	CreditsSpeed = Credits->Speed;
	CreditsLines = Credits->Lines.Num();
	TArray<FString> First;
	for (const SEICredits::FLine& L : Credits->Lines)
	{
		if (!L.Text.IsEmpty() && First.Num() < 4)
		{
			First.Add(L.Text);
		}
	}
	CreditsFirst = FString::Join(First, TEXT(" | "));
	// Smoke: -EIPlayCreditsShot=<s> and -EIPlayCreditsClose=<s> (Esc then).
	if (!PlayLog.IsEmpty())
	{
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayCreditsShot="), Credits->ShotAt);
		FParse::Value(FCommandLine::Get(), TEXT("EIPlayCreditsClose="), Credits->CloseAt);
		Credits->ShotPath = FPaths::GetBaseFilename(PlayLog, false) + TEXT("-credits.png");
	}
}

void AEIPlayGameMode::CloseCredits(bool bByUser)
{
	bCreditsByUser = bByUser;
	CreditsShownSeconds = Credits.IsValid() ? float(Credits->ShownFor) : 0.0f;
	EndingStage = TEXT("fout");
	TWeakObjectPtr<AEIPlayGameMode> Self(this);
	EICloseCredits(*this, CreditsMusic, [Self]
	{
		if (AEIPlayGameMode* Mode = Self.Get())
		{
			Mode->EndAfterCredits();
		}
	});
}

TArray<FString> EICreditsMovies(const UObject* Context, const char* Section)
{
	TArray<FString> Out;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	const ei::Bytes B = Data && Data->IsOpen() ? Data->Game().readFile("config/movie.ini") : ei::Bytes();
	for (const std::string& M : ei::credits::iniMovies(std::string(B.begin(), B.end()), Section))
	{
		Out.Add(UTF8_TO_TCHAR(M.c_str()));
	}
	return Out;
}

namespace
{
void StopEndingCreditsTrack(TObjectPtr<UAudioComponent>& Music)
{
	if (!Music)
	{
		return;
	}
	Music->Stop();
	Music->DestroyComponent();
	Music = nullptr;
}
}

bool EIStartCredits(UObject& Seat, TSharedPtr<SEICredits>& Panel, TObjectPtr<UAudioComponent>& Music, TFunction<void(bool)> OnClose,
	FEICreditsShown* Shown)
{
	if (Panel.IsValid() && Panel->bOpen)
	{
		return false;
	}
	UWorld* World = Seat.GetWorld();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(&Seat);
	UGameViewportClient* Viewport = World ? World->GetGameViewport() : nullptr;
	if (!Data || !Data->IsOpen() || !FSlateApplication::IsInitialized() || (!Panel.IsValid() && !Viewport))
	{
		if (OnClose)
		{
			OnClose(false);
		}
		return false;
	}
	if (!Panel.IsValid())
	{
		Panel = SNew(SEICredits);
		Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 1001);  // over the loop's view (1000)
	}
	EIFillCredits(&Seat, *Panel);  // an archive without outro.rtf still scrolls its (empty) text, as the host did
	Panel->OnClose = MoveTemp(OnClose);
	Panel->Open();
	// Movies\Crdt.bik looping, silent, behind the text (its PauseWorld mutes the seat's ordinary music).
	UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(&Seat);
	const bool bLoop = Movie && Movie->PlayLoop(TEXT("crdt"));
	// music.reg "common" Credits: its stream/<track>.mp3 over the scroll.
	const FString Track = EIMusicTrack(&Seat, "Credits");
	StopEndingCreditsTrack(Music);
	float Seconds = 0.0f;
	Music = EIPlayTrack(&Seat, Track, 1.0f, &Seconds);
	if (Shown)
	{
		Shown->Track = Track;
		Shown->MusicSeconds = Seconds;
		Shown->bLoop = bLoop;
	}
	return true;
}

void EICloseCredits(UObject& Seat, TObjectPtr<UAudioComponent>& Music, TFunction<void()> Ended)
{
	StopEndingCreditsTrack(Music);
	UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(&Seat);
	if (!Movie)
	{
		if (Ended)
		{
			Ended();
		}
		return;
	}
	Movie->StopLoop();
	Movie->PlayList(EICreditsMovies(&Seat, "Crdtfout"), MoveTemp(Ended), /*bLocal*/ true);  // CreditsPanel._close: each viewer's own outro
}

void AEIPlayGameMode::EndAfterCredits()
{
	EndingStage = TEXT("ended");
	++Endings;
	if (PlayLog.IsEmpty())
	{
		// GameHUD._show_ending's close: the main menu.
		UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu"));
		return;
	}
	// A smoke run finishes its timeline.
	SetTickableWhenPaused(false);
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetPause(false);
	}
	if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(this))
	{
		Music->MoviePause(false);
	}
}

void AEIPlayGameMode::EndingFields(FJsonObject& J) const
{
	J.SetBoolField(TEXT("ending"), bEnding);
	J.SetStringField(TEXT("ending_stage"), EndingStage);
	J.SetNumberField(TEXT("endings"), Endings);
	J.SetNumberField(TEXT("credits_lines"), CreditsLines);
	J.SetStringField(TEXT("credits_first"), CreditsFirst);
	J.SetNumberField(TEXT("credits_speed"), CreditsSpeed);
	J.SetBoolField(TEXT("credits_movie"), bCreditsMovie);
	J.SetStringField(TEXT("credits_track"), CreditsTrack);
	J.SetNumberField(TEXT("credits_music_seconds"), CreditsMusicSeconds);
	J.SetNumberField(TEXT("credits_shown_seconds"), CreditsShownSeconds);
	J.SetBoolField(TEXT("credits_closed_by_user"), bCreditsByUser);
	J.SetNumberField(TEXT("credits_text_height"), Credits.IsValid() ? Credits->TextH : 0.0f);
	J.SetNumberField(TEXT("god_mode"), GodMode);
}

// -EIPlayEnding: at 30 % of the run the script's LeaveToZone(0, "endofgame", 0)
// (zone20's last line), with -EIPlayMovies -EIPlayMovieSkip=<s> for the movies
// and -EIPlayCreditsShot / -EIPlayCreditsClose for the credits.
void AEIPlayGameMode::EndingSmoke()
{
	static const bool bOn = FParse::Param(FCommandLine::Get(), TEXT("EIPlayEnding"));
	if (!bOn || bEndingSmokeDone || LoadedSave || Elapsed < PlaySeconds * 0.3f)
	{
		return;
	}
	bEndingSmokeDone = true;
	LeaveToZone(TEXT("endofgame"), 1);
}

TArray<SEICredits::FLine> EIGraphicsCreditLines()
{
	TArray<SEICredits::FLine> Out;
	const TSharedPtr<FSlateFontMeasure> Measure =
		FSlateApplication::IsInitialized() ? FSlateApplication::Get().GetRenderer()->GetFontMeasureService().ToSharedPtr() : nullptr;
	auto Lines = ei::credits::graphicsCredits(EI_WITH_DLSS != 0, EIRenderLighting::BuiltIn(), EI_WITH_FSR != 0);
	Lines.push_back({"Cursed Lands uses Unreal® Engine. Unreal® is a trademark or registered trademark of Epic Games, Inc. in the United States of America and elsewhere."});
	Lines.push_back({"Unreal® Engine, Copyright 1998 – 2026, Epic Games, Inc. All rights reserved."});
	Lines.emplace_back();
	for (const ei::credits::Line& L : Lines)
	{
		const FLinearColor Colour = FLinearColor(FColor(uint8(L.color >> 16), uint8(L.color >> 8), uint8(L.color)));
		const FString Text = L.text.empty() ? FString() : EIText::T(UTF8_TO_TCHAR(L.text.c_str()));
		// The RichTextLabel wraps; the credits box is 780 points of the 800 x 600 frame.
		const FSlateFontInfo Font = EIUIFont::Info(ei::credits::fontPx(L.fs));
		auto Width = [&](const FString& S) {return Measure.IsValid() ? float(Measure->Measure(S, Font).X) : float(S.Len() * ei::credits::fontPx(L.fs)) * 0.5f;};
		TArray<FString> Words;
		Text.ParseIntoArray(Words, TEXT(" "), true);
		FString Row;
		for (const FString& W : Words)
		{
			const FString Next = Row.IsEmpty() ? W : Row + TEXT(" ") + W;
			if (!Row.IsEmpty() && Width(Next) > 740.0f) {Out.Add({Row, false, L.fs, Colour});Row = W;}
			else Row = Next;
		}
		Out.Add({Row, false, L.fs, Colour});
	}
	return Out;
}

bool EIFillCredits(const UObject* Context, SEICredits& Into)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen())
	{
		return false;
	}
	ei::GameData& Game = Data->Game();
	// res/outro.res: credits.scr "#scroll 25 outro.rtf".
	const auto Outro = ei::ResArchive::open(Game.findFile("res/outro.res"));
	// GH-308: a mod's credits script and text laid over the archive, as sfx.res and speech.res are when opened.
	if (Outro) EIMods::Overlay("outro.res", *Outro);
	ei::credits::Scroll Scroll;
	std::vector<ei::credits::Line> Lines;
	if (Outro)
	{
		if (Outro->has("credits.scr"))
		{
			const ei::Bytes Scr = Outro->read("credits.scr");
			Scroll = ei::credits::parseScroll(std::string(Scr.begin(), Scr.end()));
		}
		if (Outro->has(Scroll.file))
		{
			const int CodePage = Game.codePage;
			Lines = ei::credits::parseRtf(Outro->read(Scroll.file), [CodePage](const std::string& S)
			{
				return ei::text::toUtf8(ei::Bytes(S.begin(), S.end()), CodePage);
			});
		}
	}
	Into.Lines.Reset();
	// GraphicsAttribution.credits_bbcode ahead of the scroll: what this package carries.
	Into.Lines.Append(EIGraphicsCreditLines());
	for (const ei::credits::Line& L : Lines)
	{
		Into.Lines.Add({UTF8_TO_TCHAR(L.text.c_str()), L.bold, L.fs, FLinearColor(FColor(uint8(L.color >> 16), uint8(L.color >> 8), uint8(L.color)))});
	}
	Into.Speed = Scroll.speed;
	return Outro != nullptr;
}

FString EIMusicTrack(const UObject* Context, const char* Key, const FString& Fallback)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (!Data || !Data->IsOpen())
	{
		return Fallback;
	}
	const ei::reg::File Reg = ei::reg::parse(Data->Game().readFile("res/music.reg"));
	for (const auto& [SectionName, Section] : Reg)
	{
		const auto It = ei::lower(SectionName) == "common" ? Section.find(Key) : Section.end();
		if (It != Section.end() && !It->second.strings.empty())
		{
			return UTF8_TO_TCHAR(It->second.strings[0].c_str());
		}
	}
	return Fallback;
}

UAudioComponent* EIPlayTrack(UObject* Context, const FString& Track, float Volume, float* OutSeconds)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	const ei::Bytes Mp3 = Data && Data->IsOpen() && !Track.IsEmpty() ? Data->Game().readFile("stream/" + ei::lower(TCHAR_TO_UTF8(*Track)) + ".mp3") : ei::Bytes();
	TArray<int16> Pcm;
	int32 Channels = 2, Rate = 44100;
	if (Mp3.empty() || !UEIMusicSubsystem::DecodeMp3(TArray<uint8>(Mp3.data(), int32(Mp3.size())), Pcm, Channels, Rate) || Pcm.IsEmpty())
	{
		return nullptr;
	}
	// It ends with its samples (EIPcmWave.h), so the menu sees the theme's end and starts it over.
	USoundWaveProcedural* Wave = EIAudioRetain::NewPcmWave(Pcm.GetData(), Pcm.Num(), false);
	EIAudioRetain::HoldFor(Wave, float(Pcm.Num()) / float(Rate * Channels));
	Wave->SetSampleRate(Rate);
	Wave->NumChannels = Channels;
	Wave->Duration = float(Pcm.Num()) / float(Rate * Channels);
	Wave->SoundGroup = SOUNDGROUP_Music;
	Wave->Priority = EIAudioRetain::StreamPriority;  // a theme keeps its voice when the effects fill the mixer
	EIOptions::Track(Wave, EIOptions::ESound::Stream);  // volume_stream
	UAudioComponent* Sound = UGameplayStatics::CreateSound2D(Context, Wave, Volume, 1.0f, 0.0f, nullptr, false, false);
	if (Sound)
	{
		Sound->bIsUISound = true;
		Sound->Play();
	}
	if (OutSeconds)
	{
		*OutSeconds = Wave->Duration;
	}
	return Sound;
}
