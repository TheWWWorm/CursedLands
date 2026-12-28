#pragma once

#include "CoreMinimal.h"
#include <atomic>
#include "Subsystems/WorldSubsystem.h"
#include "EIFormats_talk.h"
#include "EIBriefings.generated.h"

class ACameraActor;
class AEIUnit;
class SEIDialogBox;
class UTexture2D;
struct FEICoopGuestEvent;

// Conversations (game/script/briefings.gd Briefings): every half second of
// game time without one running, the zone's first b.<zone>.<id> == 1 plays at
// once; a clicked unit with pending topics (b.<its name>.<id> == 1 with a
// texts.res "briefing <id>") shows them in the dialog box's topic list. The
// box (SEIDialogBox) plays the texts.res "briefing <id>" phrases with a
// camera shot each (DialogCamera, a cut to a camera actor; the HIDE actors
// hidden for the phrase), the rest of the HUD hidden. Closing the last phrase
// completes the conversation: its variable to 2, the briefings.db rewards
// and the level script's #OnBriefingComplete(0, var).
// Before a clicked conversation the protagonist walks to its mark in front of
// the partner (the partner in front of the hero in #cage zones; a third actor
// to the triangle's corner) while the box waits; Space places them at once. A
// zone briefing places them at once. The third actor (and a #cage partner)
// walks back afterwards.
// In a village a click on a unit with topics opens them (AEIPlayerController);
// the cast's own AI waits while the conversation runs.
// Phrases play their speech.res lines; quest items a phrase shows appear in
// framed slots. Not ported: the trader's ("constr") camp screen modes.
UCLASS()
class CURSEDLANDSUE_API UEIBriefingSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	static UEIBriefingSubsystem* Get(const UObject* WorldContext);
	// PAR-dffd762: the party joined the zone (arrival, a load, a trader's camp closing). game.exe 602c90 (ei-rebuild
	// BriefingScreen::UnitJoined) checks the zone's b.<zone>.<id> briefings only then, so one raised later in the
	// visit waits for the next join.
	void PartyJoined() { bJoinPending = true; }

	// Briefings.play_named: the conversation `Id` completing `VarName` (empty:
	// the b.*.<id> variable that exists, else b.<zone>.<id>). A missing text
	// completes at once.
	void Play(const FString& Id, const FString& VarName = FString(), AEIUnit* Partner = nullptr, bool bInstant = false);
	// vm.gd _string_event "briefing <id>" (Briefings.play_named): at once, on
	// the village slot, or after the movie playing; its completion takes the
	// variable that exists by then and creates none.
	void PlayNamed(const FString& Id);
	int32 NamedRequests = 0, NamedQueued = 0;
	// Briefings.skip_staging: everyone at their marks, the phrases at once.
	void SkipStaging();
	bool IsStaging() const { return bStaging; }
	// Briefings.interact: the unit's topic list; false when it has none.
	bool Interact(AEIUnit* Unit);
	// The unit's pending conversations that have a text: (variable, row title).
	// Briefings.pending_for(player): Owner 0 is the host; a recruited companion talks to its hirer only.
	// GitHub #314 stage 2: in a base whose story is frozen (a guest there alone) only the trader's rows; bStoryWithheld
	// tells whether the unit had others (a story row, a hire, a paid offer) that wait for the whole party.
	TArray<TPair<FString, FString>> Topics(const AEIUnit* Unit, int64 Owner = 0, bool* bStoryWithheld = nullptr) const;
	// Game.can_talk_to: a village, a living unit ready to talk (GameUnit.village_talk_ready:
	// standing with no order under way; own party included), and a pending topic.
	bool CanTalkTo(const AEIUnit* Unit, int64 Owner = 0) const;
	static bool VillageTalkReady(const AEIUnit* Unit);
	// VillageName._process's unit on the authority (CL-363): a foreign unit shown on the field, ready to talk, with a
	// "pers" title. The host's hover (SeatPersona) and every guest's published personas (PublishGuest) ask it.
	static bool VillagePersonaReady(const AEIUnit* Unit, class UEIGameDataSubsystem* Data);
	// CBriefingScreen::Update (game.exe 0x604130): a village unit with a pending topic other than a trader's
	// constr* entry, whatever it is doing (no stillness gate, unlike the talk cursor). GitHub #182.
	// Owner: the player whose topics count (Briefings.pending_for(player); 0 the host): a companion talks to its
	// hirer only, with that player's merc variables (CL-179).
	bool HasPendingTalk(const AEIUnit* Unit, int64 Owner = 0) const;
	bool IsActive() const;
	// Briefings.active: a conversation is staging or playing. Only that holds back a player's topic list or choice;
	// an open topic list (the host's own included) does not, since each player browses their own (AUD-e76070a).
	bool InConversation() const;
	int32 SideQuestRewards = 0;  // reward conversations started (EISideQuests::CheckRewards)
	int32 FrozenTalkNotices = 0;  // GitHub #314: a guest told at a frozen base that its conversations wait (InteractFor)
	// GameSound.dialogue_active: the box shows a conversation's phrases (not
	// its topic list or the walk).
	bool IsTalking() const;
	bool IsChoosingTopic() const;
	// Session.shop_available: a village (map.txt zone type "brief"), where a
	// click on a unit with topics talks instead of attacking (Game.order_on).
	static bool IsVillage(const UObject* WorldContext);
	// World.dialog_actors: the running conversation's cast, whose own AI waits.
	static bool IsCast(const AEIUnit* Unit);
	// A co-op session (Briefings' `player`): the host runs a guest's conversation on
	// that guest's hero and purse, and every peer shows it; any peer may close it.
	void InteractFor(int64 Owner, AEIUnit* Hero, AEIUnit* Unit);
	// GH-274: a village click on a unit ready to talk with no topics (ei::controls::talkClickSounds): the click sound
	// on the clicking player's machine (Owner 0 the host; a guest gets a topics event with no names). Both seats.
	void TalkClick(int64 Owner, AEIUnit* Unit);
	int32 TalkClicks = 0;
	// Briefings.topic(player, var, uid) for every player, the host's own pick too (ONE-topic): nothing while a
	// conversation plays, and the row must still be pending for that player's living partner. A "constr<N>" row
	// returns its shop in OutShop (the seat opens it); any other plays with that player as the speaker.
	bool TopicBy(int64 Owner, AEIUnit* Hero, AEIUnit* Partner, const FString& Var, int32& OutShop);
	void DoneBy(int64 Owner, const FString& Var);
	// Briefings.skip_staging(player): only the talking player skips a player's talk, the host too; anybody skips
	// a talk no player chose (active_player < 0), ONE-skip.
	void SkipBy(int64 Owner);
	// A guest's own side of them.
	void GuestTopics(const FEICoopGuestEvent& Event);
	void GuestStaging(const FEICoopGuestEvent& Event);
	void GuestDialog(const FEICoopGuestEvent& Event);
	void GuestClose(const FEICoopGuestEvent& Event);
	int32 GuestDialogsShown = 0, GuestTopicsShown = 0;
	// CL-398: a topic's title on a seat, from that seat's own install and language: texts.res "briefing <id>"
	// ("constr" for the trader), else a Lost in Astral quest map's own conversation (briefings.gd interact:
	// GameData.text, then session.quest_text). Seat primitives; SeatTopicText gives this process's.
	struct FTopicText
	{
		TFunction<FString(const FString& Key)> Line;     // UEIGameDataSubsystem::TextLine
		TFunction<FString(const FString& Id)> QuestMap;  // UEILmpSubsystem::BriefingTitle
	};
	static FTopicText SeatTopicText(const UObject* Context);
	// The topic title rule Topics and every seat's list share; Key is "briefing <id>".
	static std::string TopicText(const FTopicText& Text, const std::string& Key);
	// The list's rows: each (b.<owner>.<id>, the authority's title) titled again by this seat's texts, the
	// authority's title only where this install has neither text, then the Goodbye row.
	static TArray<FString> TopicListTitles(const FTopicText& Text, const TArray<TPair<FString, FString>>& Rows);
	// CL-398: the one topic list a seat shows, the host's (Interact) and a guest's (GuestTopics), as every Godot
	// peer's "topics" event goes to dialog_panel.gd show_topics. The authority's order and variables stay. False
	// with no rows or no box.
	bool ShowTopicList(const TArray<TPair<FString, FString>>& Rows, const FTopicText& Text);
	// GH-274: the click1 of a talk click with no topics, on the clicking player's seat (both seats).
	void TopicClick();
	// A white line in a running conversation (GameHUD.log_msg).
	void Note(const FString& Text);
	SEIDialogBox* Box() const { return Panel.Get(); }
	FString ActiveVar() const { return Active; }

	// SEIDialogBox's calls: the picked topic row, the closed conversation, the
	// phrase's shot, the last phrase's reward lines and the box shown / hidden.
	void OnTopic(int32 Row);
	void OnDone(const FString& VarName);
	void AimCamera(const ei::talk::Phrase& Phrase, bool bFirst);
	TArray<FString> RewardLines(const FString& Brief) const;
	void OnShown(bool bOn);

	// Smoke counters.
	int32 Started = 0, Completed = 0, ZoneStarted = 0, Missing = 0, Shots = 0, ActorsHidden = 0, Staged = 0, StagingSkips = 0, ReturnWalks = 0, ReturnTurns = 0, ReturnPlaced = 0;
	float LastStagingSeconds = 0.0f;
	int32 ShotTries = 0;  // obstructed eyes passed over
	int32 ShotFallbacks = 0;  // shots with no clear eye (CL-180)
	TArray<FString> ShotLog;  // per shot: "<#camera> <speaker> <hidden>"
	FString LastCompleted, LastStarted;
	FVector LastEye = FVector::ZeroVector, LastTarget = FVector::ZeroVector;
	int32 ShotsKept = 0;  // PAR-74d614e: phrases that kept the last shot
	int32 ShotCuts = 0;  // CL-485: shots that dropped the renderer's history
	// CL-558 (-EICutLuma): the picture of each of the CutLumaFrames frames presented from every camera cut, as
	// "cut.present:mean:dark" (the present counted from the cut's frame, its mean grey 0-255, and the per mille of pixels darker
	// than 8), to catch a single black frame at a shot change. The presented back buffer, UI included, read on the
	// render thread at every present (owner Q-128: every presented frame; the screenshot path kept about one in four
	// at 4K).
	static constexpr int32 CutLumaFrames = 20;
	TArray<FString> CutLuma;
	int32 LastExperience = 0, LastMoney = 0;

	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickableWhenPaused() const override { return true; }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEIBriefingSubsystem, STATGROUP_Tickables); }
	virtual void Deinitialize() override;

