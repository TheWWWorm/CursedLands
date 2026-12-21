#include "EIMovieSubsystem.h"
#include "EIServer.h"
#include "EICoopBroadcast.h"
#include "EIAudioRetain.h"

#include "Components/AudioComponent.h"
#include "Dom/JsonObject.h"
#include "EIGameData.h"
#include "EIMods.h"
#include "EIUnrealConvert.h"
#include "Misc/FileHelper.h"
#include "EIMusicSubsystem.h"
#include "EIOptions.h"
#include "EIPlayGameMode.h"
#include "EIText.h"
#include "EIUIFont.h"
#include "Engine/GameInstance.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "UObject/UObjectGlobals.h"
#include "Misc/Paths.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Sound/SoundWaveProcedural.h"
#include "Styling/CoreStyle.h"
#include "UnrealClient.h"
#include "Widgets/SLeafWidget.h"

// MoviePlayer's view: black over the whole window, the frame letterboxed
// (aspect kept, filtered). It holds the keys and the mouse while it is up:
// Esc or Space skips (the original); a click or a tap skips only on the Skip
// button, bottom right inside the safe area (Godot's movie_player.gd), which
// a touch-only device needs. A looping background (credits) has none.
class SEIMovieView : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SEIMovieView) {}
	SLATE_END_ARGS()

	TWeakObjectPtr<UEIMovieSubsystem> Owner;
	int32 SkipKeys = 0, SkipTaps = 0;

	void Construct(const FArguments&)
	{
		SetVisibility(EVisibility::Collapsed);
	}

	void Show(UTexture2D* Texture, int32 W, int32 H, bool bFocus = true)
	{
		Waiting.Reset();
		Frame.SetResourceObject(Texture);
		Frame.ImageSize = FVector2f(float(W), float(H));
		FrameSize = FVector2f(float(W), float(H));
		SetVisibility(bFocus ? EVisibility::Visible : EVisibility::HitTestInvisible);
		if (bFocus && FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));
		}
	}

	// movie_player.gd wait_for_peers: black, the label in the middle, no Skip button; it keeps the input.
	void ShowWaiting(const FString& Text)
	{
		Waiting = Text;
		Frame.SetResourceObject(nullptr);
		FrameSize = FVector2f::ZeroVector;
		SetVisibility(EVisibility::Visible);
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));
		}
	}
	bool IsWaiting() const { return !Waiting.IsEmpty(); }

	void Hide()
	{
		Waiting.Reset();
		SetVisibility(EVisibility::Collapsed);
		Frame.SetResourceObject(nullptr);
		if (FSlateApplication::IsInitialized() && HasAnyUserFocus().IsSet())
		{
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
		}
	}

	virtual bool SupportsKeyboardFocus() const override { return true; }

	// At least 48 units tall (a touch target), scaled with the window from 1080 lines, 16 from the safe edges.
	static float SkipHeight(const FVector2f& Size) { return FMath::Max(48.0f, Size.Y * 48.0f / 1080.0f); }
	static FSlateFontInfo SkipFont(const FVector2f& Size) { return EIUIFont::Info(FMath::RoundToInt(SkipHeight(Size) * 0.42f)); }
	FSlateRect SkipRect(const FVector2f& Size, float Scale) const
	{
		FMargin Safe(0.0f);
		if (FSlateApplication::IsInitialized()) FSlateApplication::Get().GetSafeZoneSize(Safe, FVector2D(Size));  // in the size's units
		const float H = SkipHeight(Size), Gap = H / 3.0f;
		float TextW = H * 2.0f;
		if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
			TextW = float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(EIText::T(TEXT("Skip")), SkipFont(Size), Scale).X) / Scale;
		const float W = FMath::Max(H * 2.0f, TextW + H);
		const float Right = Size.X - Safe.Right - Gap, Bottom = Size.Y - Safe.Bottom - Gap;
		return FSlateRect(Right - W, Bottom - H, Right, Bottom);
	}

	// A press on the button skips; anywhere else nothing happens (as before).
	bool PressAt(const FGeometry& G, const FVector2f& Screen)
	{
		if (GetVisibility() != EVisibility::Visible || IsWaiting()) return false;
		const FVector2f Local = G.AbsoluteToLocal(Screen);
		if (!SkipRect(G.GetLocalSize(), G.Scale > 0.0f ? G.Scale : 1.0f).ContainsPoint(Local)) return false;
		++SkipTaps;
		if (UEIMovieSubsystem* M = Owner.Get()) M->Skip();
		return true;
	}
	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D::ZeroVector; }

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& G, const FSlateRect&, FSlateWindowElementList& Out, int32 Layer,
		const FWidgetStyle&, bool) const override
	{
		const FVector2f Size = G.GetLocalSize();
		FSlateDrawElement::MakeBox(Out, Layer, G.ToPaintGeometry(), FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None,
			FLinearColor::Black);
		if (FrameSize.X > 0.0f && FrameSize.Y > 0.0f && Frame.GetResourceObject())
		{
			const float K = FMath::Min(Size.X / FrameSize.X, Size.Y / FrameSize.Y);
			const FVector2f Drawn = FrameSize * K;
			FSlateDrawElement::MakeBox(Out, Layer + 1, G.ToPaintGeometry(Drawn, FSlateLayoutTransform(1.0f, (Size - Drawn) * 0.5f)), &Frame,
				ESlateDrawEffect::None, FLinearColor::White);
		}
		if (IsWaiting())
		{
			// Rasterized at its displayed size: 32 units at 1080 lines, scaled with the window.
			const float Scale = G.Scale > 0.0f ? G.Scale : 1.0f;
			const FSlateFontInfo Font = EIUIFont::Info(FMath::RoundToInt(FMath::Max(24.0f, Size.Y * 32.0f / 1080.0f)));
			const FVector2f Text = FVector2f(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Waiting, Font, Scale)) / Scale;
			FSlateDrawElement::MakeText(Out, Layer + 1, G.ToPaintGeometry(Text, FSlateLayoutTransform(1.0f, (Size - Text) * 0.5f)), Waiting, Font,
				ESlateDrawEffect::None, EIUIFont::TextColor);
			return Layer + 1;
		}
		if (GetVisibility() == EVisibility::Visible)
		{
			// Rasterized at its displayed size: the font is measured and drawn at the geometry's scale.
			const float Scale = G.Scale > 0.0f ? G.Scale : 1.0f;
			const FSlateRect R = SkipRect(Size, Scale);
			const FVector2f At(R.Left, R.Top), Box = R.GetSize2f();
			const FSlateBrush* White = FCoreStyle::Get().GetBrush("WhiteBrush");
			FSlateDrawElement::MakeBox(Out, Layer + 2, G.ToPaintGeometry(Box, FSlateLayoutTransform(1.0f, At)), White, ESlateDrawEffect::None,
				FLinearColor(0.0f, 0.0f, 0.0f, 0.6f));
			const TArray<FVector2f> Edge = {At, At + FVector2f(Box.X, 0.0f), At + Box, At + FVector2f(0.0f, Box.Y), At};
			FSlateDrawElement::MakeLines(Out, Layer + 3, G.ToPaintGeometry(), Edge, ESlateDrawEffect::None, EIUIFont::TextColor * FLinearColor(1, 1, 1, 0.7f), true, 1.5f);
			const FString Word = EIText::T(TEXT("Skip"));
			const FSlateFontInfo Font = SkipFont(Size);
			const FVector2f Text = FVector2f(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Word, Font, Scale)) / Scale;
			FSlateDrawElement::MakeText(Out, Layer + 3, G.ToPaintGeometry(Text, FSlateLayoutTransform(1.0f, At + (Box - Text) * 0.5f)), Word, Font,
				ESlateDrawEffect::None, EIUIFont::TextColor);
			return Layer + 3;
		}
		return Layer + 1;
	}

	virtual FReply OnKeyDown(const FGeometry&, const FKeyEvent& E) override
	{
		if (!IsWaiting() && (E.GetKey() == EKeys::Escape || E.GetKey() == EKeys::SpaceBar))
		{
			++SkipKeys;
			if (UEIMovieSubsystem* M = Owner.Get())
			{
				M->Skip();
			}
		}
		return FReply::Handled();
	}

	virtual FReply OnMouseButtonDown(const FGeometry& G, const FPointerEvent& E) override
	{
		if (E.GetEffectingButton() == EKeys::LeftMouseButton) PressAt(G, E.GetScreenSpacePosition());
		return FReply::Handled();
	}
	virtual FReply OnTouchStarted(const FGeometry& G, const FPointerEvent& E) override
	{
		PressAt(G, E.GetScreenSpacePosition());
		return FReply::Handled();
	}

