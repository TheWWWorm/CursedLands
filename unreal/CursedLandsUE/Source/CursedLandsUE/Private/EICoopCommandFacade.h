#pragma once
#include "CoreMinimal.h"
#include "EIFormats_coop.h"
#include "EIDirectAim.h"
#include "EIFormats_controls.h"
class UObject;
class AEIPlayGameMode;class AEIPlayerController;class AEIUnit;
struct FEIGroupMove;
struct FEISeatUnit;

// Direct-control requests stay in world units until they cross a connection. Local aim and steering
// retain full precision. Only the transport needs to convert axes, metres and tenths of a degree.
struct FEIDirectOrder
{
    ei::coop::Action Action;
    uint64 Actor;
    FVector Direction = FVector::ZeroVector;
    TOptional<float> Heading;
    TOptional<EIDirectAim::CameraView> View;
    int32 Aim = -1;
    bool bRun = false;

    FEIDirectOrder(ei::coop::Action InAction, uint64 InActor) : Action(InAction), Actor(InActor) {}
    bool Moving() const { return Action == ei::coop::Action::DirectMove && !Direction.IsZero(); }
    ei::coop::Command Encode() const;
    static FEIDirectOrder Decode(const ei::coop::Command& Command);
};
// One real native mutation operation shared by V3 and V4. Authentication,
// ordered input and current-world ownership are checked by the portable core.
namespace EICoopCommand {
int64_t Commander(const AEIUnit* Unit);
bool Commands(int64_t Player, const AEIUnit* Unit);
void HoldSelfCast(AEIUnit& Unit);
bool IssueDirect(AEIUnit* Actor, const FEIDirectOrder& Order,
    float DeltaSeconds, bool bAck);
inline bool IsPadOrder(ei::coop::Action Action)
{
    return Action == ei::coop::Action::PadWalk || Action == ei::coop::Action::PadRelease;
}
bool WalkingToExit(const AEIUnit* Leader, int32 ExitIndex);
bool CanFollow(const AEIUnit* Unit, const AEIUnit* Leader, ei::coop::Action Action);
ei::controls::Circle VillageMoveLimit(const UObject* Context);
ei::controls::Circle MoveOrderLimit(const UObject* Context, const FVector& Goal, bool bExitClick);
bool IssueFollow(AEIUnit* Unit, AEIUnit* Leader, ei::coop::Action Action, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter);
bool IssueAttack(AEIUnit* Unit, AEIUnit* Target, int32 Aim, bool bRun, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter);
bool IssueUnitOrder(AEIUnit* Actor, AEIUnit* Target, const ei::coop::Command& Command, bool bFeedback,
                    int64 CommandOwner, AEIPlayerController* Presenter);
// CL-995: the authority's one reading of a unit for a player (its seat, its click and every guest's view ask it):
// feet, name, life, party, its Commander, Briefings.can_talk_to for that player, the village's readiness, the lootable
// trait and the body's owner.
void UnitFacts(const UObject* Context, const AEIUnit& Unit, int64_t Player, FEISeatUnit& Out);
void ReadClickTarget(ei::controls::Click& Click, const FEISeatUnit& Target, int64 Owner, bool bHostile);
ei::controls::Click UnitClick(const UObject* Context, const AEIUnit* Clicked, const AEIUnit* First, int64_t Owner);
// CL-434: Game.order_on in a village (game.gd:1102-1124), by the one rule (ei::controls::orderOn): a click on a unit
// that is the leader's ground walk, a fallen body no helper takes (or a Shift-click on one). A guest's seat walks it
// itself, as its pointer's ground goes in its own move request (transport); every other village click (a talk, the
// GH-274 click, nothing) is the authority's GuestClick through UnitClick, as the host's OrderOn decides its own.
bool VillageClickWalks(bool bAlive, bool bRevivable, bool bAdd);
bool CanExecute(AEIPlayGameMode& Mode,AEIUnit* Actor,AEIUnit* Target,const ei::coop::Command& Command);
// Session.apply_command's ground order, one rule for the host's click (AEIPlayerController::ApplyGroundSelection) and a
// guest's command (CanExecute, MoveGroup, Execute) (CL-389): a member is a living unit that does not refuse by BlockUnit
// or say_block (a swarm needs its AI); two or more members are one group, in selection order; each member's order is
// its formation slot's point, its MOVE ack and its marks (the host's own, or sent to the guest that clicked).
bool CanGroundMove(const AEIUnit* Unit, bool bSwarm);
TSharedPtr<FEIGroupMove> GroundGroup(const TArray<TWeakObjectPtr<AEIUnit>>& Units, bool bSwarm = false);
TOptional<FVector> GroundMemberOrder(AEIUnit& Unit, const FVector& Goal, int32 Slot, int32 Exit, bool bRun,
    TOptional<int32> SwarmAim, TSharedPtr<FEIGroupMove> Group, bool bFeedback, int64 CommandOwner, AEIPlayerController* Presenter);
TSharedPtr<FEIGroupMove> MoveGroup(const ei::coop::Command& Command, const TMap<int64,TWeakObjectPtr<AEIUnit>>& Entities, TSharedPtr<FEIGroupMove>& Current);
void Execute(AEIPlayGameMode& Mode,AEIUnit& Actor,AEIUnit* Target,const ei::coop::Command& Command,bool bAck=false, ei::coop::Command* Effective=nullptr,int64 CommandOwner=0,TSharedPtr<FEIGroupMove> Group={});
}
