#include "EICoopGameMode.h"
#include "EICoopCommandFacade.h"
#include "EICoopPlayerController.h"
#include "EICoopInternal.h"
#include "EICoopTypes.h"
#include "EICoopViewWire.h"
#include "EIUnit.h"
#include "EIMapActor.h"
#include "EIUnitAI.h"
#include "EIPlayerController.h"
#include "EIFigureComponent.h"
#include "EIGameData.h"
#include "EIHostilitySubsystem.h"
#include "EIFormats_spells.h"
#include "EISpells.h"
#include "EIScriptSubsystem.h"
#include "Engine/NetDriver.h"
#include "Engine/NetConnection.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "IPAddress.h"
#include "NavigationSystem.h"
#include "NavigationPath.h"
#include "GameFramework/SpectatorPawn.h"
#include "GameFramework/HUD.h"
#include "EIHUD.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Misc/FileHelper.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonSerializer.h"
#include "Serialization/JsonWriter.h"

namespace EICoopBridge
{
bool CanCommand(const AEIUnit *Unit, ei::coop::Action Action)
{
    return Unit && Unit->bPlayerUnit && Unit->IsAlive() &&
           AEIPlayerController::Obeys(Unit, Action == ei::coop::Action::Move     ? "move"
                                            : Action == ei::coop::Action::Attack ? "attack"
                                            : Action == ei::coop::Action::Cast   ? "cast"
                                                                                 : "stop");
}
} // namespace EICoopBridge

#include "EICoopState.h"