private:
	FSlateBrush Frame;
	FVector2f FrameSize = FVector2f::ZeroVector;
	FString Waiting;
};

UEIMovieSubsystem* UEIMovieSubsystem::Get(const UObject* WorldContext)
{
	const UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	const UGameInstance* Instance = World ? World->GetGameInstance() : nullptr;
	return Instance ? Instance->GetSubsystem<UEIMovieSubsystem>() : nullptr;
}

void UEIMovieSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	// GitHub #199: the film's view is held here, so it outlives the level; the film went on over the new world
	// with bPlaying on. Meanwhile the console, the exit cursor and briefings waited on it, and its queue and
	// list callback then ran in the new world.
	PreLoadMapHandle = FCoreUObjectDelegates::PreLoadMap.AddUObject(this, &UEIMovieSubsystem::OnPreLoadMap);
	const TCHAR* Cmd = FCommandLine::Get();
	FParse::Value(Cmd, TEXT("EIPlayLog="), PlayLog);
	FString One;
	bSmokeMovies = FParse::Param(Cmd, TEXT("EIPlayMovies")) || FParse::Value(Cmd, TEXT("EIPlayMovie="), One);
	FParse::Value(Cmd, TEXT("EIPlayMovieSkip="), SkipAt);
	FParse::Value(Cmd, TEXT("EIPlayMovieWaitShot="), WaitShotAt);
	FParse::Value(Cmd, TEXT("EIPlayMovieShotName="), ShotMovie);
	FString ShotList;
	if (FParse::Value(Cmd, TEXT("EIPlayMovieShot="), ShotList, false))
	{
		TArray<FString> Parts;
		ShotList.ParseIntoArray(Parts, TEXT(","));
		for (const FString& P : Parts)
		{
			ShotAt.Add(FCString::Atof(*P));
		}
	}
}

void UEIMovieSubsystem::OnPreLoadMap(const FString&)
{
	EndForLevelChange();
}

void UEIMovieSubsystem::EndForLevelChange()
{
	if (!bPlaying && !bHeld && !bWaitingPeers && Queue.IsEmpty() && !ListDone)
	{
		return;
	}
	++LevelChangeStops;
	EndPeerWait();
	Queue.Reset();
	ListDone = nullptr;
	bLocalList = false;
	bHeld = false;
	DeferredSaves.Reset();  // _cancel_movie: the saves belonged to the world that is going
	if (bPlaying)
	{
		Finish(true);
	}
}

bool UEIMovieSubsystem::DefersSave(const FString& Slot, const FString& Name)
{
	if (!bHeld)
	{
		return false;
	}
	DeferredSaves.Add(Slot, Name);
	++SavesDeferred;
	return true;
}

void UEIMovieSubsystem::WriteDeferredSaves()
{
	if (bHeld || bPlaying || DeferredSaves.IsEmpty())
	{
		return;
	}
	TMap<FString, FString> Saves = MoveTemp(DeferredSaves);
	DeferredSaves.Reset();
	for (const TPair<FString, FString>& S : Saves)
	{
		++DeferredSavesWritten;
		if (WriteDeferredSave)
		{
			WriteDeferredSave(S.Key, S.Value);
		}
		else if (UWorld* World = GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr)
		{
			if (AEIPlayGameMode* Mode = World->GetAuthGameMode<AEIPlayGameMode>())
			{
				Mode->SaveToSlot(*S.Key, S.Value);
			}
		}
	}
}

void UEIMovieSubsystem::Deinitialize()
{
	FCoreUObjectDelegates::PreLoadMap.Remove(PreLoadMapHandle);
	// Finishing playback during shutdown must leave the rest of the list cancelled.
	Queue.Reset();
	ListDone = nullptr;
	if (bPlaying)
	{
		Finish(true);
	}
	if (View.IsValid())
	{
		View->Owner.Reset();
	}
	View.Reset();
	Super::Deinitialize();
}

void UEIMovieSubsystem::Play(const FString& Name)
{
	++Requested;
	const FString N = FPaths::GetBaseFilename(Name.TrimStartAndEnd()).ToLower();
	if (N.IsEmpty())
	{
		++Unplayed;
		LastUnplayed = TEXT("(no name)");
		return;
	}
	// The remake's tools end movies at once (MoviePlayer.enabled).
	if (!PlayLog.IsEmpty() && !bSmokeMovies)
	{
		++Unplayed;
		LastUnplayed = N + TEXT(" (smoke)");
		return;
	}
	// Session.broadcast queues while its movie event is active, the host's hold after its own copy included
	// (AUD-d12e8ef): a film started then replaced the serial the guests were still watching.
	if (bPlaying || bHeld)
	{
		if (bHeld || N != Current)  // the same film again after this one's end is a new request
		{
			Queue.Add(N);
			++Queued;
		}
		return;
	}
	if (!Start(N))
	{
		++Unplayed;
		LastUnplayed = N;
		// The next one leaves the queue before it is tried (Godot session.gd pops first; the original's
		// PlayMovies loop advances after every attempt): a second missing film is not retried for ever.
		if (!Queue.IsEmpty())
		{
			const FString Next = Queue[0];
			Queue.RemoveAt(0);
			Play(Next);
		}
	}
}

