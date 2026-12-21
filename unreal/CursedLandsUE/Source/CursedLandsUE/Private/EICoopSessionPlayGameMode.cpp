#include "EICoopSessionPlayGameMode.h"
#include "EILmp.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionPlayerController.h"
#include "EIServer.h"
#include "EITravelMap.h"
#include "EIPlayerController.h"
#include "EICampaignSubsystem.h"
#include "EIGameData.h"
#include "EICoopSessionIdentity.h"
#include "EIOptions.h"
#include "EIBriefings.h"
#include "EIFormats_coopguest.h"
#include "Engine/World.h"
#include "Engine/GameInstance.h"
#include "EngineUtils.h"
#include "EIUnit.h"
#include "Engine/NetConnection.h"
#include "Kismet/GameplayStatics.h"

AEICoopSessionPlayGameMode::AEICoopSessionPlayGameMode()
{
    bUseSeamlessTravel=true;
    // AEIPlayGameMode supplies real camera/HUD for authenticated local host.
    // Default remote endpoint never inherits normal gameplay input handlers.
    PlayerControllerClass=AEICoopSessionPlayerController::StaticClass();
}
void AEICoopSessionPlayGameMode::InitGame(const FString& MapName,const FString& Options,FString& Error)
{
    // Register before the real map/scripts create their first authority unit.
    // The pre-initialization handler also covers unfinished deferred actors.
    if(EICoopSessionIdentity::GameplayRequested() && GetNetMode()!=NM_Client)InstallAuthorityUnitIsolation();
    Super::InitGame(MapName,Options,Error);if(!Error.IsEmpty())return;
    auto Session=UEICoopSessionSubsystem::Get(this);
    const bool bContinues=!UGameplayStatics::ParseOption(Options,TEXT("EILoad")).IsEmpty() || !UGameplayStatics::ParseOption(Options,TEXT("EITravel")).IsEmpty();
    if(!Session || (bContinues && !EICoopSessionIdentity::MenuSession()) ||
        !Session->AdoptNewCampaignWorld(GetWorld(),UGameplayStatics::ParseOption(Options,TEXT("EICoopWorldLease")),Error))
    {if(Error.IsEmpty())Error=TEXT("new campaign requires the active server world lease");return;}
    auto Data=UEIGameDataSubsystem::Get(this);auto Campaign=UEICampaignSubsystem::Get(this);
    if(!Data || !Data->IsOpen() || !Campaign || (!bContinues && !Campaign->BeginNewCampaign(Data->CampaignId())))
    {Error=TEXT("new campaign story context is unavailable");Session->AbortWorldStart(GetWorld(),Error);}
}
void AEICoopSessionPlayGameMode::KeepHostControllerFirst()
{
    // The campaign's code reads the first controller as the player's. A guest's
    // controller carried through a zone change must not take that place.
    TArray<APlayerController*> Remote;
    for(auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
        if(auto PC=It->Get();PC && !PC->IsLocalController())Remote.Add(PC);
    for(auto PC:Remote){GetWorld()->RemoveController(PC);GetWorld()->AddController(PC);}
}
void AEICoopSessionPlayGameMode::BindHostController()
{
    KeepHostControllerFirst();
    auto Local=GetGameInstance()?Cast<AEIPlayerController>(GetGameInstance()->GetFirstLocalPlayerController(GetWorld())):nullptr;
    if(NativeWorldBuilt && Local && Local->GetPawn() && Local->GetWorld()==GetWorld())BindPlayerController(Local);
}
void AEICoopSessionPlayGameMode::StartPlay()
{
    Super::StartPlay();
    if (CampaignStartupRejected()) return;
    NativeWorldBuilt=true;
    PausedService=FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this,&AEICoopSessionPlayGameMode::ServiceWhilePaused));
    if(EICoopSessionIdentity::MenuSession())BindHostController();
    TryCompleteWorld();
}
void AEICoopSessionPlayGameMode::OnCampaignStartupRejected(const FString& Error)
{
    if (auto* Session = UEICoopSessionSubsystem::Get(this))
        Session->AbortWorldStart(GetWorld(), Error);
}

