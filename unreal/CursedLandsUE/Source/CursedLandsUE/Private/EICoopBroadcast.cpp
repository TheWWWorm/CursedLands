#include "EICoopBroadcast.h"
#include "EIText.h"
#include "EIMods.h"

#include "EICoopFrontend.h"
#include "EICoopGuest.h"
#include "EICoopGuestTypes.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionState.h"
#include "EICoopSessionSubsystem.h"
#include "EICredits.h"
#include "EIDeathNotice.h"
#include "EIFormats.h"
#include "EIFormats_progression.h"
#include "EIFormats_coopguest.h"
#include "EIBriefings.h"
#include "EISaveGame.h"
#include "EISpells.h"
#include "EIGameData.h"
#include "EIHUD.h"
#include "EILoadingScreen.h"
#include "EIMessageBox.h"
#include "EIMovieSubsystem.h"
#include "EIMusicSubsystem.h"
#include "Components/AudioComponent.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"

namespace
{
UEICoopSessionSubsystem* BroadcastHostSession(const UObject* Context)
{
	if (!Context || EICoopGuest::IsGuest(Context) || !EICoopSessionIdentity::MenuSession()) return nullptr;
	const auto* Fe = UEICoopFrontend::Get(Context);
	if (!Fe || !Fe->IsHosting()) return nullptr;
	auto* S = UEICoopSessionSubsystem::Get(Context);
	return S && S->GameplayReady() ? S : nullptr;
}
FEICoopGuestEvent Event(EEICoopGuestEvent Kind)
{
	FEICoopGuestEvent E;
	E.Kind = Kind;
	return E;
}
TSharedPtr<SEICredits> GuestCredits;
TSharedPtr<SEIMessageBox> GuestEndBox;

void StopGuestCreditsMusic(AEICoopSessionPlayerController& PC)
{
	if (!PC.GuestCreditsMusic) return;
	PC.GuestCreditsMusic->Stop();
	PC.GuestCreditsMusic->DestroyComponent();
	PC.GuestCreditsMusic = nullptr;
}
}

namespace EICoopBroadcast
{
FCounts& Counts()
{
	static FCounts C;
	return C;
}

void HostMovie(const UObject* Context, const FString& Name)
{
	auto* S = BroadcastHostSession(Context);
	if (!S || Name.IsEmpty()) return;
	// A serial still open is released first: its guests close it, and its late acknowledgements stop counting.
	if (S->MovieActive >= 0) S->ReleaseMovie(false);
	// Session.broadcast "movie": a serial, the host and every live guest to wait for.
	S->MovieActive = ++S->MovieSerial;
	S->MovieWait = S->LiveGuests();
	S->MovieWait.Add(0);
	S->MarkMovieAudience();
	S->MovieDeadline = FPlatformTime::Seconds() + MovieTimeout;
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::Movie);
	E.A = Name;
	E.Entity = S->MovieActive;
	S->BroadcastGuests(E);
	S->StartMovieWatch();
	++Counts().Movies;
}

bool HoldMovie(const UObject* Context)
{
	auto* S = BroadcastHostSession(Context);
	if (!S || S->MovieActive < 0) return false;
	S->MovieWait.Remove(0);
	if (S->MovieWait.IsEmpty())
	{
		S->ReleaseMovie(false);
		return false;
	}
	return true;
}

void MovieDone(const UObject* Context, int64 Serial)
{
	if (auto* PC = EICoopGuest::Guest(Context))
	{
		FEICoopGuestOrder O;
		O.Kind = uint8(ei::coopguest::Order::MovieDone);
		O.Entity = Serial;
		PC->SendGuestOrder(O);
		++Counts().Acks;
	}
}

FEICoopGuestEvent MusicEvent(const FString& Track, int64 At)
{
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::Music);
	E.A = Track;
	E.Number = int32(FMath::Clamp<int64>(At, 0, MAX_int32));
	return E;
}