private:
	void ArmCutLuma();
	// CL-569: under sampled lighting each cut shows the last settled picture for ShotHoldFrames presents while the
	// new shot's path-traced picture gathers (EIBriefings.cpp ShotHold). ShotHolds counts the armed cuts,
	// ShotHoldPresents the presents shown from the kept picture.
	void ArmShotHold();
	static bool ShotHoldWanted();
public:
	static constexpr int32 ShotHoldFrames = 8;
	int32 ShotHolds = 0;
	static inline std::atomic<int32> ShotHoldPresents{0};
private:
	FString Active, Brief;
	// Briefings.active_player: 0 the host; the speaker's hero stands in for "hero".
	int64 SpeakerOwner = 0;
	bool bSpeakerChosen = false;  // a player picked this talk's topic (active_player >= 0)
	TWeakObjectPtr<AEIUnit> TalkingHero;
	void DoSkipStaging();
	int64 GuestTopicEntity = 0;
	TWeakObjectPtr<AActor> CastBodies[3];
	FString GuestProto[3];
	TMap<FString, int32> CastSlots;
	FString NamedId;  // Briefings._named_id: a script's request without an owner
	TArray<FString> AfterMovie;  // Briefings._after_movie
	FString NamedKey(const FString& Id) const;
	TWeakObjectPtr<AEIUnit> Actors[3];  // a, b, c
	TMap<FString, TWeakObjectPtr<AActor>> Names;  // the #show actors present
	// PAR-74d614e: every shown speaker's name, on both seats (the host's Names; a guest's from the Dialog event). A
	// phrase whose speaker is none of them keeps the camera.
	TSet<FString> ShownSpeakers;
	TArray<FString> TopicVars;
	TWeakObjectPtr<AEIUnit> TopicUnit;
	float Clock = 0.0f, CheckAt = 0.0f;
	bool bJoinPending = true;  // a new world is an arrival (PAR-dffd762)
	TSharedPtr<SEIDialogBox> Panel;
	bool bTexturesTried = false;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> SaveloadTexture;

	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> ScrollTexture;

	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> ShotCamera;

	// Staging: the walks to the marks (UE ground points) and the walks back.
	struct FWalk
	{
		TWeakObjectPtr<AEIUnit> Unit;
		FVector To = FVector::ZeroVector;
		float Angle = 0.0f;  // EI radians
	};
	TArray<FWalk> Movers, Returns;
	// The walks back under way after a conversation closed (world.gd dialog_movers with "restore"): each turns to
	// its Angle at the spot, and a new conversation keeps its destination and facing (native 6064a0).
	struct FRestore
	{
		FWalk Walk;
		ei::talk::ReturnWalk State;
	};
	TArray<FRestore> Restores;
	void TickRestores(float DeltaTime);
	bool bStaging = false;
	float StagingSeconds = 0.0f;
	std::vector<ei::talk::Phrase> PendingPhrases;
	TArray<FString> PendingSpeakers;

	TWeakObjectPtr<AActor> GameView;
	TArray<TWeakObjectPtr<AEIUnit>> Hidden;

	// Briefings._actor_unit: "hero" the main hero, else a living unit by its
	// map name or script id.
	AEIUnit* ActorUnit(const FString& Actor) const;
	// The conversation's hero name for every seat's speaker lines (CL-512): the talking hero, else the script's, alive
	// or not. Before, the host named a fallen hero and the guests' broadcast (ActorUnit "hero", living only) did not.
	FString TalkHeroName() const;
