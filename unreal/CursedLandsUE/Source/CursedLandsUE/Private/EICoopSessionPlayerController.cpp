#include "EICoopSessionPlayerController.h"
#include "EIMods.h"
#include "EICoopZoneAhead.h"
#include "EICoopDb.h"
#include "EILmp.h"
#include "EICoopSessionSubsystem.h"
#include "EICoopSessionIdentity.h"
#include "Engine/World.h"
#include "Engine/NetConnection.h"
#include "Misc/CommandLine.h"
#include "EICoopState.h"
#include "EICoopSessionGameplayProbe.h"
#include "EICoopFrontend.h"
#include "EIText.h"
#include "EICoopGuest.h"
#include "EICameraPawn.h"
#include "EICoopHudState.h"
#include "EICamp.h"
#include "EITravelMap.h"
#include "EIWiki.h"

AEICoopSessionPlayerController::AEICoopSessionPlayerController()
{
    bReplicates=true;PrimaryActorTick.bCanEverTick=true;
    CreateDefaultSubobject<UEILmpLink>(TEXT("EILmpLink"));
}
void AEICoopSessionPlayerController::BeginPlay()
{
    Super::BeginPlay();
    if(GetNetMode()!=NM_Client || !IsLocalController())return;

    SetIgnoreMoveInput(true);SetIgnoreLookInput(true);bAutoManageActiveCameraTarget=false;
    FInputModeUIOnly Mode;SetInputMode(Mode); // No gameplay controls before a real world baseline.
    FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionCharacter="),LocalCharacter);
    FString Error;ManifestReady=EICoopSessionIdentity::Manifest(this,LocalManifest,Error);
    CoopClient->ManifestReady=ManifestReady;CoopClient->Manifest=LocalManifest;
    FString ProbeOutput;CoopClient->Probe=FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionGameplayProbe="),ProbeOutput) && !ProbeOutput.IsEmpty();
    if(!ManifestReady){Failed=true;UE_LOG(LogTemp,Display,TEXT("Session manifest unavailable: %s"),*Error);return;}
    // An explicit test value only. Future normal Host/Join supplies selected
    // identity before travel; no OS nickname, side or controller ID is used.
    if(auto Session=UEICoopSessionSubsystem::Get(this))SetSessionIdentity(Session->LocalIdentity(GetLocalPlayer()));
    if(auto Frontend=UEICoopFrontend::Get(this);Frontend && EICoopSessionIdentity::MenuSession()){
        LocalCharacter=Frontend->PendingCharacter();Frontend->GuestWorldBegan(this);
        bShowMouseCursor=true;
    }
    FString Name;if(FParse::Value(FCommandLine::Get(),TEXT("EICoopSessionName="),Name))SetSessionIdentity(Name);
}
bool AEICoopSessionPlayerController::SetSessionIdentity(const FString& Name)
{
    const std::string Encoded=TCHAR_TO_UTF8(*Name);
    if(!IsLocalController() || Name.TrimStartAndEnd().IsEmpty() || !ei::coopv4::validText(Encoded))return false;
    LocalName=Name;return true;
}
void AEICoopSessionPlayerController::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    // World simulation is disabled at BeginPlay and each actual map adoption.
    // Do not allocate/copy the whole subsystem/actor inventory every frame.
    if(GetNetMode()==NM_Client && IsLocalController())FEICoopSessionGameplayProbe::Client(*this,DeltaSeconds);
    if(GetNetMode()==NM_Client && IsLocalController() && EICoopSessionIdentity::MenuSession()){
        // The wiki's panel and its F7 key live on this world as on the host's (AEIPlayerController::PlayerTick):
        // a guest's play world has neither that controller nor a game mode, so its F7 never opened the wiki (CL-420).
        EIWiki::Tick(GetWorld());
        ApplyGuestView();
        FlushGuestPanelDetails();
        TickGuestPresentation(DeltaSeconds);
        TickGuestAim();
        TickGuestKeys(DeltaSeconds);
        // The route map's cover ends in AEITravelMap::Tick, as the host's (CL-367).
    }
    // CoopDb: an admitted joiner's digests; the host's rows in parts.
    if(GetNetMode()==NM_Client && IsLocalController() && !Failed && ClientRoster.ready())EICoopDb::GuestTick(this);
    // Reset world-fenced lanes before selecting any staged bulk part index.
    if(GetNetConnection())FlushDurable();
    if(HasAuthority() && GetNetConnection() && DbOut.Num())EICoopDb::HostTick(this);
    if(HasAuthority() && GetNetConnection() && ProgressOut.Num())if(auto* Session=UEICoopSessionSubsystem::Get(this))Session->SendProgressParts(this);
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed || !ManifestReady || LocalName.IsEmpty() || ClientRoster.ready())return;
    // GH-307: a connection made to fetch the host's packages asks for them and says no hello.
    if(const auto* Fetching=UEICoopFrontend::Get(this);Fetching && !Fetching->HostFetchKeys().IsEmpty()){TickSessionFetch();return;}
    const double Now=GetWorld()->GetRealTimeSeconds();if(Now<NextHello)return;
    NextHello=Now+1;
    // CoopProgress.client_hello: the brought hero goes before the hello (once a session).
    if(auto Frontend=UEICoopFrontend::Get(this);!bBringSent && Frontend && EICoopSessionIdentity::MenuSession()){
        bBringSent=true;FEICoopGuestBring Bring;
        if(Frontend->TakeBring(this,Bring)){ServerGuestBring(EICoopGuest::Pack(Bring));}
    }
    const auto* Frontend=UEICoopFrontend::Get(this);
    ServerSessionHello(LocalManifest,LocalName,Frontend?Frontend->ResumeKey():FGuid());
    if(!LocalCharacter.IsEmpty())ServerSessionCharacter(LocalCharacter);
}
void AEICoopSessionPlayerController::ServerSessionHello_Implementation(const FEICoopManifest& Manifest,const FString& Name,const FGuid& ResumeKey)
{
    auto Session=UEICoopSessionSubsystem::Get(this);
    const auto Reply=Session?Session->Hello(this,Manifest,Name,ResumeKey):EEICoopSessionReply::NotReady;
    if(Reply==EEICoopSessionReply::Accepted || Reply==EEICoopSessionReply::WaitingForHost || Reply==EEICoopSessionReply::NotReady)return;
    if(Reply==EEICoopSessionReply::Mods)ClientSessionModsRefused(Session->HostModsConfig());
    else ClientSessionRefused(uint8(Reply));
    if(auto Connection=GetNetConnection())Connection->Close();
}
void AEICoopSessionPlayerController::ClientSessionResumeKey_Implementation(const FGuid& ResumeKey)
{
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed || !ClientRoster.ready())return;
    if(auto* Frontend=UEICoopFrontend::Get(this))Frontend->RememberResumeKey(ResumeKey);
}
void AEICoopSessionPlayerController::ServerSessionDbDigests_Implementation(bool bLmp,const TArray<uint8>& Digests)
{
    EICoopDb::HostDigests(this,bLmp,Digests);
}
void AEICoopSessionPlayerController::ClientSessionDbRows_Implementation(int32 Index,int32 Count,const TArray<uint8>& Part)
{
    if(GetNetMode()==NM_Client && IsLocalController())EICoopDb::GuestRows(this,Index,Count,Part);
}
void AEICoopSessionPlayerController::ServerSessionReady_Implementation(int64 Epoch,int64 Revision)
{
    if(auto Session=UEICoopSessionSubsystem::Get(this))Session->Acknowledge(this,Epoch,Revision);
}
void AEICoopSessionPlayerController::ClientSessionRoster_Implementation(const FEICoopManifest& Manifest,const TArray<uint8>& Encoded)
{
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed)return;
    // Reject V3 manifest before copying/decoding its byte payload.
    // After a zone change the controller's first RPC can arrive before its BeginPlay.
    if(!ManifestReady){FString ManifestError;ManifestReady=EICoopSessionIdentity::Manifest(this,LocalManifest,ManifestError);}
    if(!ManifestReady || Manifest.Protocol!=4 || !EICoopSessionIdentity::SameEdition(LocalManifest,Manifest) || Encoded.Num()<=0 || Encoded.Num()>int32(ei::coopv4::MaxFrame))
    {Failed=true;UE_LOG(LogTemp,Display,TEXT("Native session roster refused: manifest %d"),ManifestReady?1:0);return;}
    const std::vector<uint8_t> Bytes(Encoded.GetData(),Encoded.GetData()+Encoded.Num());ei::coopv4::Frame Frame;
    if(ei::coopv4::decode(Bytes,Frame)!=ei::coopv4::Error::None || Frame.epoch>uint64(MAX_int64) || Frame.revision>uint64(MAX_int64) ||
        ClientRoster.apply(Frame)!=ei::coopv4::Apply::Accepted){Failed=true;UE_LOG(LogTemp,Display,TEXT("Native session roster frame refused"));return;}
    if(auto Frontend=UEICoopFrontend::Get(this))Frontend->HostLobby=Manifest.Lobby;  // PAR-fc398c1
    BeginDurableReceive(int64(Frame.epoch));
    ServerSessionReady(int64(Frame.epoch),int64(Frame.revision));
}
void AEICoopSessionPlayerController::ClientSessionRefused_Implementation(uint8 Reason)
{
    Failed=true;UE_LOG(LogTemp,Display,TEXT("Native session refused code %u"),unsigned(Reason));
    if(auto Frontend=UEICoopFrontend::Get(this))Frontend->SessionRefused(EICoopSessionIdentity::RefusalText(Reason));
}
void AEICoopSessionPlayerController::ClientSessionModsRefused_Implementation(const FString& HostMods)
{
    // GH-307: the reason from the same rule the host refused with, this seat's setup against the host's.
    Failed=true;UE_LOG(LogTemp,Display,TEXT("Native session refused: mods"));
    FString Why=EIMods::JoinRefusal(HostMods,EIMods::CaptureConfig());
    if(Why.IsEmpty())Why=EICoopSessionIdentity::RefusalText(uint8(EEICoopSessionReply::Mods));
    if(auto Frontend=UEICoopFrontend::Get(this))Frontend->ModsRefused(Why,HostMods);
}

