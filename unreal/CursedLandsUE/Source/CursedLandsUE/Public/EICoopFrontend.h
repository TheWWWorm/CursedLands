#pragma once
#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Containers/Ticker.h"
#include "Engine/EngineBaseTypes.h"
#include "EIFormats_netmenu.h"
#include "EICoopGuestTypes.h"
#include "EIFieldLog.h"
#include "EICoopFrontend.generated.h"
class SEINetworkPanel;
class SEICoopOverlay;
class FEICoopLan;
class FEICoopDirectory;
class FEICoopUpnp;
class FEICoopInput;
class AEIMenuGameMode;
class AEICoopSessionPlayerController;
struct FEIFrozenFrame;
class UTexture2D;

// One line of the player list: the lobby, the panel and the players screen.
struct FEICoopPlayerLine
{
	FString Name;
	int64 Owner = -1;
	int32 Seat = 0;
};

// What the Multiplayer screen shows and the session's menu-side state. It lives
// on the game instance: hosting and joining replace the world under the screen,
// so the widget, its frozen frame and its fields survive every level change.
UCLASS()
class CURSEDLANDSUE_API UEICoopFrontend : public UGameInstanceSubsystem
{
	GENERATED_BODY()
public:
	static UEICoopFrontend* Get(const UObject* Context);
	friend class FEIVillageChatKeysTest;  // CursedLands.Coop.VillageChatKeys
	friend class FEICoopOptionsReturnTest;  // PAR-5054f9c
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;

	// The signpost's Multiplayer board.
	void OpenFromMenu(AEIMenuGameMode* Menu, bool bChess = false);
	// ArenaOnlineLobby: the arena's Play online, its own two choices on a plain ground.
	bool bChessOnly = false;
	// The menu world began: the previous session is over. A lost connection
	// returns to the screen with the reason (NetworkPanel.status).
	void MenuEntered(AEIMenuGameMode* Menu);
	void CloseScreen();
	bool ScreenUp() const;

	void StartHosting();
	// Why this profile cannot host or join, in the player's language; empty when it can.
	FString SessionRefusal() const;
	bool PrepareServer(UWorld* World, FString& Error);
	void StartGame();
	void Join();
	const FGuid& ResumeKey() const {return GuestResumeKey;}
	void RememberResumeKey(const FGuid& Key);
	void Leave();  // Stop hosting / Disconnect
	void LeaveToMenu();  // In-game: leave the session for the main menu.
	// LMP's separate worlds (UEILmpSubsystem::FAway): leave the host's game for a base of this
	// player's own (hosted here alone, unlisted), or leave that base for the host's game again.
	void BeginAwayBase();
	bool KeepingPrivateBase() const {return AwayStep != EAwayStep::None || bReturningToHost;}
	void BeginRejoin(const FString& HostAddress, const FString& Password);
	bool LocalOnly() const {return bLocalOnly;}
	// Guests' trips to their own base that went straight to its lobby, not through the menu (LDP-7c071dd).
	int32 DirectAwayTrips = 0;

	// The session's worlds report here.
	void LobbyWorldBegan(UWorld* World);
	void GuestWorldBegan(AEICoopSessionPlayerController* Controller);
	// The world lease's phase on either seat (ONE-worldstatus): Loading shows "Loading…", a rollback to the lobby or
	// a failure takes it away (a failure's own text comes with the closed connection).
	void WorldStatus(uint8 Phase);
	// The session's gameplay began on either seat (ONE-gameplay): a guest passes its controller, the host none.
	void GameplayActive(AEICoopSessionPlayerController* Controller);
	void SessionRefused(const FString& Reason);
	// GH-307: refused for its mods, with the host's setup. Back on the screen, when every one of the host's gameplay
	// packages is installed here, a box offers to take the host's setup and restart (EIMods::HostSetupQuestion).
	void ModsRefused(const FString& Reason, const FString& HostMods);
	// The offer's box while it is up (smoke runs answer it).
	TSharedPtr<class SEIMessageBox> HostModsBox() const {return ModsBox;}
	// GH-307: the host's packages this seat connects again to fetch (EICoopModFetch.cpp); empty unless fetching.
	const TArray<FString>& HostFetchKeys() const;
	bool HostFetchStopped() const {return bFetchStop;}
	void HostModsFetchProgress(int32 Package, int32 Count, float Fraction);
	void HostModsFetched(const TArray<FString>& Files, const FString& Folder);
	void HostModsFetchFailed(const FString& Reason);
	void SessionClosed(const FString& Reason);

	bool MenuSession() const {return bHosting || bJoining;}
	bool CampaignOnly() const;
	FString ModeError(ei::netmenu::Page P) const;
	bool IsHosting() const {return bHosting;}
	bool IsJoining() const {return bJoining;}
	bool InGame() const {return bInGame;}
#if WITH_DEV_AUTOMATION_TESTS
	void SetInGameForTest(bool bIn) {bInGame = bIn;}
#endif
	FString PendingCharacter() const;
	FString HostPasswordValue() const {return HostPassword;}

