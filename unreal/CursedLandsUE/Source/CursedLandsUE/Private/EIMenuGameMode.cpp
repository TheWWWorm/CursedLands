#include "EIMenuGameMode.h"
#include "EIArtUpscale.h"
#include "EIArenaUi.h"
#include "EIDiagnostics.h"
#include "EIMenuBoard.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"
#include "EIUIFont.h"
#include "EILoadingScreen.h"
#include "EIShaderWarmup.h"
#include "EIArenaEntry.h"
#include "EIPlayerController.h"
#include "EIStoneButton.h"
#include "EICoopFrontend.h"
#include "EINetworkPanel.h"
#include "Styling/CoreStyle.h"
#include "EILmp.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "EIOptions.h"
#include "AudioDevice.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/AudioComponent.h"
#include "Containers/Ticker.h"
#include "Sound/SoundWave.h"
#include "EIMusicSubsystem.h"
#include "UObject/UObjectIterator.h"
#include "Dom/JsonObject.h"
#include "EIAudioSubsystem.h"
#include "EICredits.h"
#include "EICampaignSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EISkyDome.h"
#include "EngineUtils.h"
#include "Components/LightComponent.h"
#include "Engine/DirectionalLight.h"
#include "EIDataFolder.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIFormats_campaignprofile.h"
#include "EIFormats_talk.h"
#include "EIGameMode.h"
#include "EIGameSetup.h"
#include "EIRulesProfiles.h"
#include "EIDataImport.h"
#include "EIFormats_gameimport.h"
#include "EIModDriver.h"
#include "EIModPanel.h"
#include "EIMods.h"
#include "EIRulesProfilesPanel.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/SOverlay.h"
#include "Engine/UserInterfaceSettings.h"
#include "EIGraphicsSettings.h"
#include "Widgets/SViewport.h"
#include "EIGodotImport.h"
#include "EIMessageBox.h"
#include "EIOptionsScreen.h"
#include "EISaveScreens.h"
#include "EIGrass.h"
#include "EILightning.h"
#include "EIMapActor.h"
#include "EIMovieSubsystem.h"
#include "EIGfxDetect.h"
#include "EIPlayGameMode.h"
#include "EIRainSnow.h"
#include "EIRenderLighting.h"
#include "EIDlss.h"
#include "EIScriptSubsystem.h"
#include "EISaveGame.h"
#include "EIText.h"
#include "EIWiki.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIUnrealConvert.h"
#include "EIWindSubsystem.h"
#include "Engine/GameViewportClient.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "Internationalization/Internationalization.h"
#include "Internationalization/Culture.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/DateTime.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"
#include "TimerManager.h"
namespace
{
void KeepCampaignRoot(const FString& Id, const FString& Root);  // below, with CampaignRoots
// MenuScene.MENU_CAM_POS / MENU_CAM_QUAT: mainmenu.cam's pose, for game files without camera/.
const ei::Vec3 MenuCamPos{49.740936f, 35.580876f, 10.341418f};
const ei::Quat MenuCamRot{-0.376496f, 0.517857f, 0.621320f, -0.451716f};  // w x y z
constexpr float MenuVerticalFov = 39.7175f;  // CameraRig.ORIGINAL_FOV
constexpr float MenuHourSeconds = 900.0f * 0.055f;  // CampaignState.HOUR_SECONDS
bool GStartMoviesPlayed = false;  // [Start] plays once a run
// The menu weather's draws (Godot's randi), as the zone weather's.
uint32 MenuRand()
{
	return FMath::Rand32();
}

void MenuLanguage(FString Language)
{
	FParse::Value(FCommandLine::Get(), TEXT("EILang="), Language);
	EIText::SetLanguage(Language.ToLower());
}

FString FolderError(const TCHAR* Message, const FString& File = {})
{
	// Before a valid edition is open the prompt uses the system language. Only the message does: the menu keeps its
	// language (AUD-79a38b4: before, a folder error switched the whole menu to the system language).
	const FString Before = EIText::Language();
	MenuLanguage(FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName());
	const FString Text = EIText::T(Message).Replace(TEXT("%s"), *File);
	EIText::SetLanguage(Before);
	return Text;
}

bool MissingMenuFile(FString& Error, const TCHAR* File)
{
	Error = FolderError(TEXT("Missing or unreadable game data (%s)."), File);
	return false;
}

// The menu's files of a game folder, read from Game: the open folder's check and a candidate's (AUD-8b30d29).
// bMenuModel: the menu's figure unmoco2 reads.
bool MenuFilesReadable(const ei::GameData& Game, bool bMenuModel, FString& Error)
{
	// game_data.gd REQUIRED: the equipment textures too; without them every worn item draws bare (AUD-9380d3c).
	if (!Game.redress) return MissingMenuFile(Error, TEXT("res/redress.res"));
	if (!Game.db || Game.db->table("race_models").empty()) return MissingMenuFile(Error, TEXT("res/database.res"));
	if (Game.text("map.txt").empty()) return MissingMenuFile(Error, TEXT("res/texts.res"));
	const auto Rects = Game.menus ? ei::menu::regRects(ei::reg::parse(Game.menus->read("menus.reg"))) : std::vector<std::array<float, 4>>{};
	if (Rects.empty() || Rects[0][2] <= Rects[0][0] || Rects[0][3] <= Rects[0][1] || !bMenuModel)
	{
		return MissingMenuFile(Error, TEXT("res/menus.res"));
	}
	// A menu-only subset cannot start the campaign. Use the actual terrain
	// and mission-object readers before accepting a folder.
	const auto Start = ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Game.text("map.txt")));
	if (!Start.valid()) return MissingMenuFile(Error, TEXT("res/texts.res"));
	const std::string StartMpr = "maps/" + Start.map + ".mpr", StartMob = "maps/" + Start.mob + ".mob";
	// The start zone passed once in this process, with the same files: every menu open (each return to the menu,
	// each campaign switch) parsed its whole terrain and mob again (load audit LDP).
	const FString MprPath = UTF8_TO_TCHAR(Game.findFile(StartMpr).c_str()), MobPath = UTF8_TO_TCHAR(Game.findFile(StartMob).c_str());
	const FString StartKey = MprPath + TEXT("|") + MobPath + FString::Printf(TEXT("|%lld|%lld|"), IFileManager::Get().FileSize(*MprPath),
		IFileManager::Get().FileSize(*MobPath)) + IFileManager::Get().GetTimeStamp(*MprPath).ToString() + IFileManager::Get().GetTimeStamp(*MobPath).ToString();
	static FString CheckedStartKey;
	if (CheckedStartKey == StartKey) return true;
	const auto StartMap = ei::ResArchive::open(Game.findFile(StartMpr));
	int MissingSectors = 0;
	if (!StartMap || !ei::Terrain::readable(*StartMap, Start.map, &MissingSectors) || MissingSectors != 0) return MissingMenuFile(Error, UTF8_TO_TCHAR(StartMpr.c_str()));
	if (ei::Mob::load(Game.readFile(StartMob)).objects.empty()) return MissingMenuFile(Error, UTF8_TO_TCHAR(StartMob.c_str()));
	CheckedStartKey = StartKey;
	return true;
}

// data_switch.gd checks a candidate before it replaces the open folder. Here the check reads its own copy of the
// archives: opening them in the data subsystem would replace the cache the menu's figures draw from (their models
// are its pointers), so a refused folder leaves the open one untouched (AUD-8b30d29).
bool CandidateReadable(const FString& Root, FString& Error)
{
	if (Root.IsEmpty() || !IFileManager::Get().DirectoryExists(*Root))
	{
		Error = FolderError(TEXT("The folder could not be opened."));
		return false;
	}
	ei::GameData Probe;
	if (!Probe.open(TCHAR_TO_UTF8(*Root))) return MissingMenuFile(Error, TEXT("res/textures.res, res/figures.res"));
	return MenuFilesReadable(Probe, !Probe.model("unmoco2").empty(), Error);
}
}  // namespace

AEIMenuGameMode::AEIMenuGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
	DefaultPawnClass = nullptr;
}

TArray<FString> AEIMenuGameMode::IniMovies(const char* Section) const
{
	TArray<FString> Out;
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	const ei::Bytes B = Data && Data->IsOpen() ? Data->Game().readFile("config/movie.ini") : ei::Bytes();
	for (const std::string& M : ei::credits::iniMovies(std::string(B.begin(), B.end()), Section))
	{
		Out.Add(UTF8_TO_TCHAR(M.c_str()));
	}
	return Out;
}

void AEIMenuGameMode::EndRunState()
{
	// ModStore.detach: back at the menu no campaign's difficulty is in force.
	EISetDifficultyLevel(-1);
	EISetNetworkDifficulty(false);
	EIRulesProfiles::EndRun();
	EIMods::ClearFormulaStop();  // "Return to the main menu and load a valid save."
}

void AEIMenuGameMode::StartPlay()
{
	EndRunState();
	EIModDriver::Start();  // a test's script: a first run has no game open to mount
	const TCHAR* Cmd = FCommandLine::Get();
	FParse::Value(Cmd, TEXT("EIPlayLog="), PlayLog);
	FParse::Value(Cmd, TEXT("EIPlaySeconds="), PlaySeconds);
	// The multiplayer database and merged map.txt end with the session (Session.leave -> LmpMode.exit):
	// the menu checks the single-player data, and a guest's own base enters LMP again from here.
	if (auto* Lmp = UEILmpSubsystem::Get(this); Lmp && Lmp->Active()) Lmp->Leave();
	const FString Root = UEIGameDataSubsystem::DefaultRoot();
	FString Error;
	// The data only (the box's art and translations); no 3D scene yet.
	const bool bPrepared = PrepareIsland(Root, false, Error);
	// main.gd startup_notices: the previous crash first, in the 2D interface alone; its close continues the startup.
	if (GetWorld()->GetGameViewport())
	{
		const bool bOffered = OfferPreviousCrash([Self = TWeakObjectPtr<AEIMenuGameMode>(this), Root, bPrepared, Error]
		{
			if (AEIMenuGameMode* Menu = Self.Get(); Menu && !IsEngineExitRequested() && !Menu->GetWorld()->bIsTearingDown)
				Menu->ContinueStartup(Root, bPrepared, Error);
		});
		if (bOffered)
		{
			bStartPlayEarly = true;
			bBusy = true;
			Super::StartPlay();
			return;
		}
	}
	ContinueStartup(Root, bPrepared, MoveTemp(Error));
}

void AEIMenuGameMode::ContinueStartup(const FString& Root, bool bPrepared, FString Error)
{
	const TCHAR* Cmd = FCommandLine::Get();
	bSceneStarted = true;
	bBusy = false;
	EISpawnEnvironment(GetWorld(), false);
	UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	const bool bMapLoadFailed = !UGameplayStatics::ParseOption(OptionsString, TEXT("EIMapLoadFailed")).IsEmpty();
	if (bPrepared && !bMapLoadFailed && !GStartMoviesPlayed && Movie && GetWorld()->GetGameViewport()
		&& (PlayLog.IsEmpty() || Movie->bSmokeMovies) && !FParse::Param(Cmd, TEXT("EINoStartMovies")))
	{
		const TArray<FString> Start = IniMovies("Start");
		if (!Start.IsEmpty())
		{
			GStartMoviesPlayed = true;
			bStartupScenePending = true;
			bBusy = true;
			if (!bStartPlayEarly) Super::StartPlay();  // after the crash box it has run
			// BeginPlay can run while the engine is still initializing. Start the
			// films on the first frame so that work cannot consume their play time.
			FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateWeakLambda(this, [this, Start, Root](float)
			{
				if (IsEngineExitRequested() || GetWorld()->bIsTearingDown) return false;
				if (UEIMovieSubsystem* Player = UEIMovieSubsystem::Get(this))
				{
					Player->PlayList(Start, [Self = TWeakObjectPtr<AEIMenuGameMode>(this), Root]
					{
						if (AEIMenuGameMode* Menu = Self.Get()) Menu->FinishStartup(Root, true, FString());
					});
				}
				else FinishStartup(Root, true, FString());
				return false;
			}));
			return;
		}
	}
	FinishStartup(Root, bPrepared, MoveTemp(Error));
}

void AEIMenuGameMode::FinishStartup(const FString& Root, bool bPrepared, FString Error)
{
	const bool bAfterFilms = bStartupScenePending;
	UEILoadingScreen* Loading = UEILoadingScreen::Get(this);
	// main.gd startup: the startup image is presented before the menu is created (AUD-acece53). Splash draws its
	// first frame at once (the remake's force_draw), so the island's build runs under it with or without the films.
	if (Loading && (bAfterFilms || (bPrepared && GetWorld()->GetGameViewport()))) Loading->Splash();
	bool bLoaded = bPrepared && BuildIsland(Root, false, Error);
	// An old copy a finished import replaced goes once the new one has opened (nothing has the old
	// one open); when the new one fails, the old copy is taken back and kept.
	if (bLoaded) FEIDataImport::DiscardPending();
	else
	{
		FString Campaign, Retry;
		const FString Old = FEIDataImport::RestorePending(Campaign);
		if (!Old.IsEmpty() && LoadIsland(Old, false, Retry))
		{
			bLoaded = true;
			Error.Reset();
			UEIGameDataSubsystem::RememberRoot(Old);
			if (!Campaign.IsEmpty()) KeepCampaignRoot(Campaign, Old);
		}
	}
	if (bAfterFilms)
	{
		bStartupScenePending = false;
		bBusy = false;
	}
	else if (!bStartPlayEarly) Super::StartPlay();
	const TCHAR* Cmd = FCommandLine::Get();
	if (bLoaded)
	{
		if(auto* RulesData=UEIGameDataSubsystem::Get(this))EIRulesProfiles::Bind(this,RulesData->CampaignId());
		if (Loading) Loading->Splash();
		const bool bMapLoadFailed = !UGameplayStatics::ParseOption(OptionsString, TEXT("EIMapLoadFailed")).IsEmpty();
		OpenMenuExtras();
		EnterMenu(!bMapLoadFailed);
		// The deferred scene did not exist when world startup applied graphics.
		if (bAfterFilms || bStartPlayEarly) EIGraphicsSettings::RefreshWorld(GetWorld());
		if (UEICoopFrontend* Frontend = UEICoopFrontend::Get(this)) Frontend->MenuEntered(this);
		EIGodotImport::MenuEntered(GetWorld());  // the first launch: the player's Godot saves
		if (FParse::Param(Cmd, TEXT("EIGodotImportOpenLoad"))) OpenLoad();  // a test's picture of the Load screen's button
		// The arena's Play online: main.gd open_arena_online, the lobby and nothing else.
		if (!UGameplayStatics::ParseOption(OptionsString, TEXT("EIOpenMultiplayer")).IsEmpty()) OpenMultiplayer(true);
 if(!UGameplayStatics::ParseOption(OptionsString,TEXT("EIRulesProfileMismatch")).IsEmpty()){OpenSetup();const FString ModProblem=EIMods::TakeSaveError();Setup->RulesError=ModProblem.IsEmpty()?EIText::T(TEXT("Choose the matching rules profile before loading this save.")):ModProblem;Setup->RefreshProfile();}
        if(!UGameplayStatics::ParseOption(OptionsString,TEXT("EIScriptIdentityMismatch")).IsEmpty()) {
            OpenLoad();if(LoadBox)LoadBox->Ask(EIText::T(TEXT("Load")),EIText::T(TEXT("This save contains inconsistent character data and could not be loaded.")),false,[](bool){});
        }
		// A load whose save failed to decode after the level changed: back here, the saves untouched.
		if (!UGameplayStatics::ParseOption(OptionsString, TEXT("EISaveUnreadable")).IsEmpty())
		{
			OpenLoad();
			if (LoadBox) LoadBox->Ask(EIText::T(TEXT("Load")), EIText::T(TEXT("The save cannot be read.")), false, [](bool) {});
		}
		if (!UGameplayStatics::ParseOption(OptionsString, TEXT("EISaveCampaignMismatch")).IsEmpty())
			OpenDataFolder(Root, EIText::T(TEXT("This save belongs to a different campaign. Choose the matching game folder.")), false);
		if (bMapLoadFailed) OpenMapLoadError();
	}
	else
	{
		FString Override;
		OpenDataFolder(Root, Error, FParse::Value(Cmd, TEXT("EIRoot="), Override));
	}
	// A deferred build finishes after the engine's PostLoadMap callback has fired.
	if ((bAfterFilms || bStartPlayEarly) && Loading) Loading->End();
}

bool AEIMenuGameMode::LoadIsland(const FString& Root, bool bRemember, FString& Error)
{
	return PrepareIsland(Root, bRemember, Error) && BuildIsland(Root, bRemember, Error);
}

bool AEIMenuGameMode::PrepareIsland(const FString& Root, bool bRemember, FString& Error)
{
	if (Root.IsEmpty() || !IFileManager::Get().DirectoryExists(*Root))
	{
		Error = FolderError(TEXT("The folder could not be opened."));
		return false;
	}
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	FString Detail;
	if (!Data || !Data->EnsureOpen(Root, Detail, bRemember))
	{
		return MissingMenuFile(Error, TEXT("res/textures.res, res/figures.res"));
	}
	ei::GameData& Game = Data->Game();
	if (!MenuFilesReadable(Game, Data->Model(TEXT("unmoco2")) != nullptr, Error)) return false;
	Rects = Game.menus ? ei::menu::regRects(ei::reg::parse(Game.menus->read("menus.reg"))) : std::vector<std::array<float, 4>>{};
	bProjectMenuBoards = Data->CampaignId() == TEXT("lost_in_astral");
	return true;
}