std::vector<uint8_t> UEIMovieSubsystem::ReadMovie(UEIGameDataSubsystem& Data, const FString& Name, FString* From)
{
	// GitHub #141: a mounted mod's film of that name first ("movies" overrides), then the game's Movies folder.
	const std::string Entry = EIUnreal::Utf8(Name.ToLower()) + ".bik";
	const auto& Overrides = EIMods::Current().overrides;
	if (const auto Set = Overrides.find("movies"); Set != Overrides.end())
	{
		if (const auto It = Set->second.find(Entry); It != Set->second.end())
		{
			TArray<uint8> Bytes;
			if (FFileHelper::LoadFileToArray(Bytes, *EIUnreal::Wide(It->second)))
			{
				if (From) *From = EIUnreal::Wide(It->second);
				return ei::Bytes(Bytes.GetData(), Bytes.GetData() + Bytes.Num());
			}
		}
	}
	if (From) *From = TEXT("movies/") + Name + TEXT(".bik");
	return Data.Game().readFile("movies/" + EIUnreal::Utf8(Name) + ".bik");
}

bool UEIMovieSubsystem::Start(const FString& Name)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	if (!Data || !Data->IsOpen() || !World)
	{
		return false;
	}
	if (EIServer::Requested())
	{
		// The server has no screen. Give the serial to the viewers and
		// release the local seat immediately, without opening a Bink file.
		if (bLocalList || bLoop) return false;
		EICoopBroadcast::HostMovie(this, Name);
		if (!EICoopBroadcast::HoldMovie(this)) return false;
		PauseWorld(true);
		bHeld = true;
		++Holds;
		return true;
	}
	ei::Bytes File = ReadMovie(*Data, Name);
	if (File.empty())
	{
		LastError = Name + TEXT(": missing");
		return false;
	}
	Movie = MakeUnique<ei::bink::Movie>();
	if (!Movie->open(std::move(File)))
	{
		LastError = Name + TEXT(": ") + UTF8_TO_TCHAR(Movie->error.c_str());
		Movie.Reset();
		return false;
	}
	Current = Name;
	Names += (Names.IsEmpty() ? TEXT("") : TEXT(" ")) + Name;
	++Played;
	Width = Movie->width;
	Height = Movie->height;
	FrameCount = Movie->frameCount;
	Fps = float(Movie->fps());
	DecodeMs = 0.0f;
	// The sound track (the first audio track), decoded ahead of the picture (PumpAudio, AUD-be158a4): its first
	// seconds now, the rest as the film plays.
	AudioSamples = AudioRate = AudioChannels = AudioFrames = AudioStartFrames = 0;
	AudioDecodeMs = 0.0f;
	AudioTrack.Reset();
	if (!Movie->tracks.empty() && !bLoop)
	{
		AudioTrack = MakeUnique<ei::bink::Audio>(Movie->tracks[0], Movie->revision);
		AudioRate = AudioTrack->rate;
		AudioChannels = AudioTrack->channels;
		if (!AudioTrack->supported || AudioRate <= 0 || AudioChannels <= 0)
		{
			AudioTrack.Reset();
		}
		else
		{
			const float Seconds = Fps > 0.0f ? float(FrameCount) / Fps : 0.0f;
			USoundWaveProcedural* Wave = EIAudioRetain::NewWave();
			EIAudioRetain::HoldFor(Wave, Seconds);
			Wave->SetSampleRate(AudioRate);
			Wave->NumChannels = AudioChannels;
			Wave->Duration = Seconds;
			Wave->SoundGroup = SOUNDGROUP_Default;
			Wave->Priority = EIAudioRetain::StreamPriority;  // the film's sound keeps its voice
			Wave->bLooping = false;
			EIOptions::Track(Wave, EIOptions::ESound::Stream);  // volume_stream (the Movie bus)
			SoundWave = Wave;
			PumpAudio(-1);
			AudioStartFrames = AudioFrames;
			Sound = UGameplayStatics::CreateSound2D(World, Wave, 1.0f, 1.0f, 0.0f, nullptr, true, false);
			if (Sound)
			{
				Sound->bIsUISound = true;  // heard while the world is paused
			}
		}
	}
	if (!Texture || Texture->GetSizeX() != Width || Texture->GetSizeY() != Height)
	{
		Texture = UTexture2D::CreateTransient(Width, Height, PF_B8G8R8A8);
		if (Texture)
		{
			Texture->SRGB = true;
			Texture->Filter = TF_Bilinear;
			Texture->AddressX = TA_Clamp;
			Texture->AddressY = TA_Clamp;
			Texture->UpdateResource();
		}
	}
	if (UGameViewportClient* Viewport = Instance->GetGameViewportClient())
	{
		if (!View.IsValid())
		{
			View = SNew(SEIMovieView);
			View->Owner = this;
		}
		// A level change takes every viewport widget away: put it back each time.
		Viewport->RemoveViewportWidgetContent(View.ToSharedRef());
		Viewport->AddViewportWidgetContent(View.ToSharedRef(), 1000);
		View->Show(Texture, Width, Height, !bLoop);
	}
	PauseWorld(true);
	if (Sound)
	{
		Sound->Play();
	}
	if (RemoteSerial < 0 && !bLoop && !bLocalList)
	{
		EICoopBroadcast::HostMovie(this, Name);  // Session.broadcast "movie" with its serial
	}
	Decoded = -1;
	bPlaying = true;
	bSkipSent = false;
	ShotsTaken = 0;
	StartedAt = FPlatformTime::Seconds();
	LastTickAt = 0.0;
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &UEIMovieSubsystem::TickMovie));
	TickMovie(0.0f);
	return true;
}

void UEIMovieSubsystem::PumpAudio(int32 Shown)
{
	USoundWaveProcedural* Wave = SoundWave.Get();
	if (!AudioTrack || !Movie || !Wave)
	{
		return;
	}
	const int32 Due = ei::bink::audioFramesDue(Shown, double(Fps), FrameCount);
	if (AudioFrames >= Due)
	{
		return;
	}
	const double T0 = FPlatformTime::Seconds();
	std::vector<int16_t> Pcm;
	for (; AudioFrames < Due; ++AudioFrames)
	{
		AudioTrack->decode(Movie->audioPacket(AudioFrames), Pcm);
	}
	AudioDecodeMs += float((FPlatformTime::Seconds() - T0) * 1000.0);
	if (!Pcm.empty())
	{
		AudioSamples += int32(Pcm.size());
		Wave->QueueAudio(reinterpret_cast<const uint8*>(Pcm.data()), int32(Pcm.size() * sizeof(int16_t)));
	}
}

