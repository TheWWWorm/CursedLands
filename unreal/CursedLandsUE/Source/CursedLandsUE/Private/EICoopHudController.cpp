#include "EICoopPlayerController.h"
#include "EIBriefings.h"
#include "EIBeltCast.h"
#include "EICoopGameMode.h"
#include "EICoopHudState.h"
#include "EICoopSessionPlayerController.h"
#include "EICoopSessionSubsystem.h"
#include "Engine/NetConnection.h"
#include "EICoopState.h"
#include "EICoopReplica.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIFormats_field_input.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "Dom/JsonObject.h"

ei::coophud::Context AEICoopPlayerController::HUDContext() const
{
    if(GetNetMode()==NM_Client)
    {
        const auto& S=*CoopClient;
        return {uint64(S.Epoch),S.LocalPlayer,S.Baseline && S.ManifestReady && !S.Finished && S.Error.IsEmpty()};
    }
    const auto Local=Cast<ULocalPlayer>(Player);
    const auto Mode=GetWorld()?GetWorld()->GetAuthGameMode<AEICoopGameMode>():nullptr;
    const bool LocalHost=HasAuthority() && IsLocalController() && !GetNetConnection() && Local &&
        Local->PlayerController==this && Local->GetPlayerController(GetWorld())==this && Local->GetGameInstance()==GetGameInstance();
    const uint64 Epoch=LocalHost && Mode?Mode->HUDWorldEpoch():0;
    return {Epoch,Epoch?0:-1,Epoch!=0};
}
const ei::unitview::Record* AEICoopPlayerController::HUDView(int64 Entity)
{
    if(!ei::coophud::valid(HUDContext()))return nullptr;
    if(GetNetMode()==NM_Client)return ReadView(Entity);
    const auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>();return Mode?Mode->ReadHUDView(Entity):nullptr;
}
AActor* AEICoopPlayerController::HUDSubject(int64 Entity) const
{
    if(!ei::coophud::valid(HUDContext()))return nullptr;
    if(GetNetMode()==NM_Client)return PresentationActor(Entity);
    const auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>();return Mode?Mode->HUDSubject(Entity):nullptr;
}
TArray<int64> AEICoopPlayerController::HUDParty()
{
    TArray<int64> Out;if(!ei::coophud::valid(HUDContext()))return Out;
    if(GetNetMode()==NM_Client)
        for(const auto& Pair:Replicas)
            if(const auto View=ReadView(Pair.Key);View && View->party && View->alive && View->identity.owner>=0)Out.Add(Pair.Key);
    if(GetNetMode()!=NM_Client)
        if(const auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>())Out=Mode->HUDParty();
    Out.Sort();return Out;
}
bool AEICoopPlayerController::HUDHero(int64 Entity) const
{
    if(GetNetMode()==NM_Client)return CoopClient->Baseline && (Entity==CoopClient->Owned || Entity==CoopClient->Host);
    const auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>();return Mode && Mode->HUDHero(Entity);
}
bool AEICoopPlayerController::SeatVillage() const
{
    // The local legacy preview has no published guest document. Read its native zone.
    return UEIBriefingSubsystem::IsVillage(this);
}

void AEICoopPlayerController::RefreshHUD()
{
    auto& Selection=HUDChoice;const auto Context=HUDContext();
    if(!ei::coophud::valid(Context) || CoopHUD->InitialEpoch!=Context.epoch || CoopHUD->InitialPlayer!=Context.player)
    {CoopHUD->InitialEpoch=Context.epoch;CoopHUD->InitialPlayer=Context.player;CoopHUD->InitialSelected=false;}
    Selection.prepare(Context);
    Selection.refresh([this](uint64_t Entity){return HUDView(int64(Entity));});
    if (!CoopHUD->InitialSelected && ei::coophud::valid(Context))
    {
        // Try once per world. After a fallen start the first revival owns the selection and camera change.
        CoopHUD->InitialSelected = true;
        FieldSelectFirstOwn();
    }
}

