#pragma once
#include "CoreMinimal.h"
#include <vector>
#include "EIFormats_arena_camera.h"
#include "EIPlayGameMode.h"
#include "GameFramework/PlayerController.h"
#include "EIArenaGameMode.generated.h"

struct FEIArenaState;
class FJsonObject;
struct CURSEDLANDSUE_API FEIArenaStateDeleter { void operator()(FEIArenaState* Pointer) const; };
struct FEIArenaBoard;
namespace ei { namespace arena { class Run; class ContentRules; struct Point; struct Value; struct Entry; struct CompanyOps; } }
namespace ei { struct Vec3; namespace arena { namespace online { struct FightEvent; struct Member; } } }
struct FEIFxRecipe;
namespace ei { namespace spells { struct SpellLight; } }

// A separate ephemeral world lifecycle. Play is the native unit/spell registry
// interface only: campaign startup/tick, party, scripts and saves are bypassed.
UCLASS()
class CURSEDLANDSUE_API AEIArenaGameMode : public AEIPlayGameMode
{
	GENERATED_BODY()
public:
	AEIArenaGameMode();
	virtual ~AEIArenaGameMode() override;
	virtual void StartPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	static AEIArenaGameMode* Get(const UObject* Context);
	FEIArenaState* State() const { return Arena.Get(); }
	ei::arena::Run* Run() const;
	ei::arena::ContentRules* Rules() const;
	bool BeginRun(int64 Seed,int32 Challenge,const FString& Commander,const FString& AstralRoot,bool bContinue);
	void SelectMode(int32 Mode);
	void SetCommander(const FString& Commander);
	bool SetAstralRoot(const FString& Root);
	// LiA autochess's folder: the one chosen here if it still holds res/database.res, else the installed Lost in Astral
	// (the data-folder screen's, the remake library's or the open campaign's). Empty: none found.
	static FString AstralDefault(const UObject* Context, const FString& Chosen);
	void Action(const FString& Key,int32 Id=0);
	// arena_pve_screen.gd _open_options, on every seat (CL-537: the campaign seat's open found no campaign controller
	// here and did nothing): the Options modal owns the menu's pause, the Options screen over it; closing closes both.
	void OpenArenaOptions();
	void WorldClick(const FVector& WorldPoint,AEIUnit* Picked);
	AEIUnit* PickArenaUnit(float X,float Y) const;
	// unit.gd unit_rects -> screen_rects: the union of each drawn part's projected vertices (screen pixels). Picking
	// and the selection corners share it (CL-194: the corners used component bounds and came out tiny on some
	// models). With Pointer, bInsidePart says whether a part's own rect holds it.
	static bool FigureScreenRect(const APlayerController* PC,const class UEIFigureComponent* Figure,FBox2D& Out,
		const FVector2D* Pointer=nullptr,bool* bInsidePart=nullptr);
	// Explicit scouting clears selection; internal presentation refreshes preserve it.
	void Watch(int32 Player,bool bOverview=false,bool bClearSelection=true);
	void CameraInput(float Zoom,float Orbit,float Tilt);
	// arena_online_screen.gd _process: the clock runs at the battle speed only while this seat's room fights (every seat).
	void ApplyBattleSpeed();
	// This seat's own board would take one more creature there (PlacementError, as the ghost and the click ask).
	bool PlacementTakes(const ei::arena::Point& Point) const;
	// A round's fight begins on this seat: resets, speed, the watched board, a seat that is out follows a living one
	// (arena_tournament_battles.gd _first_watchable). The host's StartRound and a guest's state arrival both call it.
	void RoundFightBegins();
	// ArenaOnlineScreen._refresh -> _present_evolutions on every seat: the company's confirmed change (rank-up
	// notices, Train's sound). The host calls it once its own action applied, a guest when the host's state arrives.
	TMap<int32, int32> CompanyRanks() const;
	// The gold a sale gives: the host's own rule, which reaches a guest as the room's sale_quotes
	// (arena_online_view.gd), so both seats show and ask the same value (ONE-sale).
	int32 SaleValue(const ei::arena::Entry& E) const;
	void PresentCompanyChange(const TMap<int32, int32>& OldRanks, int32 OldLevel, int32 OldTraining, bool bTrainAsked);
	// ArenaPveScreen._round_finished and _sync_defeat_sound on every seat (PAR-f2edecc): the host's FinishBoard and a
	// guest's board frame report a battle's end; the host's refresh and a guest's arrived state report a defeat.
	void PresentBoardEnd(int32 Board, int32 Winner);
	TArray<FString> BoardEnds;  // the ends this seat presented, "round:winner", for the reports
	void PresentDefeat();
	void RefreshScreen();
	bool SaveRun();
	// Online autochess (EIArenaOnlineMode.cpp).
	bool OnlineSession() const;
	bool OnlineGuest() const;
	bool OnlineGuestCombat() const;
	bool CanUndo() const;  // the menu's Undo on every seat: a guest's from the host's flag (PAR-2787960)  // a guest whose room is fighting, also after its elimination
	void OnlineClosed(const FString& Reason);
	bool OnlineLost() const;  // the online game's connection is gone: only the main menu remains (PAR-bf91c63)
	void OnlineSeatRoom(const std::vector<ei::arena::online::Member>& Humans);  // the host's room, at its speed
	void OnlineNotice(const FString& Error);
	void OnlineSeatGone(int32 Seat);
	void OnlineCommand(int32 Seat, const FString& Action, const std::vector<ei::arena::Value>& Args);
	void OnlinePeerCommand(int32 Seat, const ei::arena::Value& Row);
	void OnlineFrame(const ei::arena::Value& Row);
	int32 OnlineServerSeat(int32 Local) const;
	FString OnlineName(int32 Local) const;
	// The local seat's name offline: the name set in Options (arena_tournament_run.gd player_title), AUD-d9225d1.
	FString LocalPlayerName() const;
	bool OnlineOwnReady() const;
	void OnlineFields(class FJsonObject& J) const;
	// The host's fight presentation for guests (AUD-0b0bdbe): replayed through the same calls.
	void OnlineRecordHit(const AEIUnit* Unit, int32 Number, uint8 Flags, int32 BloodPart, float BloodLoss, const FString& Impact);
	// EIArenaHooks: false for a guest's own copy of what the host's fight shows (the host's arrives instead).
	bool OnlineLocal(int32 Type, const AEIUnit* Holder, float X, float Y, bool bRooted);
	void OnlineRecordFx(int32 Id, const struct FEIFxRecipe& Recipe, AEIUnit* Carrier, class USceneComponent* Follow);
	void OnlineRecordFxChange(int32 Id, int32 Op, const ei::Vec3& At, float Size, int32 Ticks, AEIUnit* Unit);
	void OnlineRecordSound(int32 Kind, const FString& Path, const FVector& At, float MinM, float MaxM, class UAudioComponent* Loop);
	void OnlineRecordBolt(int32 Id, const ei::Vec3& A, const ei::Vec3& B, double Param, float Secs, bool bDemon);
	void OnlineRecordBoltRemoved(int32 Id);
	// CL-980: a spell's light (UEISpellSubsystem::AddSpellLight); op 1 removed, 2 placed, 3 steered.
	void OnlineRecordLight(int32 Id, const ei::spells::SpellLight& C, float Radius, const ei::Vec3& At, const ei::Vec3& Step, int32 MoveFrom, int32 Steps, int32 Life);
	void OnlineRecordLightChange(int32 Id, int32 Op, const ei::Vec3& V);
	void OnlineRecordMark(const AEIUnit* Unit, int32 Kind, int32 Part, float Loss);
    void SceneFields(FJsonObject& Out) const;
	bool CanScope(const AEIUnit* A,const AEIUnit* B,bool bCombat=false) const;
	bool CombatActive(const AEIUnit* Unit) const;
	FEIArenaBoard* BoardFor(const AEIUnit* Unit) const;
	// A preparation walk to a new slot is under way (PrepareMove; UEIGridNav::AppliesTo walks it on the board's grid).
	bool PreparationWalking(const AEIUnit* Unit) const;
	AEIMapActor* MapFor(const AEIUnit* Unit) const;
	// The board whose 64 m cell (ei::arena::boardAt) holds a world point, and any built board: every courtyard is
	// the same, so one board's sources make the whole arena's grid (UEIGridNav, CL-186).
	AEIMapActor* MapAt(const FVector& World) const;
	const AEIMapActor* NavigationSource() const;
	void SyncBoard(FEIArenaBoard& Board);
	float BeforeDamage(AEIUnit* Unit,AEIUnit* Source,float Damage,int32 Part,bool bProc);
	void AfterDamage(AEIUnit* Unit,AEIUnit* Source,float Actual,bool bAttack,bool bRanged,bool bProc);
	float HealingMultiplier(AEIUnit* Unit);
	void UnitDied(AEIUnit* Unit);
	void UnitCast(AEIUnit* Unit,const FString& Spell,AEIUnit* Target,const FVector& Point);
	float SpellPower(AEIUnit* Unit,float Power);
	float TargetBonus(const AEIUnit* Unit,const AEIUnit* Target,int32 Type,float Range) const;
	AEIUnit* RedirectStrike(AEIUnit* Unit);
	void KnownEnemies(AEIUnit* Unit,TArray<AActor*>& Out) const;
	uint32 RandomUInt(AEIUnit* Unit);
	float Random(AEIUnit* Unit);
	int32 RandomRange(AEIUnit* Unit,int32 Min,int32 Max);
	void SmokeTick();
	void SmokeRetired(bool bDatabaseRestored,bool bCampaignUnchanged);
	bool CampaignUnchanged() const;
	AEIUnit* PreviewUnit(const FString& Prototype,int32 Family=-1,int32 Rank=0);
	FString CreatureTitle(const FString& Prototype,int32 Family=-1,int32 Rank=0) const;
	UPROPERTY(Transient) TMap<FString,TObjectPtr<AEIUnit>> ArenaPreviews;
	UPROPERTY(Transient) TArray<TObjectPtr<AEIMapActor>> ArenaMaps;
	UPROPERTY(Transient) TObjectPtr<class ACameraActor> ArenaCamera;
private:
	friend class FEIArenaAIPolicyTest;
	friend class FEIArenaFinishIdleTest;  // CL-580
	friend class FEIArenaOnlineRoomSpeedTest;  // PAR-dbdb73e
	friend class FEIArenaOnlineLostTest;  // PAR-bf91c63
	friend class FEIArenaResultSettleTest;  // PAR-529d868
	friend class FEIArenaTerminalSpeedTest;  // AUD-b310cb4
	friend class FEIArenaRightGestureTest;  // AUD-0252355
	friend void EIArenaShotsTick(AEIArenaGameMode*);  // CL-482: its real-mouse move picks a place the rules take
#if WITH_DEV_AUTOMATION_TESTS
	friend class FEICoopCombatTargetScopeTest;
#endif
	TUniquePtr<FEIArenaState,FEIArenaStateDeleter> Arena;
	TSharedPtr<struct FEIArenaSmoke> Smoke;
	void ClearPreviews();bool ResetBoardForSmoke(int32 Player);
	void BuildBoards();
	void BuildBoard(int32 Player,bool bOpponents,const AEIMapActor* AtlasSource = nullptr);
	void StartRound(bool bExpired=false);
	void FinishBoard(FEIArenaBoard& Board,int32 Winner);
	// CL-981: a decided board's end on every seat: its effects run out, the living stand idle, the result is told. The
	// host's FinishBoard calls it, a guest once the host's state holds the board's result.
	void EndBoard(FEIArenaBoard& Board,int32 Winner);
	void DrainFinishedBoards(float DeltaSeconds);
	void OnlineSendBoards();
	void ClearBoards();
	// BeginRun's landing courtyard, set aside for board 0 (load audit LDP); one nobody adopted is destroyed.
	void KeepLandingCourtyard();
	void DropKeptCourtyard();
	AEIUnit* SpawnFighter(FEIArenaBoard& Board,const struct FEIArenaPlacement& Placement,bool bEcho=false);
	void ApplyEffects(FEIArenaBoard& Board,bool bPreview);
	void ReconcileBoard(FEIArenaBoard& Board,bool bOpponents);
	void PrepareMove(FEIArenaBoard& Board,AEIUnit* Unit,const FVector& Destination,bool bEntering);
	void AdvancePreparation(float RealSeconds);
	bool PreparationShown(int32 Player) const;  // the watched board, or every board in the overview
	FString PlacementError(int32 Player,int32 Uid,ei::arena::Point Point,float Radius=.8f) const;
	void UpdateGhost();
	void UpdateDeployGuide();
	void UpdateCamera();
	void OnlineStart();
	void OnlineEnded();
	bool OnlineEveryoneReady() const;
	void OnlineRoundStarting();
	void OnlineRoundSettled();
	void OnlineHostTick(float RealSeconds);
	void OnlineGuestTick(float RealSeconds);
	void OnlineBuildFighters(int32 Local);
	bool OnlineRecording() const;
	static bool OnlineOwnFx(int32 Type, bool bRooted);
	struct FEIArenaBoard* OnlineBoardAt(double X, double Y) const;
	void OnlineQueueEvent(int32 Player, ei::arena::online::FightEvent&& E);
	bool OnlineFighterKey(const struct FEIArenaBoard& Board, const AEIUnit* Unit, int32& Team, int64_t& Key) const;
	void OnlinePollCaptured();
	void OnlineDropReplays(struct FEIArenaBoard& Board);
	void OnlineFightEvents(int32 Local, const ei::arena::Value& Events);
	AEIUnit* OnlineSpawnReplica(struct FEIArenaBoard& Board, int64 Key, const ei::arena::Value& Record, int32 Team);
	static void HoldFighter(AEIUnit& U);  // neither thinks, moves nor ticks: a fighter before its fight, and a guest's always
	void OnlineClearMissiles(int32 Local);  // a guest's missile replicas of one board, or of all for -1
	void OnlineWatch(int32 Player, bool bOverview);
	bool OnlineAction(const FString& Key, int32 Id);
	// ArenaPveScreen's company actions on every seat (CL-490: ei::arena::companyAction): the seat gives its company,
	// the local run (RunOps) or its intents to the host (OnlineAction's); the screen's picks and message follow.
	bool CompanyAction(const FString& Key, int32 Id, ei::arena::Run& Own, ei::arena::CompanyOps& Ops, bool& bChanged);
};

UCLASS()
class CURSEDLANDSUE_API AEIArenaController : public APlayerController
{
	GENERATED_BODY()
public:
	AEIArenaController();
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaSeconds) override;
	// What the last left click on the field did (the chess pair's probe reads it): "refused", "unit", "hit", "ground".
	FString LastClick;
private:
	friend class FEIArenaRightGestureTest;  // AUD-0252355
	void Click();
	void ClickField();
	void Cancel();
	void RightPressed();
	void RightReleased();
	void ResetCamera();
	void Pause();
	void ZoomIn();
	void ZoomOut();
	void OrbitPressed();
	void OrbitReleased();
	bool bOrbit=false;
	// The right button's click-or-orbit (AUD-0252355); the pointer where it was last frame.
	ei::arena::RightGesture RightButton;
	FVector2D RightAt=FVector2D::ZeroVector;
};