bool AEIMenuGameMode::BuildIsland(const FString& Root, bool bRemember, FString& Error)
{
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	ei::GameData& Game = Data->Game();
	FString Detail;
	const TCHAR* Cmd = FCommandLine::Get();
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	const UEILoadingScreen* Cover = UEILoadingScreen::Get(this);
	IslandCovered = Cover && Cover->IsUp() ? 1 : 0;
	UE_LOG(LogTemp, Display, TEXT("EI menu island build (covered %d)"), IslandCovered);
	Map = GetWorld()->SpawnActor<AEIMapActor>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	// gfx_wind, as in the game (figure.gd sway reads it on the menu's map too): GitHub #173, the menu's trees
	// swayed with Wind in foliage off.
	Map->bWind = !FParse::Param(FCommandLine::Get(), TEXT("EINoWind")) && EIGraphicsSettings::On("gfx_wind");
	Map->bVertexWaves = !FParse::Param(FCommandLine::Get(), TEXT("EINoWind"));  // the original's water waves (GitHub #236)
	Map->bCollision = true;  // the creatures' floors and navmesh
	// MainMenu calls add_map_lights only; setup_zone, with its torch fires, belongs to the game (game.gd).
	Map->bNoTorches = true;
	Map->SkipTemplates.Add(TEXT("unmoco2"));  // the signpost is animated below
	if (!Map->LoadMap(Root, TEXT("zonemainmenunew"), TEXT("zonemainmenunew"), false, false, Detail))
	{
		UE_LOG(LogTemp, Warning, TEXT("EI menu: %s"), *Detail);
		Map->Destroy();
		Map = nullptr;
		return MissingMenuFile(Error, TEXT("maps/zonemainmenunew.mpr"));
	}
	if (Map->SkippedObjects.IsEmpty())
	{
		Map->Destroy();
		Map = nullptr;
		return MissingMenuFile(Error, TEXT("maps/zonemainmenunew.mob"));
	}
	if (bRemember && !UEIGameDataSubsystem::RememberRoot(Root))
	{
		Map->Destroy();
		Map = nullptr;
		Error = FolderError(TEXT("Could not save this path. Check the permissions for your settings folder and try again."));
		return false;
	}
	EIRulesProfiles::Bind(this,Data->CampaignId());
	MenuLanguage(EIUnreal::Wide(Game.language));
	// The world clock is the computer's local time (GetLocalTime); -EIHour= sets it.
	const FDateTime Now = FDateTime::Now();
	Hour = float(Now.GetHour()) + float(Now.GetMinute()) / 60.0f;
	FParse::Value(Cmd, TEXT("EIHour="), Hour);
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->WorldHour = Hour;
	}
	if (UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this))
	{
		Daylight->MenuBorderM = ei::gfx::MenuBorderFog;
		Daylight->Start(TEXT("zonemainmenunew"));  // no map.txt record: the default allod, LightsGipat
	}
	if (UEIWindSubsystem* Wind = UEIWindSubsystem::Get(this))
	{
		Wind->Start(TEXT("zonemainmenunew"), false);
	}
	// gfx_grass round the camera (no pawn: AEIGrass follows the view).
	if (AEIGrass* Grass = GetWorld()->SpawnActor<AEIGrass>(FVector::ZeroVector, FRotator::ZeroRotator, Params))
	{
		Grass->Setup(Map, TEXT("zonemainmenunew"));
	}
	// MenuScene._setup_weather: the night rain's random bit (-EIMenuRainBit=0|1),
	// raining at once before 7:00; the menu sends the rain and strikes.
	int32 Bit = FMath::RandBool() ? 1 : 0;
	FParse::Value(Cmd, TEXT("EIMenuRainBit="), Bit);
	bRainBit = Bit != 0;
	Rain = GetWorld()->SpawnActor<AEIRainSnow>(FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (Rain)
	{
		Rain->Setup(1, false);  // no surface wetness: the menu has no SurfaceWeather
		Rain->SetMenu();
		LastHour = FMath::FloorToInt(Hour);
		if (ei::menu::rainAtStart(Hour, bRainBit))
		{
			Rain->Precipitate(1, 20.0f);
			++RainChanges;
		}
	}
	// MenuScene.world: the .mob's creatures with their AI and patrols.
	for (const FEIUnitSpawn& S : Map->UnitSpawns)
	{
		bool bFailed = false;
		if (AEIUnit* Unit = AEIPlayGameMode::SpawnUnitIn(GetWorld(), S, false, &bFailed))
		{
			Units.Add(Unit);
			UnitStarts.Add(Unit->GetActorLocation());
		}
		UnitFailures += bFailed ? 1 : 0;
	}
	UnitsPlaced = Units.Num();
	// The signpost (menus.res unmoco2) at the map object's place.
	for (const AEIMapActor::FSkippedObject& O : Map->SkippedObjects)
	{
		Signpost = GetWorld()->SpawnActor<AActor>(AActor::StaticClass(), FTransform(O.Rotation, O.Location), Params);
		if (!Signpost)
		{
			break;
		}
		Figure = NewObject<UEIFigureComponent>(Signpost, TEXT("Signpost"));
		Signpost->SetRootComponent(Figure);
		Figure->RegisterComponent();
		Figure->SetWorldLocationAndRotation(O.Location, O.Rotation);
		if (Figure->Setup(O.Template, O.Texture, O.Complexion, O.Parts))
		{
			// The lettering planes ("but*", not the "button*" boards) in mainmenu00labels.
			LabelParts = Figure->SetPartsTexture(TEXT("but"), TEXT("button"), TEXT("mainmenu00labels"));
			bMultiplayerBoardBuilt = EIMenuBoard::Install(Figure, Data);
			Figure->Play(TEXT("cidle"), 1.0f, 0.0f, true);
		}
		break;
	}
	// The camera: camera/mainmenu.cam's first key; looks along its +z, -y up (EI).
	const ei::menu::CamPose Pose = Data && Data->IsOpen() ? ei::menu::camPose(Data->Game().readFile("camera/mainmenu.cam")) : ei::menu::CamPose();
	const ei::Vec3 P = Pose.valid ? Pose.pos : MenuCamPos;
	const ei::Quat Q = Pose.valid ? Pose.rot : MenuCamRot;
	const ei::Vec3 F = ei::rotate(Q, {0.0f, 0.0f, 1.0f}), U = ei::rotate(Q, {0.0f, -1.0f, 0.0f});
	const FRotator View = FRotationMatrix::MakeFromXZ(FVector(F.x, -F.y, F.z), FVector(U.x, -U.y, U.z)).Rotator();
	Camera = GetWorld()->SpawnActor<ACameraActor>(EIUnreal::PosD(P), View, Params);
	if (Camera)
	{
		Camera->GetCameraComponent()->bConstrainAspectRatio = false;
	}
	return true;
}

void AEIMenuGameMode::EnterMenu(bool bPlayStartMovies)
{
	if (!ArenaEntry && GetWorld()->GetGameViewport())
	{
		// MainMenu._layout_campaign_bar's row: Mods and rules ends 6 left of the pole, Trials starts 6 right of it.
		const auto Row = [this](float& S, float& C, FVector2D& V)
		{
			const APlayerController* PC = GetWorld()->GetFirstPlayerController();
			int32 W = 1, H = 1;
			if (PC) PC->GetViewportSize(W, H);
			V = FVector2D(W, H);
			S = FMath::Max(0.75f, FMath::Min(float(W) / 1280.0f, float(H) / 800.0f));
			C = float(W) * 0.5f;
			// MenuScene.pole_center_x, as the rest of the row.
			FVector2D Pole;
			if (PC && Signpost && PC->ProjectWorldLocationToScreen(Signpost->GetActorLocation(), Pole)) C = float(Pole.X);
		};
		ArenaEntry = SNew(SEIArenaEntry).OnOpen(FSimpleDelegate::CreateUObject(this,&AEIMenuGameMode::OpenArena)).Rim(StoneRim).Face(StoneFace)
			.Pixels_Lambda([Row] { float S, C; FVector2D V; Row(S, C, V); return FVector2D(288.0, 64.0) * double(S); })
			.Scale_Lambda([Row] { float S, C; FVector2D V; Row(S, C, V); return S; })
			.Place_Lambda([this, Row] { float S, C; FVector2D V; Row(S, C, V); const float Dpi = MenuFooter.IsValid() && MenuFooter->GetCachedGeometry().Scale > 0.01f ? MenuFooter->GetCachedGeometry().Scale : 1.0f; return FMargin((C + 6.0f * S) / Dpi, (float(V.Y) - 102.0f * S - EIFooter::Height()) / Dpi, 0.0f, 0.0f); });
		ArenaEntry->SetVisibility(EVisibility::Collapsed);
		GetWorld()->GetGameViewport()->AddViewportWidgetContent(ArenaEntry.ToSharedRef(),14);
	}
	const TCHAR* Cmd = FCommandLine::Get();
	// The game's setup (AEIPlayGameMode::StartPlay), which ends in the sampled part. With that part alone a first
	// launch had no r.RayTracing.Culling.UseGroupIds until a game had been played: the engine dropped each figure
	// part under a degree from the traced scene, and the menu's creatures cast one stray part's shadow or none.
	if (EIRayTracedSceneRequested() && !EIPathTracingRequested()) EIApplyRayTracedLighting();
	EIRenderLighting::ApplySavedMode();
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->SetViewTarget(Camera);
	}
	RestoreMenuInput();
	// The first menu of a run: config/movie.ini [Start] (fishtank, nival).
	const TArray<FString> Start = IniMovies("Start");
	StartMovies = FString::Join(Start, TEXT(","));
	UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	if (bPlayStartMovies && !GStartMoviesPlayed && Movie && !FParse::Param(Cmd, TEXT("EINoStartMovies")))
	{
		GStartMoviesPlayed = true;
		bBusy = true;
		TWeakObjectPtr<AEIMenuGameMode> Self(this);
		Movie->PlayList(Start, [Self]
		{
			if (AEIMenuGameMode* M = Self.Get())
			{
				M->bBusy = false;
				M->StartMusic();
			}
		});
	}
	else
	{
		StartMusic();
	}
	EIGfxDetect::AutoStart(GetWorld());
}

void AEIMenuGameMode::OpenArena()
{
	if (bBusy || MenuLoading()) return;
	bBusy = true;
	if (ArenaEntry) ArenaEntry->SetVisibility(EVisibility::Collapsed);
	UEIAudioSubsystem::Ui(this,TEXT("buttons\\menu\\ok.wav"));
	// The player's last Trials mode (AUD-728cf56; AEIArenaGameMode::StartPlay, ei::arena::entryMode).
	UEILoadingScreen::OpenModeLevel(this, TEXT("game=arena"));
}

int32 AEIMenuGameMode::MusicVoices(bool bPlayingOnly)
{
	int32 N = 0;
	for (TObjectIterator<UAudioComponent> It; It; ++It)
	{
		const USoundWave* Wave = Cast<USoundWave>(It->Sound);
		// A muted theme is registered but stopped; a game's track left over has no owner but plays.
		const bool bLive = IsValid(*It) && !It->IsBeingDestroyed() && (It->IsRegistered() || It->IsActive());
		N += bLive && (!bPlayingOnly || It->IsPlaying()) && Wave && Wave->SoundGroup == SOUNDGROUP_Music ? 1 : 0;
	}
	return N;
}

void AEIMenuGameMode::StartMusic()
{
	bMusicPending = MenuLoading();
	if (bMusicPending) return;
	// music.reg common MainMenu ("main" without one), at -8 dB.
	Track = EIMusicTrack(this, "MainMenu", TEXT("main"));
	if (!Music)
	{
		Music = EIPlayTrack(this, Track, FMath::Pow(10.0f, -8.0f / 20.0f), &MusicSeconds);
		MusicStartedAt = FPlatformTime::Seconds();
		++MusicStarts;
	}
	else
	{
		Music->SetPaused(false);
	}
}

namespace
{
// CampaignChoices: each campaign's folder as it was last opened.
FString CampaignRootsFile() { return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("EICampaignRoots.cfg")); }
TMap<FString, FString> CampaignRoots(bool bIncludeRemakeLibrary = true)
{
	TMap<FString, FString> Out;
	TArray<FString> Rows;
	FFileHelper::LoadFileToStringArray(Rows, *CampaignRootsFile());
	for (const FString& Row : Rows)
	{
		FString Id, Root;
		if (Row.Split(TEXT("="), &Id, &Root)) Out.Add(Id, Root);
	}
	if (bIncludeRemakeLibrary)
	{
		for (const TCHAR* Id : {TEXT("cursed_lands"), TEXT("lost_in_astral")})
		{
			if (const FString* Known = Out.Find(Id); Known && !Known->IsEmpty() && IFileManager::Get().DirectoryExists(**Known)) continue;
			const FString Root = UEIGameDataSubsystem::GodotRoot(Id);
			if (!Root.IsEmpty()) Out.Add(Id, Root);
		}
	}
	return Out;
}
void KeepCampaignRoot(const FString& Id, const FString& Root)
{
	TMap<FString, FString> Roots = CampaignRoots(false);
	// Every menu open keeps the open campaign's folder: write only when it changed (load audit LDP).
	if (const FString* Known = Roots.Find(Id); Known && *Known == Root) return;
	Roots.Add(Id, Root);
	FString Text;
	for (const TPair<FString, FString>& Pair : Roots) Text += Pair.Key + TEXT("=") + Pair.Value + TEXT("\n");
	FFileHelper::SaveStringToFile(Text, *CampaignRootsFile(), FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
}

// The campaign's folder as the data-folder screen and the remake's library know it (EIArenaAstralDefault).
FString EIKnownCampaignRoot(const FString& Id) { return CampaignRoots(true).FindRef(Id); }

void AEIMenuGameMode::SwitchCampaignTo(const FString& Root, const FString& Campaign)
{
	// DataSwitch.switch_to: the folder is verified first (a whole game, the campaign asked for), then remembered,
	// then the menu opens on it. A folder that fails, or a choice that cannot be written, leaves the current one in
	// place and the Game files screen asks where the campaign is (Port audit AUD-9e42c0c).
	if (Root.IsEmpty() || bBusy) return;
	FString Error;
	if (!UEIGameDataSubsystem::ProbeRoot(Root, Campaign, Error) || !UEIGameDataSubsystem::RememberRoot(Root))
	{
		UE_LOG(LogTemp, Warning, TEXT("EI campaign switch refused: %s (%s)"), *Root, Error.IsEmpty() ? TEXT("the choice could not be saved") : *Error);
		++CampaignSwitchesRefused;
		OpenGameFiles(Campaign);
		return;
	}
	bBusy = true;
	UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu"));
}

void AEIMenuGameMode::CampaignSmoke()
{
	// -EIMenuCampaign=<id>:<folder>[,<id>:<folder>...]: the campaign's folder known, its button pressed; each menu
	// that opens presses the next entry (LDP-cf62fef: base -> Lost in Astral -> base in one process, timed by the
	// "EI campaign switch" and "EI data open" lines).
	static FString Spec;
	static const bool bOn = FParse::Value(FCommandLine::Get(), TEXT("EIMenuCampaign="), Spec, false);
	static TArray<FString> Steps;
	static int32 Step = 0;
	static int32 PressedIn = -1;
	if (bOn && Steps.IsEmpty()) Spec.ParseIntoArray(Steps, TEXT(","));
	FString Id, Root;
	const int32 Menu = GetWorld() ? GetWorld()->GetUniqueID() : 0;
	if (bOn && Step < Steps.Num() && PressedIn != Menu && Elapsed >= PlaySeconds * 0.4f && Steps[Step].Split(TEXT(":"), &Id, &Root))
	{
		PressedIn = Menu;
		++Step;
		if (!Root.IsEmpty()) KeepCampaignRoot(Id, Root);
		UE_LOG(LogTemp, Display, TEXT("EI campaign switch %d: %s at %.3f s"), Step, *Id, FPlatformTime::Seconds());
		PressCampaign(Id);
	}
}

void AEIMenuGameMode::PressCampaign(const FString& Id)
{
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || Data->CampaignId() == Id) return;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\menu\\ok.wav"));
	const TMap<FString, FString> Roots = CampaignRoots();
	const FString* Root = Roots.Find(Id);
	if (Root && !Root->IsEmpty() && IFileManager::Get().DirectoryExists(**Root))
	{
		SwitchCampaignTo(*Root, Id);
	}
	else
	{
		// Not installed yet: the Game files screen asks where it is.
		OpenGameFiles(Id);
	}
}

void AEIMenuGameMode::OpenGameFiles(const FString& Campaign)
{
	FString Current;
	if (const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this)) Current = Data->CampaignRoot();
	DataCampaign = Campaign;
	OpenDataFolder(Campaign.IsEmpty() ? Current : CampaignRoots().FindRef(Campaign), FString(), false);
	if (DataFolder.IsValid() && !Campaign.IsEmpty()) DataFolder->ChooseCampaign(Campaign);
}

void AEIMenuGameMode::OpenMods()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || ModsOverlay.IsValid() || bBusy) return;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\menu\\ok.wav"));
	// In Slate units: the viewport's DPI scale is applied on top of these sizes.
	FVector2D Size(1920.0, 1080.0);
	Viewport->GetViewportSize(Size);
	const float Dpi = FMath::Max(0.1f, GetDefault<UUserInterfaceSettings>()->GetDPIScaleBasedOnSize(FIntPoint(int32(Size.X), int32(Size.Y))));
	Size /= Dpi;
	// UiScale.dialog at the window's pixels, in Slate units.
	const float K = ei::menu::setupScale(float(Size.X) * Dpi - 32.0f, float(Size.Y) * Dpi - 32.0f) / Dpi;
	bBusy = true;
	SetDim(true);
	SetBarsOpacity(ModsPageBarOpacity);
	TSharedRef<SEIModPanel> Panel = SNew(SEIModPanel, K);
	TWeakObjectPtr<AEIMenuGameMode> Self(this);
	Panel->OnClose = [Self] { if (AEIMenuGameMode* M = Self.Get()) M->CloseMods(); };
	ModPanel = Panel;
	ModsOverlay = SNew(SBorder).Padding(0).BorderImage(FCoreStyle::Get().GetBrush("NoBrush"))
		.OnMouseButtonDown_Lambda([](const FGeometry&, const FPointerEvent&) { return FReply::Handled(); })
		[SNew(SOverlay) + SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
			[SNew(SBox).WidthOverride(FMath::Min(float(Size.X) - 32.0f, 920.0f * K)).MaxDesiredHeight(FMath::Min(float(Size.Y) - 32.0f, 660.0f * K))[Panel]]];
	Viewport->AddViewportWidgetContent(ModsOverlay.ToSharedRef(), 1003);
	FSlateApplication::Get().SetKeyboardFocus(Panel);
}