bool UEIMovieSubsystem::TickMovie(float)
{
	if (!bPlaying || !Movie)
	{
		return false;
	}
	// The engine can return keyboard focus to the viewport after starting the first film.
	if (!bLoop && View.IsValid() && !View->HasKeyboardFocus() && FSlateApplication::IsInitialized())
	{
		FSlateApplication& Slate = FSlateApplication::Get();
		const TSharedPtr<SWindow> Window = Slate.FindWidgetWindow(View.ToSharedRef());
		const TSharedPtr<SWidget> Focused = Slate.GetKeyboardFocusedWidget();
		if (Window && (!Focused || Slate.FindWidgetWindow(Focused.ToSharedRef()) == Window))
		{
			Slate.SetKeyboardFocus(View);
		}
	}
	const double Now = FPlatformTime::Seconds(), T = Now - StartedAt;
	ShownSeconds = float(T);
	// LDP-e42b6a8 (Q-92): the film's smoothness while the start zone is prepared behind it, as the longest gap between
	// two ticks and the frames a late tick never showed (movie_tick_gap_max_ms, movie_frames_late).
	if (LastTickAt > 0.0) TickGapMaxMs = FMath::Max(TickGapMaxMs, float((Now - LastTickAt) * 1000.0));
	LastTickAt = Now;
	// Smoke: screenshots with the UI, then Esc through the view.
	if (!PlayLog.IsEmpty())
	{
		if (!bLoop && (ShotMovie.IsEmpty() || Current.Equals(ShotMovie, ESearchCase::IgnoreCase))
			&& ShotsTaken < ShotAt.Num() && T >= ShotAt[ShotsTaken])
		{
			FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("%s-movie-%d.png"), *FPaths::GetBaseFilename(PlayLog, false), ShotsTaken + 1), true, false);
			++ShotsTaken;
			++Shots;
		}
		if (SkipAt >= 0.0f && !bSkipSent && !bLoop && T >= SkipAt && FSlateApplication::IsInitialized())
		{
			bSkipSent = true;
			FSlateApplication::Get().ProcessKeyDownEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
			FSlateApplication::Get().ProcessKeyUpEvent(FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
			if (!bPlaying && WaitShotAt >= 0.0f && !bWaitingPeers)
			{
				// Smoke: the co-op waiting overlay (AUD-a78d7cb) as a guest that finished first sees it, then its release.
				WaitForPeers();
				const FString Shot = FString::Printf(TEXT("%s-movie-wait.png"), *FPaths::GetBaseFilename(PlayLog, false));
				FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Shot, Ticks = 0](float) mutable
				{
					if (Ticks++ == 0)
					{
						FScreenshotRequest::RequestScreenshot(Shot, true, false);
						return true;
					}
					EndPeerWait();
					return false;
				}), WaitShotAt);
			}
			if (!bPlaying)
			{
				return false;
			}
		}
	}
	int32 F = int32(T * Fps);
	if (F >= FrameCount && bLoop && FrameCount > 0 && Fps > 0.0f)
	{
		// MoviePlayer.loop: start over (frame 0 is a key frame), every whole loop of a long stall at once
		// (AUD-d593d99: one loop a tick decoded the same frames again on each following tick).
		const ei::bink::LoopClock Clock = ei::bink::foldLoop(StartedAt + T, StartedAt, FrameCount, double(Fps));
		StartedAt = Clock.start;
		F = Clock.frame;
		Decoded = -1;
		Loops += FMath::Max(1, Clock.periods);
	}
	if (F >= FrameCount)
	{
		Finish(false);
		return false;
	}
	PumpAudio(F);
	if (F > Decoded)
	{
		const double T0 = FPlatformTime::Seconds();
		FramesLate += FMath::Max(0, F - Decoded - 1);
		bool bNewPicture = false;
		while (Decoded < F)
		{
			if (!Movie->decode(++Decoded))
			{
				++DecodeErrors;
				LastError = FString::Printf(TEXT("%s frame %d: %hs"), *Current, Decoded, Movie->error.c_str());
			}
			// A frame cut off by the file's end changes nothing (port audit AUD-4d990ca); one with a decode
			// error is still a produced picture, as before.
			if (Movie->truncated(Decoded))
			{
				++FramesCut;
			}
			else
			{
				bNewPicture = true;
			}
			++FramesDecoded;
		}
		DecodeMs += float((FPlatformTime::Seconds() - T0) * 1000.0);
		if (bNewPicture)
		{
			Upload();
			++FramesShown;
		}
	}
	return true;
}

// A frame's buffer and its region, reused once the render thread has copied them.
struct FEIMovieUploadBuffer
{
	TArray<uint8> Pixels;
	FUpdateTextureRegion2D Region;
};
struct FEIMovieUploadPool
{
	FCriticalSection Lock;
	TArray<TUniquePtr<FEIMovieUploadBuffer>> Free;
	int32 Made = 0;  // buffers ever allocated (the test's)
	FEIMovieUploadBuffer* Take(int32 W, int32 H)
	{
		const int32 Bytes = W * H * 4;
		TUniquePtr<FEIMovieUploadBuffer> Buffer;
		{
			FScopeLock Guard(&Lock);
			while (!Buffer && !Free.IsEmpty())
			{
				TUniquePtr<FEIMovieUploadBuffer> B = Free.Pop(EAllowShrinking::No);
				if (B->Pixels.Num() == Bytes) Buffer = MoveTemp(B);  // another film's size goes
			}
		}
		if (!Buffer)
		{
			Buffer = MakeUnique<FEIMovieUploadBuffer>();
			Buffer->Pixels.SetNumUninitialized(Bytes);
			FPlatformAtomics::InterlockedIncrement(&Made);
		}
		Buffer->Region = FUpdateTextureRegion2D(0, 0, 0, 0, W, H);
		return Buffer.Release();
	}
	void Give(FEIMovieUploadBuffer* Buffer)
	{
		FScopeLock Guard(&Lock);
		if (Free.Num() < 3) Free.Emplace(Buffer);  // a frame in flight or two
		else delete Buffer;
	}
};

int32 EIMovieUploadsMade(const FEIMovieUploadPool& Pool)
{
	return Pool.Made;
}