void Music(const UObject* Context, const FString& Track)
{
	if (auto* S = BroadcastHostSession(Context))
	{
		S->BroadcastGuests(MusicEvent(Track, 0));
		++Counts().Music;
	}
}

void Tutorial(const UObject* Context, const FString& Id)
{
	if (auto* S = BroadcastHostSession(Context))
	{
		FEICoopGuestEvent E = Event(EEICoopGuestEvent::Tutorial);
		E.A = Id;
		E.Entity = S->WorldEpoch();
		S->BroadcastGuests(E);
		++Counts().Tutorials;
	}
}

void EndOfGame(const UObject* Context)
{
	if (auto* S = BroadcastHostSession(Context))
	{
		S->BroadcastGuests(Event(EEICoopGuestEvent::EndOfGame));
		++Counts().EndOfGames;
	}
}

void Ending(const UObject* Context)
{
	if (auto* S = BroadcastHostSession(Context))
	{
		S->BroadcastGuests(Event(EEICoopGuestEvent::Ending));
		++Counts().Endings;
	}
}

void FormulaStop(const UObject* Context)
{
	if (auto* S = BroadcastHostSession(Context)) S->BroadcastGuests(Event(EEICoopGuestEvent::FormulaStop));
}

void WeatherStrike(const UObject* Context, const ei::weather::Strike& S)
{
	auto* Session = BroadcastHostSession(Context);
	if (!Session) return;
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::WeatherStrike);
	E.Entity = Session->WorldEpoch();
	E.Number = S.sound;
	E.bFlag = S.thunderOnly;
	E.Hours = {S.x, S.y, S.z, S.tx, S.ty, S.tz};
	Session->BroadcastGuests(E);
}

void ScriptSound(const UObject* Context, const FString& Path, const FVector& At, float MinM, float MaxM)
{
	auto* Session = BroadcastHostSession(Context);
	if (!Session || Path.IsEmpty() || Path.Len() > 256) return;
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::ScriptSound);
	E.Entity = Session->WorldEpoch();
	E.A = Path;
	E.Hours = {float(At.X), float(At.Y), float(At.Z), MinM, MaxM};
	Session->BroadcastGuests(E);
}

FEICoopGuestEvent RunningSpells(const TArray<FEISavedSpell>& Rows, int64 Epoch, TFunctionRef<int64(int32)> EntityOfRef)
{
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::RunningSpells);
	E.Entity = Epoch;
	TMap<int32, int32> Index;  // the save's unit reference -> its place in Entities
	const auto Ref = [&](int32 R) -> int32
	{
		if (R < 0) return -1;
		if (const int32* Known = Index.Find(R)) return *Known;
		const int64 Id = EntityOfRef(R);
		if (!Id) return -1;
		return Index.Add(R, E.Entities.Add(Id));
	};
	for (const FEISavedSpell& S : Rows)
	{
		if ((S.Kind != 0 && S.Kind != 1 && S.Kind != 2 && S.Kind != 5) || S.Spell.IsEmpty() || S.Spell.Len() > 128 || E.Names.Num() >= 128) continue;
		E.Names.Add(S.Spell);
		E.Numbers.Append({S.Kind, Ref(S.Caster), Ref(S.Target), S.Counter, S.Left, S.Ticks, S.bHit ? 1 : 0});
		E.Hours.Append({float(S.Point.X), float(S.Point.Y), float(S.Point.Z), float(S.Pos.X), float(S.Pos.Y), float(S.Pos.Z),
			float(S.Dir.X), float(S.Dir.Y), S.Radius});
	}
	return E;
}