void AEIMenuGameMode::CloseMods()
{
	if (ModsOverlay.IsValid() && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(ModsOverlay.ToSharedRef());
	ModsOverlay.Reset();
	ModPanel.Reset();
	SetDim(false);
	SetBarsOpacity(1.0f);
	bBusy = false;
}

void AEIMenuGameMode::SetBarsOpacity(float Opacity)
{
	// ModPanel.capture_background: the bars are part of the dim frozen frame behind the page.
	if (MenuFooter.IsValid()) MenuFooter->SetRenderOpacity(Opacity);
	if (ModsButton.IsValid()) ModsButton->SetRenderOpacity(Opacity);
	for (const TSharedRef<SWidget>& Row : MenuRows) Row->SetRenderOpacity(Opacity);
}

void AEIMenuGameMode::OpenMenuExtras()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport)
	{
		return;
	}
	// BuildVersion with its update notice, in the window's corner. MainMenu._on_board hides
	// it and the campaign bars while a screen is over the signpost.
	// The mods page's frozen frame (ModPanel.capture_background) holds them, dim, as they stood.
	TAttribute<EVisibility> FreeVisibility = TAttribute<EVisibility>::CreateLambda([this] { return MenuFree() || ModsOverlay.IsValid() ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed; });
	StoneRim = EIInterfaceTexture(this, "saveload");
	StoneFace = EIInterfaceTexture(this, "campinfo");
	MenuFooter = EIFooter::Make(GetWorld(), true, StoneRim, StoneFace);
	// UpdateNotice.pad_targets: the check button is a snap target of the menu as well.
	if (const TSharedPtr<SWidget> Check = EIFooter::UpdateButton())
		PadStones.Add({Check, FSimpleDelegate::CreateStatic(&EIFooter::PressUpdate), TEXT("check_updates")});
	MenuFooter->SetVisibility(FreeVisibility);
	Viewport->AddViewportWidgetContent(MenuFooter.ToSharedRef(), 40);
	// MainMenu._layout_campaign_bar: ui_scale fits a 1280 x 800 frame, the bars centre on the signpost's pole.
	const auto Layout = [this](float& Scale, float& Centre, FVector2D& View)
	{
		const APlayerController* PC = GetWorld()->GetFirstPlayerController();
		int32 W = 1, H = 1;
		if (PC)
		{
			PC->GetViewportSize(W, H);
		}
		View = FVector2D(W, H);
		Scale = FMath::Max(0.75f, FMath::Min(float(W) / 1280.0f, float(H) / 800.0f));
		Centre = float(W) * 0.5f;
		// MenuScene.pole_center_x: the signpost's pole on the screen.
		FVector2D Pole;
		if (PC && Signpost && PC->ProjectWorldLocationToScreen(Signpost->GetActorLocation(), Pole))
		{
			Centre = float(Pole.X);
		}
	};
	// Pixels to the viewport's Slate units.
	const auto ToSlate = [this](FMargin M)
	{
		// The footer's geometry: a sibling in the same viewport layer.
		const float Dpi = MenuFooter.IsValid() && MenuFooter->GetCachedGeometry().Scale > 0.01f ? MenuFooter->GetCachedGeometry().Scale : 1.0f;
		return FMargin(M.Left / Dpi, M.Top / Dpi, M.Right / Dpi, M.Bottom / Dpi);
	};
	const auto Stone = [&](const FString& Label, TAttribute<bool> Lit, FVector2D StoneUnits, FSimpleDelegate OnClick)
	{
		TSharedRef<SEIStoneButton> B = SNew(SEIStoneButton).Text(Label).Lit(Lit)
			.Pixels_Lambda([Layout, StoneUnits] { float S, C; FVector2D V; Layout(S, C, V); return StoneUnits * double(S); })
			.Scale_Lambda([Layout] { float S, C; FVector2D V; Layout(S, C, V); return S; })
			.OnClicked(OnClick);
		B->SetTextures(StoneRim, StoneFace);
		PadStones.Add({B, OnClick, TEXT("stone ") + Label});
		return B;
	};
	// MainMenu's Mods and rules, a row above the bottom, centred on the pole.
	ModsButton = SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top).Visibility(FreeVisibility)
		.Padding_Lambda([this, Layout, ToSlate]
		{
			// The utility bar centres what it holds: alone (no Trials outside the original campaign) on the pole.
			const UEIGameDataSubsystem* RowData = UEIGameDataSubsystem::Get(this);
			const bool bBeside = RowData && RowData->CampaignId() == UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(ei::campaignprofile::Id::Original)).c_str());
			float S, C; FVector2D V; Layout(S, C, V);
			return ToSlate(FMargin(C - (bBeside ? 288.0f + 6.0f : 144.0f) * S, float(V.Y) - 102.0f * S - EIFooter::Height(), 0.0f, 0.0f));
		})
		[
			SNew(SBox).Tag(TEXT("mod.open"))
			[
				Stone(EIText::T(TEXT("Mods and rules")), false, FVector2D(288.0, 64.0), FSimpleDelegate::CreateWeakLambda(this, [this] { OpenMods(); }))
			]
		];
	Viewport->AddViewportWidgetContent(ModsButton.ToSharedRef(), 41);
	// "F7 · Game wiki" under the row.
	// These rows point back at this mode, so EndPlay takes them out of the viewport.
	MenuRows.Add(SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top).Visibility(FreeVisibility)
		.Padding_Lambda([Layout, ToSlate] { float S, C; FVector2D V; Layout(S, C, V); return ToSlate(FMargin(C - 450.0f * S, float(V.Y) - 30.0f * S - EIFooter::Height(), 0.0f, 0.0f)); })
		[
			SNew(SBox).WidthOverride_Lambda([Layout, ToSlate]() -> FOptionalSize { float S, C; FVector2D V; Layout(S, C, V); return ToSlate(FMargin(900.0f * S, 0.0f, 0.0f, 0.0f)).Left; })
			[
				SNew(STextBlock).Justification(ETextJustify::Center).ColorAndOpacity(FLinearColor(FColor(0xa0, 0xa0, 0xa0)))
				.Font_Lambda([Layout, ToSlate] { float S, C; FVector2D V; Layout(S, C, V); return EIUIFont::Info(FMath::RoundToInt(ToSlate(FMargin(14.0f * S, 0.0f, 0.0f, 0.0f)).Left)); })
				.Text_Lambda([] { return FText::FromString(AEIPlayerController::OptionKeys(TEXT("wiki_context")) + TEXT(" · ") + EIText::T(TEXT("Game wiki"))); })
			]
		]);
	Viewport->AddViewportWidgetContent(MenuRows.Last(), 41);
	// MainMenu's campaign switch at the top: the same two choices as the setup screen.
	if (const UEIGameDataSubsystem* Current = UEIGameDataSubsystem::Get(this); Current && Current->IsOpen())
	{
		KeepCampaignRoot(Current->CampaignId(), Current->CampaignRoot());
		FString Override;
		if (!FParse::Value(FCommandLine::Get(), TEXT("EIRoot="), Override) || FParse::Param(FCommandLine::Get(), TEXT("EIUiMenu")))
		{
			TWeakObjectPtr<const UEIGameDataSubsystem> Data(Current);
			const auto Choice = [&](const TCHAR* Id, const TCHAR* Title)
			{
				const FString Name = Id;
				return Stone(EIText::T(Title).Replace(TEXT(" — "), TEXT("\n")), TAttribute<bool>::CreateLambda([Data, Name] { return Data.IsValid() && Data->CampaignId() == Name; }),
					FVector2D(294.0, 64.0), FSimpleDelegate::CreateWeakLambda(this, [this, Name] { if (!bBusy) PressCampaign(Name); }));
			};
			MenuRows.Add(SNew(SBox).HAlign(HAlign_Left).VAlign(VAlign_Top).Visibility(FreeVisibility)
				.Padding_Lambda([Layout, ToSlate] { float S, C; FVector2D V; Layout(S, C, V); return ToSlate(FMargin(C - 300.0f * S, 16.0f * S, 0.0f, 0.0f)); })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth()[Choice(UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(ei::campaignprofile::Id::Original)).c_str()), TEXT("Main game — Evil Islands"))]
					+ SHorizontalBox::Slot().AutoWidth().Padding(TAttribute<FMargin>::CreateLambda([Layout, ToSlate] { float S, C; FVector2D V; Layout(S, C, V); return ToSlate(FMargin(12.0f * S, 0.0f, 0.0f, 0.0f)); }))[Choice(UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(ei::campaignprofile::Id::Astral)).c_str()), TEXT("Expansion — Lost in Astral"))]
				]);
			Viewport->AddViewportWidgetContent(MenuRows.Last(), 41);
		}
	}
	// CrashReportBox.offer: once, before the menu takes the input (normally already at the startup, before the scene).
	OfferPreviousCrash(nullptr);
}

bool AEIMenuGameMode::OfferPreviousCrash(TFunction<void()> OnClosed)
{
	UEIDiagnostics* Diagnostics = UEIDiagnostics::Get(this);
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	static bool bOffered = false;
	if (!Viewport || !Diagnostics || !Diagnostics->HasPrevious() || bOffered)
	{
		return false;
	}
	bOffered = true;
	CrashBoxWithScene = bSceneStarted ? 1 : 0;
	TSharedRef<TSharedPtr<SWidget>> Shown = MakeShared<TSharedPtr<SWidget>>();
	TWeakObjectPtr<UGameViewportClient> WeakViewport(Viewport);
	const TFunction<void()> Close = [Shown, WeakViewport, OnClosed]
	{
		if (!Shown->IsValid()) return;  // OK after Use basic graphics, or the smoke's close
		if (WeakViewport.IsValid()) WeakViewport->RemoveViewportWidgetContent(Shown->ToSharedRef());
		Shown->Reset();
		if (OnClosed) OnClosed();
	};
	// The player and the menu driver acknowledge the same group. Merely tearing down the viewport does not.
	CrashBoxClose = [Diagnostics, Close]
	{
		Diagnostics->AcknowledgePrevious(UEIDiagnostics::EReport::AllCrashes);
		Close();
	};
	TSharedRef<SWidget> Box = Diagnostics->MakeBox(GetWorld(), true, CrashBoxClose);
	*Shown = Box;
	Viewport->AddViewportWidgetContent(Box, 1500);
	FString SaveDir;
	const bool bSave = FParse::Value(FCommandLine::Get(), TEXT("EICrashSaveDir="), SaveDir);
	if (bSave)
	{
		// Preserve single-session diagnostic exports. The dialog saves all pending sessions in one report.
		Diagnostics->SaveReport(FParse::Param(FCommandLine::Get(), TEXT("EICrashSaveAll")) ?
			UEIDiagnostics::EReport::AllCrashes : UEIDiagnostics::EReport::LatestCrash);
	}
	if (bSave || !PlayLog.IsEmpty())
	{
		// Let unattended startup continue after drawing the box, without simulating an acknowledgement.
		FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([Close, Frames = 0](float) mutable
		{
			if (++Frames < 3) return true;
			Close();
			return false;
		}));
	}
	return true;
}

bool AEIMenuGameMode::DriverCloseCrashBox()
{
	if (!CrashBoxClose) return false;
	// The box's own OK: the same Close a click runs, which continues the startup.
	const TFunction<void()> Close = MoveTemp(CrashBoxClose);
	CrashBoxClose = nullptr;
	Close();
	return true;
}

bool AEIMenuGameMode::MenuLoading() const
{
	const UEILoadingScreen* Loading = UEILoadingScreen::Get(this);
	return EIShaderWarmup::Active() || (Loading && Loading->IsUp());
}

bool AEIMenuGameMode::MenuFree() const
{
	if (MenuLoading()) return false;
	// MainMenu.pad_menu_free: no screen over the signpost.
	return !bBusy && !(Setup.IsValid() && Setup->IsUp()) && !(LoadScreen.IsValid() && LoadScreen->IsUp()) && !(OptionsScreen.IsValid() && OptionsScreen->IsUp())
		&& !ModsOverlay.IsValid() && !EIWiki::Up(GetWorld());
}

void AEIMenuGameMode::PrepareArtwork()
{
	if (ArtworkOverlay)
	{
		const auto Progress = EIArtUpscale::Progress();
		if (!Progress.bRunning && !Progress.Failed) CloseArtworkPreparation();
		return;
	}
	if (!EIArtUpscale::Enabled())
	{
		if (bCheckingArtwork) EIArtUpscale::Cancel();
		bCheckingArtwork = false;
		ArtworkCheckedRoot.Reset();
		return;
	}
	if (!MenuFree() || !FSlateApplication::IsInitialized()) return;
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Viewport || !PC || !Data || !Data->IsOpen()) return;
	const FString Root = Data->CampaignRoot();
	if (ArtworkCheckedRoot != Root)
	{
		if (EIArtUpscale::Progress().bRunning) return;
		ArtworkCheckedRoot = Root;
		TArray<FString> Roots;
		CampaignRoots().GenerateValueArray(Roots);
		TArray<FString> InterfaceArt;
		for (const TCHAR* Category : {TEXT("items"), TEXT("portraits")})
		{
			const FString Directory = EIArenaUi::AssetRoot(Category);
			TArray<FString> Filenames;
			IFileManager::Get().FindFiles(Filenames, *(Directory / TEXT("*.png")), true, false);
			for (const FString& File : Filenames) InterfaceArt.Add(Directory / File);
		}
		bCheckingArtwork = EIArtUpscale::Start(Data->Game(), Roots, InterfaceArt);
	}
	if (!bCheckingArtwork) return;
	// Reading a previous version's index and adopting cached predictions never blocks the menu.
	const auto Status = EIArtUpscale::Progress();
	if (Status.bRunning && !Status.bPreparing) return;
	bCheckingArtwork = false;
	if (!Status.bRunning && !Status.Failed) return;

	bBusy = true;
	TSharedPtr<SButton> Action;
	ArtworkOverlay = SNew(SBorder)
		.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
		.BorderBackgroundColor(FLinearColor(0.f, 0.f, 0.f, 0.78f))
		.HAlign(HAlign_Center).VAlign(VAlign_Center)
		[
			SNew(SBox).WidthOverride(520.f)
			[
				SNew(SBorder).Padding(24.f)
				.BorderImage(FCoreStyle::Get().GetBrush(TEXT("WhiteBrush")))
				.BorderBackgroundColor(FLinearColor(0.055f, 0.045f, 0.035f, 1.f))
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).Font(EIUIFont::Info(26))
						.Text(FText::FromString(EIText::T(TEXT("Preparing sharper artwork"))))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0.f, 16.f)
					[
						SNew(STextBlock).Font(EIUIFont::Info(18)).AutoWrapText(true)
						.Text_Lambda([]
						{
							const auto P = EIArtUpscale::Progress();
							if (!P.bRunning && P.Failed)
								return FText::FromString(EIText::T(TEXT("Artwork preparation could not finish. Completed textures were kept.")));
							return FText::Format(FText::FromString(EIText::T(TEXT("Textures checked {0} / {1}"))), P.Processed, P.Total);
						})
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SProgressBar).Percent_Lambda([]() -> TOptional<float>
						{
							const auto P = EIArtUpscale::Progress();
							if (!P.Total) return {};
							return float(P.Processed) / P.Total;
						})
					]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(0.f, 16.f, 0.f, 0.f)
					[
						SAssignNew(Action, SButton)
						.ContentPadding(FMargin(20.f, 7.f))
						.IsEnabled_Lambda([] { const auto P = EIArtUpscale::Progress(); return !P.bRunning || !P.bStopping; })
						.OnClicked_Lambda([this]
						{
							if (EIArtUpscale::Progress().bRunning) EIArtUpscale::Cancel();
							else CloseArtworkPreparation();
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Font(EIUIFont::Info(17))
							.Text_Lambda([] { return FText::FromString(EIText::T(EIArtUpscale::Progress().bRunning ? TEXT("Cancel") : TEXT("Close"))); })
						]
					]
				]
			]
		];
	Viewport->AddViewportWidgetContent(ArtworkOverlay.ToSharedRef(), 1100);
	FInputModeUIOnly Input;
	Input.SetWidgetToFocus(Action);
	Input.SetLockMouseToViewportBehavior(EIOptions::Get("confine_mouse") ? EMouseLockMode::LockAlways : EMouseLockMode::DoNotLock);
	PC->SetInputMode(Input);
#if !UE_BUILD_SHIPPING
	FString Screenshot;
	if (FParse::Value(FCommandLine::Get(), TEXT("EIArtworkPreparationScreenshot="), Screenshot))
		FScreenshotRequest::RequestScreenshot(Screenshot, true, false);
#endif
}

void AEIMenuGameMode::CloseArtworkPreparation()
{
	if (ArtworkOverlay && GetWorld()->GetGameViewport())
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(ArtworkOverlay.ToSharedRef());
	ArtworkOverlay.Reset();
	bBusy = false;
	RestoreMenuInput();
}

void AEIMenuGameMode::OpenDataFolder(const FString& Initial, const FString& Error, bool bLocked)
{
	bBusy = true;
	bFolderOverrideRejected = bLocked;
	LastFolderError = Error;
	UE_LOG(LogTemp, Warning, TEXT("EI game folder '%s': %s"), *Initial, *Error);
	if (bLocked && FApp::IsUnattended())
	{
		WriteLog();
		FPlatformMisc::RequestExitWithStatus(false, 1);
		return;
	}
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !FSlateApplication::IsInitialized()) return;
	const UEIGameDataSubsystem* OpenData = UEIGameDataSubsystem::Get(this);
	const bool bFromGame = OpenData && OpenData->IsOpen();
	// PAR-92ffecb: with no edition open the screen is all there is, so it speaks the language its errors use
	// (FolderError: the system language, -EILang= over it); the edition's own language follows once its data opens.
	// Before, it was built in English and showed a Russian or German error line under English labels. From the
	// menu of an open edition it keeps that edition's language (AUD-79a38b4).
	if (!bFromGame)
	{
		MenuLanguage(FInternationalization::Get().GetCurrentLanguage()->GetTwoLetterISOLanguageName());
	}
	SAssignNew(DataFolder, SEIDataFolder)
		.InitialFolder(Initial).Locked(bLocked)
		.Campaign(bFromGame ? OpenData->CampaignId() : FString(TEXT("cursed_lands")))
		.CurrentFiles(bFromGame ? OpenData->CampaignRoot() : FString())
		.Roots(CampaignRoots())
		.OnImported_Lambda([this](const FString& Folder, const FString& Campaign)
		{
			GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Folder, Campaign] { FinishImport(Folder, Campaign); }));
		})
		.OnBack(bFromGame ? FSimpleDelegate::CreateWeakLambda(this, [this] { CloseDataFolder(); bBusy = false; RestoreMenuInput(); }) : FSimpleDelegate())
		.OnUse_Lambda([this, bLocked](const FString& Path)
		{
			if (bLocked || !DataFolder.IsValid() || !DataFolder->IsEnabled()) return;
			DataFolder->SetEnabled(false);
			GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this, Path] { UseDataFolder(Path); }));
		})
		.OnQuit_Lambda([this]
		{
			if (APlayerController* PC = GetWorld()->GetFirstPlayerController()) PC->ConsoleCommand(TEXT("quit"));
		});
	DataFolder->SetError(Error);
	Viewport->AddViewportWidgetContent(DataFolder.ToSharedRef(), 100);
	bFolderWasShown = true;
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->bShowMouseCursor = true;
		FInputModeUIOnly Input;
		Input.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		PC->SetInputMode(Input);
	}
	DataFolder->FocusPath();
}