void AEICoopPlayerController::SeatWriteSelection(const std::vector<uint64>& Units)
{
    // A companion can rise before this seat has drawn its first frame.
    auto& Selection = HUDChoice;
    Selection.prepare(HUDContext());
    Selection.assign(Units, [this](uint64 Id) { return HUDView(int64(Id)); });
}

bool AEICoopPlayerController::SelectHUD(int64 Entity,bool Extend)
{
    RefreshHUD();const auto View=HUDView(Entity);return View && HUDChoice.select(*View,Extend);
}
void AEICoopPlayerController::StopFollowHUD()
{
    FieldFollowFace(0, nullptr);
}

bool AEICoopPlayerController::FollowHUD(int64 Entity)
{
    return Entity > 0 && FieldFollowFace(uint64(Entity), HUDSubject(Entity));
}

bool AEICoopPlayerController::SeatStoreSpell(uint64 Caster, const FString& Spell)
{
    const auto* View = HUDView(int64(Caster));
    return View && HUDChoice.arm(*View, TCHAR_TO_UTF8(*Spell));
}
void AEICoopPlayerController::CancelHUDTarget()
{
    FieldTargetMode = EIFieldTargetMode::None;
    SeatCancelPendingChoice();
}
bool AEICoopPlayerController::SeatAimPending(uint64 Target, const FVector* Ground, bool bPreviewOnly)
{
    const auto Request = HUDCastRequest(int64(Target), Ground);
    return Request && (bPreviewOnly || SubmitHUD(*Request));
}
std::optional<ei::coop::Command> AEICoopPlayerController::HUDCastRequest(int64 TargetId, const FVector* Ground, bool bForceInPlace)
{
    const FString Spell = SeatArmedSpell();
    const uint64 Leader = FieldLearnedCaster(Spell);
    if (!Leader) return {};
    const auto* Caster = HUDView(int64(Leader));
    const auto* Target = TargetId ? HUDView(TargetId) : nullptr;
    auto* Data = UEIGameDataSubsystem::Get(this);
    if (!Caster || !Data || !Data->IsOpen() || !Data->Game().db) return {};
    const bool bLiving = Target && Target->alive && Target->visible;
    const FVector From(Caster->feet[0], Caster->feet[1], Caster->feet[2]);
    const FVector At = bLiving ? FVector(Target->feet[0], Target->feet[1], Target->feet[2]) : FVector::ZeroVector;
    const bool bInPlace = bForceInPlace || FieldCastInPlace();
    const auto Aim = EIBeltCast::SpellAim(*Data->Game().db, Spell,
        From, bLiving ? &At : nullptr, Ground, bInPlace);
    if (!Aim.bOk) return {};
    return HUDSelection().request(*Caster, ei::coop::Action::Cast, Aim.bUnit ? Target : nullptr, Aim.At.X / 100.,
        -Aim.At.Y / 100., false, -1, bInPlace);
}

void AEICoopPlayerController::SendGroupMove(int64 Sequence, int64 Epoch, const FString& Zone, const ei::coop::Command& Request)
{
    TArray<int64> Actors = {int64(Request.actor)};
    for (const auto Entity : Request.additionalActors) Actors.Add(int64(Entity));
    ServerGroupMove(Sequence, Epoch, Zone, Actors, FVector2D(Request.x,Request.y), Request.run, Request.action==ei::coop::Action::Swarm, Request.aim);
}

