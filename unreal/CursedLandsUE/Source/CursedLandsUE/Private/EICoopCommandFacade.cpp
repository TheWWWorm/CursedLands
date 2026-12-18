#include "EICoopCommandFacade.h"
#include "EICoopInternal.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitAI.h"
#include "EIPlayerController.h"
#include "EIMapActor.h"
#include "EIGameData.h"
#include "EIFormats_spells.h"
#include "EIBriefings.h"
#include "EICoopSessionIdentity.h"
#include "EICoopSessionSubsystem.h"
#include "EIDaylightSubsystem.h"
#include "EIFormats_controls.h"
#include "EIFormats_interaction.h"
#include "EIFormats_marks.h"
#include "EILmp.h"
#include "EIFormats_coopguest.h"
#include "EIAudioSubsystem.h"
#include "EIBeltCast.h"
namespace EICoopCommand {
int64_t Commander(const AEIUnit* Unit)
{
    if (!Unit || !Unit->bPlayerUnit) return -1;
    const auto* Session = UEICoopSessionSubsystem::Get(Unit);
    if (!Session) return 0;
    const int64 Guest = Session->GuestOwnerOf(Unit);
    return Guest > 0 ? Guest : FMath::Max<int64>(0, Session->FollowerCommanderOf(Unit));
}

void UnitFacts(const UObject* Context, const AEIUnit& Unit, int64_t Player, FEISeatUnit& Out)
{
    Out.Body = const_cast<AEIUnit*>(&Unit);
    Out.Feet = Unit.FeetLocation();
    Out.Name = Unit.DisplayName;
    Out.bAlive = Unit.IsAlive();
    Out.bParty = Unit.bPlayerUnit;
    Out.Player = Commander(&Unit);
    const auto* Talk = UEIBriefingSubsystem::Get(Context);
    Out.bTalks = Talk && Talk->CanTalkTo(&Unit, Player);  // a village's, and a companion's for the player who hired it
    Out.bTalkReady = !Unit.bPlayerUnit && UEIBriefingSubsystem::VillageTalkReady(&Unit);  // GH-274
    Out.bLootTrait = Unit.IsLootable();
    Out.BodyOwner = Unit.LmpBodyOwner;
}

ei::controls::Click UnitClick(const UObject* Context, const AEIUnit* Clicked, const AEIUnit* First, int64_t Owner)
{
    ei::controls::Click C;
    C.village = UEIBriefingSubsystem::IsVillage(Context);
    C.selection = First != nullptr;
    C.unit = Clicked != nullptr;
    if (!Clicked) return C;
    FEISeatUnit U;
    UnitFacts(Context, *Clicked, Owner, U);
    C.alive = U.bAlive;
    C.own = U.Player == Owner;
    C.talkable = C.alive && C.village && U.bTalks;
    C.talkReady = C.alive && C.village && U.bTalkReady;
    C.lootable = U.bLootTrait && UEILmpSubsystem::MayLoot(Context, Clicked, First);
    // world.is_enemy(selected[0], u) (game.gd order_on): the cursor's rule (CL-422) for the host's own click and the
    // authority's for every guest's, First the first of the selection the order goes to (CL-428).
    C.hostile = C.alive && AEICampaignViewController::FieldEnemyOf(First, Clicked);
    return C;
}

bool VillageClickWalks(bool bAlive, bool bRevivable, bool bAdd)
{
    // Only the facts that decide the walk: the talk's own facts never do, so no seat needs them here.
    ei::controls::Click C;
    C.village = C.unit = true;
    C.alive = bAlive;
    C.revivable = bRevivable;
    C.add = bAdd;
    return ei::controls::orderOn(C) == ei::controls::Order::VillageMove;
}

static ei::controls::ExitInteraction ExitPlan(AEIPlayGameMode& Mode,const AEIUnit& Actor,const ei::coop::Command& Command) {
    const auto* Day=UEIDaylightSubsystem::Get(&Mode);
    if(!Day)return ei::controls::ExitInteraction::Refuse;
    const int32 Target=ei::controls::exitAt(Day->Zone,float(Command.x),float(Command.y));
    const FVector Feet=Actor.FeetLocation();
    return ei::controls::exitInteraction(Command.aim,EILmp::ExitOpen(&Mode,Day->Zone,Target)?Target:-1,
        ei::controls::exitAt(Day->Zone,float(Feet.X/100.),float(-Feet.Y/100.)));
}
bool CanExecute(AEIPlayGameMode& Mode,AEIUnit* Actor,AEIUnit* Target,const ei::coop::Command& Command) {
    if(!Mode.HasAuthority() || Mode.GetNetMode()==NM_Client || !Actor || Actor->GetWorld()!=Mode.GetWorld())return false;
    if(Command.action==ei::coop::Action::DirectCancelAttack)return Cast<AEIUnitAI>(Actor->GetController())!=nullptr;
    // PAR-d32b5c5: the let-go is every seat's, whatever has become of the unit (SeatDirectLetGo on the host; session.gd
    // direct_control: direct_controlled = uid == leader and not dead, no further filter). Before, the guest's release of a
    // dead, script-hidden or blocked unit was refused and the host kept it direct-controlled.
    if(Command.action==ei::coop::Action::DirectRelease)return Cast<AEIUnitAI>(Actor->GetController())!=nullptr;
    // session.gd command gate: no orders under a film, its wait for the other players or the ending (AUD-21db16f).
    if(EICoopSessionIdentity::MenuSession() && Mode.PresentationHoldsWorld())return false;
    // Session.command_allowed: a village's peace holds for every player.
    if(EICoopSessionIdentity::MenuSession() && UEIBriefingSubsystem::IsVillage(&Mode) && (Command.action==ei::coop::Action::Attack || Command.action==ei::coop::Action::Cast))return false;
    if (Command.action==ei::coop::Action::PadWalk || Command.action==ei::coop::Action::PadRelease)
        return EICoopSessionIdentity::MenuSession() && Mode.Map && Actor->IsAlive() && !Actor->bScriptHidden
            && Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController())
            && Cast<AEIUnitAI>(Actor->GetController()) && EICoopBridge::CanCommand(Actor,
                Command.action==ei::coop::Action::PadWalk ? ei::coop::Action::Move : ei::coop::Action::Stop);
    // Only coordinate commands read terrain in Execute. Stop, actor attacks
    // and actor-target casts retain the original map-independent authority.
    if((Command.action==ei::coop::Action::Move || Command.action==ei::coop::Action::Swarm || (Command.action==ei::coop::Action::Cast && !Target)) && !Mode.Map)return false;
    if(Command.action==ei::coop::Action::Move && (Command.aim < -1 || (Command.aim>=0 && ExitPlan(Mode,*Actor,Command)==ei::controls::ExitInteraction::Refuse)))return false;
    // Game.cast_on FOLLOW: a living unit; the village's circle goes with the order (Execute).
    if(ei::coop::isFollow(Command.action))return Actor->bPlayerUnit && CanFollow(Actor, Target);
    // Game.forced_on "ctrl" on the ground: the village refuses the swarm (ei::controls::commandAllowed).
    if(Command.action==ei::coop::Action::Swarm)return !(EICoopSessionIdentity::MenuSession() && UEIBriefingSubsystem::IsVillage(&Mode))
        && Actor->bPlayerUnit && CanGroundMove(Actor,true);
    if(Command.action==ei::coop::Action::Attack || Command.action==ei::coop::Action::Cast)return EICoopBridge::CanCombatCommand(Actor,Target,Command);
    if(ei::coop::isDirect(Command.action)) {
        // session.gd direct_*: the owner's living unit under its AI; a village refuses strikes as attacks.
        if(Command.action==ei::coop::Action::DirectAttack && EICoopSessionIdentity::MenuSession() && UEIBriefingSubsystem::IsVillage(&Mode))return false;
        const bool bMovementControl = Command.action==ei::coop::Action::DirectMove || Command.action==ei::coop::Action::DirectLook;
        return Actor->IsAlive() && !Actor->bScriptHidden && Cast<AEIUnitAI>(Actor->GetController())
            && EICoopBridge::CanCommand(Actor,Command.action==ei::coop::Action::DirectAttack?ei::coop::Action::Attack:bMovementControl?ei::coop::Action::Move:ei::coop::Action::Stop);
    }
    // CL-389: a ground order's member by the host's own rule (CanGroundMove); bPlayerUnit is the authority's gate.
    if(Command.action==ei::coop::Action::Move)return Actor->bPlayerUnit && CanGroundMove(Actor,false);
    return EICoopBridge::CanCommand(Actor,Command.action);
}
void ExecuteDirect(AEIPlayGameMode& Mode,AEIUnit& Actor,const ei::coop::Command& Command,bool bAck) {
    auto AI=Cast<AEIUnitAI>(Actor.GetController());if(!AI)return;
    if(Command.action==ei::coop::Action::DirectRelease) {
        // "direct_control" with another leader: the heading, steering and strike end; the unit is its AI's again.
        AI->SetDirectControlled(false);return;
    }
    if(Command.action==ei::coop::Action::DirectCancelAttack){AI->CancelDirectInput();return;}
    if(!AI->bDirectControlled)AI->SetDirectControlled(true);
    if(Command.hasView)AI->UpdateDirectAim(FVector(Command.viewOffset.x,Command.viewOffset.y,Command.viewOffset.z)*100.,FVector(Command.viewDirection.x,Command.viewDirection.y,Command.viewDirection.z));
    if (Command.action == ei::coop::Action::DirectLook)
    {
        AI->FaceDirectHeading(Command.aim / 10.f);
        return;
    }
    if(Command.action==ei::coop::Action::DirectAttack) {
        // "direct_attack": one request; the unit's own tick keeps the cooldown and the impact.
        // EIDirectControl's strike: the striker says ATTACK when it swings.
        AI->SubmitDirectAttack(Command.hasView?FVector(Command.viewDirection.x,Command.viewDirection.y,Command.viewDirection.z).GetSafeNormal():FVector(Command.x,-Command.y,0.0).GetSafeNormal(),Command.aim,bAck);
        return;
    }
    // "direct_look": the heading (the guest's view yaw); "direct_move": the steer for 500 ms, zero stops.
    if(Command.x==0.0 && Command.y==0.0) {
        Actor.StopDirectSteering();
        if(Command.aim >= 0) AI->FaceDirectHeading(Command.aim / 10.f);
        return;
    }
    const FVector Direction(Command.x, -Command.y, 0.0);
    const auto* Host = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
    TOptional<float> Heading;
    if (Command.aim >= 0) Heading = Command.aim / 10.f;
    Actor.ApplyDirectSteering(*AI, Host, Direction, Command.run, Heading, Mode.GetWorld()->GetDeltaSeconds());
    // Network lease, not simulation duration: 2x must not halve packet tolerance.
    Actor.DirectSteerUntil=Actor.GetWorld()->GetRealTimeSeconds()+0.5;
}
bool CanGroundMove(const AEIUnit* Unit, bool bSwarm)
{
    // Session.apply_command's `mine`: not dead, not refusing by BlockUnit / say_block; a swarm is its AI's search.
    return Unit && Unit->IsAlive() && AEIPlayerController::Obeys(Unit, "move")
        && (!bSwarm || Cast<AEIUnitAI>(Unit->GetController()));
}
TSharedPtr<FEIGroupMove> GroundGroup(const TArray<TWeakObjectPtr<AEIUnit>>& Units, bool bSwarm)
{
    // group.members: the click's movers in selection order, a group only with two or more of them.
    TSharedPtr<FEIGroupMove> Group = MakeShared<FEIGroupMove>();
    for (const auto& U : Units)
        if (CanGroundMove(U.Get(), bSwarm))
        {
            Group->Members.Add(U);
            Group->Centre += EILogicAt(U.Get());
        }
    if (Group->Members.Num() < 2) Group.Reset();
    else Group->Centre /= double(Group->Members.Num());
    return Group;
}
FVector GroundMemberOrder(AEIUnit& Unit, const FVector& Goal, int32 Slot, const ei::controls::Circle& Limit, bool bRun,
    TOptional<int32> SwarmAim, TSharedPtr<FEIGroupMove> Group, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter)
{
    // The member's group_offset point and its order; Game.issue's ORDER_ACKS "move" and the move marks (CL-342: a
    // guest's go to that guest through the host's ShowOrderMarks).
    const FVector To = AEIPlayerController::IssueGroundOrder(Unit, Goal, Slot, Limit, bRun, SwarmAim, Group);
    if (bFeedback)
    {
        UEIAudioSubsystem::Ack(&Unit, ei::acks::MOVE);
        if (Presenter) Presenter->ShowOrderMarks(&Unit, To, ei::marks::Move, -1.0f, CommandOwner);
    }
    return To;
}
TSharedPtr<FEIGroupMove> MoveGroup(const ei::coop::Command& Command, const TMap<int64,TWeakObjectPtr<AEIUnit>>& Entities, TSharedPtr<FEIGroupMove>& Current)
{
    if (Command.moveMembers.size() < 2) return {};
    if (Command.formationSlot == 0)
    {
        // CL-389: the click's group by the host's own rule (GroundGroup), never a dead or script-held wire member.
        TArray<TWeakObjectPtr<AEIUnit>> Units;
        for (const auto Id : Command.moveMembers) Units.Add(Entities.FindRef(int64(Id)));
        Current = GroundGroup(Units, Command.action == ei::coop::Action::Swarm);
    }
    return Current;
}
void Execute(AEIPlayGameMode& Mode,AEIUnit& Actor,AEIUnit* Target,const ei::coop::Command& Command,bool bAck,ei::coop::Command* Effective,int64 CommandOwner,TSharedPtr<FEIGroupMove> Group) {
    if (Command.action==ei::coop::Action::PadWalk || Command.action==ei::coop::Action::PadRelease) {
        auto* Host = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
        auto* AI = Cast<AEIUnitAI>(Actor.GetController());
        if (!Host || !AI) return;
        if (Command.action==ei::coop::Action::PadRelease) {
            if (AI->RemotePadMoveSerial.IsSet()) Host->StopPadWalk(&Actor, AI->RemotePadMoveSerial.GetValue());
            AI->RemotePadMoveSerial.Reset();
            return;
        }
        FVector Goal;
        uint32 Serial;
        if (Host->IssuePadWalk(&Actor, FVector(Command.x, -Command.y, 0).GetSafeNormal(), Goal, Serial)) {
            AI->RemotePadMoveSerial = Serial;
            if (Effective) {
                Effective->action = ei::coop::Action::Move;
                Effective->x = Goal.X / 100.;
                Effective->y = -Goal.Y / 100.;
                Effective->aim = -1;
            }
        }
        return;
    }
    if(ei::coop::isDirect(Command.action)) {ExecuteDirect(Mode,Actor,Command,bAck);return;}
    // CL-342: a guest's order shows its marks as the host's own order does, through the host's ShowOrderMarks with
    // the values the order just took (the move's slot, the attack's reach, the spell's range), sent to the guest.
    auto* Presenter = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
    const auto Marks = [&](const FVector& At, int32 Kind, float Reach, const FString& Spell = FString(), bool bSpellOnUnit = false) {
        if (bAck && CommandOwner > 0 && Presenter) Presenter->ShowOrderMarks(&Actor, At, Kind, Reach, CommandOwner, Spell, bSpellOnUnit);
    };
    if(Command.action==ei::coop::Action::Move && Command.aim>=0
        && ExitPlan(Mode,Actor,Command)!=ei::controls::ExitInteraction::Approach) {
        // Already in the exit it clicked: the click arms it (ArmGuestExit); the mark still shows the click.
        Marks(FVector(Command.x*100.,-Command.y*100.,Mode.Map->HeightAtEI(float(Command.x),float(Command.y))*100.), ei::marks::Move, -1.0f);
        return;
    }
    // Game.issue's ORDER_ACKS for a guest's order (the original's server answers each ordered unit's player);
    // a cast says its own (OrderCast), Stop nothing. UEIAudioSubsystem::Ack sends it to the guest.
    if(Command.action==ei::coop::Action::Attack) {
        if(auto* AI=Cast<AEIUnitAI>(Actor.GetController()); AI && Target)
            Marks(Target->GetActorLocation(), ei::marks::Attack, AEIPlayerController::IssueAttackOrder(Actor,*AI,*Target,Command.aim,Command.run,bAck));
        return;
    }
    if(ei::coop::isFollow(Command.action)) {
        IssueFollow(&Actor, Target, bAck && Command.action == ei::coop::Action::Follow, CommandOwner, Presenter);
        return;
    }
    // Game.issue's ORDER_ACKS for a guest's ground order: GroundMemberOrder's (Stop and a cast say nothing here).
    if(Command.action==ei::coop::Action::Move || Command.action==ei::coop::Action::Swarm) {
        const FVector Center(Command.x*100.,-Command.y*100.,Mode.Map->HeightAtEI(float(Command.x),float(Command.y))*100.);
        const bool Swarm=Command.action==ei::coop::Action::Swarm;
        const auto Limit = MoveOrderLimit(&Actor, Center, !Swarm && Command.aim >= 0);
        TOptional<int32> SwarmAim;
        if(Swarm) SwarmAim=Command.aim;
        // CL-389: the host's own member order (formation point, MOVE ack, marks sent to the guest).
        const FVector To=GroundMemberOrder(Actor,Center,Command.formationSlot,Limit,Command.run,SwarmAim,Group,bAck,CommandOwner,Presenter);
        if(Effective) { Effective->x=To.X/100.; Effective->y=-To.Y/100.; }
    } else if(auto AI=Cast<AEIUnitAI>(Actor.GetController())) {
        if(Command.action==ei::coop::Action::Stop)AI->ScriptStop();
        else {
            // CL-387: the host's CastOn order (EIBeltCast::OrderSpell), on the terrain under the clicked place.
            const FVector Ground(Command.x*100,-Command.y*100,Mode.Map?Mode.Map->HeightAtEI(float(Command.x),float(Command.y))*100:Actor.GetActorLocation().Z);
            const EIBeltCast::FCast SpellOrder=EIBeltCast::OrderSpell(Actor,UTF8_TO_TCHAR(Command.spell.c_str()),Target,&Ground,Command.inPlace,false);
            if(SpellOrder.bOk) Marks(SpellOrder.At, ei::marks::Attack, SpellOrder.Reach, SpellOrder.Spell, SpellOrder.bUnit);
        }
    }
}
}
