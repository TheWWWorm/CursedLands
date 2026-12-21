#pragma once
// The co-op menu driver's shared parts (EICoopMenuDriver*.cpp): its state, staging helpers and command handlers.
// Test-only: everything here runs only with -EICoopMenuScript (EICoopMenuDriver.h).
#include "EICoopMenuDriver.h"
#include "EIPathFollowingComponent.h"
#include "EIArenaGameMode.h"
#include "EIArenaOnline.h"
#include "EIAudioSubsystem.h"
#include "EINetDriver.h"
#include "EIBriefings.h"
#include "EICamp.h"
#include "EICharacterView.h"
#include "EIEquipmentView.h"
#include "EICampScreen.h"
#include "EIDaylightSubsystem.h"
#include "EIDeathNotice.h"
#include "EIDirectAim.h"
#include "EIDialogBox.h"
#include "EIFormats_camp.h"
#include "EIFormats_controls.h"
#include "EICampaignSubsystem.h"
#include "EIFormats_coop_hud.h"
#include "EIFormats_hud.h"
#include "EIFormats_shops.h"
#include "EIFormats_spells.h"
#include "EIGameData.h"
#include "EIGamepadSubsystem.h"
#include "EIGroundMarks.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EISideQuests.h"
#include "EISideQuestsPanel.h"
#include "EIZoneObjectives.h"
#include "EIFormats_talk.h"
#include "EIFigureComponent.h"
#include "EIPlayGameState.h"
#include "EIPlayerController.h"
#include "EISaveGame.h"
#include "EISaveScreens.h"
#include "EIScriptSubsystem.h"
#include "EISpells.h"
#include "EITravelMap.h"
#include "Engine/DamageEvents.h"
#include "Engine/GameViewportClient.h"
#include "Framework/Application/SlateApplication.h"
#include "Kismet/GameplayStatics.h"
#include "Widgets/SWindow.h"
#include "EICoopCommandFacade.h"
#include "EICoopBroadcast.h"
#include "EICoopFrontend.h"
#include "EICoopNetServices.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EILmp.h"
#include "EILoadingScreen.h"
#include "EIGridNav.h"
#include "EIHUD.h"
#include "EIHostilitySubsystem.h"
#include "EILever.h"
#include "EIMapActor.h"
#include "EIMenuGameMode.h"
#include "EIMessageBox.h"
#include "EIMissile.h"
#include "EICoopReplica.h"
#include "EICoopMotionProbe.h"
#include "EICoopCrowdProbe.h"
#include "Misc/App.h"
#include "EIParticles.h"
#include "EIOrderMarks.h"
#include "EIFormats_marks.h"
#include "EINetworkPanel.h"
#include "EICameraPawn.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EITornadoes.h"
#include "Misc/ScopeExit.h"
#include "EIUnitAI.h"
#include "EIGamepadRing.h"
#include "EIUnitView.h"
#include "Components/CapsuleComponent.h"
#include "Components/DecalComponent.h"
#include "Algo/AnyOf.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Engine/PostProcessVolume.h"
#include "EIRayShadows.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "InputKeyEventArgs.h"
#include "Input/CursorReply.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "HAL/FileManager.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "UnrealClient.h"
#include "EIObjectCounts.h"