void AEICoopPlayerController::ServerGroupMove_Implementation(int64 Sequence, int64 Epoch, const FString& Zone,
    const TArray<int64>& Actors, const FVector2D& Goal, bool bRun, bool bSwarm, int32 Aim)
{
    if (Sequence<=0 || Epoch<=0 || Zone.Len()>128 || Actors.IsEmpty() || Actors.Num()>int32(ei::coop::MaxMoveMembers))
    {
        if (auto* Connection=GetNetConnection()) Connection->Close();
        return;
    }
    ei::coop::Command Order{bSwarm ? ei::coop::Action::Swarm : ei::coop::Action::Move, uint64(Actors[0]), Goal.X, Goal.Y, bRun};
    Order.aim=Aim;
    for (int32 I=1; I<Actors.Num(); ++I) Order.additionalActors.push_back(uint64(Actors[I]));
    if (auto* PC=Cast<AEICoopSessionPlayerController>(this))
    {
        if (auto* Session=UEICoopSessionSubsystem::Get(this)) Session->QueueGameplay(PC,Sequence,Epoch,Zone,Order);
    }
    else if (auto* Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>()) Mode->QueueRemoteIntent(this,Sequence,Epoch,Zone,Order);
}
bool AEICoopPlayerController::SubmitHUD(const ei::coop::Command& Command)
{
    RefreshHUD();auto& Selection=HUDChoice;
    const auto Actor=HUDView(int64(Command.actor));const auto Target=Command.target?HUDView(int64(Command.target)):nullptr;
    if(!Actor || (Command.target && !Target))return false;
    const bool bCast = Command.action == ei::coop::Action::Cast;
    const FVector Ground(Command.x * 100., -Command.y * 100., 0);
    const auto Checked = bCast ? HUDCastRequest(int64(Command.target), &Ground, Command.inPlace)
        : Selection.request(*Actor, Command.action, Target, Command.x, Command.y, Command.run, Command.aim, Command.inPlace);
    if (!Checked || Checked->actor != Command.actor || (bCast && Checked->spell != Command.spell)) return false;
    const FVector2D From(Actor->feet[0], Actor->feet[1]);
    if (!FieldSubmitOrder(*Checked)) return false;
    if (bCast)
        FieldSpellSubmitted(Checked->actor, Checked->target, UTF8_TO_TCHAR(Checked->spell.c_str()), From,
            FVector2D(Checked->x * 100., -Checked->y * 100.));
    return true;
}
bool AEICoopPlayerController::DispatchHUDRequest(const ei::coop::Command& Request)
{
    if(GetNetMode()!=NM_Client)
    {
        const auto Mode=GetWorld()->GetAuthGameMode<AEICoopGameMode>();const bool Queued=Mode && Mode->QueueLocalHost(this,Request);
        return Queued;
    }
    auto& S=*CoopClient;
    if(!Request.additionalActors.empty())
        SendGroupMove(++S.Outbound,S.Epoch,TEXT("gz1g"),Request);
    else if(Request.action==ei::coop::Action::Move || Request.action==ei::coop::Action::Stop)
        ServerIntent(++S.Outbound,S.Epoch,TEXT("gz1g"),uint8(Request.action),int64(Request.actor),FVector2D(Request.x,Request.y),Request.run);
    else
        ServerCombatIntent(++S.Outbound,S.Epoch,TEXT("gz1g"),uint8(Request.action),int64(Request.actor),int64(Request.target),UTF8_TO_TCHAR(Request.spell.c_str()),FVector2D(Request.x,Request.y),Request.aim,Request.inPlace,Request.run, Request.hasView, FVector(Request.viewOffset.x,Request.viewOffset.y,Request.viewOffset.z), FVector(Request.viewDirection.x,Request.viewDirection.y,Request.viewDirection.z));
    return true;
}
void AEICoopPlayerController::HUDFields(FJsonObject& Json) const
{
    Json.SetNumberField(TEXT("hud_move_requests"),Submitted[1]);Json.SetNumberField(TEXT("hud_stop_requests"),Submitted[2]);
    Json.SetNumberField(TEXT("hud_attack_requests"),Submitted[3]);Json.SetNumberField(TEXT("hud_cast_requests"),Submitted[4]);
    Json.SetBoolField(TEXT("hud_capture_requested"),CoopHUD->Captured);
}

bool AEICoopPlayerController::SeatSubmitOrder(const ei::coop::Command& Command, const FVector*)
{
	return DispatchHUDRequest(Command);
}
