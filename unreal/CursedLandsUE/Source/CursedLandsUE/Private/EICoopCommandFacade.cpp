#include "EICoopCommandFacade.h"
#include "EICoopInternal.h"
#include "EIPlayGameMode.h"
#include "EIUnit.h"
#include "EIUnitView.h"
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
ei::coop::Command FEIDirectOrder::Encode() const
{
    ei::coop::Command Command;
    Command.action = Action;
    Command.actor = Actor;
    Command.x = Direction.X;
    Command.y = -Direction.Y;
    Command.run = bRun;
    Command.aim = Heading ? FMath::RoundToInt(FRotator::ClampAxis(*Heading) * 10.f) % 3600 : Aim;
    if (View)
    {
        const FVector Metres = View->Offset / 100.;
        Command.hasView = true;
        Command.viewOffset = {float(Metres.X), float(Metres.Y), float(Metres.Z)};
        Command.viewDirection = {float(View->Direction.X), float(View->Direction.Y), float(View->Direction.Z)};
    }
    return Command;
}

FEIDirectOrder FEIDirectOrder::Decode(const ei::coop::Command& Command)
{
    FEIDirectOrder Order(Command.action, Command.actor);
    Order.Direction = FVector(Command.x, -Command.y, 0.0);
    Order.bRun = Command.run;
    if (Order.Action == ei::coop::Action::DirectAttack) Order.Aim = Command.aim;
    else if (Command.aim >= 0) Order.Heading = Command.aim / 10.f;
    if (Command.hasView)
    {
        const auto& O = Command.viewOffset;
        const auto& D = Command.viewDirection;
        Order.View = EIDirectAim::CameraView{FVector::ZeroVector, FVector(O.x, O.y, O.z) * 100., FVector(D.x, D.y, D.z).GetSafeNormal()};
    }
    return Order;
}