void AEICoopSessionPlayerController::ClientSessionWorldStatus_Implementation(int64 Epoch,uint8 Phase)
{
    if(GetNetMode()!=NM_Client || !IsLocalController() || Epoch<=0 || Epoch<ObservedWorldEpoch || Phase>uint8(EEICoopSessionWorldPhase::Failed))return;
    ObservedWorldEpoch=Epoch;ObservedWorldPhase=Phase;
    BeginDurableReceive(Epoch);
    if(Phase!=uint8(EEICoopSessionWorldPhase::Loaded)){GameplayActive=false;CoopClient->Baseline=false;ResetGuestPanelDetails();GuestCloseScreens();}
    if(auto Frontend=UEICoopFrontend::Get(this))Frontend->WorldStatus(Phase);
    // A world change that failed or ended leaves no early map to build (load audit LDP).
    if(Phase!=uint8(EEICoopSessionWorldPhase::Loading))EICoopZoneAhead::Cancel();
    // No normal HUD/input or local AI/script/economy is enabled by this notice.
}
void AEICoopSessionPlayerController::ClientSessionZoneAhead_Implementation(int64 Epoch,const FString& Zone,const FString& Map,const FString& Mob)
{
    // A notice only starts the build; the baseline header still decides the map (EICoopZoneAhead::Take).
    if(GetNetMode()!=NM_Client || !IsLocalController() || Failed || Epoch<=0 || Epoch<ObservedWorldEpoch ||
        !EICoopSessionIdentity::MenuSession() || Zone.Len()>128 || Map.Len()>128 || Mob.Len()>128)return;
    EICoopZoneAhead::Expect(*GetWorld(),{Zone,Map,Mob});
}
void AEICoopSessionPlayerController::GuestLookAt(const FVector& Location)
{
    // A camera pan, as an arrow key does (TickHUD): the click after it is the player's.
    CoopHUD->Selection.stopFollowing();
    if(HUDCamera){HUDCamera->Follow(nullptr);HUDCamera->Focus(Location);}
}
void AEICoopSessionPlayerController::StartSessionCampaign()
{
    if(!HasAuthority() || !IsLocalController() || GetNetConnection())return;
    FString Error;auto Session=UEICoopSessionSubsystem::Get(this);
    if(!Session || !Session->RequestStart(this,Error))
        UE_LOG(LogTemp,Display,TEXT("Native session Start request refused: %s"),*Error);
}
