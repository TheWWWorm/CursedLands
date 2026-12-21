#include "EICoopSessionGameMode.h"
#include "EICoopWorldStartSmoke.h"
#include "EICoopSessionGameplayProbe.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "EICoopFrontend.h"
#include "EIServer.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/NetConnection.h"
#include "Engine/GameInstance.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"

AEICoopSessionGameMode::AEICoopSessionGameMode()
{
    PlayerControllerClass=AEICoopSessionPlayerController::StaticClass();
    DefaultPawnClass=nullptr;HUDClass=nullptr;PrimaryActorTick.bCanEverTick=true;
}
void AEICoopSessionGameMode::InitGame(const FString& MapName,const FString& Options,FString& ErrorMessage)
{
    Super::InitGame(MapName,Options,ErrorMessage);if(!ErrorMessage.IsEmpty())return;
    // This explicit URL class is a new-session lobby only. Normal solo loading
    // is untouched, and old archives never acquire ownership by inference.
    if(!UGameplayStatics::ParseOption(Options,TEXT("EILoad")).IsEmpty())
    {ErrorMessage=TEXT("session requires explicit new-session decision for legacy saves");return;}
    const auto Session=UEICoopSessionSubsystem::Get(this);if(!Session){ErrorMessage=TEXT("native session subsystem unavailable");return;}
    FString Name=Session->LocalIdentity(GetGameInstance()->GetFirstGamePlayer());
    if(EIServer::Requested()) {
        auto* Frontend=UEICoopFrontend::Get(this);
        if(!Frontend || !Frontend->PrepareServer(GetWorld(),ErrorMessage)) {EIServer::Fail(ErrorMessage);return;}
        Name=EIServer::Settings().Name;
    } else FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionName="),Name);
    if(Name.TrimStartAndEnd().IsEmpty())
    {ErrorMessage=TEXT("native session requires explicit local identity");return;}
    const FString CapacityText=UGameplayStatics::ParseOption(Options,TEXT("EICoopCapacity"));
    // The local controller holds the existing authority slot, but no character.
    const int32 Capacity=EIServer::Requested()?1+EIServer::Settings().MaxPlayers:CapacityText.IsEmpty()?6:FCString::Atoi(*CapacityText);
    if((!CapacityText.IsEmpty() && !CapacityText.IsNumeric()) || Capacity<1 || Capacity>6)
    {ErrorMessage=TEXT("native session capacity outside1..6");return;}
    FEICoopManifest Manifest;if(!EICoopSessionIdentity::Manifest(this,Manifest,ErrorMessage))return;
    ei::cooprost::Document Roster;Roster.characters.push_back({ei::cooprost::Host,
        {TCHAR_TO_UTF8(*Name),TCHAR_TO_UTF8(*Name.ToLower()),TCHAR_TO_UTF8(*Name.TrimStartAndEnd().ToLower())},"",false});
    // Diagnostic fixture reserves historical owners, never fake connections.
    // The guest still receives its durable owner only from the normal kernel.
    if(FParse::Param(FCommandLine::Get(),TEXT("EICoopSessionProbeReservedHistory"))) {
        FString Probe;if(!FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionGameplayProbe="),Probe) || Probe.IsEmpty()){ErrorMessage=TEXT("reserved history requires the isolated session probe");return;}
        for(int64 Id=1;Id<=8;++Id){const auto Label="historical"+std::to_string(Id);Roster.characters.push_back({ei::cooprost::Owner{Id},{Label,Label,Label},"Human Mercenary Warrior",true});}
    }
    Session->ConfigureServer(GetWorld(),Manifest,Roster,Capacity,ErrorMessage);
}
void AEICoopSessionGameMode::PreLogin(const FString& Options,const FString& Address,const FUniqueNetIdRepl& UniqueId,FString& ErrorMessage)
{
    Super::PreLogin(Options,Address,UniqueId,ErrorMessage);if(!ErrorMessage.IsEmpty())return;
    auto Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || !Session->HasPendingCapacity())ErrorMessage=EICoopSessionIdentity::RefusalError(uint8(EEICoopSessionReply::Capacity));
    if(ErrorMessage.IsEmpty())EICoopSessionIdentity::CheckLogin(this,Options,Address,ErrorMessage);
    // Deliberate player Host action controls normal UE bind/address choices.
    // Automated launchers bind127.0.0.1; no custom socket driver is introduced.
}
void AEICoopSessionGameMode::PostLogin(APlayerController* Controller)
{
    Super::PostLogin(Controller);auto Session=UEICoopSessionSubsystem::Get(this);if(!Session)return;
    if(Controller->GetNetConnection())
    {
        if(!Session->RegisterRemote(Cast<AEICoopSessionPlayerController>(Controller)))Controller->GetNetConnection()->Close();
    }
    else Session->BindLocalHost(Controller);
}
void AEICoopSessionGameMode::Logout(AController* Controller)
{
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->Disconnect(Controller);Super::Logout(Controller);
}
void AEICoopSessionGameMode::InitializeHUDForPlayer_Implementation(APlayerController*)
{
    // Roster-only lobby has no Canvas HUD. The base implementation sends
    // ClientSetHUD(nullptr), which attempts SpawnActor with a null class.
    // The destination play mode installs its normal owner-gated HUD.
}
void AEICoopSessionGameMode::StartPlay()
{
    if(EIServer::Requested()) {
        if(IsEngineExitRequested())return;
        auto* Session=UEICoopSessionSubsystem::Get(this);
        if(!Session || !Session->HostRoster()) {EIServer::Fail(TEXT("could not initialize lobby"));return;}
        GEngine->SetMaxFPS(30);
        UWorld* World=GetWorld();
        World->URL.Port=EIServer::Settings().Port;
        if(!World->Listen(World->URL)) {EIServer::Fail(TEXT("could not bind server port"));return;}
    }
    Super::StartPlay();if(auto Session=UEICoopSessionSubsystem::Get(this))
        for(auto It=GetWorld()->GetPlayerControllerIterator();It;++It)
            if(auto Controller=It->Get();Controller && Controller->IsLocalController() && !Controller->GetNetConnection())Session->BindLocalHost(Controller);
    if(auto Session=UEICoopSessionSubsystem::Get(this);Session && Session->BindNewCampaignStart(this)){EICoopWorldStartSmoke::Begin(Session);FEICoopSessionGameplayProbe::Begin(Session);}
    if(auto Frontend=UEICoopFrontend::Get(this)){
        Frontend->LobbyWorldBegan(GetWorld());
        if(!EIServer::Requested() && EICoopSessionIdentity::MenuSession())if(auto PC=GetWorld()->GetFirstPlayerController()){PC->bShowMouseCursor=true;FInputModeUIOnly Mode;PC->SetInputMode(Mode);}
    }
}
void AEICoopSessionGameMode::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);const double Now=GetWorld()->GetRealTimeSeconds();if(Now<NextService)return;NextService=Now+1;
    if(auto Session=UEICoopSessionSubsystem::Get(this)) {
        Session->ServiceLobby(GetWorld());
        if(EIServer::Requested() && !IsEngineExitRequested()) {
            auto* Controller=GetGameInstance()->GetFirstLocalPlayerController(GetWorld());
            if(Session->CanStart(Controller)) {
                FString Error;
                if(!Session->RequestStart(Controller,Error))EIServer::Fail(Error);
            }
        }
    }
}
void AEICoopSessionGameMode::EndPlay(const EEndPlayReason::Type Reason)
{
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->ReleaseWorld(GetWorld());Super::EndPlay(Reason);
}