void UEIMovieSubsystem::Upload()
{
	if (!Texture || !Movie)
	{
		return;
	}
	if (!UploadPool.IsValid()) UploadPool = MakeShared<FEIMovieUploadPool, ESPMode::ThreadSafe>();
	// The render thread copies the texels later: the picture goes into a pooled buffer it hands back afterwards.
	FEIMovieUploadBuffer* Buffer = UploadPool->Take(Width, Height);
	Movie->bgra(Buffer->Pixels.GetData());
	if (!Texture->GetResource() || !Texture->GetResource()->GetTexture2DResource())
	{
		// No resource (a null renderer): UpdateTextureRegions would neither upload nor call back, and the buffer
		// was lost each frame.
		UploadPool->Give(Buffer);
		return;
	}
	Texture->UpdateTextureRegions(0, 1, &Buffer->Region, Width * 4, 4, Buffer->Pixels.GetData(),
		[Pool = UploadPool, Buffer](uint8*, const FUpdateTextureRegion2D*) { Pool->Give(Buffer); });
}

void UEIMovieSubsystem::Skip()
{
	if (bPlaying)
	{
		Finish(true);
	}
}

void UEIMovieSubsystem::Finish(bool bSkipped)
{
	bPlaying = false;
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	TickHandle.Reset();
	if (Sound)
	{
		Sound->Stop();
		Sound->DestroyComponent();
		Sound = nullptr;
	}
	// AUD-4f740c3: the whole decoded track was kept for twice the film's length plus the grace (167 s, 13 MiB for the
	// base intro) after a skip. Stopped, it is the mixer's stop grace only (movie_player.gd clears its stream at stop).
	if (USoundWaveProcedural* Wave = SoundWave.Get())
	{
		EIAudioRetain::HoldFor(Wave, 0.0f);
	}
	SoundWave.Reset();
	AudioTrack.Reset();
	if (View.IsValid())
	{
		View->Hide();
	}
	Movie.Reset();
	++(bSkipped ? Skipped : Finished);
	UE_LOG(LogTemp, Display, TEXT("EIMovie %s %s at %.2f s: %d frames late, longest tick %.0f ms"), *Current,
		bSkipped ? TEXT("skipped") : TEXT("ended"), ShownSeconds, FramesLate, TickGapMaxMs);
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	if (const AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr)
	{
		if (Mode->HasPendingTravel())
		{
			++TravelHeld;
		}
	}
	bLoop = false;
	if (RemoteSerial >= 0)
	{
		// A guest's copy: its end is acknowledged unless the host's release ended it.
		if (!bReleasing)
		{
			AckRemote();
			// Port audit AUD-a78d7cb: game_hud.gd _movie_finished. The film ended here; the others still watch it.
			WaitSerial = RemoteSerial;
			WaitForPeers();
		}
		RemoteSerial = -1;
		// _exit_tree's movie_audio_release: with the waiting overlay (EndPeerWait), or now when nothing waits.
		if (!bWaitingPeers) PauseWorld(false);  // a guest never set PausedWorld: only the music
		return;
	}
	if (EICoopBroadcast::HoldMovie(this))
	{
		// Session._release_movie waits for every guest.
		bHeld = true;
		++Holds;
		WaitForPeers();
		return;
	}
	Continue();
}

void UEIMovieSubsystem::Continue()
{
	PauseWorld(false);
	if (!Queue.IsEmpty())
	{
		const FString Next = Queue[0];
		Queue.RemoveAt(0);
		Play(Next);
	}
	MaybeListDone();
	WriteDeferredSaves();  // once the release ends the films (_release_movie with an empty queue)
}

void UEIMovieSubsystem::WaitForPeers()
{
	if (!View.IsValid())
	{
		return;
	}
	bWaitingPeers = true;
	++PeerWaits;
	View->ShowWaiting(EIText::T(TEXT("Waiting for other players…")));
}

void UEIMovieSubsystem::EndPeerWait()
{
	if (!bWaitingPeers)
	{
		return;
	}
	bWaitingPeers = false;
	WaitSerial = -1;
	if (View.IsValid() && !bPlaying)
	{
		View->Hide();
	}
	if (!bPlaying && bMusicHeld)
	{
		if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(GetGameInstance() ? GetGameInstance()->GetWorld() : nullptr))
		{
			Music->MoviePause(false);
		}
		bMusicHeld = false;
	}
}

void UEIMovieSubsystem::ReleaseHold()
{
	if (!bHeld)
	{
		return;
	}
	bHeld = false;
	EndPeerWait();
	++Releases;
	Continue();
}

void UEIMovieSubsystem::PlayRemote(const FString& Name, int64 Serial)
{
	if (Serial == RemoteSerial && bPlaying)
	{
		return;
	}
	if (bWaitingPeers && Serial == WaitSerial)
	{
		return;  // a repeat of the film this guest already finished
	}
	EndPeerWait();
	if (bPlaying)
	{
		bReleasing = true;  // the previous presentation never acknowledges the next movie
		Finish(true);
		bReleasing = false;
	}
	RemoteSerial = Serial;
	Play(Name);
	if (!bPlaying && RemoteSerial == Serial)
	{
		AckRemote();  // nothing to show here (smoke, missing file)
		RemoteSerial = -1;
	}
}

void UEIMovieSubsystem::ReleaseRemote(int64 Serial)
{
	// The host's release of the film this guest finished first, or the session's end (ending, lost host: no serial).
	if (bWaitingPeers && !bPlaying && (Serial == WaitSerial || Serial < 0))
	{
		EndPeerWait();
		return;
	}
	if (Serial != RemoteSerial || !bPlaying)
	{
		return;
	}
	bReleasing = true;
	Finish(true);
	bReleasing = false;
}

void UEIMovieSubsystem::AckRemote()
{
	++RemoteAcks;
	EICoopBroadcast::MovieDone(this, RemoteSerial);
}

void UEIMovieSubsystem::PlayList(const TArray<FString>& InNames, TFunction<void()> OnDone, bool bLocal)
{
	ListDone = MoveTemp(OnDone);
	bLocalList = bLocal;
	for (const FString& N : InNames)
	{
		Play(N);  // the first plays, the others wait their turn
	}
	MaybeListDone();
}

void UEIMovieSubsystem::MaybeListDone()
{
	if (!bPlaying && !bHeld && Queue.IsEmpty() && ListDone)
	{
		TFunction<void()> Done = MoveTemp(ListDone);
		ListDone = nullptr;
		bLocalList = false;
		Done();
	}
}

bool UEIMovieSubsystem::PlayLoop(const FString& Name)
{
	const FString N = FPaths::GetBaseFilename(Name.TrimStartAndEnd()).ToLower();
	if (bPlaying || N.IsEmpty() || (!PlayLog.IsEmpty() && !bSmokeMovies))
	{
		return false;
	}
	bLoop = true;
	if (!Start(N))
	{
		bLoop = false;
		return false;
	}
	return true;
}