bool ReadRunningSpells(const FEICoopGuestEvent& E, TArray<FEISavedSpell>& Out)
{
	const int32 N = E.Names.Num();
	if (N > 128 || E.Numbers.Num() != 7 * N || E.Hours.Num() != 9 * N || E.Entities.Num() > 256) return false;
	for (const float V : E.Hours) if (!FMath::IsFinite(V) || FMath::Abs(V) > 1.0e8f) return false;
	for (int32 I = 0; I < N; ++I)
	{
		const int32* Num = &E.Numbers[7 * I];
		const float* H = &E.Hours[9 * I];
		if ((Num[0] != 0 && Num[0] != 1 && Num[0] != 2 && Num[0] != 5) || E.Names[I].IsEmpty() || E.Names[I].Len() > 128
			|| Num[1] >= E.Entities.Num() || Num[2] >= E.Entities.Num()) return false;
		FEISavedSpell& S = Out.AddDefaulted_GetRef();
		S.Kind = Num[0];S.Spell = E.Names[I];S.Caster = Num[1];S.Target = Num[2];
		S.Counter = Num[3];S.Left = Num[4];S.Ticks = Num[5];S.bHit = Num[6] != 0;
		S.Point = FVector(H[0], H[1], H[2]);S.Pos = FVector(H[3], H[4], H[5]);S.Dir = FVector2D(H[6], H[7]);S.Radius = H[8];
	}
	return true;
}

bool SpellCue(const UObject* Context, const FString& Spell, int32 Part, const FVector& Origin, const FVector& CastPoint, const FVector& At,
	const TArray<AEIUnit*>& Affected, const AEIUnit* Caster, const AEIUnit* Target, int32 CastTicks)
{
	auto* Session = BroadcastHostSession(Context);
	if (!Session || Spell.IsEmpty() || Spell.Len() > 128) return false;
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::SpellCue);
	E.Entity = Session->WorldEpoch();
	E.A = Spell;
	E.Number = Part;
	if (CastTicks > 0) E.Numbers.Add(CastTicks);
	// spells.gd "spellfx" a / tu: the caster's and target's ids first (0 for none), then the units the cast affected
	// ("sound_units"); each guest draws on its own copies (ONE-cue-ids).
	E.Entities = {Caster ? Session->EntityOf(Caster) : 0, Target ? Session->EntityOf(Target) : 0};
	for (const AEIUnit* U : Affected)
		if (const int64 Id = Session->EntityOf(U); Id != 0 && E.Entities.Num() < 66) E.Entities.Add(Id);
	E.Hours = {float(Origin.X), float(Origin.Y), float(Origin.Z), float(CastPoint.X), float(CastPoint.Y), float(CastPoint.Z),
		float(At.X), float(At.Y), float(At.Z)};
	Session->BroadcastGuests(E);
	return true;
}

bool VisionFog(const UObject* Context, int64 Owner, bool bOn, const ei::progression::VisionParams* V, const FVector& Eye, bool bFirst, const FVector& Feet)
{
	auto* Session = BroadcastHostSession(Context);
	if (!Session || Owner <= 0) return false;
	FEICoopGuestEvent E = Event(EEICoopGuestEvent::VisionFog);
	E.Entity = Session->WorldEpoch();
	E.Number = bOn && V ? 1 : 0;
	E.bFlag = bFirst;
	if (bOn && V)
	{
		E.Hours = {V->x, V->y, V->forwardX, V->forwardY, V->sight, V->visionArcDegrees, V->lifeSense, V->peripheral, V->height,
			float(V->gridX), float(V->gridY), float(Eye.X), float(Eye.Y), float(Eye.Z), float(Feet.X), float(Feet.Y), float(Feet.Z)};
	}
	Session->BroadcastGuests(E, Owner);
	return true;
}

