#include "EICoopSessionSubsystem.h"
#include "EICoopWorldStartSmoke.h"
#include "EICoopSessionState.h"
#include "EICoopSessionGameplayState.h"
#include "EICoopSessionIdentity.h"
#include "EIMods.h"
#include "EIFormats_modstore.h"
#include "EIServer.h"
#include "EICoopCommandFacade.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EICoopSessionCharacter.h"
#include "EIOptions.h"
#include "EILmp.h"
#include "Engine/GameInstance.h"
#include "Engine/LocalPlayer.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "Engine/NetDriver.h"
#include "Engine/Engine.h"
#include "Misc/ScopeExit.h"
#include "CoreGlobals.h"

namespace {
uint64 CoopSessionNextScope=1;
bool CoopSessionSharesPackages()
{
    return !EIServer::Requested() || EIServer::Settings().bAllowModDownload;
}
bool CoopSessionLocalIdentity(const APlayerController* Controller,const UGameInstance* Instance,const UWorld* World)
{
    const auto Local=Controller?Cast<ULocalPlayer>(Controller->Player):nullptr;
    return Controller && Controller->GetWorld()==World && Controller->HasAuthority() && Controller->IsLocalController() &&
        !Controller->GetNetConnection() && Local && Local->PlayerController==Controller && Local->GetPlayerController(World)==Controller &&
        Local->GetGameInstance()==Instance && Local->ViewportClient && Local->ViewportClient->GetGameInstance()==Instance;
}
ei::cooprost::Name CoopSessionName(const FString& Display)
{
    return {TCHAR_TO_UTF8(*Display),TCHAR_TO_UTF8(*Display.ToLower()),TCHAR_TO_UTF8(*Display.TrimStartAndEnd().ToLower())};
}
FEICoopSessionAuthority::FPeer* CoopSessionPeer(FEICoopSessionAuthority& State,const AEICoopSessionPlayerController* Controller)
{
    for(const auto& Peer:State.Peers)if(Peer->Controller.Get()==Controller)return Peer.Get();
    return nullptr;
}
bool CoopSessionRemoteIdentity(const FEICoopSessionAuthority& State,const FEICoopSessionAuthority::FPeer& Peer,const AEICoopSessionPlayerController* Controller)
{
    const auto Transport=Controller?Controller->GetNetConnection():nullptr;
    return Controller && Controller->HasAuthority() && Controller->GetWorld()==State.World.Get() &&
        Controller->GetNetMode()!=NM_Client && Transport && Peer.Transport.Get()==Transport &&
        Peer.Controller.Get()==Controller && Peer.Handle.value>0;
}
ei::coopv4::Frame CoopSessionProjection(const FEICoopSessionAuthority& State,ei::cooprost::Owner Local,const ei::cooprost::Kernel* Candidate=nullptr)
{
    ei::coopv4::Frame Frame;Frame.epoch=State.Epoch;Frame.revision=State.Revision;Frame.localOwner=Local;
    const auto& Roster=Candidate?*Candidate:*State.Roster;auto Labels=State.KnownLabels;
    for(const auto& Row:Roster.document().characters)Labels[Row.owner.value]=Row.name.display;
    for(const auto& Pair:Roster.peers())Labels[Pair.second.owner.value]=Pair.second.name.display;
    // The v4 lease always has an authority row. An empty display name
    // distinguishes a nonplaying server from a named local participant.
    if(EIServer::Requested())Labels[0].clear();
    for(const auto& Pair:Labels)
    {
        const auto Record=ei::cooprost::character(Roster.document(),ei::cooprost::Owner{Pair.first});
        Frame.owners.push_back({ei::cooprost::Owner{Pair.first},Record && ei::cooprost::namedOrphan(*Record),Pair.second});
    }
    for(const auto& Pair:Roster.peers())
        Frame.players.push_back({Pair.second.owner,Pair.second.seat,uint8(Pair.second.seat.value),Labels.at(Pair.second.owner.value)});
    return Frame;
}
} // namespace
UEICoopSessionSubsystem* UEICoopSessionSubsystem::Get(const UObject* Context)
{
    const auto World=Context?Context->GetWorld():nullptr;const auto Instance=World?World->GetGameInstance():nullptr;
    return Instance?Instance->GetSubsystem<UEICoopSessionSubsystem>():nullptr;
}
void UEICoopSessionSubsystem::Deinitialize(){CancelHostDeparture();if(GEngine && TravelFailureHandle.IsValid())GEngine->OnTravelFailure().Remove(TravelFailureHandle);TravelFailureHandle.Reset();RetireAuthority();IdentityPlayer.Reset();PendingLocalName.Reset();Super::Deinitialize();}
bool UEICoopSessionSubsystem::SetLocalIdentity(ULocalPlayer* Local,const FString& Name)
{
    const auto Controller=Local?Local->PlayerController:nullptr;
    const std::string Utf8=TCHAR_TO_UTF8(*Name);
    if(!Local || Local->GetGameInstance()!=GetGameInstance() || !Controller || !Controller->IsLocalController() ||
        Controller->GetLocalPlayer()!=Local || Local->GetPlayerController(Controller->GetWorld())!=Controller ||
        Name.TrimStartAndEnd().IsEmpty() || !ei::coopv4::validText(Utf8))return false;
    IdentityPlayer=Local;PendingLocalName=Name;return true;
}
FString UEICoopSessionSubsystem::LocalIdentity(const ULocalPlayer* Local) const
{
    // LocalPlayer survives ordinary UE travel. This is explicit display input,
    // never a persistent owner assignment or authentication credential.
    return Local && IdentityPlayer.Get()==Local && Local->GetGameInstance()==GetGameInstance()?PendingLocalName:FString();
}
bool UEICoopSessionSubsystem::ConfigureServer(UWorld* World,const FEICoopManifest& Manifest,const ei::cooprost::Document& Roster,int32 Capacity,FString& Error)
{
    if(!World || World->GetGameInstance()!=GetGameInstance() || World->GetNetMode()==NM_Client ||
        (Authority && (Authority->World.IsValid() || Authority->WorldLease.phase()==ei::coopworld::Phase::Loading)) || !EICoopSessionIdentity::SameEdition(Manifest,Manifest) || Capacity<1 || Capacity>6 ||
        !ei::cooprost::validDocument(Roster) || !CoopSessionNextScope || CoopSessionNextScope==MAX_uint64)
    {Error=TEXT("invalid native session authority configuration");return false;}
    auto Next=MakeShared<FEICoopSessionAuthority>();Next->World=World;Next->Manifest=Manifest;Next->Capacity=Capacity;
    Next->Roster=MakeUnique<ei::cooprost::Kernel>(Roster,ei::cooprost::Connection{0},size_t(Capacity),ei::cooprost::Scope{CoopSessionNextScope++});
    if(!Next->Roster->valid()){Error=TEXT("invalid native session roster");return false;}
    auto Baseline=CoopSessionProjection(*Next,ei::cooprost::Host);
    std::vector<uint8_t> Wire;
    if(ei::coopv4::encode(Baseline,Wire)!=ei::coopv4::Error::None || Next->HostProjection.apply(Baseline)!=ei::coopv4::Apply::Accepted){Error=TEXT("invalid native session projection");return false;}
    for(const auto& Row:Baseline.owners)Next->KnownLabels[Row.owner.value]=Row.label;
    Next->StartSlot=MenuStartSlot;Next->Permissions=ei::netmenu::Permissions::defaults(EIOptions::Get("coop_guest_clock"),EIOptions::Get("coop_guest_saves"));
    if(EIServer::Requested())Next->Permissions=ei::netmenu::Permissions::server(EIServer::Settings().bAllowPause,EIServer::Settings().bAllowSaves);
    RetireAuthority();
    Authority=MoveTemp(Next);Error.Reset();return true;
}
bool UEICoopSessionSubsystem::BindLocalHost(APlayerController* Controller)
{
    if(!Authority || !CoopSessionLocalIdentity(Controller,GetGameInstance(),Authority->World.Get()) ||
        (Authority->Host.IsValid() && Authority->Host.Get()!=Controller))return false;
    Authority->Host=Controller;return true;
}
bool UEICoopSessionSubsystem::HasPendingCapacity() const
{
    if(!Authority || !Authority->World.IsValid() || Authority->WorldLease.phase()==ei::coopworld::Phase::Failed)
        return false;
    const int32 Used=Authority->Peers.Num()+1;
    if(Used<Authority->Capacity)return true;
    // A full menu session keeps one pending handshake slot. It grants no seat.
    return Used==Authority->Capacity && Authority->Capacity>1 && EICoopSessionIdentity::MenuSession() &&
        !Authority->Peers.ContainsByPredicate([](const auto& Peer){return !Peer->Admitted;});
}
bool UEICoopSessionSubsystem::RegisterRemote(AEICoopSessionPlayerController* Controller)
{
    if(!Authority || !HasPendingCapacity() || !Controller || !Controller->HasAuthority() ||
        Controller->GetWorld()!=Authority->World.Get() || !Controller->GetNetConnection() ||
        CoopSessionPeer(*Authority,Controller) || Authority->NextConnection>=uint64(MAX_int64))return false;
    for(const auto& Peer:Authority->Peers)if(Peer->Transport.Get()==Controller->GetNetConnection())return false;
    auto Peer=MakeUnique<FEICoopSessionAuthority::FPeer>();Peer->Controller=Controller;Peer->Transport=Controller->GetNetConnection();
    Peer->Handle=ei::cooprost::Connection{Authority->NextConnection++};Peer->Delivery=MakeUnique<ei::coopv4::PeerFence>(Peer->Handle);
    Peer->PendingSince=Authority->World->GetRealTimeSeconds();Authority->Peers.Add(MoveTemp(Peer));return true;
}
EEICoopSessionReply UEICoopSessionSubsystem::Gate(AEICoopSessionPlayerController* Controller,const FEICoopManifest& Manifest,FEICoopSessionPeerRef*& Out)
{
    Out=nullptr;
    // Strict version rejection precedes name normalization, roster allocation
    // or any attempt to interpret the old protocol's unit/readmodel fields.
    if(Manifest.Protocol!=4)return EEICoopSessionReply::Protocol;
    if(!Authority)return EEICoopSessionReply::NotReady;
    auto Peer=CoopSessionPeer(*Authority,Controller);
    // A registered endpoint may be carried through UE's temporary world
    // before the destination adopts its lease. Do not classify that bounded
    // loading interval as an impersonation; do not admit/grant anything yet.
    if(Peer && !Peer->Closing && Controller && Controller->HasAuthority() && Controller->GetNetConnection() &&
        Peer->Transport.Get()==Controller->GetNetConnection() &&
        Authority->WorldLease.phase()==ei::coopworld::Phase::Loading && Controller->GetWorld()!=Authority->World.Get())
        return EEICoopSessionReply::NotReady;
    if(!Peer || !CoopSessionRemoteIdentity(*Authority,*Peer,Controller))return EEICoopSessionReply::Unauthenticated;
    if(!EICoopSessionIdentity::SameEdition(Authority->Manifest,Manifest))return EEICoopSessionReply::Compatibility;
    Out=Peer;
    return EEICoopSessionReply::Accepted;
}
EEICoopSessionReply UEICoopSessionSubsystem::Fetch(AEICoopSessionPlayerController* Controller,const FEICoopManifest& Manifest,const FString& Name,
    const TArray<FString>& Keys,TArray<TArray<uint8>>& Packages)
{
    Packages.Reset();
    FEICoopSessionAuthority::FPeer* Peer=nullptr;
    if(const auto Gated=Gate(Controller,Manifest,Peer);Gated!=EEICoopSessionReply::Accepted)return Gated;
    if(Authority->BannedNames.Contains(Name.TrimStartAndEnd().ToLower()))return EEICoopSessionReply::Banned;
    if(Peer->Admitted || Keys.IsEmpty() || Keys.Num()>16 || !CoopSessionSharesPackages())return EEICoopSessionReply::Mods;
    for(const FString& Key:Keys)
    {
        TArray<uint8> Bytes;
        if(!EIMods::PackForGuest(Key,Bytes).IsEmpty()){Packages.Reset();return EEICoopSessionReply::Mods;}
        Packages.Add(MoveTemp(Bytes));
    }
    Peer->FetchUntil=Controller->GetWorld()->GetRealTimeSeconds()+60;
    return EEICoopSessionReply::Accepted;
}
bool UEICoopSessionSubsystem::FetchContinues(AEICoopSessionPlayerController* Controller)
{
    auto* Peer=Authority?CoopSessionPeer(*Authority,Controller):nullptr;
    if(!Peer || Peer->Admitted || Peer->Closing || Peer->FetchUntil<=0)return false;
    Peer->FetchUntil=Controller->GetWorld()->GetRealTimeSeconds()+60;
    return true;
}
EEICoopSessionReply UEICoopSessionSubsystem::Hello(AEICoopSessionPlayerController* Controller,const FEICoopManifest& Manifest,const FString& Name,const FGuid& ResumeKey)
{
    FEICoopSessionAuthority::FPeer* Peer=nullptr;
    if(const auto Gated=Gate(Controller,Manifest,Peer);Gated!=EEICoopSessionReply::Accepted)return Gated;
    // GH-307 (session.gd hello): the host's gameplay packages and their options; the guest is sent the host's setup
    // and words the reason with the same rule (AEICoopSessionPlayerController::ClientSessionModsRefused).
    if(!EIMods::JoinRefusal(Authority->Manifest.Mods,Manifest.Mods).IsEmpty())return EEICoopSessionReply::Mods;
    if(!Authority->Host.IsValid())return EEICoopSessionReply::WaitingForHost;
    if(Authority->BannedNames.Contains(Name.TrimStartAndEnd().ToLower()))return EEICoopSessionReply::Banned;
    // A retry can cross the reliable baseline queued by RestoreTravelController.
    // Each replacement resets LastSent. A second baseline in the same epoch would
    // invalidate the guest's roster and prevent it acknowledging the new world.
    if(Peer->Admitted)
    {
        if(EICoopSessionIdentity::MenuSession() && !Peer->LastSent)SendRoster(Controller,true);
        return EEICoopSessionReply::Accepted;
    }
    const auto Requested=CoopSessionName(Name);
    if(Requested.display.empty() || Requested.key.empty() || !ei::coopv4::validText(Requested.display))return EEICoopSessionReply::InvalidName;
    auto Candidate=MakeUnique<ei::cooprost::Kernel>(*Authority->Roster);
    const int32 Replaced=ResumeKey.IsValid()?Authority->Peers.IndexOfByPredicate([&](const auto& Existing)
    {
        if(!Existing->Admitted || Existing->ResumeKey!=ResumeKey)return false;
        const auto& Bindings=Authority->Roster->peers();
        const auto Binding=Bindings.find(Existing->Handle);
        return Binding!=Bindings.end() && Binding->second.name.key==Requested.key;
    }):INDEX_NONE;
    if(Replaced!=INDEX_NONE)
    {
        auto& Old=*Authority->Peers[Replaced];
        if(!Candidate->replaceTransport(Old.Handle,Peer->Handle))return EEICoopSessionReply::InvalidRoster;
        auto Transport=Old.Transport;
        const bool WasClosing=Old.Closing;
        Old.Closing=true;
        Peer->Owner=Old.Owner;
        Peer->Admitted=true;
        Peer->ResumeKey=ResumeKey;
        Controller->AcceptServerIdentity(Name.TrimStartAndEnd(),FString());
        if(!PublishRoster(MoveTemp(Candidate)))
        {
            Old.Closing=WasClosing;
            Peer->Owner=ei::cooprost::Uncontrolled;
            Peer->Admitted=false;
            Peer->ResumeKey.Invalidate();
            return EEICoopSessionReply::InvalidRoster;
        }
        RemovePeer(Replaced,true);
        if(auto Connection=Transport.Get())Connection->Close();
        Controller->ClientSessionWorldStatus(int64(Authority->Epoch),uint8(WorldPhase()));
        return EEICoopSessionReply::Accepted;
    }
    auto Plan=Candidate->plan(Requested);
    const auto Joined=Candidate->admit(Peer->Handle,Plan);
    if(Joined.status!=ei::cooprost::Admission::Accepted)
        return Joined.status==ei::cooprost::Admission::Capacity?EEICoopSessionReply::Capacity:EEICoopSessionReply::InvalidRoster;
    Peer->Owner=Joined.owner;Peer->Admitted=true;
    Controller->AcceptServerIdentity(Name.TrimStartAndEnd(),FString());
    if(!PublishRoster(MoveTemp(Candidate))){Peer->Owner=ei::cooprost::Uncontrolled;Peer->Admitted=false;return EEICoopSessionReply::InvalidRoster;}
    if(EICoopSessionIdentity::MenuSession())
    {
        Peer->ResumeKey=FGuid::NewGuid();
        Controller->ClientSessionResumeKey(Peer->ResumeKey);
        OfferLobbyHeroes(*Peer);  // GH-316
    }
    AnnouncePlayer(Name.TrimStartAndEnd(),ei::netmenu::PlayerNotice::Joined);
    Controller->ClientSessionWorldStatus(int64(Authority->Epoch),uint8(WorldPhase()));
    return EEICoopSessionReply::Accepted;
}
bool UEICoopSessionSubsystem::PublishRoster(TUniquePtr<ei::cooprost::Kernel> Candidate)
{
    auto& State=*Authority;if(State.Revision>=uint64(MAX_int64))return false;
    auto Frame=CoopSessionProjection(State,ei::cooprost::Host,Candidate.Get());Frame.revision=State.Revision+1;Frame.kind=ei::coopv4::Kind::Delta;Frame.baseRevision=State.HostProjection.revision();
    std::vector<uint8_t> Encoded;auto Projection=State.HostProjection;
    if(ei::coopv4::encode(Frame,Encoded)!=ei::coopv4::Error::None || Projection.apply(Frame)!=ei::coopv4::Apply::Accepted)return false;
    if(Candidate)State.Roster=MoveTemp(Candidate);
    State.Revision=Frame.revision;State.HostProjection=MoveTemp(Projection);
    if(EIServer::Requested())EIServer::Log(FString::Printf(TEXT("players %d"),Connected()));
    if(State.Gameplay)RebaselineGameplay();
    for(const auto& Row:Frame.owners)State.KnownLabels[Row.owner.value]=Row.label;
    for(const auto& Peer:State.Peers)if(Peer->Admitted)if(auto Controller=Peer->Controller.Get())SendRoster(Controller,Peer->LastSent==0);
    return true;
}
void UEICoopSessionSubsystem::SendRoster(AEICoopSessionPlayerController* Controller,bool Baseline)
{
    auto& State=*Authority;auto Peer=CoopSessionPeer(State,Controller);
    if(!Peer || !Peer->Admitted || Peer->Closing || !CoopSessionRemoteIdentity(State,*Peer,Controller))return;
    auto Frame=CoopSessionProjection(State,Peer->Owner);
    if(!Baseline){Frame.kind=ei::coopv4::Kind::Delta;Frame.baseRevision=Peer->LastSent;}
    std::vector<uint8_t> Encoded;if(ei::coopv4::encode(Frame,Encoded)!=ei::coopv4::Error::None)return;
    TArray<uint8> Bytes;Bytes.Append(Encoded.data(),int32(Encoded.size()));
    // A newly admitted transport may have missed the quest offer and the host's zone entry.
    if (Peer->LastSent == 0)
        if (const auto* Lmp = UEILmpSubsystem::Get(Controller)) Lmp->PublishTo(Controller);
    Controller->ClientSessionRoster(State.Manifest,Bytes);Peer->LastSent=State.Revision;Peer->LastRosterAt=State.World->GetRealTimeSeconds();Peer->Delivery->target(State.Epoch,State.Revision);
}
bool UEICoopSessionSubsystem::Acknowledge(AEICoopSessionPlayerController* Controller,int64 Epoch,int64 Revision)
{
    if(!Authority || Epoch<=0 || Revision<=0)return false;auto Peer=CoopSessionPeer(*Authority,Controller);
    return Peer && Peer->Admitted && CoopSessionRemoteIdentity(*Authority,*Peer,Controller) && Peer->Delivery->acknowledge(uint64(Epoch),uint64(Revision));
}
void UEICoopSessionSubsystem::Disconnect(AController* Controller)
{
    if(!Authority || !Controller)return;
    if(Authority->Host.Get()==Controller){RetireAuthority();return;}
    for(int32 Index=0;Index<Authority->Peers.Num();++Index)
        if(Authority->Peers[Index]->Controller.Get()==Controller)
        {
            RemovePeer(Index);
            return;
        }
}