void AEICoopSessionPlayGameMode::TryCompleteWorld()
{
    if(!NativeWorldBuilt || Completed)return;
    auto Session=UEICoopSessionSubsystem::Get(this);if(!Session)return;
    if(Session->WorldPhase()!=EEICoopSessionWorldPhase::Loading)return;
    // Controller replacement may complete after StartPlay, or before it.
    bool HostBound=false;
    for(auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
    {int64 HumanOwner=-1;if(Session->ReadOwner(It->Get(),HumanOwner) && HumanOwner==0 && (Cast<AEIPlayerController>(It->Get()) || (EICoopSessionIdentity::GameplayRequested() && Cast<AEICoopSessionPlayerController>(It->Get()))))HostBound=true;}
    if(!HostBound)return;
    FString Error;Completed=Session->CompleteNewCampaignWorld(this,Error);
    if(!Completed)Session->AbortWorldStart(GetWorld(),Error);
}
void AEICoopSessionPlayGameMode::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    if (CampaignStartupRejected()) return;
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->TickGameplay(this,DeltaSeconds);
    // Session._clock_options_changed: the shared clock switched off runs the world again at normal
    // speed (AUD-93ee3bd). A session hold is not the clock's.
    const bool bClock=ClockOn(this);
    if(bClockWasOn && !bClock && !bSessionHold){
        if(auto* Campaign=UEICampaignSubsystem::Get(this))Campaign->FieldSpeed=0;
        if(APlayerController* Host=GetWorld()->GetFirstPlayerController(); Host && Host->IsPaused())Host->SetPause(false);
        ++ClockResets;
    }
    bClockWasOn=bClock;
    const double Now=GetWorld()->GetRealTimeSeconds();if(Now<NextService)return;NextService=Now+1;
    TryCompleteWorld();
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->ServiceLobby(GetWorld());
}
TSubclassOf<APlayerController> AEICoopSessionPlayGameMode::GetPlayerControllerClassToSpawnForSeamlessTravel(APlayerController* Previous)
{
    if(EICoopSessionIdentity::GameplayRequested() && !EICoopSessionIdentity::MenuSession())return AEICoopSessionPlayerController::StaticClass();
    return Previous && Previous->IsLocalController() && !Previous->GetNetConnection()?
        AEIPlayerController::StaticClass():AEICoopSessionPlayerController::StaticClass();
}
void AEICoopSessionPlayGameMode::HandleSeamlessTravelPlayer(AController*& Controller)
{
    auto Session=UEICoopSessionSubsystem::Get(this);auto Old=Cast<APlayerController>(Controller);
    const uint64 Ticket=Session?Session->CaptureTravelController(Old):0;
    if(!Ticket){if(Controller)Controller->Destroy();Controller=nullptr;return;}
    // UE ALWAYS replaces the controller here, including same-class remotes;
    // SwapPlayerControllers transfers the owning UNetConnection/Player first.
    Super::HandleSeamlessTravelPlayer(Controller);
    auto Current=Cast<APlayerController>(Controller);
    if(!Session->RestoreTravelController(Ticket,Current))
    {if(Current)Current->Destroy();Controller=nullptr;return;}
    int64 HumanOwner=-1;
    if(Session->ReadOwner(Current,HumanOwner) && HumanOwner==0)
    {
        InitializeHUDForPlayer(Current);HandleStartingNewPlayer(Current);
        if(EICoopSessionIdentity::MenuSession())BindHostController();
    }
    TryCompleteWorld();
}
void AEICoopSessionPlayGameMode::InitializeHUDForPlayer_Implementation(APlayerController* Controller)
{
    if(EIServer::Requested())return;
    auto Session=UEICoopSessionSubsystem::Get(this);int64 HumanOwner=-1;
    if(Session && Session->ReadOwner(Controller,HumanOwner) && HumanOwner==0 && Cast<AEIPlayerController>(Controller))
        Super::InitializeHUDForPlayer_Implementation(Controller);
}
void AEICoopSessionPlayGameMode::HandleStartingNewPlayer_Implementation(APlayerController* Controller)
{
    auto Session=UEICoopSessionSubsystem::Get(this);int64 HumanOwner=-1;
    if(Session && Session->ReadOwner(Controller,HumanOwner) && HumanOwner==0 && Cast<AEIPlayerController>(Controller))
        Super::HandleStartingNewPlayer_Implementation(Controller);
}
void AEICoopSessionPlayGameMode::PreLogin(const FString& Options,const FString& Address,const FUniqueNetIdRepl& Id,FString& Error)
{
    Super::PreLogin(Options,Address,Id,Error);if(!Error.IsEmpty())return;
    if(EIServer::Requested() && bEnding) {
        Error=EICoopSessionIdentity::RefusalError(uint8(EEICoopSessionReply::NotReady));
        return;
    }
    auto Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || !Session->HasPendingCapacity())Error=EICoopSessionIdentity::RefusalError(uint8(EEICoopSessionReply::Capacity));
    if(Error.IsEmpty())EICoopSessionIdentity::CheckLogin(this,Options,Address,Error);
}
void AEICoopSessionPlayGameMode::PostLogin(APlayerController* Controller)
{
    Super::PostLogin(Controller);
    auto Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || !Session->RegisterRemote(Cast<AEICoopSessionPlayerController>(Controller)))
        if(auto Connection=Controller?Controller->GetNetConnection():nullptr)Connection->Close();
}
void AEICoopSessionPlayGameMode::Logout(AController* Controller)
{
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->Disconnect(Controller);Super::Logout(Controller);
}
bool AEICoopSessionPlayGameMode::ServiceWhilePaused(float DeltaSeconds)
{
    UWorld* World=GetWorld();
    // Nothing should kill an absent party. Pause the simulation (including
    // held quest zones), never the net driver or the admission timeout.
    if(EIServer::Requested() && World && Completed && !World->IsInSeamlessTravel() && !CampaignStartupRejected()) {
        auto* Session=UEICoopSessionSubsystem::Get(this);
        auto* Local=GetGameInstance()->GetFirstLocalPlayerController(World);
        if(Session && Local && Session->GameplayReady() && !Session->HoldingWorld()) {
            const bool bEmpty=Session->Connected()==0;
            if(bEmpty && bEnding && EndingStage==TEXT("credits")) {
                EIServer::Log(TEXT("campaign complete"));
                FPlatformMisc::RequestExit(false);
                return false;
            }
            bHadPlayers |= !bEmpty;
            if(bServerIdle!=bEmpty && !PresentationHoldsWorld()) {
                if(bEmpty && bHadPlayers && Session->RetryServerCampaign(*this))return true;
                TGuardValue<bool> Permit(bSessionHold,true);
                // Rejoining an open map transfers the choice to the new
                // leader. The simulation remains paused until they choose.
                const bool bPause=bEmpty || (TravelMap && TravelMap->IsOpen());
                if(World->IsPaused()==bPause || Local->SetPause(bPause)) {
                    bServerIdle=bEmpty;
                    if(bEmpty && bHadPlayers && AllowsCampaignPersistence() && !HasPendingTravel())
                        EIServer::Log(QuickSave()?TEXT("saved on idle"):TEXT("could not save on idle"));
                    EIServer::Log(bEmpty?TEXT("idle"):TEXT("resumed"));
                }
            }
            if(World->IsPaused()) {
                const double Now=World->GetRealTimeSeconds();
                if(Now>=NextService){NextService=Now+1;Session->ServiceLobby(World);}
                if(bServerIdle)return true;
            }
        }
    }
    if(!World || !World->IsPaused() || CampaignStartupRejected())return true;
    ++PausedServiceTicks;
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->TickGameplay(this,DeltaSeconds);
    return true;
}
void AEICoopSessionPlayGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
    if(PausedService.IsValid()){FTSTicker::GetCoreTicker().RemoveTicker(PausedService);PausedService.Reset();}
    if(AuthorityUnitSpawnHandle.IsValid()) {
        GetWorld()->RemoveOnActorPreSpawnInitialization(AuthorityUnitSpawnHandle);AuthorityUnitSpawnHandle.Reset();
    }
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->ReleaseWorld(GetWorld());Super::EndPlay(Reason);
}

