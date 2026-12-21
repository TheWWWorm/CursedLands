#pragma once

#include "CoreMinimal.h"
#include "EIFormats_hud.h"
#include "GameFramework/GameModeBase.h"
#include "EIMenuGameMode.generated.h"

class ACameraActor;
class AEIMapActor;
class AEIRainSnow;
class AEIUnit;
class SEICredits;
class SEIGameSetup;
class SEIDataFolder;
class UAudioComponent;
class UEIFigureComponent;
class UTexture2D;

// The main menu (ui/main_menu.gd MainMenu, ui/menu_scene.gd MenuScene;
// EIProto?game=menu): the zonemainmenunew island under the local time's light
// (LightsGipat through the day cycle; the clock runs at the game's rate), seen
// from camera/mainmenu.cam's first key (vertical FOV 39.7175 degrees, widened
// with the window), with the carved signpost (menus.res "unmoco2") animated in
// place of the map's static copy: its "but*" label planes in mainmenu00labels,
// the looping "cidle", a hovered board's uspecial<NN> (stone.wav as the hover
// changes). menus.reg [MainMenu]'s rectangles in the 800 x 600 menu space
// (ei::menu) are the boards; a click plays ok.wav (not Exit) and acts:
//  - New game: Movies\Intro.bik, then a new campaign (EIProto?game=play);
//  - Load game: the quick save, else the zone autosave (no Load screen yet);
//  - Credits: the "Titles" credits (CreditsPanel: config/movie.ini
//    [Titlesfin], the scroll over Titles.bik looping, [Titlesfout]);
//  - Exit: quits. Options and Multiplayer are not ported (counted).
// The island's grass tufts follow the camera (AEIGrass). Its creatures
// (MenuScene.world: the .mob's units) live as in a zone: their AI, logic and
// patrols (AEIPlayGameMode::SpawnUnitIn). The night rain of half the visits
// (MenuScene._setup_weather / _weather_tick: a random bit; -EIMenuRainBit=)
// starts before 7:00 or as the hour turns 0 and stops at 7:00, and before
// 6:00 a try every 100 ms strikes one time in 41 (ei::menu; AEIRainSnow in
// menu mode: thunder alone or the flash and bolts).
// New game opens the Game setup (SEIGameSetup: Normal / Easy, Back, Start
// game; the world greyed behind it); Start game plays the intro and opens the
// campaign at that difficulty (?EIDifficulty=).
// music.reg common MainMenu ("main" without one) plays at -8 dB, paused
// under movies and credits. The first menu of a run plays [Start] (fishtank,
// nival) first; -EINoStartMovies skips them.
// Smoke (-EIPlayLog=<file.json>, the log written beside it as
// <file>-menu.json; -EIPlaySeconds): -EIMenuHover=<NewGame|LoadGame|...> puts
// the pointer on that board at 30 % (a -menu-hover.png at 40 %),
// -EIMenuClick=<board> clicks it at 60 %; a -menu.png at 20 %. With the Game
// setup up, a -menu-setup.png at 70 % and -EIMenuSetup=<normal|easy|back>
// clicks there at 80 %. -EIMenuStrike strikes (not thunder alone) at 50 %
// and takes a -menu-strike.png at 52 % (with -EIHoldBolt the bolt stays).
UCLASS()
class CURSEDLANDSUE_API AEIMenuGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	friend class FEIUiDriver;
	friend class FEICoopOptionsReturnTest;  // CursedLands.Menu.Network.CoopOptionsKeepTheScreen (PAR-5054f9c)
	friend class FEIDataFolderErrorsTest;  // CursedLands.Menu.DataFolder.UnreadableFolderErrors (AUD-fafada2, AUD-79a38b4)
	AEIMenuGameMode();
	// Music-group audio components in any world (a game's track left over too): live ones, or only those playing
	// (a muted test profile stops its voices). Smoke reports (GitHub #162).
	static int32 MusicVoices(bool bPlayingOnly = false);
	// The menu camera for a W x H window: the original's vertical angle at the window's aspect (GH-300), as the boards'
	// hit areas assume, whatever the engine's aspect axis constraint.
	static void SetMenuView(class UCameraComponent& View, int32 W, int32 H);
	static float MenuVerticalFovDegrees();
	virtual void StartPlay() override;
	// What the menu ends of the run that was in force: its difficulty, the rules profile's run and a formula stop.
	// The menu's StartPlay and a guest's way straight to its own base (UEICoopFrontend::BeginAwayBase) run it.
	static void EndRunState();
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	// The Multiplayer screen (UEICoopFrontend, SEINetworkPanel).
	void OpenMultiplayer(bool bChess = false);
	void OpenSetupFromNetwork(TFunction<void()> OnClosed = {});
	bool bMultiplayerBoardBuilt = false;  // MenuMultiplayerBoard: LiA's signpost
	void NetworkScreenClosed();
	void OpenCoopOptions();
	// A click on a board's centre through the signpost's hit test (test drivers).
	bool ClickBoard(const FString& Reg);
	bool IsBusy() const { return bBusy; }
	bool StartupScenePending() const { return bStartupScenePending; }
	// ui/mod_panel.gd, from the corner of the menu.
	void OpenMods();
	void CloseMods();

	// The board (index into ei::menu::Boards) at a viewport point, -1 none.
	int32 BoardAt(float X, float Y) const;
	void RefreshBoardBounds(const APlayerController& Controller, int32 Width, int32 Height);
	// A board pressed (MenuScene.pressed -> MainMenu._on_board).
	void Act(int32 Board);
	// Existing menu dialogs retain keyboard ownership over the wiki shortcut.
	bool WikiMayOpen() const;
	bool MenuFree() const;
	// The stone buttons' sheets, kept for their brushes.
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> StoneRim;
	UPROPERTY(Transient)
	TObjectPtr<class UTexture2D> StoneFace;
 bool GamepadNavigate(FKey Key);
	// Available only during the opt-in native wiki interaction regression.
	TSharedPtr<class SEIOptions> WikiTestOpenOptions();
	// The menu driver's "optionsgroup N": the Options screen, opened if it is not up, at page N (a screenshot of a
	// page in each language, CL-544).
	TSharedPtr<class SEIOptions> DriverOptionsPage(int32 Group);
	// The menu driver's "crashok": OK on the previous session's crash box (a rejoin test cuts the first guest's
	// process, so its profile's next start offers the box before the menu). False when no box is up.
	bool DriverCloseCrashBox();

	// Smoke counters.
	int32 Hovers = 0, Clicks = 0, NotPorted = 0, LabelParts = 0;
	FString Actions, HoverAnim, Track, StartMovies, Result, SetupResult;
	float Hour = 12.0f;
	int32 UnitsPlaced = 0, UnitFailures = 0, RainChanges = 0, StrikeTries = 0, MenuStrikes = 0;
	bool bRainBit = false;

