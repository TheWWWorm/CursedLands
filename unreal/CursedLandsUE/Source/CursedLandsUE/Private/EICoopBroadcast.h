#pragma once
// Session.broadcast's presentation events for co-op guests (game/session.gd,
// ui/game_hud.gd on_event): a movie each player watches with the host's world
// held until every guest acknowledged it ("movie" with its serial, "movie_done",
// "movie_release", the 600 s watchdog), the script's music, tutorial cards and
// end-of-game box, the ending's credits, and the joiner's loading picture
// (LoadingScreen CLIENT) with its "string notify_loading" line.
#include "CoreMinimal.h"

class AEICoopSessionPlayerController;
class AEIUnit;
struct FEICoopGuestEvent;
struct FEISavedSpell;
namespace ei::weather { struct Strike; }
namespace ei::progression { struct VisionParams; }

namespace EICoopBroadcast
{
// Session.MOVIE_TIMEOUT_MS.
constexpr double MovieTimeout = 600.0;
// The host's movie began: a serial, the guests to wait for, the event.
void HostMovie(const UObject* Context, const FString& Name);
// The host's own movie ended: true while guests still watch (the world stays held).
bool HoldMovie(const UObject* Context);
// A guest's movie ended ("movie_done").
void MovieDone(const UObject* Context, int64 Serial);
// Script PlayMusic: every guest plays the track (at `At` samples: a late joiner resumes the host's position).
void Music(const UObject* Context, const FString& Track);
FEICoopGuestEvent MusicEvent(const FString& Track, int64 At);
void Tutorial(const UObject* Context, const FString& Id);
void EndOfGame(const UObject* Context);
void Ending(const UObject* Context);
// Session.stop_mod_script's broadcast.
void FormulaStop(const UObject* Context);
// Weather.strike: the host's lightning, shown by every guest.
void WeatherStrike(const UObject* Context, const ei::weather::Strike& S);
// The script's CreateFX one-shot, heard by every guest.
void ScriptSound(const UObject* Context, const FString& Path, const FVector& At, float MinM, float MaxM);
// session.gd's tracked "spellfx" with left/age for a late joiner: the host's running spells (SaveRunning's walls,
// areas, missiles and timed spells, not its pending casts or dangers) as one event, and its reading on a guest. The
// replay itself is UEISpellSubsystem::ReplayRunningFx on every seat (ONE-lasting-replay).
FEICoopGuestEvent RunningSpells(const TArray<FEISavedSpell>& Rows, int64 Epoch, TFunctionRef<int64(int32)> EntityOfRef);
bool ReadRunningSpells(const FEICoopGuestEvent& Event, TArray<FEISavedSpell>& Out);
// A cast impact (1), sound (2), or cast start (4) with its duration in logic ticks.
bool SpellCue(const UObject* Context, const FString& Spell, int32 Part, const FVector& Origin, const FVector& CastPoint, const FVector& At,
	const TArray<class AEIUnit*>& Affected = TArray<class AEIUnit*>(), const class AEIUnit* Caster = nullptr, const class AEIUnit* Target = nullptr, int32 CastTicks = 0);
// A guest's Field of Vision: the parameters to draw (bOn), or its end, to that guest only.
bool VisionFog(const UObject* Context, int64 Owner, bool bOn, const ei::progression::VisionParams* V, const FVector& Eye,
	bool bFirst = false, const FVector& Feet = FVector::ZeroVector);
// The guest's side.
void ReadEvent(AEICoopSessionPlayerController& PC, const FEICoopGuestEvent& Event);
void GuestLoadBegin(AEICoopSessionPlayerController& PC, const FString& Zone);
// The guest's loading picture over a zone (GuestLoadBegin and the zone-ahead build, CL-141); false without a cover.
bool ClientLoadCover(const UObject& Context, const FString& Zone);
void GuestLoadEnd(AEICoopSessionPlayerController& PC);
void GuestLost(AEICoopSessionPlayerController& PC);
// Smoke counters (this process).
struct FCounts
{
	int32 Movies = 0, Releases = 0, Acks = 0, Music = 0, Tutorials = 0, Endings = 0, EndOfGames = 0, LoadBegins = 0, LoadEnds = 0;
};
FCounts& Counts();
}