void AEIMenuGameMode::UseDataFolder(const FString& Folder)
{
	if (!DataFolder) return;
	++FolderSubmissions;
	FString Path = Folder.TrimStartAndEnd().TrimQuotes().TrimStartAndEnd();
	if (!Path.IsEmpty())
	{
		Path = FPaths::ConvertRelativePathToFull(Path);
		FPaths::NormalizeDirectoryName(Path);
	}
	FString Error;
	// DataSwitch.switch_to: a folder open now stays open until the new one passes its check (AUD-8b30d29).
	const UEIGameDataSubsystem* Before = UEIGameDataSubsystem::Get(this);
	const bool bOpenNow = Before && Before->IsOpen();
	// DataSwitch.switch_to(path, expected_campaign): the tab the player chose decides.
	const FString Chosen = DataFolder->ChosenCampaign();
	// An unreadable folder has no campaign; LoadIsland reports its real error (AUD-fafada2).
	const std::string FolderCampaign = Chosen.IsEmpty() ? std::string() : ei::gameimport::folderCampaign(std::filesystem::path(*Path));
	if (!FolderCampaign.empty() && FolderCampaign != EIMods::ToUtf8(Chosen))
	{
		Error = EIText::T(TEXT("These files belong to the other game. Select its tab to import them."));
	}
	else if (bOpenNow && !CandidateReadable(Path, Error))
	{
		// Refused before anything of it was opened: the menu goes on over the folder it has.
	}
	else if (bOpenNow && Map)
	{
		// DataSwitch.switch_to reloads the scene once the folder passed: the menu opens again on it, as a campaign
		// switch does (SwitchCampaignTo). Building the island again in this world left the old terrain and dome
		// beside the new ones and scaled the sun from the already scaled one (AUD-ca96409).
		if (!UEIGameDataSubsystem::RememberRoot(Path))
		{
			Error = FolderError(TEXT("Could not save this path. Check the permissions for your settings folder and try again."));
		}
		else
		{
			CloseDataFolder();
			bBusy = true;
			UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EIFolderSwitched=1"));
			return;
		}
	}
	else
	{
		// The first run's chosen folder: its data first (the startup image is read from it), then the startup
		// image over the window while the island builds, as a launch with a known folder (AUD-acece53).
		UEILoadingScreen* Loading = UEILoadingScreen::Get(this);
		const bool bPrepared = PrepareIsland(Path, true, Error);
		if (bPrepared && Loading) Loading->Splash();
		if (!bPrepared || !BuildIsland(Path, true, Error))
		{
			if (Error.IsEmpty()) Error = EIText::T(TEXT("The folder could not be opened."));
		}
		if (Loading && Loading->IsUp()) Loading->End();
	}
	if (!Error.IsEmpty())
	{
		LastFolderError = Error;
		DataFolder->SetError(Error);
		DataFolder->SetEnabled(true);
		DataFolder->FocusPath();
		return;
	}
	CloseDataFolder();
	bBusy = false;
	Elapsed = 0.0f;
	SmokeStep = 0;
	OpenMenuExtras();  // the first-run folder is known now: the footer and the campaign switch
	EnterMenu();
}

void AEIMenuGameMode::FinishImport(const FString& Folder, const FString& Campaign)
{
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this);
	if (!Data || !Data->IsOpen())
	{
		// The first run: nothing of an older copy is in use.
		UseDataFolder(Folder);
		return;
	}
	// DataSwitch.switch_to: only a replaced copy of this same campaign may go, never a folder
	// of the player's; the game starts again so every cache of the old files goes too.
	const FString Replaced = CampaignRoots(false).FindRef(Campaign);
	// The launcher must point at the new copy before the old one may go.
	if (!UEIGameDataSubsystem::RememberRoot(Folder))
	{
		UseDataFolder(Folder);
		return;
	}
	KeepCampaignRoot(Campaign, Folder);
	if (!Replaced.IsEmpty() && Replaced != Folder) FEIDataImport::DiscardLater(Replaced, Campaign);
	bBusy = true;
	EIMods::Restart(true);
}

void AEIMenuGameMode::CloseDataFolder()
{
	if (DataFolder && GetWorld() && GetWorld()->GetGameViewport())
	{
		GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(DataFolder.ToSharedRef());
	}
	DataFolder.Reset();
}

void AEIMenuGameMode::OptionsClosed()
{
	if (const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this); Frontend && Frontend->ScreenUp())
	{
		bBusy = true;  // NetworkScreenClosed frees the menu
		if (FSlateApplication::IsInitialized())
		{
			FSlateApplication::Get().SetKeyboardFocus(Frontend->Screen(), EFocusCause::SetDirectly);
		}
		return;
	}
	bBusy = false;
	RestoreMenuInput();
}

void AEIMenuGameMode::RestoreMenuInput()
{
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->bShowMouseCursor = true;
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EIOptions::Get("confine_mouse") != 0 ? EMouseLockMode::LockAlways : EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(Mode);
		if (FSlateApplication::IsInitialized())
			FSlateApplication::Get().SetAllUserFocusToGameViewport();
	}
}

void AEIMenuGameMode::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (bCheckingArtwork || ArtworkOverlay) EIArtUpscale::Cancel();
	if (ArtworkOverlay)
	{
		if (UGameViewportClient* Viewport = GetWorld()->GetGameViewport())
			Viewport->RemoveViewportWidgetContent(ArtworkOverlay.ToSharedRef());
		ArtworkOverlay.Reset();
	}
	if (Music)
	{
		Music->Stop();
		Music->DestroyComponent();
		Music = nullptr;
	}
	if (UGameViewportClient* MenuViewport = GetWorld()->GetGameViewport())
	{
		if (MapLoadErrorBox.IsValid()) MenuViewport->RemoveViewportWidgetContent(MapLoadErrorBox.ToSharedRef());
		if (MenuFooter.IsValid()) MenuViewport->RemoveViewportWidgetContent(MenuFooter.ToSharedRef());
		if (ModsButton.IsValid()) MenuViewport->RemoveViewportWidgetContent(ModsButton.ToSharedRef());
		if (LoadTransfer.IsValid()) MenuViewport->RemoveViewportWidgetContent(LoadTransfer.ToSharedRef());
		if (LoadBox.IsValid()) MenuViewport->RemoveViewportWidgetContent(LoadBox.ToSharedRef());
		if (LoadScreen.IsValid()) MenuViewport->RemoveViewportWidgetContent(LoadScreen.ToSharedRef());
		for (const TSharedRef<SWidget>& Row : MenuRows) MenuViewport->RemoveViewportWidgetContent(Row);
	}
	LoadTransfer.Reset();
	LoadBox.Reset();
	LoadScreen.Reset();
	MapLoadErrorBox.Reset();
	MenuRows.Reset();
	MenuFooter.Reset();
	ModsButton.Reset();
 if(RulesOverlay&&GetWorld()->GetGameViewport())GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(RulesOverlay.ToSharedRef());
 RulesOverlay.Reset();
	if (ArenaEntry && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(ArenaEntry.ToSharedRef());
	ArenaEntry.Reset();
	CloseDataFolder();
	if (ModsOverlay.IsValid() && GetWorld()->GetGameViewport()) GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(ModsOverlay.ToSharedRef());
	ModsOverlay.Reset();
	ModPanel.Reset();
	Super::EndPlay(EndPlayReason);
}

void AEIMenuGameMode::SetMenuView(UCameraComponent& View, int32 W, int32 H)
{
	if (W <= 0 || H <= 0) return;
	// CameraRig.ORIGINAL_FOV is vertical: the horizontal angle for this window, and the window's own aspect with it.
	// GH-300: the engine's MaintainYFOV reads the FOV as horizontal at the camera's AspectRatio (16:9 by default), so
	// on a 21:9 window the menu showed a taller angle than the boards' hit areas (and the original's) assume.
	const float Aspect = float(W) / float(H);
	const float V = FMath::DegreesToRadians(MenuVerticalFov);
	View.SetAspectRatio(Aspect);
	View.SetFieldOfView(FMath::RadiansToDegrees(2.0f * FMath::Atan(FMath::Tan(V * 0.5f) * Aspect)));
}

float AEIMenuGameMode::MenuVerticalFovDegrees() { return MenuVerticalFov; }

void AEIMenuGameMode::RefreshBoardBounds(const APlayerController& Controller, int32 Width, int32 Height)
{
	const FIntPoint Size(Width, Height);
	if (!bProjectMenuBoards || !Figure || !Camera || Controller.GetViewTarget() != Camera ||
		Width <= 0 || Height <= 0 || BoardViewport == Size) return;
	// The signpost uses a fixed vertical FOV. Project with the menu camera's
	// transform so the first frame cannot cache the previous view's bounds.
	const FTransform View = Camera->GetCameraComponent()->GetComponentTransform();
	const double Focal = 300.0 / FMath::Tan(FMath::DegreesToRadians(MenuVerticalFov * 0.5));
	ProjectedBoards = Rects;
	std::vector<ei::Vec3> Vertices;
	for (size_t I = 0; I < ProjectedBoards.size(); ++I)
	{
		FVector2D Forward;
		float Bottom = 0.f;
		if (!Figure->PartVertices(UTF8_TO_TCHAR(ei::menu::Boards[I].part), Vertices, Forward, Bottom)) continue;
		FBox2D Projected(ForceInit);
		for (const ei::Vec3& Position : Vertices)
		{
			const FVector CameraPoint = View.InverseTransformPositionNoScale(EIUnreal::PosD(Position));
			if (CameraPoint.X <= 0.0) continue;
			const double Scale = Focal / CameraPoint.X;
			Projected += FVector2D(400.0 + CameraPoint.Y * Scale, 300.0 - CameraPoint.Z * Scale);
		}
		if (Projected.bIsValid && Projected.GetArea() > 0.0)
		{
			ProjectedBoards[I] = {float(Projected.Min.X), float(Projected.Min.Y), float(Projected.Max.X), float(Projected.Max.Y)};
		}
	}
	BoardViewport = Size;
}

int32 AEIMenuGameMode::BoardAt(float X, float Y) const
{
	if (MenuLoading()) return -1;
	int32 W = 0, H = 0;
	if (const APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		PC->GetViewportSize(W, H);
	}
	const ei::Vec2 Q = ei::menu::to800(X, Y, float(W), float(H));
	if (!ProjectedBoards.empty()) return ei::menu::closestBoardAt(ProjectedBoards, Q.x, Q.y);
	return ei::menu::boardAt(Rects, Q.x, Q.y);
}

void AEIMenuGameMode::SetHover(int32 Board)
{
	if (Board == Hover)
	{
		return;
	}
	Hover = Board;
	++Hovers;
	UEIAudioSubsystem::Ui(this, TEXT("buttons\\menu\\stone.wav"));  // the hovered board changed
	if (!Figure)
	{
		return;
	}
	// The board's uspecial plays once and holds (its stage 0); off every board, the looping cidle.
	HoverAnim = Board >= 0 ? FString::Printf(TEXT("uspecial%02d"), ei::menu::Boards[size_t(Board)].anim) : FString(TEXT("cidle"));
	Figure->Play(HoverAnim, 1.0f, 0.15f, true);
}

void AEIMenuGameMode::Act(int32 Board)
{
	if (Board < 0 || Board >= int32(ei::menu::Boards.size()) || bBusy || MenuLoading())
	{
		return;
	}
	const FString Action = UTF8_TO_TCHAR(ei::menu::Boards[size_t(Board)].action);
	++Clicks;
	Actions += (Actions.IsEmpty() ? TEXT("") : TEXT(" ")) + Action;
	if (Action != TEXT("exit"))
	{
		UEIAudioSubsystem::Ui(this, TEXT("buttons\\menu\\ok.wav"));
	}
	const FString Level = GetWorld()->GetOutermost()->GetName();
	if (Action == TEXT("new"))
	{
		OpenSetup();  // MainMenu: "new" -> _difficulty.open()
	}
	else if (Action == TEXT("load"))
	{
		OpenLoad();  // MainMenu: "load" -> _load.open() (the Load screen, no slide)
	}
	else if (Action == TEXT("credits"))
	{
		OpenCredits();
	}
	else if (Action == TEXT("options"))
	{
		OpenOptions();  // MainMenu: "options" -> _options.open()
	}
	else if (Action == TEXT("exit"))
	{
		Result = TEXT("exit");
		WriteLog();
		if (PlayLog.IsEmpty())
		{
			FPlatformMisc::RequestExit(false);
		}
	}
	else if (Action == TEXT("multiplayer"))
	{
		OpenMultiplayer();
	}
	else
	{
		++NotPorted;
		Result = Action + TEXT(" (not ported)");
	}
}

void AEIMenuGameMode::OpenMultiplayer(bool bChess)
{
	// MainMenu: "multiplayer" -> _net.open().
	if (UEICoopFrontend* Frontend = UEICoopFrontend::Get(this))
	{
		bBusy = true;
		if (bChess) Frontend->OpenFromMenu(this, true);
		else Frontend->OpenFromMenu(this);
	}
}

bool AEIMenuGameMode::ClickBoard(const FString& Reg)
{
	const APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC) return false;
	int32 W = 0, H = 0;
	PC->GetViewportSize(W, H);
	for (size_t I = 0; I < ei::menu::Boards.size() && I < Rects.size(); ++I)
	{
		if (!Reg.Equals(UTF8_TO_TCHAR(ei::menu::Boards[I].reg), ESearchCase::IgnoreCase)) continue;
		const auto R = ei::menu::windowRect(Rects[I], float(W), float(H));
		const int32 Board = BoardAt((R[0] + R[2]) * 0.5f, (R[1] + R[3]) * 0.5f);
		if (Board < 0) return false;
		Act(Board);
		return true;
	}
	return false;
}

void AEIMenuGameMode::NetworkScreenClosed()
{
	bBusy = false;
}

void AEIMenuGameMode::OpenCoopOptions()
{
	OpenOptions();
	if (OptionsScreen.IsValid()) OptionsScreen->ShowGroup(ei::options::CoopGroup);
}

void AEIMenuGameMode::GodotImportPressed()
{
	TWeakObjectPtr<AEIMenuGameMode> Self(this);
	EIGodotImport::RunAgain(GetWorld(), [Self](const EIGodotImport::FReport& Report)
	{
		AEIMenuGameMode* M = Self.Get();
		if (!M)
		{
			return;
		}
		const FString Text = EIGodotImport::NoticeText(Report);
		if (M->LoadBox) M->LoadBox->Ask(EIText::T(TEXT("Saves from the Godot version")), Text.IsEmpty() ? EIText::T(TEXT("No new saves were found.")) : Text, true, [](bool) {});
		if (Report.Imported > 0 && M->LoadScreen.IsValid()) M->LoadScreen->Reload();
	});
}

void AEIMenuGameMode::GodotImportFinished(int32 Imported)
{
	if (Imported > 0 && LoadScreen.IsValid() && LoadScreen->IsUp())
	{
		LoadScreen->Reload();
	}
}

void AEIMenuGameMode::SaveTransferPressed(bool bSave)
{
	FString Path = TEXT("cursed-lands.eisaves");
	FParse::Value(FCommandLine::Get(), TEXT("EISaveTransfer="), Path);
	if (!FParse::Param(FCommandLine::Get(), TEXT("EISaveTransferNoDialog")) && !EISaveTransfer::ChooseFile(bSave, Path))
	{
		return;
	}
	int32 Count = 0;
	const FString Message = bSave ? EISaveTransfer::ExportToFile(Path) : EISaveTransfer::ImportFromFile(Path, &Count);
	SaveTransferResult = Message;
	if (LoadBox) LoadBox->Ask(EIText::T(TEXT("Load")), Message, true, [](bool) {});
	// SaveTransfer.imported: the new slots show at once.
	if (!bSave && Count > 0 && LoadScreen.IsValid()) LoadScreen->Reload();
}

void AEIMenuGameMode::OpenMapLoadError()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !FSlateApplication::IsInitialized()) return;
	MapLoadErrorBox = SNew(SEIMessageBox);
	MapLoadErrorBox->SetTexture(EIInterfaceTexture(this, "saveload"));
	Viewport->AddViewportWidgetContent(MapLoadErrorBox.ToSharedRef(), 1004);
	bBusy = true;
	MapLoadErrorBox->Ask(EIText::T(TEXT("Load")), EIText::T(TEXT("The region could not be loaded. Check the game data folder.")), true,
		[Self = TWeakObjectPtr<AEIMenuGameMode>(this)](bool)
		{
			if (AEIMenuGameMode* Menu = Self.Get()) Menu->bBusy = false;
		});
}