void UEIMovieSubsystem::StopLoop()
{
	if (bPlaying && bLoop)
	{
		Finish(false);
	}
}

void UEIMovieSubsystem::PauseWorld(bool bPause)
{
	UGameInstance* Instance = GetGameInstance();
	UWorld* World = Instance ? Instance->GetWorld() : nullptr;
	// movie_player.gd _pause (movie_audio_acquire): every peer's copy owns the music's mute, a guest's
	// included (AUD-d1de1d1; a guest returned below first and kept its soundtrack under the film).
	if (UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(World))
	{
		Music->MoviePause(bPause);
	}
	bMusicHeld = bPause;
	if (RemoteSerial >= 0 && bPause)
	{
		return;  // a guest's world follows the host's
	}
	APlayerController* PC = World ? World->GetFirstPlayerController() : nullptr;
	if (bPause)
	{
		// A world already paused (the game-over box) stays its owner's.
		// Port audit AUD-21db16f: a co-op session refuses an ordinary pause, so the film takes the session
		// hold; only a pause that took is the film's to release.
		AEIPlayGameMode* Mode = World ? World->GetAuthGameMode<AEIPlayGameMode>() : nullptr;
		if (PC && !World->IsPaused() && (Mode ? Mode->HoldPause(PC) : (PC->SetPause(true), World->IsPaused())))
		{
			PausedWorld = World;
			++WorldPauses;
		}
	}
	else if (PC && PausedWorld.Get() == World)
	{
		PC->SetPause(false);
		PausedWorld.Reset();
	}
}

void UEIMovieSubsystem::Fields(FJsonObject& J) const
{
	J.SetNumberField(TEXT("movie_requested"), Requested);
	J.SetNumberField(TEXT("movie_played"), Played);
	J.SetNumberField(TEXT("movie_finished"), Finished);
	J.SetNumberField(TEXT("movie_skipped"), Skipped);
	J.SetNumberField(TEXT("movie_skip_keys"), View.IsValid() ? View->SkipKeys : 0);
	J.SetNumberField(TEXT("movie_skip_taps"), View.IsValid() ? View->SkipTaps : 0);
	J.SetBoolField(TEXT("movie_waiting_peers"), bWaitingPeers);
	J.SetNumberField(TEXT("movie_peer_waits"), PeerWaits);
	J.SetNumberField(TEXT("movie_unplayed"), Unplayed);
	J.SetStringField(TEXT("movie_last_unplayed"), LastUnplayed);
	J.SetNumberField(TEXT("movie_queued"), Queued);
	J.SetStringField(TEXT("movie_names"), Names);
	J.SetBoolField(TEXT("movie_playing"), bPlaying);
	J.SetNumberField(TEXT("movie_level_change_stops"), LevelChangeStops);
	J.SetStringField(TEXT("movie_size"), FString::Printf(TEXT("%dx%d"), Width, Height));
	J.SetNumberField(TEXT("movie_frame_count"), FrameCount);
	J.SetNumberField(TEXT("movie_fps"), Fps);
	J.SetNumberField(TEXT("movie_frames_decoded"), FramesDecoded);
	J.SetNumberField(TEXT("movie_frames_shown"), FramesShown);
	J.SetNumberField(TEXT("movie_frames_cut"), FramesCut);
	J.SetNumberField(TEXT("movie_frames_late"), FramesLate);
	J.SetNumberField(TEXT("movie_tick_gap_max_ms"), TickGapMaxMs);
	J.SetNumberField(TEXT("movie_decode_errors"), DecodeErrors);
	J.SetStringField(TEXT("movie_last_error"), LastError);
	J.SetNumberField(TEXT("movie_decode_ms"), DecodeMs);
	J.SetNumberField(TEXT("movie_audio_decode_ms"), AudioDecodeMs);
	J.SetNumberField(TEXT("movie_audio_frames"), AudioFrames);
	J.SetNumberField(TEXT("movie_audio_start_frames"), AudioStartFrames);
	J.SetStringField(TEXT("movie_audio"), FString::Printf(TEXT("%d samples %d Hz x%d"), AudioSamples, AudioRate, AudioChannels));
	J.SetNumberField(TEXT("movie_shown_seconds"), ShownSeconds);
	J.SetNumberField(TEXT("movie_travel_held"), TravelHeld);
	J.SetNumberField(TEXT("movie_world_pauses"), WorldPauses);
	J.SetNumberField(TEXT("movie_shots"), Shots);
}