namespace EICoopMenuDriver
{
constexpr float ProjectileDistance = 2200.0f;
constexpr float ProjectileDamage = 7.0f;
struct FProjectilePairSample
{
	FString Stage;
	TWeakObjectPtr<AEIUnit> Shooter, Victim;
	TWeakObjectPtr<AEIMissile> Arrow;
	int64 Target = 0;
	int32 ArrowId = 0, Samples = 0, Launches = 0, Arrivals = 0, Hits = 0;
	int32 DirectBefore = -1;
	FVector First = FVector::ZeroVector, Last = FVector::ZeroVector;
	TOptional<FVector> Anchor;
	bool bRendered = false, bVisualOnly = false;
	bool IsDirect() const { return Stage.EndsWith(TEXT("_direct")); }
	bool GuestShoots() const { return Stage.StartsWith(TEXT("guest_")); }
};
// GH-366. Measure the same crossing on the authority and on the displayed replica.
struct FBridgeWalkSample
{
	TWeakObjectPtr<AActor> Walker;
	TWeakObjectPtr<AEILever> Bridge;
	int32 Samples = 0;
	double MinAlong = 1.e6, MaxAlong = -1.e6, Below = 0, Above = 0, FigureError = 0, Step = 0, PrevZ = 0;
	void Observe();
};

struct FEnemyBarPairSample
{
	TArray<TWeakObjectPtr<AEIUnit>> HostActors;
	TArray<int64> Ids;
	TArray<double> GroundHeights;
	TWeakObjectPtr<AEIUnitAI> HostAI, EngagedEnemyAI;
	TWeakObjectPtr<AEIUnit> GuestHero;
};

struct FCombatFeedbackSample
{
	TWeakObjectPtr<AEIUnit> HostSubject;
	int64 Entity = 0;
	uint64 DrawFrame = 0;
	TArray<TPair<int32, uint8>> Glyphs;
	TArray<ei::hud::Rect> GlyphBounds, PeakBounds;
	TArray<TPair<int32, uint8>> PeakGlyphs;
	int32 Blood = 0, Electrical = 0;
	double FirstHitAt = 0.0, FirstXpAt = 0.0;
	float GuardHealth = 0.0f;
	int32 GroundBefore = 0;
	bool bRecording = false, bElectricalCaptured = false, bNumbersCaptured = false;
};

struct FCoopMenuDriverState
{
	TArray<FString> Lines;
	int32 Next = 0;
	// "report framewatch": the longest frame (wall clock between driver ticks) since, read by "report longest:NAME".
	bool bFrameWatch = false;
	double FrameWatchLast = 0.0, FrameWatchLongest = 0.0;
	int32 FrameWatchFrames = 0;
	float Wait = 0, Age = 0, Limit = 0;
	bool bStarted = false, bFinished = false;
	FString ReportPath;
	FString WatchedTagPose;
	FString BlockedCharacterWrite;
	TSharedRef<FJsonObject> Report = MakeShared<FJsonObject>();
	TArray<TSharedPtr<FJsonValue>> Steps, Chats;
	int32 ChatsSeen = 0;  // Chats before this were matched by an earlier `until chat`
	TMap<FString, FVector> Marks;
	TSet<int64> KnownSubjects;  // CL-602: the guest's subjects before the host's mid-game spawn ("lmpfog mark")
	TMap<int64, bool> NewSubjects;  // CL-602: each newcomer's visibility in its first row on this seat
	TWeakObjectPtr<AEIUnitAI> AimTraceAI;
	FString AimTraceRole;
	FVector LastAimDirection = FVector::ZeroVector;
	TArray<TSharedPtr<FJsonValue>> AimTrace;
	float MarkHp = 0;
	int64 Target = 0;
	double ChestHoverSince = 0.0;
	FVector ChestStillAt = FVector(TNumericLimits<double>::Max());
	double ChestStillSince = 0.0;
	FString ShotBase;
	TWeakObjectPtr<AEIUnit> HostTarget;
	TWeakObjectPtr<AEIUnit> TutorialOpponent;
	TWeakObjectPtr<AEIUnit> PanelSubject;
	int64 PanelTarget = 0;
	float PanelUnwoundedHP = 0.0f;
	TWeakObjectPtr<AEIUnit> ImmediateCaster, ImmediateTarget, ImmediateDecoy, ImmediateHiddenTarget;
	FString ImmediateStage;
	int32 ImmediateOrders = 0, ImmediateStarted = 0, ImmediateQuick = 0;
	int32 ImmediateRequests = 0, ImmediateClicks = 0;
	int32 ImmediateBeltPicks = 0, ImmediateBeltRefused = 0;
	int64 ImmediateRawSequence = 0;
	float ImmediateOwnHP = 0, ImmediateMana = 0;
	TOptional<FEICoopGuestOrder> HeldWeaponOrder;
	FString CachedWeaponText;
	FGuid CachedWeaponId;
	int64 SentWeaponSequence = 0;
	bool bHoldWeaponOrder = false;
	FProjectilePairSample Projectile;
	TWeakObjectPtr<AActor> ClipSubject;
	TSet<FString> ShownClips, ActionClips;
	TOptional<FVector> HitStart;
	int32 HitFrames = 0;
	double HitTravel = 0;
	TSet<FString> StrikeGaits;
	int32 StrikePoseSamples = 0;
	double StrikeLegDelta = 0, StrikeChestError = 0;
	FCombatFeedbackSample CombatFeedback;
	FEnemyBarPairSample EnemyBars;
	TArray<int64> LethalIds;
	TWeakObjectPtr<AEIUnit> Shaman, SupportAlly;
	int32 CalmBefore = 0, SpellsBefore = 0;
	FBridgeWalkSample BridgeWalk;
	FString CoverAckMode;
	bool bReleaseInputCover = false;
	// GH-316: "autohero": a guest asked for its hero takes the default pick (its name's hero) while waiting in game.
	bool bAutoHero = false;
	FVector2D InputCoverFace = FVector2D::ZeroVector;
	TFunction<void()> CoverAck;
	int64 CoverEpoch = 0, CoverBaseline = 0;
	TWeakObjectPtr<AEIUnit> PoolCorpse;
	TArray<FEISavedPool> PoolsBeforeKill;
	FString PoolInitialPrototype;
	TWeakObjectPtr<AActor> PoolGuestBeforeRebaseline;
	int64 PoolBaselinesBefore = -1;  // CL-24: a re-baseline keeps the hero's actor, so it is counted
	FVector PoolAt = FVector::ZeroVector;
	int64 PoolEntity = 0;
	int32 HostClickPending = 0;
	FEICoopMotionProbe Motion;
	FEICoopCrowdProbe Crowd;
	// CL-24 "hudwatch": the guest's frames with no HUD (a re-baseline blanked it) and its baselines.
	struct FHudWatch
	{
		bool bActive = false, bHeroKept = true;
		int32 Frames = 0, Blank = 0, Selected = 0, Ready = 0;
		int64 Baselines = 0, Reused = 0, Corpse = 0;
		AActor* Hero = nullptr;
	} Hud;
};
extern TSharedPtr<FCoopMenuDriverState> GDriver;

// Helpers and the Run*Command handlers (EICoopMenuDriver*.cpp).
FString& GivenGuestItem();
int32 FeedbackSplatters(UWorld& World);
void RecordFeedbackSplatters(FJsonObject& Row, UWorld& World, int32 Before);
TArray<TSharedPtr<FJsonValue>> FeedbackRows(const TArray<TPair<int32, uint8>>& Values);
FVector2D WindowOrigin(UGameInstance* Instance);
FVector2D ViewportSize(UGameInstance* Instance);
void SlateMove(UGameInstance* Instance, const FVector2D& Pixel);
void SlateClick(UGameInstance* Instance, const FVector2D& Pixel, const FKey& Button = EKeys::LeftMouseButton);
void SlateKeyEvent(const FKey& Key, bool bDown, const FModifierKeysState& Modifiers = FModifierKeysState(), bool bRepeat = false);
void SlateKey(const FKey& Key);
FVector2D Camp800(UGameInstance* Instance, float X, float Y);
void Step(FCoopMenuDriverState& D, const FString& Line, const FString& Result);
void Write(FCoopMenuDriverState& D);
void Finish(FCoopMenuDriverState& D, const FString& Status);
AEIPlayGameMode* PlayMode(UWorld* World);
AEICoopSessionPlayerController* GuestPC(UGameInstance* Instance, UWorld* World);
int64 OwnHeroEntity(AEICoopSessionPlayerController* PC);
AActor* OwnHero(UGameInstance* Instance, UWorld* World);
FBox EnemyBarModelBounds(const UEIFigureComponent& Figure);
void FocusEnemyBarPair(AEICameraPawn& Camera, const AActor& Left, const AActor& Right);
bool StageSupportCast(FCoopMenuDriverState& D, AEIPlayGameMode& Mode);
bool StageLethalParty(FCoopMenuDriverState& D, AEIPlayGameMode& Mode);
bool RecordLethalParty(FCoopMenuDriverState& D, UWorld* World, AEICoopSessionPlayerController* PC, const FString& Tag);
bool StageEnemyBarPair(FEnemyBarPairSample& S, AEIPlayGameMode& Mode, AEICameraPawn& Camera);
bool ReadActorTrio(const TArray<TSharedPtr<FJsonValue>>& Chats, const FString& Prefix, TArray<int64>& Ids);
bool StageImmediateSpell(FCoopMenuDriverState& D, AEIPlayGameMode& Mode, const FString& Stage);
int64 ProjectileTarget(AEICoopSessionPlayerController& PC, const FString& Stage);
void ObserveProjectile(FProjectilePairSample& Sample, UWorld& World, AEICoopSessionPlayerController* Guest);
bool StageProjectile(FProjectilePairSample& Sample, AEIPlayGameMode& Mode, const FString& Stage);
TArray<FEISavedPool> CurrentPools(UWorld* World);
TOptional<FEISavedPool> PoolNear(UWorld* World, const FVector& At, double RadiusCm,
	TConstArrayView<FEISavedPool> Exclude = {});
int32 VisiblePoolDecals(UWorld* World, const FEISavedPool& Pool);
bool ReadHostPool(const FCoopMenuDriverState& D, const FString& Stage, FVector& At, int64& Entity);
bool FindLivePoolSite(AEIPlayGameMode& Mode, const FEISavedPool& Initial, FVector& At, int32& OutGround);
bool KillPoolSubject(FCoopMenuDriverState& D, AEIPlayGameMode& Mode, bool bInitial);
void RecordPool(FCoopMenuDriverState& D, UWorld* World, const FString& Stage,
	const TOptional<FEISavedPool>& Pool, int64 Entity, bool bCorpse);
bool ChestPixel(const APlayerController& PC, const AEILever& Chest, FVector2D& Pixel);
bool Holds(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& What);
void Record(FCoopMenuDriverState& D, const FString& Key, double Value);
void RecordFieldLog(FCoopMenuDriverState& D, const FString& Pre, const AEIHUD& Hud);
void HeroFields(FCoopMenuDriverState& D, const FString& Prefix, const AEIUnit* U, UWorld* World);
void CharacterFields(FCoopMenuDriverState& D, const FString& Prefix, const FEICharacterView* U, UWorld* World);
// Same probe picks on both seats. Only the approach fixture can use a foe before it comes into view.
enum class ENearProbe { Foe, ScreenFoe, Approach, Corpse };
struct FNearProbe
{
	AActor* Body = nullptr;
	int64 Entity = 0;
	FVector2D Pixel = FVector2D::ZeroVector;
};
FNearProbe NearestProbeUnit(APlayerController* Local, ENearProbe Kind);
int64 PickEntity(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Spec, AEICoopSessionPlayerController* PC);
bool UnitPixel(const APlayerController* PC, const AActor* A, FVector2D& Out);
bool ClickUnitPixel(const AEICampaignViewController* PC, const AActor* Body, uint64 Key, FVector2D& Out);
bool RunLmpWriteCommand(FCoopMenuDriverState& D, UEICoopFrontend* Fe, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result);
bool RunPadPageCommand(FCoopMenuDriverState& D, UGameInstance* Instance, const FString& Cmd, const FString& Rest, FString& Result);
bool RunPadTargetCommand(FCoopMenuDriverState& D, UGameInstance* Instance, const FString& Cmd,
	const FString& Rest, FString& Result);
bool RunScienceCommand(FCoopMenuDriverState& D, UGameInstance* Instance, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result);
bool PointingAtLever(AEICampaignViewController& Seat, const AEILever& Lever, float& X, float& Y);
bool RunBridgeCommand(FCoopMenuDriverState& D, UGameInstance* Instance, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result);
bool RunChestCommand(FCoopMenuDriverState& D, UGameInstance* Instance, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result);
bool RunTalkLitCommand(FCoopMenuDriverState& D, UWorld* World, AEIPlayGameMode* Mode, AEICoopSessionPlayerController* Guest,
	const FString& Cmd, FString& Result);
bool RunBaseStripCommand(FCoopMenuDriverState& D, UWorld* World, const FString& Cmd, const FString& Rest, FString& Result);
bool RunVillageNameCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UEICoopFrontend* Fe,
	AEIPlayGameMode* Mode, AEICoopSessionPlayerController* Guest, const FString& Cmd, const FString& Rest, FString& Result);