void AEIMenuGameMode::OpenLoad()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	if (!LoadScreen.IsValid())
	{
		LoadSaveload = EIInterfaceTexture(this, "saveload");
		LoadScrollbar = EIInterfaceTexture(this, "Scrollbar");
		bGodotSavesFound = EIGodotImport::GodotSavesFound();
		LoadScreen = SNew(SEISaveLoad);
		LoadBox = SNew(SEIMessageBox);
		LoadBox->SetTexture(LoadSaveload);
		Viewport->AddViewportWidgetContent(LoadScreen.ToSharedRef(), 1003);
		Viewport->AddViewportWidgetContent(LoadBox.ToSharedRef(), 1004);
		// SaveTransfer: Export saves and Import saves over the Load screen's corner.
		{
			const auto TransferButton = [this](const TCHAR* Text, bool bSave)
			{
				return SNew(SButton).OnClicked_Lambda([this, bSave]() { SaveTransferPressed(bSave); return FReply::Handled(); })
					.Visibility_Lambda([this]() { return LoadScreen.IsValid() && LoadScreen->IsUp() ? EVisibility::Visible : EVisibility::Collapsed; })
					[SNew(STextBlock).Text(FText::FromString(EIText::T(Text))).Font(EIUIFont::Sans(16)).ColorAndOpacity(FLinearColor(FColor(0xe0, 0xe0, 0xe0)))];
			};
			SAssignNew(LoadTransfer, SBox).HAlign(HAlign_Right).VAlign(VAlign_Top).Padding(FMargin(0.0f, 8.0f, 12.0f, 0.0f))
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f)[TransferButton(TEXT("Export saves"), true)]
					+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f)[TransferButton(TEXT("Import saves"), false)]
					+ SHorizontalBox::Slot().AutoWidth().Padding(4.0f)
					[
						// Godot saves found since the first launch's run (EIGodotImport.cpp): only if there are any to look at.
						SNew(SButton).Tag(TEXT("load.godot")).IsEnabled_Lambda([]() { return !EIGodotImport::Busy(); })
						.OnClicked_Lambda([this]() { GodotImportPressed(); return FReply::Handled(); })
						.Visibility_Lambda([this]() { return LoadScreen.IsValid() && LoadScreen->IsUp() && bGodotSavesFound ? EVisibility::Visible : EVisibility::Collapsed; })
						[SNew(STextBlock).Text(FText::FromString(EIText::T(TEXT("Import from the Godot version")))).Font(EIUIFont::Sans(16)).ColorAndOpacity(FLinearColor(FColor(0xe0, 0xe0, 0xe0)))]
					]
				];
			Viewport->AddViewportWidgetContent(LoadTransfer.ToSharedRef(), 1005);
		}
		LoadScreen->Setup(GetWorld(), LoadSaveload, LoadScrollbar, LoadBox);
		TWeakObjectPtr<AEIMenuGameMode> Self(this);
		LoadScreen->OnLoad = [Self](const FString& Slot)
		{
			if (AEIMenuGameMode* M = Self.Get())
			{
				FString Error;
				if (!EISaves::Readable(Slot, &Error))
				{
					if (M->LoadBox) M->LoadBox->Ask(EIText::T(TEXT("Load")), Error, false, [](bool) {});
					return false;
				}
				M->bBusy = true;
				M->Result = TEXT("load ") + Slot;
				M->WriteLog();
				if (UEILoadingScreen* Loading = UEILoadingScreen::Get(M)) Loading->PrepareSave(Slot);
				UGameplayStatics::OpenLevel(M, FName(*M->GetWorld()->GetOutermost()->GetName()), true, FString::Printf(TEXT("game=play?EILoad=%s"), *Slot));
				return true;
			}
			return false;
		};
		LoadScreen->OnClosed = [Self](bool bLoading)
		{
			if (AEIMenuGameMode* M = Self.Get(); M && !bLoading)
			{
				M->bBusy = false;
			}
		};
	}
	// The menu's frame, frozen and greyed behind the screen.
	TSharedPtr<FEIFrozenFrame> Frame = MakeShared<FEIFrozenFrame>();
	FEIFrozenFrame::Request(Frame);
	bBusy = true;
	LoadScreen->Open(false, Frame, false);
}

void AEIMenuGameMode::OpenSetupFromNetwork(TFunction<void()> OnClosed)
{
	// DifficultyPanel.open(false) is also used over Options.
	const bool bWasBusy = bBusy;
	const bool bWasDimmed = bDimmed;
	OpenSetup();
	if (Setup.IsValid())
	{
		const auto RestoreParent = [Self = TWeakObjectPtr<AEIMenuGameMode>(this), bWasBusy, bWasDimmed, OnClosed = MoveTemp(OnClosed)]
		{
			if (AEIMenuGameMode* Menu = Self.Get())
			{
				Menu->SetDim(bWasDimmed);
				Menu->bBusy = bWasBusy;
				if (OnClosed) OnClosed();
			}
		};
		Setup->OnCancel = RestoreParent;
		Setup->OnDone = [RestoreParent](int32 Level)
		{
			EIOptions::Set("difficulty", Level);
			ei::options::Values V = EIOptions::Values();
			EIOptions::Commit(V);
			RestoreParent();
		};
		Setup->Open(false, EIOptions::Get("difficulty"));
	}
}

void AEIMenuGameMode::OpenSetup()
{
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		StartCampaign(0);
		return;
	}
	if (!Setup.IsValid())
	{
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
		{
			const ei::Image Frame = Data->Game().loadImage("saveload");
			SetupSaveload = Frame.valid() ? EIUnreal::MakeTexture(Frame, true, true) : nullptr;
			const ei::Image Face = Data->Game().loadImage("campinfo");
			SetupCampinfo = Face.valid() ? EIUnreal::MakeTexture(Face, true, false) : nullptr;
		}
		Setup = SNew(SEIGameSetup);
		Setup->SetTextures(SetupSaveload, SetupCampinfo);
		Viewport->AddViewportWidgetContent(Setup.ToSharedRef(), 1007);
		TWeakObjectPtr<AEIMenuGameMode> Self(this);
		Setup->OnAccept = [Self](int32 Level)
		{
			if (AEIMenuGameMode* M = Self.Get())
			{
				M->SetDim(false);
				M->SetupResult = FString::Printf(TEXT("start %d"), Level);
				M->StartCampaign(Level);
			}
		};
        Setup->OnProfiles=[Self]{
            auto* M=Self.Get();if(!M||!M->Setup||M->RulesOverlay)return;
            auto* VP=M->GetWorld()->GetGameViewport();if(!VP){M->Setup->bProfilesOpen=false;return;}
            int32 W=1920,H=1080;if(auto* PC=M->GetWorld()->GetFirstPlayerController())PC->GetViewportSize(W,H);
            FVector2D Bounds(W,H);if(auto View=VP->GetGameViewportWidget()){const auto Size=View->GetCachedGeometry().GetLocalSize();if(Size.X>0&&Size.Y>0)Bounds=FVector2D(Size);}
            W=FMath::RoundToInt(Bounds.X);H=FMath::RoundToInt(Bounds.Y);const float K=ei::menu::setupScale(float(W)-32.0f,float(H)-32.0f);
            TSharedRef<SEIRulesProfilesPanel> Panel=SNew(SEIRulesProfilesPanel,M->Setup->Draft,K);
            TSharedRef<SBorder> Overlay=SNew(SBorder).Padding(0).BorderImage(FCoreStyle::Get().GetBrush("NoBrush"))
                .OnMouseButtonDown_Lambda([](const FGeometry&,const FPointerEvent&){return FReply::Handled();})
                [SNew(SOverlay)+SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
                 [SNew(SBox).WidthOverride(FMath::Min(float(W)-32,920*K)).HeightOverride(FMath::Min(float(H)-32,660*K))[Panel]]];
            TWeakPtr<SWidget> WeakOverlay=Overlay;
            auto Close=[Self,WeakOverlay]{if(auto* Menu=Self.Get())if(auto O=WeakOverlay.Pin();O&&Menu->RulesOverlay==O){if(auto* V=Menu->GetWorld()->GetGameViewport())V->RemoveViewportWidgetContent(O.ToSharedRef());
                Menu->RulesOverlay.Reset();Menu->Setup->bProfilesOpen=false;Menu->Setup->RefreshProfile();FSlateApplication::Get().SetKeyboardFocus(Menu->Setup.ToSharedRef());}};
            Panel->OnClose=Close;Panel->OnApply=[Self,Close](const EIRulesProfiles::Rules& Draft){if(auto* Menu=Self.Get();Menu && Menu->Setup.IsValid())Menu->Setup->RulesApplied(Draft);Close();};
            M->RulesOverlay=Overlay;VP->AddViewportWidgetContent(Overlay,1008);Panel->FocusFirst();
        };
	}
	Setup->OnDone = {};
	Setup->OnCancel = [Self = TWeakObjectPtr<AEIMenuGameMode>(this)]
	{
		if (AEIMenuGameMode* M = Self.Get())
		{
			M->SetDim(false);
			M->SetupResult = TEXT("back");
			M->bBusy = false;
		}
	};
	bBusy = true;
	SetDim(true);
	const auto* Data = UEIGameDataSubsystem::Get(this);
	Setup->CampaignTitleKey = Data && Data->CampaignId() == TEXT("lost_in_astral")
		? TEXT("Expansion — Lost in Astral") : TEXT("Main game — Evil Islands");
	Setup->Open();
}

void AEIMenuGameMode::StartCampaign(int32 Level)
{
    // Validate/freeze the whole setup before replacing campaign state or starting a movie.
    if(auto* Data=UEIGameDataSubsystem::Get(this))EIRulesProfiles::Bind(this,Data->CampaignId());
    auto Draft=Setup.IsValid()?Setup->Draft:EIRulesProfiles::PreferenceRules();Draft["difficulty"]=Level;FString RuleError;
    // MainMenu._single: a profile whose mods cannot run stops here, with the reason.
    RuleError=EIMods::ModeError("single_player");
    if(!RuleError.IsEmpty()){if(Setup){Setup->Open();Setup->Draft=Draft;Setup->Level=Level;Setup->RulesError=RuleError;Setup->RefreshProfile();bBusy=true;SetDim(true);}return;}
    // BeginRun writes the draft's global rules to the options (Q-4); the campaign keeps only its difficulty.
    if(!EIRulesProfiles::BeginRun(Draft,RuleError)){bBusy=false;SetDim(false);if(Setup){Setup->Open();Setup->Draft=Draft;Setup->Level=Level;Setup->RulesError=RuleError;Setup->RefreshProfile();bBusy=true;SetDim(true);}return;}
	// MainMenu._single: Intro.bik first, then the campaign starts (zone1) at the chosen difficulty.
	bBusy = true;
	if (Music)
	{
		Music->SetPaused(true);
	}
	Result = FString::Printf(TEXT("new campaign %d"), Level);
	WriteLog();
	const FString LevelName = GetWorld()->GetOutermost()->GetName();
	TWeakObjectPtr<AEIMenuGameMode> Self(this);
	auto Go = [Self, LevelName, Level]
	{
		if (AEIMenuGameMode* M = Self.Get())
		{
			UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(M);
			UEICampaignSubsystem* Campaign = UEICampaignSubsystem::Get(M);
			if (!Data || !Data->IsOpen() || !Campaign || !Campaign->BeginNewCampaign(Data->CampaignId()))
			{
				EIRulesProfiles::EndRun();
				UE_LOG(LogTemp, Error, TEXT("New campaign has no valid selected story context"));
				M->bBusy = false;
				if (M->Music) M->Music->SetPaused(false);
				return;
			}
			// The start zone comes from the campaign's data: black until StartPlay's Begin.
			if (UEILoadingScreen* Loading = UEILoadingScreen::Get(M)) Loading->Prepare(FString(), FString(), ei::loading::Kind::NewZone);
			UGameplayStatics::OpenLevel(M, FName(*LevelName), true, FString::Printf(TEXT("game=play?EIDifficulty=%d"), Level));
		}
	};
	if (UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this))
	{
		// LDP-e42b6a8 (owner, Q-92): the start zone's land atlas is prepared on a worker while the film plays; the
		// world, its scripts and its clock start only when the level opens after it. A skip waits under the cover.
		if (UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(this); Data && Data->IsOpen())
		{
			const auto Start = ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Data->Game().text("map.txt")));
			if (Start.valid()) AEIMapActor::PrefetchStartAtlas(this, UTF8_TO_TCHAR(Start.map.c_str()));
		}
		Movie->PlayList({TEXT("intro")}, Go);
	}
	else
	{
		Go();
	}
}

void AEIMenuGameMode::SetDim(bool bOn)
{
	// Interface800.dim_layer: the shown frame as dot(rgb, (0.125, 0.25, 0.0625))
	// grey (M_EIDim after tonemapping and the border fog, so the sky greys too).
	if (!Camera)
	{
		return;
	}
	if (!DimMaterial)
	{
		DimMaterial = UEIGameDataSubsystem::LoadBase(TEXT("/Game/EI/M_EIDim.M_EIDim"));
	}
	FPostProcessSettings& P = Camera->GetCameraComponent()->PostProcessSettings;
	P.WeightedBlendables.Array.Reset();
	if (bOn && DimMaterial)
	{
		P.WeightedBlendables.Array.Add(FWeightedBlendable(1.0f, DimMaterial));
	}
	Camera->GetCameraComponent()->PostProcessBlendWeight = 1.0f;
	bDimmed = bOn && DimMaterial;
}

void AEIMenuGameMode::MenuWeather()
{
	if (!Rain)
	{
		return;
	}
	// _weather_tick: the whole hour turning 0 starts the rain, 7 stops it.
	const int32 H = FMath::FloorToInt(Hour);
	const int32 Change = ei::menu::rainChange(LastHour, H, bRainBit);
	if (Change >= 0)
	{
		Rain->Precipitate(Change, 20.0f);
		++RainChanges;
	}
	LastHour = H;
	// Lightning: the window active (a smoke run counts as active), a try every 100 ms.
	if (!ei::menu::strikeWindow(Hour, bRainBit) || !(FApp::HasFocus() || !PlayLog.IsEmpty()))
	{
		return;
	}
	const double Now = FPlatformTime::Seconds();
	if (Now <= NextStrikeTry)
	{
		return;
	}
	NextStrikeTry = Now + 0.1;
	++StrikeTries;
	if (ei::menu::strikeTry(MenuRand()))
	{
		MenuStrike(false);
	}
}

void AEIMenuGameMode::MenuStrike(bool bVisible)
{
	ei::weather::Strike S = ei::menu::strike(MenuRand);
	for (int32 I = 0; bVisible && S.thunderOnly && I < 32; ++I)
	{
		S = ei::menu::strike(MenuRand);  // smoke: a strike that shows its bolt
	}
	++Rain->Strikes;
	++MenuStrikes;
	if (bVisible)
	{
		LastStrike = S;  // the smoke strike, logged with its screen place
	}
	Rain->StrikeAt(S, bVisible && FParse::Param(FCommandLine::Get(), TEXT("EIHoldBolt")));
}

void AEIMenuGameMode::OpenCredits()
{
	// MainMenu._credits: CreditsPanel "Titles" over the paused menu music.
	UGameViewportClient* Viewport = GetWorld()->GetGameViewport();
	if (!Viewport || !FSlateApplication::IsInitialized())
	{
		return;
	}
	bBusy = true;
	if (Music)
	{
		Music->SetPaused(true);
	}
	TWeakObjectPtr<AEIMenuGameMode> Self(this);
	UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this);
	auto Scroll = [Self]
	{
		AEIMenuGameMode* M = Self.Get();
		UGameViewportClient* VP = M ? M->GetWorld()->GetGameViewport() : nullptr;
		if (!VP)
		{
			return;
		}
		if (!M->Credits.IsValid())
		{
			M->Credits = SNew(SEICredits);
			VP->AddViewportWidgetContent(M->Credits.ToSharedRef(), 1001);
		}
		EIFillCredits(M, *M->Credits);
		if (!M->PlayLog.IsEmpty())
		{
			FParse::Value(FCommandLine::Get(), TEXT("EIPlayCreditsShot="), M->Credits->ShotAt);
			FParse::Value(FCommandLine::Get(), TEXT("EIPlayCreditsClose="), M->Credits->CloseAt);
			M->Credits->ShotPath = FPaths::GetBaseFilename(M->PlayLog, false) + TEXT("-titles.png");
		}
		UAudioComponent* CreditsMusic = EIPlayTrack(M, EIMusicTrack(M, "Credits"), 1.0f);
		M->Credits->OnClose = [Self, CreditsMusic](bool)
		{
			if (CreditsMusic)
			{
				CreditsMusic->Stop();
				CreditsMusic->DestroyComponent();
			}
			AEIMenuGameMode* M2 = Self.Get();
			if (!M2)
			{
				return;
			}
			UEIMovieSubsystem* Mv = UEIMovieSubsystem::Get(M2);
			auto Back = [Self]
			{
				if (AEIMenuGameMode* M3 = Self.Get())
				{
					M3->bBusy = false;
					M3->StartMusic();
				}
			};
			if (Mv)
			{
				Mv->StopLoop();
				Mv->PlayList(M2->IniMovies("Titlesfout"), Back);
			}
			else
			{
				Back();
			}
		};
		M->Credits->Open();
		if (UEIMovieSubsystem* Mv = UEIMovieSubsystem::Get(M))
		{
			Mv->PlayLoop(TEXT("titles"));
		}
	};
	if (Movie)
	{
		Movie->PlayList(IniMovies("Titlesfin"), Scroll);
	}
	else
	{
		Scroll();
	}
}

void AEIMenuGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (MenuLoading())
	{
		SetHover(-1);
		return;
	}
	PrepareArtwork();
	if (bMusicPending && !bBusy) StartMusic();
	if (!PlayLog.IsEmpty())
	{
		MusicVoicesMax = FMath::Max(MusicVoicesMax, MusicVoices());
		// -EIPlayMenuReload: the menu opens itself again once at 12 s, as a campaign switch or a
		// cancelled network game does (GitHub #162); the reopened menu writes the log.
		static const bool bReload = FParse::Param(FCommandLine::Get(), TEXT("EIPlayMenuReload"));
		if (bReload && !bBusy && UGameplayStatics::ParseOption(OptionsString, TEXT("EIReloaded")).IsEmpty() && GetWorld()->GetRealTimeSeconds() > 12.0)
		{
			bBusy = true;
			UE_LOG(LogTemp, Display, TEXT("EI menu reload: music voices %d"), MusicVoices());
			UGameplayStatics::OpenLevel(this, FName(*GetWorld()->GetOutermost()->GetName()), true, TEXT("game=menu?EIReloaded=1"));
		}
	}
	CampaignSmoke();
	PadPathSmoke();
	EIWiki::Tick(GetWorld());
	if (ArenaEntry)
	{
		// MainMenu: the Trials button is the original campaign's, and leaves with the rest of the row.
		const UEIGameDataSubsystem* EntryData = UEIGameDataSubsystem::Get(this);
		const bool Visible = (MenuFree() || ModsOverlay.IsValid()) && EntryData && EntryData->CampaignId() == UTF8_TO_TCHAR(std::string(ei::campaignprofile::name(ei::campaignprofile::Id::Original)).c_str());
		ArenaEntry->SetVisibility(Visible ? EVisibility::SelfHitTestInvisible : EVisibility::Collapsed);
		if (Visible && MenuFree()) ArenaEntry->SmokeTick();
		ArenaEntry->SetRenderOpacity(ModsOverlay.IsValid() ? ModsPageBarOpacity : 1.0f);
	}
	if (EIWiki::Up(GetWorld())) return;
	// The clock at the game's rate.
	Hour = FMath::Fmod(Hour + DeltaSeconds / MenuHourSeconds, 24.0f);
	if (UEIScriptSubsystem* Script = UEIScriptSubsystem::Get(this))
	{
		Script->WorldHour = Hour;
	}
	MenuWeather();  // under the dialogs and movies too (MenuScene._process)
	APlayerController* PC = GetWorld()->GetFirstPlayerController();
	if (!PC)
	{
		return;
	}
	int32 W = 0, H = 0;
	PC->GetViewportSize(W, H);
	if (Camera) SetMenuView(*Camera->GetCameraComponent(), W, H);
	if (!PlayLog.IsEmpty())
	{
		Elapsed += DeltaSeconds;
		Smoke();
		// -EIPlayMenuNetMusic (GitHub #226): the Network game menu opens at 4 s; at 8 s the theme ends as its track
		// would after 52 s (stopped, its start moved back by its length).
		static const bool bNetMusic = FParse::Param(FCommandLine::Get(), TEXT("EIPlayMenuNetMusic"));
		if (bNetMusic && MusicNetSmokeStep == 0 && Elapsed > 4.0f && !bBusy)
		{
			OpenMultiplayer();
			MusicNetSmokeStep = bBusy ? 1 : 0;
		}
		else if (bNetMusic && MusicNetSmokeStep == 1 && Elapsed > 8.0f && Music)
		{
			Music->Stop();
			MusicStartedAt -= MusicSeconds + 1.0;
			MusicNetSmokeStep = 2;
		}
		else if (bNetMusic && MusicNetSmokeStep == 2 && Elapsed > 10.0f)
		{
			// GitHub #226: the host LMP page (its Character row opens the multiplayer character screen).
			if (const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this); Frontend && Frontend->Screen().IsValid())
			{
				Frontend->Screen()->ShowPage(ei::netmenu::Page::HostLmp);
			}
			MusicNetSmokeStep = 9;
		}
		else if (bNetMusic && MusicNetSmokeStep == 9 && Elapsed > 10.5f)
		{
			if (const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this); Frontend && Frontend->Screen().IsValid())
			{
				Frontend->Screen()->PressTarget(TEXT("row:char"));
			}
			MusicNetSmokeStep = 10;
		}
		else if (bNetMusic && MusicNetSmokeStep == 10 && Elapsed > 11.5f)
		{
			// Its painted arrow and New press, as a pointer would: each plays a sound sfx.res has.
			const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this);
			UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this);
			if (Frontend && Frontend->Screen().IsValid() && Audio && Frontend->Screen()->CharactersOpen())
			{
				bNetCharOpened = true;
				Audio->LastUi.Reset();
				Frontend->Screen()->PressTarget(TEXT("char:turnleft"));
				NetCharTurnSound = Audio->LastUi;
				bNetCharTurnFound = !NetCharTurnSound.IsEmpty() && Audio->Sfx(NetCharTurnSound) != nullptr;
				Audio->LastUi.Reset();
				Frontend->Screen()->PressTarget(TEXT("char:new"));
				NetCharNewSound = Audio->LastUi;
				bNetCharNewFound = !NetCharNewSound.IsEmpty() && Audio->Sfx(NetCharNewSound) != nullptr;
			}
			MusicNetSmokeStep = 11;
		}
		else if (bNetMusic && MusicNetSmokeStep == 11 && Elapsed > 12.0f)
		{
			// Back out of the character screens one Esc a frame, then the Network page's own Esc below.
			const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this);
			if (Frontend && Frontend->Screen().IsValid() && Frontend->Screen()->CharactersOpen() && Elapsed < 14.0f)
			{
				Frontend->Screen()->PressKey(EKeys::Escape);
			}
			else
			{
				// The Network game screen's first page again, for its own Esc.
				if (Frontend && Frontend->Screen().IsValid())
				{
					Frontend->Screen()->ShowPage(ei::netmenu::Page::Modes);
				}
				MusicNetSmokeStep = 12;
			}
		}
		else if (bNetMusic && MusicNetSmokeStep == 12 && Elapsed > 15.0f)
		{
			// GitHub #226: Esc on the Network game screen plays its cancel sound, found in sfx.res.
			if (const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this); Frontend && Frontend->Screen().IsValid())
			{
				Frontend->Screen()->PressKey(EKeys::Escape);
				if (UEIAudioSubsystem* Audio = UEIAudioSubsystem::Get(this))
				{
					NetCancelSound = Audio->LastUi;
					bNetCancelFound = !NetCancelSound.IsEmpty() && Audio->Sfx(NetCancelSound) != nullptr;
				}
			}
			// The menu's own steps wait while the Network game screen is up: report and leave here.
			WriteLog();
			FPlatformMisc::RequestExit(false);
			MusicNetSmokeStep = 3;
		}
	}
	// The menu theme starts over at its end (MenuScene's finished signal), also under the Network game menu, Load,
	// Options and the other screens over the menu (GitHub #226: it stopped after one play there). Not before: a theme
	// the mixer has not started yet, or has no voice for, also reads as stopped, and the menu decoded and queued its
	// 52 s again every frame, about 90 MB a second on the Retroid until the system killed it (records/android-rp5). A
	// paused theme (the credits) stays active, so it is not restarted.
	if (Music && !Music->IsPlaying() && FPlatformTime::Seconds() - MusicStartedAt >= MusicSeconds)
	{
		MusicBusyRestarts += bBusy ? 1 : 0;
		Music->DestroyComponent();
		Music = nullptr;
		StartMusic();
	}
	if (bBusy)
	{
		return;
	}
	RefreshBoardBounds(*PC, W, H);
	float X = 0.0f, Y = 0.0f;
	const bool bPointer = SmokePointer.IsSet() ? (X = float(SmokePointer->X), Y = float(SmokePointer->Y), true) : PC->GetMousePosition(X, Y);
	const bool ArenaHovered = ArenaEntry && ArenaEntry->Button() && ArenaEntry->Button()->IsHovered();
	const int32 Board = bPointer && !ArenaHovered ? BoardAt(X, Y) : -1;
	SetHover(Board);
	if ((PC->WasInputKeyJustPressed(EKeys::LeftMouseButton) || bSmokeClick) && Board >= 0)
	{
		bSmokeClick = false;
		Act(Board);
	}
}

// -EIMenuSettingsAccess: real Slate hits through Options and the dialog stacked over it.
void AEIMenuGameMode::SettingsAccessSmoke(const FString& Base)
{
	const float Steps[] = {0.25f, 0.31f, 0.37f, 0.43f, 0.49f, 0.55f, 0.61f, 0.67f, 0.73f, 0.79f, 0.85f, 0.94f};
	if (SmokeStep >= UE_ARRAY_COUNT(Steps) || Elapsed < PlaySeconds * Steps[SmokeStep]) return;
	if (!SettingsAccessReport) SettingsAccessReport = MakeShared<FJsonObject>();

	const auto Click = [](const FGeometry& Geometry, FVector2D Pixel)
	{
		auto& Slate = FSlateApplication::Get();
		const FVector2D Target = Geometry.LocalToAbsolute(Pixel / Geometry.Scale);
		const FVector2D Previous = Slate.GetCursorPos();
		Slate.SetCursorPos(Target);
		Slate.ProcessMouseMoveEvent(FPointerEvent(0, Target, Previous, TSet<FKey>(), EKeys::Invalid, 0, FModifierKeysState()), true);
		TSet<FKey> Pressed;
		Pressed.Add(EKeys::LeftMouseButton);
		Slate.ProcessMouseButtonDownEvent(nullptr, FPointerEvent(0, Target, Target, Pressed, EKeys::LeftMouseButton, 0, FModifierKeysState()));
		Slate.ProcessMouseButtonUpEvent(FPointerEvent(0, Target, Target, TSet<FKey>(), EKeys::LeftMouseButton, 0, FModifierKeysState()));
	};
	const auto ClickOptions = [&](FVector2f Point)
	{
		if (!OptionsScreen || !OptionsScreen->IsUp()) return;
		const FGeometry Geometry = OptionsScreen->GetCachedGeometry();
		const FVector2f Size = Geometry.GetLocalSize() * Geometry.Scale;
		const auto Frame = ei::talk::fitFrame(Size.X, Size.Y);
		Click(Geometry, FVector2D(Frame.x(Point.X), Frame.y(Point.Y)));
	};
	const auto Shot = [&](const TCHAR* Field, const TCHAR* Suffix)
	{
		const FString Path = Base + Suffix;
		SettingsAccessReport->SetStringField(Field, Path);
		FScreenshotRequest::RequestScreenshot(Path, true, false);
	};
	if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuOptionsDropdown")))
	{
		// A long choice (FPS limit, eight entries) opens a dropdown; a short one (VSync) still steps.
		const auto& R = SettingsAccessReport;
		const ei::options::Option* Fps = ei::options::find("fps_limit");
		const ei::options::Option* Sync = ei::options::find("vsync");
		const auto Value = [&](const char* Name) {return OptionsScreen && OptionsScreen->Values.count(Name) ? OptionsScreen->Values.at(Name) : -1;};
		const auto Report = [&](const TCHAR* Field) {R->SetNumberField(Field, OptionsScreen ? OptionsScreen->DropRow : -2);};
		const auto Pick = [&](int32 Index)
		{
			if (!OptionsScreen || OptionsScreen->DropRow < 0) return;
			const ei::dropdown::Box E = OptionsScreen->DropList().row(Index);
			ClickOptions(FVector2f(E.x + E.w * 0.5f, E.y + E.h * 0.5f));
		};
		switch (SmokeStep++)
		{
		case 0: R->SetBoolField(TEXT("options_board_opened"), ClickBoard(TEXT("options"))); break;
		case 1: if (OptionsScreen && Fps) OptionsScreen->ShowGroup(Fps->group); break;
		case 2:
			R->SetNumberField(TEXT("fps_before"), Value("fps_limit"));
			if (OptionsScreen && Fps && OptionsScreen->Rows.Contains(Fps->row)) R->SetNumberField(TEXT("fps_choices"), OptionsScreen->Rows[Fps->row].Choices.Num());
			if (Fps) ClickOptions(SEIOptions::RowPoint(Fps->row, true));
			Report(TEXT("dropdown_opened"));
			if (OptionsScreen) R->SetNumberField(TEXT("dropdown_shown"), OptionsScreen->DropList().shown);
			Shot(TEXT("dropdown_screenshot"), TEXT("-options-dropdown.png"));
			break;
		case 3:
			Pick(3);
			R->SetNumberField(TEXT("fps_picked"), Value("fps_limit"));
			if (OptionsScreen && Fps && OptionsScreen->Rows.Contains(Fps->row)) R->SetNumberField(TEXT("fps_expected"), OptionsScreen->ChoiceValue(OptionsScreen->Rows[Fps->row], 3));
			Report(TEXT("dropdown_after_pick"));
			break;
		case 4:
			if (Fps) ClickOptions(SEIOptions::RowPoint(Fps->row, true));
			if (OptionsScreen) {OptionsScreen->Key(EKeys::Down);OptionsScreen->Key(EKeys::Enter);}
			R->SetNumberField(TEXT("fps_key_pick"), Value("fps_limit"));
			if (OptionsScreen && Fps && OptionsScreen->Rows.Contains(Fps->row)) R->SetNumberField(TEXT("fps_key_expected"), OptionsScreen->ChoiceValue(OptionsScreen->Rows[Fps->row], 4));
			Report(TEXT("dropdown_after_key"));
			break;
		case 5:
			if (Fps) ClickOptions(SEIOptions::RowPoint(Fps->row, true));
			Report(TEXT("dropdown_reopened"));
			if (OptionsScreen) OptionsScreen->Key(EKeys::Escape);
			Report(TEXT("dropdown_after_escape"));
			R->SetNumberField(TEXT("fps_after_escape"), Value("fps_limit"));
			R->SetBoolField(TEXT("options_up_after_escape"), OptionsScreen && OptionsScreen->IsUp());
			break;
		case 6:
			R->SetNumberField(TEXT("vsync_before"), Value("vsync"));
			if (Sync) ClickOptions(SEIOptions::RowPoint(Sync->row, true));
			R->SetNumberField(TEXT("vsync_after"), Value("vsync"));
			Report(TEXT("dropdown_short"));
			break;
		case 7:
			ClickOptions(FVector2f(ei::options::CancelRect.x + ei::options::CancelRect.w * 0.5f, ei::options::CancelRect.y + ei::options::CancelRect.h * 0.5f));
			break;
		default:
			R->SetNumberField(TEXT("fps_saved"), EIOptions::Get("fps_limit"));
			WriteLog();
			FPlatformMisc::RequestExit(false);
			break;
		}
		return;
	}

	switch (SmokeStep++)
	{
	case 0:
		SettingsAccessReport->SetNumberField(TEXT("confine_before"), EIOptions::Get("confine_mouse"));
		SettingsAccessReport->SetBoolField(TEXT("options_board_opened"), ClickBoard(TEXT("options")));
		break;
	case 1:
		ClickOptions(SEIOptions::GroupPoint(ei::options::RemakeGroup));
		break;
	case 2:
		ClickOptions(SEIOptions::RowPoint(11, false));
		break;
	case 3:
		SettingsAccessReport->SetBoolField(TEXT("setup_painted"), Setup && Setup->IsUp() && Setup->PaintedScale() > 0);
		Shot(TEXT("setup_screenshot"), TEXT("-game-setup-from-options.png"));
		break;
	case 4:
		if (Setup && Setup->IsUp()) Click(Setup->GetCachedGeometry(), FVector2D(Setup->ControlCentre(2)));
		SettingsAccessReport->SetBoolField(TEXT("setup_pointer_back"), Setup && !Setup->IsUp());
		SettingsAccessReport->SetBoolField(TEXT("options_focus_returned"), OptionsScreen && OptionsScreen->IsUp() && OptionsScreen->HasKeyboardFocus() && bBusy);
		break;
	case 5:
		ClickOptions(SEIOptions::GroupPoint(3));
		break;
	case 6:
		if (OptionsScreen && OptionsScreen->Group == 3)
		{
			if (const auto* Row = OptionsScreen->Rows.Find(1); Row && Row->Name == TEXT("confine_mouse"))
			{
				SettingsAccessReport->SetStringField(TEXT("confine_label"), Row->Label);
				SettingsAccessReport->SetStringField(TEXT("confine_help"), Row->Tip);
			}
		}
		Shot(TEXT("game_settings_screenshot"), TEXT("-game-settings.png"));
		break;
	case 7:
		ClickOptions(SEIOptions::RowPoint(1, true));
		if (OptionsScreen) SettingsAccessReport->SetNumberField(TEXT("confine_pending"), OptionsScreen->Values.at("confine_mouse"));
		break;
	case 8:
		SettingsAccessReport->SetNumberField(TEXT("fps_before"), EIOptions::Get("show_fps"));
		ClickOptions(SEIOptions::GroupPoint(ei::options::ScreenGroup));
		break;
	case 9:
		ClickOptions(SEIOptions::RowPoint(9, true));
		if (OptionsScreen) SettingsAccessReport->SetNumberField(TEXT("fps_pending"), OptionsScreen->Values.at("show_fps"));
		SettingsAccessReport->SetNumberField(TEXT("fps_runtime_before_accept"), EIOptions::Get("show_fps"));
		Shot(TEXT("screen_settings_screenshot"), TEXT("-screen-settings.png"));
		break;
	case 10:
		ClickOptions(FVector2f(ei::options::OkRect.x + ei::options::OkRect.w * 0.5f,
			ei::options::OkRect.y + ei::options::OkRect.h * 0.5f));
		break;
	default:
		SettingsAccessReport->SetBoolField(TEXT("options_closed"), OptionsScreen && !OptionsScreen->IsUp() && !bBusy);
		SettingsAccessReport->SetNumberField(TEXT("confine_saved"), EIOptions::Get("confine_mouse"));
		SettingsAccessReport->SetNumberField(TEXT("fps_saved"), EIOptions::Get("show_fps"));
		if (const auto* Viewport = GetWorld()->GetGameViewport())
			SettingsAccessReport->SetBoolField(TEXT("viewport_locked"), Viewport->GetMouseLockMode() == EMouseLockMode::LockAlways);
		WriteLog();
		FPlatformMisc::RequestExit(false);
		break;
	}
}