	// Chat: the overlay's line sends here; lines arrive from the session.
	void Say(const FString& Text);
	void ChatReceived(int32 Seat, const FString& Name, const FString& Text);
	// A session notice (a player joined, left, was kicked): session.gd sends it as a "msg", which each seat writes in
	// its field message log (GameHUD.log_msg), apart from the short-lived chat rows that Backspace and newer chat
	// clear (AUD-551d325). Without a field (the lobby) the chat overlay shows it. Both seats run this.
	void Notice(const FString& Text);
	// The chat overlay's notice line only (FieldSeatMessage's fallback: the line is in the field log already; CL-553).
	void OverlayNotice(const FString& Text);
	// The field half: the line on World's message log; false when World has no field.
	static bool FieldNotice(UWorld* World, const FString& Text, const FLinearColor& Color = EIFieldLogColor());
	void ClearChat();
	// The network game's chat keys (the original village keys 0x6034a0, Godot's field, dialog_panel.gd and
	// inventory_panel.gd): Enter opens the chat line, Backspace clears the chat lines. The game view's key handler
	// and the village panels (the conversation, the camp) call this one rule, each in its own key order
	// (Port audit AUD-1b711a0). False when it is no chat key here (not in a network game, the chat or the players
	// screen already open, a repeat).
	static bool ChatKey(const UObject* Context, const FKeyEvent& E);
	bool HandleChatKey(const FKeyEvent& E);
	void OpenCoopSettings();
	FString CurrentGuestZone() const;
	TArray<FEICoopPlayerLine> Players() const;
	int32 ConnectedPlayers() const;

	TSharedPtr<SEINetworkPanel> Screen() const {return Panel;}
	TSharedPtr<SEICoopOverlay> Overlay() const {return OverlayWidget;}

	// The screen's fields (NetworkPanel).
	ei::netmenu::Page Page = ei::netmenu::Page::Modes;
	FString PlayerName = TEXT("Player"), Address, JoinPassword, HostPassword, Status, UpnpText;
	// Joiner: what the host runs, from its session manifest (FEICoopManifest::Lobby); empty until it arrives.
	FString HostLobby;
	// network_panel.gd _connection_text: "The host runs: ..." for a host lobby ("lmp:<base>", "coop"; "" none).
	static FString HostRunsText(const UObject* Context, const FString& Lobby);
	TArray<FString> Book;
	int32 MaxPlayers = ei::netmenu::MaxPlayers, Hero = 0, HostPort = 0;
	// The chosen co-op class as a prototype, kept in the profile ("class=", GameData.hero_class); Hero is its index in
	// the open edition's ClassChoices, found again when the screen opens (AUD-891073e).
	FString SavedHeroClass;
	FString StartSlot;  // "" a new game
	TArray<FString> StartSlots;
	TArray<FString> StartTitles;
	// Internet games (InternetDirectory.settings).
	FString DirectoryUrl, DirectoryAddress;
	bool bDirectoryPublic = false;