bool RunListScrollCommand(FCoopMenuDriverState& D, const TSharedPtr<SEINetworkPanel>& Screen, const FString& Cmd, const FString& Rest, FString& Result);
bool RunCampaignExitCommand(FCoopMenuDriverState& D, UWorld* World, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result);
bool RunFoeStageCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result);
bool RunCompanionCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, AEIPlayGameMode* Mode,
	AEICoopSessionPlayerController* PC, const FString& Cmd, const FString& Rest, FString& Result);
bool RunOverlayCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, const TSharedPtr<SEICoopOverlay>& Overlay,
	const FString& Cmd, const FString& Rest, FString& Result);
bool RunCombatFeedbackCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World, AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result);
bool RunCorpsePoolCommand(FCoopMenuDriverState& D, UWorld* World, AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result);
bool RunLoadingCoverCommand(FCoopMenuDriverState& D, UGameInstance* Instance, UWorld* World,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode,
	const FString& Cmd, const FString& Rest, FString& Result);
bool RunInteractionProbe(FCoopMenuDriverState& D,UWorld* World,AEIPlayGameMode* Mode,
    AEICoopSessionPlayerController* PC,const FString& Cmd,const FString& Rest,FString& Result);
void CaptureLiveElectricalCue(FCoopMenuDriverState& D, UGameInstance& Instance);

// Command handlers: each returns true when the command was its own.
bool RunMenuInputCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result);
bool RunReportOrderCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result);
bool RunPanelSpellCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result);
bool RunCampHostCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result);
bool RunUnitTalkMapCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result);
bool RunBeltHudSessionCommands(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line, UGameInstance* Instance, UWorld* World,
	TSharedPtr<SEINetworkPanel>& Screen, TSharedPtr<SEICoopOverlay>& Overlay, FString& Cmd, FString& Rest,
	AEICoopSessionPlayerController* PC, AEIPlayGameMode* Mode, FString& Result);
void Do(FCoopMenuDriverState& D, UEICoopFrontend* Fe, const FString& Line);
}  // namespace EICoopMenuDriver
