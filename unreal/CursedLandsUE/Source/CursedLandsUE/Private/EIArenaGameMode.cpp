#include "EIArenaGameMode.h"
#include "EIWiki.h"
#include "EIDisplayTransform.h"
#include "EIArenaOnline.h"
#include "EIArenaState.h"
#include "EIArenaHooks.h"
#include "EIArenaScreen.h"
#include "EIArenaSave.h"
#include "EIArenaProfile.h"
#include "EIArenaPreferences.h"
#include "EICampaignSubsystem.h"
#include "EIArenaText.h"
#include "EIFormats_arena_camera.h"
#include "EIFormats_arena_scenery.h"
#include "Misc/App.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIFigureComponent.h"
#include "EIGameMode.h"
#include "EIDaylightSubsystem.h"
#include "EIScriptSubsystem.h"
#include "EIWiki.h"
#include "EISpells.h"
#include "EIOptions.h"
#include "EIOptionsScreen.h"
#include "EIMessageBox.h"
#include "EIParticles.h"
void EIArenaShotsTick(AEIArenaGameMode* Mode);
#include "NavigationInvokerComponent.h"
#include "EIGridNav.h"
#include "EIGroundMarks.h"
#include "EIFormats_arena_ui.h"
#include "EIFormats_arena_actions.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/CapsuleComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/HUD.h"
#include "GameFramework/GameStateBase.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "EILoadingScreen.h"
#include "NavigationSystem.h"
#include "Misc/CommandLine.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace
{
FVector ArenaModePosition(int Player,ei::arena::Point Local,float Z=0){auto P=ei::arena::boardWorld(Player,Local);return FVector(P.x*100,-P.y*100,Z);}
void ArenaRetireActors(AEIArenaGameMode* Mode,FEIArenaBoard& Board){
    Board.bFxRetiring=true;Board.FxFinishRemaining=0;
    if(auto FX=AEIParticles::Find(Mode))FX->RetireArenaOwner(FEIArenaFxOwner(Mode->GetWorld(),Board.Map.Get(),Board.FxGeneration,Board.Player));
    Board.bFighting=false;Board.OnlineBoardDone.Reset();if(Board.Effects)Board.Effects->stop();Board.Effects.reset();
    if(auto Marks=Board.Marks.Get())Marks->ClearMarks();  // AUD-2ff252d: the round's blood, prints and scorches go with it
    TArray<AEIUnit*> Retiring;for(auto& A:Board.Actors)if(auto U=A->Unit.Get())Retiring.Add(U);
    if(auto Spells=UEISpellSubsystem::Get(Mode)){Spells->StopArenaCasters(Retiring);Spells->RemoveArenaBoardLights(Board.Player);}  // AUD-ad8baee: and its lights
    for(auto U:Retiring){Mode->State()->Membership.Remove(U);Mode->Units.Remove(U);if(auto C=U->GetController())C->Destroy();U->Destroy();}
    Board.Actors.clear();Board.World.actors.clear();Board.PreparationMoves.Reset();Board.Time=0;Board.LastDamageAt=0;Board.Damage={0,0};Board.bFinished=false;Board.bOnlineEndSent=false;
    ++Board.FxGeneration;if(!Board.FxGeneration)++Board.FxGeneration;Board.bFxRetiring=false;
}
FString ArenaRootPreference(){return FPaths::ChangeExtension(EIOptions::Path(),TEXT(""))+TEXT("-ArenaAstralFolder.txt");}
}
FString EIKnownCampaignRoot(const FString& Id);
FString AEIArenaGameMode::AstralDefault(const UObject* Context, const FString& Chosen)
{
	// LiA autochess read only a folder typed into its own box: an installed Lost in Astral was "missing" (2026-11-16).
	const auto Holds = [](const FString& Root) { return !Root.IsEmpty() && FPaths::FileExists(FPaths::Combine(Root, TEXT("res/database.res"))); };
	if (Holds(Chosen.TrimStartAndEnd())) return Chosen.TrimStartAndEnd();
	const FString Known = EIKnownCampaignRoot(TEXT("lost_in_astral"));
	if (Holds(Known)) return Known;
	const UEIGameDataSubsystem* Data = UEIGameDataSubsystem::Get(Context);
	if (Data && Data->IsOpen() && Data->CampaignId() == TEXT("lost_in_astral") && Holds(Data->CampaignRoot())) return Data->CampaignRoot();
	return Chosen.TrimStartAndEnd();
}
void FEIArenaStateDeleter::operator()(FEIArenaState* Pointer) const { delete Pointer; }
AEIArenaGameMode::AEIArenaGameMode(){DefaultPawnClass=nullptr;PlayerControllerClass=AEIArenaController::StaticClass();HUDClass=AHUD::StaticClass();GameStateClass=AGameStateBase::StaticClass();PrimaryActorTick.bCanEverTick=true;PrimaryActorTick.bTickEvenWhenPaused=true;bAutosave=false;}
AEIArenaGameMode::~AEIArenaGameMode()=default;
AEIArenaGameMode* AEIArenaGameMode::Get(const UObject* Context){auto W=Context?Context->GetWorld():nullptr;return W&&!W->bIsTearingDown?W->GetAuthGameMode<AEIArenaGameMode>():nullptr;}
ei::arena::Run* AEIArenaGameMode::Run()const{return Arena?Arena->Run.get():nullptr;}
ei::arena::ContentRules* AEIArenaGameMode::Rules()const{return Arena?Arena->Rules.get():nullptr;}
void AEIArenaGameMode::StartPlay(){
    Arena.Reset(new FEIArenaState());Arena->LastReal=FPlatformTime::Seconds();const auto View=EIArenaPreferences::Read();Arena->Speed=float(View.Speed);Arena->Commander=View.Commander;CurrentZone=TEXT("arena");Party.Reset();PlayFrames=0;bAutosave=false;
    FString Root,Error,Render;if(!FParse::Value(FCommandLine::Get(),TEXT("EIRoot="),Root))Root=UEIGameDataSubsystem::DefaultRoot();auto Data=UEIGameDataSubsystem::Get(this);if(!Data||!Data->EnsureOpen(Root,Error))Arena->Message=EIArenaText::T(TEXT("Could not read the game archives in res/."));
    // AUD-728cf56: the mode asked for (an online session, -EIArenaMode=), else the player's last one (ei::arena::entryMode).
    int32 Mode=UGameplayStatics::HasOption(OptionsString,TEXT("EIArenaMode"))?FCString::Atoi(*UGameplayStatics::ParseOption(OptionsString,TEXT("EIArenaMode"))):-1;FParse::Value(FCommandLine::Get(),TEXT("EIArenaMode="),Mode);
    {FString Remembered;FFileHelper::LoadFileToString(Remembered,*ArenaRootPreference());Remembered=AstralDefault(this,Remembered);FParse::Value(FCommandLine::Get(),TEXT("EIAstralRoot="),Remembered);
     Arena->Mode=ei::arena::entryMode(Mode,View.Mode,!Remembered.IsEmpty()&&FPaths::FileExists(FPaths::Combine(Remembered,TEXT("res/database.res"))));}
    Arena->Commander=UTF8_TO_TCHAR(ei::arena::validCommander(TCHAR_TO_UTF8(*Arena->Commander),Arena->Mode==2).c_str());Arena->UnlockedChallenge=int32(EIArenaProfile::Read().get("challenge").integer());FFileHelper::LoadFileToString(Arena->AstralRoot,*ArenaRootPreference());Arena->AstralRoot=AstralDefault(this,Arena->AstralRoot);FParse::Value(FCommandLine::Get(),TEXT("EIAstralRoot="),Arena->AstralRoot);FParse::Value(FCommandLine::Get(),TEXT("EIArenaSmoke="),Arena->SmokeFile);/* Q-49 regression switches */FParse::Value(FCommandLine::Get(),TEXT("EIArenaFailBoard="),Arena->FailBoard);FParse::Value(FCommandLine::Get(),TEXT("EIArenaFailBoardOnce="),Arena->FailBoardOnce);FParse::Value(FCommandLine::Get(),TEXT("EIArenaFailFighters="),Arena->FailFighters);if(Data&&Data->IsOpen())Arena->OriginalDatabase=Data->ArenaBaseDatabase();if(!Arena->SmokeFile.IsEmpty())if(auto Campaign=UEICampaignSubsystem::Get(this))Arena->CampaignBefore=Campaign->StateFingerprint();if(Arena->Mode==2)SetAstralRoot(Arena->AstralRoot);
    FParse::Value(FCommandLine::Get(),TEXT("EIRender="),Render);EISpawnEnvironment(GetWorld(),Render.Equals(TEXT("raster"),ESearchCase::IgnoreCase));Particles=GetWorld()->SpawnActor<AEIParticles>();if(auto Script=UEIScriptSubsystem::Get(this)){Script->WorldHour=14;Script->bTimeFixed=true;}if(auto Day=UEIDaylightSubsystem::Get(this))Day->StartScene(TEXT("zone11"),FEIDaylightScene{});
    ArenaCamera=GetWorld()->SpawnActor<ACameraActor>();if(ArenaCamera){auto Camera=ArenaCamera->GetCameraComponent();Camera->SetProjectionMode(ECameraProjectionMode::Orthographic);Camera->SetAutoCalculateOrthoPlanes(false);
    // The source camera already defines its above-ground origin and clip range.
    // UE's height-as-view-target correction otherwise moves a top-down160m
    // overview to z=-50cm and clips every actual board out of the renderer.
    Camera->SetUseCameraHeightAsViewTarget(false);Camera->SetOrthoNearClipPlane(50);
    // A camera actor keeps 16:9 by default: any other window showed the board between black bars. The
    // ortho width already follows the viewport (UpdateCamera), as Godot's keep-height camera does.
    Camera->bConstrainAspectRatio=false;
    // ArenaPveField owns a FILMIC environment, independently of campaign's
    // linear original palette. Keep explicit PT exposure/transport selection.
    if(!EIPathTracingRequested()){auto& Post=Camera->PostProcessSettings;
        // Godot's curve itself: the engine's film curve is darker through the whole range (snow 173 181 190 against 186 199 212).
        UMaterialInterface* Filmic=LoadObject<UMaterialInterface>(nullptr,TEXT("/Game/EI/M_EIArenaFilmic.M_EIArenaFilmic"),nullptr,LOAD_NoWarn|LOAD_Quiet);
        Post.bOverride_ToneCurveAmount=true;Post.ToneCurveAmount=Filmic?0:1;
        if(Filmic){Post.AddBlendable(Filmic,1.f);Post.bOverride_ExpandGamut=true;Post.ExpandGamut=0;Post.bOverride_BlueCorrection=true;Post.BlueCorrection=0;}
        // One curve on the frame, as Godot's one Filmic environment: the environment's volume drops its AgX (AUD-2375367).
        EIDisplayTransform::OwnCurve(GetWorld());}}if(auto PC=GetWorld()->GetFirstPlayerController()){PC->SetViewTarget(ArenaCamera);PC->bShowMouseCursor=true;PC->SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));}
    const auto* Online = UEIArenaOnline::Get(this);
    const bool bStartingOnline = Online && Online->Active()
        && !UGameplayStatics::ParseOption(OptionsString,TEXT("EIArenaOnline")).IsEmpty();
    if (!bStartingOnline) BuildBoards();
    Arena->Screen=SNew(SEIArenaScreen).Mode(this);
    if (auto* Viewport=GetWorld()->GetGameViewport()) Viewport->AddViewportWidgetContent(Arena->Screen.ToSharedRef(),15);
    UpdateCamera();
    AGameModeBase::StartPlay();
    OnlineStart();
    if (bStartingOnline && !Run() && Arena->Boards.empty()) BuildBoards();
}
void AEIArenaGameMode::EndPlay(const EEndPlayReason::Type Reason){if(Arena){OnlineEnded();Arena->bRetiring=true;if(Arena->Screen&&GetWorld()->GetGameViewport())GetWorld()->GetGameViewport()->RemoveViewportWidgetContent(Arena->Screen.ToSharedRef());Arena->Screen.Reset();Arena->Surround.Reset();ClearPreviews();ClearBoards();if(auto Data=UEIGameDataSubsystem::Get(this)){Data->ReleaseArena(this,Arena->DataToken);Arena->DataToken=0;Arena->bOriginalDbRestored=!Arena->OriginalDatabase||Data->Game().db.get()==Arena->OriginalDatabase;}SmokeRetired(Arena->bOriginalDbRestored,CampaignUnchanged());Smoke.Reset();UGameplayStatics::SetGlobalTimeDilation(this,1);UGameplayStatics::SetGamePaused(this,false);Arena.Reset();}AGameModeBase::EndPlay(Reason);}
bool AEIArenaGameMode::ResetBoardForSmoke(int32 Player){
    if(!Arena||Arena->SmokeFile.IsEmpty()||!FParse::Param(FCommandLine::Get(),TEXT("EIArenaFxResetProbe")))return false;
    const auto I=Arena->Boards.find(Player);if(I==Arena->Boards.end()||!I->second||!Run())return false;
    // Exercise the same production retirement used by a real wave/board reset.
    // The test does not change the run's result, economy, wave or survivors.
    ArenaRetireActors(this,*I->second);BuildBoard(Player,false);Watch(Arena->Watched,Arena->bOverview,false);return true;
}
void AEIArenaGameMode::ClearBoards(){if(!Arena)return;Arena->Surround.Reset();for(auto& Pair:Arena->Boards){ArenaRetireActors(this,*Pair.second);if(auto Marks=Pair.second->Marks.Get())Marks->Destroy();if(auto Anchor=Pair.second->NavAnchor.Get())Anchor->Destroy();if(auto BoardMap=Pair.second->Map.Get())BoardMap->Destroy();}Arena->Membership.Reset();Arena->Boards.clear();ArenaMaps.Reset();Units.Reset();}
void AEIArenaGameMode::SelectMode(int32 Mode){if(!Arena||Arena->bRetiring||!Arena->bLanding)return;Arena->Mode=FMath::Clamp(Mode,0,2);Arena->Commander=UTF8_TO_TCHAR(ei::arena::validCommander(TCHAR_TO_UTF8(*Arena->Commander),Arena->Mode==2).c_str());Arena->Selected=0;SetAstralRoot(Arena->AstralRoot);if(!EIArenaPreferences::Remember(int32(Arena->Speed),Arena->Commander,Arena->Mode))Arena->Message=EIArenaText::T(TEXT("Could not write saves. Check free storage."));RefreshScreen();}
bool AEIArenaGameMode::SetAstralRoot(const FString& Folder){if(!Arena||Arena->bRetiring||!Arena->bLanding)return false;auto Data=UEIGameDataSubsystem::Get(this);if(!Data||!Data->IsOpen())return false;ClearPreviews();Data->ReleaseArena(this,Arena->DataToken);Arena->DataToken=0;Arena->AstralRoot=Folder.TrimStartAndEnd();if(Arena->Mode!=2){Arena->Message.Reset();RefreshScreen();return true;}FString Error;if(Arena->AstralRoot.IsEmpty()||!(Arena->DataToken=Data->ActivateArena(this,Arena->AstralRoot,Error))){Arena->Message=EIArenaText::T(Error.IsEmpty()?TEXT("Could not read the game archives in res/."):*Error);RefreshScreen();return false;}FFileHelper::SaveStringToFile(Arena->AstralRoot,*ArenaRootPreference(),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);Arena->Message.Reset();RefreshScreen();return true;}
void AEIArenaGameMode::SetCommander(const FString& Name){if(!Arena||Arena->bRetiring)return;Arena->Commander=UTF8_TO_TCHAR(ei::arena::validCommander(TCHAR_TO_UTF8(*Name),Arena->Mode==2).c_str());if(!EIArenaPreferences::Remember(int32(Arena->Speed),Arena->Commander,Arena->Mode))Arena->Message=EIArenaText::T(TEXT("Could not write saves. Check free storage."));RefreshScreen();}
bool AEIArenaGameMode::BeginRun(int64 Seed,int32 Challenge,const FString& Commander,const FString& AstralRoot,bool Continue){
    auto Data=UEIGameDataSubsystem::Get(this);if(!Arena||Arena->bRetiring||!Data||!Data->IsOpen())return false;FString Error;
    UGameplayStatics::SetGamePaused(this,false);UGameplayStatics::SetGlobalTimeDilation(this,1);ClearPreviews();KeepLandingCourtyard();ClearBoards();Arena->Run.reset();Arena->Planner.reset();Arena->Rules.reset();Arena->Content.reset();Data->ReleaseArena(this,Arena->DataToken);Arena->DataToken=0;
    const FString Root=Arena->Mode==2?AstralRoot:FString();if(Arena->Mode==2&&Root.IsEmpty()){Arena->Message=EIArenaText::T(TEXT("Could not read the game archives in res/."));RefreshScreen();return false;}
    Arena->DataToken=Data->ActivateArena(this,Root,Error);if(!Arena->DataToken){Arena->Message=EIArenaText::T(*Error);BuildBoards();RefreshScreen();return false;}
    Arena->Content=std::make_unique<ei::arena::ContentView>(*Data->ArenaBaseDatabase());if(Arena->Mode==2&&!Arena->Content->mountExpansion(*Data->ArenaExpansionDatabase())){Data->ReleaseArena(this,Arena->DataToken);Arena->DataToken=0;Arena->Message=EIArenaText::T(TEXT("Could not read the game archives in res/."));RefreshScreen();return false;}
    Arena->Rules=std::make_unique<ei::arena::ContentRules>(*Arena->Content);Arena->Planner=std::make_unique<ei::arena::BotPlanner>(*Arena->Rules);if(Arena->Mode==0)Arena->Run=std::make_unique<ei::arena::Run>(Arena->Content->stateContent());else{auto League=std::make_unique<ei::arena::Tournament>(Arena->Content->stateContent());Arena->Planner->bind(*League);Arena->Run=std::move(League);}
    auto& R=*Arena->Run;R.expansion=Arena->Mode==2;R.commander=ei::arena::validCommander(TCHAR_TO_UTF8(*Commander),R.expansion);if(Continue){if(!EIArenaSave::Read(Arena->Mode,R,Error)){Arena->Message=EIArenaText::T(*Error);Arena->bLanding=true;Arena->Run.reset();Arena->Planner.reset();Arena->Rules.reset();Arena->Content.reset();Data->ReleaseArena(this,Arena->DataToken);Arena->DataToken=0;BuildBoards();RefreshScreen();return false;}++Arena->Continues;}else R.begin(Seed,0,Challenge);
    if(Arena->Mode!=0)static_cast<ei::arena::Tournament&>(R).liveBoards=true;Arena->AstralRoot=AstralRoot;Arena->Commander=UTF8_TO_TCHAR(R.commander.c_str());if(Arena->Mode==2&&!AstralRoot.IsEmpty())/* AUD-b2a2182 */FFileHelper::SaveStringToFile(AstralRoot,*ArenaRootPreference(),FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
    // AUD-c7b6640: a finished Expedition's profile update is retried on Continue (a failed write lost the win);
    // settleProfile counts each won run once.
    if(Continue&&Arena->Mode==0&&(R.stage=="won"||R.stage=="lost"))EIArenaProfile::Settled(R,nullptr);
    Arena->bLanding=false;Arena->bPaused=false;Arena->bMenu=false;Arena->Selected=0;Arena->SelectedPlayer=0;Arena->PickedItem=0;Arena->Watched=0;Arena->bOverview=false;Arena->Message.Reset();Arena->ResultLeft=4;
    // The body/nav callbacks operate on the matching native board and model,
    // never on a stale actor that belonged to an earlier recruit generation.
    Arena->Planner->formationBodies=[this](const ei::arena::Run& Company){std::map<int,ei::arena::FormationBody> Bodies;for(auto& Pair:Arena->Boards){auto& B=*Pair.second;auto* Current=Arena->Mode?&static_cast<ei::arena::Tournament*>(Run())->company(B.Player):Run();if(Current!=&Company)continue;for(auto& A:B.Actors)if(auto U=A->Unit.Get();U&&A->Placement.Core.team==0){auto E=Company.unit(A->Placement.Core.uid);if(E&&E->prototype==A->Placement.Core.id)Bodies[E->uid]={U->BodyRadius()/100,U->MoveClass()};}}return Bodies;};
    // AUD-5893a77: the company's own board (each has its own navigation), not board zero for every company.
    Arena->Planner->cellOpen=[this](const ei::arena::Run& Company,ei::arena::Point P,int){int32 Player=0;if(Arena->Mode&&Run()){auto* League=static_cast<ei::arena::Tournament*>(Run());for(int Each:League->alivePlayers())if(&League->company(Each)==&Company){Player=Each;break;}}if(!Arena->Boards.count(Player))return ei::arena::insideBoard(P);  // not built yet: Godot's company has no check then
    auto Nav=FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());FNavLocation Found;return ei::arena::insideBoard(P)&&(!Nav||Nav->ProjectPointToNavigation(ArenaModePosition(Player,P),Found,FVector(25,25,200)));};
    BuildBoards();SaveRun();RefreshScreen();return true;
}
void AEIArenaGameMode::KeepLandingCourtyard()
{
    if (!Arena) return;
    DropKeptCourtyard();
    const auto Landing = Arena->Boards.find(0);
    if (Landing == Arena->Boards.end() || !Landing->second) return;
    FEIArenaBoard& Board = *Landing->second;
    AEIMapActor* Courtyard = Board.Map.Get();
    if (!Courtyard || Courtyard->IsActorBeingDestroyed()) return;
    ArenaRetireActors(this, Board);
    Arena->KeptCourtyard = Courtyard;
    Arena->KeptCourtyardMarks = Board.Marks;
    Arena->KeptCourtyardAnchor = Board.NavAnchor;
    Board.Map.Reset();
    Board.Marks.Reset();
    Board.NavAnchor.Reset();
}
void AEIArenaGameMode::DropKeptCourtyard()
{
    if (!Arena) return;
    if (AActor* Marks = Arena->KeptCourtyardMarks.Get()) Marks->Destroy();
    if (AActor* Anchor = Arena->KeptCourtyardAnchor.Get()) Anchor->Destroy();
    if (AEIMapActor* Courtyard = Arena->KeptCourtyard.Get()) { ArenaMaps.Remove(Courtyard); Courtyard->Destroy(); }
    Arena->KeptCourtyard.Reset();
    Arena->KeptCourtyardMarks.Reset();
    Arena->KeptCourtyardAnchor.Reset();
}
void AEIArenaGameMode::BuildBoards()
{
    if (!Arena) return;
    std::vector<int> Players{0};
    if (Run() && Arena->Mode != 0) Players = static_cast<ei::arena::Tournament*>(Run())->alivePlayers();
    // Every new courtyard in this batch has the same archives and graphics settings.
    const AEIMapActor* AtlasSource = nullptr;
    for (int Player : Players)
    {
        const auto Existing = Arena->Boards.find(Player);
        const bool bNew = Existing == Arena->Boards.end() || !Existing->second;
        BuildBoard(Player, false, AtlasSource);
        if (bNew && !AtlasSource)
        {
            const auto Built = Arena->Boards.find(Player);
            if (Built != Arena->Boards.end() && Built->second) AtlasSource = Built->second->Map.Get();
        }
    }
    DropKeptCourtyard();
    // AUD-063119e: an eliminated company's board keeps its last frozen fight; the view moves to a living one.
    if (Run() && Arena->Mode != 0) Arena->Watched = static_cast<ei::arena::Tournament*>(Run())->watchable(Arena->Watched);
    Watch(Arena->Watched, Arena->bOverview, false);
}
void AEIArenaGameMode::BuildBoard(int32 Player,bool Opponents,const AEIMapActor* AtlasSource){
    // A courtyard not built yet loads a whole map. In a tournament's preparation a rival's waits in the queue, so
    // a game opens on its own board instead of one long frozen frame (Godot builds one rival board per frame).
    if(!Arena)return;
    {const auto Existing=Arena->Boards.find(Player);
    const bool bNew=Existing==Arena->Boards.end()||!Existing->second;
    if(bNew&&!Opponents&&!Arena->bBuildingQueued&&Run()&&Arena->Mode!=0&&Run()->stage=="prepare"&&!Arena->bOverview&&Player!=Arena->Watched
        &&OnlineName(Player).IsEmpty()&&!FParse::Param(FCommandLine::Get(),TEXT("EIArenaBuildAllBoards"))){
        if(!Arena->PendingBoards.Contains(Player)){Arena->PendingBoards.Add(Player);++Arena->BoardsQueued;}
        return;}
    Arena->PendingBoards.Remove(Player);}
    // Every courtyard has the same archives and graphics settings: a later one reuses the first's atlas.
    if(!AtlasSource)for(const auto& Pair:Arena->Boards)if(Pair.second&&Pair.second->Map.IsValid()){AtlasSource=Pair.second->Map.Get();break;}
    auto Data=UEIGameDataSubsystem::Get(this);if(!Data||!Data->IsOpen())return;auto& Pointer=Arena->Boards[Player];if(!Pointer&&Player==0&&Arena->KeptCourtyard.IsValid()){Pointer=std::make_unique<FEIArenaBoard>();Pointer->Player=Player;Pointer->NextUid=100000+Player*10000;
        // The landing courtyard set aside by BeginRun: the same map at the same place (load audit LDP).
        AEIMapActor* Kept=Arena->KeptCourtyard.Get();Pointer->Map=Kept;Pointer->Marks=Arena->KeptCourtyardMarks;Pointer->NavAnchor=Arena->KeptCourtyardAnchor;ArenaMaps.Add(Kept);Map=Kept;
        Arena->KeptCourtyard.Reset();Arena->KeptCourtyardMarks.Reset();Arena->KeptCourtyardAnchor.Reset();++Arena->CourtyardsKept;}
    if(!Pointer){Pointer=std::make_unique<FEIArenaBoard>();Pointer->Player=Player;Pointer->NextUid=100000+Player*10000;FActorSpawnParameters Params;Params.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        auto MapActor=GetWorld()->SpawnActor<AEIMapActor>(ArenaModePosition(Player,{0,0}),FRotator::ZeroRotator,Params);MapActor->bArenaCoordinates=true;MapActor->bCollision=true;MapActor->TerrainFactory=[](const ei::ResArchive& Source,const std::string&){return ei::arena::courtyard(Source);};MapActor->SceneryFactory=[](){return ei::arena::sceneryMob();};MapActor->SceneryPartsFactory=ei::arena::prepareScenery;FString Error;if(!MapActor->LoadMap(UTF8_TO_TCHAR(Data->Game().root.c_str()),TEXT("zone11"),TEXT(""),false,false,Error,AtlasSource)){MapActor->Destroy();Arena->Boards.erase(Player);/*AUD-6c15b83: no null board left for later passes*/Arena->Message=EIArenaText::T(TEXT("Could not read the game archives in res/."));return;}EIArenaHooks::BoundMap(MapActor);MapActor->SetRelation(1,2,2);MapActor->SetRelation(2,1,2);Pointer->Map=MapActor;ArenaMaps.Add(MapActor);if(auto Marks=GetWorld()->SpawnActor<AEIGroundMarks>()){Marks->Setup(MapActor);Pointer->Marks=Marks;}if(Player==0)Map=MapActor;}
    // Navigation is built only around invokers, and an empty board has no units: recruits
    // could not find clear ground, so nobody joined the field as Godot's run.buy does.
    if(!Pointer->NavAnchor.IsValid()){FActorSpawnParameters AnchorParams;AnchorParams.SpawnCollisionHandlingOverride=ESpawnActorCollisionHandlingMethod::AlwaysSpawn;auto Anchor=GetWorld()->SpawnActor<AActor>(AActor::StaticClass(),FTransform(ArenaModePosition(Player,{32,32})),AnchorParams);if(Anchor){auto Root=NewObject<USceneComponent>(Anchor);Anchor->SetRootComponent(Root);Root->RegisterComponent();Root->SetWorldLocation(ArenaModePosition(Player,{32,32}));auto Invoker=NewObject<UNavigationInvokerComponent>(Anchor);Invoker->SetGenerationRadii(2500.f,4500.f);Invoker->RegisterComponent();Pointer->NavAnchor=Anchor;}}
    auto& B=*Pointer;if(!Run()){ArenaRetireActors(this,B);return;}if(B.Wave!=Run()->wave){ArenaRetireActors(this,B);B.Wave=Run()->wave;}ReconcileBoard(B,Opponents);
    auto League=Arena->Mode==0?nullptr:static_cast<ei::arena::Tournament*>(Run());auto& Company=League?League->company(Player):*Run();Company.deploymentCheck=[this,Player](ei::arena::Point P){return PlacementError(Player,0,P).IsEmpty();};
}
void AEIArenaGameMode::StartRound(bool Expired){if(!Run()||Run()->stage!="prepare")return;OnlineRoundStarting();/* CL-491: every start, as the online one */Run()->arrangeForStart();auto Error=Run()->startBattle(Expired);if(!Error.empty()){Arena->Message=EIArenaText::T(Error);RefreshScreen();return;}std::vector<int> Players{0};if(Arena->Mode)Players=static_cast<ei::arena::Tournament*>(Run())->alivePlayers();/* Q-49 (owner 2026-11-29: decide; decided here): a board that did not load gets one rebuild; a board still
       missing, or one that could not make every fighter of its formations, does not count this round (no damage, no
       win, no life lost, Expedition replays the wave) instead of leaving the fight running for ever (AUD-2186b44)
       or letting the missing side decide it (AUD-71666e5). */
    const auto VoidBoard=[this](int32 Player,FEIArenaBoard* Failed){UE_LOG(LogTemp,Warning,TEXT("Arena: board %d could not be set up (%s); the round does not count for it"),Player,Failed?*FString::Printf(TEXT("%d fighters missing"),Failed->MissingFighters):TEXT("no battlefield"));
        if(Failed){Failed->bFighting=false;Failed->bFinished=true;}++Arena->VoidedBoards;Arena->ResultLeft=4;Arena->Message=EIArenaText::T(TEXT("The battlefield could not be prepared. This round does not count."));
        if(Player==0)Run()->voidRound();else if(Arena->Mode)static_cast<ei::arena::Tournament*>(Run())->voidBoard(Player);};
    for(int Player:Players){BuildBoard(Player,true);auto I=Arena->Boards.find(Player);if(I==Arena->Boards.end()||!I->second||Arena->FailBoardOnce==Player){Arena->FailBoardOnce=-1;BuildBoard(Player,true);I=Arena->Boards.find(Player);}
        const bool bNoBoard=I==Arena->Boards.end()||!I->second||Arena->FailBoard==Player;if(bNoBoard||I->second->MissingFighters>0||Arena->FailFighters==Player){VoidBoard(Player,bNoBoard?nullptr:I->second.get());continue;}auto& B=*I->second;B.bFighting=true;B.Time=0;B.LastDamageAt=0;for(auto& A:B.Actors)if(auto U=A->Unit.Get()){U->CustomTimeDilation=1;U->SetActorTickEnabled(true);U->GetCharacterMovement()->SetMovementMode(MOVE_Walking);if(auto AI=Cast<AEIUnitAI>(U->GetController())){AI->ScriptStop();AI->SetActorTickEnabled(true);}
        // arena_match.gd _spawn: every fighter stands on the board's NavGrid from the start, so one that has not moved yet
        // still blocks the others' routes (CL-186).
        if(auto Grid=UEIGridNav::Get(this);Grid&&Grid->AppliesTo(U))Grid->AddUnit(U);}}SaveRun();RoundFightBegins();RefreshScreen();}