private:
	bool bStartupScenePending = false;
	// main.gd startup_notices: the previous session's crash box comes before the 3D menu, and closing it continues the
	// startup, so a fault in the menu scene cannot recur before the report can be saved (AUD-f02c148).
	void ContinueStartup(const FString& Root, bool bPrepared, FString Error);
	bool OfferPreviousCrash(TFunction<void()> OnClosed);
	bool bSceneStarted = false;  // the environment or the island has been built
	bool bStartPlayEarly = false;  // StartPlay ran for the box; the scene comes after it
	int32 CrashBoxWithScene = -1;  // at the offer: 1 when the 3D scene was already there (smoke field)
	TFunction<void()> CrashBoxClose;  // the shown box's OK, empty once it has closed
	void FinishStartup(const FString& Root, bool bPrepared, FString Error);
	bool PrepareIsland(const FString& Root, bool bRemember, FString& Error);
	bool BuildIsland(const FString& Root, bool bRemember, FString& Error);
	bool LoadIsland(const FString& Root, bool bRemember, FString& Error);
	bool MenuLoading() const;
	void EnterMenu(bool bPlayStartMovies = true);
	void OpenMapLoadError();
	void RestoreMenuInput();
	// Options' OnClosed: the menu is free again, unless the Network screen that opened Options is still up
	// (PAR-5054f9c, network_panel.gd open_coop_settings): it gets its focus back and keeps the menu busy.
	void OptionsClosed();
	void OpenArena();
	TSharedPtr<class SEIArenaEntry> ArenaEntry;
	TArray<TSharedRef<SWidget>> MenuRows;
	void OpenDataFolder(const FString& Initial, const FString& Error, bool bLocked);
	void OpenMenuExtras();