public:
	// DialogPanel._pose_actors: the speaker's #animation (or a speaking special), listening specials for the others
	// of the cast; skipping leaves every actor listening. Local presentation, not orders.
	void PoseActors(const ei::talk::Phrase& Phrase, bool bListening);
	// Each seat binds the authored name to the body it presents.
	AActor* PhraseSpeaker(const ei::talk::Phrase& Phrase) const;
	// _end_actor_speech: the last phrase's time is up, the lips stop; _end_actor_poses: the conversation is over.
	void EndActorSpeech();
	void EndActorPoses();
	int32 PosedActors() const { return Animated.Num(); }
	const AEIUnit* CastUnit(int32 I) const { return I >= 0 && I < 3 ? Actors[I].Get() : nullptr; }  // a, b, c
	// CL-162 reports: the script's passes and RotateTo calls when the last zone briefing started.
	int32 ZoneStartPass = -1, ZoneStartRotations = -1;
	// CL-162: a unit of the running conversation's cast keeps its staged spot and facing; the script's turns and
	// clips queued for it wait until the conversation ends (UEIScriptSubsystem::TickSteps).
	bool HoldsCastMember(const AEIUnit* Unit) const;
	FString SpeakingActor() const;
private:
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICampaignQuestItemStackTest;
	friend class FEIGuestSpeakerTest;
	friend class FEITalkRewardCloserTest;  // CursedLands.Coop.Guest.TalkRewardCopyReachesTheCloser (CL-1026)
	friend class FEIShotMaskTest;  // AUD-334cafd
	friend class FEITopicListGateTest;
	friend class FEIZoneBriefingJoinTest;  // CursedLands.Campaign.Talk.ZoneBriefingWaitsForJoin (PAR-dffd762)
	friend class FEIBriefingFlushTest;  // CursedLands.Campaign.Talk.BaseZoneBriefingFlush (ACC-2823a03)
	friend class FEIBriefingWalkBackTest;  // CursedLands.Campaign.Talk.WalkBackKeepsUnitBusy (CL-654)
	friend class FEIDialogueClockTest;
	friend class FEIDialogDoneOneRuleTest;
	friend class FEICoopTopicListOneSeatTest;  // CursedLands.Coop.Talk.TopicListOneSeat (CL-398)
	friend class FEIFogTalkSessionTest;  // CursedLands.Coop.Fog.TalkRevealsOnlySinglePlayer (ONE-9ce451a)
