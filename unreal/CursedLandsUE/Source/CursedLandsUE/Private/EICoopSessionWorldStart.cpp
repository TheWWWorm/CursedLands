#include "EICoopSessionSubsystem.h"
#include "EISavedEffects.h"
#include "EICoopZoneAhead.h"
#include "EISaveScreens.h"
#include "Kismet/GameplayStatics.h"
#include "EILmp.h"
#include "EIServer.h"
#include "EICoopSessionState.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionPlayGameMode.h"
#include "EICoopSessionPlayerController.h"
#include "EIPlayGameMode.h"
#include "EIPlayerController.h"
#include "EIMapActor.h"
#include "EIUnit.h"
#include "EIGameData.h"
#include "EIFormats_campaignprofile.h"
#include "Engine/World.h"
#include "Engine/NetConnection.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "GameFramework/GameModeBase.h"
#include "Misc/PackageName.h"
#include "Misc/CommandLine.h"
#include "EICoopFrontend.h"
#include "EICoopSessionCharacter.h"
#include "EICoopSessionGameplayState.h"

namespace {
uint64 CoopWorldId(const UWorld* World){return EICoopWorldKey(World);}
uint64 NextCoopWorldTransaction=1;

FString CoopWorldURL(const FString& Package, const FString& Token, const FString& Options)
{
    // The outgoing controller needs only a picture hint. Never let a custom
    // zone ID add URL options. With no hint the generic progress movie plays.
    FString Zone;
    if (const auto* Ahead = EICoopZoneAhead::Announced()) Zone = Ahead->Zone;
    else
    {
        const FString Slot = UGameplayStatics::ParseOption(TEXT("?") + Options, TEXT("EILoad"));
        if (!Slot.IsEmpty()) Zone = EISaves::Read(Slot).Zone;
    }
    FString Picture;
    bool bSafe = !Zone.IsEmpty() && Zone.Len() <= 128;
    for (TCHAR C : Zone)
        if (!FChar::IsAlnum(C) && C != TEXT('_') && C != TEXT('-')) { bSafe = false; break; }
    if (bSafe) Picture = TEXT("?EILoadZone=") + Zone;
    return FString::Printf(TEXT("%s?game=%s?EICoopWorldLease=%s?%s%s?SeamlessTravel"),
        *Package, *AEICoopSessionPlayGameMode::StaticClass()->GetPathName(), *Token, *Options, *Picture);
}
}
EEICoopSessionWorldPhase UEICoopSessionSubsystem::WorldPhase() const
{
    if(!Authority)return EEICoopSessionWorldPhase::Failed;
    switch(Authority->WorldLease.phase())
    {
    case ei::coopworld::Phase::Lobby:return EEICoopSessionWorldPhase::Lobby;
    case ei::coopworld::Phase::Loading:return EEICoopSessionWorldPhase::Loading;
    case ei::coopworld::Phase::Loaded:return EEICoopSessionWorldPhase::Loaded;
    default:return EEICoopSessionWorldPhase::Failed;
    }
}
int64 UEICoopSessionSubsystem::WorldEpoch() const{return Authority?int64(Authority->Epoch):0;}
bool UEICoopSessionSubsystem::BindNewCampaignStart(AGameModeBase* Lobby,int32 Difficulty)
{
    if(!Lobby || !Authority || Authority->World.Get()!=Lobby->GetWorld() ||
        Lobby->GetWorld()->GetAuthGameMode()!=Lobby || Difficulty<0 || Difficulty>1)return false;
    if(GEngine && !TravelFailureHandle.IsValid())
        TravelFailureHandle=GEngine->OnTravelFailure().AddUObject(this,&UEICoopSessionSubsystem::TravelFailed);
    TWeakObjectPtr<UEICoopSessionSubsystem> Weak(this);
    return BindGameplayStart(Lobby->GetWorld(),[Weak,Difficulty](UWorld* World,const ei::cooprost::Document&,FString& Error)
    {auto Session=Weak.Get();return Session && Session->StartNewCampaign(World,Difficulty,Error);});
}
bool UEICoopSessionSubsystem::StartNewCampaign(UWorld* Source,int32 Difficulty,FString& Error)
{
    auto State=Authority;
    if(!State || !Source || State->World.Get()!=Source || Source->GetGameInstance()!=GetGameInstance() ||
        Source->GetNetMode()==NM_Client || State->WorldLease.phase()!=ei::coopworld::Phase::Lobby ||
        !State->Host.IsValid() || State->Epoch>=uint64(MAX_int64) || !NextCoopWorldTransaction || NextCoopWorldTransaction==MAX_uint64)
    {Error=TEXT("new campaign source lease is unavailable");return false;}
    if(!Source->NextURL.IsEmpty() || Source->IsInSeamlessTravel())
    {Error=TEXT("another world transition is already pending");return false;}
    // This bounded backend is an ordinary data-selected new campaign, not a
    // save, CLI clone party, map override or a disguised general travel hook.
    const TCHAR* Cmd=FCommandLine::Get();FString Override;
    if(FParse::Value(Cmd,TEXT("EIMap="),Override) || FParse::Value(Cmd,TEXT("EIMob="),Override) ||
        FParse::Value(Cmd,TEXT("EIStart="),Override) || FParse::Value(Cmd,TEXT("EIParty="),Override) ||
        FParse::Param(Cmd,TEXT("EINoScripts")))
    {Error=TEXT("new campaign backend refuses development world overrides");return false;}
    FEICoopManifest Manifest;
    if(!EICoopSessionIdentity::Manifest(this,Manifest,Error) || !EICoopSessionIdentity::SameEdition(State->Manifest,Manifest))
    {if(Error.IsEmpty())Error=TEXT("new campaign content changed after lobby admission");return false;}
    auto Data=UEIGameDataSubsystem::Get(this);
    const bool bLmp=EILmp::Active(this);
    if(!Data || !Data->IsOpen() || (!bLmp && !ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Data->Game().text("map.txt"))).valid()))
    {Error=TEXT("new campaign start record is invalid");return false;}
    const FString Package=Source->GetOutermost()->GetName();
    if(!FPackageName::IsValidLongPackageName(Package) || !FPackageName::DoesPackageExist(Package))
    {Error=TEXT("new campaign requires an existing persistent UE map package");return false;}
    // A data-selected new campaign builds its start record (CompleteNewCampaignWorld checks the host loaded it).
    EICoopZoneAhead::FNames Ahead;
    if(State->StartSlot.IsEmpty() && !bLmp) {
        const auto Start=ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Data->Game().text("map.txt")));
        Ahead={UTF8_TO_TCHAR(Start.zone.c_str()),UTF8_TO_TCHAR(Start.map.c_str()),UTF8_TO_TCHAR(Start.mob.c_str())};
    }
    const EICoopZoneAhead::FAnnounce Announce(Ahead);
    return BeginWorldChange(Source,State->StartSlot.IsEmpty()?FString::Printf(TEXT("EIDifficulty=%d"),Difficulty):FString::Printf(TEXT("EILoad=%s"),*State->StartSlot),State->StartSlot.IsEmpty() && !bLmp,Error);
}
void UEICoopSessionSubsystem::SetMenuStart(const FString& Slot)
{
    MenuStartSlot=Slot;if(Authority)Authority->StartSlot=Slot;
}
bool UEICoopSessionSubsystem::CanTravelWorld(const AEIPlayGameMode* Mode,FString& Error,const FString& Options) const
{
    if(!Authority || !Mode || Mode->GetWorld()!=Authority->World.Get() || WorldPhase()!=EEICoopSessionWorldPhase::Loaded || !EICoopSessionIdentity::MenuSession() ||
        !Authority->Gameplay || !Authority->Gameplay->Ready || Authority->Gameplay->Failed)
    {Error=TEXT("session world change is not available");return false;}
    return CanBeginWorldChange(Mode->GetWorld(),Options,Error);
}
bool UEICoopSessionSubsystem::CanBeginWorldChange(UWorld* World,const FString& Options,FString& Error) const
{
    const FWorldContext* Context=World && GEngine?GEngine->GetWorldContextFromWorld(World):nullptr;
    if(!Authority || !Context || Authority->World.Get()!=World || World->GetGameInstance()!=GetGameInstance() ||
        Authority->Epoch>=uint64(MAX_int64) || !NextCoopWorldTransaction || NextCoopWorldTransaction==MAX_uint64)
    {Error=TEXT("session source world lease is unavailable");return false;}
    if(!World->NextURL.IsEmpty() || !Context->TravelURL.IsEmpty() || World->IsInSeamlessTravel())
    {Error=TEXT("another world transition is already pending");return false;}
    if(World->GetNetMode()==NM_Client)
    {Error=TEXT("session source world lease is unavailable");return false;}
    const FString Package=World->GetOutermost()->GetName();
    if(!FPackageName::IsValidLongPackageName(Package) || !FPackageName::DoesPackageExist(Package))
    {Error=TEXT("world change requires an existing persistent UE map package");return false;}
    auto Lease=Authority->WorldLease;
    const bool bFromLobby=Lease.phase()==ei::coopworld::Phase::Lobby;
    if(!(bFromLobby?Lease.begin(CoopWorldId(World),NextCoopWorldTransaction):Lease.beginTravel(CoopWorldId(World),NextCoopWorldTransaction)))
    {Error=TEXT("session source world lease refused travel");return false;}
    // The token contains only hexadecimal digits. A fixed token lets the
    // read-only gate validate the same URL shape without advancing any state.
    const FString URL=CoopWorldURL(Package,TEXT("00000000000000000000000000000000"),Options);
    auto Mode=World->GetAuthGameMode();
    if(!Mode || !Mode->CanServerTravel(URL,true))
    {Error=TEXT("new campaign ServerTravel was not permitted");return false;}
    Error.Reset();return true;
}
bool UEICoopSessionSubsystem::SourceTravelActive() const
{
    if(!Authority || !Authority->Gameplay || !Authority->Gameplay->Ready || Authority->Gameplay->Failed ||
        Authority->WorldLease.phase()!=ei::coopworld::Phase::Loading || Authority->WorldLease.adopted())return false;
    const auto Source=Authority->SourceWorld.Get();
    return Source && !Source->bIsTearingDown && Source==Authority->World.Get() && Authority->WorldLease.holdSource(CoopWorldId(Source)) &&
        Source->IsInSeamlessTravel() && GEngine &&
        GEngine->SeamlessTravelHandlerForWorld(Source).GetDestinationMapName()==Authority->TargetPackage;
}
bool UEICoopSessionSubsystem::RisesForTrip(const AEIUnit& Unit) const
{
    // session.gd _enter_zone: u.dead and u.controller >= 0 and a hero that is not a mercenary (CL-36).
    if(Unit.IsAlive() || Unit.MercNumber>=0 || Unit.bPet)return false;
    const int64 Owner=GuestOwnerOf(&Unit);
    return Owner<=0 || ConnectedGuestOwners().Contains(Owner);
}
void UEICoopSessionSubsystem::CarryGuestHeroes(AEIPlayGameMode& Mode)
{
    // Session.store_zone keeps the host's records; a guest's hero travels here.
    // Session._enter_zone: a connected player's dead hero is respawned first, its death toll paid (controller >= 0).
    // An orphan, whose player is away, is not: it pays nothing and travels as it lies (CL-36).
    const auto Game=Authority?Authority->Gameplay:nullptr;
    if(!Game)return;
    // The zone is left for the players not here yet, too: their effects stay in it (CL-155).
    for(auto& Row:Authority->SavedGuests)EISavedEffects::Drop(Row.Value.Hero);
    for(auto& Row:Authority->CheckpointBodies)EISavedEffects::Drop(Row.Value);
    // A whole-session move gathers the parties of the zones held beside this world (AUD-039769e): their heroes
    // travel as the others' do (the held zones go with the move, TravelWorld).
    for(const auto& Held:Authority->HeldGameplay)if(Held.Value && Held.Value->Mode.IsValid()) {
        FEICoopGameplayScope Scope(*Authority,Held.Value);
        for(const auto& Pair:Held.Value->OwnerEntity)if(Pair.Key>0)
            if(auto Unit=Held.Value->Entities.FindRef(Pair.Value).Get()) {
                if(RisesForTrip(*Unit))RespawnHero(*Held.Value->Mode.Get(),*Unit);
                FEISavedUnit Saved;EICoopSessionCharacter::Snapshot(*Unit,Saved);
                Authority->CarriedHeroes.Add(Pair.Key,MoveTemp(Saved));Authority->ArrivingHeroes.Add(Pair.Key);
            }
    }
    for(const auto& Pair:Game->OwnerEntity)if(Pair.Key>0)
        if(auto Unit=Game->Entities.FindRef(Pair.Value).Get()) {
            if(RisesForTrip(*Unit))RespawnHero(Mode,*Unit);
            FEISavedUnit Saved;EICoopSessionCharacter::Snapshot(*Unit,Saved);
            Authority->CarriedHeroes.Add(Pair.Key,MoveTemp(Saved));Authority->ArrivingHeroes.Add(Pair.Key);
        }
}
bool UEICoopSessionSubsystem::TravelWorld(AEIPlayGameMode* Mode,const FString& Options,FString& Error,TFunction<void()> Accepted)
{
    if(!CanTravelWorld(Mode,Error,Options))return false;
    auto State=Authority;
    auto World=Mode->GetWorld();
    auto Gameplay=State->Gameplay;
    if(!BeginWorldChange(World,Options,false,Error))return false;
    // ProcessServerTravel starts the async seamless loader synchronously.
    // Source actor cleanup and destination adoption occur on a later tick,
    // so accepted departure work can still use this exact source gameplay.
    if(Accepted)Accepted();
    // An accepted callback may explicitly close the session. The engine queue
    // remains accepted, while that revoked authority receives no later writes.
    if(Authority!=State || State->Gameplay!=Gameplay || !SourceTravelActive())return true;
    CancelSwaps();
    CarryGuestHeroes(*Mode);
    // LmpTravel: everyone goes to the one destination; the held zones and the placements end (AUD-039769e).
    if(auto* Lmp=UEILmpSubsystem::Get(Mode))Lmp->ReleaseHeldWorlds();
    State->LmpOwners=ei::lmp::Owners();
    for (auto& Peer : State->Peers) Peer->TravelInput = {};
    SendAllProgress();
    for(auto& Pair:State->Guests)Pair.Value.OpenShop=0;
    State->Respawns.Reset();
    State->DeferredCheckpointDeaths.Reset();
    State->FallenReturns.Reset();
    State->Gameplay.Reset();
    return true;
}
bool UEICoopSessionSubsystem::BeginWorldChange(UWorld* Source,const FString& Options,bool bNewCampaign,FString& Error)
{
    if(!CanBeginWorldChange(Source,Options,Error))return false;
    auto State=Authority;const FString Package=Source->GetOutermost()->GetName();
    const auto PreviousLease=State->WorldLease;
    const auto PreviousSource=State->SourceWorld;
    const uint64 PreviousSourceId=State->SourceWorldId,PreviousTransaction=State->WorldTransaction;
    const FString PreviousPackage=State->TargetPackage,PreviousToken=State->WorldToken,PreviousError=State->WorldError;
    const double PreviousDeadline=State->WorldStartDeadline;
    const bool PreviousNewCampaign=State->bNewCampaignWorld,PreviousSourceSeamless=State->SourceSeamlessTravel;
    const uint64 Transaction=NextCoopWorldTransaction++;
    const FString Token=FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const FString URL=CoopWorldURL(Package,Token,Options);
    auto Mode=Source->GetAuthGameMode();
    const bool PreviousModeSeamless=Mode && Mode->bUseSeamlessTravel;
    const bool bFromLobby=State->WorldLease.phase()==ei::coopworld::Phase::Lobby;
    if(!Mode || !(bFromLobby?State->WorldLease.begin(CoopWorldId(Source),Transaction):State->WorldLease.beginTravel(CoopWorldId(Source),Transaction)))
    {Error=TEXT("new campaign ServerTravel was not permitted");return false;}
    State->bNewCampaignWorld=bNewCampaign;
    State->SourceWorld=Source;State->SourceWorldId=CoopWorldId(Source);State->WorldTransaction=Transaction;
    State->TargetPackage=Package;State->WorldToken=Token;State->WorldError.Reset();
    State->WorldStartDeadline=FPlatformTime::Seconds()+120;
    State->SourceSeamlessTravel=Mode->bUseSeamlessTravel;Mode->bUseSeamlessTravel=true;
    // UE's real travel request is asynchronous. Success here means queued,
    // never loaded/playable; the destination validates actual map and hero.
    bool bQueued=false;
#if WITH_DEV_AUTOMATION_TESTS
    if(WorldTravelOverride)bQueued=WorldTravelOverride(Source,URL);
    else
#endif
    bQueued=Source->ServerTravel(URL,true,false);
    if(!bQueued && Authority==State && State->World.Get()==Source && !State->WorldLease.adopted() &&
        !Source->IsInSeamlessTravel() && Source->NextURL.IsEmpty())
    {
        // UWorld::ServerTravel returns false before ProcessServerTravel when
        // its final CanServerTravel check refuses the request.
        State->WorldLease=PreviousLease;State->SourceWorld=PreviousSource;State->SourceWorldId=PreviousSourceId;
        State->WorldTransaction=PreviousTransaction;State->TargetPackage=PreviousPackage;State->WorldToken=PreviousToken;
        State->WorldError=PreviousError;State->WorldStartDeadline=PreviousDeadline;
        State->bNewCampaignWorld=PreviousNewCampaign;State->SourceSeamlessTravel=PreviousSourceSeamless;
        Mode->bUseSeamlessTravel=PreviousModeSeamless;
        Error=TEXT("new campaign ServerTravel request failed");return false;
    }
    if(!bQueued || State->WorldLease.phase()!=ei::coopworld::Phase::Loading ||
        !Source->IsInSeamlessTravel() || !GEngine || GEngine->SeamlessTravelHandlerForWorld(Source).GetDestinationMapName()!=Package)
    {Error=TEXT("new campaign ServerTravel request failed");AbortWorldStart(Source,Error);return false;}
    // Session._enter_zone's _rpc_zone_ahead: the world change is queued, so each guest may build the announced map
    // while this host loads its own (load audit LDP).
    const EICoopZoneAhead::FNames* Ahead=EICoopZoneAhead::Announced();
    for(const auto& Peer:State->Peers)if(Peer->Admitted)if(auto Controller=Peer->Controller.Get()) {
        if(Ahead)Controller->ClientSessionZoneAhead(int64(State->Epoch),Ahead->Zone,Ahead->Map,Ahead->Mob);
        Controller->ClientSessionWorldStatus(int64(State->Epoch),uint8(EEICoopSessionWorldPhase::Loading));
    }
    Error.Reset();return true;
}
bool UEICoopSessionSubsystem::AdoptNewCampaignWorld(UWorld* Target,const FString& Token,FString& Error)
{
    if(!Authority || !Target || Target->GetGameInstance()!=GetGameInstance() || Target->GetNetMode()==NM_Client ||
        Token.IsEmpty() || Token!=Authority->WorldToken || Target->GetOutermost()->GetName()!=Authority->TargetPackage ||
        Authority->WorldLease.phase()!=ei::coopworld::Phase::Loading || Authority->WorldLease.adopted())
    {Error=TEXT("unexpected new campaign destination lease");return false;}
    FEICoopManifest Current;
    if(!EICoopSessionIdentity::Manifest(this,Current,Error) || !EICoopSessionIdentity::SameEdition(Authority->Manifest,Current))
    {if(Error.IsEmpty())Error=TEXT("new campaign destination content mismatch");return false;}
    // The token is a trusted server handover fence, not a peer credential.
    // Only the exact old/new world objects and owning GameInstance may adopt.
    // UE cleans the old world before InitializeActorsForPlay on the target;
    // the captured source object ID plus transaction survives that teardown.
    if(!Authority->SourceWorldId || !Authority->WorldLease.adopt(Authority->WorldTransaction,Authority->SourceWorldId,CoopWorldId(Target)) ||
        !ResetRosterForWorld(Target))
    {Error=TEXT("new campaign world adoption failed");AbortWorldStart(Target,Error);return false;}
    Error.Reset();return true;
}
bool UEICoopSessionSubsystem::CompleteNewCampaignWorld(AEIPlayGameMode* Mode,FString& Error)
{
    if(!Authority || !Mode || Mode->GetWorld()!=Authority->World.Get() || !Mode->Map || Mode->Units.IsEmpty())
    {Error=TEXT("new campaign has no loaded authoritative geometry and units");return false;}
    const auto Hero=AEIPlayGameMode::MainHero(Mode);int64 Owner=-1;
    const bool bNoLocalParty=EIServer::Requested() && EILmp::Active(Mode);
    // CampaignState restores a fallen primary hero before the other players attach.
    // A new campaign and regular multiplayer still need their live starting character.
    const bool bFallenCheckpoint = !Authority->bNewCampaignWorld && Mode->IsLoadedFromSave()
        && EICoopSessionIdentity::MenuSession() && EICoopSessionIdentity::GameplayRequested() && !EILmp::Active(Mode)
        && IsValid(Hero) && !Hero->IsAlive() && Hero->IsPartyHero() && Hero->MercNumber < 0;
    if((bNoLocalParty ? Hero!=nullptr : !IsValid(Hero) || Hero->GetWorld()!=Mode->GetWorld() || (!Hero->IsAlive() && !bFallenCheckpoint)) ||
        !(Cast<AEIPlayerController>(Authority->Host.Get()) || (EICoopSessionIdentity::GameplayRequested() && Cast<AEICoopSessionPlayerController>(Authority->Host.Get()))) ||
        !ReadOwner(Authority->Host.Get(),Owner) || Owner!=0)
    {Error=TEXT("new campaign host controller and actual primary hero are not ready");return false;}
    auto Data=UEIGameDataSubsystem::Get(this);
    if(!Data || !Data->IsOpen()){Error=TEXT("new campaign lost its selected data");return false;}
    const auto Start=ei::campaignprofile::newCampaignStart(ei::daylight::parseCampaign(Data->Game().text("map.txt")));
    if(((!Start.valid() || Mode->CurrentZone!=UTF8_TO_TCHAR(Start.zone.c_str()) ||
        Mode->LoadedMapName()!=UTF8_TO_TCHAR(Start.map.c_str()) || Mode->LoadedMobName()!=UTF8_TO_TCHAR(Start.mob.c_str())) && Authority->bNewCampaignWorld) ||
        !Authority->WorldLease.complete(CoopWorldId(Mode->GetWorld())))
    {Error=TEXT("new campaign start did not load its actual data-selected world");return false;}
    if(auto* Lmp=UEILmpSubsystem::Get(this))Lmp->WorldReady(*Mode);
    if(EICoopSessionIdentity::GameplayRequested() && !InitializeGameplay(Mode,Error)) {
        if(auto Host=Cast<AEICoopSessionPlayerController>(Authority->Host.Get()))Host->CloseGameplay(Error);
        for(const auto& Peer:Authority->Peers)if(auto PC=Peer->Controller.Get()){PC->CloseGameplay(Error);if(auto Connection=Peer->Transport.Get())Connection->Close();}
        return false;
    }
    // InitializeGameplay has registered the host and opened the guest hold. The same
    // death rule as a restored guest now sees pending survivors and arms at most one toll.
    if (bFallenCheckpoint) HeroFell(*Mode, Hero);
    Authority->WorldToken.Reset();
    for(const auto& Peer:Authority->Peers)if(Peer->Admitted)if(auto Controller=Peer->Controller.Get())
        Controller->ClientSessionWorldStatus(int64(Authority->Epoch),uint8(EEICoopSessionWorldPhase::Loaded));
    if(auto Frontend=GetGameInstance()->GetSubsystem<UEICoopFrontend>())Frontend->GameplayActive(nullptr);
    Error.Reset();return true;
}
void UEICoopSessionSubsystem::AbortWorldStart(UWorld* FailingWorld,const FString& Error)
{
    if(EIServer::Requested())EIServer::Fail(Error);
    if(!Authority || Authority->WorldLease.phase()!=ei::coopworld::Phase::Loading)return;
    auto& S=*Authority;
    if(FailingWorld!=S.World.Get() && FailingWorld!=S.SourceWorld.Get() &&
        !(FailingWorld && FailingWorld->GetGameInstance()==GetGameInstance() && GetGameInstance()->GetWorld()==FailingWorld))return;
    const auto Source=S.SourceWorld.Get();
    const bool Restorable=Source && Source==S.World.Get() && GetGameInstance()->GetWorld()==Source && Source->GetAuthGameMode() &&
        !Source->IsInSeamlessTravel() && Source->NextURL.IsEmpty() && !S.WorldLease.adopted() &&
        (S.WorldLease.sourcePhase()!=ei::coopworld::Phase::Loaded || (S.Gameplay && S.Gameplay->Ready && !S.Gameplay->Failed));
    // Do not claim rollback while UE still has a transition in flight. The
    // engine's CancelTravel is not exported as an Engine API in this build;
    // an active/partially adopted failure therefore closes this lease.
    const bool RolledBack=S.WorldLease.abort(Restorable);S.WorldError=Error;S.WorldToken.Reset();S.Transfers.Reset();
    if(RolledBack){Source->GetAuthGameMode()->bUseSeamlessTravel=S.SourceSeamlessTravel;if(S.WorldLease.phase()==ei::coopworld::Phase::Lobby)S.Started=false;S.SourceWorld.Reset();S.TargetPackage.Reset();}
    else if(auto Host=S.Host.Get()){Host->SetIgnoreMoveInput(true);Host->SetIgnoreLookInput(true);Host->DisableInput(Host);Host->ClientSetHUD(nullptr);}
    for(const auto& Peer:S.Peers)
    {
        if(auto Controller=Peer->Controller.Get())Controller->ClientSessionWorldStatus(int64(S.Epoch),uint8(WorldPhase()));
        // Failed-after-adoption cannot resurrect the destroyed lobby. Fail
        // the owned leases closed; do not pretend to roll back gameplay.
        if(!RolledBack)if(auto Connection=Peer->Transport.Get())Connection->Close();
    }
    // The host's own screen hears the same phase as each guest's (ONE-worldstatus).
    if(auto Frontend=GetGameInstance()->GetSubsystem<UEICoopFrontend>())Frontend->WorldStatus(uint8(WorldPhase()));
    UE_LOG(LogTemp,Display,TEXT("Native session world start failed (rollback=%d): %s"),RolledBack?1:0,*Error);
}
void UEICoopSessionSubsystem::TravelFailed(UWorld* World,ETravelFailure::Type,const FString& Error)
{
    AbortWorldStart(World,Error);
}