void AEIArenaGameMode::FinishBoard(FEIArenaBoard& B,int32 Winner){if(B.bFinished)return;B.bFinished=true;B.bFighting=false;if(B.Effects)B.Effects->stop();TArray<AEIUnit*> BoardUnits;std::array<int,2> Survivors{};for(auto& A:B.Actors){if(auto U=A->Unit.Get()){BoardUnits.Add(U);U->Buffs.erase("arena_berserker");U->GetCharacterMovement()->StopMovementImmediately();if(auto AI=Cast<AEIUnitAI>(U->GetController())){AI->ScriptStop();AI->SetActorTickEnabled(false);}U->SetActorTickEnabled(false);
        if(U->IsAlive())Survivors[U->Side==1?0:1]+=ei::arena::playerDamage(A->Placement.Core.family,A->Placement.Core.rank,A->Placement.Core.family<0&&A->Placement.Core.id=="willowispm1");}}if(auto Spells=UEISpellSubsystem::Get(this))Spells->StopArenaCasters(BoardUnits);
    /* CL-476: each board's result by role (home 0 = the board's owner, visitor 1), for tallies of who wins. */{int32 Visitor=-2;if(Arena->Mode&&Run())for(const auto& Pair:static_cast<ei::arena::Tournament*>(Run())->pairings){if(Pair.a==B.Player)Visitor=Pair.ghost?-1:Pair.b;else if(Pair.b==B.Player)Visitor=Pair.a;}UE_LOG(LogTemp,Display,TEXT("EIArenaBoardResult round=%d board=%d visitor=%d winner=%d time=%.1f survivors=%d,%d"),Run()?Run()->wave:-1,B.Player,Visitor,Winner,B.Time,Survivors[0],Survivors[1]);}
    if(B.Player==0){Run()->resolve(Winner,B.Time,B.Damage,Survivors);if(Run()->stage=="won"||Run()->stage=="lost")UGameplayStatics::SetGlobalTimeDilation(this,1);/* AUD-b310cb4 */if(Arena->Mode==0){ei::arena::Value Profile;if(!EIArenaProfile::Settled(*Run(),&Profile)){Arena->Message=EIArenaText::T(TEXT("Could not write saves. Check free storage."));Profile=EIArenaProfile::Read();}Arena->UnlockedChallenge=int32(Profile.get("challenge").integer());}}else if(Arena->Mode)static_cast<ei::arena::Tournament*>(Run())->recordBoard(B.Player,Winner,Survivors);++Arena->RoundFinishes;Arena->ResultLeft=4;SaveRun();Arena->OnlineDirty=true;EndBoard(B,Winner);RefreshScreen();
}
void AEIArenaGameMode::EndBoard(FEIArenaBoard& B,int32 Winner)
{
    B.FxFinishRemaining=1.5;
    if(auto FX=AEIParticles::Find(this))FX->FinishArenaOwner(FEIArenaFxOwner(GetWorld(),B.Map.Get(),B.FxGeneration,B.Player));
    // CL-580: arena_pve_match.gd _stop_locomotion ends every living fighter's action with _set_action("idle"); before,
    // the unit stopped ticking with its run (or strike) clip still looping on the figure until the board was retired.
    for(auto& A:B.Actors)if(auto U=A->Unit.Get();U&&U->IsAlive())U->ForgetClipForCheck();
    PresentBoardEnd(B.Player,Winner);
}
void AEIArenaGameMode::DrainFinishedBoards(float DeltaSeconds)
{
    for(auto& Pair:Arena->Boards)if(Pair.second&&Pair.second->FxFinishRemaining>0){
        auto& B=*Pair.second;B.FxFinishRemaining=FMath::Max(0.0,B.FxFinishRemaining-double(DeltaSeconds));
        if(B.FxFinishRemaining<=0){if(auto FX=AEIParticles::Find(this))FX->RetireArenaOwner(FEIArenaFxOwner(GetWorld(),B.Map.Get(),B.FxGeneration,B.Player));OnlineDropReplays(B);}
    }
}
bool AEIArenaGameMode::SaveRun(){if(!Run()||Arena->bLanding||OnlineSession()||Arena->bOnlineRun)return false;FString Error;bool Saved=EIArenaSave::Write(Arena->Mode,*Run(),Error);if(Saved)++Arena->Saves;else Arena->Message=EIArenaText::T(*Error);return Saved;}
void AEIArenaGameMode::OpenArenaOptions()
{
	if (!Arena || !Arena->Screen) return;
	// _open_modal with the panel hidden: the menu's pause (online clocks run on), the board under a frozen frame.
	Arena->Screen->OpenModal(SEIArenaScreen::ModalOptions);
	TWeakObjectPtr<AEIArenaGameMode> Self(this);
	const bool bShown = EIOpenOwnOptions(this, OptionsPanel, MenuBox, MenuSaveload, MenuScrollbar, [Self]
	{
		// _options_closed: the modal closes, back to the board.
		if (AEIArenaGameMode* M = Self.Get()) if (M->Arena && M->Arena->Screen && M->Arena->Screen->Modal == SEIArenaScreen::ModalOptions) M->Arena->Screen->CloseModal();
	});
	if (!bShown) Arena->Screen->CloseModal();
}
void AEIArenaGameMode::Tick(float DeltaSeconds){AGameModeBase::Tick(DeltaSeconds);if(!Arena||Arena->bRetiring)return;EIWiki::Tick(GetWorld());/* AUD-4ee5a66: the wiki key's route, as the menu's and the campaign's */const float Frame=float(FApp::GetDeltaTime());Arena->FpsShown=Arena->FpsShown<=0?1.f/FMath::Max(Frame,.0001f):FMath::Lerp(Arena->FpsShown,1.f/FMath::Max(Frame,.0001f),FMath::Min(1.f,Frame*4));UpdateCamera();UpdateGhost();UpdateDeployGuide();double Now=FPlatformTime::Seconds();float Real=float(FMath::Min(.25,Now-Arena->LastReal));Arena->LastReal=Now;if(!Arena->PendingBoards.IsEmpty()&&(Arena->PendingBoardLeft-=Real)<=0.f){Arena->PendingBoardLeft=.25f;const int32 Next=Arena->PendingBoards[0];if(Run()&&Arena->Mode&&static_cast<ei::arena::Tournament*>(Run())->health(Next)<=0)Arena->PendingBoards.Remove(Next);else{{TGuardValue<bool> Queued(Arena->bBuildingQueued,true);BuildBoard(Next,false);}Arena->PendingBoards.Remove(Next);if(auto I=Arena->Boards.find(Next);I!=Arena->Boards.end()&&I->second){const bool Shown=Arena->bOverview||Next==Arena->Watched;if(auto MapActor=I->second->Map.Get())MapActor->SetActorHiddenInGame(!Shown);for(auto& A:I->second->Actors)if(auto U=A->Unit.Get())if(U->Figure)U->Figure->SetHiddenInGame(!Shown,true);}}}ArenaCorpseFalls(*Arena,DeltaSeconds);/* CL-586: every seat's fallen Horrors */
    /* PAR-529d868: the shown battle settles beside its corpse falls (arena_pve_match.gd), on every seat; its end shows the dock. */
    if(Arena->SettleLeft>0&&(OnlineSession()||(!Arena->bPaused&&!Arena->bMenu))&&(Arena->SettleLeft=FMath::Max(0.0,Arena->SettleLeft-double(DeltaSeconds)))<=0)RefreshScreen();if(OnlineGuest()){DrainFinishedBoards(DeltaSeconds);OnlineGuestTick(Real);SmokeTick();return;}if(Run()&&!Arena->bLanding&&(OnlineSession()||(!Arena->bPaused&&!Arena->bMenu))){
    // Each resolved board drains presentation on simulation time, even while
    // other boards still fight. Pause/Menu already gate this block above;
    // the separate result countdown below remains on real time.
    DrainFinishedBoards(DeltaSeconds);
    if(Run()->stage=="prepare"){AdvancePreparation(Real);if(Arena->Mode){auto Changed=static_cast<ei::arena::Tournament*>(Run())->advanceBots(Real);for(int Player:Changed)BuildBoard(Player,false);}if(Run()->elapseStage(Real,Arena->ResultLeft)||OnlineEveryoneReady())StartRound(true);}
    else if(Run()->stage=="fight"){std::vector<std::pair<FEIArenaBoard*,int>> Finished;for(auto& Pair:Arena->Boards){if(!Pair.second)continue;auto& B=*Pair.second;if(!B.bFighting||B.bFinished)continue;B.Time+=DeltaSeconds;SyncBoard(B);if(B.Effects)B.Effects->tick();std::array<int,2> Count{};for(auto& A:B.Actors)if(auto U=A->Unit.Get();U&&U->IsAlive()&&!ei::play::dyingHp(U->HP))++Count[U->Side==1?0:1];if(!Count[0]||!Count[1]||B.Time>=90||B.Time-B.LastDamageAt>=10)Finished.push_back({&B,Count[0]>0&&Count[1]==0?0:Count[1]>0&&Count[0]==0?1:-1});}for(auto Pair:Finished)FinishBoard(*Pair.first,Pair.second);}
    else if(Run()->stage=="result"&&(OnlineSession()||Arena->bOnlineRun||Arena->SettleLeft<=0)/* arena_pve_screen.gd: an offline result clock waits for the settle; a room's runs on */){if(Run()->elapseStage(Real,Arena->ResultLeft)){Run()->advance();OnlineRoundSettled();UGameplayStatics::SetGlobalTimeDilation(this,1);BuildBoards();SaveRun();RefreshScreen();}}
    if(ei::arena::autosaveDue(Run()->stage,Arena->SaveWait,Real))SaveRun();}
    OnlineHostTick(Real);SmokeTick();EIArenaShotsTick(this);
}
void AEIArenaGameMode::RefreshScreen(){PresentDefeat();if(Arena&&Arena->Screen)Arena->Screen->Refresh();}
void AEIArenaGameMode::Watch(int32 Player,bool Overview,bool ClearSelection){if(!Arena)return;if(Overview||Arena->PendingBoards.Contains(Player)){TGuardValue<bool> Now(Arena->bBuildingQueued,true);for(int32 Queued:TArray<int32>(Overview?Arena->PendingBoards:TArray<int32>{Player}))BuildBoard(Queued,false);}if(ClearSelection)OnlineWatch(Player,Overview);Arena->Watched=Arena->Boards.count(Player)?Player:0;if(ClearSelection){Arena->Selected=0;Arena->SelectedPlayer=Arena->Watched;Arena->PickedItem=0;}Arena->bOverview=Overview;if(auto Day=UEIDaylightSubsystem::Get(this))Day->SetSceneFogRange(Overview?250.f:300.f,Overview?300.f:420.f);if(auto I=Arena->Boards.find(Arena->Watched);I!=Arena->Boards.end()&&I->second)Map=I->second->Map.Get();if(Map){if(!Arena->Surround)Arena->Surround=MakeUnique<FEIArenaSurround>();Arena->Surround->Bind(this,Map,Overview);}for(auto& Pair:Arena->Boards)if(Pair.second){bool Shown=Overview||Pair.first==Arena->Watched;if(auto MapActor=Pair.second->Map.Get())MapActor->SetActorHiddenInGame(!Shown);for(auto& A:Pair.second->Actors)if(auto U=A->Unit.Get())if(U->Figure)U->Figure->SetHiddenInGame(!Shown,true);}UpdateCamera();RefreshScreen();}
void AEIArenaGameMode::UpdateCamera()
{
    if(!ArenaCamera||!Arena)return;
    auto Camera=ArenaCamera->GetCameraComponent();
    // UE5.8 horizon short-range AO assumes a perspective view vector. The
    // source160m top-down orthographic overview otherwise self-occludes the
    // snow in radial bands. Scope the adaptation to this camera/overview;
    // keep Lumen transport, PT, ordinary SSAO and all global CVars intact.
    if(Arena->bOverview&&!Arena->bOverviewAOActive){
        Arena->bOverviewAOPriorOverride=Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity;
        Arena->OverviewAOPriorIntensity=Camera->PostProcessSettings.LumenAmbientOcclusionIntensity;
        Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity=true;
        Camera->PostProcessSettings.LumenAmbientOcclusionIntensity=0;
        Arena->bOverviewAOActive=true;
    }else if(!Arena->bOverview&&Arena->bOverviewAOActive){
        Camera->PostProcessSettings.bOverride_LumenAmbientOcclusionIntensity=Arena->bOverviewAOPriorOverride;
        Camera->PostProcessSettings.LumenAmbientOcclusionIntensity=Arena->OverviewAOPriorIntensity;
        Arena->bOverviewAOActive=false;
    }
    FVector2D Size(1920,1080);if(auto Viewport=GetWorld()->GetGameViewport())Viewport->GetViewportSize(Size);
    const double K=ei::arena::ui::hudScale(Size.X,Size.Y);
    // Physical viewport pixels, the same contract as cameraView and
    // ProjectWorldLocationToScreen; battle_screen_rect does not follow the HUD.
    const auto Frame_=ei::arena::ui::battleScreenRect(Size.X,Size.Y,K);
    ei::arena::CameraRect Safe{Frame_.x,Frame_.y,Frame_.w,Frame_.h};
    if(Arena->Screen&&!Arena->bLanding){
        const auto Area=Arena->Screen->BattleAreaPixels();
        if(Area.IsSet())Safe={Area->Left,Area->Top,Area->Right-Area->Left,Area->Bottom-Area->Top};
        else if(Arena->bCameraFramed)return; // wait for the new Slate tree's layout
    }
    auto Near=[](double A,double B){return FMath::Abs(A-B)<.01;};
    const auto& Old=Arena->CameraSafe;
    if(Arena->bCameraFramed&&Arena->CameraViewport.Equals(Size,.01)&&Near(Old.x,Safe.x)&&Near(Old.y,Safe.y)&&Near(Old.width,Safe.width)&&Near(Old.height,Safe.height)
       &&Arena->CameraPan.Equals(Arena->CameraLastPan,.001)&&Near(Arena->CameraLastZoom,Arena->CameraZoom)&&Near(Arena->CameraLastYaw,Arena->CameraYaw)&&Near(Arena->CameraLastPitch,Arena->CameraPitch)
       &&Arena->CameraLastWatched==Arena->Watched&&Arena->bCameraWasOverview==Arena->bOverview)return;
    const auto View=ei::arena::cameraView(Size.X,Size.Y,Safe,Arena->CameraZoom,FMath::DegreesToRadians(Arena->CameraYaw),FMath::DegreesToRadians(Arena->CameraPitch),Arena->CameraPan.X,Arena->CameraPan.Y,Arena->bOverview,K);
    const auto Origin=Arena->bOverview?ei::arena::Point{0,0}:ei::arena::boardOrigin(Arena->Watched);
    ArenaCamera->SetActorLocation(FVector((View.position[0]+Origin.x)*100,(View.position[2]-Origin.y)*100,View.position[1]*100));
    const FVector Forward(-View.back[0],-View.back[2],-View.back[1]);ArenaCamera->SetActorRotation(Arena->bOverview?FRotator(-90,-90,0):Forward.Rotation());
    Camera->SetOrthoWidth(View.vertical*100*Size.X/FMath::Max(1.,Size.Y));Camera->SetOrthoFarClipPlane(View.farPlane*100);
    Arena->CameraLastPan=Arena->CameraPan;Arena->bCameraFramed=true;Arena->CameraViewport=Size;Arena->CameraSafe=Safe;Arena->CameraLastZoom=Arena->CameraZoom;Arena->CameraLastYaw=Arena->CameraYaw;
    Arena->CameraLastPitch=Arena->CameraPitch;Arena->CameraLastWatched=Arena->Watched;Arena->bCameraWasOverview=Arena->bOverview;
}
void AEIArenaGameMode::CameraInput(float Zoom,float Orbit,float Tilt){if(!Arena)return;if(Zoom!=0)Arena->CameraZoom=float(ei::arena::cameraZoomStep(Arena->CameraZoom,Zoom<0));Arena->CameraYaw+=Orbit;Arena->CameraPitch=FMath::Clamp(Arena->CameraPitch+Tilt,-16.f,41.f);UpdateCamera();}
bool AEIArenaGameMode::OnlineLost()const{return Arena&&!Arena->OnlineClosedText.IsEmpty();}
void AEIArenaGameMode::Action(const FString& Key,int32 Id){if(!Arena||Arena->bRetiring)return;
    /* PAR-bf91c63: a lost online game offers only the main menu; its projected tournament never resumes offline. */if(OnlineLost()&&Key!=TEXT("mainmenu")){Arena->bMenu=true;return;}if(OnlineAction(Key,Id))return;
    if(Key==TEXT("mainmenu")){SaveRun();UEILoadingScreen::OpenModeLevel(this,TEXT("game=menu"));return;}
    if(Key==TEXT("menu")){Arena->bMenu=!Arena->bMenu;UGameplayStatics::SetGamePaused(this,Arena->bMenu||Arena->bPaused);RefreshScreen();return;}
    if(Key==TEXT("options")){OpenArenaOptions();return;}
    if(Key==TEXT("online")){
        if(auto* Online=UEIArenaOnline::Get(this);Online&&!Online->Active()){
            Online->ArenaMode=Arena->Mode==2?2:1;
            Online->Commander=Arena->Commander;
            Online->AstralRoot=Arena->AstralRoot;
        }
        UEILoadingScreen::OpenModeLevel(this,TEXT("game=menu?EIOpenMultiplayer=1"));
        return;
    }
    if(Key==TEXT("pause")){Arena->bPaused=!Arena->bPaused;UGameplayStatics::SetGamePaused(this,Arena->bMenu||Arena->bPaused);RefreshScreen();return;}
    if(Key==TEXT("speed")){Arena->Speed=Arena->Speed<2?2:1;if(!EIArenaPreferences::Remember(int32(Arena->Speed),Arena->Commander,Arena->Mode))Arena->Message=EIArenaText::T(TEXT("Could not write saves. Check free storage."));ApplyBattleSpeed();RefreshScreen();return;}
    if(Key==TEXT("new")){SaveRun();Arena->bLanding=true;Arena->bMenu=false;Arena->bPaused=false;UGameplayStatics::SetGamePaused(this,true);UGameplayStatics::SetGlobalTimeDilation(this,1);for(auto& Pair:Arena->Boards)if(Pair.second)for(auto& A:Pair.second->Actors)if(auto U=A->Unit.Get()){U->SetActorTickEnabled(false);if(auto C=U->GetController())C->SetActorTickEnabled(false);}RefreshScreen();return;}
    if(Key==TEXT("save")){SaveRun();RefreshScreen();return;}if(!Run())return;auto& R=*Run();std::string Error;bool Changed=false;
    // The screen's company actions, every seat's (CompanyAction, CL-490): the local run answers at once.
    ei::arena::RunOps Ops(R);
    if(!CompanyAction(Key,Id,R,Ops,Changed))
    {
        if(Key==TEXT("reward")){Error=R.chooseReward(Id);Changed=Error.empty();}
        else if(Key==TEXT("advance")){R.advance();Changed=true;}
        else if(Key==TEXT("start")){StartRound();return;}
        Arena->Message=Error.empty()?FString():EIArenaText::T(Error);
    }
    // The local run's board and save follow its change (an online seat's come with the host's state).
    if(Changed){if(R.stage=="prepare"||R.stage=="reward")BuildBoard(0,false);Watch(Arena->Watched,Arena->bOverview,false);SaveRun();}RefreshScreen();
}
bool AEIArenaGameMode::CompanyAction(const FString& Key,int32 Id,ei::arena::Run& Own,ei::arena::CompanyOps& Ops,bool& bChanged)
{
    ei::arena::Run* League=Run();
    if(!Arena||!League)return false;
    ei::arena::ScreenPicks Picks{Arena->PickedItem,Arena->Selected,Arena->SelectedPlayer,Arena->Watched};
    const ei::arena::Run& Watched=Arena->Mode||OnlineSession()?static_cast<ei::arena::Tournament&>(*League).company(Arena->Watched):Own;
    const auto Outcome=ei::arena::companyAction(std::string(TCHAR_TO_UTF8(*Key)),Id,Picks,Own,Watched,League->stage=="prepare",Ops);
    if(!Outcome.handled)return false;
    Arena->PickedItem=Picks.item;Arena->Selected=Picks.selected;Arena->SelectedPlayer=Picks.selectedPlayer;
    if(Key==TEXT("buy"))++Arena->RecruitClicks;
    if(Key==TEXT("arrange"))++Arena->FormationChanges;
    Arena->Message=Outcome.error.empty()?FString():EIArenaText::T(Outcome.error);
    bChanged=Outcome.changed;
    return true;
}
void FEIArenaState::ClearPieceSelection()
{
    Selected = 0;
    SelectedPlayer = Watched;
    if (Screen) Screen->ClearSelectionUi();
}