// -EIPlayMovie=<name>: the movie at 30 % of the smoke run, as the script's PlayMovie.
void AEIPlayGameMode::MovieSmoke()
{
	if (SmokeMovie.IsEmpty() || bMovieSmokeStarted || Elapsed < PlaySeconds * 0.3f)
	{
		return;
	}
	bMovieSmokeStarted = true;
	if (UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this))
	{
		Movie->Play(SmokeMovie);
	}
}

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieQueueTest, "CursedLands.Development.Movies.MissingQueue",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIMovieQueueTest::RunTest(const FString& Parameters)
{
	// Port audit AUD-aa30e46: three missing films queued behind a missing one. Each is tried once, in order, and the
	// queue ends empty; before, the failure path retried the queue's head without removing it (endless recursion).
	// A bare game instance (no world, no game data): every film fails to start.
	UEIMovieSubsystem* Movies = NewObject<UEIMovieSubsystem>(NewObject<UGameInstance>());
	Movies->Queue = {TEXT("ei_missing_a"), TEXT("ei_missing_b"), TEXT("ei_missing_c")};
	Movies->Play(TEXT("ei_missing_first"));
	TestEqual(TEXT("every film tried once"), Movies->Unplayed, 4);
	TestEqual(TEXT("the last one tried is the queue's last"), Movies->LastUnplayed, FString(TEXT("ei_missing_c")));
	TestTrue(TEXT("the queue is empty"), Movies->Queue.IsEmpty());
	TestFalse(TEXT("nothing is playing"), Movies->bPlaying);
	// The same through Continue (a film ended with missing ones queued behind it).
	Movies->Queue = {TEXT("ei_missing_d"), TEXT("ei_missing_e")};
	Movies->Continue();
	TestEqual(TEXT("both tried once more"), Movies->Unplayed, 6);
	TestTrue(TEXT("the queue is empty again"), Movies->Queue.IsEmpty());
	// AUD-d12e8ef: a request during the host's hold for its guests waits for the release.
	Movies->bHeld = true;
	const int32 Before = Movies->Unplayed;
	Movies->Play(TEXT("ei_missing_held"));
	TestEqual(TEXT("held: queued, not started"), Movies->Queue.Num(), 1);
	TestEqual(TEXT("held: nothing tried"), Movies->Unplayed, Before);
	Movies->Play(TEXT("ei_missing_held"));
	TestEqual(TEXT("held: a repeat queues as well"), Movies->Queue.Num(), 2);
	// AUD-40a5599: a quicksave during the hold waits for the release and the films behind it, once per slot.
	TArray<FString> Written;
	Movies->WriteDeferredSave = [&Written](const FString& Slot, const FString& Name) { Written.Add(Slot + TEXT("|") + Name); };
	TestTrue(TEXT("held: the quicksave is deferred"), Movies->DefersSave(TEXT("quick"), FString()));
	TestTrue(TEXT("held: a second one too"), Movies->DefersSave(TEXT("quick"), TEXT("again")));
	TestEqual(TEXT("held: nothing written"), Written.Num(), 0);
	Movies->ReleaseHold();
	TestFalse(TEXT("released"), Movies->IsHeld());
	TestEqual(TEXT("the release starts the queue"), Movies->Unplayed, Before + 2);
	TestTrue(TEXT("queue drained"), Movies->Queue.IsEmpty());
	TestEqual(TEXT("the slot is written once after the release"), Written.Num(), 1);
	TestEqual(TEXT("with the last name"), Written.Num() ? Written[0] : FString(), FString(TEXT("quick|again")));
	TestFalse(TEXT("not held: a save is not deferred"), Movies->DefersSave(TEXT("quick"), FString()));
	// A map load drops a deferred save with the films.
	Movies->bHeld = true;
	Movies->DefersSave(TEXT("quick"), FString());
	Movies->EndForLevelChange();
	Movies->Continue();
	TestEqual(TEXT("a map load drops the deferred save"), Written.Num(), 1);
	Movies->WriteDeferredSave = nullptr;
	// AUD-3e2329b: a viewer's own outro list ends with its callback and leaves no local flag for the next film.
	int32 Calls = 0;
	Movies->PlayList({TEXT("ei_missing_out")}, [&Calls] { ++Calls; }, true);
	TestEqual(TEXT("local list: done once"), Calls, 1);
	TestFalse(TEXT("local list: the flag is cleared"), Movies->bLocalList);
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieLevelChangeTest, "CursedLands.Development.Movies.LevelChange",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIMovieLevelChangeTest::RunTest(const FString& Parameters)
{
	// GitHub #199: a load while a film played left the film running in the new world, which keeps the console
	// shut, the exit cursor plain and briefings waiting.
	UEIMovieSubsystem* Movies = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
				if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
	if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
	Movies->Play(TEXT("intro"));
	const bool bReal = Movies->IsPlaying();
	AddInfo(bReal ? TEXT("playing the data's intro") : TEXT("no playable intro here: a playing state stands in"));
	if (!bReal) Movies->bPlaying = true;
	Movies->Queue = {TEXT("ei_queued_after")};
	int32 ListCalls = 0;
	Movies->ListDone = [&ListCalls] { ++ListCalls; };
	if (!TestTrue(TEXT("a film is playing"), Movies->IsPlaying())) return false;
	Movies->OnPreLoadMap(TEXT("/Game/Maps/EIProto"));
	TestFalse(TEXT("the map load ends it"), Movies->IsPlaying());
	TestTrue(TEXT("its queue goes with the old world"), Movies->Queue.IsEmpty());
	TestEqual(TEXT("the old world's list callback is not run"), ListCalls, 0);
	TestEqual(TEXT("counted"), Movies->LevelChangeStops, 1);
	Movies->OnPreLoadMap(TEXT("/Game/Maps/EIProto"));
	TestEqual(TEXT("nothing to end the second time"), Movies->LevelChangeStops, 1);

	// A closing game must also discard the remaining films and the scene-build callback.
	UEIMovieSubsystem* Exiting = NewObject<UEIMovieSubsystem>(NewObject<UGameInstance>());
	Exiting->bPlaying = true;
	Exiting->Queue = {TEXT("ei_queued_on_exit")};
	Exiting->ListDone = [&ListCalls] { ++ListCalls; };
	Exiting->Deinitialize();
	TestFalse(TEXT("shutdown ends playback"), Exiting->IsPlaying());
	TestEqual(TEXT("shutdown discards the queued film"), Exiting->Requested, 0);
	TestEqual(TEXT("shutdown cancels the list callback"), ListCalls, 0);
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMovieSkipButtonTest, "CursedLands.Development.Movies.SkipButton",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIMovieSkipButtonTest::RunTest(const FString& Parameters)
{
	// Port audit AUD-e86c87e: the overlay skipped only on Esc and Space and swallowed every press, so a touch-only
	// device could not skip a film. Godot's movie_player.gd has a Skip button inside the safe area.
	UEIMovieSubsystem* Movies = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
				if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
	if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
	Movies->Play(TEXT("intro"));
	const bool bReal = Movies->IsPlaying();
	AddInfo(bReal ? TEXT("playing the data's intro") : TEXT("no playable intro here: a playing state stands in"));
	if (!bReal) Movies->bPlaying = true;
	if (!Movies->View.IsValid())
	{
		AddInfo(TEXT("no viewport here: the overlay is made for the test"));
		Movies->View = SNew(SEIMovieView);
		Movies->View->Owner = Movies;
	}
	SEIMovieView& View = *Movies->View;
	View.SetVisibility(EVisibility::Visible);
	const int32 TapsBefore = View.SkipTaps;
	const FVector2f Size(1920.0f, 1080.0f);
	const FGeometry G = FGeometry::MakeRoot(Size, FSlateLayoutTransform());
	const FSlateRect R = View.SkipRect(Size, 1.0f);
	AddInfo(FString::Printf(TEXT("button %.0f,%.0f - %.0f,%.0f"), R.Left, R.Top, R.Right, R.Bottom));
	TestTrue(TEXT("bottom right, inside the window"), R.Left > Size.X * 0.5f && R.Top > Size.Y * 0.5f && R.Right < Size.X && R.Bottom < Size.Y);
	TestTrue(TEXT("a touch target"), R.GetSize2f().Y >= 48.0f && R.GetSize2f().X >= 96.0f);
	const FSlateRect R4 = View.SkipRect(FVector2f(3840.0f, 2160.0f), 1.0f);
	TestTrue(TEXT("scaled with a 2160-line window"), FMath::IsNearlyEqual(R4.GetSize2f().Y, 96.0f, 0.5f));
	// Each language's label fits its button.
	if (FSlateApplication::IsInitialized() && FSlateApplication::Get().GetRenderer())
	{
		const FString Was = EIText::Language();
		for (const TCHAR* Lang : {TEXT("en"), TEXT("ru"), TEXT("de")})
		{
			EIText::SetLanguage(Lang);
			const FString Word = EIText::T(TEXT("Skip"));
			const float TextW = float(FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Word, SEIMovieView::SkipFont(Size), 1.0f).X);
			const FSlateRect L = View.SkipRect(Size, 1.0f);
			AddInfo(FString::Printf(TEXT("%s: \"%s\" %.0f wide in %.0f"), Lang, *Word, TextW, L.GetSize2f().X));
			TestTrue(FString::Printf(TEXT("%s label fits"), Lang), TextW > 0.0f && TextW < L.GetSize2f().X);
			TestTrue(FString::Printf(TEXT("%s label translated"), Lang), FCString::Strcmp(Lang, TEXT("en")) == 0 || Word != TEXT("Skip"));
		}
		EIText::SetLanguage(Was);
	}
	// A tap away from the button does nothing, as before.
	const FVector2f AwayAt(200.0f, 200.0f);
	const FPointerEvent Away(0, 1, AwayAt, AwayAt, 1.0f, true, false, false, FModifierKeysState(), 0);
	View.OnTouchStarted(G, Away);
	TestTrue(TEXT("a tap elsewhere keeps the film"), Movies->IsPlaying());
	// A looping background (credits) is hit-test invisible: no button.
	const FVector2f On = R.GetCenter();
	const FPointerEvent Tap(0, 1, On, On, 1.0f, true, false, false, FModifierKeysState(), 0);
	View.SetVisibility(EVisibility::HitTestInvisible);
	View.OnTouchStarted(G, Tap);
	TestTrue(TEXT("no button under a looping background"), Movies->IsPlaying());
	View.SetVisibility(EVisibility::Visible);
	View.OnTouchStarted(G, Tap);
	TestFalse(TEXT("a tap on Skip ends the film"), Movies->IsPlaying());
	TestEqual(TEXT("one tap counted"), View.SkipTaps - TapsBefore, 1);
	// The mouse uses the same button.
	Movies->bPlaying = true;
	View.SetVisibility(EVisibility::Visible);
	const FPointerEvent Click(0, On, On, TSet<FKey>({EKeys::LeftMouseButton}), EKeys::LeftMouseButton, 0.0f, FModifierKeysState());
	View.OnMouseButtonDown(G, Click);
	TestFalse(TEXT("a click on Skip ends it too"), Movies->bPlaying);
	Movies->bPlaying = false;
	View.Hide();
	return true;
}
#endif

#if WITH_DEV_AUTOMATION_TESTS
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEIMoviePeerWaitTest, "CursedLands.Development.Movies.PeerWait",
	(EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext | EAutomationTestFlags::CommandletContext) | EAutomationTestFlags::EngineFilter)