void ReadEvent(AEICoopSessionPlayerController& PC, const FEICoopGuestEvent& E)
{
	switch (E.Kind)
	{
	case EEICoopGuestEvent::Movie:
		if (auto* Movie = UEIMovieSubsystem::Get(&PC)) Movie->PlayRemote(E.A, E.Entity);
		++Counts().Movies;
		break;
	case EEICoopGuestEvent::MovieRelease:
		if (auto* Movie = UEIMovieSubsystem::Get(&PC)) Movie->ReleaseRemote(E.Entity);
		++Counts().Releases;
		break;
	case EEICoopGuestEvent::Music:
		if (auto* Music = UEIMusicSubsystem::Get(&PC)) Music->PlayForced(E.A, E.Number);
		++Counts().Music;
		break;
	case EEICoopGuestEvent::Tutorial:
		PC.ReceiveGuestTutorial(E.A, E.Entity);
		++Counts().Tutorials;
		break;
	case EEICoopGuestEvent::EndOfGame:
	{
		// _show_end_of_game: the seats' one presenter (CL-372) with this guest's own menu and game-over notice; the
		// world under it is the host's, so the guest freezes nothing.
		++Counts().EndOfGames;
		const TSharedPtr<SEIDeathNotice> Notice = PC.GuestDeathNotice();
		TWeakObjectPtr<AEICoopSessionPlayerController> WeakPC(&PC);
		EIDeathNotices::ShowEndOfGame(PC, GuestEndBox, PC.GuestMenuUp(), Notice.IsValid() && Notice->IsUp(), nullptr, [WeakPC]
		{
			// The guest's box slot outlives its world (the host's dies with its game mode): it goes with its answer.
			UGameViewportClient* V = WeakPC.IsValid() && WeakPC->GetWorld() ? WeakPC->GetWorld()->GetGameViewport() : nullptr;
			if (GuestEndBox.IsValid() && V) V->RemoveViewportWidgetContent(GuestEndBox.ToSharedRef());
			GuestEndBox.Reset();
		});
		break;
	}
	case EEICoopGuestEvent::Ending:
	{
		// _show_ending / CreditsPanel through the seats' one sequence (CL-371): Crdt loops silent behind the scroll
		// with the Credits track; closing them plays [Crdtfout] here, then leaves for the menu (AUD-3e2329b).
		++Counts().Endings;
		// Transport: the host's held film is a remote serial on a guest (the host's own [Crdtfin] list ended before
		// its StartCredits), so only a guest releases one here (_show_ending's _movie.stop()).
		if (auto* Movie = UEIMovieSubsystem::Get(&PC)) Movie->ReleaseRemote(Movie->RemoteSerial);
		TWeakObjectPtr<AEICoopSessionPlayerController> WeakPC(&PC);
		EIStartCredits(PC, GuestCredits, PC.GuestCreditsMusic, [WeakPC](bool)
		{
			AEICoopSessionPlayerController* P = WeakPC.Get();
			// The guest's panel slot outlives its world (the host's dies with its game mode): it goes with its close.
			UGameViewportClient* V = P && P->GetWorld() ? P->GetWorld()->GetGameViewport() : nullptr;
			if (GuestCredits.IsValid() && V) V->RemoveViewportWidgetContent(GuestCredits.ToSharedRef());
			GuestCredits.Reset();
			if (!P) return;
			EICloseCredits(*P, P->GuestCreditsMusic, [WeakPC] { if (auto* Fe = WeakPC.IsValid() ? UEICoopFrontend::Get(WeakPC.Get()) : nullptr) Fe->LeaveToMenu(); });
		});
		break;
	}
	case EEICoopGuestEvent::FormulaStop:
		// Session._on_event "mod_script_failed" (CL-376): the host's own StopFormulas, once; it stops this seat's saves
		// and shows the line on this seat (FieldSeatMessage), so no second line here.
		EIMods::StopFormulas(&PC, TEXT("the host's formula run stopped"));
		break;
	default:
		break;
	}
}

bool ClientLoadCover(const UObject& Context, const FString& Zone)
{
	// LoadingScreen.prepare(..., CLIENT) over the host's zone: the guest's picture for this load, up before the guest
	// builds anything of it, as the host's StartPlay raises its own before its zone is built.
	auto* Loading = UEILoadingScreen::Get(&Context);
	if (!Loading) return false;
	FString Allod;
	if (auto* Data = UEIGameDataSubsystem::Get(&Context); Data && Data->IsOpen() && Data->Game().texts)
	{
		const ei::GameData& Game = Data->Game();
		const ei::daylight::Zone Z = ei::daylight::zoneById(ei::text::toUtf8(Game.texts->read("map.txt"), Game.codePage), TCHAR_TO_UTF8(*Zone));
		if (Z.found) Allod = UTF8_TO_TCHAR(Z.allod.c_str());
	}
	Loading->Begin(Zone, Allod, ei::loading::Kind::Client);  // kept when the same picture is already up for this load
	return true;
}