bool AEICoopSessionPlayGameMode::AllowsCampaignPersistence() const {
    // The first session gameplay slice has no durable ownership save schema.
    // Autosaves skip and the menu's save is locked by the rule of the quick keys (CL-994).
    if(AEICampaignViewController::FieldQuickRefusal(true,UEICoopSessionSubsystem::QuickFacts(this,0)))return false;
    return !EICoopSessionIdentity::GameplayRequested() || EICoopSessionIdentity::MenuSession();
}
bool AEICoopSessionPlayGameMode::AllowsCampaignLoad() const {
    // Session._may_load: lmp.is_empty(). An LMP quest keeps its network characters; a campaign
    // load would end the quest for every player.
    return !AEICampaignViewController::FieldQuickRefusal(false,UEICoopSessionSubsystem::QuickFacts(this,0));
}
bool AEICoopSessionPlayGameMode::AllowsCampaignTravel() const {
    return !EICoopSessionIdentity::GameplayRequested() || EICoopSessionIdentity::MenuSession();
}
bool AEICoopSessionPlayGameMode::ClockOn(const UObject* WorldContext) {
    const bool bClock=EIServer::Requested()?EIServer::Settings().bAllowPause:EIOptions::Get("coop_clock")==1;
    return ei::coopguest::sharedClock(EICoopSessionIdentity::MenuSession(), bClock,
        UEIBriefingSubsystem::IsVillage(WorldContext));
}
bool AEICoopSessionPlayGameMode::SetPause(APlayerController* Controller,FCanUnpause CanUnpauseDelegate) {
    // GameHUD._open_menu: a network game's screens never stop the shared world;
    // only the clock dial does, with the shared clock on (coop_clock, LMP alike: AUD-93ee3bd, GitHub #281).
    if(EICoopSessionIdentity::MenuSession() && !bSessionHold && !(bClockKey && ClockOn(this)))return false;
    return Super::SetPause(Controller,CanUnpauseDelegate);
}
bool AEICoopSessionPlayGameMode::CanOpenCampaignLevel() const {
    if(!EICoopSessionIdentity::MenuSession())return Super::CanOpenCampaignLevel();
    const auto Session=UEICoopSessionSubsystem::Get(this);FString Error;
    return Session && Session->CanTravelWorld(this,Error);
}
bool AEICoopSessionPlayGameMode::OpenCampaignLevel(const FString& Options,TFunction<void()> Accepted) {
    // Every player goes along: the session's world changes, not this process's.
    auto Session=UEICoopSessionSubsystem::Get(this);FString Error;
    if(!EICoopSessionIdentity::MenuSession())return Super::OpenCampaignLevel(Options,MoveTemp(Accepted));
    FString Rest=Options;Rest.RemoveFromStart(TEXT("game=play?"));
    if(!Session || !Session->TravelWorld(this,Rest,Error,MoveTemp(Accepted))) {
        UE_LOG(LogTemp,Warning,TEXT("Session world change refused: %s"),*Error);return false;
    }
    return true;
}

void AEICoopSessionPlayGameMode::IsolateAuthorityUnit(AActor* Actor) {
    if(auto Unit=Cast<AEIUnit>(Actor);Unit && Unit->GetWorld()==GetWorld()) {
        Unit->SetReplicates(false);Unit->SetReplicateMovement(false);
    }
}
void AEICoopSessionPlayGameMode::InstallAuthorityUnitIsolation() {
    if(AuthorityUnitSpawnHandle.IsValid() || !HasAuthority() || GetNetMode()==NM_Client)return;
    AuthorityUnitSpawnHandle=GetWorld()->AddOnActorPreSpawnInitialization(FOnActorSpawned::FDelegate::CreateUObject(this,&AEICoopSessionPlayGameMode::IsolateAuthorityUnit));
    for(TActorIterator<AEIUnit> It(GetWorld());It;++It)IsolateAuthorityUnit(*It);
}