namespace EICoopCommand {
int64_t Commander(const AEIUnit* Unit)
{
    if (!Unit || !Unit->bPlayerUnit) return -1;
    const auto* Session = UEICoopSessionSubsystem::Get(Unit);
    if (!Session) return 0;
    const int64 Guest = Session->GuestOwnerOf(Unit);
    return Guest > 0 ? Guest : FMath::Max<int64>(0, Session->FollowerCommanderOf(Unit));
}

bool Commands(int64_t Player, const AEIUnit* Unit)
{
    return ei::unitview::controlledBy(Commander(Unit), Player);
}

void HoldSelfCast(AEIUnit& Unit)
{
    // Only the seat driving this unit must release its held input. The order and the physical stop have
    // already run together on the authority, even when the owner is a guest commanding a companion.
    const int64 Owner = Commander(&Unit);
    if (Owner > 0)
    {
        auto* Session = UEICoopSessionSubsystem::Get(&Unit);
        if (!Session) return;
        FEICoopGuestEvent Wait;
        Wait.Kind = EEICoopGuestEvent::CastWait;
        Wait.Entity = Session->WorldEpoch();
        Wait.Entities.Add(Session->EntityOf(&Unit));
        Session->BroadcastGuests(Wait, Owner);
    }
    else if (auto* Seat = Cast<AEICampaignViewController>(Unit.GetWorld()->GetFirstPlayerController()))
        Seat->FieldHoldSelfCast(Unit.GetUniqueID());
}

void UnitFacts(const UObject* Context, const AEIUnit& Unit, int64_t Player, FEISeatUnit& Out)
{
    Out.Body = const_cast<AEIUnit*>(&Unit);
    Out.Feet = Unit.FeetLocation();
    Out.Name = EIUnitView::LocalizedName(Unit);
    Out.bAlive = Unit.IsAlive();
    Out.bParty = Unit.bPlayerUnit;
    Out.TargetTraits = EIUnitView::TargetTraits(Unit, Cast<AEIPlayerController>(Context));
    Out.Player = Commander(&Unit);
    const auto* Talk = UEIBriefingSubsystem::Get(Context);
    Out.bTalks = Talk && Talk->CanTalkTo(&Unit, Player);  // a village's, and a companion's for the player who hired it
    Out.bTalkReady = !Unit.bPlayerUnit && UEIBriefingSubsystem::VillageTalkReady(&Unit);  // GH-274
    Out.BodyOwner = Unit.LmpBodyOwner;
}

void ReadClickTarget(ei::controls::Click& C, const FEISeatUnit& U, int64 Owner, bool bHostile)
{
    C.alive = U.bAlive;
    C.own = AEICampaignViewController::FieldUnitPlayer(U) == Owner;
    C.talkable = C.alive && C.village && U.bTalks;
    C.talkReady = C.alive && C.village && U.bTalkReady;
    C.lootable = !C.alive && U.LootTrait() && ei::lmp::bodyLootable(U.BodyOwner, Owner);
    C.hostile = C.alive && bHostile;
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
    ReadClickTarget(C, U, Owner, AEICampaignViewController::FieldEnemyOf(First, Clicked));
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

static ei::controls::ExitInteraction ExitPlan(const AEIUnit& Actor, int32 Requested, double X, double Y)
{
    if (Requested < 0) return ei::controls::ExitInteraction::Approach;
    const auto* Day = UEIDaylightSubsystem::Get(&Actor);
    if (!Day) return ei::controls::ExitInteraction::Refuse;
    const int32 Target = ei::controls::exitAt(Day->Zone, float(X), float(Y));
    const FVector Feet = Actor.FeetLocation();
    return ei::controls::exitInteraction(Requested, EILmp::MovementExitOpen(&Actor, Day->Zone, Target) ? Target : -1,
        ei::controls::exitAt(Day->Zone, float(Feet.X / 100.), float(-Feet.Y / 100.)));
}
static AEIUnitAI* DirectController(AEIUnit* Actor, const FEIDirectOrder& Order)
{
    using A = ei::coop::Action;
    auto* AI = Actor ? Cast<AEIUnitAI>(Actor->GetController()) : nullptr;
    if (!AI || !ei::coop::isDirect(Order.Action)) return nullptr;
    // session.gd direct_control and direct_move. Even a hidden, blocked or fallen unit can give back control.
    // Zero movement can only stop a held walk here. Acquiring control, steering and aiming still require admission.
    if (Order.Action == A::DirectRelease || Order.Action == A::DirectCancelAttack) return AI;
    if (Order.Action == A::DirectMove && !Order.Moving() && !Order.Heading && !Order.View && AI->bDirectControlled) return AI;
    if (EICoopSessionIdentity::MenuSession())
    {
        const auto* Mode = Actor->GetWorld()->GetAuthGameMode<AEIPlayGameMode>();
        if (Mode && Mode->PresentationHoldsWorld()) return nullptr;
        if (Order.Action == A::DirectAttack && UEIBriefingSubsystem::IsVillage(Actor)) return nullptr;
    }
    const auto Required = Order.Action == A::DirectAttack ? A::Attack : A::Move;
    return !Actor->bScriptHidden && EICoopBridge::CanCommand(Actor, Required) ? AI : nullptr;
}

bool CanExecute(AEIPlayGameMode& Mode,AEIUnit* Actor,AEIUnit* Target,const ei::coop::Command& Command) {
    if(!Mode.HasAuthority() || Mode.GetNetMode()==NM_Client || !Actor || Actor->GetWorld()!=Mode.GetWorld())return false;
    if (ei::coop::isDirect(Command.action)) return DirectController(Actor, FEIDirectOrder::Decode(Command)) != nullptr;
    // Authority::receive already checked world, epoch and ownership. Hiding or starting a movie
    // must not strand the active walk. Release cannot issue a move or stop a different order.
    if (Command.action == ei::coop::Action::PadRelease)
        return EICoopSessionIdentity::MenuSession() && Cast<AEIUnitAI>(Actor->GetController());
    // session.gd command gate: no orders under a film, its wait for the other players or the ending (AUD-21db16f).
    if(EICoopSessionIdentity::MenuSession() && Mode.PresentationHoldsWorld())return false;
    // Session.command_allowed: a village's peace holds for every player.
    if(EICoopSessionIdentity::MenuSession() && UEIBriefingSubsystem::IsVillage(&Mode) && (Command.action==ei::coop::Action::Attack || Command.action==ei::coop::Action::Cast))return false;
    if (Command.action==ei::coop::Action::PadWalk)
        return EICoopSessionIdentity::MenuSession() && Mode.Map && Actor->IsAlive() && !Actor->bScriptHidden
            && Cast<AEIUnitAI>(Actor->GetController()) && EICoopBridge::CanCommand(Actor, ei::coop::Action::Move);
    // Only coordinate commands read terrain in Execute. Stop, actor attacks
    // and actor-target casts retain the original map-independent authority.
    if((Command.action==ei::coop::Action::Move || Command.action==ei::coop::Action::Swarm || (Command.action==ei::coop::Action::Cast && !Target)) && !Mode.Map)return false;
    if(Command.action==ei::coop::Action::Move && (Command.aim < -1 || (Command.aim>=0 && ExitPlan(*Actor,Command.aim,Command.x,Command.y)==ei::controls::ExitInteraction::Refuse)))return false;
    // Game.cast_on FOLLOW: a living unit; the village's circle goes with the order (Execute).
    if(ei::coop::isFollow(Command.action))return Actor->bPlayerUnit && CanFollow(Actor, Target, Command.action);
    // Game.forced_on "ctrl" on the ground: the village refuses the swarm (ei::controls::commandAllowed).
    if(Command.action==ei::coop::Action::Swarm)return !(EICoopSessionIdentity::MenuSession() && UEIBriefingSubsystem::IsVillage(&Mode))
        && Actor->bPlayerUnit && CanGroundMove(Actor,true);
    if(Command.action==ei::coop::Action::Attack || Command.action==ei::coop::Action::Cast)return EICoopBridge::CanCombatCommand(Actor,Target,Command);
    // CL-389: a ground order's member by the host's own rule (CanGroundMove); bPlayerUnit is the authority's gate.
    if(Command.action==ei::coop::Action::Move)return Actor->bPlayerUnit && CanGroundMove(Actor,false);
    return EICoopBridge::CanCommand(Actor,Command.action);
}
bool IssueDirect(AEIUnit* Actor, const FEIDirectOrder& Order,
    float DeltaSeconds, bool bAck)
{
    using A = ei::coop::Action;
    auto* AI = DirectController(Actor, Order);
    if (!AI) return false;
    if (Order.Action == A::DirectRelease)
    {
        AI->SetDirectControlled(false);  // also stops steering and retracts the pending input
        return true;
    }
    if (Order.Action == A::DirectCancelAttack)
    {
        AI->CancelDirectInput();
        return true;
    }
    if (!AI->bDirectControlled) AI->SetDirectControlled(true);
    if (Order.View) AI->UpdateDirectAim(Order.View->Offset, Order.View->Direction);
    if (Order.Action == A::DirectAttack)
    {
        // The AI buffers a busy tap with its own camera ray. It acknowledges the attack when it swings.
        AI->SubmitDirectAttack(Order.View ? Order.View->Direction : Order.Direction.GetSafeNormal(), Order.Aim, bAck);
        return true;
    }
    if (Order.Moving())
    {
        Actor->ApplyDirectSteering(*AI, Order.Direction, Order.bRun, Order.Heading, DeltaSeconds);
        Actor->DirectSteerUntil = -1.;
        return true;
    }
    if (Order.Action == A::DirectMove) Actor->StopDirectSteering();
    if (Order.Heading) AI->FaceDirectHeading(*Order.Heading);
    return true;
}

void ExecuteDirect(AEIPlayGameMode& Mode, AEIUnit& Actor, const ei::coop::Command& Command, bool bAck)
{
    const FEIDirectOrder Order = FEIDirectOrder::Decode(Command);
    if (!IssueDirect(&Actor, Order, Mode.GetWorld()->GetDeltaSeconds(), bAck)) return;
    // Only a move packet renews remote steering. Double game speed must not halve the time for a packet to arrive.
    if (Order.Moving()) Actor.DirectSteerUntil = Actor.GetWorld()->GetRealTimeSeconds() + 0.5;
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
TOptional<FVector> GroundMemberOrder(AEIUnit& Unit, const FVector& Goal, int32 Slot, int32 Exit, bool bRun,
    TOptional<int32> SwarmAim, TSharedPtr<FEIGroupMove> Group, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter)
{
    // The member's group_offset point and its order; Game.issue's ORDER_ACKS "move" and the move marks (CL-342: a
    // guest's go to that guest through the host's ShowOrderMarks).
    const auto Plan = ExitPlan(Unit, Exit, Goal.X / 100., -Goal.Y / 100.);
    if (Plan == ei::controls::ExitInteraction::Refuse) return {};
    // Arming from inside must not start a path back to the centre, even for one member of a group.
    // The click still gets the same acknowledgement and marker on either seat.
    FVector To = Goal;
    if (Plan == ei::controls::ExitInteraction::Approach)
    {
        const auto Limit = MoveOrderLimit(&Unit, Goal, Exit >= 0);
        To = AEIPlayerController::IssueGroundOrder(Unit, Goal, Slot, Limit, bRun, SwarmAim, Group);
    }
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
bool IssueAttack(AEIUnit* Unit, AEIUnit* Target, int32 Aim, bool bRun, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter)
{
    if (!EICoopBridge::CanCommand(Unit, ei::coop::Action::Attack) || !Target || !Target->IsAlive() || Target == Unit) return false;
    auto* AI = Cast<AEIUnitAI>(Unit->GetController());
    if (!AI) return false;
    const float Reach = AEIPlayerController::IssueAttackOrder(*Unit, *AI, *Target, Aim, bRun, bFeedback,
        !CommandOwner && Presenter ? &Presenter->BigAttackAcks : nullptr);
    if (bFeedback && (CommandOwner > 0 || Presenter))
        AEIPlayerController::ShowOrderMarks(Unit, Target->GetActorLocation(), ei::marks::Attack, Reach, CommandOwner);
    return true;
}

bool IssueUnitOrder(AEIUnit* Actor, AEIUnit* Target, const ei::coop::Command& Command, bool bFeedback,
                    int64 CommandOwner, AEIPlayerController* Presenter)
{
    using ei::coop::Action;
    switch (Command.action)
    {
    case Action::Attack:
        return IssueAttack(Actor, Target, Command.aim, Command.run, bFeedback, CommandOwner, Presenter);
    case Action::Follow:
    case Action::FormationFollow:
        return IssueFollow(Actor, Target, Command.action, bFeedback, CommandOwner, Presenter);
    case Action::Stop:
        if (!EICoopBridge::CanCommand(Actor, Action::Stop)) return false;
        if (auto* AI = Cast<AEIUnitAI>(Actor->GetController()))
        {
            AI->ScriptStop();
            return true;
        }
        return false;
    default: return false;
    }
}

void Execute(AEIPlayGameMode& Mode,AEIUnit& Actor,AEIUnit* Target,const ei::coop::Command& Command,bool bAck,ei::coop::Command* Effective,int64 CommandOwner,TSharedPtr<FEIGroupMove> Group) {
    if (IsPadOrder(Command.action)) {
        FVector Goal;
        if (AEIPlayerController::ApplyPadOrder(Mode.GetWorld(), &Actor, Command, Goal) && Effective && Command.action == ei::coop::Action::PadWalk) {
            // The accepted goal replaces the earlier pointer arm. The actual stick route lives on the unit.
            Effective->action = ei::coop::Action::Move;
            Effective->x = Goal.X / 100.;
            Effective->y = -Goal.Y / 100.;
            Effective->aim = -1;
        }
        return;
    }
    if(ei::coop::isDirect(Command.action)) {ExecuteDirect(Mode,Actor,Command,bAck);return;}
    // CL-342: a guest's order shows its marks as the host's own order does, through the host's ShowOrderMarks with
    // the values the order just took (the move's slot, the attack's reach, the spell's range), sent to the guest.
    auto* Presenter = Cast<AEIPlayerController>(Mode.GetWorld()->GetFirstPlayerController());
    if (Command.action == ei::coop::Action::Attack || Command.action == ei::coop::Action::Stop || ei::coop::isFollow(Command.action))
    {
        IssueUnitOrder(&Actor, Target, Command, bAck, CommandOwner, Presenter);
        return;
    }
    if(Command.action==ei::coop::Action::Move || Command.action==ei::coop::Action::Swarm) {
        const FVector Center(Command.x*100.,-Command.y*100.,Mode.Map->HeightAtEI(float(Command.x),float(Command.y))*100.);
        const bool Swarm=Command.action==ei::coop::Action::Swarm;
        const int32 Exit = Swarm ? -1 : Command.aim;
        TOptional<int32> SwarmAim;
        if(Swarm) SwarmAim=Command.aim;
        // CL-389: the host's own member order (formation point, MOVE ack, marks sent to the guest).
        const auto To = GroundMemberOrder(Actor, Center, Command.formationSlot, Exit, Command.run, SwarmAim, Group, bAck, CommandOwner, Presenter);
        if (Effective && To) { Effective->x = To->X / 100.; Effective->y = -To->Y / 100.; }
    } else if (Command.action == ei::coop::Action::Cast && Cast<AEIUnitAI>(Actor.GetController())) {
        // CL-387: the host's CastOn order (EIBeltCast::OrderSpell), on the terrain under the clicked place.
        const FVector Ground(Command.x*100,-Command.y*100,Mode.Map?Mode.Map->HeightAtEI(float(Command.x),float(Command.y))*100:Actor.GetActorLocation().Z);
        const EIBeltCast::FCast SpellOrder=EIBeltCast::OrderSpell(Actor,UTF8_TO_TCHAR(Command.spell.c_str()),Target,&Ground,Command.inPlace,false);
        if (bAck && CommandOwner > 0) SpellOrder.ShowMarks(Actor, CommandOwner);
    }
}
}