void GuestLoadBegin(AEICoopSessionPlayerController& PC, const FString& Zone)
{
	// While the host's baseline arrives.
	if (ClientLoadCover(PC, Zone)) ++Counts().LoadBegins;
}

void GuestLost(AEICoopSessionPlayerController& PC)
{
	// server_disconnected: _cancel_movie, _cancel_remote_load.
	if (auto* Loading = UEILoadingScreen::Get(&PC); Loading && Loading->IsUp()) Loading->End();
	if (auto* Movie = UEIMovieSubsystem::Get(&PC))
	{
		Movie->ReleaseRemote(Movie->RemoteSerial);
		Movie->StopLoop();
	}
	// A lost session's credits and end box go with it; the next session's Ending shows them again.
	if (auto* V = PC.GetWorld() ? PC.GetWorld()->GetGameViewport() : nullptr)
	{
		if (GuestCredits.IsValid()) V->RemoveViewportWidgetContent(GuestCredits.ToSharedRef());
		if (GuestEndBox.IsValid()) V->RemoveViewportWidgetContent(GuestEndBox.ToSharedRef());
	}
	GuestCredits.Reset();
	GuestEndBox.Reset();
	StopGuestCreditsMusic(PC);
}

void GuestLoadEnd(AEICoopSessionPlayerController& PC)
{
	auto* Loading = UEILoadingScreen::Get(&PC);
	const bool bHadCover = Loading && Loading->IsUp();
	if (bHadCover) Loading->End();
	// A same-world baseline can refresh the roster without loading the map.
	if (!PC.HasAuthority() && !bHadCover) return;
	++Counts().LoadEnds;
	// GameHUD load_end: an online guest's notify line, on its HUD as the host's save line (ONE-notify).
	AEIHUD::NotifyLine(&PC, TEXT("string notify_loading"));
}
}

// ------------------------------------------------------------ the host's side

void UEICoopSessionSubsystem::MarkMovieAudience()
{
	if (!Authority) return;
	for (const auto& Peer : Authority->Peers)
		if (Peer->Admitted && !Peer->Closing && Peer->Controller.IsValid()) Peer->MovieSeen = MovieActive;
}