#endif
	TArray<TWeakObjectPtr<AActor>> Animated;
	void EnsurePanel();
	void Complete(const FString& VarName);
	void GiveRewards(const FString& Id, int64 Owner = 0);
	void ShowUnits();
	// The shot masks a cast member until ShowUnits (AUD-334cafd).
	void MaskForShot(AEIUnit* U);
	void StageCast(bool bInstant);
	void StartPhrases();
	// a faces b, b faces a, c the middle (Briefings._face_in_place).
	void FaceCast();
	FVector GroundAt(float X, float Y) const;
	bool ResolvePlacement(AEIUnit* U, const FVector& Ground, bool bSkipWalk, FVector& At) const;
	void Place(AEIUnit* U, const FVector& Ground, float Angle, bool bSkipWalk = false);
	void EndView();
	bool ReadBriefing(class UEIGameDataSubsystem& Data, const FString& Id, ei::talk::Briefing& Out) const;

	// -EIPlayTalk (EIBriefingsSmoke.cpp): a conversation offered by a unit of
	// the zone, its topic list, phrases, last phrase and a skipped replay, with
	// screenshots beside -EIPlayLog and the fields in <log>-talk.json.
	void SmokeTick();
	struct FSmoke
	{
		bool bOn = false;
		int32 Step = 0;
		float Seconds = 20.0f;
		FString Log, Id, Var, Unit;
		FString ShowId;  // -EIPlayTalkShow=<briefing>: its quest-item shows instead
		// -EIPlayTalkLit (GitHub #284): the partner's white per frame from the pick on, "<mode>:<lit>" at each change.
		FString LitTrack, LitLast;
		// -EIPlayTalkCutVoice (AUD-7f21755): the first voiced phrase's line is stopped early; when the phrase moved on.
		int32 CutPhrase = -1, VoicedSeen = 0;
		double CutAt = 0.0;
		float CutLeft = 0.0f;
		bool bCutDone = false;
		// -EIPlayTalkShow=third: a conversation with a third actor present; its facing before and after the walk back.
		TWeakObjectPtr<class AEIUnit> ReturnUnit;
		float ReturnYaw = 0.0f;
		FVector ReturnSpot = FVector::ZeroVector;
		int32 ReturnWaits = 0;
		TSharedPtr<class FJsonObject> Json;
	} Smoke;
	void ShowSmokeStep();
};
