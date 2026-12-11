#include "EICoopPlayerController.h"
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
const ei::coophud::Selection& AEICoopPlayerController::HUDSelection() const {return CoopHUD->Selection;}
void AEICoopPlayerController::RefreshHUD()
{
    auto& Selection=CoopHUD->Selection;const auto Context=HUDContext();
    if(!ei::coophud::valid(Context) || CoopHUD->InitialEpoch!=Context.epoch || CoopHUD->InitialPlayer!=Context.player)
    {CoopHUD->InitialEpoch=Context.epoch;CoopHUD->InitialPlayer=Context.player;CoopHUD->InitialSelected=false;}
    Selection.prepare(Context);
    Selection.refresh([this](uint64_t Entity){return HUDView(int64(Entity));});
    if(!CoopHUD->InitialSelected)
        for(const auto Entity:HUDParty())if(const auto View=HUDView(Entity);View && Selection.select(*View)){CoopHUD->InitialSelected=true;break;}
}
bool AEICoopPlayerController::SelectHUD(int64 Entity,bool Extend)
{
    RefreshHUD();const auto View=HUDView(Entity);return View && CoopHUD->Selection.select(*View,Extend);
}
bool AEICoopPlayerController::SelectHUDSaid(int64 Entity,bool Extend)
{
    if(!SelectHUD(Entity,Extend))return false;
    const auto& Selected=CoopHUD->Selection.selected();
    if(std::find(Selected.begin(),Selected.end(),uint64(Entity))!=Selected.end())HUDSaySelected(Entity);
    return true;
}
bool AEICoopPlayerController::SeatPortraitArmed() const
{
    return StripFollowOn() || SeatHasPendingChoice() || !HUDSelection().pendingSpell().empty();
}
void AEICoopPlayerController::SeatCastPortrait(uint64 Unit, AActor* Body)
{
    // Follow and a belt item (HUDAimedClick), else the picked spell; an unfit target is refused there.
    if (HUDAimedClick(int64(Unit), true)) return;
    if (!HUDSelection().pendingSpell().empty()) HUDCastAt(int64(Unit), nullptr);
}
bool AEICoopPlayerController::InspectHUD(int64 Entity)
{
    RefreshHUD();const auto View=HUDView(Entity);return View && CoopHUD->Selection.inspect(*View);
}
void AEICoopPlayerController::ClearInspectHUD(){CoopHUD->Selection.clearInspect();}
void AEICoopPlayerController::StopFollowHUD(){CoopHUD->Selection.stopFollowing();}
bool AEICoopPlayerController::FollowHUD(int64 Entity)
{
    RefreshHUD();const auto View=HUDView(Entity);
    if(!View || !CoopHUD->Selection.follow(*View))return false;
    ++CoopHUD->FollowSerial;  // a repeated request centres again (CameraRig.follow)
    return true;
}
bool AEICoopPlayerController::ArmHUDSpell(const FString& Spell)
{
    RefreshHUD();const auto& Selected=CoopHUD->Selection.selected();const auto View=Selected.empty()?nullptr:HUDView(int64(Selected[0]));
    return View && CoopHUD->Selection.arm(*View,TCHAR_TO_UTF8(*Spell));
}
void AEICoopPlayerController::CancelHUDTarget(){CoopHUD->Selection.cancel();}
bool AEICoopPlayerController::GuestAimPending(int64 Target,const FVector* Ground,bool bPreviewOnly)
{
    const auto Request=HUDCastRequest(Target,Ground);
    if(bPreviewOnly || !Request)return Request.has_value();
    if(!SubmitHUD(*Request))return false;
    CancelHUDTarget();
    return true;
}
std::optional<ei::coop::Command> AEICoopPlayerController::HUDCastRequest(int64 TargetId,const FVector* Ground)
{
    const auto& Selection=HUDSelection();
    if(Selection.pendingSpell().empty() || HUDVillage())return {};
    const auto* Caster=HUDView(int64(Selection.caster()));
    const auto* Target=TargetId?HUDView(TargetId):nullptr;
    auto* Data=UEIGameDataSubsystem::Get(this);
    if(!Caster || !Data || !Data->IsOpen() || !Data->Game().db)return {};
    const auto Spell=ei::spells::parse(*Data->Game().db,Selection.pendingSpell());
    if(!Spell.proto)return {};
    const bool Living=Target && Target->alive && Target->visible;
    const FVector At=Living?FVector(Target->feet[0],Target->feet[1],Target->feet[2]):Ground?*Ground:FVector(Caster->feet[0],Caster->feet[1],Caster->feet[2]);
    const bool InPlace=GuestDirect.Entity && GuestDirect.Mode>1;
    const double Distance=FVector2D::Distance(FVector2D(Caster->feet[0],Caster->feet[1]),FVector2D(At.X,At.Y))/100.;
    const auto Kind=ei::controls::castTarget((Spell.flags&0x10000000u)!=0,Spell.point,Living,Ground!=nullptr,InPlace,Distance,Spell.range);
    if(Kind==ei::controls::CastTarget::None)return {};
    return Selection.request(*Caster,ei::coop::Action::Cast,Kind==ei::controls::CastTarget::Unit?Target:nullptr,At.X/100.,-At.Y/100.,false,-1,InPlace);
}
bool AEICoopPlayerController::HUDCastAt(int64 Target,const FVector* Ground)
{
    const auto Request=HUDCastRequest(Target,Ground);
    if(!Request || !SubmitHUD(*Request))return false;
    // Game.issue's _self_cast_key: a friendly spell on its own caster starts a burst of taps.
    auto* Data=UEIGameDataSubsystem::Get(this);
    if(Request->target==Request->actor && Data && Data->IsOpen() && Data->Game().db && !ei::spells::offensive(*Data->Game().db,Request->spell))
        NoteSelfCast(uint64(Request->actor),UTF8_TO_TCHAR(Request->spell.c_str()));
    CancelHUDTarget();
    return true;
}
int32 AEICoopPlayerController::SubmitGroundOrder(const FVector& Center, bool bRun, ei::coop::Action Action, int32 Aim)
{
    RefreshHUD();
    const auto& Selection = CoopHUD->Selection;
    ei::coop::Command Group;
    for (const auto Entity : Selection.selected())
    {
        const auto* Actor = HUDView(int64(Entity));
        if (!Actor) continue;
        auto Member = Selection.request(*Actor, Action, nullptr, Center.X/100., -Center.Y/100., bRun, Aim);
        if (!Member) continue;
        if (!Group.actor) Group = *Member;
        else Group.additionalActors.push_back(Entity);
    }
    if (!Group.actor || Group.additionalActors.size() >= ei::coop::MaxMoveMembers || !DispatchHUDRequest(Group)) return 0;
    const int32 Count = 1 + int32(Group.additionalActors.size());
    CoopHUD->Submitted[uint8(Action)] += Count;
    return Count;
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
    RefreshHUD();auto& Selection=CoopHUD->Selection;
    const auto Actor=HUDView(int64(Command.actor));const auto Target=Command.target?HUDView(int64(Command.target)):nullptr;
    if(!Actor || (Command.target && !Target))return false;
    auto Checked=Selection.request(*Actor,Command.action,Target,Command.x,Command.y,Command.run,Command.aim,Command.inPlace);
    if(!Checked || (Command.action==ei::coop::Action::Cast && Checked->spell!=Command.spell))return false;
    if(Checked->action==ei::coop::Action::Cast)
    {
        const auto Data=UEIGameDataSubsystem::Get(this);if(!Data || !Data->IsOpen() || !Data->Game().db)return false;
        const auto Spell=ei::spells::parse(*Data->Game().db,Checked->spell);if(!Spell.proto)return false;
        if(Spell.flags&0x10000000u){if(!Target)return false;}
        else {if(!Spell.point)return false;Checked->target=0;} // Source point spells keep a point, never chase the clicked actor.
    }
    const bool Queued=DispatchHUDRequest(*Checked);
    if(Queued)++CoopHUD->Submitted[uint8(Checked->action)];return Queued;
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
    Json.SetNumberField(TEXT("hud_move_requests"),CoopHUD->Submitted[1]);Json.SetNumberField(TEXT("hud_stop_requests"),CoopHUD->Submitted[2]);
    Json.SetNumberField(TEXT("hud_attack_requests"),CoopHUD->Submitted[3]);Json.SetNumberField(TEXT("hud_cast_requests"),CoopHUD->Submitted[4]);
    Json.SetBoolField(TEXT("hud_capture_requested"),CoopHUD->Captured);
}

bool AEICoopPlayerController::GuestFollowOn(int64 Target, ei::coop::Action Action)
{
	// Game.cast_on FOLLOW: a living unit; every selected unit walks after it, and the clicked unit, if selected, drops its
	// own leader (the host's OrderFollow on itself, PAR-f32faf8; FormationFollow keeps skipping it).
	const auto* View = Target ? HUDView(Target) : nullptr;
	if (!View || !View->alive) return false;
	int32 Sent = 0;
	const auto Selected = HUDSelection().selected();
	const double X = View->feet[0] / 100.0, Y = -View->feet[1] / 100.0;
	for (const auto Actor : Selected)
	{
		if (int64(Actor) == Target && Action != ei::coop::Action::Follow) continue;
		ei::coop::Command Command;
		Command.actor = Actor;
		Command.action = Action;
		Command.target = uint64(Target);
		Command.x = X;
		Command.y = Y;
		Sent += SubmitHUD(Command) ? 1 : 0;
	}
	GuestFollowOrders += Sent;
	return Sent > 0;
}