void AEIArenaGameMode::WorldClick(const FVector& WorldPoint,AEIUnit* Picked){if(!Run()||Arena->bLanding)return;
    // Source ArenaPveField._map_player / ArenaPveScreen._show_player: choose
    // a living company from the192m overview before any unit/deployment action.
    // Per-board half-open bounds preserve seams and reject outside clicks.
    if(Arena->bOverview){for(const auto& Pair:Arena->Boards)if(Pair.second){
        if(Pair.first>0&&Arena->Mode&&static_cast<ei::arena::Tournament*>(Run())->health(Pair.first)<=0)continue;
        const auto Local=ei::arena::boardLocal(Pair.first,{WorldPoint.X/100,-WorldPoint.Y/100});
        if(Local.x>=0&&Local.x<64&&Local.y>=0&&Local.y<64){Arena->Selected=0;Arena->SelectedPlayer=0;Arena->PickedItem=0;Watch(Pair.first,false);break;}
    }
    return;}
    // ArenaPveScreen._on_unit_picked / _place, one rule for the offline run and every online seat (CL-484; before,
    // the online seats had a second copy of this click, and only it looked for the nearest clear point, so offline a click beside
    // another piece or the edge was refused: CL-482). A seat differs only in how a decided swap or deployment is
    // applied: the offline run changes its own company and saves; an online seat sends it to the host (transport).
    auto* Online=OnlineSession()?Arena->Online.Get():nullptr;
    const ei::arena::Run* Own=Online?&static_cast<ei::arena::Tournament*>(Run())->company(0):Run();
    const auto Apply=[this,Online](const TCHAR* Kind,ei::arena::Value::Array Args)->FString{
        if(Online){Online->Command(Kind,MoveTemp(Args));return FString();}
        const int Uid=int(Args[0].integer());
        const std::string Error=FCString::Strcmp(Kind,TEXT("swap"))==0?Run()->swapFromBench(Uid,int(Args[1].integer())):Run()->deploy(Uid,ei::arena::Point{Args[1].number(),Args[2].number()});
        if(!Error.empty())return EIArenaText::T(Error);
        BuildBoard(0,false);SaveRun();return FString();};
    FEIArenaBoard* B=BoardFor(Picked);
    if(Picked&&B&&B->Player==0)for(const auto& A:B->Actors)if(A->Unit.Get()==Picked&&A->Placement.Core.team==0){
        const int32 Uid=A->Placement.Core.uid;
        const ei::arena::Entry* Chosen=Own->unit(Arena->Selected);
        if(Chosen&&!Chosen->deployed&&Chosen->uid!=Uid){
            // A reserve creature swapped onto the board ends the selection (CL-185).
            Arena->Message=Apply(TEXT("swap"),{Chosen->uid,int(Uid)});
            if(Arena->Message.IsEmpty())Arena->ClearPieceSelection();
            RefreshScreen();}
        else Action(TEXT("select"),Uid);
        return;}
    if(Arena->Watched!=0||Arena->SelectedPlayer!=0||Arena->Selected<=0)return;
    const ei::arena::Point P=ei::arena::boardLocal(0,{WorldPoint.X/100,-WorldPoint.Y/100});
    const int32 Uid=Arena->Selected;
    Arena->IgnorePlacementUid=Uid;
    // The nearest clear point, else the clicked point's own error.
    double X=P.x,Y=P.y;
    const bool bFound=ei::arena::ui::placementPoint(P.x,P.y,[this,Uid](double Cx,double Cy){return PlacementError(0,Uid,ei::arena::Point{Cx,Cy}).IsEmpty();},X,Y);
    const FString Placement=bFound?FString():PlacementError(0,Uid,P);
    Arena->IgnorePlacementUid=0;
    Arena->Message=Placement.IsEmpty()?Apply(TEXT("deploy"),{int(Uid),X,Y}):Placement;
    // A creature put down ends the selection (_clear_selection), its ghost with it.
    if(Arena->Message.IsEmpty()){++Arena->FormationChanges;Arena->ClearPieceSelection();}
    RefreshScreen();
}