void UEICoopSessionSubsystem::RemovePeer(int32 Index,bool bReplaced)
{
    auto& A=*Authority;
    const auto& Peer=*A.Peers[Index];
    const auto Handle=Peer.Handle;
    const int64 Human=Peer.Owner.value;
    const bool Admitted=Peer.Admitted;
    // Refund before roster removal or any later admission can reuse this owner.
    const bool bSwapChanged=Admitted && RefundSessionSwaps(Human);
    if(Admitted && !bReplaced)if(auto Leaving=Peer.Controller.Get())AnnouncePlayer(Leaving->SessionDisplayName(),Peer.Departure);
    if(auto Game=A.Gameplay) {
        ReleasePeerGameplay(Handle.value,Human);
        // LmpTravel: a guest gone to a base of its own takes its hero out of the quest; it comes
        // back with the character that base sent, not the one left here.
        if(auto* Lmp=UEILmpSubsystem::Get(this);Lmp && Lmp->TakeDeparted(Human)) {
            A.CarriedHeroes.Remove(Human);A.ArrivingHeroes.Remove(Human);
            if(const int64 Entity=Game->OwnerEntity.FindRef(Human))if(auto Left=Game->Entities.FindRef(Entity).Get())
            {Game->Metadata.Remove(Entity);Game->EntityIds.Remove(uint64(Entity));Game->Entities.Remove(Entity);Game->EntityForUnit.Remove(Left);Left->Destroy();}
            Game->OwnerEntity.Remove(Human);
        }
    }
    // CoopProgress._on_peer_gone: no story credit while the player is away. PAR-62a3932: nor a trader screen
    // (net_status.gd keys _trading by the peer, and a returning controller never sends its "not trading").
    if(Admitted)if(auto* G=A.Guests.Find(Human)){ei::coopguest::detach(G->Joiner);G->LastPackage=0;G->bTrading=false;}
    A.Roster->disconnect(Handle);A.Peers.RemoveAt(Index);
    if(Admitted && !bReplaced)ResumeWaitingSpells();
    if(Admitted && !bReplaced)PublishRoster();
    if(bSwapChanged)PublishSwapChanges();
}
void UEICoopSessionSubsystem::ReleasePeerGameplay(uint64 Handle,int64 Human)
{
    if(!Authority)return;
    auto& A=*Authority;
    // Before: only the session's world's context; a guest that dropped out at the base it visits alone stayed a
    // peer of the held zone, its connection current there, its hero still under its direct control (GitHub #314).
    TArray<TSharedPtr<FEICoopSessionGameplayState>> Contexts;
    if(A.Gameplay)Contexts.Add(A.Gameplay);
    if(const auto Own=EICoopOwnerContext(A,Human);Own && Own!=A.Gameplay)Contexts.Add(Own);
    for(const auto& Game:Contexts)
    {
        // A hero left behind stays in the world, alive or fallen, as the player's one record for its return
        // (Session._on_peer_disconnected keeps the orphan unit). No copy is taken beside it (CL-36): saves and
        // travel read the actor; an LMP login brings the character its own game sent (session.gd erases heroes).
        if(Game->Core)Game->Core->disconnect(Handle);
        Game->Peers.Remove(Handle);Game->PendingReceipts.Remove(Handle);Game->CoreAdmitted.Remove(Handle);
        if(auto Unit=Game->Entities.FindRef(Game->OwnerEntity.FindRef(Human)).Get())
            if(auto AI=Cast<AEIUnitAI>(Unit->GetController()))
            {
                if(auto* Mode=Game->Mode.Get(); Mode && AI->bDirectControlled)
                {
                    ei::coop::Command Release;
                    Release.action=ei::coop::Action::DirectRelease;
                    EICoopCommand::Execute(*Mode,*Unit,nullptr,Release);
                }
                AI->ScriptStop();
            }
    }
}
void UEICoopSessionSubsystem::ServiceLobby(UWorld* World)
{
    if(!Authority || Authority->World.Get()!=World)return;
    if(Authority->WorldLease.phase()==ei::coopworld::Phase::Loading && FPlatformTime::Seconds()>Authority->WorldStartDeadline)
    {AbortWorldStart(World,TEXT("new campaign world loading deadline expired"));return;}
    // Called at most once per second by the lobby mode. No per-frame roster,
    // metadata, unit or string scan is introduced by this foundation.
    const double Now=World->GetRealTimeSeconds();
    for(int32 Index=Authority->Peers.Num()-1;Index>=0;--Index)
    {
        const auto& Peer=Authority->Peers[Index];auto Controller=Peer->Controller.Get();
        if(!Controller)
        {
            bool bTransferring=false;
            if(const auto* Transport=Peer->Transport.Get())
                for(const auto& Pair:Authority->Transfers)
                {
                    const auto& Transfer=Pair.Value;
                    if(Transfer.Connection==Peer->Handle.value && Transfer.Epoch==Authority->Epoch &&
                        Transfer.Transport.Get()==Transport)
                    {
                        bTransferring=true;
                        break;
                    }
                }
            if(!bTransferring)RemovePeer(Index);
        }
        else if(!Peer->Closing && ((!Peer->Admitted && Now-Peer->PendingSince>15 && !(Peer->FetchUntil>Now)) ||
            (Peer->Admitted && !Peer->Delivery->canPose(Authority->Epoch,Authority->Revision) && Now-Peer->LastRosterAt>30)))
        {Peer->Closing=true;if(auto Transport=Peer->Transport.Get())Transport->Close();}
    }
}
void UEICoopSessionSubsystem::ReleaseWorld(UWorld* World)
{
    if(!Authority)return;
    // Only the explicitly prepared source-world handover may outlive EndPlay.
    if(World && Authority->WorldLease.holdSource(EICoopWorldKey(World)))return;
    if(Authority->World.Get()==World)RetireAuthority(true);
}
void UEICoopSessionSubsystem::RetireAuthority(bool bWorldLost)
{
    FWorldDelegates::OnWorldPreActorTick.RemoveAll(this);
    FWorldDelegates::OnWorldPostActorTick.RemoveAll(this);
    if(Authority) {
        RefundSessionSwaps();
        // Engine exit already revokes every endpoint; do not enqueue new RPCs
        // into a net driver being torn down. Unexpected world loss still fails.
        if(bWorldLost && Authority->Gameplay && !IsEngineExitRequested())FailGameplay(TEXT("session gameplay world lease ended"));
        Authority.Reset();
    }
    ResetSwapPresentation();
}
bool UEICoopSessionSubsystem::ReadOwner(const APlayerController* Controller,int64& Owner) const
{
    Owner=-1;if(!Authority || !Controller || Authority->WorldLease.phase()==ei::coopworld::Phase::Failed)return false;
    if(Authority->Host.Get()==Controller && CoopSessionLocalIdentity(Controller,GetGameInstance(),Authority->World.Get())){Owner=0;return true;}
    const auto SessionController=Cast<AEICoopSessionPlayerController>(Controller);auto Peer=CoopSessionPeer(*Authority,SessionController);
    if(!Peer || !Peer->Admitted || !CoopSessionRemoteIdentity(*Authority,*Peer,SessionController))return false;
    const auto Assigned=Authority->Roster->authenticatedOwner(Peer->Handle);if(!Assigned || *Assigned!=Peer->Owner)return false;
    Owner=Assigned->value;return true; // Never cast into the old int32 facade.
}
int32 UEICoopSessionSubsystem::Connected() const{return Authority && Authority->Host.IsValid()?int32(Authority->Roster->peers().size())-(EIServer::Requested()?1:0):0;}
bool UEICoopSessionSubsystem::IsRosterAcknowledged(const AEICoopSessionPlayerController* Controller) const
{
    if(!Authority)return false;auto Peer=CoopSessionPeer(*Authority,Controller);
    return Peer && Peer->Admitted && CoopSessionRemoteIdentity(*Authority,*Peer,Controller) && Peer->Delivery->canPose(Authority->Epoch,Authority->Revision);
}
bool UEICoopSessionSubsystem::CanStart(const APlayerController* Controller) const
{
    int64 Owner=-1;if(!Authority || Authority->WorldLease.phase()!=ei::coopworld::Phase::Lobby || Authority->Started || Authority->Starting || !Authority->GameplayStart || !ReadOwner(Controller,Owner) || Owner!=0)return false;
    for(const auto& Peer:Authority->Peers)if(!Peer->Admitted || !IsRosterAcknowledged(Peer->Controller.Get()))return false;
    return true; // No requirement for another player: host-alone is valid.
}
bool UEICoopSessionSubsystem::BindGameplayStart(UWorld* World,TFunction<bool(UWorld*,const ei::cooprost::Document&,FString&)> Backend)
{
    if(!Authority || Authority->World.Get()!=World || Authority->Started || Authority->Starting || !Backend)return false;
    Authority->GameplayStart=MoveTemp(Backend);return true;
}
bool UEICoopSessionSubsystem::RequestStart(APlayerController* Controller,FString& Error)
{
    if(!CanStart(Controller)){Error=TEXT("native session start is not ready");return false;}
    auto State=Authority;State->Starting=true;ON_SCOPE_EXIT{State->Starting=false;};
    const bool Started=State->GameplayStart(State->World.Get(),State->Roster->document(),Error);
    if(Started)State->Started=true;return Started;
}
const ei::coopv4::State* UEICoopSessionSubsystem::HostRoster() const{return Authority?&Authority->HostProjection:nullptr;}