	// CoopProgress.bring_slot: "" a class hero, NewHeroSlot a new campaign hero, else a save.
	static const TCHAR* NewHeroSlot;
	FString BringSlot;
	TArray<FString> BringChoices() const;
	FString BringTitle() const;
	FString BringTitleOf(const FString& Slot) const;
	FString BringHint() const;
	bool TakeBring(const UObject* Context, FEICoopGuestBring& Out);
	// GH-316: the heroes the host's save holds for its players, offered once this guest is admitted. The guest answers
	// on the join page: continue one ("offer:<key>"), make a new hero of its class ("new") or bring the hero of one of
	// its saves ("import:<slot>"). Kept across the guest's worlds; cleared with the session.
	TArray<FEICoopHeroOffer> HeroOffers;
	FString HeroPick;
	bool bHeroAnswered = false, bHeroRefused = false;
	void ReceiveHeroOffers(const TArray<FEICoopHeroOffer>& Offers, bool bRefused);
	bool ChoosingHero() const {return bJoining && !HeroOffers.IsEmpty() && !bHeroAnswered;}
	TArray<FString> HeroChoices() const;
	FString HeroTitleOf(const FString& Choice) const;
	FString HeroHint() const;
	bool HeroPickTaken() const;
	void StepHeroPick(int32 Step);
	// Sends the answer (and, for a save's hero, that save) to the host.
	bool AnswerHero(const UObject* Context);
	// CoopProgress._rpc_package: the guest's own save, its progress merged.
	// Saved runs on the game thread once the merged save is written (or could not be).
	void MergeProgress(const UObject* Context, const FEICoopGuestProgress& Package, TFunction<void(bool)> Saved);
	FString MergedSlot;
	int32 MergedCount = 0;
	// The game-thread time the merges took (CL-19: each pickup sends a package), seconds.
	double MergeSecondsMax = 0, MergeSecondsTotal = 0;
	// The longest of each step (CL-222): reading the base save, merging, encoding the save for its writer, and
	// (off the game thread) writing the save and its info.
	double MergeStepSecondsMax[4] = {0, 0, 0, 0};
	// The brought save as the current save format writes it, decoded from its file once a session (CL-222).
	TArray<uint8> MergeBase;
	FString MergeBaseSlot;
	int32 MergeBaseReads = 0;  // file decodes for MergeBase
	TArray<FString> ClassChoices() const;
	FString HeroClass() const;
	// The class arrows: the next or previous class, kept in the profile.
	void StepHeroClass(int32 Step);
	// NetworkPanel.open: Hero from the saved prototype in the open edition's list (the first class without it).
	void ResolveHeroClass();
	FString ClassTitle(const FString& Prototype) const;
	void RefreshStartSaves();
	void SaveProfile() const;
	// The profile file read again (Initialize; tests).
	void LoadProfile();
	void RememberAddress(const FString& Value);
	void RemoveAddress(int32 Index);
	TArray<TPair<FString, FString>> ShareAddresses() const;
	FEICoopLan* Lan() const {return LanDiscovery.Get();}
	FEICoopDirectory* Directory() const {return DirectoryClient.Get();}
	FEICoopUpnp* Upnp() const {return UpnpClient.Get();}
	ei::netmenu::Game HostInfo() const;
	UTexture2D* SaveloadTexture() const {return Saveload;}
	UTexture2D* ScrollbarTexture() const {return Scrollbar;}
	void SetGuestController(AEICoopSessionPlayerController* Controller);

private:
	bool BeginHosting(UWorld* World, FString& Error);
	TSharedPtr<class FLogScopedVerbosityOverride> LoginLog;
	bool Tick(float DeltaSeconds);
	void OfferHostMods();
	void TickHostModsDownload();
	void FetchFromHost();
	void FinishHostMods(const FString& Error);
	FString PendingHostMods;
	FString DownloadingHostMods;  // the host's setup whose missing packages are being obtained
	// GH-307: the catalog's downloads, the host sending the rest, their install; then the setup and a restart.
	enum class EHostMods : uint8 {None, Catalog, Fetch, Install};
	EHostMods HostModsStep = EHostMods::None;
	TArray<FString> FetchKeys, FetchDigests;
	FString FetchFolder, FetchProgress;
	bool bFetchStop = false;
	TSharedPtr<class SEIMessageBox> ModsBox;
	void Attach();
	void NetworkFailure(UWorld* World, class UNetDriver* Driver, ENetworkFailure::Type Kind, const FString& Text);
	void TravelFailure(UWorld* World, ETravelFailure::Type Kind, const FString& Text);
	void EndSessionState();
	FTSTicker::FDelegateHandle Ticker;
	FDelegateHandle NetFailureHandle, TravelFailureHandle;
	TSharedPtr<SEINetworkPanel> Panel;
	TSharedPtr<SEICoopOverlay> OverlayWidget;
	TSharedPtr<FEIFrozenFrame> Frame;
	TSharedPtr<FEICoopLan> LanDiscovery;
	TSharedPtr<FEICoopDirectory> DirectoryClient;
	TSharedPtr<FEICoopUpnp> UpnpClient;
	TSharedPtr<FEICoopInput> Input;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> Saveload;
	UPROPERTY(Transient) TObjectPtr<UTexture2D> Scrollbar;
	TWeakObjectPtr<AEICoopSessionPlayerController> Guest;
	// The menu theme in a hosted or joined session's lobby (GitHub #187): that level has no menu mode to play it,
	// the remake's lobby stays in the main menu (ui/main_menu.gd). Tried once per world; starts over at its end.
	void TickLobbyMusic(UWorld* World);
	TWeakObjectPtr<class UAudioComponent> LobbyMusic;
	TWeakObjectPtr<UWorld> LobbyMusicWorld;
	double LobbyMusicAt = 0.0;
	float LobbyMusicSeconds = 0.0f;
public:
	int32 LobbyMusicStarts = 0;  // smoke report
private:
	FString GuestResumeFile;
	FGuid GuestResumeKey;
	bool bHosting = false, bJoining = false, bInGame = false, bReturnToScreen = false;
	enum class EAwayStep : uint8 {None, LocalBase, Rejoin};
	EAwayStep AwayStep = EAwayStep::None;
	bool bReturningToHost = false;
	FString ReturnFailure;
	void RecoverPrivateBase();
	void StartLocalBase();  // host the base alone, bLocalOnly and bAutoStart; undone when hosting fails
	bool bLocalOnly = false, bAutoStart = false;
	void TickAway();
	float FrameDelay = 0;  // The returned menu's first frames are not drawn yet.
};