namespace
{
FEICoopMotion CoopMotion(int64 Id, AEIUnit *U)
{
    return EICoopViewWire::CaptureMotion(*U, Id, 1);
}
bool CoopGoal(AEICoopGameMode *Mode, AEIUnit *Unit, FVector2D &Out)
{
    auto Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(Mode->GetWorld());
    if (!Nav)
        return false;
    float Best = 2500;
    bool Found = false;
    for (int32 I = 0; I < 24; ++I)
    {
        float A = I * UE_TWO_PI / 24;
        FNavLocation Spot;
        if (!Nav->ProjectPointToNavigation(Unit->FeetLocation() + FVector(FMath::Cos(A) * 600, FMath::Sin(A) * 600, 0),
                                           Spot, FVector(120, 120, 3000)))
            continue;
        if (FVector::Dist2D(Unit->FeetLocation(), Spot.Location) < 450)
            continue;
        auto Path =
            UNavigationSystemV1::FindPathToLocationSynchronously(Mode, Unit->GetActorLocation(), Spot.Location, Unit);
        if (Path && Path->IsValid() && !Path->IsPartial() && Path->GetPathLength() < Best)
        {
            Best = Path->GetPathLength();
            Out = FVector2D(Spot.Location.X / 100, -Spot.Location.Y / 100);
            Found = true;
        }
    }
    return Found;
}
TSharedRef<FJsonObject> CoopManifestJson(const FEICoopManifest &Manifest)
{
    auto Json = MakeShared<FJsonObject>();
    Json->SetNumberField(TEXT("protocol"), Manifest.Protocol);
    Json->SetStringField(TEXT("campaign"), Manifest.Campaign);
    Json->SetStringField(TEXT("content"), Manifest.Content);
    Json->SetStringField(TEXT("rules"), Manifest.Rules);
    return Json;
}
void CoopWrite(const FString &Path, const TSharedRef<FJsonObject> &Json)
{
    if (Path.IsEmpty())
        return;
    FString Text;
    FJsonSerializer::Serialize(Json, TJsonWriterFactory<>::Create(&Text));
    FFileHelper::SaveStringToFile(Text, *Path, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM);
}
} // namespace
AEICoopGameMode::AEICoopGameMode()
{
    PlayerControllerClass = AEICoopPlayerController::StaticClass();
    DefaultPawnClass = ASpectatorPawn::StaticClass();
    HUDClass = AEIHUD::StaticClass();
    CoopAuthority = MakeShared<FEICoopAuthorityState>();
}
void AEICoopGameMode::InitGame(const FString &MapName, const FString &Options, FString &ErrorMessage)
{
    FString Bind, User, OptionsFile;
    auto Cmd = FCommandLine::Get();
    if (!FParse::Value(Cmd, TEXT("MULTIHOME="), Bind) || Bind != TEXT("127.0.0.1") ||
        !FParse::Value(Cmd, TEXT("UserDir="), User) || !FParse::Value(Cmd, TEXT("EIOptionsFile="), OptionsFile) ||
        !FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(OptionsFile),
                                  FPaths::ConvertRelativePathToFull(User)))
    {
        ErrorMessage = TEXT("co-op prototype requires explicit loopback and owned profile");
        FPlatformMisc::RequestExitWithStatus(false, 3);
        return;
    }
    FParse::Value(Cmd, TEXT("EICoopResult="), CoopAuthority->Result);
    FParse::Value(Cmd, TEXT("EICoopReady="), CoopAuthority->ReadyFile);
    CoopAuthority->Probe = FParse::Param(Cmd, TEXT("EICoopProbe"));
    CoopAuthority->Combat = FParse::Param(Cmd, TEXT("EICoopCombatProbe"));
    Super::InitGame(MapName, Options, ErrorMessage);
}
void AEICoopGameMode::PreLogin(const FString &Options, const FString &Address, const FUniqueNetIdRepl &UniqueId,
                               FString &ErrorMessage)
{
    if (!EICoopBridge::IsLoopback(Address))
    {
        ErrorMessage = TEXT("loopback-only prototype");
        return;
    }
    Super::PreLogin(Options, Address, UniqueId, ErrorMessage);
}
void AEICoopGameMode::PostLogin(APlayerController *Player)
{
    Super::PostLogin(Player);
    if (auto PC = Cast<AEICoopPlayerController>(Player); PC && PC->GetNetConnection())
    {
        auto &P = CoopAuthority->Peers.AddDefaulted_GetRef();
        P.Controller = PC;
        P.Connection = CoopAuthority->NextConnection++;
    }
}
void AEICoopGameMode::Logout(AController *Exiting)
{
    if (CoopAuthority)
    {
        for (auto &Peer : CoopAuthority->Peers)
            if (Peer.Controller.Get() == Exiting && CoopAuthority->Core)
                CoopAuthority->Core->disconnect(Peer.Connection);
    }
    Super::Logout(Exiting);
}
void AEICoopGameMode::StartPlay()
{
    Super::StartPlay();
    auto &S = *CoopAuthority;
    S.Manifest = EICoopBridge::Manifest(this, S.Error);
    if (!S.Error.IsEmpty() || !Map || Party.Num() != 2)
    {
        S.Error = TEXT("host requires loaded real zone and two party bodies");
        return;
    }
    S.Core = MakeUnique<ei::coop::Authority>(EICoopBridge::Portable(S.Manifest));
    const auto Size = Map->SizeEI();
    S.Core->begin_world(1, TCHAR_TO_UTF8(*S.Zone), {0, 0, Size.X, Size.Y});
    int64 Id = 1;
    for (AEIUnit *U : Units)
        if (U)
        {
            U->SetReplicates(false);
            U->SetReplicateMovement(false);
            S.Entities.Add(Id, U);
            if (U == Party[0])
                S.HostEntity = Id;
            if (U == Party[1])
                S.GuestEntity = Id;
            ++Id;
        }
    for (auto &Pair : S.Entities)
        if (auto U = Pair.Value.Get(); U && U->bPlayerUnit)
            S.Core->grant(Pair.Key, U == Party[1] ? 1 : 0);
    S.Core->allow_world_commands();
    S.GuestStart = Party[1]->FeetLocation();
    S.HostStart = Party[0]->FeetLocation();
    for (AEIUnit *U : Party)
    {
        U->bAggressive = false;
        if (auto AI = Cast<AEIUnitAI>(U->GetController()))
            AI->ScriptStop();
    }
}
void AEICoopGameMode::Hello(AEICoopPlayerController *Sender, const FEICoopManifest &Manifest)
{
    auto &S = *CoopAuthority;
    for (auto &Peer : S.Peers)
        if (Peer.Controller.Get() == Sender)
        {
            if (!S.Core || !S.Loaded)
            {
                return;
            }
            if (Peer.Hello)
            {
                return;
            }
            auto Connection = Sender->GetNetConnection();
            const FString Address = Connection ? Connection->LowLevelGetRemoteAddress(false) : FString();
            const bool Loopback = Connection && EICoopBridge::IsLoopback(Address);
            const auto Status = S.Core->admission_status(Peer.Connection, 1, EICoopBridge::Portable(Manifest));
            if (!Connection || !Loopback || !S.Core->admit(Peer.Connection, 1, EICoopBridge::Portable(Manifest)))
            {
                ++S.Refused;
                const FString Reason = !Connection ? TEXT("no_net_connection")
                                       : !Loopback ? TEXT("not_loopback")
                                                   : UTF8_TO_TCHAR(ei::coop::admissionName(Status));
                auto Diagnostic = MakeShared<FJsonObject>();
                Diagnostic->SetStringField(TEXT("reason"), Reason);
                Diagnostic->SetObjectField(TEXT("expected"), CoopManifestJson(S.Manifest));
                Diagnostic->SetObjectField(TEXT("received"), CoopManifestJson(Manifest));
                const auto &CoreExpected = S.Core->expected_manifest();
                auto CoreJson = MakeShared<FJsonObject>();
                CoreJson->SetNumberField(TEXT("protocol"), CoreExpected.protocol);
                CoreJson->SetStringField(TEXT("campaign"), UTF8_TO_TCHAR(CoreExpected.campaign.c_str()));
                CoreJson->SetStringField(TEXT("content"), UTF8_TO_TCHAR(CoreExpected.content.c_str()));
                CoreJson->SetStringField(TEXT("rules"), UTF8_TO_TCHAR(CoreExpected.rules.c_str()));
                Diagnostic->SetObjectField(TEXT("core_expected"), CoreJson);
                Diagnostic->SetStringField(TEXT("remote_address"), Address);
                Diagnostic->SetBoolField(TEXT("has_net_connection"), Connection != nullptr);
                Diagnostic->SetBoolField(TEXT("loopback"), Loopback);
                Diagnostic->SetNumberField(TEXT("connection_handle"), double(Peer.Connection));
                Diagnostic->SetNumberField(TEXT("core_peers_before"), double(S.Core->peers()));
                Diagnostic->SetStringField(TEXT("core_admission_status"),
                                           UTF8_TO_TCHAR(ei::coop::admissionName(Status)));
                CoopWrite(S.Result + TEXT(".admission.json"), Diagnostic);
                UE_LOG(LogTemp, Warning,
                       TEXT("Coop hello refused: %s; expected protocol=%d campaign=%s rules=%s; received protocol=%d "
                            "campaign=%s rules=%s; peers=%d connection=%llu address=%s"),
                       *Reason, S.Manifest.Protocol, *S.Manifest.Campaign, *S.Manifest.Rules, Manifest.Protocol,
                       *Manifest.Campaign, *Manifest.Rules, int32(S.Core->peers()), Peer.Connection, *Address);
                Sender->ClientFinished(FString(TEXT("hello_refused_")) + Reason);
                return;
            }
            Peer.Hello = true;
            Peer.PlayerSlot = 1; // Assigned only after actual authenticated admission; current native two-party scope.
            SendBaseline(Sender);
            return;
        }
}
void AEICoopGameMode::SendBaseline(AEICoopPlayerController *Sender)
{
    auto &S = *CoopAuthority;
    FEICoopAuthorityState::FPeer* Recipient = nullptr;
    for(auto& Peer:S.Peers)if(Peer.Controller.Get()==Sender && Peer.Hello)Recipient=&Peer;
    if(!Recipient || Recipient->PlayerSlot<0)return;
    TArray<FEICoopSpawn> Rows;
    Recipient->SentMetadata.Reset();
    for(auto& Pair:S.Entities)
        if(auto Unit=Pair.Value.Get())
        {
            FEICoopSpawn Row;
            Row.View=MetadataFor(Pair.Key,Unit);
            Row.Motion=CoopMotion(Pair.Key,Unit);
            Row.Motion.MetadataVersion=Row.View.Version;
            if(Pair.Key==S.GuestEntity)S.BaselineGuestSentFeet=Row.Motion.Feet;
            Recipient->SentMetadata.Add(Pair.Key,Row.View.Version);
            Rows.Add(MoveTemp(Row));
        }
    Recipient->BaselineSerial=++S.Serial;
    Sender->ClientBaseline(S.Manifest,int64(S.Core->epoch()),Recipient->BaselineSerial,S.GuestEntity,S.HostEntity,S.Goal,Recipient->PlayerSlot,Rows);
}
void AEICoopGameMode::BaselineReady(AEICoopPlayerController *Sender, int64 Epoch, int64 Serial)
{
    auto &S = *CoopAuthority;
    for (auto &Peer : S.Peers)
        if (Peer.Controller.Get() == Sender && Peer.Hello && !Peer.Ready && S.Core && Serial == Peer.BaselineSerial &&
            S.Core->baseline_ready(Peer.Connection, uint64(Epoch)))
        {
            Peer.Ready = true;
            ++S.BaselineAcks;
            BeginViewProbe(Sender);
            if (S.Combat && S.CombatStage == 0)
                SendCombatStage(Sender, 1);
            if (Epoch == 2 && S.Probe)
            {
                // Reliable baseline bytes can still saturate this connection.
                // Keep the negative control pending for the normal send budget.
                Peer.PendingStaleProbe = true;
                Peer.StaleProbe.reset();
            }
            return;
        }
}
void AEICoopGameMode::QueueIntent(AEICoopPlayerController *Sender, int64 Sequence, int64 Epoch, const FString &Zone,
                                  uint8 Action, int64 Entity, const FVector2D &Goal, bool bRun)
{
    QueueRemoteIntent(Sender,Sequence,Epoch,Zone,{ei::coop::Action(Action),uint64(Entity),Goal.X,Goal.Y,bRun});
}
void AEICoopGameMode::QueueRemoteIntent(AEICoopPlayerController* Sender, int64 Sequence, int64 Epoch, const FString& Zone,
                                        const ei::coop::Command& Command)
{
    auto &S = *CoopAuthority;
    if (S.Pending.Num() >= 128 || Zone.Len() > 128)
    {
        // Invalid framing is not buffered and cannot keep an authenticated stream alive.
        if (Sender && Sender->GetNetConnection())
            Sender->GetNetConnection()->Close();
        return;
    }
    FEICoopAuthorityState::FInput Input;
    Input.Sender = Sender;
    Input.Value = {uint64(Sequence),uint64(Epoch),TCHAR_TO_UTF8(*Zone),Command};
    S.Pending.Add(Input);
}
bool AEICoopGameMode::TryGetAuthorityOwner(const AEIUnit* Unit, int32& Player, uint64& Epoch) const
{
    Player = -1;
    Epoch = 0;
    if (!HasAuthority() || GetNetMode() == NM_Client || !Unit || Unit->GetWorld() != GetWorld() ||
        !CoopAuthority || !CoopAuthority->Loaded || !CoopAuthority->Core || !CoopAuthority->Core->epoch()) return false;
    const auto& S = *CoopAuthority;
    for (const auto& Pair : S.Entities)
        if (Pair.Value.Get() == Unit)
        {
            ei::coop::Player LedgerOwner = 0;
            if (!S.Core->owner(uint64_t(Pair.Key), LedgerOwner) || LedgerOwner < 0 || LedgerOwner > 5) return false;
            Player = int32(LedgerOwner);
            Epoch = S.Core->epoch();
            return true;
        }
    return false;
}
bool AEICoopGameMode::QueueLocalHost(APlayerController* Sender, const ei::coop::Command& Command)
{
    auto& S = *CoopAuthority;
    auto LocalPlayer = Sender ? Cast<ULocalPlayer>(Sender->Player) : nullptr;
    // This is a C++ authority entry, never an RPC. Remote callers have only
    // QueueIntent/QueueCombatIntent through their authenticated owning PC.
    if (!HasAuthority() || GetNetMode() == NM_Client || !Sender || Sender->GetWorld() != GetWorld() ||
        !Sender->HasAuthority() || !Sender->IsLocalController() || Sender->GetNetConnection() ||
        !LocalPlayer || LocalPlayer->PlayerController != Sender || LocalPlayer->GetPlayerController(GetWorld()) != Sender ||
        LocalPlayer->GetGameInstance() != GetGameInstance() ||
        !S.Core || !S.Loaded || S.Finished || !S.Error.IsEmpty())
        return false;
    FEICoopAuthorityState::FInput Input;
    Input.LocalHost = true;
    Input.Value = {++S.LocalSequence, S.Core->epoch(), TCHAR_TO_UTF8(*S.Zone), Command};
    S.Pending.Add(MoveTemp(Input));
    return true;
}
ei::coop::Receipt AEICoopGameMode::DispatchAuthorityInput(uint64 Connection, const ei::coop::Envelope& Value)
{
    auto& S = *CoopAuthority;
    if (!S.Core)
        return {};
    ++S.Received;
    TSharedPtr<FEIGroupMove> Group;
    auto Receipt = S.Core->receive(
        Connection, Value,
        [&](ei::coop::Player Player, const ei::coop::Command &Cmd) {
            auto U = S.Entities.FindRef(int64(Cmd.actor)).Get();
            if (Player > 1)
                return false;
            return EICoopCommand::CanExecute(*this,U,S.Entities.FindRef(int64(Cmd.target)).Get(),Cmd);
        },
        [&](ei::coop::Player, const ei::coop::Command &Cmd) {
            auto U=S.Entities.FindRef(int64(Cmd.actor)).Get();
            EICoopCommand::Execute(*this,*U,S.Entities.FindRef(int64(Cmd.target)).Get(),Cmd,false,nullptr,0,
                EICoopCommand::MoveGroup(Cmd,S.Entities,Group));
            if(Cmd.action==ei::coop::Action::Move)++S.Moves;
            else if(Cmd.action==ei::coop::Action::Stop) {
                ++S.Stops;
                if (S.Combat && S.CombatStage == 5)
                {
                    S.PaidStoppedBeforeRelease = UEISpellSubsystem::Get(this)->Heals == S.PaidHealsBefore;
                    S.PaidAtStop = S.PaidManaBefore - U->Mana;
                }
            } else if(Cmd.action==ei::coop::Action::Attack)++S.Attacks;
            else ++S.CastIntents;
        });
    S.Applied += int32(Receipt.applied);
    S.Rejected += int32(Receipt.rejected.size());
    S.Duplicates +=
        Receipt.applied == 0 && Receipt.rejected.empty() && Value.sequence <= Receipt.acknowledged
            ? 1
            : 0;
    return Receipt;
}
void AEICoopGameMode::Tick(float DeltaSeconds)
{
    Super::Tick(DeltaSeconds);
    auto &S = *CoopAuthority;
    S.Age += DeltaSeconds;
    if (S.Finished)
    {
        if (S.FinishAt >= 0 && S.Age > S.FinishAt)
            FPlatformMisc::RequestExit(false);
        return;
    }
    if (!S.Error.IsEmpty() || S.Age > 180)
    {
        WriteAuthorityResult(S.Error.IsEmpty() ? TEXT("host_timeout") : S.Error);
        return;
    }
    auto Nav = FNavigationSystem::GetCurrent<UNavigationSystemV1>(GetWorld());
    if (!S.Loaded && S.Core && Nav && !Nav->IsNavigationBuildInProgress() && S.Age > 1)
    {
        auto Local = GetWorld()->GetNetDriver() ? GetWorld()->GetNetDriver()->GetLocalAddr() : nullptr;
        if (!Local.IsValid() || Local->ToString(false) != TEXT("127.0.0.1"))
        {
            WriteAuthorityResult(TEXT("listener_not_loopback"));
            return;
        }
        if (!CoopGoal(this, Party[1], S.Goal))
        {
            WriteAuthorityResult(TEXT("no real complete guest move route"));
            return;
        }
        if (S.Combat && !PrepareCombatProbe())
        {
            WriteAuthorityResult(TEXT("combat fixture setup failed"));
            return;
        }
        S.Loaded = true;
        // The opt-in fixture captures real ownership only after the same
        // loaded-world guard used by normal authoritative metadata is ready.
        PrepareViewProbe();
        auto J = MakeShared<FJsonObject>();
        J->SetStringField(TEXT("address"), Local->ToString(true));
        J->SetStringField(TEXT("bound_ip"), Local->ToString(false));
        J->SetNumberField(TEXT("port"), Local->GetPort());
        J->SetNumberField(TEXT("loaded_units"), Units.Num());
        J->SetNumberField(TEXT("party"), Party.Num());
        J->SetStringField(TEXT("content"), S.Manifest.Content);
        J->SetObjectField(TEXT("manifest"), CoopManifestJson(S.Manifest));
        CoopWrite(S.ReadyFile, J);
    }
    if (!S.Loaded)
        return;
    for (const auto &Input : S.Pending)
    {
        if (Input.LocalHost)
        {
            DispatchAuthorityInput(0, Input.Value);
            continue;
        }
        for (auto &Peer : S.Peers)
            if (Peer.Controller == Input.Sender && Peer.Hello && Peer.Controller.IsValid())
            {
                auto Receipt = DispatchAuthorityInput(Peer.Connection, Input.Value);
                TArray<uint8> Rejected;
                for (auto Reject : Receipt.rejected)
                    Rejected.Add(uint8(Reject));
                Peer.Controller->ClientIntentReceipt(int64(Receipt.acknowledged), int32(Receipt.applied), Rejected);
                if (Receipt.malformed)
                {
                    Peer.Controller->ClientFinished(TEXT("malformed_intent"));
                    if (auto Connection = Peer.Controller->GetNetConnection())
                        Connection->Close();
                }
            }
    }
    S.Pending.Reset();
    if (S.Probe && !S.Result.IsEmpty() && S.Age >= S.NextDiagnostic)
    {
        S.NextDiagnostic = S.Age + 1;
        auto Progress = MakeShared<FJsonObject>();
        AppendLiveDiagnostics(Progress);
        CoopWrite(S.Result + TEXT(".progress.json"), Progress);
    }
    auto Guest = S.Entities.FindRef(S.GuestEntity).Get();
    if (!Guest)
        return;
    S.MaxMove = FMath::Max(S.MaxMove, float(FVector::Dist2D(S.GuestStart, Guest->FeetLocation())));
    if (S.EpochAdvanced)
        S.Epoch2Move = FMath::Max(S.Epoch2Move, float(FVector::Dist2D(S.Epoch2Start, Guest->FeetLocation())));
    if (S.Probe && !S.Combat && !S.EpochAdvanced && S.Applied >= 3 && S.Rejected >= 3 &&
        Guest->GetVelocity().Size2D() < 5)
    {
        S.EpochAdvanced = true;
        S.Epoch2Start = Guest->FeetLocation();
        S.Core->begin_world(2, TCHAR_TO_UTF8(*S.Zone), {0, 0, Map->SizeEI().X, Map->SizeEI().Y});
        for (auto &Pair : S.Entities)
            if (auto U = Pair.Value.Get(); U && U->bPlayerUnit)
                S.Core->grant(Pair.Key, U == Guest ? 1 : 0);
        S.Core->allow_world_commands();
        ++S.Epochs;
        for (auto &Peer : S.Peers)
            if (Peer.Hello && Peer.Controller.IsValid())
            {
                Peer.Ready = false;
                SendBaseline(Peer.Controller.Get());
            }
    }
    if (S.Combat)
        CombatProbeTick(DeltaSeconds);
    TickViewMetadata();
    // Continue pending cycles every frame. The 100ms target applies to cycle
    // starts, not chunks; a 49-row world normally drains in four rendered ticks.
    for (auto &Peer : S.Peers)
        if (Peer.Ready && Peer.Controller.IsValid())
        {
            auto Ready = [&Peer]()
            {
                const auto Controller = Peer.Controller.Get();
                const auto Connection = Controller ? Controller->GetNetConnection() : nullptr;
                return Connection && Connection->IsNetReady();
            };
            size_t ProbeChunks = 0;
            if (Peer.PendingStaleProbe && S.Core->epoch() != 2)
            {
                Peer.PendingStaleProbe = false;
                Peer.StaleProbe.reset();
            }
            if (Peer.PendingStaleProbe)
            {
                ProbeChunks = Peer.StaleProbe.step(S.Core->epoch(), S.Age,
                    [&S](std::vector<uint64_t>& Ids) { Ids.push_back(uint64_t(S.GuestEntity)); }, Ready,
                    [&S, &Peer, &Ready](const uint64_t* Ids, size_t Count)
                    {
                        auto Unit = Count == 1 ? S.Entities.FindRef(int64(Ids[0])).Get() : nullptr;
                        if (!Unit || !Ready()) return false;
                        auto& Stale = Peer.StaleProbeChunk;
                        Stale.Reset(1);
                        auto Motion = CoopMotion(int64(Ids[0]), Unit);
                        if (const auto Metadata = S.Metadata.Find(int64(Ids[0]))) Motion.MetadataVersion = Metadata->Version;
                        Motion.Feet += FVector(100000, 0, 0);
                        Stale.Add(MoveTemp(Motion));
                        if (!Ready()) return false;
                        Peer.Controller->ClientMotion(1, 99999, Stale);
                        return true;
                    }, .1, 1, 1);
                if (ProbeChunks == 1) Peer.PendingStaleProbe = false;
            }
            Peer.Snapshots.step(S.Core->epoch(), S.Age,
                [&S](std::vector<uint64_t> &Ids)
                {
                    // Membership is stable for this cycle. Removed/expired IDs
                    // are skipped; additions enter the following cycle. Do not
                    // restart on churn and repeatedly starve the final entities.
                    Ids.reserve(size_t(S.Entities.Num()));
                    for (const auto &Pair : S.Entities)
                        if (Pair.Value.IsValid()) Ids.push_back(uint64_t(Pair.Key));
                }, Ready,
                [&S, &Peer, &Ready](const uint64_t *Ids, size_t Count)
                {
                    auto &Chunk = Peer.MotionChunk;
                    Chunk.Reset(8);
                    for (size_t Index = 0; Index < Count; ++Index)
                        if (auto Unit = S.Entities.FindRef(int64(Ids[Index])).Get())
                        {
                            auto Motion=CoopMotion(int64(Ids[Index]),Unit);
                            if(const auto Meta=S.Metadata.Find(int64(Ids[Index])))Motion.MetadataVersion=Meta->Version;
                            Chunk.Add(MoveTemp(Motion));
                        }
                    if (Chunk.IsEmpty()) return true;
                    // RPCs are still unreliable. Check immediately before the
                    // call, matching NetDriver's saturation guard, and retain
                    // this cursor on backpressure instead of consuming its IDs.
                    if (!Ready()) return false;
                    Peer.Controller->ClientMotion(int64(S.Core->epoch()), ++S.Serial, Chunk);
                    for (const auto &Motion : Chunk)
                        if (Motion.Entity == S.GuestEntity)
                        {
                            S.LastGuestSentFeet = Motion.Feet;
                            S.LastGuestSentHP = Motion.HP;
                            ++S.GuestSentFrames;
                        }
                    return true;
                }, .1, 8, 2 - ProbeChunks);
        }
}
void AEICoopGameMode::ProbeComplete(AEICoopPlayerController *Sender, int64 Epoch, int32 Snapshots, int32 Rejects,
                                    int32 StaleSnapshots, int32 NoSimulationViolations)
{
    auto &S = *CoopAuthority;
    for (auto &Peer : S.Peers)
        if (Peer.Controller.Get() == Sender && Peer.Hello && Peer.Ready && S.Probe)
        {
            if (S.Combat)
            {
                if (Epoch != 1 || Snapshots < 3 || Rejects < 8 || NoSimulationViolations != 0 || S.CombatStage != 6 ||
                    S.Applied != 8 || S.Rejected != 8 || S.Duplicates != 7 || !S.StarvedNoPay ||
                    !S.PaidStoppedBeforeRelease || S.CombatHealsNow != S.PaidHealsBefore + 1)
                {
                    WriteAuthorityResult(TEXT("combat proof incomplete"));
                    return;
                }
                ++S.RemoteCompleted;
                WriteAuthorityResult(TEXT(""));
                return;
            }
            if (Epoch != 2 || Snapshots < 3 || Rejects < 4 || StaleSnapshots < 1 || NoSimulationViolations != 0)
            {
                WriteAuthorityResult(TEXT("client_proof_incomplete"));
                return;
            }
            ++S.RemoteCompleted;
            WriteAuthorityResult(TEXT(""));
            return;
        }
}
void AEICoopGameMode::WriteAuthorityResult(const FString &Error)
{
    auto &S = *CoopAuthority;
    if (S.Finished)
        return;
    S.Finished = true;
    S.FinishAt = S.Age + 1;
    auto J = MakeShared<FJsonObject>();
    J->SetNumberField(TEXT("schema"), 1);
    J->SetStringField(TEXT("role"), TEXT("authority"));
    J->SetStringField(TEXT("error"), Error);
    J->SetNumberField(TEXT("loaded_units"), Units.Num());
    J->SetNumberField(TEXT("party"), Party.Num());
    J->SetNumberField(TEXT("applied"), S.Applied);
    J->SetNumberField(TEXT("moves"), S.Moves);
    J->SetNumberField(TEXT("stops"), S.Stops);
    J->SetNumberField(TEXT("rejected"), S.Rejected);
    J->SetNumberField(TEXT("duplicate_receipts"), S.Duplicates);
    J->SetNumberField(TEXT("baseline_acks"), S.BaselineAcks);
    J->SetNumberField(TEXT("epochs"), S.Epochs);
    J->SetNumberField(TEXT("move_cm"), S.MaxMove);
    J->SetNumberField(TEXT("epoch2_move_cm"), S.Epoch2Move);
    J->SetNumberField(TEXT("remote_completed"), S.RemoteCompleted);
    int32 AiTicks = 0, Npcs = 0;
    for (AEIUnit *U : Units)
        if (U && !U->bPlayerUnit)
        {
            ++Npcs;
            if (auto AI = Cast<AEIUnitAI>(U->GetController()))
                AiTicks += AI->AiTicks;
        }
    J->SetNumberField(TEXT("host_npcs"), Npcs);
    J->SetNumberField(TEXT("host_npc_ai_ticks"), AiTicks);
    J->SetNumberField(TEXT("host_body_displacement_cm"),
                      Party.IsValidIndex(0) ? FVector::Dist2D(S.HostStart, Party[0]->FeetLocation()) : 1e9);
    J->SetStringField(TEXT("content"), S.Manifest.Content);
    AppendLiveDiagnostics(J);
    if (S.Combat)
        AppendCombatResult(J);
    CoopWrite(S.Result, J);
    for (auto &Peer : S.Peers)
        if (Peer.Controller.IsValid())
            Peer.Controller->ClientFinished(Error);
}