void UEICoopSessionSubsystem::ReplayStoryEvents(FEICoopSessionPeerRef& Peer)
{
	// Session._send_world_state(pid) at this peer's first activation in this world (join, reconnect, zone load):
	// the running movie, with the joiner added to its wait, and the conversation still on. A later same-world
	// rebaseline sends nothing again.
	if (!Authority || Peer.StoryEpoch == Authority->Epoch) return;
	Peer.StoryEpoch = Authority->Epoch;
	auto* PC = Peer.Controller.Get();
	if (!PC || !Peer.Admitted || Peer.Closing) return;
	if (MovieActive >= 0 && Authority->bTrackedMovie && Authority->TrackedMovie.Entity == MovieActive)
	{
		if (Peer.MovieSeen != MovieActive)
		{
			Peer.MovieSeen = MovieActive;
			MovieWait.Add(Peer.Owner.value);  // _movie_wait[pid] = true
		}
		PC->ClientGuestEvent(Authority->TrackedMovie);  // a guest already on it ignores the repeat (PlayRemote)
		++Authority->StoryReplays;
	}
	const auto* Talk = UEIBriefingSubsystem::Get(Authority->World.Get());
	if (Authority->bTrackedDialog && Talk && !Talk->ActiveVar().IsEmpty() && Talk->ActiveVar() == Authority->TrackedDialog.A)
	{
		PC->ClientGuestEvent(Authority->TrackedDialog);  // briefings.active == _dialog_ev.id
		++Authority->StoryReplays;
	}
	// session.gd _replay_events: the script's forced track while it still plays, at the host's position
	// (AUD-5c5594f: a late joiner heard only its own zone rules). Ended: the joiner's zone rules are right.
	if (const UEIMusicSubsystem* Music = UEIMusicSubsystem::Get(Authority->World.Get()))
	{
		const FString Forced = Music->ForcedPlaying();
		if (!Forced.IsEmpty())
		{
			PC->ClientGuestEvent(EICoopBroadcast::MusicEvent(Forced, Music->DeckPosition()));
			++Authority->StoryReplays;
		}
	}
	// The spells still running, with their age, as a loaded save replays them (ONE-lasting-replay).
	if (UWorld* World = Authority->World.Get())
		if (const UEISpellSubsystem* Spells = UEISpellSubsystem::Get(World))
		{
			TArray<const AEIUnit*> Units;
			TArray<FEISavedSpell> Rows;
			Spells->SaveRunning(Rows, [&Units](const AEIUnit* U) { return U ? Units.AddUnique(U) : INDEX_NONE; });
			const FEICoopGuestEvent Running = EICoopBroadcast::RunningSpells(Rows, Authority->Epoch,
				[this, &Units](int32 R) { return Units.IsValidIndex(R) ? EntityOf(Units[R]) : int64(0); });
			if (!Running.Names.IsEmpty()) {PC->ClientGuestEvent(Running);++Authority->StoryReplays;}
		}
}

TSet<int64> UEICoopSessionSubsystem::LiveGuests() const
{
	TSet<int64> Out;
	if (!Authority) return Out;
	for (const auto& Peer : Authority->Peers)
	{
		if (Peer->Admitted && !Peer->Closing && Peer->Controller.IsValid()) Out.Add(Peer->Owner.value);
	}
	return Out;
}

void UEICoopSessionSubsystem::MovieAck(int64 Owner, int64 Serial)
{
	if (Serial != MovieActive) return;
	MovieWait.Remove(Owner);
	++EICoopBroadcast::Counts().Acks;
	if (MovieWait.IsEmpty()) ReleaseMovie(true);
}

void UEICoopSessionSubsystem::ReleaseMovie(bool bHeldHere)
{
	if (MovieActive < 0) return;
	// Session._release_movie: every player's copy ends; the host's world goes on.
	FEICoopGuestEvent E;
	E.Kind = EEICoopGuestEvent::MovieRelease;
	E.Entity = MovieActive;
	MovieActive = -1;
	MovieWait.Reset();
	BroadcastGuests(E);
	++EICoopBroadcast::Counts().Releases;
	if (MovieTicker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(MovieTicker);
		MovieTicker.Reset();
	}
	if (bHeldHere)
	{
		if (auto* Movie = UEIMovieSubsystem::Get(this)) Movie->ReleaseHold();
	}
}

void UEICoopSessionSubsystem::StartMovieWatch()
{
	if (MovieTicker.IsValid()) return;
	// Session._process: on wall time, through the pause; guests who left stop counting.
	MovieTicker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this](float)
	{
		if (MovieActive < 0) {MovieTicker.Reset();return false;}
		const TSet<int64> Live = LiveGuests();
		for (auto It = MovieWait.CreateIterator(); It; ++It)
		{
			if (*It != 0 && !Live.Contains(*It)) It.RemoveCurrent();
		}
		auto* Movie = UEIMovieSubsystem::Get(this);
		const bool bHostDone = !MovieWait.Contains(0);
		if ((MovieWait.IsEmpty() && bHostDone) || FPlatformTime::Seconds() >= MovieDeadline)
		{
			const bool bHeld = Movie && Movie->IsHeld();
			MovieTicker.Reset();
			ReleaseMovie(bHeld);
			return false;
		}
		return true;
	}), 0.25f);
}