public:
	// DataSwitch: Options > Remake > Game files, the campaign's folder again.
	void OpenGameFiles(const FString& Campaign = FString());
private:
	void SwitchCampaignTo(const FString& Root, const FString& Campaign = FString());
	void PressCampaign(const FString& Id);
	void CampaignSmoke();
	void SaveTransferPressed(bool bSave);
	FString SaveTransferResult;
	void UseDataFolder(const FString& Folder);
	void CloseDataFolder();
	void FinishImport(const FString& Folder, const FString& Campaign);
	TSharedPtr<SWidget> ModsOverlay;
	// The footer and Mods button: the menu's alone; a session's travel keeps viewport widgets.
	TSharedPtr<SWidget> MenuFooter, ModsButton;
	static constexpr float ModsPageBarOpacity = 0.42f;
	void SetBarsOpacity(float Opacity);
	TSharedPtr<class SEIModPanel> ModPanel;
	FString DataCampaign;
	TSharedPtr<SEIDataFolder> DataFolder;
	FString LastFolderError;
	int32 FolderSubmissions = 0;
	FString SwitchRootBefore;  // smoke: the folder open before -EIMenuSwitchReject
	float SwitchSunBefore = -1.0f;  // smoke: the sun before -EIMenuSwitchAccept (AUD-ca96409)
	float MenuSunIntensity() const;
	int32 CampaignSwitchesRefused = 0;  // AUD-9e42c0c
	bool bFolderWasShown = false;
	// AUD-acece53: the loading picture stood over the window when the menu's island began to build (the smoke's
	// menu_island_covered): -1 no island built yet.
	int32 IslandCovered = -1;
	bool bFolderOverrideRejected = false;
	int32 LightingPreview = -1;
	FString LightingPreviewLabel;
	TSharedPtr<class FJsonObject> DlssBefore, DlssPreview, FsrPreview;
	UPROPERTY(Transient)
	TObjectPtr<AEIMapActor> Map;
	UPROPERTY(Transient)
	TObjectPtr<ACameraActor> Camera;
	UPROPERTY(Transient)
	TObjectPtr<AActor> Signpost;
	UPROPERTY(Transient)
	TObjectPtr<UEIFigureComponent> Figure;
	UPROPERTY(Transient)
	TObjectPtr<UAudioComponent> Music;
	UPROPERTY(Transient)
	TObjectPtr<AEIRainSnow> Rain;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> SetupSaveload;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> SetupCampinfo;
	UPROPERTY(Transient)
	TObjectPtr<class UMaterialInterface> DimMaterial;
	bool bDimmed = false;
	TArray<TWeakObjectPtr<AEIUnit>> Units;
	TArray<FVector> UnitStarts;
	TSharedPtr<SEIGameSetup> Setup;
	int32 LastHour = -1;
	ei::weather::Strike LastStrike;
	double NextStrikeTry = 0.0;
	bool bSmokeStruck = false, bSmokeStrikeShot = false, bSetupShot = false, bSetupPressed = false;
	TSharedPtr<SEICredits> Credits;
	std::vector<std::array<float, 4>> Rects;
	std::vector<std::array<float, 4>> ProjectedBoards;
	FIntPoint BoardViewport = FIntPoint::ZeroValue;
	bool bProjectMenuBoards = false;
	int32 Hover = -1, GamepadMenuTarget = -1;
	// PadUI snap targets beside the boards (MainMenu.campaign_pad_targets): the campaign stones and Mods.
	struct FPadStone
	{
		TWeakPtr<SWidget> Widget;
		FSimpleDelegate Press;
		FString Id;
	};
	TArray<FPadStone> PadStones;
	FString PadFocus;  // the focused target's id (PadUI._focus_id)
	// -EIMenuPadPath=down,left,...: D-pad presses spread over 10-55 % of the run, the focus after each (menu_pad_path).
	void PadPathSmoke();
	FString PadPathLog;
	int32 PadPathStep = 0;
	bool bBusy = false;  // a movie or the credits over the menu
	FString PlayLog;
	float PlaySeconds = 10.0f, Elapsed = 0.0f, MusicSeconds = 0.0f;
	bool bMusicPending = false;
	int32 MusicVoicesMax = 0, MusicStarts = 0;  // the most music components at once over the run; theme starts (GitHub #162)
	int32 MusicBusyRestarts = 0;  // GitHub #226: theme restarts under a menu screen (smoke)
	int32 MusicNetSmokeStep = 0;  // -EIPlayMenuNetMusic
	FString NetCancelSound;  // GitHub #226: the Network screen's Esc sound and whether sfx.res has it (smoke)
	bool bNetCancelFound = false;
	// GitHub #226: the multiplayer character screen's turn and New presses, their sounds and whether sfx.res has them.
	bool bNetCharOpened = false;
	FString NetCharTurnSound, NetCharNewSound;
	bool bNetCharTurnFound = false, bNetCharNewFound = false;
	double MusicStartedAt = 0.0;  // FPlatformTime: the theme starts over only once its length has played
	int32 SmokeStep = 0;
	TOptional<FVector2D> SmokePointer;
	bool bSmokeClick = false;
	void StartMusic();
	void SetHover(int32 Board);
	void OpenCredits();
	void OpenSetup();
 TSharedPtr<class SWidget> RulesOverlay;
	// Load game: the Load screen (SEISaveLoad) over the frozen menu frame.
	void OpenLoad();
	TSharedPtr<class SEISaveLoad> LoadScreen;
	TSharedPtr<class SEIMessageBox> LoadBox;
	TSharedPtr<class SBox> LoadTransfer;
	TSharedPtr<class SEIMessageBox> MapLoadErrorBox;
	bool bGodotSavesFound = false;
	void GodotImportPressed();
public:
	void GodotImportFinished(int32 Imported);
private:
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LoadSaveload;
	UPROPERTY(Transient)
	TObjectPtr<UTexture2D> LoadScrollbar;
	// Options: the Options screen (SEIOptions) over the frozen menu frame (EIOptionsFlow.cpp).
	void OpenOptions();
	TSharedPtr<class SEIOptions> OptionsScreen;
	TSharedPtr<class SEIMessageBox> OptionsBox;
	void PrepareArtwork();
	void CloseArtworkPreparation();
	TSharedPtr<SWidget> ArtworkOverlay;
	FString ArtworkCheckedRoot;
	bool bCheckingArtwork = false;
	void StartCampaign(int32 Level);
	// SettingsDialog's backdrop: the world greyed and darkened behind a dialog.
	void SetDim(bool bOn);
	void MenuWeather();
	void MenuStrike(bool bVisible);
	void SettingsAccessSmoke(const FString& Base);
	TSharedPtr<class FJsonObject> SettingsAccessReport;
	void Smoke();
	void WriteLog();
	TArray<FString> IniMovies(const char* Section) const;
};