void AEIMenuGameMode::Smoke()
{
	if (bFolderWasShown && !Map)
	{
		const float Times[] = {0.2f, 0.3f, 0.4f, 0.5f, 1.0f};
		if (SmokeStep >= UE_ARRAY_COUNT(Times) || Elapsed < PlaySeconds * Times[SmokeStep]) return;
		const FString Base = FPaths::GetBaseFilename(PlayLog, false);
		FString Path;
		switch (SmokeStep++)
		{
		case 0: FScreenshotRequest::RequestScreenshot(Base + TEXT("-folder.png"), true, false); break;
		case 1:
			if (DataFolder && FParse::Value(FCommandLine::Get(), TEXT("EIMenuFolderReject="), Path)) DataFolder->SubmitPath(Path);
			break;
		case 2: FScreenshotRequest::RequestScreenshot(Base + TEXT("-folder-error.png"), true, false); break;
		case 3:
			if (DataFolder && FParse::Value(FCommandLine::Get(), TEXT("EIMenuFolderUse="), Path)) DataFolder->SubmitPath(Path);
			break;
		default: WriteLog(); FPlatformMisc::RequestExit(false); break;
		}
		return;
	}
	// AUD-ca96409: from the working menu, the Game files screen is given a good folder; the menu that follows reports.
	if (FString Accept; Map && FParse::Value(FCommandLine::Get(), TEXT("EIMenuSwitchAccept="), Accept))
	{
		static FString RootBefore;
		static float SunBefore = -1.0f;
		const float Times[] = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
		if (SmokeStep >= UE_ARRAY_COUNT(Times) || Elapsed < PlaySeconds * Times[SmokeStep]) return;
		if (!UGameplayStatics::ParseOption(OptionsString, TEXT("EIFolderSwitched")).IsEmpty())
		{
			if (SmokeStep++ < 2) return;  // the reopened menu settles
			SwitchRootBefore = RootBefore;
			SwitchSunBefore = SunBefore;
			WriteLog();
			FPlatformMisc::RequestExit(false);
			return;
		}
		switch (SmokeStep++)
		{
		case 0:
			if (const UEIGameDataSubsystem* Open = UEIGameDataSubsystem::Get(this)) RootBefore = Open->CampaignRoot();
			SunBefore = MenuSunIntensity();
			OpenGameFiles(FString());
			break;
		case 1: if (DataFolder) DataFolder->SubmitPath(Accept); break;
		case 2: case 3: break;
		default:  // still this world: the folder was built in place
			SwitchRootBefore = RootBefore;
			SwitchSunBefore = SunBefore;
			WriteLog();
			FPlatformMisc::RequestExit(false);
			break;
		}
		return;
	}
	// AUD-8b30d29: from the working menu, the Game files screen is given a refused folder, then Back.
	if (FString Reject; Map && FParse::Value(FCommandLine::Get(), TEXT("EIMenuSwitchReject="), Reject))
	{
		const float Times[] = {0.2f, 0.4f, 0.6f, 0.8f, 1.0f};
		if (SmokeStep >= UE_ARRAY_COUNT(Times) || Elapsed < PlaySeconds * Times[SmokeStep]) return;
		switch (SmokeStep++)
		{
		case 0:
			if (const UEIGameDataSubsystem* Open = UEIGameDataSubsystem::Get(this)) SwitchRootBefore = Open->CampaignRoot();
			OpenGameFiles(FString());
			break;
		case 1: if (DataFolder) DataFolder->SubmitPath(Reject); break;
		case 2: if (DataFolder) { CloseDataFolder(); bBusy = false; RestoreMenuInput(); } break;
		case 3: break;
		default: WriteLog(); FPlatformMisc::RequestExit(false); break;
		}
		return;
	}
	if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuSettingsAccess")) || FParse::Param(FCommandLine::Get(), TEXT("EIMenuOptionsDropdown")))
	{
		SettingsAccessSmoke(FPaths::GetBaseFilename(PlayLog, false));
		return;
	}
	auto BoardNamed = [](const FString& Name)
	{
		for (int32 I = 0; I < int32(ei::menu::Boards.size()); ++I)
		{
			if (Name.Equals(UTF8_TO_TCHAR(ei::menu::Boards[size_t(I)].reg), ESearchCase::IgnoreCase))
			{
				return I;
			}
		}
		return -1;
	};
	auto Centre = [this](int32 B)
	{
		int32 W = 0, H = 0;
		GetWorld()->GetFirstPlayerController()->GetViewportSize(W, H);
		const auto& R = Rects[size_t(B)];
		FVector2D Point((R[0] + R[2]) * 0.5f, (R[1] + R[3]) * 0.5f);
		FString Spec, PointX, PointY;
		if (FParse::Value(FCommandLine::Get(), TEXT("EIMenuPoint800="), Spec, false) &&
			Spec.Split(TEXT(","), &PointX, &PointY) && PointX.IsNumeric() && PointY.IsNumeric())
		{
			Point = FVector2D(FCString::Atof(*PointX), FCString::Atof(*PointY));
		}
		const float K = float(H) / 600.0f;
		return FVector2D(float(W) * 0.5f + (Point.X - 400.0f) * K, Point.Y * K);
	};
	const FString Base = FPaths::GetBaseFilename(PlayLog, false);
	FString HoverName, ClickName;
	FParse::Value(FCommandLine::Get(), TEXT("EIMenuHover="), HoverName);
	FParse::Value(FCommandLine::Get(), TEXT("EIMenuClick="), ClickName);
	// -EIMenuStrike: a strike with its bolt at 50 %, its shot at 52 %.
	if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuStrike")) && Rain)
	{
		if (!bSmokeStruck && Elapsed >= PlaySeconds * 0.5f)
		{
			bSmokeStruck = true;
			MenuStrike(true);
		}
		else if (bSmokeStruck && !bSmokeStrikeShot && Elapsed >= PlaySeconds * 0.52f)
		{
			bSmokeStrikeShot = true;
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-menu-strike.png"), true, false);
		}
	}
	// The Options screen: its shot at 70 %, its ✓ at 80 % (-EIMenuOptionsOk).
	if (OptionsScreen.IsValid() && OptionsScreen->IsUp())
	{
		if (!bSetupShot && Elapsed >= PlaySeconds * 0.7f)
		{
			bSetupShot = true;
			int32 Wanted = 0;
			if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuSharperArt")))
			{
				OptionsScreen->ClickAt(SEIOptions::GroupPoint(ei::options::ScreenGroup), false);
				OptionsScreen->HoverAt(SEIOptions::RowPoint(ei::options::find("sharper_art")->row, false));
			}
			if (FParse::Value(FCommandLine::Get(), TEXT("EIMenuEnemyBars="), Wanted))
			{
				// The Interface tab; enemy_hp_bars is its first row.
				OptionsScreen->ClickAt(SEIOptions::GroupPoint(ei::options::InterfaceGroup), false);
				for (int32 I = 0; I < 3 && OptionsScreen->Values["enemy_hp_bars"] != Wanted; ++I)
					OptionsScreen->ClickAt(SEIOptions::RowPoint(0, true), false);
				OptionsScreen->HoverAt(SEIOptions::RowPoint(0, false));
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuDirectOptions")))
			{
				// The first- and third-person rows where they stand now: the two fields of view on Camera; one mouse
				// sensitivity and one pair of inverts on Controls, whose followers are the direct view's own keys.
				OptionsScreen->ClickAt(SEIOptions::GroupPoint(ei::options::CameraGroup), false);
				for (const char* Name : {"direct_fov_first", "direct_fov_third"})
				{
					OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::find(Name)->row, false), false);
					OptionsScreen->Key(EKeys::Right);
				}
				OptionsScreen->ClickAt(SEIOptions::GroupPoint(2), false);
				OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::find("power_mouse")->row, false), false);
				OptionsScreen->Key(EKeys::Right);
				// The inverts are check boxes, which Right leaves alone (it steps sliders and lists): a click on the box.
				for (const char* Name : {"camera_reverse_x", "camera_reverse_y"})
					OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::find(Name)->row, true), false);
				OptionsScreen->HoverAt(SEIOptions::RowPoint(0, false));
			}
			if (FParse::Value(FCommandLine::Get(), TEXT("EIMenuLightingMode="), Wanted))
			{
				// The renderer's selector stands on the advanced graphics page.
				const int32 Row = ei::options::find("lighting_mode")->row;
				OptionsScreen->ShowGroup(ei::options::find("lighting_mode")->group);
				for (int32 I = 0; I < 4 && OptionsScreen->Values["lighting_mode"] != Wanted; ++I)
					OptionsScreen->ClickAt(SEIOptions::RowPoint(Row, true), false);
				OptionsScreen->HoverAt(SEIOptions::RowPoint(Row, false));
				LightingPreview = EIRenderLighting::EffectiveMode();
				if (const auto* R = OptionsScreen->Rows.Find(Row)) LightingPreviewLabel = OptionsScreen->SwitchText(*R);
			}
			if (FParse::Value(FCommandLine::Get(), TEXT("EIMenuDlssQuality="), Wanted))
			{
				DlssBefore=MakeShared<FJsonObject>();EIDlss::Fields(*DlssBefore);
				OptionsScreen->ClickAt(SEIOptions::GroupPoint(ei::options::ScreenGroup), false);
				// "Anti-aliasing and upscaling" chooses the method; the row under it is the method's quality: the render scale
				// without an upscaler, DLSS's modes with it. Ray Reconstruction stands on the path tracing page.
				const auto Describe=[this](const TSharedPtr<FJsonObject>& Out,int32 RowIndex,const TCHAR* Prefix)
				{
					if(const auto* Row=OptionsScreen->Rows.Find(RowIndex))
					{
						Out->SetStringField(FString(Prefix)+TEXT("name"),Row->Name);
						Out->SetStringField(FString(Prefix)+TEXT("label"),Row->Label);
						Out->SetStringField(FString(Prefix)+TEXT("help"),Row->Tip);
						Out->SetStringField(FString(Prefix)+TEXT("choice"),OptionsScreen->SwitchText(*Row));
						Out->SetStringField(FString(Prefix)+TEXT("choices"),FString::Join(Row->Choices,TEXT(" | ")));
						Out->SetBoolField(FString(Prefix)+TEXT("changeable"),Row->bApplied);
					}
				};
				int32 Scale=0;if(FParse::Value(FCommandLine::Get(),TEXT("EIMenuDlssScale="),Scale))
				{
					for(int32 I=0;I<8 && (OptionsScreen->Values["rtx_upscaling"]!=0 || OptionsScreen->Values["fsr_upscaling"]!=0);++I) OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::MethodRow,true),false);
					for(int32 I=0;I<8 && OptionsScreen->Values["render_scale"]!=Scale;++I) OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::QualityRow,true),false);
				}
				for(int32 I=0;I<8 && (OptionsScreen->Values["rtx_upscaling"]!=0)!=(Wanted!=0);++I)
					OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::MethodRow,true),false);
				for(int32 I=0;I<5 && Wanted!=0 && OptionsScreen->Values["rtx_upscaling"]!=0 && OptionsScreen->Values["rtx_upscaling"]!=Wanted;++I)
					OptionsScreen->ClickAt(SEIOptions::RowPoint(ei::options::QualityRow,true),false);
				const TSharedPtr<FJsonObject> Rows=MakeShared<FJsonObject>();
				Describe(Rows,ei::options::MethodRow,TEXT("method_"));
				Describe(Rows,ei::options::QualityRow,TEXT("sr_"));
				const int32 ReconstructionRow=ei::options::find("pt_ray_reconstruction")->row;
				OptionsScreen->ShowGroup(ei::options::find("pt_ray_reconstruction")->group);
				int32 Reconstruction=0;FParse::Value(FCommandLine::Get(),TEXT("EIMenuDlssRR="),Reconstruction);
				for (int32 I = 0; I < 3 && OptionsScreen->Values["pt_ray_reconstruction"] != Reconstruction; ++I)
					OptionsScreen->ClickAt(SEIOptions::RowPoint(ReconstructionRow,true),false);
				OptionsScreen->HoverAt(SEIOptions::RowPoint(ReconstructionRow,false));
				DlssPreview=MakeShared<FJsonObject>();EIDlss::Fields(*DlssPreview);
				for(const auto& Field:Rows->Values)DlssPreview->SetField(Field.Key,Field.Value);
				Describe(DlssPreview,ReconstructionRow,TEXT("rr_"));
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("EIMenuFsrPage")))
			{
				// FSR on the Display tab: the method row, the quality row under it and the frame generation row.
				OptionsScreen->ClickAt(SEIOptions::GroupPoint(ei::options::ScreenGroup), false);
				const struct { const char* Option; const TCHAR* Switch; int32 Row; const TCHAR* Shown; } FsrRows[] = {
					{"fsr_upscaling", TEXT("EIMenuFsrUpscaling="), ei::options::MethodRow, TEXT("aa_upscaling")},
					{"fsr_quality", TEXT("EIMenuFsrQuality="), ei::options::QualityRow, TEXT("fsr_quality")},
					{"fsr_frame_generation", TEXT("EIMenuFsrFrames="), ei::options::FramesRow, TEXT("frame_generation")}};
				FsrPreview = MakeShared<FJsonObject>();
				FsrPreview->SetNumberField(TEXT("group"), OptionsScreen->Group);
				for (const auto& FsrRow : FsrRows)
				{
					const auto Stands = [this, &FsrRow]() { const auto* Found = OptionsScreen->Rows.Find(FsrRow.Row); return Found && Found->Name == FsrRow.Shown; };
					if (FParse::Value(FCommandLine::Get(), FsrRow.Switch, Wanted))
						for (int32 I = 0; I < 8 && Stands() && OptionsScreen->Values[FsrRow.Option] != Wanted; ++I) OptionsScreen->ClickAt(SEIOptions::RowPoint(FsrRow.Row, true), false);
					if (const auto* Found = OptionsScreen->Rows.Find(FsrRow.Row); Found && Stands())
					{
						const FString Prefix = FString(UTF8_TO_TCHAR(FsrRow.Option)) + TEXT("_");
						FsrPreview->SetStringField(Prefix + TEXT("label"), Found->Label);
						FsrPreview->SetStringField(Prefix + TEXT("help"), Found->Tip);
						FsrPreview->SetStringField(Prefix + TEXT("choice"), OptionsScreen->SwitchText(*Found));
						FsrPreview->SetStringField(Prefix + TEXT("choices"), FString::Join(Found->Choices, TEXT(" | ")));
						FsrPreview->SetBoolField(Prefix + TEXT("changeable"), Found->bApplied);
					}
				}
				OptionsScreen->HoverAt(SEIOptions::RowPoint(ei::options::FramesRow, false));
			}
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-menu-options.png"), true, false);
		}
		if (!bSetupPressed && Elapsed >= PlaySeconds * 0.8f && FParse::Param(FCommandLine::Get(), TEXT("EIMenuOptionsOk")))
		{
			bSetupPressed = true;
			OptionsScreen->ClickAt(FVector2f(250.0f, 550.0f), false);
			if (FsrPreview && OptionsBox.IsValid() && OptionsBox->IsUp())
				FScreenshotRequest::RequestScreenshot(Base + TEXT("-frame-generation-notice.png"), true, false);
		}
		else if (!bSetupPressed && Elapsed >= PlaySeconds * 0.8f && (FParse::Param(FCommandLine::Get(), TEXT("EIMenuLightingCancel")) || FParse::Param(FCommandLine::Get(), TEXT("EIMenuDlssCancel"))))
		{
			bSetupPressed = true;
			OptionsScreen->ClickAt(FVector2f(550.0f, 550.0f), false);
			if (OptionsBox && OptionsBox->IsUp()) OptionsBox->Answer(false);
		}
	}
	// The Load screen: its shot at 70 %, -EIMenuLoadPick double clicks the newest row at 80 %.
	if (LoadScreen.IsValid() && LoadScreen->IsUp())
	{
		if (!bSetupShot && Elapsed >= PlaySeconds * 0.7f)
		{
			bSetupShot = true;
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-menu-load.png"), true, false);
		}
		if (!bSetupPressed && Elapsed >= PlaySeconds * 0.8f && FParse::Param(FCommandLine::Get(), TEXT("EIMenuLoadPick")))
		{
			bSetupPressed = true;
			LoadScreen->ClickAt(SEISaveLoad::RowCentre(0), true);
		}
	}
	// The Game setup: its shot at 70 %, -EIMenuSetup=<normal|easy|back> clicked at 80 %.
	if (Setup.IsValid() && Setup->IsUp())
	{
		if (!bSetupShot && Elapsed >= PlaySeconds * 0.7f)
		{
			bSetupShot = true;
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-menu-setup.png"), true, false);
		}
		FString Choice;
		if (!bSetupPressed && Elapsed >= PlaySeconds * 0.8f && FParse::Value(FCommandLine::Get(), TEXT("EIMenuSetup="), Choice))
		{
			bSetupPressed = true;
			// Through the hit test at the control's centre, as a click there.
			if (Choice.Equals(TEXT("easy"), ESearchCase::IgnoreCase))
			{
				Setup->Press(Setup->HitAt(Setup->ControlCentre(1)));
			}
			const int32 Last = Choice.Equals(TEXT("back"), ESearchCase::IgnoreCase) ? 2 : 3;
			Setup->Press(Setup->HitAt(Setup->ControlCentre(Last)));
		}
	}
	if (const UEICoopFrontend* Frontend = UEICoopFrontend::Get(this); Frontend && (Frontend->ScreenUp() || Frontend->MenuSession())) return;
	const float Steps[5] = {0.2f, 0.3f, 0.4f, 0.6f, 1.0f};
	if (SmokeStep >= 5 || Elapsed < PlaySeconds * Steps[SmokeStep] || (bBusy && SmokeStep < 4))
	{
		return;
	}
	switch (SmokeStep)
	{
	case 0:
		FScreenshotRequest::RequestScreenshot(Base + TEXT("-menu.png"), true, false);
		break;
	case 1:
		if (const int32 B = BoardNamed(HoverName); B >= 0 && size_t(B) < Rects.size())
		{
			SmokePointer = Centre(B);
		}
		break;
	case 2:
		if (!HoverName.IsEmpty())
		{
			FScreenshotRequest::RequestScreenshot(Base + TEXT("-menu-hover.png"), true, false);
		}
		break;
	case 3:
		if (const int32 B = BoardNamed(ClickName); B >= 0 && size_t(B) < Rects.size())
		{
			SmokePointer = Centre(B);
			bSmokeClick = true;
		}
		break;
	default:
		WriteLog();
		FPlatformMisc::RequestExit(false);
		break;
	}
	++SmokeStep;
}

float AEIMenuGameMode::MenuSunIntensity() const
{
	const UEIDaylightSubsystem* Daylight = UEIDaylightSubsystem::Get(this);
	const ADirectionalLight* Sun = Daylight ? Daylight->GetSun() : nullptr;
	return Sun && Sun->GetLightComponent() ? Sun->GetLightComponent()->Intensity : -1.0f;
}