bool UEICoopSessionSubsystem::ResetRosterForWorld(UWorld* Target)
{
    if(!Authority || !Target || Authority->Epoch>=uint64(MAX_int64))return false;
    auto& S=*Authority;auto Frame=CoopSessionProjection(S,ei::cooprost::Host);
    Frame.epoch=S.Epoch+1;Frame.revision=1;Frame.baseRevision=0;Frame.kind=ei::coopv4::Kind::Baseline;
    ei::coopv4::State Projected;if(Projected.apply(Frame)!=ei::coopv4::Apply::Accepted)return false;
    S.Epoch=Frame.epoch;S.Revision=1;S.HostProjection=MoveTemp(Projected);S.World=Target;
    for(auto& Peer:S.Peers){Peer->LastSent=0;Peer->Delivery->target(S.Epoch,S.Revision);}
    return true;
}

uint64 UEICoopSessionSubsystem::CaptureTravelController(APlayerController* Previous)
{
    if(!Authority || !Previous || Previous->GetWorld()!=Authority->World.Get() ||
        Authority->WorldLease.phase()==ei::coopworld::Phase::Lobby || Authority->WorldLease.phase()==ei::coopworld::Phase::Failed ||
        !Authority->NextTransfer || Authority->NextTransfer==MAX_uint64)return 0;
    auto& S=*Authority;FEICoopSessionAuthority::FControllerTransfer Transfer;Transfer.Epoch=S.Epoch;
    if(S.Host.Get()==Previous)
    {
        int64 Owner=-1;if(!ReadOwner(Previous,Owner) || Owner!=0)return 0;
        Transfer.Local=Cast<ULocalPlayer>(Previous->Player);S.Host.Reset();
    }
    else
    {
        auto Peer=CoopSessionPeer(S,Cast<AEICoopSessionPlayerController>(Previous));
        if(!Peer || Peer->Closing || !CoopSessionRemoteIdentity(S,*Peer,Cast<AEICoopSessionPlayerController>(Previous)) ||
            Peer->Transport->PlayerController!=Previous)return 0;
        int64 Owner=-1;if(Peer->Admitted && (!ReadOwner(Previous,Owner) || Owner!=Peer->Owner.value))return 0;
        Transfer.Connection=Peer->Handle.value;Transfer.Transport=Peer->Transport;
        // Revoke the OLD controller backlink before UE replaces it. Same
        // UNetConnection alone cannot grant the stale controller authority.
        Peer->Controller.Reset();
    }
    const uint64 Ticket=S.NextTransfer++;S.Transfers.Add(Ticket,MoveTemp(Transfer));EICoopWorldStartSmoke::Revoked(this,Previous,Ticket);return Ticket;
}
bool UEICoopSessionSubsystem::RestoreTravelController(uint64 Ticket,APlayerController* Current)
{
    if(!Authority)return false;auto& S=*Authority;FEICoopSessionAuthority::FControllerTransfer Transfer;
    if(!Ticket || !S.Transfers.RemoveAndCopyValue(Ticket,Transfer))return false; // single use
    const bool SameWorld=Current && Current->HasAuthority() && Current->GetWorld()==S.World.Get() && Transfer.Epoch==S.Epoch;
    if(!Transfer.Connection)
    {
        if(SameWorld && Transfer.Local.IsValid() && Cast<ULocalPlayer>(Current->Player)==Transfer.Local.Get() &&
            CoopSessionLocalIdentity(Current,GetGameInstance(),S.World.Get()))
        {S.Host=Current;EICoopWorldStartSmoke::Restored(this,Current,Ticket);return true;}
        AbortWorldStart(S.World.Get(),TEXT("local host controller migration failed"));return false;
    }
    for(int32 Index=0;Index<S.Peers.Num();++Index)if(S.Peers[Index]->Handle.value==Transfer.Connection)
    {
        auto& Peer=*S.Peers[Index];auto Endpoint=Cast<AEICoopSessionPlayerController>(Current);
        auto Transport=Transfer.Transport.Get();
        if(SameWorld && Endpoint && Transport && Peer.Transport.Get()==Transport && !Peer.Closing &&
            Endpoint->GetNetConnection()==Transport && Transport->PlayerController==Endpoint)
        {
            Peer.Controller=Endpoint;
            int64 Owner=-1;
            if(CoopSessionRemoteIdentity(S,Peer,Endpoint) && (!Peer.Admitted || (ReadOwner(Endpoint,Owner) && Owner==Peer.Owner.value)))
            {
                Peer.LastSent=0;Peer.Delivery->target(S.Epoch,S.Revision);
                // The replaced controller keeps the player's name for chat and the hero.
                if (const auto Label = S.FindLabel(Peer.Owner.value); Peer.Admitted && Label.IsSet())
                    Endpoint->AcceptServerIdentity(Label.GetValue(), FString());
                if(Peer.Admitted)SendRoster(Endpoint,true);
                // PAR-62a3932: the new controller starts not trading (bGuestTradingSent false), so the host forgets it too.
                if(Peer.Admitted)if(auto* G=S.Guests.Find(Peer.Owner.value))G->bTrading=false;
                Endpoint->ClientSessionWorldStatus(int64(S.Epoch),uint8(WorldPhase()));return true;
            }
        }
        // Close ONLY the captured owned transport, never a replacement or
        // unrelated caller's connection. Revoke its old roster grant as well.
        const bool bClose=Transport && Peer.Transport.Get()==Transport;
        Peer.Closing=true;
        RemovePeer(Index);
        if(bClose)Transport->Close();
        return false;
    }
    return false;
}

FString UEICoopSessionSubsystem::HostModsConfig() const
{
    if(!Authority)return {};
    const auto Offer=ei::modstore::joinOffer(TCHAR_TO_UTF8(*Authority->Manifest.Mods),CoopSessionSharesPackages());
    return FString(UTF8_TO_TCHAR(Offer.c_str()));
}