bool FEIMoviePeerWaitTest::RunTest(const FString& Parameters)
{
	// Port audit AUD-a78d7cb: a co-op film that ended here hid the overlay and gave the game back before the others
	// finished, and a guest dropped its serial, so the host's release had nothing to close. Godot shows "Waiting for
	// other players..." until the matching release (movie_player.gd wait_for_peers, game_hud.gd movie_release).
	UEIMovieSubsystem* Movies = nullptr;
	if (GEngine)
		for (const FWorldContext& Context : GEngine->GetWorldContexts())
			if (UGameInstance* Game = Context.World() ? Context.World()->GetGameInstance() : nullptr)
				if ((Movies = Game->GetSubsystem<UEIMovieSubsystem>()) != nullptr) break;
	if (!TestNotNull(TEXT("the game's movie subsystem"), Movies)) return false;
	// A guest's copy of the host's film (serial 7), skipped here first.
	Movies->PlayRemote(TEXT("intro"), 7);
	if (!Movies->IsPlaying())
	{
		AddWarning(TEXT("no playable intro here: the guest path needs the data's film"));
		return true;
	}
	if (!TestTrue(TEXT("the overlay exists"), Movies->View.IsValid())) return false;
	SEIMovieView& View = *Movies->View;
	// AUD-d1de1d1: a guest's film mutes its soundtrack as the host's does.
	TestTrue(TEXT("a guest's film mutes the music"), Movies->bMusicHeld);
	Movies->Skip();
	TestTrue(TEXT("still muted under the waiting overlay"), Movies->bMusicHeld);
	TestFalse(TEXT("the film itself ended here"), Movies->IsPlaying());
	TestTrue(TEXT("waiting for the others"), Movies->IsWaitingForPeers());
	TestEqual(TEXT("the serial it waits on"), Movies->WaitSerial, int64(7));
	TestTrue(TEXT("the waiting overlay is up"), View.IsWaiting() && View.GetVisibility() == EVisibility::Visible);
	// Esc on the waiting overlay skips nothing more.
	const int32 Keys = View.SkipKeys;
	View.OnKeyDown(FGeometry(), FKeyEvent(EKeys::Escape, FModifierKeysState(), 0, false, 0, 0));
	TestEqual(TEXT("Esc does not skip the wait"), View.SkipKeys, Keys);
	TestTrue(TEXT("still waiting after Esc"), Movies->IsWaitingForPeers());
	// Another film's release and a repeat of this one change nothing.
	Movies->ReleaseRemote(6);
	TestTrue(TEXT("another serial's release keeps the wait"), Movies->IsWaitingForPeers());
	Movies->PlayRemote(TEXT("intro"), 7);
	TestFalse(TEXT("a repeat of the finished film does not restart it"), Movies->IsPlaying());
	// The host's release of this film closes it.
	Movies->ReleaseRemote(7);
	TestFalse(TEXT("the release ends the wait"), Movies->IsWaitingForPeers());
	TestFalse(TEXT("the release restores the music"), Movies->bMusicHeld);
	TestTrue(TEXT("the overlay is gone"), View.GetVisibility() == EVisibility::Collapsed && !View.IsWaiting());
	// A lost host (no serial) and a map load end a wait as well.
	Movies->PlayRemote(TEXT("intro"), 8);
	Movies->Skip();
	TestTrue(TEXT("waiting on the next film"), Movies->IsWaitingForPeers());
	Movies->ReleaseRemote(Movies->RemoteSerial);
	TestFalse(TEXT("the session's end closes the wait"), Movies->IsWaitingForPeers());
	Movies->PlayRemote(TEXT("intro"), 9);
	Movies->Skip();
	Movies->OnPreLoadMap(TEXT("/Game/Maps/EIProto"));
	TestFalse(TEXT("a map load closes the wait"), Movies->IsWaitingForPeers());
	// The host's hold: the same overlay until the release.
	Movies->bHeld = true;
	Movies->WaitForPeers();
	TestTrue(TEXT("the host waits under the overlay"), View.IsWaiting());
	Movies->ReleaseHold();
	TestFalse(TEXT("the release lifts the host's wait"), Movies->IsWaitingForPeers() || View.IsWaiting());
	return !HasAnyErrors();
}
#endif