void AEIMenuGameMode::WriteLog()
{
	if (PlayLog.IsEmpty())
	{
		return;
	}
	TSharedRef<FJsonObject> J = MakeShared<FJsonObject>();
	EIRenderLighting::Fields(*J);
	if (const UEILoadingScreen* Loading = UEILoadingScreen::Get(this)) Loading->Fields(*J);
	if (const UEIDiagnostics* Diagnostics = UEIDiagnostics::Get(this)) Diagnostics->Fields(*J);
	J->SetStringField(TEXT("footer_version"), EIFooter::Version());
	J->SetStringField(TEXT("footer_available"), EIFooter::AvailableVersion());
	J->SetNumberField(TEXT("crash_box_with_scene"), CrashBoxWithScene);  // -1: not offered; 0: before the 3D menu
	if (const UEIGameDataSubsystem* CampaignData = UEIGameDataSubsystem::Get(this)) J->SetStringField(TEXT("menu_campaign"), CampaignData->CampaignId());
	J->SetStringField(TEXT("save_transfer"), SaveTransferResult);
	if(DlssBefore) J->SetObjectField(TEXT("dlss_before"),DlssBefore);
	if(DlssPreview) J->SetObjectField(TEXT("dlss_preview"),DlssPreview);
	if (FsrPreview)
	{
		J->SetObjectField(TEXT("fsr_preview"), FsrPreview);
		if (OptionsBox.IsValid() && OptionsBox->IsUp())
		{
			J->SetStringField(TEXT("options_notice_title"), FString::Join(OptionsBox->TitleLines, TEXT(" ")));
			J->SetStringField(TEXT("options_notice_message"), FString::Join(OptionsBox->MessageLines, TEXT(" ")));
		}
	}
	if (SettingsAccessReport) J->SetObjectField(TEXT("settings_access"), SettingsAccessReport);
	J->SetNumberField(TEXT("lighting_preview_mode"), LightingPreview);
	J->SetStringField(TEXT("lighting_preview_label"), LightingPreviewLabel);
	if (OptionsScreen.IsValid())
	{
		J->SetNumberField(TEXT("options_group"), OptionsScreen->Group);
		J->SetStringField(TEXT("options_title"), OptionsScreen->Title(OptionsScreen->Group));
		if (OptionsScreen->Group == ei::options::ScreenGroup && FParse::Param(FCommandLine::Get(), TEXT("EIMenuSharperArt")))
		{
			if (const auto* Row = OptionsScreen->Rows.Find(ei::options::find("sharper_art")->row))
			{
				J->SetStringField(TEXT("sharper_art_label"), Row->Label);
				J->SetStringField(TEXT("sharper_art_help"), Row->Tip);
				J->SetStringField(TEXT("sharper_art_choices"), FString::Join(Row->Choices, TEXT(" | ")));
			}
		}
		FString Labels;
		for (int32 R = 0; R < ei::options::Rows; ++R)
		{
			if (const auto* Row = OptionsScreen->Rows.Find(R)) Labels += (Labels.IsEmpty() ? TEXT("") : TEXT(" | ")) + Row->Label;
		}
		J->SetStringField(TEXT("options_labels"), Labels);
		J->SetNumberField(TEXT("option_enemy_hp_bars"), EIOptions::Get("enemy_hp_bars"));
		J->SetNumberField(TEXT("enemy_bars_preview"), OptionsScreen->Values["enemy_hp_bars"]);
		if (OptionsScreen->Group == ei::options::InterfaceGroup)
		{
			if (const auto* Row = OptionsScreen->Rows.Find(0))
			{
				J->SetStringField(TEXT("enemy_bars_label"), Row->Label);
				J->SetStringField(TEXT("enemy_bars_help"), Row->Tip);
				J->SetStringField(TEXT("enemy_bars_choice"), OptionsScreen->SwitchText(*Row));
				J->SetStringField(TEXT("enemy_bars_choices"), FString::Join(Row->Choices,TEXT(" | ")));
			}
		}
		for (const char* Name : {"direct_fov_first", "direct_fov_third", "direct_mouse_first", "direct_mouse_third", "direct_invert_x", "direct_invert_y"})
			J->SetNumberField(FString(TEXT("option_")) + UTF8_TO_TCHAR(Name), EIOptions::Get(Name));
	}
	J->SetBoolField(TEXT("folder_prompt_shown"), bFolderWasShown);
	J->SetBoolField(TEXT("folder_override_rejected"), bFolderOverrideRejected);
	J->SetNumberField(TEXT("folder_submissions"), FolderSubmissions);
	if (const UEIGameDataSubsystem* Open = UEIGameDataSubsystem::Get(this))
	{
		J->SetStringField(TEXT("data_root"), Open->IsOpen() ? Open->CampaignRoot() : FString());
		J->SetStringField(TEXT("data_campaign"), Open->IsOpen() ? Open->CampaignId() : FString());
	}
	J->SetStringField(TEXT("folder_switch_before"), SwitchRootBefore);
	J->SetStringField(TEXT("folder_last_error"), LastFolderError);
	J->SetBoolField(TEXT("menu_island"), Map != nullptr);
	J->SetNumberField(TEXT("menu_island_covered"), IslandCovered);
	// AUD-ca96409: one island and one dome in the menu's world, and the sun at its start value.
	int32 MapActors = 0, Domes = 0;
	for (TActorIterator<AEIMapActor> It(GetWorld()); It; ++It) ++MapActors;
	for (TActorIterator<AEISkyDome> It(GetWorld()); It; ++It) ++Domes;
	J->SetNumberField(TEXT("menu_map_actors"), MapActors);
	J->SetNumberField(TEXT("menu_sky_domes"), Domes);
	J->SetNumberField(TEXT("menu_sun_intensity"), MenuSunIntensity());
	J->SetNumberField(TEXT("folder_switch_sun_before"), SwitchSunBefore);
	J->SetBoolField(TEXT("folder_switched"), !UGameplayStatics::ParseOption(OptionsString, TEXT("EIFolderSwitched")).IsEmpty());
	J->SetNumberField(TEXT("menu_rects"), int32(Rects.size()));
	FString RectText;
	for (const auto& R : Rects)
	{
		RectText += FString::Printf(TEXT("%s%.0f,%.0f,%.0f,%.0f"), RectText.IsEmpty() ? TEXT("") : TEXT(" "), R[0], R[1], R[2], R[3]);
	}
	J->SetStringField(TEXT("menu_rect_list"), RectText);
	J->SetBoolField(TEXT("menu_signpost"), Figure != nullptr);
	J->SetNumberField(TEXT("menu_signpost_parts"), Figure ? Figure->PartCount() : 0);
	J->SetNumberField(TEXT("menu_label_parts"), LabelParts);
	J->SetBoolField(TEXT("menu_wind"), Map && Map->bWind);
	// The Sound page's master volume: the categories' gain and the audio device's primary volume.
	J->SetNumberField(TEXT("volume_master"), EIOptions::Get("volume_master"));
	J->SetNumberField(TEXT("sound_sfx_gain"), EIOptions::Gain(EIOptions::ESound::Sfx));
	J->SetNumberField(TEXT("sound_stream_gain"), EIOptions::Gain(EIOptions::ESound::Stream));
	{
		FAudioDeviceHandle Device = GEngine ? GEngine->GetMainAudioDevice() : FAudioDeviceHandle();
		J->SetNumberField(TEXT("sound_primary_volume"), Device ? Device->GetPrimaryVolume() : -1.0f);
	}
	J->SetNumberField(TEXT("menu_swaying_parts"), Map && Map->Stats.Contains(TEXT("swaying_parts")) ? Map->Stats[TEXT("swaying_parts")] : -1.0);
	J->SetBoolField(TEXT("menu_multiplayer_board"), bMultiplayerBoardBuilt);
	J->SetStringField(TEXT("menu_clip"), Figure ? Figure->CurrentClip() : FString());
	J->SetNumberField(TEXT("menu_hover"), Hover);
	J->SetNumberField(TEXT("menu_hovers"), Hovers);
	J->SetStringField(TEXT("menu_hover_anim"), HoverAnim);
	J->SetNumberField(TEXT("menu_clicks"), Clicks);
	if (bProjectMenuBoards)
	{
		TArray<TSharedPtr<FJsonValue>> Boards;
		for (const auto& Bounds : ProjectedBoards)
		{
			TArray<TSharedPtr<FJsonValue>> Points;
			for (float Edge : Bounds) Points.Add(MakeShared<FJsonValueNumber>(Edge));
			Boards.Add(MakeShared<FJsonValueArray>(MoveTemp(Points)));
		}
		J->SetArrayField(TEXT("menu_projected_boards"), Boards);
	}
	J->SetStringField(TEXT("menu_actions"), Actions);
	J->SetStringField(TEXT("menu_result"), Result);
	J->SetNumberField(TEXT("menu_not_ported"), NotPorted);
	J->SetStringField(TEXT("menu_track"), Track);
	J->SetBoolField(TEXT("menu_music"), Music != nullptr);
	J->SetNumberField(TEXT("menu_music_seconds"), MusicSeconds);  // decoded (no device under -nosound)
	// Music voices (GitHub #162: a zone track over the theme): playing now and the most at once over the run, in any
	// world; the long sounds with their owner, length, group and flags (1 playing, 2 registered, 4 active).
	{
		TArray<FString> Voices;
		for (TObjectIterator<UAudioComponent> It; It; ++It)
		{
			const USoundWave* Wave = Cast<USoundWave>(It->Sound);
			if (It->Sound)
			{
				const bool bMusic = Wave && Wave->SoundGroup == SOUNDGROUP_Music;
				if (It->Sound->GetDuration() > 8.0f || bMusic)
				{
					Voices.Add(FString::Printf(TEXT("%s:%s:%s:%.1f:%s:%d"), It->GetOwner() ? *It->GetOwner()->GetName() : TEXT("-"), *It->GetName(),
						*It->Sound->GetName(), It->Sound->GetDuration(), bMusic ? TEXT("music") : TEXT("other"), (It->IsPlaying() ? 1 : 0) + (It->IsRegistered() ? 2 : 0) + (It->IsActive() ? 4 : 0)));
				}
			}
		}
		J->SetNumberField(TEXT("menu_music_voices"), MusicVoices());
		J->SetNumberField(TEXT("menu_music_playing"), MusicVoices(true));
		// The game's music in the menu world: a zone track chosen for the menu scene.
		const UEIMusicSubsystem* GameMusic = GetWorld()->GetSubsystem<UEIMusicSubsystem>();
		J->SetNumberField(TEXT("menu_game_tracks"), GameMusic ? GameMusic->TracksStarted : -1);
		J->SetNumberField(TEXT("menu_music_voices_max"), MusicVoicesMax);
		J->SetNumberField(TEXT("menu_music_starts"), MusicStarts);
		J->SetNumberField(TEXT("menu_music_busy_restarts"), MusicBusyRestarts);
		J->SetNumberField(TEXT("menu_music_net_step"), MusicNetSmokeStep);
		J->SetBoolField(TEXT("menu_busy"), bBusy);
		J->SetStringField(TEXT("menu_net_cancel_sound"), NetCancelSound);
		J->SetBoolField(TEXT("menu_net_cancel_found"), bNetCancelFound);
		J->SetBoolField(TEXT("menu_net_char_opened"), bNetCharOpened);
		J->SetStringField(TEXT("menu_net_char_turn_sound"), NetCharTurnSound);
		J->SetBoolField(TEXT("menu_net_char_turn_found"), bNetCharTurnFound);
		J->SetStringField(TEXT("menu_net_char_new_sound"), NetCharNewSound);
		J->SetBoolField(TEXT("menu_net_char_new_found"), bNetCharNewFound);
		J->SetStringField(TEXT("menu_music_voice_list"), FString::Join(Voices, TEXT(" | ")));
	}
	J->SetStringField(TEXT("menu_start_movies"), StartMovies);
	J->SetNumberField(TEXT("menu_hour"), Hour);
	// The island's creatures: how many and the farthest any walked from its start (m).
	double Moved = 0.0;
	FString UnitNames;
	for (int32 I = 0; I < Units.Num(); ++I)
	{
		if (const AEIUnit* Unit = Units[I].Get())
		{
			Moved = FMath::Max(Moved, FVector::Dist2D(Unit->GetActorLocation(), UnitStarts[I]) / 100.0);
			UnitNames += FString::Printf(TEXT("%s%s (%s '%s' %.1fm)"), UnitNames.IsEmpty() ? TEXT("") : TEXT(", "), *Unit->MobName, *Unit->Prototype, *Unit->DisplayName,
				FVector::Dist2D(Unit->GetActorLocation(), UnitStarts[I]) / 100.0);
		}
	}
	J->SetStringField(TEXT("menu_pad_path"), PadPathLog);
	J->SetNumberField(TEXT("menu_units"), UnitsPlaced);
	J->SetNumberField(TEXT("menu_unit_failures"), UnitFailures);
	J->SetStringField(TEXT("menu_unit_names"), UnitNames);
	J->SetNumberField(TEXT("menu_unit_moved_max"), Moved);
	// The night rain and lightning.
	J->SetBoolField(TEXT("menu_rain_bit"), bRainBit);
	J->SetNumberField(TEXT("menu_rain_changes"), RainChanges);
	J->SetNumberField(TEXT("menu_rain_state"), Rain ? Rain->State() : -1);
	J->SetNumberField(TEXT("menu_rain_density"), Rain ? Rain->Density : -1);
	J->SetNumberField(TEXT("menu_strike_tries"), StrikeTries);
	J->SetNumberField(TEXT("menu_strikes"), MenuStrikes);
	J->SetNumberField(TEXT("menu_flashes"), Rain ? Rain->Flashes : 0);
	J->SetNumberField(TEXT("menu_thunder_only"), Rain ? Rain->ThunderOnly : 0);
	if (const AEILightning* Bolts = MenuStrikes > 0 ? AEILightning::Get(GetWorld()) : nullptr)
	{
		J->SetStringField(TEXT("menu_bolts"), FString::Printf(TEXT("created %d frames %d ribbons %d tables %d"), Bolts->Created, Bolts->FramesDrawn, Bolts->MaxRibbons, Bolts->bTables ? 1 : 0));
	}
	if (bSmokeStruck && Map)
	{
		// -EIMenuStrike's strike: top and ground (EI) and where they fall on screen.
		FVector2D Top(-1.0, -1.0), Ground(-1.0, -1.0);
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			PC->ProjectWorldLocationToScreen(EIUnreal::PosD(ei::Vec3{LastStrike.tx, LastStrike.ty, LastStrike.tz}), Top);
			PC->ProjectWorldLocationToScreen(EIUnreal::PosD(ei::Vec3{LastStrike.x, LastStrike.y, LastStrike.z}), Ground);
		}
		J->SetStringField(TEXT("menu_smoke_strike"), FString::Printf(TEXT("%s top %.1f,%.1f,%.1f ground %.1f,%.1f,%.1f (land %.1f) screen top %.0f,%.0f ground %.0f,%.0f"),
			LastStrike.thunderOnly ? TEXT("thunder") : TEXT("bolt"), LastStrike.tx, LastStrike.ty, LastStrike.tz, LastStrike.x, LastStrike.y, LastStrike.z,
			Map->HeightAtEI(LastStrike.x, LastStrike.y), Top.X, Top.Y, Ground.X, Ground.Y));
	}
	// The Game setup.
	J->SetNumberField(TEXT("setup_opens"), Setup.IsValid() ? Setup->Opens : 0);
	J->SetNumberField(TEXT("setup_level"), Setup.IsValid() ? Setup->Level : -1);
	J->SetStringField(TEXT("setup_result"), SetupResult);
	J->SetBoolField(TEXT("setup_dimmed"), bDimmed);
	J->SetNumberField(TEXT("load_screen_opens"), LoadScreen.IsValid() ? LoadScreen->Opens : 0);
	J->SetNumberField(TEXT("load_screen_rows"), LoadScreen.IsValid() ? LoadScreen->Saves.Num() : -1);
	J->SetStringField(TEXT("load_screen_first"), LoadScreen.IsValid() && !LoadScreen->Saves.IsEmpty()
		? LoadScreen->Saves[0].Slot + TEXT(" ") + EISaves::DisplayName(this, LoadScreen->Saves[0]) + TEXT(" ") + EISaves::DateText(LoadScreen->Saves[0]) : FString());
	if (Setup.IsValid())
	{
		const ei::hud::Rect R = Setup->PaintedSurface();
		J->SetStringField(TEXT("setup_surface"), FString::Printf(TEXT("%.0f,%.0f %.0fx%.0f scale %.3f"), R.x, R.y, R.w, R.h, Setup->PaintedScale()));
		J->SetStringField(TEXT("setup_rects"), Setup->LayoutText());
	}
	J->SetStringField(TEXT("setup_texts"), EIText::T(TEXT("Game setup")) + TEXT("|") + EIText::T(TEXT("Difficulty")) + TEXT("|") + EIText::T(TEXT("Easy")) + TEXT("|") + EIText::T(TEXT("Start game")));
	J->SetNumberField(TEXT("missing_translations"), EIText::MissingTranslations());
	if (Camera)
	{
		const FVector L = Camera->GetActorLocation();
		J->SetStringField(TEXT("menu_camera"), FString::Printf(TEXT("%.2f,%.2f,%.2f yaw %.1f pitch %.1f fov %.1f"), L.X / 100.0, -L.Y / 100.0, L.Z / 100.0,
			Camera->GetActorRotation().Yaw, Camera->GetActorRotation().Pitch, Camera->GetCameraComponent()->FieldOfView));
	}
	if (Credits.IsValid())
	{
		J->SetNumberField(TEXT("titles_lines"), Credits->Lines.Num());
		J->SetNumberField(TEXT("titles_shown_seconds"), Credits->ShownFor);
	}
	if (const UEIMovieSubsystem* Movie = UEIMovieSubsystem::Get(this))
	{
		Movie->Fields(*J);
	}
	FString Out;
	const TSharedRef<TJsonWriter<>> Writer = TJsonWriterFactory<>::Create(&Out);
	FJsonSerializer::Serialize(J, Writer);
	FFileHelper::SaveStringToFile(Out, *(FPaths::GetBaseFilename(PlayLog, false) + TEXT("-menu.json")));
}
bool AEIMenuGameMode::WikiMayOpen() const
{
 return !MenuLoading() && !bBusy && !(Setup.IsValid() && Setup->IsUp())
  && !(OptionsScreen.IsValid() && OptionsScreen->IsUp())
  && !(LoadScreen.IsValid() && LoadScreen->IsUp())
  && !(LoadBox.IsValid() && LoadBox->IsUp())
  && !(OptionsBox.IsValid() && OptionsBox->IsUp());
}

TSharedPtr<SEIOptions> AEIMenuGameMode::DriverOptionsPage(int32 Group)
{
	if (!OptionsScreen.IsValid() || !OptionsScreen->IsUp()) OpenOptions();
	if (OptionsScreen.IsValid()) OptionsScreen->ShowGroup(Group);
	return OptionsScreen;
}

TSharedPtr<SEIOptions> AEIMenuGameMode::WikiTestOpenOptions()
{
 FString Output;
 if(!FParse::Value(FCommandLine::Get(),TEXT("EIWikiBrowseSmoke="),Output))return {};
 OpenOptions();return OptionsScreen;
}
